// The seated virtual screen on F1_2020_dx12.exe (ProJict d539104e). screen_vr.cpp's frame flow (DIRT3VR's screen
// frame: BeginScreenFrame, image zero, SubmitScreen, the recenter key, the stop on any failure) with a D3D12 copy in
// place of the D3D11 draw. XR_KHR_D3D12_enable binds the game's device and the queue its swapchain presents on, so
// the copy runs after the frame the game just submitted and before its Present, and the runtime waits on that queue
// before it reads the image.
// Stereo (F12020VR_STEREO=1, cockpit_vr.h): alternate-eye pairs as in screen_vr.cpp, each eye's frame copied 1:1 into
// that eye's image (both images have the back buffer's size); menus and loading screens use the virtual screen.
#include "screen_vr12.h"
#include "cockpit_vr.h"
#include "video_playback.h"
#include "d3d12_copy.h"
#include "hud_placement.h"
#include "hud_redirect.h"
#include "screen_settings.h"
#include "screenshot.h"
#include "xr_runtime.h"
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <vector>
#include <string>

namespace f12020vr::screenvr12 {
namespace {
using Microsoft::WRL::ComPtr;
constexpr unsigned MaxRestarts=8;  // a back buffer the images no longer fit opens the session again at its size
constexpr unsigned MaxCaptures=8;
// The driving view must hold this many game frames in a row before 3D starts, so a scene change never flickers.
constexpr unsigned EnterStereoFrames=45;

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
    D3D12Readback capture,captureRight; // lab captures (F12020VR_LAB_CAPTURE=1); xr-sim cannot capture D3D12 images
    std::wstring folder;
    bool captureRequested{},pairCapture{};
    // Stereo: one headset frame per pair of game frames, left eye first.
    bool stereo{};
    std::optional<XrRuntime::Frame> pair;
    unsigned expectEye{};
    unsigned sharedSkipEye{}; // Graphics > Performance: the eye whose frame leaves the shared work out this pair
    uint64_t expectId{},nextId{},pairs{},dropped{},fallbacks{};
    bool lastStereo{}; unsigned switches{}; // diagnostics: when the headset changes between 3D and the virtual screen
    // The monitor shows the left eye only: its frame is kept here and put back into the right eye's back buffer.
    ComPtr<ID3D12Resource> mirror;
    // The HUD panel (stereo): the game's HUD pass draws into hudTarget (hud_redirect.h) while 3D shows; the right eye
    // of each pair copies it into the overlay image. Replaced targets stay alive: frames recorded against them may
    // still be on the GPU.
    HudPlacement hud;
    D3D12HudTarget hudTarget;
    std::vector<D3D12HudTarget> retiredHud;
    D3D12Readback hudCapture;
    bool hudRedirected{},hudUsed{};
    unsigned drivingFrames{};
    // Diagnostics: game frame times and waits, summarised every 5 s.
    struct Timing {
        LARGE_INTEGER frequency{},windowStart{},lastPresent{};
        double frameSum{},frameMax{},headsetWait{},headsetWaitMax{},ourMs{},ourMax{};
        unsigned frames{},waits{},lines{};
        uint64_t pairsAtStart{},screenAtStart{};
    } timing;
    bool diagnostics{};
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
    hudredirect::SetTarget({}); // the game's HUD goes back to its back buffer
    hudredirect::SetSkipShared(false);
    state.hudRedirected=false;
    cockpit::Withdraw(); state.pair.reset();
    state.copier.Reset(); // Waits for the copies before their images go away.
    state.mirror.Reset();
    state.capture={}; state.captureRight={}; state.pairCapture=false;
    state.xr.Shutdown(); state.device.Reset(); state.queue.Reset();
}

// Opens the XR session with image zero at the back buffer's size and format family.
bool Open(ScreenState& state,const D3D12_RESOURCE_DESC& back) {
    if(!state.xr.Initialize(state.device.Get(),state.queue.Get(),UINT(back.Width),back.Height,back.Format,state.stereo)) { Stop(state,"initialization"); return false; }
    if(state.stereo && (state.hudTarget.width!=UINT(back.Width) || state.hudTarget.height!=back.Height)) {
        hudredirect::SetTarget({}); state.hudRedirected=false;
        if(state.hudTarget.texture) state.retiredHud.push_back(state.hudTarget);
        if(!state.hudTarget.Create(state.device.Get(),UINT(back.Width),back.Height)) RuntimeLog("XR HUD panel unavailable: the HUD stays in the eyes");
    }
    state.imageWidth=UINT(back.Width); state.imageHeight=back.Height; state.capture={}; state.captureRight={}; state.pairCapture=false;
    if(auto log=logger.load()) log("XR screen enabled on the game's D3D12 queue: image %ux%u format=%u; the first focused, tracked frame centres the screen",
                                  state.imageWidth,state.imageHeight,unsigned(state.xr.Format()));
    return true;
}

bool Prepare(ScreenState& state,ID3D12CommandQueue* queue,const D3D12_RESOURCE_DESC& back) {
    if(state.attempted) {
        if(state.stopped) return false;
        if(queue!=state.queue.Get()) { Stop(state,"game-queue-changed"); return false; }
        if(FormatFamily(back.Format)!=FormatFamily(state.xr.Format())) { Stop(state,"back-buffer-format-changed"); return false; }
        // The screen shows a smaller back buffer's rectangle; stereo eyes need the images' exact size.
        const bool fits=state.stereo ? back.Width==state.imageWidth && back.Height==state.imageHeight :
                                       back.Width<=state.imageWidth && back.Height<=state.imageHeight;
        if(fits) return true;
        // Another window size or resolution: the session opens again with the images at the new size.
        if(++state.restarts>MaxRestarts) { Stop(state,"back-buffer-grew"); return false; }
        if(auto log=logger.load()) log("XR screen reopens for a back buffer of %llux%u (images %ux%u)",
                                      static_cast<unsigned long long>(back.Width),back.Height,state.imageWidth,state.imageHeight);
        cockpit::Withdraw(); state.pair.reset();
        if(!state.copier.WaitIdle()) { Stop(state,"copy-timeout"); return false; }
        state.xr.Shutdown();
        return Open(state,back);
    }
    state.attempted=true;
    state.settings=screen::Settings::Read(RuntimeLog);
    state.captureRequested=screen::Flag(L"F12020VR_LAB_CAPTURE");
    state.diagnostics=screen::Flag(L"F12020VR_DIAGNOSTICS");
    {
        char text[64]{};
        const DWORD length=GetEnvironmentVariableA("F12020VR_HUD",text,sizeof(text));
        if(length && (length>=sizeof(text) || !HudPlacement::Parse(std::string_view(text,length),state.hud))) RuntimeLog("XR HUD placement rejected; using the defaults");
        if(auto log=logger.load()) log("XR HUD panel follow=%u distance=%.2f m size=%d%% right=%d cm up=%d cm",unsigned(state.hud.follow),double(state.hud.distance),
                                      state.hud.size,state.hud.right,state.hud.up);
    }
    state.folder=screen::EnvironmentPath(L"F12020VR_LOG_DIR");
    state.stereo=cockpit::Requested();
    if(state.stereo) {
        RuntimeLog("XR stereo on: the main view renders one eye per game frame; other screens use the virtual screen");
        // The launcher sets the game's resolution to the headset's per-eye size times the render scale; each eye's image
        // takes the back buffer 1:1, so the game's own size is the eye resolution.
        char scene[32]{};
        const DWORD length=GetEnvironmentVariableA("F12020VR_SCENE",scene,sizeof(scene));
        if(auto log=logger.load()) log("XR stereo eye resolution requested=%s back_buffer=%llux%u",length && length<sizeof(scene) ? scene : "unset",
                                      static_cast<unsigned long long>(back.Width),back.Height);
    }
    if(auto log=logger.load()) log("XR screen width=%.2f m distance=%.2f m recenter_key=%s tilt=%u lab_capture=%u",state.settings.placement.width,
                                  state.settings.placement.distance,state.settings.recenterKey.Describe().c_str(),unsigned(state.settings.recenterTilt),
                                  unsigned(state.captureRequested && !state.folder.empty()));
    if(!FormatFamily(back.Format)) { Stop(state,"back-buffer-format"); return false; }
    ComPtr<ID3D12Device> device;
    if(FAILED(queue->GetDevice(IID_PPV_ARGS(&device))) || !state.copier.Initialize(device.Get(),queue)) { Stop(state,"copy-initialization"); return false; }
    state.device=device; state.queue=queue;
    return Open(state,back);
}

double Milliseconds(const ScreenState& state,const LARGE_INTEGER& from,const LARGE_INTEGER& to) noexcept {
    return state.timing.frequency.QuadPart ? 1000.0*double(to.QuadPart-from.QuadPart)/double(state.timing.frequency.QuadPart) : 0.0;
}

// Diagnostics: one line every 5 s with the game's frame time (Present to Present), stereo pairs and screen frames a
// second, the time waiting for the headset (xrWaitFrame) and for our GPU copies, and our own time in Present.
void TimingFrame(ScreenState& state,const LARGE_INTEGER& start,const LARGE_INTEGER& end) noexcept {
    auto& t=state.timing;
    if(!state.diagnostics || t.lines>=400) return;
    if(!t.frequency.QuadPart) { QueryPerformanceFrequency(&t.frequency); t.windowStart=start; t.pairsAtStart=state.pairs; t.screenAtStart=state.xr.ScreenSubmitted(); }
    if(t.lastPresent.QuadPart) {
        const double frame=Milliseconds(state,t.lastPresent,start);
        t.frameSum+=frame; t.frameMax=std::max(t.frameMax,frame); ++t.frames;
    }
    t.lastPresent=start;
    const double ours=Milliseconds(state,start,end);
    t.ourMs+=ours; t.ourMax=std::max(t.ourMax,ours);
    const double window=Milliseconds(state,t.windowStart,end);
    if(window<5000.0 || !t.frames) return;
    auto log=logger.load();
    unsigned submitted{},skipped{};
    hudredirect::TakeSharedCounts(submitted,skipped);
    if(log) log("XR timing game_frame_ms avg=%.2f max=%.2f fps=%.1f pairs_per_s=%.1f screen_per_s=%.1f headset_wait_ms avg=%.2f max=%.2f copy_wait_ms=%.1f per_s ours_ms avg=%.2f max=%.2f lists_skipped=%u/%u",
                t.frameSum/t.frames,t.frameMax,1000.0*t.frames/window,1000.0*double(state.pairs-t.pairsAtStart)/window,
                1000.0*double(state.xr.ScreenSubmitted()-t.screenAtStart)/window,t.waits ? t.headsetWait/t.waits : 0.0,t.headsetWaitMax,
                state.copier.TakeWaitedMs()*1000.0/window,t.ourMs/t.frames,t.ourMax,skipped,submitted);
    ++t.lines;
    t.windowStart=end; t.frameSum=t.frameMax=t.headsetWait=t.headsetWaitMax=t.ourMs=t.ourMax=0; t.frames=t.waits=0;
    t.pairsAtStart=state.pairs; t.screenAtStart=state.xr.ScreenSubmitted();
}

void TimingWait(ScreenState& state,const LARGE_INTEGER& start) noexcept {
    if(!state.diagnostics || !state.timing.frequency.QuadPart) return;
    LARGE_INTEGER end{}; QueryPerformanceCounter(&end);
    const double waited=Milliseconds(state,start,end);
    state.timing.headsetWait+=waited; state.timing.headsetWaitMax=std::max(state.timing.headsetWaitMax,waited); ++state.timing.waits;
}

bool CaptureDue(const ScreenState& state,uint64_t frame) noexcept {
    return state.captureRequested && !state.folder.empty() && state.captures<MaxCaptures && (frame==300 || frame%1500==0);
}

// Lab only: waits for the GPU (a hitch), then writes headset-<name>-<frame>.bmp.
void SaveCapture(ScreenState& state,D3D12Readback& readback,const wchar_t* name,uint64_t frame) {
    auto log=logger.load();
    const uint8_t* data=state.copier.WaitIdle() ? readback.Map() : nullptr;
    if(!data) { if(log) log("XR capture unavailable"); return; }
    const auto image=screenshot::Bmp(readback.width,readback.height,data,readback.footprint.Footprint.RowPitch,readback.rgba);
    readback.Unmap();
    const auto path=std::filesystem::path(state.folder)/(std::wstring(L"headset-")+name+L"-"+std::to_wstring(frame)+L".bmp");
    std::ofstream output(path,std::ios::binary|std::ios::trunc);
    output.write(reinterpret_cast<const char*>(image.data()),std::streamsize(image.size()));
    if(log) log("XR capture %ls frame=%llu saved=%u %ux%u",name,static_cast<unsigned long long>(frame),unsigned(output.good() && !image.empty()),
                readback.width,readback.height);
}

void PublishEye(ScreenState& state,unsigned eye) {
    const auto& views=state.pair->Views();
    cockpit::EyeRequest request;
    request.id=++state.nextId; request.eye=eye;
    request.pose=state.pair->RelativeEyePose(eye); request.fov=views[eye].fov;
    cockpit::Publish(request);
    state.expectEye=eye; state.expectId=request.id;
    // Graphics > Performance: one game frame of each pair reuses the other's mirrors and reflections. The skipped eye
    // alternates by pair, so the frames that render them (0, 3, 4, 7, 8, ...) meet every phase of the game's own
    // alternating modes (mirrors every other frame, one cube face or axis per frame); skipping the same eye every pair
    // would freeze a mirror or half the cube faces.
    if(eye==0) state.sharedSkipEye^=1u;
    hudredirect::SetSkipShared(eye==state.sharedSkipEye);
}

// One stereo Present (screen_vr.cpp's StereoPresent with a copy). The image just rendered belongs to the eye the main
// view's camera used; it goes to that eye's image when it is the eye this pair expects. After the right eye the pair
// is submitted with the poses the game rendered, and the next pair begins (waiting for the headset's frame),
// publishing its left eye for the next game frame. Returns false when this Present is not part of a stereo pair: the
// caller shows it on the virtual screen.
bool StereoPresent(ScreenState& state,ID3D12Resource* back,UINT width,UINT height) {
    uint64_t id{}; unsigned eye{};
    // A Bink video (intros, the swipe before a session) is never 3D, whatever scene runs behind it.
    const bool seen=cockpit::TakeSeen() && !videoplayback::Playing();
    const bool rendered=cockpit::TakeUsed(id,eye);
    auto log=logger.load();
    if(state.pair) {
        if(rendered && id==state.expectId && eye==state.expectEye) {
            auto image=state.pair->AcquireEye(eye);
            auto* resource=image.Resource12();
            if(eye==0) state.pairCapture=resource && CaptureDue(state,state.pairs+1) && state.capture.Prepare(state.device.Get(),resource,width,height) &&
                                         state.captureRight.Prepare(state.device.Get(),resource,width,height);
            auto* readback=state.pairCapture ? (eye==0 ? &state.capture : &state.captureRight) : nullptr;
            const auto desc=back->GetDesc();
            if(!state.mirror || state.mirror->GetDesc().Width!=desc.Width || state.mirror->GetDesc().Height!=desc.Height || state.mirror->GetDesc().Format!=desc.Format)
                state.mirror=CreateMirror(state.device.Get(),desc);
            const auto mirrorCopy=!state.mirror ? MirrorCopy::None : eye==0 ? MirrorCopy::Save : MirrorCopy::Restore;
            if(!resource || width!=image.Width() || height!=image.Height() ||
               !state.copier.Copy(back,resource,width,height,readback,state.mirror.Get(),mirrorCopy) || !image.Complete()) {
                Stop(state,"stereo-eye-incomplete"); return true;
            }
            if(eye==0) { PublishEye(state,1); return true; }
            bool submitted{};
            if(state.hudRedirected && state.hudTarget.texture) {
                // This frame's HUD went to the HUD target: onto its own panel, in front of the pair.
                state.hudUsed=true;
                auto overlay=state.pair->AcquireOverlay();
                auto* panel=overlay.Resource12();
                const bool capture=state.pairCapture && panel && state.hudCapture.Prepare(state.device.Get(),panel,width,height);
                if(!panel || overlay.Width()!=width || overlay.Height()!=height ||
                   !state.copier.Hud(state.hudTarget.texture.Get(),state.hudTarget.view,panel,width,height,capture ? &state.hudCapture : nullptr) || !overlay.Complete()) {
                    Stop(state,"hud-panel-incomplete"); return true;
                }
                submitted=state.pair->SubmitOverlay(float(width)/float(height),state.hud.distance,state.hud.Width(),state.hud.follow,state.hud.RightMetres(),state.hud.UpMetres());
                if(capture && submitted) SaveCapture(state,state.hudCapture,L"hud",state.pairs+1);
            } else {
                submitted=state.pair->Submit();
            }
            state.pair.reset();
            if(!submitted) { Stop(state,"stereo-pair-incomplete"); return true; }
            ++state.pairs;
            if(log && (state.pairs<=3 || state.pairs%300==0))
                log("XR stereo pairs=%llu dropped=%llu screen_fallbacks=%llu",static_cast<unsigned long long>(state.pairs),
                    static_cast<unsigned long long>(state.dropped),static_cast<unsigned long long>(state.fallbacks));
            if(state.pairCapture) {
                ++state.captures; state.pairCapture=false;
                SaveCapture(state,state.capture,L"left",state.pairs); SaveCapture(state,state.captureRight,L"right",state.pairs);
            }
        } else {
            // The main view rendered another eye or not at all: never show half a pair.
            state.pair.reset(); cockpit::Withdraw(); ++state.dropped; state.pairCapture=false;
            if(log && state.dropped<=8)
                log("XR stereo pair dropped rendered=%u id=%llu/%llu eye=%u/%u",unsigned(rendered),static_cast<unsigned long long>(id),
                    static_cast<unsigned long long>(state.expectId),eye,state.expectEye);
            if(!seen) { state.drivingFrames=0; ++state.fallbacks; return false; }
        }
    } else if(!seen) {
        state.drivingFrames=0; ++state.fallbacks; // Not a 3D scene (intro videos, menus, loading): the virtual screen.
        return false;
    } else if(++state.drivingFrames<EnterStereoFrames) {
        return false; // The driving view must last a moment before 3D starts.
    }
    LARGE_INTEGER waitStart{}; QueryPerformanceCounter(&waitStart);
    auto frame=state.xr.BeginFrame(++state.sequence);
    TimingWait(state,waitStart);
    if(!frame) {
        if(state.xr.Exiting()) Stop(state,"runtime-unavailable");
        return false; // Not centred yet: the screen path waits too.
    }
    state.pair.emplace(std::move(frame));
    PublishEye(state,0);
    // This Present's image was rendered before the pair began, without an eye: the headset keeps its last frame.
    return true;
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
        LARGE_INTEGER presentStart{}; QueryPerformanceCounter(&presentStart);
        struct TimingScope {
            ScreenState& state; const LARGE_INTEGER& start;
            ~TimingScope() { try { LARGE_INTEGER end{}; QueryPerformanceCounter(&end); TimingFrame(state,start,end); } catch(...) { } }
        } timingScope{state,presentStart};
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
        const UINT width=UINT(desc.Width),height=desc.Height;
        // After this Present: a frame whose HUD went to the HUD target but not onto the panel is cleared, and the next
        // frame's HUD goes there only while the headset shows 3D (menus keep their UI on the virtual screen).
        struct HudNext {
            ScreenState& state;
            ~HudNext() {
                try {
                    if(state.stopped) return;
                    if(state.hudRedirected && !state.hudUsed && state.hudTarget.texture)
                        state.copier.Hud(state.hudTarget.texture.Get(),state.hudTarget.view,nullptr,0,0);
                    state.hudUsed=false;
                    state.hudRedirected=state.lastStereo && state.hudTarget.texture;
                    hudredirect::SetTarget(state.hudRedirected ? state.hudTarget.view : D3D12_CPU_DESCRIPTOR_HANDLE{});
                } catch(...) { }
            }
        } hudNext{state};
        if(state.stereo) {
            cockpit::SetSceneAspect(float(width)/float(height));
            const bool stereo=StereoPresent(state,back.Get(),width,height);
            if(stereo!=state.lastStereo && state.switches<64) {
                ++state.switches; state.lastStereo=stereo;
                log("XR headset shows %s (pairs=%llu)",stereo ? "3D" : "the virtual screen",static_cast<unsigned long long>(state.pairs));
            }
            if(!stereo) hudredirect::SetSkipShared(false);
            if(stereo || state.stopped) return;
        }
        LARGE_INTEGER screenWait{}; QueryPerformanceCounter(&screenWait);
        auto frame=state.xr.BeginScreenFrame(++state.sequence);
        TimingWait(state,screenWait);
        if(!frame) {
            if(state.xr.Exiting()) Stop(state,"runtime-unavailable");
            else if(state.waits<8 && state.sequence%90==0) { ++state.waits; RuntimeLog("XR screen waiting for the headset session"); }
            return;
        }
        const uint64_t next=state.xr.ScreenSubmitted()+1;
        auto eye=frame.AcquireEye(0);
        auto* image=eye.Resource12();
        const bool capture=image && CaptureDue(state,next) && state.capture.Prepare(state.device.Get(),image,width,height);
        const bool ready=image && width<=eye.Width() && height<=eye.Height() &&
                         state.copier.Copy(back.Get(),image,width,height,capture ? &state.capture : nullptr) && eye.Complete();
        if(!ready || !frame.SubmitScreen(float(width)/float(height),state.settings.placement.distance,state.settings.placement.width,width,height)) {
            frame.Abort(); Stop(state,"screen-frame-incomplete"); return;
        }
        const auto submitted=state.xr.ScreenSubmitted();
        if(submitted<=3 || submitted%600==0) log("XR screen submitted=%llu source=%ux%u format=%u",static_cast<unsigned long long>(submitted),width,height,unsigned(desc.Format));
        if(capture) { ++state.captures; SaveCapture(state,state.capture,L"screen",submitted); }
    } catch(...) { Stop(*State(),"present-exception"); }
}
}
