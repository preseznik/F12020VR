#include "last_frame.h"
#include <MinHook.h>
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
    realBarrier(list,count,barriers);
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
