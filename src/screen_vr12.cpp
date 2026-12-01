// The seated virtual screen on F1_2020_dx12.exe (ProJict d539104e). screen_vr.cpp's frame flow (DIRT3VR's screen
// frame: BeginScreenFrame, image zero, SubmitScreen, the recenter key, the stop on any failure) with a D3D12 copy in
// place of the D3D11 draw. XR_KHR_D3D12_enable binds the game's device and the queue its swapchain presents on, so
// the copy runs after the frame the game just submitted and before its Present, and the runtime waits on that queue
// before it reads the image.
#include "screen_vr12.h"
#include "d3d12_copy.h"
#include "screen_settings.h"
#include "screenshot.h"
#include "xr_runtime.h"
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

namespace f12020vr::screenvr12 {
namespace {
using Microsoft::WRL::ComPtr;
constexpr unsigned MaxRestarts=4;  // a larger back buffer opens the session again at its size
constexpr unsigned MaxCaptures=8;

std::atomic<Logger> logger{};
void RuntimeLog(const char* message) noexcept {
    const auto log=logger.load(std::memory_order_acquire);
    try { if(log) log("%s",message); } catch(...) { }
}

struct ScreenState {
    DWORD ownerThread{};
    XrRuntime xr{RuntimeLog};
    D3D12QueueCopy copier;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    screen::Settings settings;
    RecenterPoll recenter;
    D3D12Readback capture; // lab captures (F12020VR_LAB_CAPTURE=1); xr-sim cannot capture D3D12 images
    std::wstring folder;
    bool captureRequested{};
    unsigned captures{},waits{},restarts{};
    UINT imageWidth{},imageHeight{};
    uint64_t sequence{};
    bool attempted{},stopped{},rendering{};
};
ScreenState* State() {
    static auto* state=new ScreenState; // Never destroyed: no XR teardown under the loader lock at exit.
    return state;
}

void Stop(ScreenState& state,const char* reason) noexcept {
    if(state.stopped) return;
    state.stopped=true;
    try {
        if(auto log=logger.load()) {
            log("XR screen stopped reason=%s submitted=%llu; the game continues on the monitor",reason,static_cast<unsigned long long>(state.xr.ScreenSubmitted()));
            if(state.device) {
                const HRESULT removed=state.device->GetDeviceRemovedReason();
                if(FAILED(removed)) log("XR graphics device removed reason=0x%08lx",static_cast<unsigned long>(removed));
            }
        }
    } catch(...) { }
    state.copier.Reset(); // Waits for the copies before their images go away.
    state.capture={};
    state.xr.Shutdown(); state.device.Reset(); state.queue.Reset();
}

// Opens the XR session with image zero at the back buffer's size and format family.
bool Open(ScreenState& state,const D3D12_RESOURCE_DESC& back) {
    if(!state.xr.Initialize(state.device.Get(),state.queue.Get(),UINT(back.Width),back.Height,back.Format)) { Stop(state,"initialization"); return false; }
    state.imageWidth=UINT(back.Width); state.imageHeight=back.Height; state.capture={};
    if(auto log=logger.load()) log("XR screen enabled on the game's D3D12 queue: image %ux%u format=%u; the first focused, tracked frame centres the screen",
                                  state.imageWidth,state.imageHeight,unsigned(state.xr.Format()));
    return true;
}

bool Prepare(ScreenState& state,ID3D12CommandQueue* queue,const D3D12_RESOURCE_DESC& back) {
    if(state.attempted) {
        if(state.stopped) return false;
        if(queue!=state.queue.Get()) { Stop(state,"game-queue-changed"); return false; }
        if(FormatFamily(back.Format)!=FormatFamily(state.xr.Format())) { Stop(state,"back-buffer-format-changed"); return false; }
        if(back.Width<=state.imageWidth && back.Height<=state.imageHeight) return true;
        // A larger window or resolution: the session opens again with image zero at the new size.
        if(++state.restarts>MaxRestarts) { Stop(state,"back-buffer-grew"); return false; }
        if(auto log=logger.load()) log("XR screen reopens for a larger back buffer %llux%u (image %ux%u)",
                                      static_cast<unsigned long long>(back.Width),back.Height,state.imageWidth,state.imageHeight);
        if(!state.copier.WaitIdle()) { Stop(state,"copy-timeout"); return false; }
        state.xr.Shutdown();
        return Open(state,back);
    }
    state.attempted=true;
    state.settings=screen::Settings::Read(RuntimeLog);
    state.captureRequested=screen::Flag(L"F12020VR_LAB_CAPTURE");
    state.folder=screen::EnvironmentPath(L"F12020VR_LOG_DIR");
    if(auto log=logger.load()) log("XR screen width=%.2f m distance=%.2f m recenter_key=%s tilt=%u lab_capture=%u",state.settings.placement.width,
                                  state.settings.placement.distance,state.settings.recenterKey.Describe().c_str(),unsigned(state.settings.recenterTilt),
                                  unsigned(state.captureRequested && !state.folder.empty()));
    if(!FormatFamily(back.Format)) { Stop(state,"back-buffer-format"); return false; }
    ComPtr<ID3D12Device> device;
    if(FAILED(queue->GetDevice(IID_PPV_ARGS(&device))) || !state.copier.Initialize(device.Get(),queue)) { Stop(state,"copy-initialization"); return false; }
    state.device=device; state.queue=queue;
    return Open(state,back);
}

// Lab only: waits for the GPU (a hitch), then writes headset-screen-<frame>.bmp.
void SaveCapture(ScreenState& state,uint64_t submitted) {
    auto log=logger.load();
    const uint8_t* data=state.copier.WaitIdle() ? state.capture.Map() : nullptr;
    if(!data) { if(log) log("XR screen capture unavailable"); return; }
    const auto image=screenshot::Bmp(state.capture.width,state.capture.height,data,state.capture.footprint.Footprint.RowPitch,state.capture.rgba);
    state.capture.Unmap();
    const auto path=std::filesystem::path(state.folder)/(L"headset-screen-"+std::to_wstring(submitted)+L".bmp");
    std::ofstream output(path,std::ios::binary|std::ios::trunc);
    output.write(reinterpret_cast<const char*>(image.data()),std::streamsize(image.size()));
    if(log) log("XR screen capture frame=%llu saved=%u %ux%u",static_cast<unsigned long long>(submitted),unsigned(output.good() && !image.empty()),
                state.capture.width,state.capture.height);
}

struct RenderingScope {
    ScreenState& state;
    explicit RenderingScope(ScreenState& value):state(value) { state.rendering=true; }
    ~RenderingScope() { state.rendering=false; }
};
}

bool Requested() noexcept { return screen::Flag(L"F12020VR_ACTIVE"); }

void BeforePresent(IDXGISwapChain* chain,ID3D12CommandQueue* queue,Logger log) noexcept {
    try {
        if(!Requested() || !queue) return;
        auto& state=*State();
        if(state.stopped || state.rendering) return;
        if(!state.ownerThread) {
            if(!screen::GameWindow(chain)) return;
            state.ownerThread=GetCurrentThreadId();
            logger.store(log,std::memory_order_release);
        }
        if(GetCurrentThreadId()!=state.ownerThread || !screen::GameWindow(chain)) return;
        RenderingScope rendering(state);
        ComPtr<IDXGISwapChain3> chain3; ComPtr<ID3D12Resource> back;
        if(FAILED(chain->QueryInterface(IID_PPV_ARGS(&chain3))) || FAILED(chain3->GetBuffer(chain3->GetCurrentBackBufferIndex(),IID_PPV_ARGS(&back)))) {
            Stop(state,"back-buffer-unavailable"); return;
        }
        const auto desc=back->GetDesc();
        if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.SampleDesc.Count!=1 || !desc.Width || !desc.Height || desc.Width>16384 || desc.Height>16384) {
            Stop(state,"back-buffer-unsupported"); return;
        }
        if(!Prepare(state,queue,desc)) return;
        if(screen::RecenterPressed(state.settings.recenterKey,state.recenter)) {
            state.xr.RequestRecenter(state.settings.recenterTilt);
            RuntimeLog(("XR recenter requested key="+state.settings.recenterKey.Describe()+(state.settings.recenterTilt ? " tilt=1" : "")).c_str());
        }
        auto frame=state.xr.BeginScreenFrame(++state.sequence);
        if(!frame) {
            if(state.xr.Exiting()) Stop(state,"runtime-unavailable");
            else if(state.waits<8 && state.sequence%90==0) { ++state.waits; RuntimeLog("XR screen waiting for the headset session"); }
            return;
        }
        const UINT width=UINT(desc.Width),height=desc.Height;
        const uint64_t next=state.xr.ScreenSubmitted()+1;
        auto eye=frame.AcquireEye(0);
        auto* image=eye.Resource12();
        const bool capture=image && state.captureRequested && !state.folder.empty() && state.captures<MaxCaptures &&
                           (next==300 || next%1500==0) && state.capture.Prepare(state.device.Get(),image,width,height);
        const bool ready=image && width<=eye.Width() && height<=eye.Height() &&
                         state.copier.Copy(back.Get(),image,width,height,capture ? &state.capture : nullptr) && eye.Complete();
        if(!ready || !frame.SubmitScreen(float(width)/float(height),state.settings.placement.distance,state.settings.placement.width,width,height)) {
            frame.Abort(); Stop(state,"screen-frame-incomplete"); return;
        }
        const auto submitted=state.xr.ScreenSubmitted();
        if(submitted<=3 || submitted%600==0) log("XR screen submitted=%llu source=%ux%u format=%u",static_cast<unsigned long long>(submitted),width,height,unsigned(desc.Format));
        if(capture) { ++state.captures; SaveCapture(state,submitted); }
    } catch(...) { Stop(*State(),"present-exception"); }
}
}
