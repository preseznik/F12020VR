#include "research_last_frame.h"
#include <MinHook.h>
#include <wrl/client.h>
#include <atomic>
#include <cstdio>
#include <cwchar>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace f12020vr::researchlastframe {
namespace {
using Microsoft::WRL::ComPtr;
constexpr unsigned Frames=4,MaxEvents=48,MaxLines=900;

using CreateRtvFn=void (STDMETHODCALLTYPE*)(ID3D12Device*,ID3D12Resource*,const D3D12_RENDER_TARGET_VIEW_DESC*,D3D12_CPU_DESCRIPTOR_HANDLE);
using DrawFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,UINT,UINT,UINT);
using DrawIndexedFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,UINT,UINT,INT,UINT);
using CopyRegionFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,const D3D12_TEXTURE_COPY_LOCATION*,UINT,UINT,UINT,const D3D12_TEXTURE_COPY_LOCATION*,const D3D12_BOX*);
using CopyResourceFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12Resource*,ID3D12Resource*);
using ResolveFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12Resource*,UINT,ID3D12Resource*,UINT,DXGI_FORMAT);
using SetTargetsFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,BOOL,const D3D12_CPU_DESCRIPTOR_HANDLE*);
using ResetFn=HRESULT (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12CommandAllocator*,ID3D12PipelineState*);
using ExecuteFn=void (STDMETHODCALLTYPE*)(ID3D12CommandQueue*,UINT,ID3D12CommandList* const*);
CreateRtvFn realCreateRtv{};
DrawFn realDraw{};
DrawIndexedFn realDrawIndexed{};
CopyRegionFn realCopyRegion{};
CopyResourceFn realCopyResource{};
ResolveFn realResolve{};
SetTargetsFn realSetTargets{};
ResetFn realReset{};
ExecuteFn realExecute{};

Logger logger{};
std::mutex mutex;
// 'T' a render target bound (a), 'R' CopyTextureRegion, 'C' CopyResource, 'S' ResolveSubresource (a from b); draws: the
// draws since the event before.
struct Event { char kind{}; const void* a{}; const void* b{}; unsigned draws{}; };
struct ListLog { std::vector<Event> events; unsigned draws{},dropped{}; };
std::unordered_map<const void*,ListLog> lists;
std::unordered_map<SIZE_T,ID3D12Resource*> views; // RTV handles
struct Texture { UINT64 width{}; UINT height{}; DXGI_FORMAT format{}; UINT16 mips{}; std::string name; };
std::unordered_map<const void*,Texture> textures;
struct Line { unsigned frame{},submission{}; bool game{}; const void* list{}; ListLog log; };
std::vector<Line> lines;
std::atomic<int> phase{}; // 0 waiting, 1 recording, 2 done
unsigned frame{},submission{};
ULONGLONG startAt{},firstPresent{};
UINT backWidth{},backHeight{};
ID3D12CommandQueue* gameQueue{};

bool Recording() noexcept { return phase.load(std::memory_order_relaxed)==1; }

// A texture of at least a quarter of the back buffer's width: described once, while the call that names it holds it.
bool Describe(ID3D12Resource* resource) {
    if(!resource) return false;
    const auto found=textures.find(resource);
    if(found!=textures.end()) return found->second.width*4>=backWidth;
    const auto desc=resource->GetDesc();
    Texture texture{desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D ? desc.Width : 0,desc.Height,desc.Format,desc.MipLevels,{}};
    wchar_t name[256]{};
    UINT size{};
    if(SUCCEEDED(resource->GetPrivateData(WKPDID_D3DDebugObjectNameW,&size,nullptr)) && size && size<sizeof(name) &&
       SUCCEEDED(resource->GetPrivateData(WKPDID_D3DDebugObjectNameW,&size,name))) for(const wchar_t c:name) { if(!c) break; texture.name+=c<128 ? char(c) : '?'; }
    textures.emplace(resource,texture);
    return texture.width*4>=backWidth;
}
void Add(const void* list,char kind,ID3D12Resource* a,ID3D12Resource* b) {
    if(!Recording()) return;
    try {
        std::lock_guard lock(mutex);
        const bool wide=Describe(a); // both described
        if(!Describe(b) && !wide && kind!='T') return;
        if(kind=='T' && !wide) a=nullptr; // a smaller target: only that the bind changed
        auto& log=lists[list];
        if(kind=='T' && !a && !log.events.empty() && log.events.back().kind=='T' && !log.events.back().a) { log.draws=0; return; }
        if(log.events.size()>=MaxEvents) { ++log.dropped; return; }
        log.events.push_back({kind,a,b,log.draws}); log.draws=0;
    } catch(...) { }
}

void STDMETHODCALLTYPE CreateRtv(ID3D12Device* device,ID3D12Resource* resource,const D3D12_RENDER_TARGET_VIEW_DESC* desc,D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    realCreateRtv(device,resource,desc,handle);
    try { std::lock_guard lock(mutex); views[handle.ptr]=resource; } catch(...) { }
}
void CountDraw(const void* list) {
    if(!Recording()) return;
    try { std::lock_guard lock(mutex); ++lists[list].draws; } catch(...) { }
}
void STDMETHODCALLTYPE Draw(ID3D12GraphicsCommandList* list,UINT a,UINT b,UINT c,UINT d) { CountDraw(list); realDraw(list,a,b,c,d); }
void STDMETHODCALLTYPE DrawIndexed(ID3D12GraphicsCommandList* list,UINT a,UINT b,UINT c,INT d,UINT e) { CountDraw(list); realDrawIndexed(list,a,b,c,d,e); }
void STDMETHODCALLTYPE CopyRegion(ID3D12GraphicsCommandList* list,const D3D12_TEXTURE_COPY_LOCATION* dst,UINT x,UINT y,UINT z,const D3D12_TEXTURE_COPY_LOCATION* src,const D3D12_BOX* box) {
    if(dst && src) Add(list,'R',dst->pResource,src->pResource);
    realCopyRegion(list,dst,x,y,z,src,box);
}
void STDMETHODCALLTYPE CopyResource(ID3D12GraphicsCommandList* list,ID3D12Resource* dst,ID3D12Resource* src) {
    Add(list,'C',dst,src);
    realCopyResource(list,dst,src);
}
void STDMETHODCALLTYPE Resolve(ID3D12GraphicsCommandList* list,ID3D12Resource* dst,UINT dstSub,ID3D12Resource* src,UINT srcSub,DXGI_FORMAT format) {
    Add(list,'S',dst,src);
    realResolve(list,dst,dstSub,src,srcSub,format);
}
void STDMETHODCALLTYPE SetTargets(ID3D12GraphicsCommandList* list,UINT count,const D3D12_CPU_DESCRIPTOR_HANDLE* handles,BOOL single,const D3D12_CPU_DESCRIPTOR_HANDLE* depth) {
    if(Recording()) {
        ID3D12Resource* first{};
        try { if(count && handles) { std::lock_guard lock(mutex); const auto found=views.find(handles[0].ptr); if(found!=views.end()) first=found->second; } } catch(...) { }
        Add(list,'T',first,nullptr);
    }
    realSetTargets(list,count,handles,single,depth);
}
HRESULT STDMETHODCALLTYPE Reset(ID3D12GraphicsCommandList* list,ID3D12CommandAllocator* allocator,ID3D12PipelineState* pso) {
    if(Recording()) try { std::lock_guard lock(mutex); lists.erase(list); } catch(...) { }
    return realReset(list,allocator,pso);
}
void STDMETHODCALLTYPE Execute(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList* const* commandLists) {
    if(Recording()) try {
        std::lock_guard lock(mutex);
        for(UINT i=0;i<count;++i) {
            const auto found=lists.find(commandLists[i]);
            if(found==lists.end() || (found->second.events.empty() && !found->second.dropped)) continue;
            if(lines.size()<MaxLines) lines.push_back({frame,submission,queue==gameQueue,commandLists[i],found->second});
        }
        ++submission;
    } catch(...) { }
    realExecute(queue,count,commandLists);
}

bool Hook(void* target,void* detour,void** original) {
    return MH_CreateHook(target,detour,original)==MH_OK && MH_EnableHook(target)==MH_OK;
}

std::string Name(const void* resource) {
    if(!resource) return "-";
    char text[224]{};
    const auto found=textures.find(resource);
    if(found==textures.end()) std::snprintf(text,sizeof(text),"%p",resource);
    else std::snprintf(text,sizeof(text),"%p(%llux%u f%u m%u%s%s)",resource,static_cast<unsigned long long>(found->second.width),found->second.height,
                       unsigned(found->second.format),unsigned(found->second.mips),found->second.name.empty() ? "" : " ",found->second.name.c_str());
    return text;
}
void Report() {
    std::lock_guard lock(mutex);
    unsigned named{};
    for(const auto& [resource,texture]:textures) named+=texture.name.empty() ? 0u : 1u;
    logger("Last frame probe: %zu lists with copies or wide targets over %u frames, back buffer %ux%u, textures seen=%zu named=%u",lines.size(),Frames,backWidth,backHeight,
           textures.size(),named);
    for(const auto& line:lines) {
        std::string text;
        for(const auto& event:line.log.events) {
            char head[48]{};
            std::snprintf(head,sizeof(head)," | +%u %c ",event.draws,event.kind);
            text+=head; text+=Name(event.a);
            if(event.kind!='T') { text+=" <- "; text+=Name(event.b); }
            if(text.size()>3200) { text+=" ..."; break; }
        }
        logger("  f=%u sub=%u %s list=%p draws_after=%u dropped=%u%s",line.frame,line.submission,line.game ? "game" : "other",line.list,line.log.draws,line.log.dropped,text.c_str());
    }
}
}

bool Requested() noexcept {
    wchar_t value[16]{};
    return GetEnvironmentVariableW(L"F12020VR_RESEARCH_LAST_FRAME",value,16)>0;
}

void Install(ID3D12Device* device,ID3D12CommandQueue* queue,IDXGISwapChain* chain,Logger log) noexcept {
    static std::once_flag once;
    try {
        std::call_once(once,[&] {
            logger=log; gameQueue=queue;
            wchar_t value[16]{};
            GetEnvironmentVariableW(L"F12020VR_RESEARCH_LAST_FRAME",value,16);
            startAt=static_cast<ULONGLONG>(std::wcstoul(value,nullptr,10))*1000;
            DXGI_SWAP_CHAIN_DESC desc{};
            if(chain && SUCCEEDED(chain->GetDesc(&desc))) { backWidth=desc.BufferDesc.Width; backHeight=desc.BufferDesc.Height; }
            ComPtr<ID3D12CommandAllocator> allocator;
            ComPtr<ID3D12GraphicsCommandList> list;
            const auto initialized=MH_Initialize();
            bool ok=(initialized==MH_OK || initialized==MH_ERROR_ALREADY_INITIALIZED) && backWidth &&
                    SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))) &&
                    SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list))) && SUCCEEDED(list->Close());
            if(ok) {
                auto** deviceTable=*reinterpret_cast<void***>(device);
                auto** table=*reinterpret_cast<void***>(list.Get());
                ok=Hook(deviceTable[20],reinterpret_cast<void*>(&CreateRtv),reinterpret_cast<void**>(&realCreateRtv)) &&
                   Hook(table[10],reinterpret_cast<void*>(&Reset),reinterpret_cast<void**>(&realReset)) &&
                   Hook(table[12],reinterpret_cast<void*>(&Draw),reinterpret_cast<void**>(&realDraw)) &&
                   Hook(table[13],reinterpret_cast<void*>(&DrawIndexed),reinterpret_cast<void**>(&realDrawIndexed)) &&
                   Hook(table[16],reinterpret_cast<void*>(&CopyRegion),reinterpret_cast<void**>(&realCopyRegion)) &&
                   Hook(table[17],reinterpret_cast<void*>(&CopyResource),reinterpret_cast<void**>(&realCopyResource)) &&
                   Hook(table[19],reinterpret_cast<void*>(&Resolve),reinterpret_cast<void**>(&realResolve)) &&
                   Hook(table[46],reinterpret_cast<void*>(&SetTargets),reinterpret_cast<void**>(&realSetTargets)) &&
                   Hook((*reinterpret_cast<void***>(queue))[10],reinterpret_cast<void*>(&Execute),reinterpret_cast<void**>(&realExecute));
            }
            HMODULE pinned{};
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&Execute),&pinned);
            log("Last frame probe installed=%u records %u frames at %llu s",unsigned(ok),Frames,static_cast<unsigned long long>(startAt/1000));
            if(!ok) phase.store(2);
        });
    } catch(...) { }
}

void OnPresent() noexcept {
    try {
        if(!logger || phase.load()==2) return;
        const auto now=GetTickCount64();
        if(!firstPresent) firstPresent=now;
        if(phase.load()==0) {
            if(now-firstPresent<startAt) return;
            { std::lock_guard lock(mutex); lists.clear(); lines.clear(); frame=0; submission=0; }
            phase.store(1);
            logger("Last frame probe: recording");
            return;
        }
        bool done{};
        { std::lock_guard lock(mutex); submission=0; done=++frame>=Frames; }
        if(done) { phase.store(2); Report(); }
    } catch(...) { }
}
}
