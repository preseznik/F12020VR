#include "scene_constants.h"
#include <MinHook.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <map>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

namespace f12020vr::sceneconstants {
namespace {
using Microsoft::WRL::ComPtr;
using CreateRootFn=HRESULT (STDMETHODCALLTYPE*)(ID3D12Device*,UINT,const void*,SIZE_T,REFIID,void**);
using CreateCbvFn=void (STDMETHODCALLTYPE*)(ID3D12Device*,const D3D12_CONSTANT_BUFFER_VIEW_DESC*,D3D12_CPU_DESCRIPTOR_HANDLE);
using CopySimpleFn=void (STDMETHODCALLTYPE*)(ID3D12Device*,UINT,D3D12_CPU_DESCRIPTOR_HANDLE,D3D12_CPU_DESCRIPTOR_HANDLE,D3D12_DESCRIPTOR_HEAP_TYPE);
using CopyRangesFn=void (STDMETHODCALLTYPE*)(ID3D12Device*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,const UINT*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,const UINT*,D3D12_DESCRIPTOR_HEAP_TYPE);
using SetHeapsFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,ID3D12DescriptorHeap* const*);
using SetRootFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12RootSignature*);
using SetTableFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,D3D12_GPU_DESCRIPTOR_HANDLE);
using MapFn=HRESULT (STDMETHODCALLTYPE*)(ID3D12Resource*,UINT,const D3D12_RANGE*,void**);
using SetCbvFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,D3D12_GPU_VIRTUAL_ADDRESS);
CreateRootFn realCreateRoot{};
CreateCbvFn realCreateCbv{};
CopySimpleFn realCopySimple{};
CopyRangesFn realCopyRanges{};
SetHeapsFn realSetHeaps{};
SetRootFn realSetGraphicsRoot{},realSetComputeRoot{};
SetTableFn realSetGraphicsTable{},realSetComputeTable{};
MapFn realMap{};
SetCbvFn realSetGraphicsCbv{},realSetComputeCbv{};

constexpr unsigned MaxScenes=8;
// Where a root signature takes g_scene: a descriptor table parameter and the descriptor's offset in it.
struct SceneSlot { int table=-1; UINT offset{}; int cbv=-1; };
std::shared_mutex rootMutex;
std::unordered_map<const void*,SceneSlot> rootSlots;
std::atomic<unsigned> rootCount{},sceneRootCount{},cbvRootCount{};
std::atomic<unsigned> cbvBinds{};
// Constant buffer views of g_scene's size (4128 bytes, 4352 aligned): CPU descriptor handle -> buffer address.
std::shared_mutex viewMutex;
struct View { D3D12_GPU_VIRTUAL_ADDRESS address{}; UINT size{}; };
std::unordered_map<SIZE_T,View> sceneViews;
// The other way: buffer address -> the descriptors whose view shows it.
std::unordered_map<D3D12_GPU_VIRTUAL_ADDRESS,std::vector<SIZE_T>> handlesOf;
// viewMutex held for both.
void SetView(SIZE_T handle,const View& view) {
    auto& slot=sceneViews[handle];
    if(slot.address==view.address && slot.size==view.size) return;
    if(slot.address) {
        auto old=handlesOf.find(slot.address);
        if(old!=handlesOf.end()) { std::erase(old->second,handle); if(old->second.empty()) handlesOf.erase(old); }
    }
    slot=view;
    auto& handles=handlesOf[view.address];
    if(handles.size()<64) handles.push_back(handle);
}
void EraseView(SIZE_T handle) {
    const auto found=sceneViews.find(handle);
    if(found==sceneViews.end()) return;
    auto old=handlesOf.find(found->second.address);
    if(old!=handlesOf.end()) { std::erase(old->second,handle); if(old->second.empty()) handlesOf.erase(old); }
    sceneViews.erase(found);
}
ID3D12Device* trackedDevice{};
UINT descriptorSize{};
// Shader-visible CBV/SRV/UAV heaps (a table's GPU handle -> the descriptor's CPU handle).
struct VisibleHeap { const void* heap{}; UINT64 gpuStart{}; SIZE_T cpuStart{}; UINT count{}; };
std::shared_mutex heapMutex;
std::vector<VisibleHeap> heaps;
// Mapped buffers: start address -> size, CPU pointer and the buffer (not held: a bound buffer is alive while it is bound).
struct Mapped { UINT64 size{}; uint8_t* cpu{}; ID3D12Resource* resource{}; };
std::shared_mutex mapMutex;
std::map<D3D12_GPU_VIRTUAL_ADDRESS,Mapped> mapped;
// Each list's g_scene binds since its reset.
struct ListScenes { std::array<SceneBind,MaxScenes> scenes{}; unsigned count{}; };
std::mutex listMutex;
std::unordered_map<const void*,ListScenes> listScenes;
std::atomic<unsigned> resolved{},binds{};
// Diagnostics: why a bind was not resolved (no known heap; no tracked view), and the last smaller view seen there.
std::atomic<unsigned> noHeap{},noView{},smallView{},smallSize{};
std::unordered_map<SIZE_T,UINT> otherViews; // CPU handle -> size of a constant buffer view under g_scene's size (viewMutex)
// Per recording thread: the list it records and its roots' g_scene slots (no lock on the common table binds).
struct ThreadRoots { const void* list{}; SceneSlot graphics,compute; };
thread_local ThreadRoots threadRoots;
Logger logger{};

SceneSlot FindSceneSlot(const void* blob,SIZE_T size) {
    SceneSlot slot;
    using DeserializeFn=HRESULT (WINAPI*)(LPCVOID,SIZE_T,REFIID,void**);
    static const auto deserialize=reinterpret_cast<DeserializeFn>(GetProcAddress(GetModuleHandleW(L"d3d12.dll"),"D3D12CreateVersionedRootSignatureDeserializer"));
    ComPtr<ID3D12VersionedRootSignatureDeserializer> reader;
    const D3D12_VERSIONED_ROOT_SIGNATURE_DESC* desc{};
    if(!deserialize || FAILED(deserialize(blob,size,IID_PPV_ARGS(&reader))) || FAILED(reader->GetRootSignatureDescAtVersion(D3D_ROOT_SIGNATURE_VERSION_1_1,&desc)) || !desc) return slot;
    const auto& root=desc->Desc_1_1;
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
            if(covers) { slot.table=int(i); slot.offset=offset+4-range.BaseShaderRegister; }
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
            ++rootCount; if(slot.table>=0) ++sceneRootCount; if(slot.cbv>=0) ++cbvRootCount;
            std::unique_lock lock(rootMutex);
            rootSlots[*root]=slot; // an address freed and reused gets the new root's slot
        }
    } catch(...) { }
    return result;
}
void STDMETHODCALLTYPE CreateCbv(ID3D12Device* device,const D3D12_CONSTANT_BUFFER_VIEW_DESC* desc,D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    realCreateCbv(device,desc,handle);
    try {
        const bool scene=desc && desc->SizeInBytes>=4128; // g_scene's 4128 bytes, or a view over more
        std::unique_lock lock(viewMutex);
        if(scene) { SetView(handle.ptr,{desc->BufferLocation,desc->SizeInBytes}); otherViews.erase(handle.ptr); }
        else { if(!sceneViews.empty()) EraseView(handle.ptr); if(desc) otherViews[handle.ptr]=desc->SizeInBytes; }
    } catch(...) { }
}
// A copy carries a g_scene view to its destination, and replaces whatever view was there.
void CopyViews(SIZE_T target,SIZE_T source,UINT count) {
    {
        std::shared_lock lock(viewMutex);
        bool touches{};
        for(UINT i=0;i<count && !touches;++i)
            touches=sceneViews.count(source+SIZE_T(i)*descriptorSize) || sceneViews.count(target+SIZE_T(i)*descriptorSize);
        if(!touches) return;
    }
    std::unique_lock lock(viewMutex);
    for(UINT i=0;i<count;++i) {
        const auto found=sceneViews.find(source+SIZE_T(i)*descriptorSize);
        if(found!=sceneViews.end()) { const auto view=found->second; SetView(target+SIZE_T(i)*descriptorSize,view); }
        else EraseView(target+SIZE_T(i)*descriptorSize);
    }
}
void STDMETHODCALLTYPE CopySimple(ID3D12Device* device,UINT count,D3D12_CPU_DESCRIPTOR_HANDLE target,D3D12_CPU_DESCRIPTOR_HANDLE source,D3D12_DESCRIPTOR_HEAP_TYPE type) {
    realCopySimple(device,count,target,source,type);
    if(type==D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) try { CopyViews(target.ptr,source.ptr,count); } catch(...) { }
}
void STDMETHODCALLTYPE CopyRanges(ID3D12Device* device,UINT targetRanges,const D3D12_CPU_DESCRIPTOR_HANDLE* targetStarts,const UINT* targetSizes,
                                  UINT sourceRanges,const D3D12_CPU_DESCRIPTOR_HANDLE* sourceStarts,const UINT* sourceSizes,D3D12_DESCRIPTOR_HEAP_TYPE type) {
    realCopyRanges(device,targetRanges,targetStarts,targetSizes,sourceRanges,sourceStarts,sourceSizes,type);
    if(type!=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV || !targetStarts || !sourceStarts) return;
    try {
        // Both sides are one flat sequence of descriptors, walked together.
        UINT t=0,s=0,tOffset=0,sOffset=0;
        while(t<targetRanges && s<sourceRanges) {
            const UINT tSize=targetSizes ? targetSizes[t] : 1,sSize=sourceSizes ? sourceSizes[s] : 1;
            const UINT run=std::min(tSize-tOffset,sSize-sOffset);
            if(run) CopyViews(targetStarts[t].ptr+SIZE_T(tOffset)*descriptorSize,sourceStarts[s].ptr+SIZE_T(sOffset)*descriptorSize,run);
            tOffset+=run; sOffset+=run;
            if(tOffset>=tSize) { ++t; tOffset=0; }
            if(sOffset>=sSize) { ++s; sOffset=0; }
        }
    } catch(...) { }
}
void STDMETHODCALLTYPE SetHeaps(ID3D12GraphicsCommandList* list,UINT count,ID3D12DescriptorHeap* const* values) {
    try {
        for(UINT i=0;values && i<count;++i) {
            if(!values[i]) continue;
            {
                std::shared_lock lock(heapMutex);
                if(std::any_of(heaps.begin(),heaps.end(),[&](const VisibleHeap& h) { return h.heap==values[i]; })) continue;
            }
            const auto desc=values[i]->GetDesc();
            if(desc.Type!=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV || !(desc.Flags&D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE)) continue;
            std::unique_lock lock(heapMutex);
            if(heaps.size()<64) heaps.push_back({values[i],values[i]->GetGPUDescriptorHandleForHeapStart().ptr,values[i]->GetCPUDescriptorHandleForHeapStart().ptr,desc.NumDescriptors});
        }
    } catch(...) { }
    realSetHeaps(list,count,values);
}
SceneSlot SlotOf(const void* root) {
    std::shared_lock lock(rootMutex);
    const auto found=rootSlots.find(root);
    return found!=rootSlots.end() ? found->second : SceneSlot{};
}
ThreadRoots& RootsOf(const void* list) {
    auto& roots=threadRoots;
    if(roots.list!=list) roots={list,{},{}};
    return roots;
}
void STDMETHODCALLTYPE SetGraphicsRoot(ID3D12GraphicsCommandList* list,ID3D12RootSignature* root) {
    try { RootsOf(list).graphics=SlotOf(root); } catch(...) { }
    realSetGraphicsRoot(list,root);
}
void STDMETHODCALLTYPE SetComputeRoot(ID3D12GraphicsCommandList* list,ID3D12RootSignature* root) {
    try { RootsOf(list).compute=SlotOf(root); } catch(...) { }
    realSetComputeRoot(list,root);
}
// A table at the root's g_scene slot: its descriptor's view, remembered for the list.
void Resolve(const void* list,const SceneSlot& slot,D3D12_GPU_DESCRIPTOR_HANDLE table) {
    ++binds;
    const UINT64 gpu=table.ptr+UINT64(slot.offset)*descriptorSize;
    SIZE_T cpu{};
    {
        std::shared_lock lock(heapMutex);
        for(const auto& heap:heaps)
            if(gpu>=heap.gpuStart && gpu<heap.gpuStart+UINT64(heap.count)*descriptorSize) { cpu=heap.cpuStart+SIZE_T(gpu-heap.gpuStart); break; }
    }
    if(!cpu) { ++noHeap; return; }
    View view;
    {
        std::shared_lock lock(viewMutex);
        const auto found=sceneViews.find(cpu);
        if(found==sceneViews.end()) {
            ++noView;
            const auto other=otherViews.find(cpu);
            if(other!=otherViews.end()) { ++smallView; smallSize.store(other->second); }
            return;
        }
        view=found->second;
    }
    ++resolved;
    std::lock_guard lock(listMutex);
    auto& scenes=listScenes[list];
    const auto end=scenes.scenes.begin()+scenes.count;
    if(scenes.count<MaxScenes && std::none_of(scenes.scenes.begin(),end,[&](const SceneBind& b) { return b.address==view.address && b.descriptor==cpu; }))
        scenes.scenes[scenes.count++]={view.address,cpu,view.size};
}
void STDMETHODCALLTYPE SetGraphicsTable(ID3D12GraphicsCommandList* list,UINT param,D3D12_GPU_DESCRIPTOR_HANDLE table) {
    try { const auto& roots=RootsOf(list); if(roots.graphics.table==int(param)) Resolve(list,roots.graphics,table); } catch(...) { }
    realSetGraphicsTable(list,param,table);
}
void STDMETHODCALLTYPE SetComputeTable(ID3D12GraphicsCommandList* list,UINT param,D3D12_GPU_DESCRIPTOR_HANDLE table) {
    try { const auto& roots=RootsOf(list); if(roots.compute.table==int(param)) Resolve(list,roots.compute,table); } catch(...) { }
    realSetComputeTable(list,param,table);
}
// Diagnostics: g_scene bound as a root constant buffer view (an address baked into the list).
void STDMETHODCALLTYPE SetGraphicsCbv(ID3D12GraphicsCommandList* list,UINT param,D3D12_GPU_VIRTUAL_ADDRESS address) {
    try { if(RootsOf(list).graphics.cbv==int(param)) ++cbvBinds; } catch(...) { }
    realSetGraphicsCbv(list,param,address);
}
void STDMETHODCALLTYPE SetComputeCbv(ID3D12GraphicsCommandList* list,UINT param,D3D12_GPU_VIRTUAL_ADDRESS address) {
    try { if(RootsOf(list).compute.cbv==int(param)) ++cbvBinds; } catch(...) { }
    realSetComputeCbv(list,param,address);
}
HRESULT STDMETHODCALLTYPE Map(ID3D12Resource* resource,UINT subresource,const D3D12_RANGE* range,void** data) {
    const HRESULT result=realMap(resource,subresource,range,data);
    try {
        if(SUCCEEDED(result) && data && *data && !subresource) {
            const auto desc=resource->GetDesc();
            if(desc.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER && desc.Width>=4128) {
                const auto start=resource->GetGPUVirtualAddress();
                std::unique_lock lock(mapMutex);
                if(start) mapped[start]={desc.Width,static_cast<uint8_t*>(*data),resource};
            }
        }
    } catch(...) { }
    return result;
}

bool SafeCopy(void* target,const void* source,size_t size) noexcept {
    __try { memcpy(target,source,size); return true; } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint8_t* Locate(D3D12_GPU_VIRTUAL_ADDRESS address,size_t size) {
    std::shared_lock lock(mapMutex);
    auto found=mapped.upper_bound(address);
    if(found==mapped.begin()) return nullptr;
    --found;
    if(address<found->first || address+size>found->first+found->second.size) return nullptr;
    return found->second.cpu+(address-found->first);
}
bool Hook(void* function,void* detour,void** original) {
    return MH_CreateHook(function,detour,original)==MH_OK && MH_EnableHook(function)==MH_OK;
}

using CreateDeviceFn=HRESULT (WINAPI*)(IUnknown*,D3D_FEATURE_LEVEL,REFIID,void**);
CreateDeviceFn realCreateDevice{};
HRESULT WINAPI CreateDevice(IUnknown* adapter,D3D_FEATURE_LEVEL level,REFIID riid,void** device) {
    const HRESULT result=realCreateDevice(adapter,level,riid,device);
    try {
        ComPtr<ID3D12Device> created;
        if(SUCCEEDED(result) && device && *device && SUCCEEDED(static_cast<IUnknown*>(*device)->QueryInterface(IID_PPV_ARGS(&created))))
            Install(created.Get(),logger);
    } catch(...) { }
    return result;
}
}

bool InstallAtDeviceCreation(Logger log) noexcept {
    try {
        logger=log;
        const auto initialized=MH_Initialize();
        if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) return false;
        const HMODULE d3d12=LoadLibraryW(L"d3d12.dll");
        void* create=d3d12 ? reinterpret_cast<void*>(GetProcAddress(d3d12,"D3D12CreateDevice")) : nullptr;
        const bool hooked=create && Hook(create,reinterpret_cast<void*>(&CreateDevice),reinterpret_cast<void**>(&realCreateDevice));
        if(log) log("Scene constants tracking waits for the device=%u",unsigned(hooked));
        return hooked;
    } catch(...) { return false; }
}

bool Install(ID3D12Device* device,Logger log) noexcept {
    static std::once_flag once;
    static bool installed{};
    // Redirect writes views with the latest device given: the swapchain queue's (hud_redirect) replaces the first one
    // D3D12CreateDevice made, which may be a probe the game released.
    trackedDevice=device;
    try {
        std::call_once(once,[&] {
            if(log) logger=log;
            descriptorSize=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            // Every buffer resource shares the runtime's vtable: take it from a small upload buffer of our own.
            D3D12_HEAP_PROPERTIES upload{}; upload.Type=D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC buffer{}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width=256; buffer.Height=1; buffer.DepthOrArraySize=1;
            buffer.MipLevels=1; buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            ComPtr<ID3D12Resource> probe;
            ComPtr<ID3D12CommandAllocator> allocator; ComPtr<ID3D12GraphicsCommandList> list;
            if(FAILED(device->CreateCommittedResource(&upload,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&probe))) ||
               FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))) ||
               FAILED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)))) return;
            list->Close();
            const auto initialized=MH_Initialize();
            if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) return;
            auto** deviceTable=*reinterpret_cast<void***>(device);
            auto** listTable=*reinterpret_cast<void***>(list.Get());
            installed=Hook(deviceTable[16],reinterpret_cast<void*>(&CreateRoot),reinterpret_cast<void**>(&realCreateRoot)) &&
                      Hook(deviceTable[17],reinterpret_cast<void*>(&CreateCbv),reinterpret_cast<void**>(&realCreateCbv)) &&
                      Hook(deviceTable[23],reinterpret_cast<void*>(&CopyRanges),reinterpret_cast<void**>(&realCopyRanges)) &&
                      Hook(deviceTable[24],reinterpret_cast<void*>(&CopySimple),reinterpret_cast<void**>(&realCopySimple)) &&
                      Hook((*reinterpret_cast<void***>(probe.Get()))[8],reinterpret_cast<void*>(&Map),reinterpret_cast<void**>(&realMap)) &&
                      Hook(listTable[28],reinterpret_cast<void*>(&SetHeaps),reinterpret_cast<void**>(&realSetHeaps)) &&
                      Hook(listTable[29],reinterpret_cast<void*>(&SetComputeRoot),reinterpret_cast<void**>(&realSetComputeRoot)) &&
                      Hook(listTable[30],reinterpret_cast<void*>(&SetGraphicsRoot),reinterpret_cast<void**>(&realSetGraphicsRoot)) &&
                      Hook(listTable[31],reinterpret_cast<void*>(&SetComputeTable),reinterpret_cast<void**>(&realSetComputeTable)) &&
                      Hook(listTable[32],reinterpret_cast<void*>(&SetGraphicsTable),reinterpret_cast<void**>(&realSetGraphicsTable)) &&
                      Hook(listTable[37],reinterpret_cast<void*>(&SetComputeCbv),reinterpret_cast<void**>(&realSetComputeCbv)) &&
                      Hook(listTable[38],reinterpret_cast<void*>(&SetGraphicsCbv),reinterpret_cast<void**>(&realSetGraphicsCbv));
            if(log) log("Scene constants tracking installed=%u",unsigned(installed));
        });
    } catch(...) { }
    return installed;
}

void ListReset(const void* list) noexcept {
    try { std::lock_guard lock(listMutex); listScenes.erase(list); } catch(...) { }
}
unsigned ListScenes(const void* list,SceneBind* scenes,unsigned max) noexcept {
    try {
        std::lock_guard lock(listMutex);
        const auto found=listScenes.find(list);
        if(found==listScenes.end()) return 0;
        const unsigned count=std::min(max,found->second.count);
        for(unsigned i=0;i<count;++i) scenes[i]=found->second.scenes[i];
        return count;
    } catch(...) { return 0; }
}
bool Source(D3D12_GPU_VIRTUAL_ADDRESS address,ID3D12Resource*& buffer,UINT64& offset,UINT64& available) noexcept {
    try {
        std::shared_lock lock(mapMutex);
        auto found=mapped.upper_bound(address);
        if(found==mapped.begin()) return false;
        --found;
        if(address<found->first || address>=found->first+found->second.size || !found->second.resource) return false;
        buffer=found->second.resource; offset=address-found->first; available=found->second.size-offset;
        return true;
    } catch(...) { return false; }
}
unsigned DescriptorsOf(D3D12_GPU_VIRTUAL_ADDRESS address,SIZE_T* descriptors,unsigned max) noexcept {
    try {
        std::shared_lock lock(viewMutex);
        const auto found=handlesOf.find(address);
        if(found==handlesOf.end()) return 0;
        const unsigned count=std::min<unsigned>(max,unsigned(found->second.size()));
        for(unsigned i=0;i<count;++i) descriptors[i]=found->second[i];
        return count;
    } catch(...) { return 0; }
}
void Redirect(SIZE_T descriptor,D3D12_GPU_VIRTUAL_ADDRESS address,UINT size) noexcept {
    try {
        if(!trackedDevice || !realCreateCbv) return;
        const D3D12_CONSTANT_BUFFER_VIEW_DESC desc{address,size};
        realCreateCbv(trackedDevice,&desc,{descriptor}); // past the hook: tracking keeps the game's address
    } catch(...) { }
}
bool Read(D3D12_GPU_VIRTUAL_ADDRESS address,void* data,size_t size) noexcept {
    try { auto* cpu=Locate(address,size); return cpu && SafeCopy(data,cpu,size); } catch(...) { return false; }
}
bool Write(D3D12_GPU_VIRTUAL_ADDRESS address,const void* data,size_t size) noexcept {
    try { auto* cpu=Locate(address,size); return cpu && SafeCopy(cpu,data,size); } catch(...) { return false; }
}
Counts TakeCounts() noexcept {
    Counts counts;
    try {
        counts.roots=rootCount.load(); counts.sceneRoots=sceneRootCount.load();
        { std::shared_lock lock(viewMutex); counts.views=unsigned(sceneViews.size()); }
        { std::shared_lock lock(mapMutex); counts.mapped=unsigned(mapped.size()); }
        counts.resolved=resolved.exchange(0); counts.binds=binds.exchange(0);
        counts.cbvRoots=cbvRootCount.load(); counts.cbvBinds=cbvBinds.exchange(0);
        counts.noHeap=noHeap.exchange(0); counts.noView=noView.exchange(0); counts.smallView=smallView.exchange(0); counts.smallSize=smallSize.load();
    } catch(...) { }
    return counts;
}
}
