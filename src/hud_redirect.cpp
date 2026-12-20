#include "hud_redirect.h"
#include "scene_constants.h"
#include <MinHook.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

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
using FenceFn=HRESULT (STDMETHODCALLTYPE*)(ID3D12CommandQueue*,ID3D12Fence*,UINT64);
using ClearDepthFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,D3D12_CPU_DESCRIPTOR_HANDLE,D3D12_CLEAR_FLAGS,FLOAT,UINT8,UINT,const D3D12_RECT*);
using ClearTargetFn=void (STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,D3D12_CPU_DESCRIPTOR_HANDLE,const FLOAT*,UINT,const D3D12_RECT*);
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
ClearDepthFn realClearDepth{};
ClearTargetFn realClearTarget{};
FenceFn realSignal{},realWait{};

// Shared work once per stereo pair: each command list's render targets, classified while the game records it.
// ShadowMap: a square depth target of at least 1024x1024 bound with no colour target (the sun's 4096x4096 cascades,
// spot and night shadows). The cascades are fitted to each frame's camera, so maps drawn for the other eye's frame would
// land shadows elsewhere (lab of 2026-12-02: a depth-only 4096x4096 list was being left out): a list with such a bind
// always runs. Smaller depth-only binds (the mirrors' 512x192 depth) stay shared.
enum : uint8_t { PerView=1, SharedTarget=2, Compute=4, ShadowMap=8 };
bool sharedEnabled{};
std::atomic<bool> skipShared{};
// Both eyes from one game frame: this frame's game-queue lists and their classes, in submission order.
bool replayEnabled{};
std::mutex frameMutex;
// The frame's timeline on the game queue and the async compute queue: list submissions and fence signals and waits.
// A list's generation counts its Resets: a recorded entry whose list was reset since holds other commands now, or none.
enum class EventKind : uint8_t { Execute, Signal, Wait };
struct FrameList {
    EventKind kind{}; bool compute{};
    ID3D12CommandList* list{}; uint8_t marks{}; uint32_t generation{};
    std::array<D3D12_GPU_VIRTUAL_ADDRESS,8> scenes{}; uint8_t sceneCount{}; // compute lists: the g_scene they read
    const void* fence{}; UINT64 value{};
};
std::vector<FrameList> frameLists;
std::atomic<ID3D12CommandQueue*> computeQueue{};
ComPtr<ID3D12Fence> timelineFence;
UINT64 timelineValue{};
bool frameOverflow{},frameFrozen{};
std::atomic<SubmitPatch> submitPatch{};
std::atomic<void*> submitContext{};
std::unordered_map<const void*,uint32_t> listGenerations;
// GPU-side constants: the main view's g_scene views point at our copies (slotBuffer, default heap, COMMON between
// submissions: buffers promote to copy destination and constant buffer implicitly). The game's data is copied in before
// its lists run; the right eye's (written by the CPU into staging) before the replay. Frames in flight use a ring of
// RingFrames, each with its slots, staging, copy allocators and a fence signalled at its Present.
constexpr UINT RingFrames=4,SlotsPerFrame=96,SlotBytes=4352,StagingStride=2560,CopyListsPerFrame=24;
struct RingFrame {
    UINT64 fence{};
    unsigned slots{},lists{},skipped{};
    std::unordered_map<D3D12_GPU_VIRTUAL_ADDRESS,unsigned> slotOf;
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS> addresses; // by slot
    std::unordered_set<SIZE_T> redirected; // descriptors pointed at a slot
    std::array<ComPtr<ID3D12CommandAllocator>,CopyListsPerFrame> allocators;
    // Copies ahead of async compute submissions run on the compute queue (created with the queue's first redirect).
    unsigned computeLists{};
    std::array<ComPtr<ID3D12CommandAllocator>,CopyListsPerFrame> computeAllocators;
};
std::array<RingFrame,RingFrames> ring;
unsigned ringIndex{};
bool ringOpen{};
ComPtr<ID3D12Resource> slotBuffer,stagingBuffer;
uint8_t* staging{};
ComPtr<ID3D12GraphicsCommandList> copyList,computeCopyList;
ComPtr<ID3D12Device> replayDevice;
ComPtr<ID3D12Fence> replayFence;
UINT64 replayValue{};
HANDLE replayEvent{};
std::atomic<unsigned> ringWaits{};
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

// Lab (F12020VR_RESEARCH_VRS=2x2|2x4|4x4, docs/research/foveated-rendering.md): that shading rate for every bind of a
// colour target at the eye's full size (the back buffer's), full rate for every other bind and for the HUD. The ceiling
// of fixed foveation: what coarse shading over the whole eye would save. Compute passes (the tiled lighting) can't
// shade coarser.
D3D12_SHADING_RATE vrsRate=D3D12_SHADING_RATE_1X1;
std::atomic<bool> vrsReported{};
D3D12_SHADING_RATE ResearchVrsRate() noexcept {
    wchar_t value[8]{};
    if(GetEnvironmentVariableW(L"F12020VR_RESEARCH_VRS",value,8)!=3 || value[1]!=L'x') return D3D12_SHADING_RATE_1X1;
    const auto axis=[](wchar_t c) { return c==L'1' ? 0 : c==L'2' ? 1 : c==L'4' ? 2 : -1; };
    const int x=axis(value[0]),y=axis(value[2]);
    if(x<0 || y<0 || std::abs(x-y)>1) return D3D12_SHADING_RATE_1X1; // 1x4 and 4x1 are no rates
    return static_cast<D3D12_SHADING_RATE>((x<<2)|y); // D3D12_MAKE_COARSE_SHADING_RATE
}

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
// The view's own targets have the back buffer's shape: its size, its halvings (to 1/64) and the smaller sizes an upscaler
// renders at (DLSS Quality's 2/3 and their halvings; docs/research/foveated-rendering.md), each within a pixel's
// rounding per axis. Anything else (the mirrors' 512x512 and 1024x384, cube faces, shadow maps) is shared.
uint8_t TargetClass(const D3D12_RESOURCE_DESC& desc) noexcept {
    const UINT width=backWidth.load(std::memory_order_relaxed),height=backHeight.load(std::memory_order_relaxed);
    if(!width || !height) return PerView;
    return SameShape(desc.Width,desc.Height,width,height) ? PerView : SharedTarget;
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
    if(sharedEnabled || replayEnabled) try { std::unique_lock lock(targetMutex); targetViews[handle.ptr]=resource; } catch(...) { }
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
        if(replayEnabled) ++listGenerations[list];
    } catch(...) { }
    if(replayEnabled) sceneconstants::ListReset(list);
    return realReset(list,allocator,pso);
}
// The game queue's submissions: while skip is set, lists that only drew shared targets and ran no compute stay out.
// The ring frame for this game frame, once its previous use is done on the GPU (frameMutex held).
RingFrame* OpenRing() {
    auto& frame=ring[ringIndex];
    if(ringOpen) return &frame;
    if(frame.fence && replayFence->GetCompletedValue()<frame.fence) {
        ++ringWaits;
        if(FAILED(replayFence->SetEventOnCompletion(frame.fence,replayEvent)) || WaitForSingleObject(replayEvent,200)!=WAIT_OBJECT_0) return nullptr;
    }
    for(unsigned i=0;i<frame.lists;++i) if(FAILED(frame.allocators[i]->Reset())) return nullptr;
    for(unsigned i=0;i<frame.computeLists;++i) if(FAILED(frame.computeAllocators[i]->Reset())) return nullptr;
    frame.computeLists=0;
    frame.slots=frame.lists=frame.skipped=0; frame.slotOf.clear(); frame.addresses.clear(); frame.redirected.clear();
    ringOpen=true;
    return &frame;
}
D3D12_GPU_VIRTUAL_ADDRESS SlotAddress(unsigned slot) { return slotBuffer->GetGPUVirtualAddress()+UINT64(ringIndex*SlotsPerFrame+slot)*SlotBytes; }
// The main view's g_scene of this submission: each gets a slot (a GPU copy of the game's data, queued before the
// submission) and its descriptors point there. A bind that cannot be copied keeps the game's buffer (frameMutex held).
// The compute queue's copy list and allocators, made with its first redirect (frameMutex held).
bool ComputeCopiesReady() {
    if(computeCopyList) return true;
    if(!replayDevice) return false;
    for(auto& frame:ring)
        for(auto& allocator:frame.computeAllocators)
            if(FAILED(replayDevice->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COMPUTE,IID_PPV_ARGS(&allocator)))) return false;
    ComPtr<ID3D12GraphicsCommandList> list;
    if(FAILED(replayDevice->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_COMPUTE,ring[0].computeAllocators[0].Get(),nullptr,IID_PPV_ARGS(&list))) ||
       FAILED(list->Close())) return false;
    computeCopyList=list;
    return true;
}
// queue: the game queue or the async compute queue; the copy runs on the submission's own queue, just before it.
// Mode: "cpu" (default) writes the right eye's constants into the game's own buffers after the CPU waits for the left
// eye's work. That reaches every view of them, including any the driver read when the list was recorded. "gpu"
// (F12020VR_RESEARCH_ONE_FRAME_MODE=gpu) points the views at our copies and switches them on the GPU with no wait, but
// on this driver some passes keep the game's buffer (docs/research/one-frame-stereo.md).
bool GpuConstants() {
    static const bool gpu=[] { wchar_t v[8]{}; return GetEnvironmentVariableW(L"F12020VR_RESEARCH_ONE_FRAME_MODE",v,8)==3 && v[0]==L'g'; }();
    return gpu;
}
void RedirectMain(const std::vector<sceneconstants::SceneBind>& binds,const std::vector<char>& main,ID3D12CommandQueue* queue) {
    const bool onCompute=queue!=gameQueue;
    auto* frame=OpenRing();
    if(!frame) return;
    if(!GpuConstants()) {
        // CPU mode: only the frame's main-view addresses are noted, for the replay.
        for(size_t i=0;i<binds.size();++i)
            if(main[i] && !frame->slotOf.count(binds[i].address) && frame->slots<SlotsPerFrame) {
                frame->slotOf[binds[i].address]=frame->slots++; frame->addresses.push_back(binds[i].address);
            }
        return;
    }
    struct Copy { ID3D12Resource* source; UINT64 offset,bytes; unsigned slot; };
    std::vector<Copy> copies;
    std::vector<std::pair<SIZE_T,unsigned>> descriptors;
    for(size_t i=0;i<binds.size();++i) {
        if(!main[i]) continue;
        const auto& bind=binds[i];
        unsigned slot{};
        const auto found=frame->slotOf.find(bind.address);
        if(found!=frame->slotOf.end()) slot=found->second;
        else {
            ID3D12Resource* source{}; UINT64 offset{},available{};
            if(frame->slots>=SlotsPerFrame || bind.size>SlotBytes || !sceneconstants::Source(bind.address,source,offset,available)) { ++frame->skipped; continue; }
            slot=frame->slots++;
            frame->slotOf[bind.address]=slot; frame->addresses.push_back(bind.address);
            copies.push_back({source,offset,std::min<UINT64>(bind.size,available),slot});
        }
        // Every descriptor showing this address, not only the bind resolved here: unresolved binds read through them.
        SIZE_T all[64]; const unsigned n=sceneconstants::DescriptorsOf(bind.address,all,64);
        for(unsigned d=0;d<n;++d) if(!frame->redirected.count(all[d])) descriptors.push_back({all[d],slot});
        if(!frame->redirected.count(bind.descriptor)) descriptors.push_back({bind.descriptor,slot});
    }
    if(!copies.empty()) {
        unsigned& used=onCompute ? frame->computeLists : frame->lists;
        if(used>=CopyListsPerFrame || (onCompute && !ComputeCopiesReady())) {
            // No copy list left this frame: these binds keep the game's buffers.
            for(const auto& copy:copies) { frame->slotOf.erase(frame->addresses[copy.slot]); ++frame->skipped; }
            return;
        }
        auto* list=onCompute ? computeCopyList.Get() : copyList.Get();
        auto* allocator=(onCompute ? frame->computeAllocators : frame->allocators)[used++].Get();
        if(FAILED(list->Reset(allocator,nullptr))) return;
        const UINT64 base=UINT64(ringIndex*SlotsPerFrame)*SlotBytes;
        for(const auto& copy:copies) list->CopyBufferRegion(slotBuffer.Get(),base+UINT64(copy.slot)*SlotBytes,copy.source,copy.offset,copy.bytes);
        if(FAILED(list->Close())) return;
        ID3D12CommandList* run[]={list};
        realExecute(queue,1,run);
    }
    for(const auto& [descriptor,slot]:descriptors) {
        if(!frame->slotOf.count(frame->addresses[slot])) continue;
        sceneconstants::Redirect(descriptor,SlotAddress(slot),SlotBytes);
        frame->redirected.insert(descriptor);
    }
}
void RecordFrame(UINT count,ID3D12CommandList* const* lists) {
    std::vector<sceneconstants::SceneBind> binds;
    std::lock_guard frameLock(frameMutex);
    {
        std::lock_guard lock(classMutex);
        if(frameFrozen) return; // our Present processing: copies, the XR runtime, the replay itself
        for(UINT i=0;i<count;++i) {
            if(frameLists.size()>=256) { frameOverflow=true; return; } // not one frame: no Present came
            const auto found=listClasses.find(lists[i]);
            const auto generation=listGenerations.find(lists[i]);
            FrameList entry; entry.kind=EventKind::Execute; entry.list=lists[i];
            entry.marks=found!=listClasses.end() ? found->second.marks : uint8_t{};
            entry.generation=generation!=listGenerations.end() ? generation->second : 0u;
            frameLists.push_back(entry);
            sceneconstants::SceneBind listBinds[8];
            const unsigned n=sceneconstants::ListScenes(lists[i],listBinds,8);
            for(unsigned b=0;b<n;++b)
                if(std::none_of(binds.begin(),binds.end(),[&](const sceneconstants::SceneBind& x) { return x.address==listBinds[b].address && x.descriptor==listBinds[b].descriptor; }))
                    binds.push_back(listBinds[b]);
        }
    }
    auto* patch=submitPatch.load();
    if(!patch || binds.empty()) return;
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS> addresses;
    for(const auto& bind:binds) addresses.push_back(bind.address);
    std::vector<char> main(binds.size());
    patch(submitContext.load(),addresses.data(),unsigned(addresses.size()),reinterpret_cast<bool*>(main.data()));
    RedirectMain(binds,main,gameQueue);
}
// The async compute queue's submissions join the frame's timeline with the g_scene they read.
// Its main-view g_scene are redirected like the game queue's, with the copy on the compute queue.
void RecordCompute(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList* const* lists) {
    std::vector<sceneconstants::SceneBind> binds;
    std::lock_guard frameLock(frameMutex);
    {
        std::lock_guard lock(classMutex);
        if(frameFrozen) return;
        for(UINT i=0;i<count;++i) {
            if(frameLists.size()>=256) { frameOverflow=true; return; }
            FrameList entry; entry.kind=EventKind::Execute; entry.compute=true; entry.list=lists[i];
            const auto generation=listGenerations.find(lists[i]);
            entry.generation=generation!=listGenerations.end() ? generation->second : 0u;
            sceneconstants::SceneBind listBinds[8];
            const unsigned n=sceneconstants::ListScenes(lists[i],listBinds,8);
            for(unsigned b=0;b<n;++b) {
                entry.scenes[entry.sceneCount++]=listBinds[b].address;
                if(std::none_of(binds.begin(),binds.end(),[&](const sceneconstants::SceneBind& x) { return x.address==listBinds[b].address && x.descriptor==listBinds[b].descriptor; }))
                    binds.push_back(listBinds[b]);
            }
            frameLists.push_back(entry);
        }
    }
    auto* patch=submitPatch.load();
    if(!patch || binds.empty()) return;
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS> addresses;
    for(const auto& bind:binds) addresses.push_back(bind.address);
    std::vector<char> main(binds.size());
    patch(submitContext.load(),addresses.data(),unsigned(addresses.size()),reinterpret_cast<bool*>(main.data()));
    RedirectMain(binds,main,queue);
}
bool TimelineQueue(ID3D12CommandQueue* queue) noexcept { return queue && (queue==gameQueue || queue==computeQueue.load()); }
void RecordFence(ID3D12CommandQueue* queue,bool wait,ID3D12Fence* fence,UINT64 value) {
    std::lock_guard lock(frameMutex);
    if(frameFrozen || frameLists.size()>=256) return;
    FrameList entry; entry.kind=wait ? EventKind::Wait : EventKind::Signal; entry.compute=queue!=gameQueue; entry.fence=fence; entry.value=value;
    frameLists.push_back(entry);
}
HRESULT STDMETHODCALLTYPE Signal(ID3D12CommandQueue* queue,ID3D12Fence* fence,UINT64 value) {
    if(replayEnabled && TimelineQueue(queue)) try { RecordFence(queue,false,fence,value); } catch(...) { }
    return realSignal(queue,fence,value);
}
HRESULT STDMETHODCALLTYPE Wait(ID3D12CommandQueue* queue,ID3D12Fence* fence,UINT64 value) {
    if(replayEnabled && TimelineQueue(queue)) try { RecordFence(queue,true,fence,value); } catch(...) { }
    return realWait(queue,fence,value);
}
void STDMETHODCALLTYPE Execute(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList* const* lists) {
    constexpr UINT MaxLists=64;
    if(replayEnabled && queue==gameQueue && lists) try { RecordFrame(count,lists); } catch(...) { }
    if(replayEnabled && queue!=gameQueue && lists) try {
        if(!computeQueue.load() && queue->GetDesc().Type==D3D12_COMMAND_LIST_TYPE_COMPUTE) computeQueue.store(queue);
        if(queue==computeQueue.load()) RecordCompute(queue,count,lists);
    } catch(...) { }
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

// One-frame stereo: a clear of a view-sized target is the view's work too (the replay must clear the G-buffer and depth).
void MarkClear(ID3D12GraphicsCommandList* list,SIZE_T handle) {
    if(ID3D12Resource* bound=TargetView(handle)) { const auto desc=bound->GetDesc(); if(TargetClass(desc)==PerView) Mark(list,PerView); }
}
void STDMETHODCALLTYPE ClearDepth(ID3D12GraphicsCommandList* list,D3D12_CPU_DESCRIPTOR_HANDLE view,D3D12_CLEAR_FLAGS flags,FLOAT depth,UINT8 stencil,UINT count,const D3D12_RECT* rects) {
    try { MarkClear(list,view.ptr); } catch(...) { }
    realClearDepth(list,view,flags,depth,stencil,count,rects);
}
void STDMETHODCALLTYPE ClearTarget(ID3D12GraphicsCommandList* list,D3D12_CPU_DESCRIPTOR_HANDLE view,const FLOAT* color,UINT count,const D3D12_RECT* rects) {
    try { MarkClear(list,view.ptr); } catch(...) { }
    realClearTarget(list,view,color,count,rects);
}
void STDMETHODCALLTYPE SetTargets(ID3D12GraphicsCommandList* list,UINT count,const D3D12_CPU_DESCRIPTOR_HANDLE* targets,BOOL single,const D3D12_CPU_DESCRIPTOR_HANDLE* depth) {
    const SIZE_T hud=target.load(std::memory_order_relaxed);
    if(sharedEnabled || replayEnabled) try {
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
    if(vrsRate!=D3D12_SHADING_RATE_1X1) try {
        ID3D12Resource* bound=count && targets && !switching ? TargetView(targets[0].ptr) : nullptr;
        D3D12_RESOURCE_DESC desc{};
        if(bound) desc=bound->GetDesc();
        const auto width=backWidth.load(std::memory_order_relaxed),height=backHeight.load(std::memory_order_relaxed);
        const bool coarse=bound && width && std::llabs(static_cast<long long>(desc.Width)-width)<=1 && std::llabs(static_cast<long long>(desc.Height)-height)<=1;
        ComPtr<ID3D12GraphicsCommandList5> list5;
        if(SUCCEEDED(list->QueryInterface(IID_PPV_ARGS(&list5)))) {
            list5->RSSetShadingRate(coarse ? vrsRate : D3D12_SHADING_RATE_1X1,nullptr);
            if(coarse && !vrsReported.exchange(true) && logger)
                logger("VRS research: first coarse bind %llux%u format=%u",static_cast<unsigned long long>(desc.Width),desc.Height,unsigned(desc.Format));
        }
    } catch(...) { }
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
            logger=log; gameQueue=queue; replayDevice=device;
            sharedEnabled=SharedRequested();
            replayEnabled=ReplayRequested();
            vrsRate=ResearchVrsRate();
            if(vrsRate!=D3D12_SHADING_RATE_1X1) {
                D3D12_FEATURE_DATA_D3D12_OPTIONS6 options{};
                const bool supported=SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS6,&options,sizeof options)) &&
                    options.VariableShadingRateTier>=D3D12_VARIABLE_SHADING_RATE_TIER_1;
                const bool additional=vrsRate==D3D12_SHADING_RATE_2X4 || vrsRate==D3D12_SHADING_RATE_4X2 || vrsRate==D3D12_SHADING_RATE_4X4;
                if(log) log("VRS research: rate=0x%x tier=%d additional_rates=%d",unsigned(vrsRate),int(options.VariableShadingRateTier),int(options.AdditionalShadingRatesSupported));
                if(!supported || (additional && !options.AdditionalShadingRatesSupported)) vrsRate=D3D12_SHADING_RATE_1X1;
            }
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
                // Shared work once per stereo pair, or both eyes from one frame: classify lists and see the game
                // queue's submissions.
                if(ok && replayEnabled) {
                    D3D12_HEAP_PROPERTIES gpuHeap{}; gpuHeap.Type=D3D12_HEAP_TYPE_DEFAULT;
                    D3D12_HEAP_PROPERTIES uploadHeap{}; uploadHeap.Type=D3D12_HEAP_TYPE_UPLOAD;
                    D3D12_RESOURCE_DESC buffer{}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Height=1; buffer.DepthOrArraySize=1;
                    buffer.MipLevels=1; buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                    auto slots=buffer; slots.Width=UINT64(RingFrames)*SlotsPerFrame*SlotBytes;
                    auto stage=buffer; stage.Width=UINT64(RingFrames)*SlotsPerFrame*StagingStride;
                    void* mapped{};
                    replayEnabled=Hook(table[47],reinterpret_cast<void*>(&ClearDepth),reinterpret_cast<void**>(&realClearDepth)) &&
                                  Hook(table[48],reinterpret_cast<void*>(&ClearTarget),reinterpret_cast<void**>(&realClearTarget)) &&
                                  sceneconstants::Install(device,log) &&
                                  SUCCEEDED(device->CreateCommittedResource(&gpuHeap,D3D12_HEAP_FLAG_NONE,&slots,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&slotBuffer))) &&
                                  SUCCEEDED(device->CreateCommittedResource(&uploadHeap,D3D12_HEAP_FLAG_NONE,&stage,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&stagingBuffer))) &&
                                  SUCCEEDED(stagingBuffer->Map(0,nullptr,&mapped)) && (staging=static_cast<uint8_t*>(mapped))!=nullptr &&
                                  SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&replayFence))) &&
                                  SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&timelineFence))) &&
                                  Hook((*reinterpret_cast<void***>(queue))[14],reinterpret_cast<void*>(&Signal),reinterpret_cast<void**>(&realSignal)) &&
                                  Hook((*reinterpret_cast<void***>(queue))[15],reinterpret_cast<void*>(&Wait),reinterpret_cast<void**>(&realWait)) &&
                                  (replayEvent=CreateEventW(nullptr,FALSE,FALSE,nullptr))!=nullptr;
                    for(auto& frame:ring)
                        for(auto& frameAllocator:frame.allocators)
                            replayEnabled=replayEnabled && SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&frameAllocator)));
                    replayEnabled=replayEnabled && SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,ring[0].allocators[0].Get(),nullptr,IID_PPV_ARGS(&copyList))) &&
                                  SUCCEEDED(copyList->Close());
                    if(log) log("One-frame stereo replay ready=%u",unsigned(replayEnabled));
                }
                if(ok && (sharedEnabled || replayEnabled)) {
                    const bool shared=Hook(deviceTable[21],reinterpret_cast<void*>(&CreateDsv),reinterpret_cast<void**>(&realCreateDsv)) &&
                        Hook(table[9],reinterpret_cast<void*>(&Close),reinterpret_cast<void**>(&realClose)) &&
                        Hook(table[10],reinterpret_cast<void*>(&Reset),reinterpret_cast<void**>(&realReset)) &&
                        Hook(table[14],reinterpret_cast<void*>(&Dispatch),reinterpret_cast<void**>(&realDispatch)) &&
                        Hook(table[59],reinterpret_cast<void*>(&Indirect),reinterpret_cast<void**>(&realIndirect)) &&
                        Hook((*reinterpret_cast<void***>(queue))[10],reinterpret_cast<void*>(&Execute),reinterpret_cast<void**>(&realExecute));
                    if(!shared) sharedEnabled=replayEnabled=false; // the hooks made so far only classify; nothing is skipped or replayed
                    if(log) log("Shared work once per stereo pair hooks=%u shared=%u replay=%u",unsigned(shared),unsigned(sharedEnabled),unsigned(replayEnabled));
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
bool ReplayRequested() noexcept {
    wchar_t value[8]{};
    return GetEnvironmentVariableW(L"F12020VR_RESEARCH_ONE_FRAME_STEREO",value,8)==1 && value[0]==L'1';
}
void SetSubmitPatch(SubmitPatch patch,void* context) noexcept { submitContext.store(context); submitPatch.store(patch); }
void FrameFreeze() noexcept {
    try { std::lock_guard lock(frameMutex); frameFrozen=true; } catch(...) { }
}
void FrameEnd() noexcept {
    try {
        std::lock_guard lock(frameMutex);
        frameLists.clear(); frameOverflow=frameFrozen=false;
        // This frame's copies, constants and replay are queued: its ring frame is free again once the GPU passes here.
        // The original Signal: ours is never part of a frame's timeline (and the hook would take frameMutex again).
        if(ringOpen && gameQueue && realSignal && SUCCEEDED(realSignal(gameQueue,replayFence.Get(),++replayValue))) {
            ring[ringIndex].fence=replayValue;
            ringIndex=(ringIndex+1)%RingFrames; ringOpen=false;
        }
    } catch(...) { }
}
bool ReplayRight(D3D12_CPU_DESCRIPTOR_HANDLE hud,ReplayPatch patch,void* context,ReplayStats& stats) noexcept {
    stats={};
    if(!replayEnabled || !gameQueue) return false;
    try {
        std::vector<FrameList> plan; // the replay's timeline: game and compute lists, fence signals and waits
        std::vector<D3D12_GPU_VIRTUAL_ADDRESS> scenes;
        std::vector<uint8_t*> targets;
        RingFrame* frame{};
        auto* compute=computeQueue.load();
        {
            std::scoped_lock lock(frameMutex,classMutex);
            stats.recorded=unsigned(frameLists.size());
            const bool overflow=frameOverflow;
            // From the first game list that binds or clears a view-sized target on (clears count: without the
            // G-buffer's and depth's the right eye draws against the left eye's): game lists except those that bind
            // only shared targets, compute lists that read a main-view g_scene, and the fences between them. A list
            // the game has reset since it was submitted is never executed: the replay is refused.
            bool view{},stale{};
            for(const auto& entry:frameLists) {
                if(entry.kind==EventKind::Execute && !entry.compute) view=view || (entry.marks&PerView);
                if(!view) continue;
                if(entry.kind==EventKind::Execute) {
                    if(entry.compute) {
                        const bool perView=compute && ringOpen && std::any_of(entry.scenes.begin(),entry.scenes.begin()+entry.sceneCount,
                                                                             [&](D3D12_GPU_VIRTUAL_ADDRESS a) { return ring[ringIndex].slotOf.count(a)!=0; });
                        if(!perView) continue;
                    } else if((entry.marks&(SharedTarget|ShadowMap)) && !(entry.marks&PerView)) continue;
                    const auto generation=listGenerations.find(entry.list);
                    stale=stale || (generation!=listGenerations.end() ? generation->second : 0u)!=entry.generation;
                } else if(entry.compute && !compute) continue;
                plan.push_back(entry);
            }
            frameLists.clear(); frameOverflow=false;
            if(overflow || stale || !ringOpen) return false;
            frame=&ring[ringIndex];
            if(frame->lists>=CopyListsPerFrame) return false;
            scenes=frame->addresses;
            for(unsigned slot=0;slot<scenes.size();++slot) targets.push_back(staging+UINT64(ringIndex*SlotsPerFrame+slot)*StagingStride);
            stats.redirected=frame->slots; stats.skipped=frame->skipped;
        }
        if(std::none_of(plan.begin(),plan.end(),[](const FrameList& e) { return e.kind==EventKind::Execute && !e.compute; })) return false;
        stats.scenes=unsigned(scenes.size());
        // The right eye's constants into staging (CPU). GPU mode copies them onto the slots on the GPU with no wait for
        // the left eye; CPU mode waits for the left eye's work on both queues, then writes them into the game's buffers.
        if(patch && !patch(context,scenes.data(),unsigned(scenes.size()),targets.data())) return false;
        const bool gpu=GpuConstants();
        if(!gpu) {
            LARGE_INTEGER t0{},t1{},f{}; QueryPerformanceCounter(&t0); QueryPerformanceFrequency(&f);
            const UINT64 left=++timelineValue;
            if(FAILED(realSignal(gameQueue,timelineFence.Get(),left))) return false;
            UINT64 leftCompute{};
            if(compute) { leftCompute=++timelineValue; if(FAILED(realSignal(compute,timelineFence.Get(),leftCompute))) return false; }
            // One fence, two queues: each value in turn (a fence holds the last value signalled).
            for(const UINT64 value:{left,leftCompute}) {
                if(!value || timelineFence->GetCompletedValue()>=value) continue;
                if(FAILED(timelineFence->SetEventOnCompletion(value,replayEvent)) || WaitForSingleObject(replayEvent,250)!=WAIT_OBJECT_0) return false;
            }
            QueryPerformanceCounter(&t1); stats.waitMs=double(t1.QuadPart-t0.QuadPart)*1000.0/double(f.QuadPart);
            for(unsigned slot=0;slot<scenes.size();++slot) sceneconstants::Write(scenes[slot],targets[slot],ReplayBytes);
        }
        {
            std::lock_guard lock(frameMutex);
            auto* allocator=frame->allocators[frame->lists++].Get();
            if(FAILED(copyList->Reset(allocator,nullptr))) return false;
            const UINT64 slotBase=UINT64(ringIndex*SlotsPerFrame)*SlotBytes,stagingBase=UINT64(ringIndex*SlotsPerFrame)*StagingStride;
            for(unsigned slot=0;gpu && slot<scenes.size();++slot)
                copyList->CopyBufferRegion(slotBuffer.Get(),slotBase+UINT64(slot)*SlotBytes,stagingBuffer.Get(),stagingBase+UINT64(slot)*StagingStride,ReplayBytes);
            // The replay draws the HUD again: it starts from a clear target, as the frame did.
            if(hud.ptr) { const float clear[4]{}; copyList->ClearRenderTargetView(hud,clear,0,nullptr); }
            if(FAILED(copyList->Close())) return false;
            ID3D12CommandList* run[]={copyList.Get()};
            realExecute(gameQueue,1,run);
        }
        // The timeline on both queues. The compute queue starts after the constants above; each game fence signalled in
        // the plan becomes a signal of ours, and a wait for it waits for ours instead.
        UINT64 start=++timelineValue;
        if(FAILED(realSignal(gameQueue,timelineFence.Get(),start))) return false;
        std::vector<ID3D12CommandList*> gameBatch,computeBatch;
        std::vector<std::pair<std::pair<const void*,UINT64>,UINT64>> mirrored;
        bool computeStarted{};
        const auto flush=[&](bool onCompute) {
            auto& batch=onCompute ? computeBatch : gameBatch;
            if(batch.empty()) return;
            if(onCompute && !computeStarted) { realWait(compute,timelineFence.Get(),start); computeStarted=true; }
            realExecute(onCompute ? compute : gameQueue,UINT(batch.size()),batch.data());
            if(onCompute) stats.computeReplayed+=unsigned(batch.size()); else stats.replayed+=unsigned(batch.size());
            batch.clear();
        };
        for(const auto& entry:plan) {
            auto* queue=entry.compute ? compute : gameQueue;
            if(entry.kind==EventKind::Execute) { (entry.compute ? computeBatch : gameBatch).push_back(entry.list); continue; }
            const std::pair<const void*,UINT64> key{entry.fence,entry.value};
            if(entry.kind==EventKind::Signal) {
                flush(entry.compute);
                const UINT64 value=++timelineValue;
                realSignal(queue,timelineFence.Get(),value);
                mirrored.push_back({key,value}); ++stats.fences;
                continue;
            }
            // A wait for a signal in the plan waits for its mirror; one for work before the replay is already met.
            const auto found=std::find_if(mirrored.begin(),mirrored.end(),[&](const auto& m) { return m.first==key; });
            if(found==mirrored.end()) continue;
            flush(entry.compute);
            if(entry.compute && !computeStarted) { realWait(compute,timelineFence.Get(),start); computeStarted=true; }
            realWait(queue,timelineFence.Get(),found->second); ++stats.fences;
        }
        flush(true); flush(false);
        // The game queue (the right eye's copy, the next frame) waits for the compute replay to end.
        if(computeStarted) {
            const UINT64 done=++timelineValue;
            realSignal(compute,timelineFence.Get(),done); realWait(gameQueue,timelineFence.Get(),done);
        }
        // Research (F12020VR_RESEARCH_ONE_FRAME_SYNC=1): the CPU waits for the replay to finish, so the game cannot
        // recycle what it reads while it runs.
        static const bool sync=[] { wchar_t v[4]{}; return GetEnvironmentVariableW(L"F12020VR_RESEARCH_ONE_FRAME_SYNC",v,4)==1 && v[0]==L'1'; }();
        if(sync) {
            LARGE_INTEGER t0{},t1{},f{}; QueryPerformanceCounter(&t0); QueryPerformanceFrequency(&f);
            const UINT64 done=++timelineValue;
            if(SUCCEEDED(realSignal(gameQueue,timelineFence.Get(),done)) && timelineFence->GetCompletedValue()<done &&
               SUCCEEDED(timelineFence->SetEventOnCompletion(done,replayEvent))) WaitForSingleObject(replayEvent,250);
            QueryPerformanceCounter(&t1); stats.waitMs=double(t1.QuadPart-t0.QuadPart)*1000.0/double(f.QuadPart);
        }
        return true;
    } catch(...) { return false; }
}
unsigned Redirects() noexcept { return redirects.load(std::memory_order_relaxed); }
unsigned Twins() noexcept { return twinCount.load(std::memory_order_relaxed); }
}
