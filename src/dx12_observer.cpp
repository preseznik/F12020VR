// The DX12 proxy's observer. Gate, bounded log and DXGI observers adapted from src/diagnostics.cpp (the D3D11
// proxy's), for D3D12 swapchains: the factory's CreateSwapChain / CreateSwapChainForHwnd receive the game's command
// queue as the "device", and Present / Present1 carry every frame. Diagnostics never change a call's result.
#include "dx12_observer.h"
#include "background_play.h"
#include "cockpit_vr.h"
#include "dx12_draw_recorder.h"
#include "dx12_frame_map.h"
#include "eye_time.h"
#include "frame_timing12.h"
#include "hud_redirect.h"
#include "last_frame.h"
#include "scene_constants.h"
#include "dlss_settings.h"
#include "steady_camera.h"
#include "direct_start.h"
#include "research_wheel.h"
#include "research_controllers.h"
#include "research_game_log.h"
#include "research_last_frame.h"
#include "cockpit_wheel.h"
#include "rumble.h"
#include "video_playback.h"
#include "wheel_surface.h"
#include "wheel_instances.h"
#include "screen_vr12.h"
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <MinHook.h>
#include <bcrypt.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <share.h>
#include <string>
#include <string_view>
#include <unordered_map>

namespace f12020vr::dx12 {
namespace {
using Microsoft::WRL::ComPtr;
// F1 2020 Steam build 6711724, F1_2020_dx12.exe.
constexpr char SupportedSha256[]="5fd6ac64158a5ffd2d001a4238365e4ac3749a496f150e42feea236dad1ee89d";

struct State {
    std::mutex mutex,logMutex;
    FILE* log{}; // Kept open until process exit; never closed under the loader lock.
    bool initialized{},enabled{},vr{},supported{},attached{},labBackground{},drawRecorder{},frameMap{},lastFrame{};
    // Each observed swapchain and the command queue it was created on (the queue its Present runs on).
    std::unordered_map<IDXGISwapChain*,ComPtr<ID3D12CommandQueue>> chains;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12InfoQueue> infoQueue; // research: the D3D12 debug layer's messages
    UINT64 infoSeen{};
    unsigned infoLogged{};
    std::atomic_uint32_t swapchains{},presents{},resizes{},failedPresents{},width{},height{},focusReturns{};
    LARGE_INTEGER frequency{},lastPresent{};
    HWND previousForeground{},gameWindow{};
};
State& GetState() { static auto* state=new State; return *state; }

void Log(const char* format,...) noexcept {
    try {
        auto& state=GetState();
        std::lock_guard lock(state.logMutex);
        if(!state.log) return;
        SYSTEMTIME time{}; GetSystemTime(&time);
        fprintf(state.log,"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ ",time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute,time.wSecond,time.wMilliseconds);
        va_list args; va_start(args,format); vfprintf(state.log,format,args); va_end(args);
        fputc('\n',state.log); fflush(state.log);
    } catch(...) { }
}

bool Flag(const wchar_t* name) {
    wchar_t value[8]{};
    return GetEnvironmentVariableW(name,value,8)==1 && value[0]==L'1';
}

std::string FileHash(const std::filesystem::path& path) {
    BCRYPT_ALG_HANDLE algorithm{}; BCRYPT_HASH_HANDLE hash{};
    if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) return {};
    const bool created=BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
    std::ifstream input(path,std::ios::binary);
    bool valid=created && input.good();
    std::array<char,65536> buffer{};
    while(valid && input) {
        input.read(buffer.data(),buffer.size());
        valid=BCryptHashData(hash,reinterpret_cast<PUCHAR>(buffer.data()),static_cast<ULONG>(input.gcount()),0)>=0;
    }
    std::array<UCHAR,32> digest{};
    valid=valid && !input.bad() && BCryptFinishHash(hash,digest.data(),static_cast<ULONG>(digest.size()),0)>=0;
    if(hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm,0);
    if(!valid) return {};
    char text[65]{};
    for(size_t i=0;i<digest.size();++i) sprintf_s(text+i*2,3,"%02x",digest[i]);
    return text;
}

// Once, at the first factory: the executable gate, the log and background play. Never in DllMain.
void Initialize() {
    static std::once_flag once;
    std::call_once(once,[] {
        auto& state=GetState();
        state.enabled=Flag(L"F12020VR_DIAGNOSTICS");
        state.vr=Flag(L"F12020VR_ACTIVE");
        state.labBackground=Flag(L"F12020VR_LAB_BACKGROUND");
        state.drawRecorder=drawrecorder::Requested();
        state.frameMap=framemap::Requested();
        state.lastFrame=researchlastframe::Requested();
        wchar_t host[32768]{};
        const auto length=GetModuleFileNameW(nullptr,host,32768);
        const auto hash=length && length<32768 ? FileHash(host) : std::string{};
        state.supported=hash==SupportedSha256;
        if(state.enabled || state.vr) {
            wchar_t folder[32768]{};
            const auto count=GetEnvironmentVariableW(L"F12020VR_LOG_DIR",folder,32768);
            if(count && count<32768 && std::filesystem::path(folder).is_absolute()) {
                std::filesystem::create_directories(folder);
                const auto path=std::filesystem::path(folder)/(L"native-"+std::to_wstring(GetCurrentProcessId())+L".log");
                state.log=_wfsopen(path.c_str(),L"a",_SH_DENYWR);
            }
        }
        QueryPerformanceFrequency(&state.frequency);
        Log("F12020VR native schema=1 renderer=dx12 diagnostics=%u vr=%u supported_host=%u lab_background=%u exe_sha256=%s",
            unsigned(state.enabled),unsigned(state.vr),unsigned(state.supported),unsigned(state.labBackground),hash.c_str());
        if(!state.supported) { Log("Unsupported executable: every instrumentation refused; dxgi exports remain pass-through"); return; }
        // Research (research_game_log.h, lab only): the game's own log channels, first so none of their messages is missed.
        if(researchgamelog::Requested()) researchgamelog::Install(Log);
        if(backgroundplay::Requested()) backgroundplay::Install(Log);
        // Skipped intro logos and transition videos (F12020VR_SKIP_MOVIES=1) also for a normal Launch: the desktop
        // session places this proxy without VR (ProJict 8f2c8569).
        if(Flag(L"F12020VR_SKIP_MOVIES")) videoplayback::Install(Log);
        // Research (F12020VR_RESEARCH_D3D12_DEBUG=1): the D3D12 debug layer, enabled before the game creates its device.
        if(Flag(L"F12020VR_RESEARCH_D3D12_DEBUG")) {
            using DebugFn=HRESULT (WINAPI*)(REFIID,void**);
            const HMODULE d3d12=LoadLibraryW(L"d3d12.dll");
            const auto getDebug=d3d12 ? reinterpret_cast<DebugFn>(GetProcAddress(d3d12,"D3D12GetDebugInterface")) : nullptr;
            ComPtr<ID3D12Debug> debug;
            const bool enabled=getDebug && SUCCEEDED(getDebug(IID_PPV_ARGS(&debug)));
            if(enabled) debug->EnableDebugLayer();
            Log("Research: D3D12 debug layer enabled=%u",unsigned(enabled));
        }
        // Direct start (direct_start.h): the benchmark start with the player driving, in VR and on the monitor.
        if(directstart::Requested()) directstart::Install(Log);
        // One controller per bound wheel (wheel_instances.h), wherever the session wrote driving presets.
        wheelinstances::Install(Log);
        // Controller rumble (rumble.h): the game's rumble stronger, engine and braking rumble from its UDP telemetry, in
        // VR and on the monitor.
        if(rumble::Requested()) rumble::Install(Log);
        // Research (research_wheel.h, lab only): the cockpit wheel trace.
        if(researchwheel::Requested()) researchwheel::Install(Log);
        // Research (research_controllers.h, lab only): who controls each car (ProJict 96d8a50c).
        if(researchcontrollers::Requested()) researchcontrollers::Install(Log);
        // Controls > Driving > Cockpit steering wheel: Follow (cockpit_wheel.h), VR sessions.
        if(state.vr) if(const int rotation=cockpitwheel::RequestedRotation()) cockpitwheel::Install(rotation,Log);
        // Steady camera in VR (steady_camera.h): the game's own camera movement and shakes off for the session.
        if(state.vr && steadycamera::Requested()) steadycamera::Install(Log);
        // Graphics > Anti-aliasing in 3D > DLSS mode and sharpening (dlss_settings.h), before the game builds its renderer.
        if(state.vr && dlsssettings::Requested()) dlsssettings::Install(Log);
        // Head-tracked stereo for the main view (cockpit_vr.h): the DX12 set-camera handler, after its bytes match.
        if(state.vr && cockpit::Requested()) {
            cockpit::Install(cockpit::Executable::Dx12,Log);
            // Both eyes of an alternate-eye pair from one game step (eye_time.h); one-frame stereo has them from one frame.
            if(!hudredirect::ReplayRequested() && eyetime::Requested() && eyetime::Install(Log)) {
                cockpit::SetStepQuery(&eyetime::Recent);
                wheelsurface::Install(Log);
            }
            // One-frame stereo (lab): g_scene tracking from the device's creation on, so the root signatures and
            // constant views the game creates at start-up are known (research instrumentation excludes it).
            if(hudredirect::ReplayRequested() && !state.frameMap && !state.drawRecorder) sceneconstants::InstallAtDeviceCreation(Log);
            videoplayback::Install(Log); // videos stay on the virtual screen
            cockpit::SetVideoQuery(&videoplayback::Playing);
        }
        state.initialized=true;
    });
}

using PresentFn=HRESULT (STDMETHODCALLTYPE*)(IDXGISwapChain*,UINT,UINT);
using Present1Fn=HRESULT (STDMETHODCALLTYPE*)(IDXGISwapChain1*,UINT,UINT,const DXGI_PRESENT_PARAMETERS*);
using ResizeFn=HRESULT (STDMETHODCALLTYPE*)(IDXGISwapChain*,UINT,UINT,UINT,DXGI_FORMAT,UINT);
using CreateSwapChainFn=HRESULT (STDMETHODCALLTYPE*)(IDXGIFactory*,IUnknown*,DXGI_SWAP_CHAIN_DESC*,IDXGISwapChain**);
using CreateForHwndFn=HRESULT (STDMETHODCALLTYPE*)(IDXGIFactory2*,IUnknown*,HWND,const DXGI_SWAP_CHAIN_DESC1*,const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*,IDXGIOutput*,IDXGISwapChain1**);
PresentFn realPresent{};
Present1Fn realPresent1{};
ResizeFn realResize{};
CreateSwapChainFn realCreateSwapChain{};
CreateForHwndFn realCreateForHwnd{};

bool Observed(IDXGISwapChain* chain) {
    auto& state=GetState(); std::lock_guard lock(state.mutex);
    return state.chains.contains(chain);
}

// The VR session's headset picture, before the game's Present (screen_vr12.h). Never changes the Present call.
void BeforePresent(IDXGISwapChain* chain,UINT flags) noexcept {
    try {
        auto& state=GetState();
        if(flags&DXGI_PRESENT_TEST) return;
        if(state.drawRecorder && Observed(chain)) drawrecorder::OnPresent();
        if(state.frameMap && Observed(chain)) framemap::OnPresent();
        if(state.lastFrame && Observed(chain)) researchlastframe::OnPresent();
        if(!state.vr) return;
        ComPtr<ID3D12CommandQueue> queue;
        {
            std::lock_guard lock(state.mutex);
            const auto found=state.chains.find(chain);
            if(found==state.chains.end()) return;
            queue=found->second;
        }
        screenvr12::BeforePresent(chain,queue.Get(),Log);
    } catch(...) { }
}

// Lab runs in the background: the game takes the foreground when its window opens; hand it back to the window
// that had it when the game started. The game is in front, so Windows lets it give the foreground away.
void ReturnFocus(IDXGISwapChain* chain) {
    auto& state=GetState();
    if(!state.labBackground || !state.previousForeground || state.focusReturns>=8) return;
    if(!state.gameWindow) { DXGI_SWAP_CHAIN_DESC desc{}; if(SUCCEEDED(chain->GetDesc(&desc))) state.gameWindow=desc.OutputWindow; }
    if(!state.gameWindow || GetForegroundWindow()!=state.gameWindow || !IsWindow(state.previousForeground)) return;
    const bool returned=SetForegroundWindow(state.previousForeground)!=FALSE;
    ++state.focusReturns;
    Log("Lab background: foreground returned to the previous window=%u",unsigned(returned));
}

void AfterPresent(IDXGISwapChain* chain,HRESULT result,UINT interval,UINT flags) {
    auto& state=GetState();
    const auto count=++state.presents;
    LARGE_INTEGER now{}; QueryPerformanceCounter(&now);
    double elapsed{};
    if(state.lastPresent.QuadPart && state.frequency.QuadPart) elapsed=1000.0*double(now.QuadPart-state.lastPresent.QuadPart)/double(state.frequency.QuadPart);
    state.lastPresent=now;
    if(FAILED(result) && ++state.failedPresents==1) {
        ComPtr<ID3D12Device> device;
        if(state.queue && SUCCEEDED(state.queue->GetDevice(IID_PPV_ARGS(&device))))
            Log("Present failed result=0x%08lx device_removed_reason=0x%08lx",result,static_cast<unsigned long>(device->GetDeviceRemovedReason()));
    }
    if(count==1 || count%120==0 || FAILED(result)) {
        DWORD foreground{}; GetWindowThreadProcessId(GetForegroundWindow(),&foreground);
        Log("Present count=%u chain=%p interval=%u flags=0x%x result=0x%08lx interval_ms=%.3f foreground=%u",
            count,chain,interval,flags,result,elapsed,unsigned(foreground==GetCurrentProcessId()));
    }
    if(count<=600) ReturnFocus(chain);
    // Research: new debug-layer errors, every 600 frames (at most 60 lines). F12020VR_RESEARCH_D3D12_DEBUG_ONLY="a|b"
    // keeps only errors that name one of these (a texture's debug name, say), so others don't use the lines up.
    if(state.infoQueue && count%600==0 && state.infoLogged<60) {
        static const std::string only=[] { char text[256]{}; const DWORD length=GetEnvironmentVariableA("F12020VR_RESEARCH_D3D12_DEBUG_ONLY",text,sizeof(text)); return std::string(text,length<sizeof(text) ? length : 0); }();
        const UINT64 stored=state.infoQueue->GetNumStoredMessages();
        for(UINT64 i=state.infoSeen;i<stored && state.infoLogged<60;++i) {
            SIZE_T length{};
            if(FAILED(state.infoQueue->GetMessage(i,nullptr,&length)) || !length || length>65536) continue;
            std::string storage(length,char{});
            auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
            if(FAILED(state.infoQueue->GetMessage(i,message,&length))) continue;
            if(message->Severity!=D3D12_MESSAGE_SEVERITY_ERROR && message->Severity!=D3D12_MESSAGE_SEVERITY_CORRUPTION) continue;
            if(!only.empty()) {
                const std::string_view description(message->pDescription ? message->pDescription : "");
                bool named{};
                for(size_t start=0;start<=only.size() && !named;) {
                    const auto end=std::min(only.find('|',start),only.size());
                    named=end>start && description.find(std::string_view(only).substr(start,end-start))!=std::string_view::npos;
                    start=end+1;
                }
                if(!named) continue;
            }
            ++state.infoLogged;
            Log("D3D12 debug layer: id=%d %.400s",int(message->ID),message->pDescription);
        }
        state.infoSeen=stored;
    }
}

HRESULT STDMETHODCALLTYPE Present(IDXGISwapChain* chain,UINT interval,UINT flags) {
    BeforePresent(chain,flags);
    const auto started=frametiming12::Now();
    const HRESULT result=realPresent(chain,interval,flags);
    if(!(flags&DXGI_PRESENT_TEST)) frametiming12::Presented(started); // the 3D session's summary; only on its thread
    try { if(!(flags&DXGI_PRESENT_TEST) && Observed(chain)) AfterPresent(chain,result,interval,flags); } catch(...) { }
    return result;
}
HRESULT STDMETHODCALLTYPE Present1(IDXGISwapChain1* chain,UINT interval,UINT flags,const DXGI_PRESENT_PARAMETERS* parameters) {
    BeforePresent(chain,flags);
    const auto started=frametiming12::Now();
    const HRESULT result=realPresent1(chain,interval,flags,parameters);
    if(!(flags&DXGI_PRESENT_TEST)) frametiming12::Presented(started);
    try { if(!(flags&DXGI_PRESENT_TEST) && Observed(chain)) AfterPresent(chain,result,interval,flags); } catch(...) { }
    return result;
}
HRESULT STDMETHODCALLTYPE ResizeBuffers(IDXGISwapChain* chain,UINT count,UINT width,UINT height,DXGI_FORMAT format,UINT flags) {
    const HRESULT result=realResize(chain,count,width,height,format,flags);
    try {
        if(Observed(chain)) {
            auto& state=GetState(); ++state.resizes;
            if(SUCCEEDED(result)) hudredirect::RefreshBackBuffers(chain);
            DXGI_SWAP_CHAIN_DESC desc{};
            if(SUCCEEDED(result) && SUCCEEDED(chain->GetDesc(&desc))) { state.width=desc.BufferDesc.Width; state.height=desc.BufferDesc.Height; }
            Log("ResizeBuffers count=%u requested=%ux%u format=%u result=0x%08lx actual=%ux%u",count,width,height,unsigned(format),result,state.width.load(),state.height.load());
        }
    } catch(...) { }
    return result;
}

void Attach(IDXGISwapChain* chain,IUnknown* device) {
    auto& state=GetState();
    ComPtr<ID3D12CommandQueue> queue;
    if(!device || FAILED(device->QueryInterface(IID_PPV_ARGS(&queue)))) { Log("Swapchain chain=%p not on a D3D12 queue; not observed",chain); return; }
    std::lock_guard lock(state.mutex);
    auto** table=*reinterpret_cast<void***>(chain);
    if(!state.attached) {
        const auto initialized=MH_Initialize();
        if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { Log("Observer unavailable: MinHook=%d",initialized); return; }
        const auto present=MH_CreateHook(table[8],reinterpret_cast<void*>(&Present),reinterpret_cast<void**>(&realPresent));
        const auto resize=MH_CreateHook(table[13],reinterpret_cast<void*>(&ResizeBuffers),reinterpret_cast<void**>(&realResize));
        const auto present1=MH_CreateHook(table[22],reinterpret_cast<void*>(&Present1),reinterpret_cast<void**>(&realPresent1));
        if(present!=MH_OK || resize!=MH_OK || present1!=MH_OK || MH_EnableHook(table[8])!=MH_OK || MH_EnableHook(table[13])!=MH_OK || MH_EnableHook(table[22])!=MH_OK) {
            MH_DisableHook(table[8]); MH_DisableHook(table[13]); MH_DisableHook(table[22]);
            MH_RemoveHook(table[8]); MH_RemoveHook(table[13]); MH_RemoveHook(table[22]);
            Log("Present observers unavailable: present=%d present1=%d resize=%d; pass-through retained",present,present1,resize);
            return;
        }
        // The callbacks must outlive every observed swapchain: the process owns this module from here on.
        HMODULE pinned{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&Present),&pinned);
        state.attached=true;
    }
    if(state.chains.insert_or_assign(chain,queue).second) ++state.swapchains;
    state.queue=queue;
    if(Flag(L"F12020VR_RESEARCH_D3D12_DEBUG") && !state.infoQueue) {
        ComPtr<ID3D12Device> debugDevice;
        if(SUCCEEDED(queue->GetDevice(IID_PPV_ARGS(&debugDevice))) && SUCCEEDED(debugDevice.As(&state.infoQueue))) {
            state.infoQueue->SetMessageCountLimit(4096);
            state.infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR,FALSE);
            state.infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION,FALSE);
            // The game's own GPU profiler resolves queries it never performed (popProfile lists), from the start, and its
            // sky shadow texture is still referenced when it is used again (1047, about fifty a second): both would
            // fill the lines below before anything of ours shows.
            D3D12_MESSAGE_ID hidden[]={static_cast<D3D12_MESSAGE_ID>(1319),static_cast<D3D12_MESSAGE_ID>(1047)};
            D3D12_INFO_QUEUE_FILTER filter{}; filter.DenyList.NumIDs=UINT(std::size(hidden)); filter.DenyList.pIDList=hidden;
            state.infoQueue->AddStorageFilterEntries(&filter);
        }
        Log("Research: D3D12 info queue=%u",unsigned(state.infoQueue!=nullptr));
    }
    {
        ComPtr<ID3D12Device> d3d12;
        if(SUCCEEDED(queue->GetDevice(IID_PPV_ARGS(&d3d12)))) {
            // Research and the HUD panel hook the same command list methods: research wins.
            if(state.frameMap) framemap::Install(d3d12.Get(),queue.Get(),chain,Log);
            else if(state.drawRecorder) drawrecorder::Install(d3d12.Get(),chain,Log);
            else if(state.lastFrame) researchlastframe::Install(d3d12.Get(),queue.Get(),chain,Log);
            else if(state.vr && cockpit::Requested()) {
                hudredirect::Install(d3d12.Get(),queue.Get(),chain,Log);
                // The video walls' picture, the same for both eyes of a pair (last_frame.h), and frame generation's depth
                // (eyedepth); not for one-frame stereo.
                if((lastframe::Requested() || eyedepth::Requested() || taahistory::Requested()) && !hudredirect::ReplayRequested()) lastframe::Install(d3d12.Get(),Log);
            }
        }
    }
    DXGI_SWAP_CHAIN_DESC desc{};
    if(SUCCEEDED(chain->GetDesc(&desc))) {
        state.width=desc.BufferDesc.Width; state.height=desc.BufferDesc.Height;
        D3D12_COMMAND_QUEUE_DESC queueDesc=queue->GetDesc();
        Log("Swapchain chain=%p queue=%p queue_type=%u size=%ux%u format=%u buffers=%u swap_effect=%u windowed=%u",chain,queue.Get(),unsigned(queueDesc.Type),
            desc.BufferDesc.Width,desc.BufferDesc.Height,unsigned(desc.BufferDesc.Format),desc.BufferCount,unsigned(desc.SwapEffect),desc.Windowed);
    }
}

HRESULT STDMETHODCALLTYPE CreateSwapChain(IDXGIFactory* factory,IUnknown* device,DXGI_SWAP_CHAIN_DESC* desc,IDXGISwapChain** chain) {
    const HRESULT result=realCreateSwapChain(factory,device,desc,chain);
    try { if(SUCCEEDED(result) && chain && *chain) Attach(*chain,device); } catch(...) { }
    return result;
}
HRESULT STDMETHODCALLTYPE CreateSwapChainForHwnd(IDXGIFactory2* factory,IUnknown* device,HWND window,const DXGI_SWAP_CHAIN_DESC1* desc,
                                                 const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen,IDXGIOutput* output,IDXGISwapChain1** chain) {
    const HRESULT result=realCreateForHwnd(factory,device,window,desc,fullscreen,output,chain);
    try { if(SUCCEEDED(result) && chain && *chain) Attach(*chain,device); } catch(...) { }
    return result;
}
}

void ProcessAttach() noexcept {
    try { GetState().previousForeground=GetForegroundWindow(); } catch(...) { }
}

void ObserveFactory(IUnknown* factory) noexcept {
    try {
        Initialize();
        auto& state=GetState();
        if(!state.initialized || !factory || !(state.enabled || state.vr)) return;
        ComPtr<IDXGIFactory2> factory2;
        if(FAILED(factory->QueryInterface(IID_PPV_ARGS(&factory2)))) return;
        std::lock_guard lock(state.mutex);
        if(realCreateSwapChain) return; // One hook per factory implementation.
        auto** table=*reinterpret_cast<void***>(factory2.Get());
        const auto initialized=MH_Initialize();
        if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) return;
        const auto a=MH_CreateHook(table[10],reinterpret_cast<void*>(&CreateSwapChain),reinterpret_cast<void**>(&realCreateSwapChain));
        const auto b=MH_CreateHook(table[15],reinterpret_cast<void*>(&CreateSwapChainForHwnd),reinterpret_cast<void**>(&realCreateForHwnd));
        const auto enabled=a==MH_OK && b==MH_OK && MH_EnableHook(table[10])==MH_OK && MH_EnableHook(table[15])==MH_OK;
        if(!enabled) { MH_DisableHook(table[10]); MH_DisableHook(table[15]); MH_RemoveHook(table[10]); MH_RemoveHook(table[15]); realCreateSwapChain=nullptr; }
        HMODULE pinned{};
        if(enabled) GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&CreateSwapChainForHwnd),&pinned);
        Log("DXGI factory observers create_swapchain=%d create_for_hwnd=%d enabled=%u",a,b,unsigned(enabled));
    } catch(...) { }
}

void ReadStatus(F12020VRStatus& result) noexcept {
    auto& state=GetState();
    result={};
    result.diagnosticsEnabled=state.enabled; result.supportedHost=state.supported; result.observerAttached=state.attached;
    result.swapchains=state.swapchains; result.presents=state.presents; result.resizes=state.resizes;
    result.failedPresents=state.failedPresents; result.width=state.width; result.height=state.height;
}
}
