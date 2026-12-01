// The seated virtual screen (ProJict 10b42357). Adapted from DIRT3VR src/game_vr.cpp (0bb2fdf): its screen-frame
// path (BeginScreenFrame, the presenter's copy into image zero, SubmitScreen), the recenter key and the stop on any
// failure. DiRT 3's camera, HUD, intro and seat code is not used: nothing here reads or writes game memory.
#include "screen_vr.h"
#include "cockpit_vr.h"
#include "frame_timing.h"
#include "recenter_shortcut.h"
#include "screen_settings.h"
#include "texture_presenter.h"
#include "xr_runtime.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace f12020vr::screenvr {
namespace {
using Microsoft::WRL::ComPtr;
std::atomic<Logger> logger{};
void RuntimeLog(const char* message) noexcept {
    const auto log=logger.load(std::memory_order_acquire);
    try { if(log) log("%s",message); } catch(...) { }
}

using screen::Flag; using screen::EnvironmentPath; using screen::Placement; using screen::GameWindow;

struct ScreenState {
    DWORD ownerThread{};
    XrRuntime xr{RuntimeLog};
    TexturePresenter presenter{RuntimeLog};
    ComPtr<ID3D11Device> device;
    Placement placement;
    RecenterShortcut recenterKey;
    RecenterPoll recenter;
    bool recenterTilt{};
    uint64_t sequence{};
    unsigned waits{};
    bool attempted{},stopped{},rendering{};
    // Stereo (cockpit_vr.h): one headset frame per pair of game frames, left eye first.
    bool stereo{};
    std::optional<XrRuntime::Frame> pair;
    unsigned expectEye{};
    uint64_t expectId{},nextId{},pairs{},dropped{},fallbacks{};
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
    try { frametiming::Stop(); } catch(...) { }
    cockpit::Withdraw(); state.pair.reset();
    state.presenter.Reset(); state.xr.Shutdown(); state.device.Reset();
}

void PublishEye(ScreenState& state,unsigned eye) {
    const auto& views=state.pair->Views();
    cockpit::EyeRequest request;
    request.id=++state.nextId; request.eye=eye;
    request.pose=state.pair->RelativeEyePose(eye); request.fov=views[eye].fov;
    cockpit::Publish(request);
    state.expectEye=eye; state.expectId=request.id;
}

// One stereo Present. The image just rendered belongs to the eye the main view's camera used; it goes to that eye's
// image when it is the eye this pair expects. After the right eye the pair is submitted with the poses the game
// rendered, and the next pair begins (waiting for the headset's frame), publishing its left eye for the next game
// frame. Returns false when this Present is not part of a stereo pair: the caller shows it on the virtual screen.
bool StereoPresent(ScreenState& state,ID3D11Texture2D* back) {
    uint64_t id{}; unsigned eye{};
    const bool seen=cockpit::TakeSeen();
    const bool rendered=cockpit::TakeUsed(id,eye);
    if(state.pair) {
        if(rendered && id==state.expectId && eye==state.expectEye) {
            auto image=state.pair->AcquireEye(eye);
            if(!image || !state.presenter.Draw(back,image.Target(),image.Width(),image.Height()) || !image.Complete()) {
                state.pair.reset(); cockpit::Withdraw(); Stop(state,"stereo-eye-incomplete"); return true;
            }
            if(eye==0) { PublishEye(state,1); return true; }
            const bool submitted=state.pair->Submit();
            state.pair.reset();
            if(!submitted) { cockpit::Withdraw(); Stop(state,"stereo-pair-incomplete"); return true; }
            frametiming::Submitted(true);
            ++state.pairs;
            if(auto log=logger.load(); log && (state.pairs<=3 || state.pairs%300==0))
                log("XR stereo pairs=%llu dropped=%llu screen_fallbacks=%llu",static_cast<unsigned long long>(state.pairs),
                    static_cast<unsigned long long>(state.dropped),static_cast<unsigned long long>(state.fallbacks));
        } else {
            // The main view rendered another eye or not at all: never show half a pair.
            state.pair.reset(); cockpit::Withdraw(); ++state.dropped;
            if(auto log=logger.load(); log && state.dropped<=8)
                log("XR stereo pair dropped rendered=%u id=%llu/%llu eye=%u/%u",unsigned(rendered),static_cast<unsigned long long>(id),
                    static_cast<unsigned long long>(state.expectId),eye,state.expectEye);
            if(!seen) { ++state.fallbacks; return false; }
        }
    } else if(!seen) {
        ++state.fallbacks; // No main view (menus, loading): the virtual screen until it returns.
        return false;
    }
    const auto waitStarted=frametiming::Now();
    auto frame=state.xr.BeginFrame(++state.sequence);
    frametiming::Wait(waitStarted,state.xr.DisplayPeriod());
    if(!frame) {
        if(state.xr.Exiting()) Stop(state,"runtime-unavailable");
        return false; // Not centred yet: the screen path waits too.
    }
    state.pair.emplace(std::move(frame));
    PublishEye(state,0);
    // This Present's image was rendered before the pair began, without an eye: the headset keeps its last frame.
    return true;
}

void Configure(ScreenState& state) {
    const auto settings=screen::Settings::Read(RuntimeLog);
    state.placement=settings.placement; state.recenterKey=settings.recenterKey; state.recenterTilt=settings.recenterTilt;
    if(auto log=logger.load()) log("XR screen width=%.2f m distance=%.2f m recenter_key=%s tilt=%u",state.placement.width,state.placement.distance,
                                  state.recenterKey.Describe().c_str(),unsigned(state.recenterTilt));
}

// Opens the session on the game's own device at the first game-window frame.
bool Prepare(ScreenState& state,ID3D11Texture2D* back) {
    ComPtr<ID3D11Device> device; back->GetDevice(&device);
    if(state.attempted) {
        if(device.Get()!=state.device.Get()) { Stop(state,"game-device-changed"); return false; }
        return !state.stopped;
    }
    state.attempted=true;
    Configure(state);
    if(!state.presenter.Initialize(device.Get()) || !state.xr.Initialize(device.Get(),1.f)) { Stop(state,"initialization"); return false; }
    state.device=device;
    state.stereo=cockpit::Requested();
    if(state.stereo) RuntimeLog("XR stereo on: the main view renders one eye per game frame; other screens use the virtual screen");
    const auto folder=EnvironmentPath(L"F12020VR_LOG_DIR");
    const auto eyes=state.xr.EyeDimensions();
    const bool timing=!folder.empty() && frametiming::Start(device.Get(),folder,eyes[0],eyes[1],100);
    RuntimeLog(timing ? "XR performance summary on" : "XR performance summary unavailable");
    RuntimeLog("XR screen enabled; the first focused, tracked frame centres the screen");
    return true;
}

void PollRecenter(ScreenState& state) {
    if(screen::RecenterPressed(state.recenterKey,state.recenter)) {
        state.xr.RequestRecenter(state.recenterTilt);
        RuntimeLog(("XR recenter requested key="+state.recenterKey.Describe()+(state.recenterTilt ? " tilt=1" : "")).c_str());
    }
}

struct RenderingScope {
    ScreenState& state;
    explicit RenderingScope(ScreenState& value):state(value) { state.rendering=true; }
    ~RenderingScope() { state.rendering=false; }
};
}

bool Requested() noexcept { return Flag(L"F12020VR_ACTIVE"); }

void BeforePresent(IDXGISwapChain* chain,Logger log) noexcept {
    try {
        if(!Requested()) return;
        auto& state=*State();
        if(state.stopped || state.rendering) return;
        if(!state.ownerThread) {
            if(!GameWindow(chain)) return;
            state.ownerThread=GetCurrentThreadId();
            logger.store(log,std::memory_order_release);
        }
        if(GetCurrentThreadId()!=state.ownerThread || !GameWindow(chain)) return;
        RenderingScope rendering(state);
        ComPtr<ID3D11Texture2D> back;
        if(FAILED(chain->GetBuffer(0,IID_PPV_ARGS(&back))) || !Prepare(state,back.Get())) return;
        PollRecenter(state);
        D3D11_TEXTURE2D_DESC desc{}; back->GetDesc(&desc);
        if(state.stereo) {
            cockpit::SetSceneAspect(float(desc.Width)/float(desc.Height));
            if(StereoPresent(state,back.Get()) || state.stopped) return;
        }
        const auto waitStarted=frametiming::Now();
        auto frame=state.xr.BeginScreenFrame(++state.sequence);
        frametiming::Wait(waitStarted,state.xr.DisplayPeriod());
        if(!frame) {
            if(state.xr.Exiting()) Stop(state,"runtime-unavailable");
            else if(state.waits<8 && state.sequence%90==0) { ++state.waits; RuntimeLog("XR screen waiting for the headset session"); }
            return;
        }
        auto eye=frame.AcquireEye(0);
        const bool ready=eye && state.presenter.Draw(back.Get(),eye.Target(),eye.Width(),eye.Height()) && eye.Complete();
        if(!ready || !frame.SubmitScreen(float(desc.Width)/float(desc.Height),state.placement.distance,state.placement.width)) {
            frame.Abort(); Stop(state,"screen-frame-incomplete"); return;
        }
        frametiming::Submitted(false);
        const auto submitted=state.xr.ScreenSubmitted();
        if(submitted<=3 || submitted%600==0) log("XR screen submitted=%llu source=%ux%u format=%u",static_cast<unsigned long long>(submitted),desc.Width,desc.Height,unsigned(desc.Format));
    } catch(...) { Stop(*State(),"present-exception"); }
}
}
