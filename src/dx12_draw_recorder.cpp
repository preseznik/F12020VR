#include "dx12_draw_recorder.h"
#include <MinHook.h>
#include <wrl/client.h>
#include <atomic>
#include <cwchar>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace f12020vr::drawrecorder {
namespace {
using Microsoft::WRL::ComPtr;
constexpr unsigned RecordFrames=3,MaxEvents=6000,MaxLines=900;

struct PsoInfo { uint64_t vs{},ps{}; DXGI_FORMAT rt0{}; UINT targets{}; BOOL blend{}; D3D12_BLEND src{},dst{},srcAlpha{},dstAlpha{}; UINT8 mask{}; BOOL depth{}; };
struct ListState { ID3D12Resource* target{}; ID3D12PipelineState* pso{}; UINT targets{}; };
enum class Kind : uint8_t { Draw, Indexed, Clear, Copy, Targets };
struct Event { unsigned frame; Kind kind; const void* list; ID3D12PipelineState* pso; UINT count,instances; bool back; };

Logger logger{};
std::mutex mutex;
std::unordered_map<ID3D12PipelineState*,PsoInfo> psos;
std::unordered_map<SIZE_T,ID3D12Resource*> views;
std::unordered_set<ID3D12Resource*> backBuffers;
std::unordered_map<const void*,ListState> lists;
std::vector<Event> events;
std::atomic<int> phase{}; // 0 waiting, 1 recording, 2 done
std::atomic<unsigned> frame{};
std::atomic<unsigned> psoCreated{},psoStreams{},psoUnknown{};
ULONGLONG startAt{},firstPresent{};

// A DXBC/DXIL container's own 128-bit checksum (bytes 4-19), else FNV-1a over the bytes.
uint64_t ShaderHash(const D3D12_SHADER_BYTECODE& code) noexcept {
    if(!code.pShaderBytecode || !code.BytecodeLength) return 0;
    const auto* bytes=static_cast<const uint8_t*>(code.pShaderBytecode);
    if(code.BytecodeLength>=20 && bytes[0]=='D' && bytes[1]=='X' && bytes[2]=='B' && bytes[3]=='C') {
        uint64_t value{}; memcpy(&value,bytes+4,8); return value;
    }
    uint64_t hash=1469598103934665603ull;
    for(SIZE_T i=0;i<code.BytecodeLength;++i) { hash^=bytes[i]; hash*=1099511628211ull; }
    return hash;
}

using CreateGraphicsFn=HRESULT (STDMETHODCALLTYPE*)(ID3D12Device*,const D3D12_GRAPHICS_PIPELINE_STATE_DESC*,REFIID,void**);
using CreateStreamFn=HRESULT (STDMETHODCALLTYPE*)(ID3D12Device*,const void*,REFIID,void**);
using CreateRtvFn=void (STDMETHODCALLTYPE*)(ID3D12Device*,ID3D12Resource*,const D3D12_RENDER_TARGET_VIEW_DESC*,D3D12_CPU_DESCRIPTOR_HANDLE);
using DrawFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,UINT,UINT,UINT);
using DrawIndexedFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,UINT,UINT,INT,UINT);
using CopyRegionFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,const D3D12_TEXTURE_COPY_LOCATION*,UINT,UINT,UINT,const D3D12_TEXTURE_COPY_LOCATION*,const D3D12_BOX*);
using CopyResourceFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12Resource*,ID3D12Resource*);
using SetPsoFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12PipelineState*);
using SetTargetsFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,BOOL,const D3D12_CPU_DESCRIPTOR_HANDLE*);
using ClearFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,D3D12_CPU_DESCRIPTOR_HANDLE,const FLOAT*,UINT,const D3D12_RECT*);
CreateGraphicsFn realCreateGraphics{};
CreateStreamFn realCreateStream{};
CreateRtvFn realCreateRtv{};
DrawFn realDraw{};
DrawIndexedFn realDrawIndexed{};
CopyRegionFn realCopyRegion{};
CopyResourceFn realCopyResource{};
SetPsoFn realSetPso{};
SetTargetsFn realSetTargets{};
ClearFn realClear{};

bool Recording() noexcept { return phase.load(std::memory_order_relaxed)==1; }

void Add(Kind kind,const void* list,UINT count,UINT instances,bool forceBack=false) {
    std::lock_guard lock(mutex);
    if(events.size()>=MaxEvents) return;
    const auto found=lists.find(list);
    const ListState state=found!=lists.end() ? found->second : ListState{};
    const bool back=forceBack || (state.target && backBuffers.contains(state.target));
    if(!back && kind!=Kind::Targets) return; // only what reaches the back buffer
    events.push_back({frame.load(std::memory_order_relaxed),kind,list,state.pso,count,instances,back});
}

HRESULT STDMETHODCALLTYPE CreateGraphics(ID3D12Device* device,const D3D12_GRAPHICS_PIPELINE_STATE_DESC* desc,REFIID riid,void** pso) {
    const HRESULT result=realCreateGraphics(device,desc,riid,pso);
    try {
        if(SUCCEEDED(result) && desc && pso && *pso) {
            ComPtr<ID3D12PipelineState> state;
            if(SUCCEEDED(static_cast<IUnknown*>(*pso)->QueryInterface(IID_PPV_ARGS(&state)))) {
                const auto& blend=desc->BlendState.RenderTarget[0];
                PsoInfo info{ShaderHash(desc->VS),ShaderHash(desc->PS),desc->RTVFormats[0],desc->NumRenderTargets,blend.BlendEnable,blend.SrcBlend,blend.DestBlend,
                             blend.SrcBlendAlpha,blend.DestBlendAlpha,blend.RenderTargetWriteMask,desc->DepthStencilState.DepthEnable};
                std::lock_guard lock(mutex);
                psos[state.Get()]=info;
                ++psoCreated;
            }
        }
    } catch(...) { }
    return result;
}
HRESULT STDMETHODCALLTYPE CreateStream(ID3D12Device* device,const void* desc,REFIID riid,void** pso) {
    ++psoStreams; // counted only: a stream description would need its own parser
    return realCreateStream(device,desc,riid,pso);
}
void STDMETHODCALLTYPE CreateRtv(ID3D12Device* device,ID3D12Resource* resource,const D3D12_RENDER_TARGET_VIEW_DESC* desc,D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    realCreateRtv(device,resource,desc,handle);
    try { std::lock_guard lock(mutex); views[handle.ptr]=resource; } catch(...) { }
}
void STDMETHODCALLTYPE Draw(ID3D12GraphicsCommandList* list,UINT vertices,UINT instances,UINT startVertex,UINT startInstance) {
    if(Recording()) try { Add(Kind::Draw,list,vertices,instances); } catch(...) { }
    realDraw(list,vertices,instances,startVertex,startInstance);
}
void STDMETHODCALLTYPE DrawIndexed(ID3D12GraphicsCommandList* list,UINT indices,UINT instances,UINT startIndex,INT baseVertex,UINT startInstance) {
    if(Recording()) try { Add(Kind::Indexed,list,indices,instances); } catch(...) { }
    realDrawIndexed(list,indices,instances,startIndex,baseVertex,startInstance);
}
void STDMETHODCALLTYPE CopyRegion(ID3D12GraphicsCommandList* list,const D3D12_TEXTURE_COPY_LOCATION* dst,UINT x,UINT y,UINT z,const D3D12_TEXTURE_COPY_LOCATION* src,const D3D12_BOX* box) {
    if(Recording() && dst) try {
        bool back{}; { std::lock_guard lock(mutex); back=backBuffers.contains(dst->pResource); }
        if(back) Add(Kind::Copy,list,1,0,true);
    } catch(...) { }
    realCopyRegion(list,dst,x,y,z,src,box);
}
void STDMETHODCALLTYPE CopyResource(ID3D12GraphicsCommandList* list,ID3D12Resource* dst,ID3D12Resource* src) {
    if(Recording()) try {
        bool back{}; { std::lock_guard lock(mutex); back=backBuffers.contains(dst); }
        if(back) Add(Kind::Copy,list,2,0,true);
    } catch(...) { }
    realCopyResource(list,dst,src);
}
void STDMETHODCALLTYPE SetPso(ID3D12GraphicsCommandList* list,ID3D12PipelineState* pso) {
    if(Recording()) try { std::lock_guard lock(mutex); lists[list].pso=pso; } catch(...) { }
    realSetPso(list,pso);
}
void STDMETHODCALLTYPE SetTargets(ID3D12GraphicsCommandList* list,UINT count,const D3D12_CPU_DESCRIPTOR_HANDLE* targets,BOOL single,const D3D12_CPU_DESCRIPTOR_HANDLE* depth) {
    if(Recording()) try {
        bool back{};
        {
            std::lock_guard lock(mutex);
            auto& state=lists[list];
            state.targets=count;
            state.target=nullptr;
            if(count && targets) { const auto view=views.find(targets[0].ptr); state.target=view!=views.end() ? view->second : nullptr; }
            back=state.target && backBuffers.contains(state.target);
        }
        if(back) Add(Kind::Targets,list,count,depth!=nullptr ? 1u : 0u,true);
    } catch(...) { }
    realSetTargets(list,count,targets,single,depth);
}
void STDMETHODCALLTYPE Clear(ID3D12GraphicsCommandList* list,D3D12_CPU_DESCRIPTOR_HANDLE view,const FLOAT* color,UINT rects,const D3D12_RECT* rect) {
    if(Recording()) try {
        bool back{};
        { std::lock_guard lock(mutex); const auto found=views.find(view.ptr); back=found!=views.end() && backBuffers.contains(found->second); }
        if(back) Add(Kind::Clear,list,rects,0,true);
    } catch(...) { }
    realClear(list,view,color,rects,rect);
}

bool Hook(void* target,void* detour,void** original) {
    return MH_CreateHook(target,detour,original)==MH_OK && MH_EnableHook(target)==MH_OK;
}

const char* Name(Kind kind) {
    switch(kind) { case Kind::Draw: return "draw"; case Kind::Indexed: return "indexed"; case Kind::Clear: return "clear"; case Kind::Copy: return "copy"; default: return "targets"; }
}

void Report() {
    std::vector<Event> recorded;
    std::unordered_map<ID3D12PipelineState*,PsoInfo> known;
    { std::lock_guard lock(mutex); recorded=events; known=psos; }
    logger("Draw recorder: %zu events into the back buffer over %u frames; PSOs created=%u stream=%u unknown_at_draw=%u",
           recorded.size(),RecordFrames,psoCreated.load(),psoStreams.load(),psoUnknown.load());
    unsigned lines{};
    const void* lastList{}; ID3D12PipelineState* lastPso{}; unsigned run{};
    auto flush=[&](const Event* next) {
        if(!run || lines>=MaxLines) { run=0; return; }
        const auto& e=*next;
        const auto info=known.find(e.pso);
        if(info!=known.end()) {
            const auto& p=info->second;
            logger("  f=%u list=%p %s x%u pso=%p vs=%016llx ps=%016llx rt0=%u n_rt=%u blend=%u src=%u dst=%u srcA=%u dstA=%u mask=%x depth=%u count=%u inst=%u",
                   e.frame,e.list,Name(e.kind),run,e.pso,static_cast<unsigned long long>(p.vs),static_cast<unsigned long long>(p.ps),unsigned(p.rt0),p.targets,
                   unsigned(p.blend),unsigned(p.src),unsigned(p.dst),unsigned(p.srcAlpha),unsigned(p.dstAlpha),unsigned(p.mask),unsigned(p.depth),e.count,e.instances);
        } else logger("  f=%u list=%p %s x%u pso=%p (unknown) count=%u inst=%u",e.frame,e.list,Name(e.kind),run,e.pso,e.count,e.instances);
        ++lines; run=0;
    };
    // Consecutive events of one list with the same kind and pipeline are folded into one line (xN).
    const Event* previous{};
    for(const auto& e:recorded) {
        if(previous && (e.list!=lastList || e.pso!=lastPso || e.kind!=previous->kind || e.frame!=previous->frame)) flush(previous);
        previous=&e; lastList=e.list; lastPso=e.pso; ++run;
    }
    if(previous) flush(previous);
    if(lines>=MaxLines) logger("Draw recorder: output cut at %u lines",MaxLines);
}
}

bool Requested() noexcept {
    wchar_t value[16]{};
    return GetEnvironmentVariableW(L"F12020VR_RESEARCH_DRAWS",value,16)>0;
}

void Install(ID3D12Device* device,IDXGISwapChain* chain,Logger log) noexcept {
    static std::once_flag once;
    try {
        std::call_once(once,[&] {
            logger=log;
            wchar_t value[16]{};
            GetEnvironmentVariableW(L"F12020VR_RESEARCH_DRAWS",value,16);
            const unsigned seconds=static_cast<unsigned>(std::wcstoul(value,nullptr,10));
            startAt=static_cast<ULONGLONG>(seconds)*1000;
            DXGI_SWAP_CHAIN_DESC desc{};
            if(SUCCEEDED(chain->GetDesc(&desc))) {
                for(UINT i=0;i<desc.BufferCount;++i) {
                    ComPtr<ID3D12Resource> buffer;
                    if(SUCCEEDED(chain->GetBuffer(i,IID_PPV_ARGS(&buffer)))) backBuffers.insert(buffer.Get()); // the swapchain keeps them alive
                }
            }
            const auto initialized=MH_Initialize();
            if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { log("Draw recorder: MinHook=%d",initialized); return; }
            auto** device_table=*reinterpret_cast<void***>(device);
            bool ok=Hook(device_table[10],reinterpret_cast<void*>(&CreateGraphics),reinterpret_cast<void**>(&realCreateGraphics));
            ok&=Hook(device_table[20],reinterpret_cast<void*>(&CreateRtv),reinterpret_cast<void**>(&realCreateRtv));
            ComPtr<ID3D12Device2> device2;
            if(SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&device2)))) ok&=Hook((*reinterpret_cast<void***>(device2.Get()))[47],reinterpret_cast<void*>(&CreateStream),reinterpret_cast<void**>(&realCreateStream));
            // Every direct command list shares the runtime's vtable: take it from a list of our own.
            ComPtr<ID3D12CommandAllocator> allocator; ComPtr<ID3D12GraphicsCommandList> list;
            if(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))) &&
               SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)))) {
                list->Close();
                auto** table=*reinterpret_cast<void***>(list.Get());
                ok&=Hook(table[12],reinterpret_cast<void*>(&Draw),reinterpret_cast<void**>(&realDraw));
                ok&=Hook(table[13],reinterpret_cast<void*>(&DrawIndexed),reinterpret_cast<void**>(&realDrawIndexed));
                ok&=Hook(table[16],reinterpret_cast<void*>(&CopyRegion),reinterpret_cast<void**>(&realCopyRegion));
                ok&=Hook(table[17],reinterpret_cast<void*>(&CopyResource),reinterpret_cast<void**>(&realCopyResource));
                ok&=Hook(table[25],reinterpret_cast<void*>(&SetPso),reinterpret_cast<void**>(&realSetPso));
                ok&=Hook(table[46],reinterpret_cast<void*>(&SetTargets),reinterpret_cast<void**>(&realSetTargets));
                ok&=Hook(table[48],reinterpret_cast<void*>(&Clear),reinterpret_cast<void**>(&realClear));
            } else ok=false;
            HMODULE pinned{};
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&Draw),&pinned);
            log("Draw recorder installed=%u back_buffers=%zu records %u frames at %u s",unsigned(ok),backBuffers.size(),RecordFrames,seconds);
        });
    } catch(...) { }
}

void OnPresent() noexcept {
    try {
        if(!logger) return;
        const auto now=GetTickCount64();
        if(!firstPresent) firstPresent=now;
        const int current=phase.load();
        if(current==0 && now-firstPresent>=startAt) {
            { std::lock_guard lock(mutex); lists.clear(); events.clear(); }
            frame.store(0); phase.store(1);
            logger("Draw recorder: recording");
        } else if(current==1) {
            if(frame.fetch_add(1)+1>=RecordFrames) { phase.store(2); Report(); }
        }
    } catch(...) { }
}
}
