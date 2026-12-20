#include "last_frame.h"
#include "d3d12_copy.h"
#include <MinHook.h>
#include <array>
#include <atomic>
#include <cwchar>
#include <mutex>

namespace f12020vr::lastframe {
namespace {
using Microsoft::WRL::ComPtr;
using CopyResourceFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12Resource*,ID3D12Resource*);
using CopyRegionFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,const D3D12_TEXTURE_COPY_LOCATION*,UINT,UINT,UINT,const D3D12_TEXTURE_COPY_LOCATION*,const D3D12_BOX*);
using BarrierFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,const D3D12_RESOURCE_BARRIER*);
CopyResourceFn realCopyResource{};
CopyRegionFn realCopyRegion{};
BarrierFn realBarrier{};

// The debug name F1 2020 gives the texture (lab 20261210-125857: 30 of the 33 textures a frame copies or draws into
// are named, this one "eaid://ego_package/lastframe.image").
constexpr wchar_t Name[]=L"eaid://ego_package/lastframe.image";
constexpr unsigned NoState=~0u;

Logger logger{};
std::mutex mutex;
ComPtr<ID3D12Resource> texture; // under mutex; kept alive so its address never names another resource
std::atomic<ID3D12Resource*> known{};
std::atomic<unsigned> state{NoState};
std::atomic<unsigned> found{};

bool Named(ID3D12Resource* resource) noexcept {
    // The size first: a name of another length is never fetched (a buffer too small for it is a debug layer message).
    wchar_t name[sizeof(Name)/sizeof(wchar_t)+1]{};
    UINT size{};
    if(!resource || FAILED(resource->GetPrivateData(WKPDID_D3DDebugObjectNameW,&size,nullptr)) ||
       (size!=sizeof(Name) && size!=sizeof(Name)-sizeof(wchar_t))) return false; // with or without the terminator
    return SUCCEEDED(resource->GetPrivateData(WKPDID_D3DDebugObjectNameW,&size,name)) && !std::wcscmp(name,Name);
}

// The G-buffer depth (eyedepth): checked by name once per texture (and size) that a barrier moves into or out of
// DEPTH_WRITE. Lab runs log the first few such textures' names, so a renamed texture shows in the log.
constexpr wchar_t DepthName[]=L"eaid://ego_package/gbuffer_depth_stencil.image";
std::mutex depthMutex;
ComPtr<ID3D12Resource> depthTexture; // under depthMutex
std::atomic<ID3D12Resource*> depthKnown{};
std::atomic<unsigned> depthState{NoState};
struct Checked { ID3D12Resource* resource; UINT64 width; UINT height; DXGI_FORMAT format; };
std::array<Checked,64> checked{}; // under depthMutex: textures already found not to be the depth
unsigned checkedNext{},depthReports{};
bool depthWanted{};
// In-stream (eyedepth::Current): where a barrier ends the depth pass (out of DEPTH_WRITE), the game's list copies the depth
// plane into depthCopy, which rests in COPY_DEST. A resized copy's old texture stays alive (lists may still use it).
bool depthStream{};
ComPtr<ID3D12Resource> depthCopy; // under depthMutex
std::array<ComPtr<ID3D12Resource>,4> depthRetired; // under depthMutex
unsigned depthRetiredNext{};
std::atomic<uint64_t> depthCopies{};

void CopyDepth(ID3D12GraphicsCommandList* list,ID3D12Resource* depth,D3D12_RESOURCE_STATES after) noexcept {
    try {
        ID3D12Resource* target{};
        {
            std::lock_guard lock(depthMutex);
            const auto desc=depth->GetDesc();
            const auto storage=DepthStorage(desc.Format);
            if(storage==DXGI_FORMAT_UNKNOWN) return;
            if(depthCopy) {
                const auto have=depthCopy->GetDesc();
                if(have.Width!=desc.Width || have.Height!=desc.Height || have.Format!=storage)
                    depthRetired[depthRetiredNext++%depthRetired.size()]=std::move(depthCopy);
            }
            if(!depthCopy) {
                ComPtr<ID3D12Device> device;
                if(FAILED(depth->GetDevice(IID_PPV_ARGS(&device)))) return;
                D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
                D3D12_RESOURCE_DESC copy{};
                copy.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; copy.Width=desc.Width; copy.Height=desc.Height; copy.DepthOrArraySize=1; copy.MipLevels=1;
                copy.Format=storage; copy.SampleDesc.Count=1; copy.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
                if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&copy,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&depthCopy)))) return;
                depthCopy->SetName(L"F12020VR G-buffer depth copy");
                if(logger) logger("Frame generation: copying the G-buffer depth where its pass ends (%llux%u format=%u, after state 0x%x)",
                                  static_cast<unsigned long long>(desc.Width),desc.Height,unsigned(desc.Format),unsigned(after));
            }
            target=depthCopy.Get();
        }
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource=depth; barrier.Transition.Subresource=0;
        barrier.Transition.StateBefore=after; barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_SOURCE;
        const bool move=!(after&D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(move) realBarrier(list,1,&barrier);
        D3D12_TEXTURE_COPY_LOCATION destination{},source{};
        destination.pResource=target; destination.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; destination.SubresourceIndex=0;
        source.pResource=depth; source.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; source.SubresourceIndex=0;
        realCopyRegion(list,&destination,0,0,0,&source,nullptr);
        std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
        if(move) realBarrier(list,1,&barrier);
        depthCopies.fetch_add(1,std::memory_order_acq_rel);
    } catch(...) { }
}

// Research (taahistory): taa_result1 / taa_result2, checked by name once per texture (and size) that a barrier moves into
// or out of RENDER_TARGET or UNORDERED_ACCESS. The game names them "eaid://ego_package/taa_result1.image" (strings at
// 21e41e0 / 21e41a8 of F1_2020_dx12.exe); the prefix matches either spelling.
constexpr wchar_t TaaPrefix[]=L"eaid://ego_package/taa_result";
constexpr D3D12_RESOURCE_STATES WriteStates=D3D12_RESOURCE_STATE_RENDER_TARGET|D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
bool taaWanted{};
std::mutex taaMutex;
ComPtr<ID3D12Resource> taaTexture[2]; // under taaMutex: [0] taa_result1, [1] taa_result2
std::atomic<ID3D12Resource*> taaKnown[2]{};
std::atomic<unsigned> taaState[2]{NoState,NoState};
std::atomic<uint64_t> taaWrite[2]{},taaWrites{};
std::array<Checked,256> taaChecked{}; // under taaMutex
unsigned taaCheckedNext{},taaReports{};

void TaaCandidate(ID3D12Resource* resource) noexcept {
    try {
        const auto desc=resource->GetDesc();
        if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D) return;
        std::lock_guard lock(taaMutex);
        for(const auto& entry:taaChecked)
            if(entry.resource==resource && entry.width==desc.Width && entry.height==desc.Height && entry.format==desc.Format) return;
        taaChecked[taaCheckedNext++%taaChecked.size()]={resource,desc.Width,desc.Height,desc.Format};
        wchar_t name[160]{};
        UINT size=sizeof(name)-sizeof(wchar_t);
        if(FAILED(resource->GetPrivateData(WKPDID_D3DDebugObjectNameW,&size,name))) return;
        constexpr size_t prefix=sizeof(TaaPrefix)/sizeof(wchar_t)-1;
        if(std::wcsncmp(name,TaaPrefix,prefix) || (name[prefix]!=L'1' && name[prefix]!=L'2')) return;
        const int slot=name[prefix]==L'1' ? 0 : 1;
        taaTexture[slot]=resource; taaState[slot].store(NoState,std::memory_order_release); taaWrite[slot].store(0,std::memory_order_release);
        taaKnown[slot].store(resource,std::memory_order_release);
        if(logger && taaReports++<8)
            logger("TAA eyes: %ls %p %llux%u format=%u flags=0x%x",name,static_cast<void*>(resource),static_cast<unsigned long long>(desc.Width),desc.Height,
                   unsigned(desc.Format),unsigned(desc.Flags));
    } catch(...) { }
}

// Every transition of a known TAA texture: its state, and whether it is being written.
void TaaBarrier(const D3D12_RESOURCE_TRANSITION_BARRIER& transition) noexcept {
    for(int slot=0;slot<2;++slot) {
        if(transition.pResource!=taaKnown[slot].load(std::memory_order_relaxed)) continue;
        if(transition.Subresource!=0 && transition.Subresource!=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES) return;
        taaState[slot].store(unsigned(transition.StateAfter),std::memory_order_release);
        if(transition.StateAfter&WriteStates) taaWrite[slot].store(taaWrites.fetch_add(1,std::memory_order_acq_rel)+1,std::memory_order_release);
        return;
    }
    if((transition.StateBefore|transition.StateAfter)&WriteStates) TaaCandidate(transition.pResource);
}

void DepthCandidate(ID3D12Resource* resource) noexcept {
    try {
        const auto desc=resource->GetDesc();
        if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D) return;
        std::lock_guard lock(depthMutex);
        for(const auto& entry:checked)
            if(entry.resource==resource && entry.width==desc.Width && entry.height==desc.Height && entry.format==desc.Format) return;
        wchar_t name[160]{};
        UINT size=sizeof(name)-sizeof(wchar_t);
        if(FAILED(resource->GetPrivateData(WKPDID_D3DDebugObjectNameW,&size,name))) name[0]=0;
        if(!std::wcscmp(name,DepthName)) {
            depthTexture=resource; depthState.store(NoState,std::memory_order_release); depthKnown.store(resource,std::memory_order_release);
            if(logger) logger("Frame generation: G-buffer depth %p %llux%u format=%u",static_cast<void*>(resource),static_cast<unsigned long long>(desc.Width),desc.Height,unsigned(desc.Format));
            return;
        }
        checked[checkedNext++%checked.size()]={resource,desc.Width,desc.Height,desc.Format};
        if(logger && depthReports<24) {
            ++depthReports;
            logger("Frame generation: depth target %p \"%ls\" %llux%u format=%u",static_cast<void*>(resource),name,static_cast<unsigned long long>(desc.Width),desc.Height,unsigned(desc.Format));
        }
    } catch(...) { }
}

// The game's mid-frame copy: the scene so far into the last-frame texture. F1 2020 makes it with CopyResource on the
// monitor (lab 20261210-125857) and with CopyTextureRegion in a 3D session (20261210-130542).
void Copied(ID3D12Resource* target) noexcept {
    try {
        if(target && target!=known.load(std::memory_order_relaxed) && Named(target)) {
            std::lock_guard lock(mutex);
            texture=target;
            // Its state is known again from the barrier that follows this copy.
            state.store(NoState,std::memory_order_release); known.store(target,std::memory_order_release);
            const auto desc=target->GetDesc();
            if(logger && found.fetch_add(1)<8)
                logger("Video walls: last-frame texture %p %llux%u format=%u",static_cast<void*>(target),static_cast<unsigned long long>(desc.Width),desc.Height,unsigned(desc.Format));
        }
    } catch(...) { }
}
void STDMETHODCALLTYPE CopyResource(ID3D12GraphicsCommandList* list,ID3D12Resource* target,ID3D12Resource* source) {
    Copied(target);
    realCopyResource(list,target,source);
}
void STDMETHODCALLTYPE CopyRegion(ID3D12GraphicsCommandList* list,const D3D12_TEXTURE_COPY_LOCATION* target,UINT x,UINT y,UINT z,const D3D12_TEXTURE_COPY_LOCATION* source,const D3D12_BOX* box) {
    if(target && target->Type==D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX) Copied(target->pResource);
    realCopyRegion(list,target,x,y,z,source,box);
}

void STDMETHODCALLTYPE Barrier(ID3D12GraphicsCommandList* list,UINT count,const D3D12_RESOURCE_BARRIER* barriers) {
    if(const auto* resource=known.load(std::memory_order_relaxed); resource && barriers)
        for(UINT i=0;i<count;++i)
            if(barriers[i].Type==D3D12_RESOURCE_BARRIER_TYPE_TRANSITION && barriers[i].Transition.pResource==resource)
                state.store(unsigned(barriers[i].Transition.StateAfter),std::memory_order_release);
    if(taaWanted && barriers)
        for(UINT i=0;i<count;++i)
            if(barriers[i].Type==D3D12_RESOURCE_BARRIER_TYPE_TRANSITION && barriers[i].Transition.pResource) TaaBarrier(barriers[i].Transition);
    ID3D12Resource* depthEnded{};
    D3D12_RESOURCE_STATES depthAfter{};
    if(depthWanted && barriers) {
        auto* depth=depthKnown.load(std::memory_order_relaxed);
        for(UINT i=0;i<count;++i) {
            if(barriers[i].Type!=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION || !barriers[i].Transition.pResource) continue;
            const auto& transition=barriers[i].Transition;
            if(transition.pResource==depth) {
                // The depth plane: subresource 0, or all of them.
                if(transition.Subresource==0 || transition.Subresource==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES) {
                    depthState.store(unsigned(transition.StateAfter),std::memory_order_release);
                    if(depthStream && barriers[i].Flags==D3D12_RESOURCE_BARRIER_FLAG_NONE && (transition.StateBefore&D3D12_RESOURCE_STATE_DEPTH_WRITE) &&
                       !(transition.StateAfter&D3D12_RESOURCE_STATE_DEPTH_WRITE)) { depthEnded=depth; depthAfter=transition.StateAfter; }
                }
            } else if((transition.StateBefore|transition.StateAfter)&D3D12_RESOURCE_STATE_DEPTH_WRITE) {
                DepthCandidate(transition.pResource);
            }
        }
    }
    realBarrier(list,count,barriers);
    if(depthEnded && list->GetType()==D3D12_COMMAND_LIST_TYPE_DIRECT) CopyDepth(list,depthEnded,depthAfter);
}

bool Hook(void* target,void* detour,void** original) {
    return MH_CreateHook(target,detour,original)==MH_OK && MH_EnableHook(target)==MH_OK;
}
}

bool Requested() noexcept {
    wchar_t value[8]{};
    return !(GetEnvironmentVariableW(L"F12020VR_RESEARCH_VIDEO_WALLS",value,8)==1 && value[0]==L'0');
}

bool Install(ID3D12Device* device,Logger log) noexcept {
    static std::once_flag once;
    static bool installed{};
    try {
        std::call_once(once,[&] {
            logger=log;
            depthWanted=eyedepth::Requested();
            taaWanted=taahistory::Requested();
            wchar_t copyMode[16]{};
            depthStream=depthWanted && !(GetEnvironmentVariableW(L"F12020VR_RESEARCH_DEPTH_COPY",copyMode,16)==7 && !std::wcscmp(copyMode,L"present"));
            if(depthWanted && log) log("Frame generation: G-buffer depth taken %s",depthStream ? "where its pass ends" : "at Present (research)");
            ComPtr<ID3D12CommandAllocator> allocator;
            ComPtr<ID3D12GraphicsCommandList> list;
            const auto initialized=MH_Initialize();
            installed=device && (initialized==MH_OK || initialized==MH_ERROR_ALREADY_INITIALIZED) &&
                      SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))) &&
                      SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list))) && SUCCEEDED(list->Close());
            if(installed) {
                auto** table=*reinterpret_cast<void***>(list.Get());
                installed=Hook(table[16],reinterpret_cast<void*>(&CopyRegion),reinterpret_cast<void**>(&realCopyRegion)) &&
                          Hook(table[17],reinterpret_cast<void*>(&CopyResource),reinterpret_cast<void**>(&realCopyResource)) &&
                          Hook(table[26],reinterpret_cast<void*>(&Barrier),reinterpret_cast<void**>(&realBarrier));
            }
            HMODULE pinned{};
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&CopyResource),&pinned);
            if(log) log("Video walls: one picture for both eyes installed=%u",unsigned(installed));
        });
    } catch(...) { }
    return installed;
}

bool Current(ComPtr<ID3D12Resource>& current,D3D12_RESOURCE_STATES& currentState) noexcept;
}

namespace f12020vr::eyedepth {
bool Requested() noexcept {
    char value[8]{};
    const DWORD length=GetEnvironmentVariableA("F12020VR_FRAME_GENERATION",value,sizeof(value));
    return length==2 && value[0]=='2' && value[1]=='x';
}
bool Current(Microsoft::WRL::ComPtr<ID3D12Resource>& current,D3D12_RESOURCE_STATES& currentState,uint64_t* sequence) noexcept {
    using namespace f12020vr::lastframe;
    try {
        std::lock_guard lock(depthMutex);
        if(sequence) *sequence=0;
        if(depthStream) {
            const auto copies=depthCopies.load(std::memory_order_acquire);
            if(!depthCopy || !copies) return false;
            current=depthCopy; currentState=D3D12_RESOURCE_STATE_COPY_DEST;
            if(sequence) *sequence=copies;
            return true;
        }
        const auto value=depthState.load(std::memory_order_acquire);
        if(!depthTexture || value==NoState) return false;
        current=depthTexture; currentState=D3D12_RESOURCE_STATES(value);
        return true;
    } catch(...) { return false; }
}
}

namespace f12020vr::taahistory {
bool Requested() noexcept {
    wchar_t value[16]{};
    return GetEnvironmentVariableW(L"F12020VR_RESEARCH_TAA_EYES",value,16)==3 && !std::wcscmp(value,L"own");
}

bool ParityHeld() noexcept {
    wchar_t value[16]{};
    return Requested() && GetEnvironmentVariableW(L"F12020VR_RESEARCH_TAA_PARITY",value,16)==4 && !std::wcscmp(value,L"hold");
}
bool Current(Microsoft::WRL::ComPtr<ID3D12Resource>& written,D3D12_RESOURCE_STATES& writtenState,Microsoft::WRL::ComPtr<ID3D12Resource>& other,
             D3D12_RESOURCE_STATES& otherState,uint64_t& writes) noexcept {
    using namespace f12020vr::lastframe;
    try {
        std::lock_guard lock(taaMutex);
        writes=taaWrites.load(std::memory_order_acquire);
        const unsigned states[2]={taaState[0].load(std::memory_order_acquire),taaState[1].load(std::memory_order_acquire)};
        const uint64_t when[2]={taaWrite[0].load(std::memory_order_acquire),taaWrite[1].load(std::memory_order_acquire)};
        if(!taaTexture[0] || !taaTexture[1] || states[0]==NoState || states[1]==NoState || when[0]==when[1]) return false;
        const int w=when[0]>when[1] ? 0 : 1;
        written=taaTexture[w]; writtenState=D3D12_RESOURCE_STATES(states[w]);
        other=taaTexture[1-w]; otherState=D3D12_RESOURCE_STATES(states[1-w]);
        return true;
    } catch(...) { return false; }
}
}

namespace f12020vr::lastframe {
bool Current(ComPtr<ID3D12Resource>& current,D3D12_RESOURCE_STATES& currentState) noexcept {
    try {
        std::lock_guard lock(mutex);
        const auto value=state.load(std::memory_order_acquire);
        if(!texture || value==NoState) return false;
        current=texture; currentState=D3D12_RESOURCE_STATES(value);
        return true;
    } catch(...) { return false; }
}
}
