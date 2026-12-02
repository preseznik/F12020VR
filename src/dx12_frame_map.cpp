#include "dx12_frame_map.h"
#include <MinHook.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cwchar>
#include <map>
#include <mutex>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace f12020vr::framemap {
namespace {
using Microsoft::WRL::ComPtr;
constexpr unsigned Frames=3,SlotsPerFrame=128,MaxSubmissions=SlotsPerFrame/2;

// A render target key: width, height, format, depth only.
using TargetKey=std::tuple<UINT,UINT,DXGI_FORMAT,bool>;
// g_scene (cbuffer b4, space 0: every scene shader's camera, docs/research/camera-constants.md): where a root signature
// takes it, as a root CBV or inside a descriptor table.
struct SceneSlot { int cbv=-1,table=-1; UINT tableOffset{}; UINT params{}; };
// A bound g_scene's camera, read from the buffer at submission: cameraPosition (+880) and nearAndFarParams (+896).
struct SceneCamera { float x{},y{},z{},nearValue{},farValue{}; };
struct ListStats {
    unsigned draws{},dispatches{},indirect{},binds{};
    std::map<TargetKey,unsigned> targets; // draws per render target
    TargetKey current{};
    bool haveTarget{};
    const void* graphicsRoot{}; const void* computeRoot{};
    unsigned sceneCbvBinds{},sceneTableBinds{},otherRootBinds{};
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS> scenes; // distinct root-CBV g_scene addresses, in bind order (at most 8)
};
struct Submission { unsigned frame,index; ID3D12CommandQueue* queue; bool timed; std::vector<ListStats> lists; std::vector<SceneCamera> cameras; unsigned unreadable{}; };

using CreateViewFn=void (STDMETHODCALLTYPE*)(ID3D12Device*,ID3D12Resource*,const void*,D3D12_CPU_DESCRIPTOR_HANDLE);
using DrawFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,UINT,UINT,UINT);
using DrawIndexedFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,UINT,UINT,INT,UINT);
using DispatchFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,UINT,UINT);
using IndirectFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12CommandSignature*,UINT,ID3D12Resource*,UINT64,ID3D12Resource*,UINT64);
using SetTargetsFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,BOOL,const D3D12_CPU_DESCRIPTOR_HANDLE*);
using ExecuteFn=void (STDMETHODCALLTYPE*)(ID3D12CommandQueue*,UINT,ID3D12CommandList* const*);
using CreateRootFn=HRESULT (STDMETHODCALLTYPE*)(ID3D12Device*,UINT,const void*,SIZE_T,REFIID,void**);
using SetRootFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12RootSignature*);
using SetCbvFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,D3D12_GPU_VIRTUAL_ADDRESS);
using SetTableFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,D3D12_GPU_DESCRIPTOR_HANDLE);
using MapFn=HRESULT (STDMETHODCALLTYPE*)(ID3D12Resource*,UINT,const D3D12_RANGE*,void**);
CreateViewFn realCreateRtv{},realCreateDsv{};
DrawFn realDraw{};
DrawIndexedFn realDrawIndexed{};
DispatchFn realDispatch{};
IndirectFn realIndirect{};
SetTargetsFn realSetTargets{};
ExecuteFn realExecute{};
CreateRootFn realCreateRoot{};
SetRootFn realSetGraphicsRoot{},realSetComputeRoot{};
SetCbvFn realSetGraphicsCbv{},realSetComputeCbv{};
SetTableFn realSetGraphicsTable{},realSetComputeTable{};
MapFn realMap{};

Logger logger{};
std::mutex mutex;
std::unordered_map<SIZE_T,ID3D12Resource*> views; // RTV and DSV handles
std::unordered_map<const void*,ListStats> lists;
std::unordered_map<const void*,SceneSlot> rootSlots; // root signature -> where it takes g_scene
unsigned rootsLogged{};
// Mapped buffers (CPU-visible heaps): GPU address range -> CPU pointer, so a bound g_scene can be read.
struct Mapped { D3D12_GPU_VIRTUAL_ADDRESS start{}; UINT64 size{}; const uint8_t* cpu{}; };
std::map<D3D12_GPU_VIRTUAL_ADDRESS,Mapped> mapped;
unsigned mapsSeen{};
std::vector<Submission> submissions;
std::atomic<int> phase{}; // 0 waiting, 1 recording, 2 done
std::atomic<unsigned> frame{};
unsigned submissionInFrame{};
ULONGLONG startAt{},firstPresent{};
ID3D12CommandQueue* gameQueue{};
// GPU timestamps: one pre-recorded list per query slot, so a marker costs one ExecuteCommandLists.
ComPtr<ID3D12QueryHeap> queries;
ComPtr<ID3D12Resource> readback;
ComPtr<ID3D12CommandAllocator> markerAllocator;
std::vector<ComPtr<ID3D12GraphicsCommandList>> markers,resolves;
ComPtr<ID3D12Fence> fence;
UINT64 timestampFrequency{};

bool Recording() noexcept { return phase.load(std::memory_order_relaxed)==1; }

TargetKey Key(ID3D12Resource* resource,bool depthOnly) {
    if(!resource) return {};
    const auto desc=resource->GetDesc();
    return {UINT(desc.Width),desc.Height,desc.Format,depthOnly};
}
void CountDraw(const void* list) {
    std::lock_guard lock(mutex);
    auto& stats=lists[list];
    ++stats.draws;
    if(stats.haveTarget) ++stats.targets[stats.current];
}

// The root signature's g_scene slot (b4, space 0), from its serialized blob.
SceneSlot FindSceneSlot(const void* blob,SIZE_T size) {
    SceneSlot slot;
    using DeserializeFn=HRESULT (WINAPI*)(LPCVOID,SIZE_T,REFIID,void**);
    static const auto deserialize=reinterpret_cast<DeserializeFn>(GetProcAddress(GetModuleHandleW(L"d3d12.dll"),"D3D12CreateVersionedRootSignatureDeserializer"));
    ComPtr<ID3D12VersionedRootSignatureDeserializer> reader;
    const D3D12_VERSIONED_ROOT_SIGNATURE_DESC* desc{};
    if(!deserialize || FAILED(deserialize(blob,size,IID_PPV_ARGS(&reader))) || FAILED(reader->GetRootSignatureDescAtVersion(D3D_ROOT_SIGNATURE_VERSION_1_1,&desc)) || !desc) return slot;
    const auto& root=desc->Desc_1_1;
    slot.params=root.NumParameters;
    for(UINT i=0;i<root.NumParameters;++i) {
        const auto& param=root.pParameters[i];
        if(param.ParameterType==D3D12_ROOT_PARAMETER_TYPE_CBV && param.Descriptor.ShaderRegister==4 && param.Descriptor.RegisterSpace==0) slot.cbv=int(i);
        if(param.ParameterType!=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE) continue;
        UINT offset{};
        for(UINT r=0;r<param.DescriptorTable.NumDescriptorRanges;++r) {
            const auto& range=param.DescriptorTable.pDescriptorRanges[r];
            if(range.OffsetInDescriptorsFromTableStart!=D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND) offset=range.OffsetInDescriptorsFromTableStart;
            const bool covers=range.RangeType==D3D12_DESCRIPTOR_RANGE_TYPE_CBV && range.RegisterSpace==0 && range.BaseShaderRegister<=4 &&
                              (range.NumDescriptors==UINT_MAX || 4<range.BaseShaderRegister+range.NumDescriptors);
            if(covers) { slot.table=int(i); slot.tableOffset=offset+4-range.BaseShaderRegister; }
            if(range.NumDescriptors!=UINT_MAX) offset+=range.NumDescriptors;
        }
    }
    return slot;
}
HRESULT STDMETHODCALLTYPE CreateRoot(ID3D12Device* device,UINT mask,const void* blob,SIZE_T size,REFIID riid,void** root) {
    const HRESULT result=realCreateRoot(device,mask,blob,size,riid,root);
    try {
        if(SUCCEEDED(result) && root && *root) {
            const auto slot=FindSceneSlot(blob,size);
            std::lock_guard lock(mutex);
            rootSlots[*root]=slot;
            if(logger && rootsLogged<48) { ++rootsLogged; logger("Frame map: root signature %p params=%u g_scene cbv=%d table=%d+%u",*root,slot.params,slot.cbv,slot.table,slot.tableOffset); }
        }
    } catch(...) { }
    return result;
}
HRESULT STDMETHODCALLTYPE Map(ID3D12Resource* resource,UINT subresource,const D3D12_RANGE* range,void** data) {
    const HRESULT result=realMap(resource,subresource,range,data);
    try {
        if(SUCCEEDED(result) && data && *data && !subresource) {
            const auto desc=resource->GetDesc();
            if(desc.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER) {
                const auto start=resource->GetGPUVirtualAddress();
                std::lock_guard lock(mutex);
                if(start) { mapped[start]={start,desc.Width,static_cast<const uint8_t*>(*data)}; ++mapsSeen; }
            }
        }
    } catch(...) { }
    return result;
}
void STDMETHODCALLTYPE SetGraphicsRoot(ID3D12GraphicsCommandList* list,ID3D12RootSignature* root) {
    if(Recording()) try { std::lock_guard lock(mutex); lists[list].graphicsRoot=root; } catch(...) { }
    realSetGraphicsRoot(list,root);
}
void STDMETHODCALLTYPE SetComputeRoot(ID3D12GraphicsCommandList* list,ID3D12RootSignature* root) {
    if(Recording()) try { std::lock_guard lock(mutex); lists[list].computeRoot=root; } catch(...) { }
    realSetComputeRoot(list,root);
}
void NoteCbv(ID3D12GraphicsCommandList* list,bool graphics,UINT param,D3D12_GPU_VIRTUAL_ADDRESS address) {
    std::lock_guard lock(mutex);
    auto& stats=lists[list];
    const auto found=rootSlots.find(graphics ? stats.graphicsRoot : stats.computeRoot);
    if(found==rootSlots.end() || found->second.cbv!=int(param)) { ++stats.otherRootBinds; return; }
    ++stats.sceneCbvBinds;
    if(stats.scenes.size()<8 && std::find(stats.scenes.begin(),stats.scenes.end(),address)==stats.scenes.end()) stats.scenes.push_back(address);
}
void NoteTable(ID3D12GraphicsCommandList* list,bool graphics,UINT param) {
    std::lock_guard lock(mutex);
    auto& stats=lists[list];
    const auto found=rootSlots.find(graphics ? stats.graphicsRoot : stats.computeRoot);
    if(found!=rootSlots.end() && found->second.table==int(param)) ++stats.sceneTableBinds;
}
void STDMETHODCALLTYPE SetGraphicsCbv(ID3D12GraphicsCommandList* list,UINT param,D3D12_GPU_VIRTUAL_ADDRESS address) {
    if(Recording()) try { NoteCbv(list,true,param,address); } catch(...) { }
    realSetGraphicsCbv(list,param,address);
}
void STDMETHODCALLTYPE SetComputeCbv(ID3D12GraphicsCommandList* list,UINT param,D3D12_GPU_VIRTUAL_ADDRESS address) {
    if(Recording()) try { NoteCbv(list,false,param,address); } catch(...) { }
    realSetComputeCbv(list,param,address);
}
void STDMETHODCALLTYPE SetGraphicsTable(ID3D12GraphicsCommandList* list,UINT param,D3D12_GPU_DESCRIPTOR_HANDLE table) {
    if(Recording()) try { NoteTable(list,true,param); } catch(...) { }
    realSetGraphicsTable(list,param,table);
}
void STDMETHODCALLTYPE SetComputeTable(ID3D12GraphicsCommandList* list,UINT param,D3D12_GPU_DESCRIPTOR_HANDLE table) {
    if(Recording()) try { NoteTable(list,false,param); } catch(...) { }
    realSetComputeTable(list,param,table);
}
// A bound g_scene's camera at submission (the game has written it by then). Caller holds the mutex.
bool ReadCamera(D3D12_GPU_VIRTUAL_ADDRESS address,SceneCamera& camera) {
    auto found=mapped.upper_bound(address);
    if(found==mapped.begin()) return false;
    --found;
    const auto& range=found->second;
    if(address<range.start || address+912>range.start+range.size) return false;
    const uint8_t* base=range.cpu+(address-range.start);
    float position[4]{},nearFar[4]{};
    memcpy(position,base+880,sizeof position); memcpy(nearFar,base+896,sizeof nearFar);
    camera={position[0],position[1],position[2],nearFar[0],nearFar[1]};
    return true;
}

void STDMETHODCALLTYPE CreateRtv(ID3D12Device* device,ID3D12Resource* resource,const void* desc,D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    realCreateRtv(device,resource,desc,handle);
    try { std::lock_guard lock(mutex); views[handle.ptr]=resource; } catch(...) { }
}
void STDMETHODCALLTYPE CreateDsv(ID3D12Device* device,ID3D12Resource* resource,const void* desc,D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    realCreateDsv(device,resource,desc,handle);
    try { std::lock_guard lock(mutex); views[handle.ptr]=resource; } catch(...) { }
}
void STDMETHODCALLTYPE Draw(ID3D12GraphicsCommandList* list,UINT a,UINT b,UINT c,UINT d) {
    if(Recording()) try { CountDraw(list); } catch(...) { }
    realDraw(list,a,b,c,d);
}
void STDMETHODCALLTYPE DrawIndexed(ID3D12GraphicsCommandList* list,UINT a,UINT b,UINT c,INT d,UINT e) {
    if(Recording()) try { CountDraw(list); } catch(...) { }
    realDrawIndexed(list,a,b,c,d,e);
}
void STDMETHODCALLTYPE Dispatch(ID3D12GraphicsCommandList* list,UINT x,UINT y,UINT z) {
    if(Recording()) try { std::lock_guard lock(mutex); ++lists[list].dispatches; } catch(...) { }
    realDispatch(list,x,y,z);
}
void STDMETHODCALLTYPE Indirect(ID3D12GraphicsCommandList* list,ID3D12CommandSignature* signature,UINT count,ID3D12Resource* arguments,UINT64 offset,ID3D12Resource* counts,UINT64 countOffset) {
    if(Recording()) try { std::lock_guard lock(mutex); ++lists[list].indirect; } catch(...) { }
    realIndirect(list,signature,count,arguments,offset,counts,countOffset);
}
void STDMETHODCALLTYPE SetTargets(ID3D12GraphicsCommandList* list,UINT count,const D3D12_CPU_DESCRIPTOR_HANDLE* targets,BOOL single,const D3D12_CPU_DESCRIPTOR_HANDLE* depth) {
    if(Recording()) try {
        std::lock_guard lock(mutex);
        auto& stats=lists[list];
        ++stats.binds;
        ID3D12Resource* resource{}; bool depthOnly{};
        if(count && targets) { const auto found=views.find(targets[0].ptr); if(found!=views.end()) resource=found->second; }
        else if(depth) { const auto found=views.find(depth->ptr); if(found!=views.end()) { resource=found->second; depthOnly=true; } }
        stats.haveTarget=resource!=nullptr;
        if(resource) stats.current=Key(resource,depthOnly);
    } catch(...) { }
    realSetTargets(list,count,targets,single,depth);
}
void STDMETHODCALLTYPE Execute(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList* const* commandLists) {
    if(!Recording()) { realExecute(queue,count,commandLists); return; }
    bool timed{}; unsigned slot{};
    try {
        std::lock_guard lock(mutex);
        Submission submission{frame.load(),submissionInFrame,queue,false,{}};
        timed=queue==gameQueue && submissionInFrame<MaxSubmissions && submission.frame<Frames;
        if(queue==gameQueue) ++submissionInFrame;
        submission.timed=timed;
        for(UINT i=0;i<count;++i) {
            auto found=lists.find(commandLists[i]);
            submission.lists.push_back(found!=lists.end() ? found->second : ListStats{});
            if(found!=lists.end()) lists.erase(found); // a list is recorded again before its next execution
            for(const auto address:submission.lists.back().scenes) {
                SceneCamera camera;
                if(!ReadCamera(address,camera)) { ++submission.unreadable; continue; }
                const bool known=std::any_of(submission.cameras.begin(),submission.cameras.end(),[&](const SceneCamera& c) {
                    return c.x==camera.x && c.y==camera.y && c.z==camera.z && c.nearValue==camera.nearValue && c.farValue==camera.farValue; });
                if(!known && submission.cameras.size()<12) submission.cameras.push_back(camera);
            }
        }
        slot=submission.frame*SlotsPerFrame+submission.index*2;
        submissions.push_back(std::move(submission));
    } catch(...) { timed=false; }
    if(timed) { ID3D12CommandList* before[]={markers[slot].Get()}; realExecute(queue,1,before); }
    realExecute(queue,count,commandLists);
    if(timed) { ID3D12CommandList* after[]={markers[slot+1].Get()}; realExecute(queue,1,after); }
}

bool Hook(void* target,void* detour,void** original) {
    return MH_CreateHook(target,detour,original)==MH_OK && MH_EnableHook(target)==MH_OK;
}

const char* FormatName(DXGI_FORMAT format) {
    switch(format) {
    case DXGI_FORMAT_R8G8B8A8_UNORM: return "RGBA8"; case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return "RGBA8s";
    case DXGI_FORMAT_R11G11B10_FLOAT: return "R11G11B10"; case DXGI_FORMAT_R16G16B16A16_FLOAT: return "RGBA16F";
    case DXGI_FORMAT_R10G10B10A2_UNORM: return "RGB10A2"; case DXGI_FORMAT_R32_TYPELESS: return "R32"; case DXGI_FORMAT_D32_FLOAT: return "D32";
    case DXGI_FORMAT_R24G8_TYPELESS: return "R24G8"; case DXGI_FORMAT_D24_UNORM_S8_UINT: return "D24S8"; case DXGI_FORMAT_R32G8X24_TYPELESS: return "R32G8X24";
    case DXGI_FORMAT_R16_FLOAT: return "R16F"; case DXGI_FORMAT_R16G16_FLOAT: return "RG16F"; case DXGI_FORMAT_R8_UNORM: return "R8";
    case DXGI_FORMAT_R8G8_UNORM: return "RG8"; case DXGI_FORMAT_R32_FLOAT: return "R32F"; case DXGI_FORMAT_R16_UNORM: return "R16";
    default: return nullptr;
    }
}

void Report() {
    // Timestamps of the recorded frames: wait for the GPU, then read them back.
    std::vector<UINT64> stamps(Frames*SlotsPerFrame);
    const UINT64 done=1;
    if(SUCCEEDED(gameQueue->Signal(fence.Get(),done))) {
        const HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if(event && SUCCEEDED(fence->SetEventOnCompletion(done,event))) WaitForSingleObject(event,5000);
        if(event) CloseHandle(event);
        void* data{};
        const D3D12_RANGE range{0,stamps.size()*sizeof(UINT64)};
        if(SUCCEEDED(readback->Map(0,&range,&data)) && data) { memcpy(stamps.data(),data,range.End); const D3D12_RANGE none{0,0}; readback->Unmap(0,&none); }
    }
    std::vector<Submission> recorded;
    { std::lock_guard lock(mutex); recorded=submissions; }
    const double toMs=timestampFrequency ? 1000.0/double(timestampFrequency) : 0;
    logger("Frame map: %zu submissions over %u frames (timestamps on the game queue, %llu Hz)",recorded.size(),Frames,static_cast<unsigned long long>(timestampFrequency));
    { std::lock_guard lock(mutex); logger("Frame map: root signatures=%zu mapped buffers=%zu (maps seen %u)",rootSlots.size(),mapped.size(),mapsSeen); }
    unsigned lines{};
    for(const auto& s:recorded) {
        if(lines>=700) break;
        double gpu{}, gapBefore{};
        if(s.timed && s.frame<Frames) {
            const auto base=s.frame*SlotsPerFrame+s.index*2;
            if(stamps[base] && stamps[base+1]>=stamps[base]) gpu=double(stamps[base+1]-stamps[base])*toMs;
            if(s.index && stamps[base] && stamps[base-1] && stamps[base]>=stamps[base-1]) gapBefore=double(stamps[base]-stamps[base-1])*toMs;
        }
        unsigned draws{},dispatches{},indirect{},sceneCbv{},sceneTable{},otherRoot{};
        std::map<TargetKey,unsigned> targets;
        for(const auto& list:s.lists) {
            draws+=list.draws; dispatches+=list.dispatches; indirect+=list.indirect;
            sceneCbv+=list.sceneCbvBinds; sceneTable+=list.sceneTableBinds; otherRoot+=list.otherRootBinds;
            for(const auto& [key,count]:list.targets) targets[key]+=count;
        }
        std::string text;
        std::vector<std::pair<unsigned,TargetKey>> ordered;
        for(const auto& [key,count]:targets) ordered.push_back({count,key});
        std::sort(ordered.rbegin(),ordered.rend());
        for(size_t i=0;i<ordered.size() && i<6;++i) {
            const auto& [count,key]=ordered[i];
            const auto& [w,h,f,depth]=key;
            char item[96]{};
            const char* name=FormatName(f);
            if(name) std::snprintf(item,sizeof(item)," %ux%u%s%s:%u",w,h,depth ? "/depth-" : "/",name,count);
            else std::snprintf(item,sizeof(item)," %ux%u%s%u:%u",w,h,depth ? "/depth-" : "/f",unsigned(f),count);
            text+=item;
        }
        logger("  f=%u sub=%u queue=%s lists=%zu gpu_ms=%.3f gap_ms=%.3f draws=%u dispatches=%u indirect=%u targets%s",s.frame,s.index,
               s.queue==gameQueue ? "game" : "other",s.lists.size(),gpu,gapBefore,draws,dispatches,indirect,text.c_str());
        ++lines;
        if(sceneCbv || sceneTable || !s.cameras.empty()) {
            std::string cameras;
            for(const auto& c:s.cameras) {
                char item[96]{};
                std::snprintf(item,sizeof(item)," (%.2f,%.2f,%.2f n=%.3g f=%.6g)",c.x,c.y,c.z,c.nearValue,c.farValue);
                cameras+=item;
            }
            logger("    g_scene root_cbv_binds=%u table_binds=%u other_root_cbv=%u unreadable=%u cameras:%s",sceneCbv,sceneTable,otherRoot,s.unreadable,cameras.c_str());
            ++lines;
        }
    }
}
}

bool Requested() noexcept {
    wchar_t value[16]{};
    return GetEnvironmentVariableW(L"F12020VR_RESEARCH_FRAMEMAP",value,16)>0;
}

void Install(ID3D12Device* device,ID3D12CommandQueue* queue,IDXGISwapChain*,Logger log) noexcept {
    static std::once_flag once;
    try {
        std::call_once(once,[&] {
            logger=log; gameQueue=queue;
            wchar_t value[16]{};
            GetEnvironmentVariableW(L"F12020VR_RESEARCH_FRAMEMAP",value,16);
            startAt=static_cast<ULONGLONG>(std::wcstoul(value,nullptr,10))*1000;
            // Timestamp markers and per-frame resolves, recorded once.
            D3D12_QUERY_HEAP_DESC heap{}; heap.Type=D3D12_QUERY_HEAP_TYPE_TIMESTAMP; heap.Count=Frames*SlotsPerFrame;
            D3D12_HEAP_PROPERTIES readbackHeap{}; readbackHeap.Type=D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC buffer{}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width=heap.Count*sizeof(UINT64);
            buffer.Height=1; buffer.DepthOrArraySize=1; buffer.MipLevels=1; buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            bool ok=SUCCEEDED(device->CreateQueryHeap(&heap,IID_PPV_ARGS(&queries))) &&
                    SUCCEEDED(device->CreateCommittedResource(&readbackHeap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback))) &&
                    SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&markerAllocator))) &&
                    SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))) &&
                    SUCCEEDED(queue->GetTimestampFrequency(&timestampFrequency));
            for(UINT slot=0;ok && slot<heap.Count;++slot) {
                ComPtr<ID3D12GraphicsCommandList> list;
                ok=SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,markerAllocator.Get(),nullptr,IID_PPV_ARGS(&list)));
                if(ok) { list->EndQuery(queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,slot); ok=SUCCEEDED(list->Close()); markers.push_back(list); }
            }
            for(UINT f=0;ok && f<Frames;++f) {
                ComPtr<ID3D12GraphicsCommandList> list;
                ok=SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,markerAllocator.Get(),nullptr,IID_PPV_ARGS(&list)));
                if(ok) {
                    list->ResolveQueryData(queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,f*SlotsPerFrame,SlotsPerFrame,readback.Get(),UINT64(f)*SlotsPerFrame*sizeof(UINT64));
                    ok=SUCCEEDED(list->Close()); resolves.push_back(list);
                }
            }
            const auto initialized=MH_Initialize();
            ok=ok && (initialized==MH_OK || initialized==MH_ERROR_ALREADY_INITIALIZED);
            if(ok) {
                auto** deviceTable=*reinterpret_cast<void***>(device);
                ok=Hook(deviceTable[16],reinterpret_cast<void*>(&CreateRoot),reinterpret_cast<void**>(&realCreateRoot)) &&
                   Hook((*reinterpret_cast<void***>(readback.Get()))[8],reinterpret_cast<void*>(&Map),reinterpret_cast<void**>(&realMap)) &&
                   Hook(deviceTable[20],reinterpret_cast<void*>(&CreateRtv),reinterpret_cast<void**>(&realCreateRtv)) &&
                   Hook(deviceTable[21],reinterpret_cast<void*>(&CreateDsv),reinterpret_cast<void**>(&realCreateDsv)) &&
                   Hook((*reinterpret_cast<void***>(queue))[10],reinterpret_cast<void*>(&Execute),reinterpret_cast<void**>(&realExecute));
                auto** table=*reinterpret_cast<void***>(markers[0].Get());
                ok=ok && Hook(table[12],reinterpret_cast<void*>(&Draw),reinterpret_cast<void**>(&realDraw)) &&
                   Hook(table[13],reinterpret_cast<void*>(&DrawIndexed),reinterpret_cast<void**>(&realDrawIndexed)) &&
                   Hook(table[14],reinterpret_cast<void*>(&Dispatch),reinterpret_cast<void**>(&realDispatch)) &&
                   Hook(table[29],reinterpret_cast<void*>(&SetComputeRoot),reinterpret_cast<void**>(&realSetComputeRoot)) &&
                   Hook(table[30],reinterpret_cast<void*>(&SetGraphicsRoot),reinterpret_cast<void**>(&realSetGraphicsRoot)) &&
                   Hook(table[31],reinterpret_cast<void*>(&SetComputeTable),reinterpret_cast<void**>(&realSetComputeTable)) &&
                   Hook(table[32],reinterpret_cast<void*>(&SetGraphicsTable),reinterpret_cast<void**>(&realSetGraphicsTable)) &&
                   Hook(table[37],reinterpret_cast<void*>(&SetComputeCbv),reinterpret_cast<void**>(&realSetComputeCbv)) &&
                   Hook(table[38],reinterpret_cast<void*>(&SetGraphicsCbv),reinterpret_cast<void**>(&realSetGraphicsCbv)) &&
                   Hook(table[46],reinterpret_cast<void*>(&SetTargets),reinterpret_cast<void**>(&realSetTargets)) &&
                   Hook(table[59],reinterpret_cast<void*>(&Indirect),reinterpret_cast<void**>(&realIndirect));
            }
            HMODULE pinned{};
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&Execute),&pinned);
            log("Frame map installed=%u maps %u frames at %llu s",unsigned(ok),Frames,static_cast<unsigned long long>(startAt/1000));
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
            { std::lock_guard lock(mutex); lists.clear(); submissions.clear(); submissionInFrame=0; }
            frame.store(0); phase.store(1);
            logger("Frame map: recording");
            return;
        }
        // The frame just finished: resolve its timestamps, then start the next.
        const unsigned finished=frame.load();
        if(finished<Frames) { ID3D12CommandList* resolve[]={resolves[finished].Get()}; realExecute(gameQueue,1,resolve); }
        { std::lock_guard lock(mutex); submissionInFrame=0; }
        if(finished+1>=Frames) { phase.store(2); Report(); }
        else frame.store(finished+1);
    } catch(...) { }
}
}
