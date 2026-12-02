#include "hud_redirect.h"
#include <MinHook.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>

namespace f12020vr::hudredirect {
namespace {
using Microsoft::WRL::ComPtr;

using CreateGraphicsFn=HRESULT (STDMETHODCALLTYPE*)(ID3D12Device*,const D3D12_GRAPHICS_PIPELINE_STATE_DESC*,REFIID,void**);
using CreateRtvFn=void (STDMETHODCALLTYPE*)(ID3D12Device*,ID3D12Resource*,const D3D12_RENDER_TARGET_VIEW_DESC*,D3D12_CPU_DESCRIPTOR_HANDLE);
using SetPsoFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12PipelineState*);
using SetTargetsFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,BOOL,const D3D12_CPU_DESCRIPTOR_HANDLE*);
CreateGraphicsFn realCreateGraphics{};
CreateRtvFn realCreateRtv{};
SetPsoFn realSetPso{};
SetTargetsFn realSetTargets{};

Logger logger{};
std::mutex writeMutex;
// The back buffers and the descriptor handles of their UNORM views (the HUD pass), read without a lock.
constexpr size_t MaxBuffers=4,MaxViews=16;
std::array<std::atomic<ID3D12Resource*>,MaxBuffers> backBuffers{};
std::array<std::atomic<SIZE_T>,MaxViews> uiViews{};
std::atomic<SIZE_T> target{};
std::atomic<unsigned> redirects{},twinCount{};
// UI pipeline -> its twin; the originals are kept alive so an address is never reused for another pipeline.
std::shared_mutex twinMutex;
std::unordered_map<ID3D12PipelineState*,ID3D12PipelineState*> twins;

// Per recording thread: the list it records, whether its HUD bind is switched and the pipeline the game set last.
struct ThreadState { const void* list{}; bool switched{}; ID3D12PipelineState* pso{}; };
thread_local ThreadState threadState;

bool IsBackBuffer(ID3D12Resource* resource) noexcept {
    for(const auto& buffer:backBuffers) if(resource && buffer.load(std::memory_order_relaxed)==resource) return true;
    return false;
}
bool IsUiView(SIZE_T handle) noexcept {
    for(const auto& view:uiViews) if(handle && view.load(std::memory_order_relaxed)==handle) return true;
    return false;
}
ID3D12PipelineState* Twin(ID3D12PipelineState* pso) {
    std::shared_lock lock(twinMutex);
    const auto found=twins.find(pso);
    return found!=twins.end() ? found->second : nullptr;
}

// The HUD's pipelines: one R8G8B8A8_UNORM target, no depth, colour blended source alpha over inverse source alpha.
bool UiPipeline(const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc) noexcept {
    const auto& blend=desc.BlendState.RenderTarget[0];
    return desc.NumRenderTargets==1 && desc.RTVFormats[0]==DXGI_FORMAT_R8G8B8A8_UNORM && !desc.DepthStencilState.DepthEnable && !desc.BlendState.IndependentBlendEnable &&
           blend.BlendEnable && !blend.LogicOpEnable && blend.SrcBlend==D3D12_BLEND_SRC_ALPHA && blend.DestBlend==D3D12_BLEND_INV_SRC_ALPHA && blend.BlendOp==D3D12_BLEND_OP_ADD;
}

HRESULT STDMETHODCALLTYPE CreateGraphics(ID3D12Device* device,const D3D12_GRAPHICS_PIPELINE_STATE_DESC* desc,REFIID riid,void** pso) {
    const HRESULT result=realCreateGraphics(device,desc,riid,pso);
    try {
        if(SUCCEEDED(result) && desc && pso && *pso && UiPipeline(*desc)) {
            ComPtr<ID3D12PipelineState> original;
            if(SUCCEEDED(static_cast<IUnknown*>(*pso)->QueryInterface(IID_PPV_ARGS(&original)))) {
                auto twinDesc=*desc;
                auto& blend=twinDesc.BlendState.RenderTarget[0];
                blend.SrcBlendAlpha=D3D12_BLEND_ONE; blend.DestBlendAlpha=D3D12_BLEND_INV_SRC_ALPHA; blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
                blend.RenderTargetWriteMask|=D3D12_COLOR_WRITE_ENABLE_ALPHA;
                ID3D12PipelineState* twin{};
                if(SUCCEEDED(realCreateGraphics(device,&twinDesc,IID_PPV_ARGS(&twin))) && twin) {
                    std::unique_lock lock(twinMutex);
                    twins[original.Get()]=twin;
                    original->AddRef(); // never freed while the twin exists, so its address can't name another pipeline
                    ++twinCount;
                }
            }
        }
    } catch(...) { }
    return result;
}

void STDMETHODCALLTYPE CreateRtv(ID3D12Device* device,ID3D12Resource* resource,const D3D12_RENDER_TARGET_VIEW_DESC* desc,D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    realCreateRtv(device,resource,desc,handle);
    try {
        const bool ui=IsBackBuffer(resource) && desc && desc->Format==DXGI_FORMAT_R8G8B8A8_UNORM;
        if(!ui && !IsUiView(handle.ptr)) return;
        std::lock_guard lock(writeMutex);
        // The handle now shows something else, or a new UNORM view of a back buffer.
        for(auto& view:uiViews) if(view.load()==handle.ptr) view.store(0);
        if(ui) for(auto& view:uiViews) if(!view.load()) { view.store(handle.ptr); break; }
    } catch(...) { }
}

void STDMETHODCALLTYPE SetPso(ID3D12GraphicsCommandList* list,ID3D12PipelineState* pso) {
    auto& state=threadState;
    if(state.list!=list) state={list,false,nullptr};
    state.pso=pso;
    if(state.switched) {
        if(auto* twin=Twin(pso)) { realSetPso(list,twin); return; }
    }
    realSetPso(list,pso);
}

void STDMETHODCALLTYPE SetTargets(ID3D12GraphicsCommandList* list,UINT count,const D3D12_CPU_DESCRIPTOR_HANDLE* targets,BOOL single,const D3D12_CPU_DESCRIPTOR_HANDLE* depth) {
    const SIZE_T hud=target.load(std::memory_order_relaxed);
    auto& state=threadState;
    if(state.list!=list) state={list,false,nullptr};
    const bool wasSwitched=state.switched;
    const bool switching=hud && count==1 && targets && IsUiView(targets[0].ptr);
    state.switched=switching;
    if(switching) {
        const D3D12_CPU_DESCRIPTOR_HANDLE replaced{hud};
        realSetTargets(list,1,&replaced,TRUE,depth);
        redirects.fetch_add(1,std::memory_order_relaxed);
    } else {
        realSetTargets(list,count,targets,single,depth);
    }
    // The pipeline bound before this call: its twin while switched, the original again afterwards.
    if(state.pso && wasSwitched!=switching) {
        if(auto* twin=Twin(state.pso)) realSetPso(list,switching ? twin : state.pso);
    }
}

bool Hook(void* function,void* detour,void** original) {
    return MH_CreateHook(function,detour,original)==MH_OK && MH_EnableHook(function)==MH_OK;
}
}

void RefreshBackBuffers(IDXGISwapChain* chain) noexcept {
    try {
        std::lock_guard lock(writeMutex);
        for(auto& buffer:backBuffers) buffer.store(nullptr);
        for(auto& view:uiViews) view.store(0); // the game creates the views of the new buffers next
        DXGI_SWAP_CHAIN_DESC desc{};
        if(!chain || FAILED(chain->GetDesc(&desc))) return;
        for(UINT i=0;i<desc.BufferCount && i<MaxBuffers;++i) {
            ComPtr<ID3D12Resource> buffer;
            if(SUCCEEDED(chain->GetBuffer(i,IID_PPV_ARGS(&buffer)))) backBuffers[i].store(buffer.Get()); // the swapchain keeps it alive
        }
    } catch(...) { }
}

bool Install(ID3D12Device* device,IDXGISwapChain* chain,Logger log) noexcept {
    static std::once_flag once;
    static bool installed{};
    try {
        std::call_once(once,[&] {
            logger=log;
            RefreshBackBuffers(chain);
            const auto initialized=MH_Initialize();
            if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { if(log) log("HUD redirect: MinHook=%d",initialized); return; }
            auto** deviceTable=*reinterpret_cast<void***>(device);
            bool ok=Hook(deviceTable[10],reinterpret_cast<void*>(&CreateGraphics),reinterpret_cast<void**>(&realCreateGraphics));
            ok=ok && Hook(deviceTable[20],reinterpret_cast<void*>(&CreateRtv),reinterpret_cast<void**>(&realCreateRtv));
            // Every direct command list shares the runtime's vtable: take it from a list of our own.
            ComPtr<ID3D12CommandAllocator> allocator; ComPtr<ID3D12GraphicsCommandList> list;
            if(ok && SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))) &&
               SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)))) {
                list->Close();
                auto** table=*reinterpret_cast<void***>(list.Get());
                ok=Hook(table[25],reinterpret_cast<void*>(&SetPso),reinterpret_cast<void**>(&realSetPso)) &&
                   Hook(table[46],reinterpret_cast<void*>(&SetTargets),reinterpret_cast<void**>(&realSetTargets));
            } else ok=false;
            installed=ok;
            HMODULE pinned{};
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&SetTargets),&pinned);
            if(log) log("HUD redirect installed=%u",unsigned(ok));
        });
    } catch(...) { }
    return installed;
}

void SetTarget(D3D12_CPU_DESCRIPTOR_HANDLE value) noexcept { target.store(value.ptr,std::memory_order_relaxed); }
unsigned Redirects() noexcept { return redirects.load(std::memory_order_relaxed); }
unsigned Twins() noexcept { return twinCount.load(std::memory_order_relaxed); }
}
