// Research proxy only (F12020VR_RESEARCH_PATCHES). Adapted from DIRT3VR src/research_patch.cpp
// (0bb2fdf): the file-open trace and the guarded byte patch, which do not depend on the game.
// DiRT 3's traces (settings, saves, devices, AES keys, live seat) and the x86-only call counter and
// stack sampler were not carried over; an x64 sampler would walk frames with RtlVirtualUnwind.
#include "research_patch.h"
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <MinHook.h>
#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

namespace f12020vr::research {
void HookNvapiFunction(unsigned id,void* function) noexcept; // the call recorder, below
namespace {
void (*traceLog)(const char*,...){};
std::atomic<unsigned> traced{};
using CreateFileWFn=HANDLE(WINAPI*)(LPCWSTR,DWORD,DWORD,LPSECURITY_ATTRIBUTES,DWORD,DWORD,HANDLE);
using CreateFileAFn=HANDLE(WINAPI*)(LPCSTR,DWORD,DWORD,LPSECURITY_ATTRIBUTES,DWORD,DWORD,HANDLE);
CreateFileWFn realCreateFileW{};
CreateFileAFn realCreateFileA{};
// Logs each opened path once per call (capped), so a run shows which data files the game reads.
void Trace(const std::string& path,DWORD access) {
    if(path.rfind("\\\\?\\",0)==0 || path.rfind("\\\\.\\",0)==0) return; // Device polling (HID, pipes).
    if(traced.fetch_add(1)>=20000) return;
    traceLog("Research file open access=0x%lx path=%s",access,path.c_str());
}
HANDLE WINAPI TraceCreateFileW(LPCWSTR name,DWORD access,DWORD share,LPSECURITY_ATTRIBUTES security,DWORD disposition,DWORD flags,HANDLE templ) {
    if(name) {
        const int size=WideCharToMultiByte(CP_UTF8,0,name,-1,nullptr,0,nullptr,nullptr);
        if(size>0 && size<4096) { std::string text(size-1,'\0'); WideCharToMultiByte(CP_UTF8,0,name,-1,text.data(),size,nullptr,nullptr); Trace(text,access); }
    }
    return realCreateFileW(name,access,share,security,disposition,flags,templ);
}
HANDLE WINAPI TraceCreateFileA(LPCSTR name,DWORD access,DWORD share,LPSECURITY_ATTRIBUTES security,DWORD disposition,DWORD flags,HANDLE templ) {
    if(name) Trace(name,access);
    return realCreateFileA(name,access,share,security,disposition,flags,templ);
}
void InstallFileTrace(void (*log)(const char*,...)) {
    wchar_t flag[8]{};
    if(GetEnvironmentVariableW(L"F12020VR_RESEARCH_FILE_TRACE",flag,8)!=1 || flag[0]!=L'1') return;
    traceLog=log;
    const auto initialized=MH_Initialize();
    if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { log("Research file trace unavailable: MinHook=%d",initialized); return; }
    const auto wide=MH_CreateHookApi(L"kernel32",  "CreateFileW",reinterpret_cast<void*>(&TraceCreateFileW),reinterpret_cast<void**>(&realCreateFileW));
    const auto narrow=MH_CreateHookApi(L"kernel32","CreateFileA",reinterpret_cast<void*>(&TraceCreateFileA),reinterpret_cast<void**>(&realCreateFileA));
    const auto enabled=MH_EnableHook(MH_ALL_HOOKS);
    log("Research file trace installed wide=%d narrow=%d enabled=%d",wide,narrow,enabled);
}
// DLL block (ProJict b7916be0): with F12020VR_RESEARCH_BLOCK_DLL="nvapi64.dll[,…]" the named libraries fail to load
// (ERROR_MOD_NOT_FOUND), as on a PC without them, so the game takes its fallback path. Lab runs only.
std::vector<std::wstring> blockedDlls;
std::atomic<unsigned> blockedLoads{};
using LoadLibraryExWFn=HMODULE(WINAPI*)(LPCWSTR,HANDLE,DWORD);
using LoadLibraryExAFn=HMODULE(WINAPI*)(LPCSTR,HANDLE,DWORD);
using LoadLibraryWFn=HMODULE(WINAPI*)(LPCWSTR);
using LoadLibraryAFn=HMODULE(WINAPI*)(LPCSTR);
LoadLibraryExWFn realLoadLibraryExW{};
LoadLibraryExAFn realLoadLibraryExA{};
LoadLibraryWFn realLoadLibraryW{};
LoadLibraryAFn realLoadLibraryA{};
bool Blocked(const std::wstring& path) {
    const auto slash=path.find_last_of(L"\\/");
    const auto name=slash==std::wstring::npos ? path : path.substr(slash+1);
    for(const auto& item:blockedDlls) if(_wcsicmp(name.c_str(),item.c_str())==0) {
        if(blockedLoads.fetch_add(1)<16 && traceLog) traceLog("Research DLL block refused %ls",name.c_str());
        return true;
    }
    return false;
}
std::wstring Wide(LPCSTR text) {
    if(!text) return {};
    const int size=MultiByteToWideChar(CP_ACP,0,text,-1,nullptr,0);
    if(size<=0 || size>32768) return {};
    std::wstring value(size-1,L'\0');
    MultiByteToWideChar(CP_ACP,0,text,-1,value.data(),size);
    return value;
}
// NVAPI observer (ProJict b7916be0): with F12020VR_RESEARCH_NVAPI=1 every nvapi_QueryInterface(id) is logged once per
// id with the asking module; F12020VR_RESEARCH_NVAPI_DENY="0x…,0x…" answers those ids with null, as a driver without
// the function would. nvapi_QueryInterface is reached through a function pointer into nvapi64.dll, so the ordinary
// x64 convention holds and a C++ detour is safe.
using NvQueryInterfaceFn=void* (__cdecl*)(unsigned);
NvQueryInterfaceFn realNvQueryInterface{};
std::mutex nvapiMutex;
std::vector<unsigned> nvapiSeen,nvapiDeny;
bool nvapiObserve{};
void* __cdecl ObserveNvQueryInterface(unsigned id) {
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    bool denied=false,first=false;
    {
        std::lock_guard lock(nvapiMutex);
        denied=std::find(nvapiDeny.begin(),nvapiDeny.end(),id)!=nvapiDeny.end();
        if(std::find(nvapiSeen.begin(),nvapiSeen.end(),id)==nvapiSeen.end() && nvapiSeen.size()<512) { nvapiSeen.push_back(id); first=true; }
    }
    void* result=denied ? nullptr : realNvQueryInterface(id);
    if(first && result) HookNvapiFunction(id,result);
    if(first && traceLog) {
        HMODULE module{}; wchar_t name[MAX_PATH]{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(caller),&module);
        if(module) GetModuleFileNameW(module,name,MAX_PATH);
        const wchar_t* file=wcsrchr(name,L'\\');
        traceLog("Research NVAPI query id=0x%08x from=%ls+0x%llx result=%s",id,file ? file+1 : name,
                 static_cast<unsigned long long>(caller-reinterpret_cast<uintptr_t>(module)),denied ? "denied" : (result ? "ok" : "null"));
    }
    return result;
}
void InstallNvapiObserver(HMODULE nvapi) {
    static std::once_flag once;
    std::call_once(once,[nvapi] {
        auto* target=reinterpret_cast<void*>(GetProcAddress(nvapi,"nvapi_QueryInterface"));
        if(!target) { if(traceLog) traceLog("Research NVAPI observer: nvapi_QueryInterface missing"); return; }
        const auto created=MH_CreateHook(target,reinterpret_cast<void*>(&ObserveNvQueryInterface),reinterpret_cast<void**>(&realNvQueryInterface));
        const auto enabled=created==MH_OK ? MH_EnableHook(target) : created;
        if(traceLog) traceLog("Research NVAPI observer installed create=%d enable=%d deny=%zu",created,enabled,nvapiDeny.size());
    });
}
// After a successful load: nvapi64.dll gets the observer before the caller can query it.
HMODULE Loaded(HMODULE module) {
    if(module && nvapiObserve) {
        const auto nvapi=GetModuleHandleW(L"nvapi64.dll");
        if(nvapi==module) InstallNvapiObserver(module);
    }
    return module;
}
HMODULE WINAPI BlockLoadLibraryExW(LPCWSTR name,HANDLE file,DWORD flags) {
    if(name && Blocked(name)) { SetLastError(ERROR_MOD_NOT_FOUND); return nullptr; }
    return Loaded(realLoadLibraryExW(name,file,flags));
}
HMODULE WINAPI BlockLoadLibraryExA(LPCSTR name,HANDLE file,DWORD flags) {
    if(name && Blocked(Wide(name))) { SetLastError(ERROR_MOD_NOT_FOUND); return nullptr; }
    return Loaded(realLoadLibraryExA(name,file,flags));
}
HMODULE WINAPI BlockLoadLibraryW(LPCWSTR name) {
    if(name && Blocked(name)) { SetLastError(ERROR_MOD_NOT_FOUND); return nullptr; }
    return Loaded(realLoadLibraryW(name));
}
HMODULE WINAPI BlockLoadLibraryA(LPCSTR name) {
    if(name && Blocked(Wide(name))) { SetLastError(ERROR_MOD_NOT_FOUND); return nullptr; }
    return Loaded(realLoadLibraryA(name));
}
void InstallDllBlock(void (*log)(const char*,...)) {
    wchar_t text[256]{};
    const auto length=GetEnvironmentVariableW(L"F12020VR_RESEARCH_BLOCK_DLL",text,256);
    char deny[1024]{};
    const auto denyLength=GetEnvironmentVariableA("F12020VR_RESEARCH_NVAPI_DENY",deny,sizeof(deny));
    wchar_t observe[8]{};
    nvapiObserve=(GetEnvironmentVariableW(L"F12020VR_RESEARCH_NVAPI",observe,8)==1 && observe[0]==L'1') || (denyLength && denyLength<sizeof(deny));
    if(denyLength && denyLength<sizeof(deny)) {
        for(const char* p=deny;*p;) {
            char* end{};
            const auto value=std::strtoul(p,&end,16);
            if(end==p) break;
            nvapiDeny.push_back(static_cast<unsigned>(value));
            p=*end==',' ? end+1 : end;
        }
    }
    if((!length || length>=256) && !nvapiObserve) return;
    std::wstring list(length && length<256 ? std::wstring(text,length) : std::wstring{});
    for(size_t start=0;start<=list.size();) {
        const auto end=list.find(L',',start);
        auto item=list.substr(start,end==std::wstring::npos ? std::wstring::npos : end-start);
        if(!item.empty() && item.size()<64 && item.find_first_of(L"\\/:")==std::wstring::npos) blockedDlls.push_back(item);
        if(end==std::wstring::npos) break;
        start=end+1;
    }
    traceLog=log;
    for(const auto& item:blockedDlls) log("Research DLL block %ls already_loaded=%u",item.c_str(),unsigned(GetModuleHandleW(item.c_str())!=nullptr));
    const auto initialized=MH_Initialize();
    if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { log("Research DLL block unavailable: MinHook=%d",initialized); return; }
    const int a=MH_CreateHookApi(L"kernelbase","LoadLibraryExW",reinterpret_cast<void*>(&BlockLoadLibraryExW),reinterpret_cast<void**>(&realLoadLibraryExW));
    const int b=MH_CreateHookApi(L"kernelbase","LoadLibraryExA",reinterpret_cast<void*>(&BlockLoadLibraryExA),reinterpret_cast<void**>(&realLoadLibraryExA));
    const int c=MH_CreateHookApi(L"kernelbase","LoadLibraryW",reinterpret_cast<void*>(&BlockLoadLibraryW),reinterpret_cast<void**>(&realLoadLibraryW));
    const int d=MH_CreateHookApi(L"kernelbase","LoadLibraryA",reinterpret_cast<void*>(&BlockLoadLibraryA),reinterpret_cast<void**>(&realLoadLibraryA));
    const int enabled=MH_EnableHook(MH_ALL_HOOKS);
    log("Research DLL block installed exw=%d exa=%d w=%d a=%d enabled=%d nvapi_observer=%u deny=%zu",a,b,c,d,enabled,unsigned(nvapiObserve),nvapiDeny.size());
    if(nvapiObserve) if(const auto nvapi=GetModuleHandleW(L"nvapi64.dll")) InstallNvapiObserver(nvapi); // already loaded
}
// The loaded image's size from its own PE header; 0 when the header is not as expected.
size_t ImageSize(const uint8_t* image) {
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE) return 0;
    const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS*>(image+dos->e_lfanew);
    return nt->Signature==IMAGE_NT_SIGNATURE ? nt->OptionalHeader.SizeOfImage : 0;
}

// Projection observer (ProJict 77efeb41, docs/research/render-boundary.md). With
// F12020VR_RESEARCH_PROJECTIONS=1, hooks the camera projection builder 153aed0(params, out matrix, bool)
// after its first 16 bytes match, and records per call site (return address) how often it runs and the
// last camera parameters, with the first sighting's call stack. Tick logs a summary every 120 presents.
// Passive: the MASM entry thunk (research_observer_x64.asm) restores every register and tail-jumps into
// the original, because whole-program-optimised callers keep live values in volatile registers.
constexpr uintptr_t ProjectionBuilderRva=0x153aed0;
constexpr uint8_t ProjectionBuilderBytes[16]={0x48,0x83,0xec,0x78,0xf3,0x0f,0x10,0x61,0x24,0xf3,0x0f,0x10,0x59,0x2c,0x0f,0x29};
uintptr_t imageBase{};
struct ProjectionCaller {
    uintptr_t rva{};
    uint64_t total{},window{};
    float params[23]{}; // the camera parameter block up to the projection offsets (0x5c bytes)
    bool flag{};
    DWORD thread{};
    uintptr_t stack[6]{};
};
std::mutex projectionMutex;
ProjectionCaller projectionCallers[96];
size_t projectionCallerCount{};
std::atomic<uint64_t> projectionCalls{};

}
}

// Camera command observer (ProJict 67f01b81). With F12020VR_RESEARCH_CAMERAS=1, hooks the set-camera command handler
// 148a2e0(handler, command, payload) after its first 16 bytes match (docs/research/render-boundary.md). Per handler:
// command counts by type (4 world matrix, 5 projection parameters, 8 both, 7 two floats, 6 a byte, 2/3 resource),
// the last parameters and world matrix, the holder, the threads, and how many commands ran during a Present.
namespace f12020vr::research {
namespace {
constexpr uintptr_t CameraCommandRva=0x148a2e0;
constexpr uint8_t CameraCommandBytes[16]={0x48,0x89,0x74,0x24,0x18,0x48,0x89,0x7c,0x24,0x20,0x55,0x48,0x8d,0xac,0x24,0x00};
struct CameraHandler {
    uintptr_t handler{},holder{},returnRva{};
    uint64_t total{},window{},byType[10]{},duringPresent{};
    uint64_t lastFrame{},perFrameMax{},perFrame{};
    float params[28]{},world[16]{},extra[2]{};
    bool haveParams{},haveWorld{},haveExtra{};
    DWORD threads[4]{}; unsigned threadCount{};
};
std::mutex cameraMutex;
CameraHandler cameraHandlers[64];
size_t cameraHandlerCount{};
std::atomic<uint64_t> cameraCommands{},presentNumber{};
std::atomic<bool> inPresent{};
bool cameraObserver{};
}
}

// Call recorder (ProJict b7916be0): with F12020VR_RESEARCH_CALLS=1, every D3D11 device and context method of the
// game's main device, and every NVAPI function anyone obtains, enters through a generic thunk
// (research_calls_x64.asm) that records the call in a ring and asks the main device whether it is still alive. The
// first call that finds it removed dumps the ring: what ran just before the driver dropped the device.
extern "C" void* f12020vrCallOriginals[256]={};
extern "C" void* f12020vrCallThunks[256];
namespace f12020vr::research {
namespace {
constexpr unsigned CallSlots=256,RingSize=8192;
// Calls whose arguments are worth describing: a UAV clear (its view), UAV bindings (count, first view), dispatches.
enum class CallKind : uint8_t { Other, ClearUav, SetCsUavs, SetGraphicsUavs, Dispatch };
struct CallSlot { char name[48]; CallKind kind; };
CallSlot callSlots[CallSlots];
std::atomic<unsigned> callSlotCount{};
struct CallRecord { uint16_t slot; DWORD thread; LONGLONG time; uintptr_t a1,a2; char detail[72]; };
CallRecord callRing[RingSize];
std::atomic<uint64_t> callIndex{};
std::atomic<ID3D11Device*> watchedDevice{};
std::atomic<bool> removalSeen{},callsRequested{};
void (*callLog)(const char*,...){};
std::mutex callMutex;

const char* const DeviceMethods[]={"","","","CreateBuffer","CreateTexture1D","CreateTexture2D","CreateTexture3D","CreateShaderResourceView",
    "CreateUnorderedAccessView","CreateRenderTargetView","CreateDepthStencilView","CreateInputLayout","CreateVertexShader","CreateGeometryShader",
    "CreateGeometryShaderWithStreamOutput","CreatePixelShader","CreateHullShader","CreateDomainShader","CreateComputeShader","CreateClassLinkage",
    "CreateBlendState","CreateDepthStencilState","CreateRasterizerState","CreateSamplerState","CreateQuery","CreatePredicate","CreateCounter",
    "CreateDeferredContext","OpenSharedResource","CheckFormatSupport","CheckMultisampleQualityLevels","CheckCounterInfo","CheckCounter","CheckFeatureSupport"};
const char* const ContextMethods[]={"","","","","","","","VSSetConstantBuffers","PSSetShaderResources","PSSetShader","PSSetSamplers","VSSetShader",
    "DrawIndexed","Draw","Map","Unmap","PSSetConstantBuffers","IASetInputLayout","IASetVertexBuffers","IASetIndexBuffer","DrawIndexedInstanced",
    "DrawInstanced","GSSetConstantBuffers","GSSetShader","IASetPrimitiveTopology","VSSetShaderResources","VSSetSamplers","Begin","End","GetData",
    "SetPredication","GSSetShaderResources","GSSetSamplers","OMSetRenderTargets","OMSetRenderTargetsAndUnorderedAccessViews","OMSetBlendState",
    "OMSetDepthStencilState","SOSetTargets","DrawAuto","DrawIndexedInstancedIndirect","DrawInstancedIndirect","Dispatch","DispatchIndirect",
    "RSSetState","RSSetViewports","RSSetScissorRects","CopySubresourceRegion","CopyResource","UpdateSubresource","CopyStructureCount",
    "ClearRenderTargetView","ClearUnorderedAccessViewUint","ClearUnorderedAccessViewFloat","ClearDepthStencilView","GenerateMips",
    "SetResourceMinLOD","GetResourceMinLOD","ResolveSubresource","ExecuteCommandList","HSSetShaderResources","HSSetShader","HSSetSamplers",
    "HSSetConstantBuffers","DSSetShaderResources","DSSetShader","DSSetSamplers","DSSetConstantBuffers","CSSetShaderResources",
    "CSSetUnorderedAccessViews","CSSetShader","CSSetSamplers","CSSetConstantBuffers"};

// Hooks target through the next free slot; duplicates (one function behind several vtable entries) keep the first.
void HookCall(void* target,const char* name) {
    std::lock_guard lock(callMutex);
    const auto slot=callSlotCount.load();
    if(!target || slot>=CallSlots) return;
    const auto created=MH_CreateHook(target,f12020vrCallThunks[slot],&f12020vrCallOriginals[slot]);
    if(created!=MH_OK) return;
    strncpy_s(callSlots[slot].name,name,_TRUNCATE);
    const std::string_view text(name);
    callSlots[slot].kind=text.ends_with("ClearUnorderedAccessViewUint") || text.ends_with("ClearUnorderedAccessViewFloat") ? CallKind::ClearUav :
        text.ends_with("CSSetUnorderedAccessViews") ? CallKind::SetCsUavs : text.ends_with("OMSetRenderTargetsAndUnorderedAccessViews") ? CallKind::SetGraphicsUavs :
        text.ends_with("::Dispatch") ? CallKind::Dispatch : CallKind::Other;
    callSlotCount.store(slot+1);
    MH_EnableHook(target);
}

void HookVtable(void* object,const char* prefix,const char* const* names,unsigned first,unsigned last,const unsigned* extra=nullptr,unsigned extras=0) {
    auto** table=*reinterpret_cast<void***>(object);
    char name[48]{};
    for(unsigned i=first;i<=last;++i) {
        snprintf(name,sizeof(name),"%s%s",prefix,names[i]);
        HookCall(table[i],name);
    }
    for(unsigned i=0;i<extras;++i) {
        snprintf(name,sizeof(name),"%s#%u",prefix,extra[i]);
        HookCall(table[extra[i]],name);
    }
}

void DumpCalls(unsigned slot,HRESULT reason,uint64_t index) {
    if(!callLog) return;
    LARGE_INTEGER frequency{}; QueryPerformanceFrequency(&frequency);
    const auto now=callRing[index&(RingSize-1)].time;
    callLog("Research calls: device removal first seen entering %s thread=%lu reason=0x%08lx after %llu calls; the last 400 calls (all threads):",
            callSlots[slot].name,GetCurrentThreadId(),static_cast<unsigned long>(reason),static_cast<unsigned long long>(index));
    const uint64_t count=std::min<uint64_t>(index,400);
    for(uint64_t back=count;back>0;--back) {
        const auto& r=callRing[(index-back)&(RingSize-1)];
        callLog("  %8.3f ms thread=%lu %s %s",1000.0*double(r.time-now)/double(frequency.QuadPart),r.thread,r.slot<CallSlots ? callSlots[r.slot].name : "?",r.detail);
    }
    void* frames[16]{};
    const auto captured=RtlCaptureStackBackTrace(1,16,frames,nullptr);
    for(USHORT i=0;i<captured;++i) {
        HMODULE module{}; wchar_t file[MAX_PATH]{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(frames[i]),&module);
        if(module) GetModuleFileNameW(module,file,MAX_PATH);
        const wchar_t* base=wcsrchr(file,L'\\');
        callLog("  stack %u %ls+0x%llx",unsigned(i),base ? base+1 : file,static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(frames[i])-reinterpret_cast<uintptr_t>(module)));
    }
}
}

void HookNvapiFunction(unsigned id,void* function) noexcept {
    try {
        if(!callsRequested.load() || !function) return;
        char name[48]{}; snprintf(name,sizeof(name),"NvAPI 0x%08x",id);
        HookCall(function,name);
    } catch(...) { }
}

void InstallCallRecorder(ID3D11Device* device,void (*log)(const char*,...)) noexcept {
    try {
        wchar_t flag[8]{};
        if(!device || GetEnvironmentVariableW(L"F12020VR_RESEARCH_CALLS",flag,8)!=1 || flag[0]!=L'1' || watchedDevice.load()) return;
        callLog=log;
        const auto initialized=MH_Initialize();
        if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { log("Research calls unavailable: MinHook=%d",initialized); return; }
        HookVtable(device,"Device::",DeviceMethods,3,33);
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> immediate;
        device->GetImmediateContext(&immediate);
        const unsigned tail[]={110,111,114}; // ClearState, Flush, FinishCommandList
        if(immediate) HookVtable(immediate.Get(),"Context::",ContextMethods,7,71,tail,3);
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> deferred;
        if(SUCCEEDED(device->CreateDeferredContext(0,&deferred)) && deferred) HookVtable(deferred.Get(),"Deferred::",ContextMethods,7,71,tail,3);
        callsRequested=true;
        watchedDevice=device;
        log("Research calls recording device=%p slots=%u deferred=%u",device,callSlotCount.load(),unsigned(deferred!=nullptr));
    } catch(...) { }
}
}

namespace f12020vr::research {
namespace {
// "uav fmt=… dim=… res=WxHxD/fmt" for a view that is alive during the call.
void DescribeUav(ID3D11UnorderedAccessView* view,char* out,size_t size) {
    if(!view) { snprintf(out,size,"uav=null"); return; }
    D3D11_UNORDERED_ACCESS_VIEW_DESC desc{}; view->GetDesc(&desc);
    Microsoft::WRL::ComPtr<ID3D11Resource> resource; view->GetResource(&resource);
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture; Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
    if(resource && SUCCEEDED(resource.As(&texture))) {
        D3D11_TEXTURE2D_DESC t{}; texture->GetDesc(&t);
        snprintf(out,size,"uav fmt=%u dim=%u tex %ux%ux%u fmt=%u",unsigned(desc.Format),unsigned(desc.ViewDimension),t.Width,t.Height,t.ArraySize,unsigned(t.Format));
    } else if(resource && SUCCEEDED(resource.As(&buffer))) {
        D3D11_BUFFER_DESC b{}; buffer->GetDesc(&b);
        snprintf(out,size,"uav fmt=%u dim=%u buf %u bytes stride=%u misc=0x%x first=%u n=%u flags=0x%x",unsigned(desc.Format),unsigned(desc.ViewDimension),
                 b.ByteWidth,b.StructureByteStride,b.MiscFlags,desc.Buffer.FirstElement,desc.Buffer.NumElements,desc.Buffer.Flags);
    } else snprintf(out,size,"uav fmt=%u dim=%u",unsigned(desc.Format),unsigned(desc.ViewDimension));
}
}
}

extern "C" void f12020vrRecordCall(unsigned slot,uintptr_t self,uintptr_t a1,uintptr_t a2) noexcept {
    using namespace f12020vr::research;
    const auto index=callIndex.fetch_add(1,std::memory_order_relaxed);
    auto& record=callRing[index&(RingSize-1)];
    record.slot=static_cast<uint16_t>(slot); record.thread=GetCurrentThreadId();
    QueryPerformanceCounter(reinterpret_cast<LARGE_INTEGER*>(&record.time));
    record.a1=a1; record.a2=a2; record.detail[0]='\0';
    try {
        switch(slot<CallSlots ? callSlots[slot].kind : CallKind::Other) {
        case CallKind::ClearUav: DescribeUav(reinterpret_cast<ID3D11UnorderedAccessView*>(a1),record.detail,sizeof(record.detail)); break;
        case CallKind::SetCsUavs: snprintf(record.detail,sizeof(record.detail),"start=%u count=%u",unsigned(a1),unsigned(a2)); break;
        case CallKind::Dispatch: snprintf(record.detail,sizeof(record.detail),"groups x=%u y=%u",unsigned(a1),unsigned(a2)); break;
        default: break;
        }
    } catch(...) { }
    (void)self;
    if(removalSeen.load(std::memory_order_relaxed)) return;
    auto* device=watchedDevice.load(std::memory_order_relaxed);
    if(!device) return;
    const HRESULT reason=device->GetDeviceRemovedReason();
    if(SUCCEEDED(reason) || removalSeen.exchange(true)) return;
    try { DumpCalls(slot,reason,index); } catch(...) { }
}

extern "C" void* f12020vrRealCameraCommand=nullptr;
extern "C" void f12020vrCameraCommandThunk();
// Called by the thunk before the original runs; reads the payload only.
extern "C" void f12020vrRecordCameraCommand(uintptr_t handler,const int* command,const float* payload,uintptr_t returnAddress) noexcept {
    using namespace f12020vr::research;
    try {
        if(!command || !payload) return;
        ++cameraCommands;
        const int type=*command;
        const auto frame=presentNumber.load();
        const bool presenting=inPresent.load();
        std::lock_guard lock(cameraMutex);
        CameraHandler* entry=nullptr;
        for(size_t i=0;i<cameraHandlerCount;++i) if(cameraHandlers[i].handler==handler) { entry=&cameraHandlers[i]; break; }
        if(!entry) {
            if(cameraHandlerCount==std::size(cameraHandlers)) return;
            entry=&cameraHandlers[cameraHandlerCount++];
            entry->handler=handler; entry->returnRva=returnAddress-imageBase;
        }
        ++entry->total; ++entry->window;
        if(type>=0 && type<10) ++entry->byType[type];
        if(presenting) ++entry->duringPresent;
        if(frame!=entry->lastFrame) { entry->lastFrame=frame; entry->perFrame=0; }
        entry->perFrameMax=std::max(entry->perFrameMax,++entry->perFrame);
        entry->holder=*reinterpret_cast<const uintptr_t*>(handler+0x10);
        const DWORD thread=GetCurrentThreadId();
        bool known=false;
        for(unsigned i=0;i<entry->threadCount;++i) known|=entry->threads[i]==thread;
        if(!known && entry->threadCount<std::size(entry->threads)) entry->threads[entry->threadCount++]=thread;
        if(type==5) { std::memcpy(entry->params,payload,sizeof(entry->params)); entry->haveParams=true; }
        if(type==4) { std::memcpy(entry->world,payload,sizeof(entry->world)); entry->haveWorld=true; }
        if(type==8) {
            std::memcpy(entry->params,payload+4,sizeof(entry->params)); entry->haveParams=true;
            std::memcpy(entry->world,payload+32,sizeof(entry->world)); entry->haveWorld=true;
        }
        if(type==7) { std::memcpy(entry->extra,payload,sizeof(entry->extra)); entry->haveExtra=true; }
    } catch(...) { }
}

extern "C" void* f12020vrRealProjection=nullptr;
extern "C" void f12020vrProjectionThunk();
// Called by the thunk before the original runs; must not throw.
extern "C" void f12020vrRecordProjection(const float* params,float*,unsigned char flag,uintptr_t returnAddress) noexcept {
    using namespace f12020vr::research;
    ++projectionCalls;
    const auto site=returnAddress-imageBase;
    std::lock_guard lock(projectionMutex);
    ProjectionCaller* entry=nullptr;
    for(size_t i=0;i<projectionCallerCount;++i) if(projectionCallers[i].rva==site) { entry=&projectionCallers[i]; break; }
    if(!entry) {
        if(projectionCallerCount==std::size(projectionCallers)) return;
        entry=&projectionCallers[projectionCallerCount++];
        entry->rva=site;
        void* frames[7]{};
        const auto captured=RtlCaptureStackBackTrace(1,7,frames,nullptr);
        for(USHORT i=0;i<captured && i<6;++i) entry->stack[i]=reinterpret_cast<uintptr_t>(frames[i])-imageBase;
    }
    ++entry->total; ++entry->window;
    std::memcpy(entry->params,params,sizeof(entry->params));
    entry->flag=flag!=0;
    entry->thread=GetCurrentThreadId();
}

namespace f12020vr::research {
namespace {

void InstallProjectionObserver(void (*log)(const char*,...)) {
    wchar_t flag[8]{};
    if(GetEnvironmentVariableW(L"F12020VR_RESEARCH_PROJECTIONS",flag,8)!=1 || flag[0]!=L'1') return;
    imageBase=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    auto* target=reinterpret_cast<uint8_t*>(imageBase+ProjectionBuilderRva);
    if(std::memcmp(target,ProjectionBuilderBytes,sizeof(ProjectionBuilderBytes))) { log("Research projection observer refused: bytes at 0x%llx differ",static_cast<unsigned long long>(ProjectionBuilderRva)); return; }
    const auto initialized=MH_Initialize();
    if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { log("Research projection observer unavailable: MinHook=%d",initialized); return; }
    const auto created=MH_CreateHook(target,reinterpret_cast<void*>(&f12020vrProjectionThunk),&f12020vrRealProjection);
    const auto enabled=created==MH_OK ? MH_EnableHook(target) : created;
    log("Research projection observer installed at 0x%llx create=%d enable=%d",static_cast<unsigned long long>(ProjectionBuilderRva),created,enabled);
}

bool EnvironmentFlag(const wchar_t* name) {
    wchar_t flag[8]{};
    return GetEnvironmentVariableW(name,flag,8)==1 && flag[0]==L'1';
}

void InstallCameraObserver(void (*log)(const char*,...)) {
    if(!EnvironmentFlag(L"F12020VR_RESEARCH_CAMERAS")) return;
    imageBase=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if(EnvironmentFlag(L"F12020VR_STEREO")) { cameraObserver=true; log("Research camera observer runs inside the stereo camera hook"); return; }
    auto* target=reinterpret_cast<uint8_t*>(imageBase+CameraCommandRva);
    if(std::memcmp(target,CameraCommandBytes,sizeof(CameraCommandBytes))) { log("Research camera observer refused: bytes at 0x%llx differ",static_cast<unsigned long long>(CameraCommandRva)); return; }
    const auto initialized=MH_Initialize();
    if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { log("Research camera observer unavailable: MinHook=%d",initialized); return; }
    const auto created=MH_CreateHook(target,reinterpret_cast<void*>(&f12020vrCameraCommandThunk),&f12020vrRealCameraCommand);
    const auto enabled=created==MH_OK ? MH_EnableHook(target) : created;
    cameraObserver=enabled==MH_OK;
    log("Research camera observer installed at 0x%llx create=%d enable=%d",static_cast<unsigned long long>(CameraCommandRva),created,enabled);
}

void LogCameras(void (*log)(const char*,...),uint64_t presents) {
    std::lock_guard lock(cameraMutex);
    log("Research cameras present=%llu commands=%llu handlers=%zu",static_cast<unsigned long long>(presents),
        static_cast<unsigned long long>(cameraCommands.load()),cameraHandlerCount);
    for(size_t i=0;i<cameraHandlerCount;++i) {
        auto& c=cameraHandlers[i];
        if(!c.window) continue;
        const float* p=c.params; const float* w=c.world;
        const float depth=p[0x44/4]-p[0x50/4];
        const float hfov=c.haveParams && depth!=0.f ? 2.f*std::atan(p[0x34/4]*.5f/std::fabs(depth))*57.29578f : 0.f;
        const float vfov=c.haveParams && depth!=0.f ? 2.f*std::atan(p[0x38/4]*.5f/std::fabs(depth))*57.29578f : 0.f;
        log("  handler=%p holder=%p from=%llx window=%llu total=%llu types=[2:%llu 3:%llu 4:%llu 5:%llu 6:%llu 7:%llu 8:%llu 9:%llu] per_frame_max=%llu during_present=%llu threads=%lu,%lu,%lu,%lu",
            reinterpret_cast<void*>(c.handler),reinterpret_cast<void*>(c.holder),static_cast<unsigned long long>(c.returnRva),
            static_cast<unsigned long long>(c.window),static_cast<unsigned long long>(c.total),
            static_cast<unsigned long long>(c.byType[2]),static_cast<unsigned long long>(c.byType[3]),static_cast<unsigned long long>(c.byType[4]),
            static_cast<unsigned long long>(c.byType[5]),static_cast<unsigned long long>(c.byType[6]),static_cast<unsigned long long>(c.byType[7]),
            static_cast<unsigned long long>(c.byType[8]),static_cast<unsigned long long>(c.byType[9]),
            static_cast<unsigned long long>(c.perFrameMax),static_cast<unsigned long long>(c.duringPresent),
            c.threads[0],c.threads[1],c.threads[2],c.threads[3]);
        if(c.haveParams) log("    params persp=%.2f near=%.3f far=%.1f w=%.4f h=%.4f center=(%.3f,%.3f,%.3f) origin=(%.3f,%.3f,%.3f) offset=(%.4f,%.4f) eyeSep=%.4f hfov=%.1f vfov=%.1f tail=(%.3f,%.3f,%.3f)",
            p[0x24/4],p[0x2c/4],p[0x30/4],p[0x34/4],p[0x38/4],p[0x3c/4],p[0x40/4],p[0x44/4],p[0x48/4],p[0x4c/4],p[0x50/4],p[0x54/4],p[0x58/4],p[0],hfov,vfov,p[0x5c/4],p[0x60/4],p[0x68/4]);
        if(c.haveWorld) log("    world x=(%.3f,%.3f,%.3f,%.3f) y=(%.3f,%.3f,%.3f,%.3f) z=(%.3f,%.3f,%.3f,%.3f) t=(%.3f,%.3f,%.3f,%.3f)",
            w[0],w[1],w[2],w[3],w[4],w[5],w[6],w[7],w[8],w[9],w[10],w[11],w[12],w[13],w[14],w[15]);
        if(c.haveExtra) log("    type7=(%.6f,%.6f)",c.extra[0],c.extra[1]);
        c.window=0;
    }
}
}

namespace {
std::mutex debugMutex;
std::vector<Microsoft::WRL::ComPtr<ID3D11InfoQueue>> debugQueues;
std::atomic<unsigned> debugLines{};
bool DebugRequested() { return EnvironmentFlag(L"F12020VR_RESEARCH_D3D_DEBUG"); }

// Every stored message of every debug device, then cleared; at most 4000 lines a session.
void DrainDebugMessages(void (*log)(const char*,...)) noexcept {
    try {
        std::lock_guard lock(debugMutex);
        for(size_t device=0;device<debugQueues.size();++device) {
            auto& queue=debugQueues[device];
            const auto count=queue->GetNumStoredMessages();
            for(UINT64 i=0;i<count;++i) {
                SIZE_T size{};
                if(FAILED(queue->GetMessage(i,nullptr,&size)) || !size || size>65536) continue;
                std::vector<char> buffer(size);
                auto* message=reinterpret_cast<D3D11_MESSAGE*>(buffer.data());
                if(FAILED(queue->GetMessage(i,message,&size))) continue;
                if(debugLines.fetch_add(1)>=4000) break;
                static const char* severities[]={"CORRUPTION","ERROR","WARNING","INFO","MESSAGE"};
                log("D3D11 debug device=%zu severity=%s category=%d id=%d %.*s",device,
                    message->Severity<5 ? severities[message->Severity] : "?",int(message->Category),int(message->ID),
                    int(message->DescriptionByteLength),message->pDescription);
            }
            queue->ClearStoredMessages();
        }
    } catch(...) { }
}
}

// F12020VR_RESEARCH_DEVICE_FLAGS="0x8" adds creation flags to every device the game creates (lab runs only), e.g.
// D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS.
unsigned DeviceFlags(unsigned flags) noexcept {
    try {
        if(DebugRequested()) flags|=D3D11_CREATE_DEVICE_DEBUG;
        char text[16]{};
        const auto length=GetEnvironmentVariableA("F12020VR_RESEARCH_DEVICE_FLAGS",text,sizeof(text));
        if(length && length<sizeof(text)) flags|=static_cast<unsigned>(std::strtoul(text,nullptr,16));
        return flags;
    } catch(...) { return flags; }
}

void ObserveDebugDevice(ID3D11Device* device,void (*log)(const char*,...)) noexcept {
    try {
        if(!device || !DebugRequested()) return;
        Microsoft::WRL::ComPtr<ID3D11InfoQueue> queue;
        if(FAILED(device->QueryInterface(IID_PPV_ARGS(&queue)))) { log("D3D11 debug layer unavailable for device=%p",device); return; }
        queue->SetMessageCountLimit(4096);
        // Errors, corruption and warnings; the many INFO state messages stay out.
        D3D11_MESSAGE_SEVERITY deny[]={D3D11_MESSAGE_SEVERITY_INFO,D3D11_MESSAGE_SEVERITY_MESSAGE};
        D3D11_INFO_QUEUE_FILTER filter{}; filter.DenyList.NumSeverities=2; filter.DenyList.pSeverityList=deny;
        queue->AddStorageFilterEntries(&filter);
        std::lock_guard lock(debugMutex);
        debugQueues.push_back(queue);
        log("D3D11 debug layer on device=%p index=%zu",device,debugQueues.size()-1);
    } catch(...) { }
}

void BeforePresent() noexcept { inPresent=true; }

CameraObserverFn CameraObserver() noexcept {
    return cameraObserver && EnvironmentFlag(L"F12020VR_STEREO") ? &f12020vrRecordCameraCommand : nullptr;
}

void Tick(void (*log)(const char*,...)) {
    static uint64_t presents{};
    ++presents;
    ++presentNumber; inPresent=false;
    if(!debugQueues.empty()) DrainDebugMessages(log);
    if(presents%120) return;
    if(cameraObserver) LogCameras(log,presents);
    if(!f12020vrRealProjection) return;
    std::lock_guard lock(projectionMutex);
    log("Research projections present=%llu calls=%llu sites=%zu",static_cast<unsigned long long>(presents),
        static_cast<unsigned long long>(projectionCalls.load()),projectionCallerCount);
    for(size_t i=0;i<projectionCallerCount;++i) {
        auto& c=projectionCallers[i];
        if(!c.window) continue;
        const float* p=c.params;
        const float depth=p[0x44/4]-p[0x50/4];
        const float hfov=depth!=0.f ? 2.f*std::atan(p[0x34/4]*.5f/std::fabs(depth))*57.29578f : 0.f;
        const float vfov=depth!=0.f ? 2.f*std::atan(p[0x38/4]*.5f/std::fabs(depth))*57.29578f : 0.f;
        log("  site=%llx window=%llu total=%llu thread=%lu persp=%.2f near=%.3f far=%.1f w=%.4f h=%.4f center=(%.3f,%.3f,%.3f) origin=(%.3f,%.3f,%.3f) "
            "offset=(%.5f,%.5f) eyeSep=%.4f poi=%.3f hfov=%.1f vfov=%.1f flag=%d stack=%llx<%llx<%llx<%llx<%llx<%llx",
            static_cast<unsigned long long>(c.rva),static_cast<unsigned long long>(c.window),static_cast<unsigned long long>(c.total),c.thread,
            p[0x24/4],p[0x2c/4],p[0x30/4],p[0x34/4],p[0x38/4],p[0x3c/4],p[0x40/4],p[0x44/4],p[0x48/4],p[0x4c/4],p[0x50/4],
            p[0x54/4],p[0x58/4],p[0],p[1],hfov,vfov,int(c.flag),
            static_cast<unsigned long long>(c.stack[0]),static_cast<unsigned long long>(c.stack[1]),static_cast<unsigned long long>(c.stack[2]),
            static_cast<unsigned long long>(c.stack[3]),static_cast<unsigned long long>(c.stack[4]),static_cast<unsigned long long>(c.stack[5]));
        c.window=0;
    }
}

void Apply(void (*log)(const char*,...)) {
    static std::once_flag once;
    std::call_once(once,[log] {
        InstallFileTrace(log);
        InstallDllBlock(log);
        InstallProjectionObserver(log);
        InstallCameraObserver(log);
        char text[513]{};
        const auto length=GetEnvironmentVariableA("F12020VR_RESEARCH_PATCH",text,sizeof(text));
        if(!length) return;
        std::vector<Patch> patches;
        if(length>=sizeof(text) || !Parse(text,patches)) { log("Research patch refused: malformed F12020VR_RESEARCH_PATCH"); return; }
        auto* image=reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
        const auto size=ImageSize(image);
        for(const auto& patch:patches) {
            if(patch.rva+patch.original.size()>size) {
                log("Research patch refused: rva=0x%llx is outside the image (0x%zx bytes); nothing written",
                    static_cast<unsigned long long>(patch.rva),size);
                return;
            }
            if(std::memcmp(image+patch.rva,patch.original.data(),patch.original.size())) {
                log("Research patch refused: bytes at rva=0x%llx differ; nothing written",static_cast<unsigned long long>(patch.rva));
                return;
            }
        }
        for(const auto& patch:patches) {
            auto* target=image+patch.rva;
            DWORD protection{},ignored{};
            if(!VirtualProtect(target,patch.replacement.size(),PAGE_EXECUTE_READWRITE,&protection)) { log("Research patch rva=0x%llx: VirtualProtect failed",static_cast<unsigned long long>(patch.rva)); continue; }
            std::memcpy(target,patch.replacement.data(),patch.replacement.size());
            FlushInstructionCache(GetCurrentProcess(),target,patch.replacement.size());
            VirtualProtect(target,patch.replacement.size(),protection,&ignored);
            log("Research patch applied rva=0x%llx bytes=%u",static_cast<unsigned long long>(patch.rva),static_cast<unsigned>(patch.replacement.size()));
        }
    });
}
}
