#include "hud_redirect.h"
#include <MinHook.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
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
using CreateDsvFn=void (STDMETHODCALLTYPE*)(ID3D12Device*,ID3D12Resource*,const D3D12_DEPTH_STENCIL_VIEW_DESC*,D3D12_CPU_DESCRIPTOR_HANDLE);
using DispatchFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,UINT,UINT);
using IndirectFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12CommandSignature*,UINT,ID3D12Resource*,UINT64,ID3D12Resource*,UINT64);
using CloseFn=HRESULT (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*);
using ResetFn=HRESULT (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12CommandAllocator*,ID3D12PipelineState*);
using ExecuteFn=void (STDMETHODCALLTYPE*)(ID3D12CommandQueue*,UINT,ID3D12CommandList* const*);
CreateGraphicsFn realCreateGraphics{};
CreateRtvFn realCreateRtv{};
SetPsoFn realSetPso{};
SetTargetsFn realSetTargets{};
CreateDsvFn realCreateDsv{};
DispatchFn realDispatch{};
IndirectFn realIndirect{};
CloseFn realClose{};
ResetFn realReset{};
ExecuteFn realExecute{};

// Shared work once per stereo pair: each command list's render targets, classified while the game records it.
// ShadowMap: a square depth target of at least 1024x1024 bound with no colour target (the sun's 4096x4096 cascades,
// spot and night shadows). The cascades are fitted to each frame's camera, so maps drawn for the other eye's frame would
// land shadows elsewhere (lab of 2026-12-02: a depth-only 4096x4096 list was being left out): a list with such a bind
// always runs. Smaller depth-only binds (the mirrors' 512x192 depth) stay shared.
enum : uint8_t { PerView=1, SharedTarget=2, Compute=4, ShadowMap=8 };
bool sharedEnabled{};
std::atomic<bool> skipShared{};
std::atomic<UINT> backWidth{},backHeight{};
ID3D12CommandQueue* gameQueue{};
std::shared_mutex targetMutex;
std::unordered_map<SIZE_T,ID3D12Resource*> targetViews; // every RTV and DSV handle
std::mutex classMutex;
// A list's marks and, for diagnostics, the first distinct shared targets it bound (size, format, depth-only).
struct SharedBind { UINT width{},height{}; DXGI_FORMAT format{}; bool depthOnly{}; };
struct ListClass {
    uint8_t marks{}; uint8_t binds{}; SharedBind bound[4]{};
    void Add(const SharedBind& bind) noexcept {
        for(uint8_t i=0;i<binds;++i) if(bound[i].width==bind.width && bound[i].height==bind.height && bound[i].format==bind.format && bound[i].depthOnly==bind.depthOnly) return;
        if(binds<4) bound[binds++]=bind;
    }
};
std::unordered_map<const void*,ListClass> listClasses;
std::atomic<unsigned> listsSubmitted{},listsSkipped{},listsLogged{};
constexpr unsigned LoggedLists=160; // diagnostics: lists described on the first skipping frames
// Per recording thread: the list being classified and its marks, stored when the list is closed or the thread moves on.
struct ListMarks { const void* list{}; ListClass found{}; };
thread_local ListMarks listMarks;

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

void StoreMarks() {
    auto& current=listMarks;
    if(!current.list || !current.found.marks) { current={}; return; }
    std::lock_guard lock(classMutex);
    auto& stored=listClasses[current.list];
    for(uint8_t i=0;i<current.found.binds;++i) stored.Add(current.found.bound[i]);
    stored.marks|=current.found.marks;
    current={};
}
void Mark(const void* list,uint8_t marks,const D3D12_RESOURCE_DESC* shared=nullptr,bool depthOnly=false) {
    if(listMarks.list!=list) { StoreMarks(); listMarks.list=list; }
    auto& found=listMarks.found;
    found.marks|=marks;
    if(shared && listsLogged.load(std::memory_order_relaxed)<LoggedLists)
        found.Add({static_cast<UINT>(shared->Width),shared->Height,shared->Format,depthOnly});
}
// The back buffer's size and its halvings (to 1/64) are the view's own targets; anything else is shared.
uint8_t TargetClass(const D3D12_RESOURCE_DESC& desc) noexcept {
    const UINT width=backWidth.load(std::memory_order_relaxed),height=backHeight.load(std::memory_order_relaxed);
    if(!width || !height) return PerView;
    for(UINT shift=0;shift<=6;++shift) {
        const long long w=width>>shift,h=height>>shift;
        if(std::llabs(static_cast<long long>(desc.Width)-w)<=1 && std::llabs(static_cast<long long>(desc.Height)-h)<=1) return PerView;
    }
    return SharedTarget;
}
ID3D12Resource* TargetView(SIZE_T handle) {
    std::shared_lock lock(targetMutex);
    const auto found=targetViews.find(handle);
    return found!=targetViews.end() ? found->second : nullptr;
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
    if(sharedEnabled) try { std::unique_lock lock(targetMutex); targetViews[handle.ptr]=resource; } catch(...) { }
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

void STDMETHODCALLTYPE CreateDsv(ID3D12Device* device,ID3D12Resource* resource,const D3D12_DEPTH_STENCIL_VIEW_DESC* desc,D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    realCreateDsv(device,resource,desc,handle);
    try { std::unique_lock lock(targetMutex); targetViews[handle.ptr]=resource; } catch(...) { }
}
void STDMETHODCALLTYPE Dispatch(ID3D12GraphicsCommandList* list,UINT x,UINT y,UINT z) {
    try { Mark(list,Compute); } catch(...) { }
    realDispatch(list,x,y,z);
}
void STDMETHODCALLTYPE Indirect(ID3D12GraphicsCommandList* list,ID3D12CommandSignature* signature,UINT count,ID3D12Resource* arguments,UINT64 offset,ID3D12Resource* counts,UINT64 countOffset) {
    try { Mark(list,Compute); } catch(...) { }
    realIndirect(list,signature,count,arguments,offset,counts,countOffset);
}
HRESULT STDMETHODCALLTYPE Close(ID3D12GraphicsCommandList* list) {
    try { if(listMarks.list==list) StoreMarks(); } catch(...) { }
    return realClose(list);
}
HRESULT STDMETHODCALLTYPE Reset(ID3D12GraphicsCommandList* list,ID3D12CommandAllocator* allocator,ID3D12PipelineState* pso) {
    try {
        if(listMarks.list==list) listMarks={};
        std::lock_guard lock(classMutex);
        listClasses.erase(list); // recorded afresh from here
    } catch(...) { }
    return realReset(list,allocator,pso);
}
// The game queue's submissions: while skip is set, lists that only drew shared targets and ran no compute stay out.
void STDMETHODCALLTYPE Execute(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList* const* lists) {
    constexpr UINT MaxLists=64;
    if(queue!=gameQueue || !skipShared.load(std::memory_order_relaxed) || !lists || count>MaxLists) {
        if(queue==gameQueue) listsSubmitted.fetch_add(count,std::memory_order_relaxed);
        realExecute(queue,count,lists); return;
    }
    ID3D12CommandList* kept[MaxLists]{};
    UINT keptCount{};
    try {
        std::lock_guard lock(classMutex);
        for(UINT i=0;i<count;++i) {
            const auto found=listClasses.find(lists[i]);
            const ListClass info=found!=listClasses.end() ? found->second : ListClass{};
            const uint8_t marks=info.marks;
            // Lists that bind only shared targets (mirrors, the reflection cube; their compute is those views' own).
            // Lists that touch a view-sized target or a shadow map stay.
            const bool skip=(marks&SharedTarget) && !(marks&(PerView|ShadowMap));
            // Diagnostics: the first lists' classes on skipping frames, with the first shared target they bound.
            if(logger && listsLogged.fetch_add(1)<LoggedLists) {
                char binds[160]{}; int used=0;
                for(uint8_t b=0;b<info.binds && used>=0 && used<int(sizeof binds);++b)
                    used+=std::snprintf(binds+used,sizeof binds-used," %ux%u/%u%s",info.bound[b].width,info.bound[b].height,
                                        unsigned(info.bound[b].format),info.bound[b].depthOnly ? "/depth-only" : "");
                logger("Shared work: list=%p view=%u shared=%u shadow_map=%u compute=%u skipped=%u shared_targets:%s",
                       static_cast<void*>(lists[i]),unsigned((marks&PerView)!=0),unsigned((marks&SharedTarget)!=0),
                       unsigned((marks&ShadowMap)!=0),unsigned((marks&Compute)!=0),unsigned(skip),binds);
            }
            if(skip) continue;
            kept[keptCount++]=lists[i];
        }
    } catch(...) { realExecute(queue,count,lists); return; }
    listsSubmitted.fetch_add(count,std::memory_order_relaxed);
    listsSkipped.fetch_add(count-keptCount,std::memory_order_relaxed);
    if(keptCount) realExecute(queue,keptCount,kept);
}

void STDMETHODCALLTYPE SetTargets(ID3D12GraphicsCommandList* list,UINT count,const D3D12_CPU_DESCRIPTOR_HANDLE* targets,BOOL single,const D3D12_CPU_DESCRIPTOR_HANDLE* depth) {
    const SIZE_T hud=target.load(std::memory_order_relaxed);
    if(sharedEnabled) try {
        const bool depthOnly=!count && depth;
        ID3D12Resource* bound=count && targets ? TargetView(targets[0].ptr) : (depth ? TargetView(depth->ptr) : nullptr);
        if(bound) {
            const auto desc=bound->GetDesc();
            const uint8_t kind=TargetClass(desc);
            const bool shadow=kind==SharedTarget && depthOnly && desc.Width==desc.Height && desc.Width>=1024;
            Mark(list,shadow ? uint8_t(kind|ShadowMap) : kind,kind==SharedTarget ? &desc : nullptr,depthOnly);
        }
    } catch(...) { }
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
        backWidth.store(desc.BufferDesc.Width); backHeight.store(desc.BufferDesc.Height);
    } catch(...) { }
}

bool Install(ID3D12Device* device,ID3D12CommandQueue* queue,IDXGISwapChain* chain,Logger log) noexcept {
    static std::once_flag once;
    static bool installed{};
    try {
        std::call_once(once,[&] {
            logger=log; gameQueue=queue;
            sharedEnabled=SharedRequested();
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
                // Shared work once per stereo pair: classify lists and filter the game queue's submissions.
                if(ok && sharedEnabled) {
                    const bool shared=Hook(deviceTable[21],reinterpret_cast<void*>(&CreateDsv),reinterpret_cast<void**>(&realCreateDsv)) &&
                        Hook(table[9],reinterpret_cast<void*>(&Close),reinterpret_cast<void**>(&realClose)) &&
                        Hook(table[10],reinterpret_cast<void*>(&Reset),reinterpret_cast<void**>(&realReset)) &&
                        Hook(table[14],reinterpret_cast<void*>(&Dispatch),reinterpret_cast<void**>(&realDispatch)) &&
                        Hook(table[59],reinterpret_cast<void*>(&Indirect),reinterpret_cast<void**>(&realIndirect)) &&
                        Hook((*reinterpret_cast<void***>(queue))[10],reinterpret_cast<void*>(&Execute),reinterpret_cast<void**>(&realExecute));
                    if(!shared) sharedEnabled=false; // the hooks made so far only classify; nothing is ever skipped
                    if(log) log("Shared work once per stereo pair hooks=%u",unsigned(shared));
                }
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
bool SharedRequested() noexcept {
    wchar_t value[8]{};
    return GetEnvironmentVariableW(L"F12020VR_SHARED_ONCE_PER_PAIR",value,8)==1 && value[0]==L'1';
}
void SetSkipShared(bool skip) noexcept { skipShared.store(skip && sharedEnabled,std::memory_order_relaxed); }
void TakeSharedCounts(unsigned& submitted,unsigned& skipped) noexcept {
    submitted=listsSubmitted.exchange(0,std::memory_order_relaxed); skipped=listsSkipped.exchange(0,std::memory_order_relaxed);
}
unsigned Redirects() noexcept { return redirects.load(std::memory_order_relaxed); }
unsigned Twins() noexcept { return twinCount.load(std::memory_order_relaxed); }
}
