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
#include "eye_time.h"
#include "frame_motion.h"
#include "frame_reprojection.h"
#include "frame_timing12.h"
#include "fsr_upscale.h"
#include "headset_resolution.h"
#include "hud_placement.h"
#include "hud_redirect.h"
#include "last_frame.h"
#include "performance_display.h"
#include "research_threads.h"
#include "scene_constants.h"
#include "screen_settings.h"
#include "screenshot.h"
#include "stereo_scene.h"
#include "vr_menu.h"
#include "vr_menu_input.h"
#include "vr_menu_panel.h"
#include "xr_runtime.h"
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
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
    // Research (F12020VR_RESEARCH_CAPTURE_RUN=<2-8>, with lab captures at F12020VR_RESEARCH_CAPTURE_AT's times only):
    // each capture takes that many consecutive pairs, saved after the last, so no wait for the GPU falls between them
    // (shimmer, docs/research/foveated-rendering.md). Slots 2i and 2i+1 hold pair i's eyes.
    std::vector<D3D12Readback> runCaptures;
    std::vector<uint64_t> runPairs;
    unsigned captureRun=1,runLeft{};
    uint64_t runDropped{};
    // Stereo: one headset frame per pair of game frames, left eye first.
    bool stereo{};
    std::optional<XrRuntime::Frame> pair;
    // The views the pair being rendered uses: its eyes' poses for the game's camera (PublishEye) and, with frame
    // generation, its stereo layer's views when it is submitted.
    std::array<XrView,2> renderViews{{{XR_TYPE_VIEW},{XR_TYPE_VIEW}}};
    unsigned expectEye{};
    // Frame generation (F12020VR_FRAME_GENERATION=2x from the launcher; docs/research/frame-generation.md): one headset
    // frame per game frame, so the game renders half the headset's rate. The left eye's Present submits a frame
    // generated from the pairs before; the right eye's submits the real pair, whose eyes wait in a slot of their own until
    // then. Slots hold the pair being rendered, the one before and the one before that (the generator's history).
    struct Generation {
        bool requested{},open{}; // open: a pair is being rendered (its left eye was asked for)
        struct Slot {
            std::array<ComPtr<ID3D12Resource>,2> eyes; // typeless storage of the eye images' family, in RENDER_TARGET
            // Each eye's G-buffer depth (its depth plane, in NON_PIXEL_SHADER_RESOURCE) and the game's camera it rendered
            // with (cockpit::CameraFor), when both were found.
            std::array<ComPtr<ID3D12Resource>,2> depth;
            std::array<cockpit::FrameCamera,2> cameras{};
            std::array<bool,2> haveDepth{},haveCamera{};
            std::array<XrView,2> views{{{XR_TYPE_VIEW},{XR_TYPE_VIEW}}};
            XrTime displayTime{}; // the real frame's
            UINT renderWidth{},renderHeight{}; // the game's picture before any upscale: the depth's extent
            uint64_t pair{};
            bool complete{};
        };
        std::array<Slot,3> slots;
        unsigned slot{}; // the pair being rendered goes here
        uint64_t generated{},skipped{},failures{},depthMissing{},cameraMissing{},reprojected{};
        unsigned reports{};
        uint64_t depthSequence{}; // eyedepth's copies when the last eye's depth was held
        D3D12Readback depthCapture; // lab: the left eye's depth with each capture
        bool depthCaptured{};
        // The generator: depth reprojection (frame_reprojection.h), or the last pair repeated where it can't run (no depth
        // or camera for an eye) and when F12020VR_RESEARCH_FRAMEGEN_REPEAT=1 asks for it, to compare.
        bool reproject{};
        FrameReprojection reprojection;
        std::array<D3D12Readback,2> generatedCapture; // lab: the generated left eye and its source, with each capture
    } gen;
    unsigned sharedSkipEye{}; // Graphics > Performance: the eye whose frame leaves the shared work out this pair
    // Graphics > Resolution: the share of each eye's field of view kept, in percent (helmet view: only the height). The
    // launcher renders the game that much smaller; the eyes' views are cropped to match (XrRuntime::CropFieldOfView).
    uint32_t fovWidth=100,fovHeight=100;
    // The Toggle VR key: the headset shows the virtual screen (the game's own view and menus) until it is pressed again.
    bool forcedScreen{};
    unsigned padReports{},wheelScans{};
    RecenterPoll togglePoll;
    bool timingStarted{}; // the 3D session's performance summary (frame_timing12.h) was started, or tried
    // Settings > Diagnostics > FPS + GPU usage (F12020VR_PERFORMANCE_DISPLAY=follow|fixed): the strip below the view or
    // below the HUD's place, in 3D. The frame rate counts submitted pairs from the start of each stretch of 3D.
    bool perfDisplay{},perfFollow{};
    SubmittedFrameRate perfRate;
    ULONGLONG perfDrawn{};
    std::vector<uint8_t> perfPixels; // BGRA, PerformanceStrip::Width x Height
    unsigned perfCaptures{},perfDraws{};
    // The launcher's Stop VR (F12020VR_XR_STOP_FILE, launcher/SessionRequests.vb): polled every StopPollMs.
    std::wstring stopFile;
    bool stopFileRead{};
    ULONGLONG stopNext{};
    // Both eyes from one game frame (F12020VR_RESEARCH_ONE_FRAME_STEREO=1, hud_redirect.h): every game frame renders the left
    // eye and its view lists run again for the right eye at its Present.
    bool oneFrame{};
    struct Replay {
        unsigned count{},failures{},consecutiveFailures{},recorded{},replayed{},scenes{},patched{},refused{},unreadable{},skipped{},compute{},fences{};
        double waitSum{},waitMax{};
        uint64_t validations{};
        unsigned described{}; bool dumped{};
        // The right eye's view of the previous frame: its scene_view_prev (motion vectors, temporal effects).
        std::array<uint8_t,stereoscene::SceneViewBytes> previousRight{};
        bool havePrevious{};
    } replay;
    uint64_t expectId{},nextId{},pairs{},dropped{},fallbacks{};
    bool lastStereo{}; unsigned switches{}; // diagnostics: when the headset changes between 3D and the virtual screen
    // The monitor shows the left eye only: its frame is kept here and put back into the right eye's back buffer.
    ComPtr<ID3D12Resource> mirror;
    // The video walls (last_frame.h): the picture both eyes of a pair see on them, kept from the game's last-frame
    // texture (wallSource, compared only) after each right eye's frame.
    bool walls{},wallKept{};
    ComPtr<ID3D12Resource> wallPicture;
    ID3D12Resource* wallSource{};
    unsigned wallReports{};
    // Research (F12020VR_RESEARCH_TAA_EYES=own, last_frame.h taahistory): each eye's last TAA output, kept after its frame
    // and put back where the next frame of that eye reads its history. taaKept: which eye's is current.
    bool taaOwn{};
    std::array<ComPtr<ID3D12Resource>,2> taaHistory;
    std::array<bool,2> taaKept{};
    ID3D12Resource* taaSource[2]{};
    uint64_t taaSwaps{},taaMissing{},taaFailed{},taaLastWrites{};
    unsigned taaReports{},taaWrittenBy[2][2]{};
    // The HUD panel (stereo): the game's HUD pass draws into hudTarget (hud_redirect.h) while 3D shows; the right eye
    // of each pair copies it into the overlay image. Replaced targets stay alive: frames recorded against them may
    // still be on the GPU.
    HudPlacement hud;
    D3D12HudTarget hudTarget;
    std::vector<D3D12HudTarget> retiredHud;
    D3D12Readback hudCapture;
    bool hudRedirected{},hudUsed{};
    // A full-screen layer of UI over the 3D scene (an intro's title card on black, a fade, a menu's dimmed backdrop): the
    // HUD panel then comes in front of the player like the virtual screen, following the view, instead of the HUD's
    // own place, where it would hang as a dark sheet (D3D12QueueCopy::TakeCoverage). Settles over a few pairs.
    bool uiCovered{};
    unsigned coveredRun{},clearRun{};
    // The seat and HUD menu (vr_menu.h) while 3D shows: Tab opens its panel in front of the view.
    vrmenu::Menu menu;
    MenuPanelImage panelImage;
    XrPosef panelPose{{0,0,0,1},{0,0,0}};
    bool panelPlaced{};
    HWND window{};
    LARGE_INTEGER menuLast{};
    double menuSeconds{};
    unsigned menuCaptures{};
    bool padHints{}; // the panel shows the Xbox controller's buttons: the last input came from one
    std::filesystem::path dataFolder; // the launcher's data folder: seat.txt and hud.txt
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
    // imageWidth/imageHeight: the back buffer's size the session opened with (the virtual screen's and HUD's images).
    UINT imageWidth{},imageHeight{};
    // FSR 1 for the 3D eyes (F12020VR_FSR=<width>x<height> from the launcher, F12020VR_RESEARCH_FSR_SHARPNESS in stops): the eye
    // images at that size, filled by the upscale instead of the 1:1 copy. Unset, unavailable or not larger: 1:1.
    FsrUpscale upscale;
    UINT fsrWidth{},fsrHeight{};
    float fsrSharpness{FsrUpscale::DefaultSharpness};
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
    frametiming12::Stop();
    menuinput::Withhold(false,false); state.menu.Dismiss();
    state.hudRedirected=false;
    cockpit::Withdraw(); state.pair.reset();
    state.copier.Reset(); // Waits for the copies before their images go away.
    state.gen.open=false; state.gen.slots={}; state.gen.reprojection.Reset();
    state.upscale.Reset();
    state.mirror.Reset(); state.wallPicture.Reset(); state.wallKept=false;
    state.taaHistory={}; state.taaKept={};
    state.capture={}; state.captureRight={}; state.pairCapture=false; state.runCaptures.clear(); state.runPairs.clear(); state.runLeft=0;
    state.xr.Shutdown(); state.device.Reset(); state.queue.Reset();
}

int ResearchTaaEyes();
// Graphics > Anti-aliasing in 3D, TAA or DLSS: both eyes render the union of their horizontal fields of view.
bool MatchedEyesRequested() {
    wchar_t value[4]{};
    return GetEnvironmentVariableW(L"F12020VR_MATCHED_EYES",value,4)==1 && value[0]==L'1';
}

// The launcher's FSR request: F12020VR_FSR=<width>x<height> (the eye images' size, at most the runtime's limit) and
// F12020VR_RESEARCH_FSR_SHARPNESS (0-2 stops below the sharpest; AMD's 0.2 when unset). Anything else leaves FSR off.
void ReadUpscale(ScreenState& state) {
    char text[32]{};
    const DWORD length=GetEnvironmentVariableA("F12020VR_FSR",text,sizeof(text));
    if(!length || length>=sizeof(text)) return;
    unsigned width{},height{}; char end{};
    if(sscanf_s(text,"%ux%u%c",&width,&height,&end,1)!=2 || width<64 || height<64 || width>16384 || height>16384) {
        RuntimeLog("XR FSR 1 request ignored: F12020VR_FSR is not <width>x<height>"); return;
    }
    state.fsrWidth=width; state.fsrHeight=height;
    char sharp[16]{};
    const DWORD sharpLength=GetEnvironmentVariableA("F12020VR_RESEARCH_FSR_SHARPNESS",sharp,sizeof(sharp));
    float sharpness{};
    if(sharpLength && sharpLength<sizeof(sharp) && sscanf_s(sharp,"%f%c",&sharpness,&end,1)==1 && sharpness>=0.f && sharpness<=2.f) state.fsrSharpness=sharpness;
}

// FSR's output for this back buffer: the requested size when 3D and larger in either direction, else none (0x0).
bool UpscaleWanted(const ScreenState& state,const D3D12_RESOURCE_DESC& back) {
    return state.stereo && state.fsrWidth && state.fsrWidth>=back.Width && state.fsrHeight>=back.Height &&
           (state.fsrWidth>back.Width || state.fsrHeight>back.Height);
}

// The 3D eye images' size: FSR's output when it upscales, else the back buffer's (width x height).
UINT EyeWidth(const ScreenState& state,UINT width) { return state.upscale.Ready() ? state.upscale.OutputWidth() : width; }
UINT EyeHeight(const ScreenState& state,UINT height) { return state.upscale.Ready() ? state.upscale.OutputHeight() : height; }
FsrUpscale* Upscale(ScreenState& state) { return state.upscale.Ready() ? &state.upscale : nullptr; }

// Opens the XR session with image zero at the back buffer's size and format family (the 3D eyes at FSR's output size
// when it upscales).
bool Open(ScreenState& state,const D3D12_RESOURCE_DESC& back) {
    state.upscale.Reset();
    if(UpscaleWanted(state,back)) {
        auto log=logger.load();
        if(state.upscale.Initialize(state.device.Get(),back.Format,UINT(back.Width),back.Height,state.fsrWidth,state.fsrHeight,state.fsrSharpness)) {
            if(log) log("XR FSR 1 upscale on: %llux%u to %ux%u sharpness=%.2f",static_cast<unsigned long long>(back.Width),back.Height,
                        state.fsrWidth,state.fsrHeight,double(state.fsrSharpness));
        } else if(log) log("XR FSR 1 upscale unavailable (format=%u): the eyes take the game's frames 1:1",unsigned(back.Format));
    } else if(state.fsrWidth) {
        if(auto log=logger.load()) log("XR FSR 1 upscale off: %ux%u is not larger than the back buffer %llux%u",state.fsrWidth,state.fsrHeight,
                                      static_cast<unsigned long long>(back.Width),back.Height);
    }
    if(!state.xr.Initialize(state.device.Get(),state.queue.Get(),UINT(back.Width),back.Height,back.Format,state.stereo,state.stereo,state.stereo && state.perfDisplay,
                            state.upscale.Ready() ? state.upscale.OutputWidth() : 0,state.upscale.Ready() ? state.upscale.OutputHeight() : 0)) {
        Stop(state,"initialization"); return false;
    }
    // The 3D eyes' field of view, cropped as the launcher cropped the game's size (the virtual screen is never cropped).
    if(state.stereo && !state.xr.CropFieldOfView(float(state.fovWidth)/100.f,float(state.fovHeight)/100.f)) { Stop(state,"field-of-view"); return false; }
    // Matched eyes: TAA or DLSS in 3D (the launcher's F12020VR_MATCHED_EYES=1, docs/research/foveated-rendering.md), or
    // the lab's F12020VR_RESEARCH_TAA_EYES=matched.
    if(state.stereo && (ResearchTaaEyes()==3 || MatchedEyesRequested())) state.xr.MatchHorizontalFov();
    if(state.stereo && (state.hudTarget.width!=UINT(back.Width) || state.hudTarget.height!=back.Height)) {
        hudredirect::SetTarget({}); state.hudRedirected=false;
        if(state.hudTarget.texture) state.retiredHud.push_back(state.hudTarget);
        if(!state.hudTarget.Create(state.device.Get(),UINT(back.Width),back.Height)) RuntimeLog("XR HUD panel unavailable: the HUD stays in the eyes");
    }
    state.imageWidth=UINT(back.Width); state.imageHeight=back.Height; state.capture={}; state.captureRight={}; state.pairCapture=false;
    state.runCaptures.clear(); state.runPairs.clear(); state.runLeft=0;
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
        cockpit::Withdraw(); state.pair.reset(); state.gen.open=false;
        if(!state.copier.WaitIdle()) { Stop(state,"copy-timeout"); return false; }
        state.gen.slots={}; state.gen.reprojection.Reset();
        state.xr.Shutdown();
        return Open(state,back);
    }
    state.attempted=true;
    state.settings=screen::Settings::Read(RuntimeLog);
    state.captureRequested=screen::Flag(L"F12020VR_LAB_CAPTURE");
    {
        wchar_t value[8]{};
        const DWORD length=GetEnvironmentVariableW(L"F12020VR_RESEARCH_CAPTURE_RUN",value,8);
        state.captureRun=length && length<8 ? std::clamp(unsigned(_wtoi(value)),1u,8u) : 1u;
    }
    state.diagnostics=screen::Flag(L"F12020VR_DIAGNOSTICS");
    {
        char text[16]{};
        const DWORD length=GetEnvironmentVariableA("F12020VR_PERFORMANCE_DISPLAY",text,sizeof(text));
        const std::string_view value(text,length<sizeof(text) ? length : 0);
        state.perfDisplay=value=="follow" || value=="fixed"; state.perfFollow=value=="follow";
        if(length && !state.perfDisplay) RuntimeLog("XR FPS / GPU strip setting rejected; the strip stays off");
        else if(state.perfDisplay) RuntimeLog(state.perfFollow ? "XR FPS / GPU strip on in 3D: below the view" : "XR FPS / GPU strip on in 3D: below the HUD's place");
    }
    {
        char text[64]{};
        const DWORD length=GetEnvironmentVariableA("F12020VR_HUD",text,sizeof(text));
        if(length && (length>=sizeof(text) || !HudPlacement::Parse(std::string_view(text,length),state.hud))) RuntimeLog("XR HUD placement rejected; using the defaults");
        if(auto log=logger.load()) log("XR HUD panel follow=%u distance=%.2f m size=%d%% right=%d cm up=%d cm",unsigned(state.hud.follow),double(state.hud.distance),
                                      state.hud.size,state.hud.right,state.hud.up);
    }
    state.folder=screen::EnvironmentPath(L"F12020VR_LOG_DIR");
    {
        // The seat offset from the launcher (F12020VR_SEAT="right up forward", millimetres), and the menu that edits it
        // and the HUD's placement. The launcher's data folder is two above the session's log folder.
        vrmenu::Seat seat;
        char text[64]{};
        const DWORD length=GetEnvironmentVariableA("F12020VR_SEAT",text,sizeof(text));
        if(length && (length>=sizeof(text) || !vrmenu::Seat::Parse(std::string_view(text,length),seat))) RuntimeLog("XR seat offset rejected; using none");
        if(!state.folder.empty()) state.dataFolder=std::filesystem::path(state.folder).parent_path().parent_path();
        // A lab script's saves stay in the session's log folder: they never reach the player's launcher settings.
        if(GetEnvironmentVariableW(L"F12020VR_RESEARCH_MENU_KEYS",nullptr,0)) state.dataFolder=state.folder;
        // The wheel buttons bound on the menu's Wheel page (wheel.txt, the game's own: the launcher does not edit it).
        vrmenu::WheelBindings wheel{};
        if(!state.dataFolder.empty()) {
            std::ifstream input(state.dataFolder/L"wheel.txt",std::ios::binary);
            std::string bindings(4096,'\0');
            input.read(bindings.data(),std::streamsize(bindings.size()));
            bindings.resize(size_t(std::max<std::streamsize>(input.gcount(),0)));
            wheel=vrmenu::ParseBindings(bindings);
        }
        state.menu=vrmenu::Menu(seat,state.hud,wheel);
        unsigned bound{};
        for(const auto& binding:wheel) bound+=binding.Bound() ? 1u : 0u;
        if(auto log=logger.load()) log("XR menu wheel bindings=%u",bound);
        if(auto log=logger.load()) log("XR seat offset right=%d up=%d forward=%d mm",seat.right,seat.up,seat.forward);
    }
    state.stereo=cockpit::Requested();
    state.oneFrame=state.stereo && hudredirect::ReplayRequested();
    state.walls=state.stereo && !state.oneFrame && lastframe::Requested();
    state.taaOwn=state.stereo && !state.oneFrame && taahistory::Requested();
    if(state.oneFrame) RuntimeLog("XR stereo on: each game frame renders the left eye and replays its view for the right eye (one-frame stereo, lab)");
    else if(state.stereo) {
        RuntimeLog("XR stereo on: the main view renders one eye per game frame; other screens use the virtual screen");
        // The launcher sets the game's resolution to the headset's per-eye size times the render scale; each eye's image
        // takes the back buffer 1:1, so the game's own size is the eye resolution.
        char scene[32]{};
        const DWORD length=GetEnvironmentVariableA("F12020VR_SCENE",scene,sizeof(scene));
        if(auto log=logger.load()) log("XR stereo eye resolution requested=%s back_buffer=%llux%u",length && length<sizeof(scene) ? scene : "unset",
                                      static_cast<unsigned long long>(back.Width),back.Height);
    }
    if(state.stereo && !state.oneFrame) {
        // Graphics > Performance > Frame generation (F12020VR_FRAME_GENERATION=2x|off).
        char text[16]{};
        const DWORD length=GetEnvironmentVariableA("F12020VR_FRAME_GENERATION",text,sizeof(text));
        const std::string_view value(text,length<sizeof(text) ? length : 0);
        state.gen.requested=value=="2x";
        if(length && !state.gen.requested && value!="off") RuntimeLog("XR frame generation setting rejected; it stays off");
        if(state.gen.requested) {
            state.gen.reproject=!screen::Flag(L"F12020VR_RESEARCH_FRAMEGEN_REPEAT");
            RuntimeLog(state.gen.reproject ?
                       "XR frame generation 2x: one headset frame per game frame, the game at half the headset's rate; the frame between pairs is the last pair reprojected with its depth" :
                       "XR frame generation 2x: one headset frame per game frame, the game at half the headset's rate; the frame between pairs repeats the last pair (research)");
            if(state.captureRun>1) { state.captureRun=1; RuntimeLog("XR capture runs are off with frame generation: single captures only"); }
        }
    }
    if(state.stereo) {
        // An invalid crop stops VR: the launcher already rendered the game smaller, so an uncropped view would stretch.
        if(!ReadFovCrop(state.fovWidth,state.fovHeight)) { Stop(state,"field-of-view-setting"); return false; }
        if(auto log=logger.load()) log("XR field of view width=%u%% height=%u%%",state.fovWidth,state.fovHeight);
        ReadUpscale(state);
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
    if(researchthreads::Requested()) researchthreads::MarkPresent();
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
    if(log && state.stereo && !state.oneFrame) {
        // Each pair from one game step (eye_step.h): the game's steps, and what the main view's frames turned out to be.
        const auto steps=eyetime::Take();
        const auto frames=cockpit::TakeStepFrames();
        log("XR eye steps game whole=%u held=%u plain=%u frames whole=%u held=%u unknown=%u refused=%u camera whole=%u held=%u differed=%u moved_mm whole=%.2f held=%.3f",
            steps.whole,steps.held,steps.plain,frames.whole,frames.held,frames.unknown,frames.mismatches,frames.wholeSeen,frames.heldSeen,frames.differed,
            double(frames.wholeMoved)*1000.0,double(frames.heldMoved)*1000.0);
    }
    if(log && state.taaOwn) {
        // Research (F12020VR_RESEARCH_TAA_EYES=own): history swaps, and which texture each eye's frames wrote (the first one
        // seen is "a").
        const auto cameras=cockpit::TakeOwnPrevious();
        log("XR TAA eyes own swaps=%llu missing=%llu failed=%llu left_wrote a=%u b=%u right_wrote a=%u b=%u previous_camera set=%u kept=%u unreadable=%u parity_held=%u",
            static_cast<unsigned long long>(state.taaSwaps),static_cast<unsigned long long>(state.taaMissing),static_cast<unsigned long long>(state.taaFailed),
            state.taaWrittenBy[0][0],state.taaWrittenBy[0][1],state.taaWrittenBy[1][0],state.taaWrittenBy[1][1],cameras.set,cameras.kept,cameras.unreadable,cameras.parityHeld);
        state.taaSwaps=state.taaMissing=state.taaFailed=0; std::memset(state.taaWrittenBy,0,sizeof(state.taaWrittenBy));
    }
    if(log && state.oneFrame) {
        auto& r=state.replay;
        const auto tracked=sceneconstants::TakeCounts();
        log("XR replay count=%u failures=%u wait_ms avg=%.2f max=%.2f lists avg=%.1f of %.1f compute=%.1f fences=%.1f g_scene copies per_replay=%.1f skipped=%u patched=%u refused=%u unreadable=%u "
            "tracking roots=%u/%u views=%u mapped=%u resolved=%u/%u root_cbv roots=%u binds=%u unresolved no_heap=%u no_view=%u small_view=%u (size %u)",r.count,r.failures,r.count ? r.waitSum/r.count : 0.0,r.waitMax,r.count ? double(r.replayed)/r.count : 0.0,
            r.count ? double(r.recorded)/r.count : 0.0,r.count ? double(r.compute)/r.count : 0.0,r.count ? double(r.fences)/r.count : 0.0,r.count ? double(r.scenes)/r.count : 0.0,r.skipped,r.patched,r.refused,r.unreadable,
            tracked.sceneRoots,tracked.roots,tracked.views,tracked.mapped,tracked.resolved,tracked.binds,tracked.cbvRoots,tracked.cbvBinds,
            tracked.noHeap,tracked.noView,tracked.smallView,tracked.smallSize);
        r.count=r.failures=r.recorded=r.replayed=r.scenes=r.patched=r.refused=r.unreadable=r.skipped=r.compute=r.fences=0; r.waitSum=r.waitMax=0;
    }
    if(log && researchthreads::Requested()) researchthreads::Log(log,window);
    ++t.lines;
    t.windowStart=end; t.frameSum=t.frameMax=t.headsetWait=t.headsetWaitMax=t.ourMs=t.ourMax=0; t.frames=t.waits=0;
    t.pairsAtStart=state.pairs; t.screenAtStart=state.xr.ScreenSubmitted();
}

void TimingWait(ScreenState& state,const LARGE_INTEGER& start) noexcept {
    // The summary's frame is a stereo pair: with frame generation a pair spans two headset frames, so its target is half
    // the headset's rate (both headset frames' waits add to the pair's blocked time).
    frametiming12::Wait(start.QuadPart,state.xr.DisplayPeriod()*(state.gen.requested ? 2 : 1));
    if(!state.diagnostics || !state.timing.frequency.QuadPart) return;
    LARGE_INTEGER end{}; QueryPerformanceCounter(&end);
    const double waited=Milliseconds(state,start,end);
    state.timing.headsetWait+=waited; state.timing.headsetWaitMax=std::max(state.timing.headsetWaitMax,waited); ++state.timing.waits;
}

// Research (F12020VR_RESEARCH_CAPTURE_AT="20,35.5,60"): captures at seconds since the screen started too, whatever the
// headset shows then (the next frame after each mark), for scripted menu runs (F12020VR_RESEARCH_PAD).
struct TimedCaptures {
    std::vector<double> marks;
    size_t next{};
    ULONGLONG start{};
    bool loaded{};
};
TimedCaptures& Timed() { static auto* timed=new TimedCaptures; return *timed; }
bool TimedCaptureDue() noexcept {
    try {
        auto& timed=Timed();
        if(!timed.loaded) {
            timed.loaded=true; timed.start=GetTickCount64();
            wchar_t text[1024]{};
            const DWORD length=GetEnvironmentVariableW(L"F12020VR_RESEARCH_CAPTURE_AT",text,1024);
            if(length && length<1024) {
                const std::wstring all(text,length);
                size_t position=0;
                while(position<all.size()) {
                    const auto end=all.find_first_of(L" ,",position);
                    const auto item=all.substr(position,end==std::wstring::npos ? std::wstring::npos : end-position);
                    position=end==std::wstring::npos ? all.size() : end+1;
                    if(!item.empty()) timed.marks.push_back(_wtof(item.c_str()));
                }
                std::sort(timed.marks.begin(),timed.marks.end());
            }
        }
        if(timed.next>=timed.marks.size() || double(GetTickCount64()-timed.start)/1000.0<timed.marks[timed.next]) return false;
        ++timed.next;
        return true;
    } catch(...) { return false; }
}
bool CaptureDue(const ScreenState& state,uint64_t frame) noexcept {
    if(!state.captureRequested || state.folder.empty()) return false;
    if(TimedCaptureDue()) return state.captures<MaxCaptures+24;
    return state.captures<MaxCaptures && (frame==300 || frame%1500==0);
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

// The eye's pose for the game's camera: tracked, relative to the recentered reference, plus the seat offset (metres:
// x right, y up, z back, in the reference's axes, which the recenter lines up with the car).
XrPosef EyePose(const ScreenState& state,const XrPosef& tracked) {
    auto pose=state.xr.RelativePose(tracked);
    const auto& seat=state.menu.CurrentSeat();
    pose.position.x+=float(seat.right)/1000.f; pose.position.y+=float(seat.up)/1000.f; pose.position.z-=float(seat.forward)/1000.f;
    return pose;
}
XrPosef EyePose(const ScreenState& state,unsigned eye) { return EyePose(state,state.renderViews[eye].pose); }

// One-frame stereo, as the game submits a frame (before the GPU runs it): the left eye's g_scene get the right eye's
// last view as their previous view, since the history buffers they read (SSAO, reflections, fog, the depth the
// occlusion culling reprojects) were drawn by the right eye's replay. The game itself would name the left eye's.
struct SubmitShared {
    std::mutex mutex;
    bool active{},haveRight{};
    XrFovf leftFov{};
    std::array<uint8_t,stereoscene::SceneViewBytes> lastRight{};
};
SubmitShared& Submitted() { static auto* shared=new SubmitShared; return *shared; }
// It also tells the replay engine which g_scene carry the main view (their projection holds the left field of view):
// those get the GPU copies the right eye's constants go to.
void PatchLeftEye(void*,const D3D12_GPU_VIRTUAL_ADDRESS* scenes,unsigned count,bool* main) noexcept {
    try {
        auto& shared=Submitted();
        std::lock_guard lock(shared.mutex);
        if(!shared.active) return;
        const auto t=stereoscene::FromFov(shared.leftFov);
        for(unsigned i=0;i<count;++i) {
            stereoscene::Matrix projection{};
            if(!sceneconstants::Read(scenes[i]+stereoscene::Projection,projection.data(),sizeof(projection))) continue;
            auto expected=projection; stereoscene::SetFovTerms(expected,t);
            if(stereoscene::MatrixError(projection,expected)>1e-3f) continue; // another camera
            main[i]=true;
            if(shared.haveRight) sceneconstants::Write(scenes[i]+stereoscene::PreviousOffset,shared.lastRight.data(),shared.lastRight.size());
        }
    } catch(...) { }
}

// Research (F12020VR_RESEARCH_TAA_EYES, lab only; each-eye.md, "TAA in 3D"): what TAA's history mismatch comes from.
// 1 mono: both eyes render the left eye's camera (no parallax between frames); 2 symmetric: each eye's field of view
// centred on its axis, the wider side mirrored (the projections of both frames agree). For both the headset shows the
// wrong picture; only the captures count. 3 matched: both eyes render and submit the union of their horizontal
// extents (XrRuntime::MatchHorizontalFov), so the projections agree and the headset picture stays right
// (foveated-rendering.md: TAA and DLSS in 3D).
int ResearchTaaEyes() {
    static const int mode=[] {
        wchar_t value[16]{};
        const DWORD length=GetEnvironmentVariableW(L"F12020VR_RESEARCH_TAA_EYES",value,16);
        if(length && length<16) {
            if(!wcscmp(value,L"mono")) return 1;
            if(!wcscmp(value,L"symmetric")) return 2;
            if(!wcscmp(value,L"matched")) return 3;
            if(!wcscmp(value,L"own")) return 4;
        }
        return 0;
    }();
    return mode;
}

void PublishEye(ScreenState& state,unsigned eye) {
    const auto& views=state.renderViews;
    cockpit::EyeRequest request;
    request.id=++state.nextId; request.eye=eye;
    request.pose=EyePose(state,eye); request.fov=views[eye].fov;
    const int taaEyes=ResearchTaaEyes();
    if(taaEyes==1) { request.pose=EyePose(state,0); request.fov=views[0].fov; }
    else if(taaEyes==2) {
        const float h=std::max(-request.fov.angleLeft,request.fov.angleRight),v=std::max(request.fov.angleUp,-request.fov.angleDown);
        request.fov={-h,h,v,-v};
    }
    static bool taaEyesLogged{};
    if(taaEyes && !taaEyesLogged) {
        taaEyesLogged=true;
        if(auto log=logger.load()) log("XR research TAA eyes=%s",taaEyes==1 ? "mono" : taaEyes==2 ? "symmetric" : taaEyes==3 ? "matched" : "own");
    }
    if(state.oneFrame && eye==0) {
        auto& shared=Submitted();
        std::lock_guard lock(shared.mutex);
        shared.leftFov=views[0].fov;
        if(!shared.active) {
            shared.active=true;
            wchar_t value[8]{};
            const bool off=GetEnvironmentVariableW(L"F12020VR_RESEARCH_ONE_FRAME_LEFT_PREV",value,8)==1 && value[0]==L'0';
            if(!off) hudredirect::SetSubmitPatch(&PatchLeftEye,nullptr);
            if(auto log=logger.load()) log("XR one-frame left previous-view patch=%u",unsigned(!off));
        }
    }
    cockpit::Publish(request);
    state.expectEye=eye; state.expectId=request.id;
    // Both eyes of the pair from one game step (eye_time.h); one-frame stereo has them from one frame already.
    if(!state.oneFrame) eyetime::Hold();
    // Graphics > Performance: one game frame of each pair reuses the other's mirrors and reflections. The skipped eye
    // alternates by pair, so the frames that render them (0, 3, 4, 7, 8, ...) meet every phase of the game's own
    // alternating modes (mirrors every other frame, one cube face or axis per frame); skipping the same eye every pair
    // would freeze a mirror or half the cube faces.
    if(eye==0) state.sharedSkipEye^=1u;
    hudredirect::SetSkipShared(!state.oneFrame && eye==state.sharedSkipEye);
}

// The saved seat offset and HUD placement, for the launcher (seat.txt, hud.txt in its data folder; written whole).
void SaveMenu(ScreenState& state) {
    auto log=logger.load();
    const auto& seat=state.menu.CurrentSeat();
    const auto& hud=state.menu.CurrentHud();
    bool saved=!state.dataFolder.empty();
    const auto write=[&](const wchar_t* name,const std::string& text) {
        const auto target=state.dataFolder/name,temporary=state.dataFolder/(std::wstring(name)+L".tmp");
        {
            std::ofstream output(temporary,std::ios::binary|std::ios::trunc);
            output<<text<<"\n";
            if(!output.good()) return false;
        }
        return MoveFileExW(temporary.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
    };
    try { saved=saved && write(L"seat.txt",seat.Format()) && write(L"hud.txt",hud.Format()) && write(L"wheel.txt",vrmenu::FormatBindings(state.menu.Wheel())); }
    catch(...) { saved=false; }
    if(log) log("XR menu saved=%u seat=%s hud=%s",unsigned(saved),seat.Format().c_str(),hud.Format().c_str());
}

// The menu, once per stereo pair before it is submitted: the keyboard (or the lab's script) drives it, the HUD's
// placement follows it live, saving writes the files, and while it is open its panel shows in front of the view where
// it opened. False: the panel could not be shown (the pair is incomplete).
bool MenuFrame(ScreenState& state) {
    LARGE_INTEGER now{}; QueryPerformanceCounter(&now);
    LARGE_INTEGER frequency{}; QueryPerformanceFrequency(&frequency);
    const double seconds=state.menuLast.QuadPart ? double(now.QuadPart-state.menuLast.QuadPart)/double(frequency.QuadPart) : 0;
    state.menuLast=now; state.menuSeconds+=seconds;
    // Without the window's subclass its keys would reach the game too: no menu then.
    if(!menuinput::Attached()) return true;
    const auto version=state.menu.Version();
    // Wheel presses bind only if the menu was already listening: the press that started listening does not bind.
    const bool listening=state.menu.Listening();
    const auto input=menuinput::Poll(state.window,state.menuSeconds,state.menu.Wheel(),listening);
    state.menu.Update(input.held,seconds);
    if(listening) for(const auto& [device,button]:input.wheelPresses) state.menu.WheelPressed(device,button);
    if(input.pad) state.padHints=true;
    else if(input.keyboard) state.padHints=false;
    if(state.menu.Version()!=version && state.diagnostics)
        if(auto log=logger.load()) {
            const auto& seat=state.menu.CurrentSeat();
            log("XR menu open=%u page=%s seat=%s hud=%s",unsigned(state.menu.IsOpen()),state.menu.CurrentPage()==vrmenu::PageKind::Seat ? "seat" : state.menu.CurrentPage()==vrmenu::PageKind::Hud ? "hud" : "wheel",
                seat.Format().c_str(),state.menu.CurrentHud().Format().c_str());
        }
    menuinput::Withhold(true,state.menu.IsOpen());
    state.hud=state.menu.CurrentHud();
    if(state.menu.TakeSaved()) SaveMenu(state);
    if(!state.menu.IsOpen()) { state.panelPlaced=false; return true; }
    if(!state.panelPlaced) {
        // Level, 60 cm ahead of where the player looks and 15 cm low; it stays there while open.
        try { state.panelPose=math::OffsetPose(math::RecenterPose(math::CenterPose(state.pair->Views()),{{0,0,0,1},{0,0,0}}),{0,-.15f,-.6f}); }
        catch(...) { return false; }
        state.panelPlaced=true;
        if(auto log=logger.load()) log("XR menu opened");
    }
    bool changed{};
    MenuPanelStyle style;
    style.pad=state.padHints;
    for(unsigned i=0;i<vrmenu::BindableCount;++i) {
        const auto& binding=state.menu.Wheel()[i];
        if(!binding.Bound()) continue;
        // "<wheel> button 5" (buttons counted from one, as Windows shows them).
        const auto name=menuinput::WheelName(binding.device);
        const std::string text=(name.empty() ? std::string("Wheel") : name.substr(0,22))+" button "+std::to_string(binding.button+1);
        const int length=MultiByteToWideChar(CP_UTF8,0,text.data(),int(text.size()),nullptr,0);
        std::wstring wide(size_t(std::max(length,0)),L' ');
        if(length>0) MultiByteToWideChar(CP_UTF8,0,text.data(),int(text.size()),wide.data(),length);
        style.wheel[i]=wide;
    }
    const uint8_t* pixels=state.panelImage.Render(state.menu,style,changed);
    // Lab captures: each new picture of the panel (xr-sim cannot capture D3D12 layers).
    if(pixels && changed && state.captureRequested && !state.folder.empty() && state.menuCaptures<MaxCaptures) {
        ++state.menuCaptures;
        const auto image=screenshot::Bmp(MenuPanelImage::Width,MenuPanelImage::Height,pixels,MenuPanelImage::Width*4,false);
        const auto path=std::filesystem::path(state.folder)/(L"headset-menu-"+std::to_wstring(state.menu.Version())+L".bmp");
        std::ofstream output(path,std::ios::binary|std::ios::trunc);
        output.write(reinterpret_cast<const char*>(image.data()),std::streamsize(image.size()));
    }
    auto image=state.pair->AcquireSeatPanel();
    auto* resource=image.Resource12();
    if(!pixels || !resource || !state.copier.Panel(resource,changed ? pixels : nullptr,MenuPanelImage::Width,MenuPanelImage::Height) || !image.Complete()) return false;
    return state.pair->ShowSeatPanel(state.panelPose,.36f,.48f);
}

// Settings > Diagnostics > FPS, GPU + CPU usage: "FPS 89.9/90  GPU 72%  CPU 45%" (amber below 95% of the headset's rate) below the
// view or the HUD's place, after a complete pair. Redrawn once a second; between redraws the last picture is copied into
// each new swapchain image. Lab captures save the first few pictures (xr-sim cannot capture D3D12 layers).
bool PerfFrame(ScreenState& state) {
    const auto now=GetTickCount64();
    const bool redraw=!state.perfDrawn || now-state.perfDrawn>=1000;
    if(redraw) {
        const XrDuration period=state.xr.DisplayPeriod();
        const double fps=state.perfRate.Fps(),displayHz=period>0 ? 1e9/double(period) : 0.,gpu=frametiming12::GpuPercent(),cpu=frametiming12::CpuPercent();
        const auto pixels=PerformanceStrip::Pixels(fps,displayHz,gpu,cpu,state.gen.requested ? 2u : 1u);
        state.perfPixels.resize(pixels.size()*4);
        for(size_t i=0;i<pixels.size();++i) {
            const uint32_t rgba=pixels[i]; auto* bgra=state.perfPixels.data()+i*4;
            bgra[0]=uint8_t(rgba>>16); bgra[1]=uint8_t(rgba>>8); bgra[2]=uint8_t(rgba); bgra[3]=uint8_t(rgba>>24);
        }
        state.perfDrawn=now;
        if(auto log=logger.load(); log && (state.perfDraws<3 || state.perfDraws%60==0))
            log("XR FPS / GPU / CPU strip fps=%.1f display_hz=%.1f gpu=%.0f%% cpu=%.0f%% (busiest_thread=%.0f%% all=%.0f%%) follow=%u",fps,displayHz,gpu,cpu,
                frametiming12::CpuThreadPercent(),frametiming12::CpuTotalPercent(),unsigned(state.perfFollow));
        ++state.perfDraws;
        if(state.captureRequested && !state.folder.empty() && state.perfCaptures<3) {
            const auto image=screenshot::Bmp(PerformanceStrip::Width,PerformanceStrip::Height,state.perfPixels.data(),PerformanceStrip::Width*4,false);
            const auto path=std::filesystem::path(state.folder)/(L"headset-fps-"+std::to_wstring(++state.perfCaptures)+L".bmp");
            std::ofstream output(path,std::ios::binary|std::ios::trunc);
            output.write(reinterpret_cast<const char*>(image.data()),std::streamsize(image.size()));
        }
    }
    auto image=state.pair->AcquirePerfPanel();
    auto* resource=image.Resource12();
    if(!resource || !state.copier.Panel(resource,redraw ? state.perfPixels.data() : nullptr,PerformanceStrip::Width,PerformanceStrip::Height,D3D12QueueCopy::PerfPanel) ||
       !image.Complete()) return false;
    return state.pair->ShowPerfPanel(state.perfFollow);
}

// One-frame stereo, between the GPU wait and the replay: every g_scene the replayed lists bind that carries this frame's
// left eye (its projection holds the left field of view) gets the right eye's view (stereo_scene.h) and, as its previous
// view, the right eye's of the last frame. Other cameras' g_scene (shadows, mirrors, the reflection cube) stay.
bool PatchRightEye(void* context,const D3D12_GPU_VIRTUAL_ADDRESS* scenes,unsigned count,uint8_t* const* targets) noexcept {
    try {
        auto& state=*static_cast<ScreenState*>(context);
        auto& r=state.replay;
        if(!state.pair) return false;
        const auto& views=state.pair->Views();
        const XrPosef leftPose=EyePose(state,0),rightPose=EyePose(state,1);
        std::array<uint8_t,2*stereoscene::SceneViewBytes> data{},right{};
        bool built{};
        static_assert(sizeof(data)==hudredirect::ReplayBytes);
        for(unsigned i=0;i<count;++i) {
            // Every one is a main-view g_scene with a GPU copy: its target is copied over that, so it is always written.
            if(!sceneconstants::Read(scenes[i],data.data(),data.size())) { ++r.unreadable; return false; }
            const bool accepted=stereoscene::Build(data.data(),leftPose,rightPose,views[0].fov,views[1].fov,right.data());
            // Research: every g_scene of the first replays (camera, projection terms, near/far) and the first accepted
            // one's bytes, to see which carry the main view.
            if(r.described<48) {
                ++r.described;
                const auto p=stereoscene::Load(data.data(),stereoscene::Projection);
                if(auto log=logger.load())
                    log("XR replay g_scene %u/%u address=%llx accepted=%u camera=(%.3f,%.3f,%.3f) projection m00=%.5f m11=%.5f m20=%.5f m21=%.5f m22=%.6g m32=%.6g m23=%.3g near_far=(%.4g,%.6g)",
                        i,count,static_cast<unsigned long long>(scenes[i]),unsigned(accepted),double(stereoscene::LoadFloat(data.data(),stereoscene::CameraPosition)),
                        double(stereoscene::LoadFloat(data.data(),stereoscene::CameraPosition+4)),double(stereoscene::LoadFloat(data.data(),stereoscene::CameraPosition+8)),
                        double(p[0]),double(p[5]),double(p[8]),double(p[9]),double(p[10]),double(p[14]),double(p[11]),
                        double(stereoscene::LoadFloat(data.data(),896)),double(stereoscene::LoadFloat(data.data(),900)));
                if(accepted && !r.dumped && !state.folder.empty()) {
                    std::array<uint8_t,stereoscene::GSceneBytes> whole{};
                    if(sceneconstants::Read(scenes[i],whole.data(),whole.size())) {
                        std::ofstream dump(std::filesystem::path(state.folder)/L"g_scene-left.bin",std::ios::binary|std::ios::trunc);
                        dump.write(reinterpret_cast<const char*>(whole.data()),std::streamsize(whole.size()));
                        r.dumped=true;
                    }
                }
            }
            if(!accepted) { ++r.refused; std::memcpy(targets[i],data.data(),data.size()); continue; } // keeps the left eye's
            if(r.validations==0 || (r.validations<3) || r.count%600==0) {
                const auto check=stereoscene::Validate(data.data(),views[0].fov);
                if(auto log=logger.load(); log && r.validations<40)
                    log("XR replay g_scene check projection=%.2g view_projection=%.2g inverses=%.2g frustum_vs=%.2g frustum_ws=%.2g fp16_mismatches=%u",
                        double(check.projectionFov),double(check.viewProjection),double(check.inverses),double(check.frustumVS),double(check.frustumWS),check.fp16Mismatches);
                ++r.validations;
            }
            // The previous view is the camera that drew the history buffers the replay reads (SSAO, reflections, fog):
            // the left eye of this frame, which ran just before.
            std::memcpy(right.data()+stereoscene::PreviousOffset,data.data(),stereoscene::SceneViewBytes);
            std::memcpy(targets[i],right.data(),right.size());
            ++r.patched; built=true;
        }
        if(built) {
            std::memcpy(r.previousRight.data(),right.data(),stereoscene::SceneViewBytes); r.havePrevious=true;
            auto& shared=Submitted();
            std::lock_guard lock(shared.mutex);
            std::memcpy(shared.lastRight.data(),right.data(),stereoscene::SceneViewBytes); shared.haveRight=true;
        }
        return true;
    } catch(...) { return false; }
}

// One-frame stereo: the left eye's image is in its XR image; the frame's view lists run again for the right eye (the
// right eye's camera constants come with the replay patch), then the back buffer goes into the right eye's image and
// the saved left frame back into the back buffer for the monitor.
bool ReplayRightEye(ScreenState& state,ID3D12Resource* back,UINT width,UINT height) {
    hudredirect::ReplayStats stats;
    const D3D12_CPU_DESCRIPTOR_HANDLE hud=state.hudRedirected && state.hudTarget.texture ? state.hudTarget.view : D3D12_CPU_DESCRIPTOR_HANDLE{};
    const bool replayed=hudredirect::ReplayRight(hud,&PatchRightEye,&state,stats);
    auto& r=state.replay;
    if(!replayed) { ++r.failures; ++r.consecutiveFailures; return false; }
    ++r.count; r.consecutiveFailures=0; r.recorded+=stats.recorded; r.replayed+=stats.replayed; r.scenes+=stats.scenes; r.skipped+=stats.skipped; r.compute+=stats.computeReplayed; r.fences+=stats.fences;
    r.waitSum+=stats.waitMs; r.waitMax=std::max(r.waitMax,stats.waitMs);
    auto image=state.pair->AcquireEye(1);
    auto* resource=image.Resource12();
    auto* readback=state.pairCapture ? &state.captureRight : nullptr;
    return resource && EyeWidth(state,width)==image.Width() && EyeHeight(state,height)==image.Height() &&
           state.copier.Copy(back,resource,width,height,readback,state.mirror.Get(),state.mirror ? MirrorCopy::Restore : MirrorCopy::None,Upscale(state)) &&
           image.Complete();
}

// The video walls show the frame before (last_frame.h): the right eye's frame of the pair before for the left eye, and
// the left eye's frame of this pair for the right eye. So after each right eye's frame the game's last-frame texture is
// kept (keep), and after the left eye's frame it is put back: the right eye's frame then draws its walls with the
// picture the left eye's had. The game's own copy in the middle of each frame stays, so what refracts reads its own
// frame as before. A failure only leaves the walls as the game draws them.
void WallPicture(ScreenState& state,bool keep) {
    if(!state.walls) return;
    ComPtr<ID3D12Resource> texture;
    D3D12_RESOURCE_STATES textureState{};
    if(!lastframe::Current(texture,textureState)) { state.wallKept=false; return; }
    if(!keep) {
        if(state.wallKept && texture.Get()==state.wallSource && !state.copier.Whole(texture.Get(),textureState,state.wallPicture.Get(),D3D12_RESOURCE_STATE_COMMON))
            state.wallKept=false;
        return;
    }
    if(!state.wallPicture || texture.Get()!=state.wallSource) {
        state.wallKept=false; state.wallPicture.Reset(); state.wallSource=texture.Get();
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        auto desc=texture->GetDesc(); desc.Flags=D3D12_RESOURCE_FLAG_NONE;
        const bool created=SUCCEEDED(state.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&state.wallPicture)));
        if(auto log=logger.load(); log && state.wallReports++<8)
            log("XR video walls: one picture for both eyes of a pair, kept=%u %llux%u format=%u state=0x%x",unsigned(created),static_cast<unsigned long long>(desc.Width),desc.Height,
                unsigned(desc.Format),unsigned(textureState));
        if(!created) { state.wallPicture.Reset(); return; }
        state.wallPicture->SetName(L"F12020VR video wall picture");
    }
    state.wallKept=state.copier.Whole(state.wallPicture.Get(),D3D12_RESOURCE_STATE_COMMON,texture.Get(),textureState);
}

// Research (F12020VR_RESEARCH_TAA_EYES=own): each eye its own TAA history. After an eye's frame its TAA output (the
// texture the frame wrote) is kept in that eye's history texture, and the other eye's kept output goes into it: the
// next frame, the other eye's, reads it as its history and writes the other texture. The camera side (each eye's own
// previous camera) is in cockpit_vr.cpp. eye -1: a frame that was not an eye of a pair, so neither history continues.
void TaaHistory(ScreenState& state,int eye) {
    if(!state.taaOwn) return;
    auto log=logger.load();
    if(eye<0 || eye>1) { state.taaKept={}; return; }
    ComPtr<ID3D12Resource> written,other;
    D3D12_RESOURCE_STATES writtenState{},otherState{};
    uint64_t writes{};
    if(!taahistory::Current(written,writtenState,other,otherState,writes)) { state.taaKept={}; ++state.taaMissing; return; }
    // Diagnostics: which texture each eye's frame wrote (the ping-pong should follow the eyes), and whether it wrote at all.
    const bool fresh=writes!=state.taaLastWrites;
    state.taaLastWrites=writes;
    ++state.taaWrittenBy[eye][written.Get()==state.taaSource[1] ? 1 : 0];
    if(!fresh) { state.taaKept={}; ++state.taaMissing; return; } // no TAA this frame
    const auto desc=written->GetDesc();
    for(unsigned i=0;i<2;++i) {
        auto& history=state.taaHistory[i];
        if(history) {
            const auto have=history->GetDesc();
            if(have.Width!=desc.Width || have.Height!=desc.Height || have.Format!=desc.Format) { history.Reset(); state.taaKept[i]=false; }
        }
        if(history) continue;
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        auto copy=desc; copy.Flags=D3D12_RESOURCE_FLAG_NONE;
        if(FAILED(state.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&copy,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&history)))) {
            history.Reset(); state.taaKept={}; ++state.taaFailed; return;
        }
        history->SetName(i ? L"F12020VR TAA history right" : L"F12020VR TAA history left");
    }
    if(written.Get()!=state.taaSource[0] && written.Get()!=state.taaSource[1]) {
        // The textures (re)appeared: name them in the order seen.
        state.taaSource[0]=written.Get(); state.taaSource[1]=other.Get();
        if(log && state.taaReports++<8)
            log("XR TAA eyes own: history %llux%u format=%u, eye %d wrote %p (state 0x%x), other %p (state 0x%x)",static_cast<unsigned long long>(desc.Width),desc.Height,
                unsigned(desc.Format),eye,static_cast<void*>(written.Get()),unsigned(writtenState),static_cast<void*>(other.Get()),unsigned(otherState));
    }
    state.taaKept[eye]=state.copier.Whole(state.taaHistory[eye].Get(),D3D12_RESOURCE_STATE_COMMON,written.Get(),writtenState);
    if(!state.taaKept[eye]) ++state.taaFailed;
    const unsigned next=1u-unsigned(eye);
    // The next frame reads the texture this one did not write, unless the parity flips between them (it then reads this
    // one's): with the parity held, a pair's right frame keeps the left one's.
    const bool same=eye==0 && taahistory::ParityHeld();
    auto* target=same ? other.Get() : written.Get();
    const auto targetState=same ? otherState : writtenState;
    if(state.taaKept[next]) {
        if(state.copier.Whole(target,targetState,state.taaHistory[next].Get(),D3D12_RESOURCE_STATE_COMMON)) ++state.taaSwaps;
        else { ++state.taaFailed; state.taaKept[next]=false; }
    }
}

// After both eye images of a stereo headset frame are complete: the seat menu's panel, the FPS strip and the HUD panel,
// then the frame's submission. The frame (state.pair) is over either way.
enum class Outcome { Submitted, Dropped, Stopped };
Outcome SubmitStereo(ScreenState& state,UINT width,UINT height) {
    auto log=logger.load();
    if(!MenuFrame(state)) { Stop(state,"menu-panel-incomplete"); return Outcome::Stopped; }
    if(state.perfDisplay && !PerfFrame(state)) {
        // The strip is a diagnostic: this headset frame is dropped and 3D goes on without it.
        state.perfDisplay=false; state.pair.reset();
        if(log) log("XR FPS / GPU strip failed: the headset goes on without it");
        return Outcome::Dropped;
    }
    bool submitted{};
    if(state.hudRedirected && state.hudTarget.texture) {
        // This frame's HUD went to the HUD target: onto its own panel, in front of the pair.
        state.hudUsed=true;
        auto overlay=state.pair->AcquireOverlay();
        auto* panel=overlay.Resource12();
        const bool capture=state.pairCapture && state.captureRun<=1 && panel && state.hudCapture.Prepare(state.device.Get(),panel,width,height);
        if(!panel || overlay.Width()!=width || overlay.Height()!=height ||
           !state.copier.Hud(state.hudTarget.texture.Get(),state.hudTarget.view,panel,width,height,capture ? &state.hudCapture : nullptr) || !overlay.Complete()) {
            Stop(state,"hud-panel-incomplete"); return Outcome::Stopped;
        }
        unsigned opaque{};
        if(state.copier.TakeCoverage(opaque)) {
            if(opaque>=4) { ++state.coveredRun; state.clearRun=0; } else if(opaque<=1) { ++state.clearRun; state.coveredRun=0; }
            const bool covered=state.uiCovered ? state.clearRun<6 : state.coveredRun>=3;
            if(covered!=state.uiCovered && log)
                log("XR UI %s (opaque points %u of %u)",covered ? "covers the view: the HUD panel comes in front of you" : "no longer covers the view: the HUD panel goes back to its place",
                    opaque,D3D12QueueCopy::ProbePoints);
            state.uiCovered=covered;
        }
        if(state.uiCovered) {
            const auto& placement=state.settings.placement;
            submitted=state.pair->SubmitOverlay(float(width)/float(height),placement.distance,placement.width,true,0.f,0.f);
        } else {
            submitted=state.pair->SubmitOverlay(float(width)/float(height),state.hud.distance,state.hud.Width(),state.hud.follow,state.hud.RightMetres(),state.hud.UpMetres());
        }
        if(capture && submitted) SaveCapture(state,state.hudCapture,L"hud",state.pairs+1);
    } else {
        submitted=state.pair->Submit();
    }
    state.pair.reset();
    if(!submitted) { Stop(state,"stereo-pair-incomplete"); return Outcome::Stopped; }
    return Outcome::Submitted;
}

// A real stereo pair reached the headset: the counts, the FPS strip's rate and the lab captures taken with its eyes.
void PairSubmitted(ScreenState& state) {
    auto log=logger.load();
    ++state.pairs;
    frametiming12::Submitted(true);
    if(state.perfDisplay) state.perfRate.Frame(GetTickCount64());
    if(log && state.pairs==1)
        log("XR performance summary GPU load from %s",frametiming12::DriverLoad() ? "the NVIDIA driver (NVML) and the Windows counters" : "the Windows counters");
    if(log && (state.pairs<=3 || state.pairs%300==0))
        log("XR stereo pairs=%llu dropped=%llu screen_fallbacks=%llu",static_cast<unsigned long long>(state.pairs),
            static_cast<unsigned long long>(state.dropped),static_cast<unsigned long long>(state.fallbacks));
    if(state.pairCapture && state.captureRun>1) {
        state.pairCapture=false;
        state.runPairs.push_back(state.pairs);
        if(--state.runLeft==0) {
            ++state.captures;
            if(log) log("XR capture run pairs=%llu-%llu dropped_during=%llu",static_cast<unsigned long long>(state.runPairs.front()),
                        static_cast<unsigned long long>(state.runPairs.back()),static_cast<unsigned long long>(state.dropped-state.runDropped));
            for(size_t i=0;i<state.runPairs.size();++i) {
                SaveCapture(state,state.runCaptures[2*i],L"left",state.runPairs[i]);
                SaveCapture(state,state.runCaptures[2*i+1],L"right",state.runPairs[i]);
            }
        }
    } else if(state.pairCapture) {
        ++state.captures; state.pairCapture=false;
        SaveCapture(state,state.capture,L"left",state.pairs); SaveCapture(state,state.captureRight,L"right",state.pairs);
    }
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
            const UINT eyeWidth=EyeWidth(state,width),eyeHeight=EyeHeight(state,height);
            const bool run=state.captureRun>1;
            if(eye==0 && run) {
                if(!state.runLeft && state.captureRequested && !state.folder.empty() && state.captures<MaxCaptures && TimedCaptureDue()) {
                    state.runLeft=state.captureRun; state.runPairs.clear(); state.runDropped=state.dropped;
                    state.runCaptures.resize(2*size_t(state.captureRun));
                }
                const size_t slot=2*state.runPairs.size();
                state.pairCapture=resource && state.runLeft && state.runCaptures[slot].Prepare(state.device.Get(),resource,eyeWidth,eyeHeight) &&
                                  state.runCaptures[slot+1].Prepare(state.device.Get(),resource,eyeWidth,eyeHeight);
            } else if(eye==0) {
                state.pairCapture=resource && CaptureDue(state,state.pairs+1) && state.capture.Prepare(state.device.Get(),resource,eyeWidth,eyeHeight) &&
                                  state.captureRight.Prepare(state.device.Get(),resource,eyeWidth,eyeHeight);
            }
            auto* readback=!state.pairCapture ? nullptr : run ? &state.runCaptures[2*state.runPairs.size()+eye] : eye==0 ? &state.capture : &state.captureRight;
            const auto desc=back->GetDesc();
            if(!state.mirror || state.mirror->GetDesc().Width!=desc.Width || state.mirror->GetDesc().Height!=desc.Height || state.mirror->GetDesc().Format!=desc.Format)
                state.mirror=CreateMirror(state.device.Get(),desc);
            const auto mirrorCopy=!state.mirror ? MirrorCopy::None : eye==0 ? MirrorCopy::Save : MirrorCopy::Restore;
            if(!resource || eyeWidth!=image.Width() || eyeHeight!=image.Height() ||
               !state.copier.Copy(back,resource,width,height,readback,state.mirror.Get(),mirrorCopy,Upscale(state)) || !image.Complete()) {
                Stop(state,"stereo-eye-incomplete"); return true;
            }
            TaaHistory(state,int(eye));
            if(eye==0 && !state.oneFrame) { WallPicture(state,false); PublishEye(state,1); return true; }
            WallPicture(state,true);
            if(eye==0 && !ReplayRightEye(state,back,width,height)) {
                // Never half a pair: this headset frame is dropped and the next one begins.
                state.pair.reset(); ++state.dropped; state.pairCapture=false;
                if(log && state.replay.failures<=8) log("XR one-frame replay failed (pairs=%llu)",static_cast<unsigned long long>(state.pairs));
                if(state.replay.consecutiveFailures>=90) { Stop(state,"replay-failed"); return true; }
                return true;
            }
            const auto outcome=SubmitStereo(state,width,height);
            if(outcome==Outcome::Dropped) { ++state.dropped; state.pairCapture=false; return true; }
            if(outcome==Outcome::Stopped) return true;
            PairSubmitted(state);
        } else {
            // The main view rendered another eye or not at all: never show half a pair.
            state.pair.reset(); cockpit::Withdraw(); ++state.dropped; state.pairCapture=false; state.wallKept=false; TaaHistory(state,-1);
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
    state.renderViews=state.pair->Views();
    PublishEye(state,0);
    // This Present's image was rendered before the pair began, without an eye: the headset keeps its last frame.
    return true;
}

// The eye's G-buffer depth (eyedepth) into its slot, as the game left it at this Present. Missing depth only leaves the
// generator without it for this eye.
void HoldDepth(ScreenState& state,ScreenState::Generation::Slot& slot,unsigned eye) {
    auto& gen=state.gen;
    slot.haveDepth[eye]=false;
    ComPtr<ID3D12Resource> depth;
    D3D12_RESOURCE_STATES depthState{};
    uint64_t sequence{};
    if(!eyedepth::Current(depth,depthState,&sequence)) { ++gen.depthMissing; return; }
    // The game's frame copied its depth (eyedepth's in-stream copy), or it is last frame's: the generator goes without.
    if(sequence && sequence==gen.depthSequence) {
        if(auto log=logger.load(); log && gen.reports++<8) log("XR frame generation: no new depth copy this frame (%llu)",static_cast<unsigned long long>(sequence));
        ++gen.depthMissing; return;
    }
    gen.depthSequence=sequence;
    auto desc=depth->GetDesc();
    const auto storage=DepthStorage(desc.Format);
    if(storage==DXGI_FORMAT_UNKNOWN) {
        if(auto log=logger.load(); log && gen.reports++<8) log("XR frame generation: depth format %u not supported",unsigned(desc.Format));
        ++gen.depthMissing; return;
    }
    auto& texture=slot.depth[eye];
    if(texture) {
        const auto have=texture->GetDesc();
        if(have.Width!=desc.Width || have.Height!=desc.Height || have.Format!=storage) texture.Reset();
    }
    if(!texture) {
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC hold{};
        hold.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; hold.Width=desc.Width; hold.Height=desc.Height; hold.DepthOrArraySize=1; hold.MipLevels=1;
        hold.Format=storage; hold.SampleDesc.Count=1; hold.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
        if(FAILED(state.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&hold,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,nullptr,IID_PPV_ARGS(&texture)))) {
            if(auto log=logger.load(); log && gen.reports++<8) log("XR frame generation: no texture for a held depth (%llux%u format=%u)",
                                                                    static_cast<unsigned long long>(desc.Width),desc.Height,unsigned(storage));
            ++gen.depthMissing; return;
        }
        texture->SetName(eye ? L"F12020VR held right depth" : L"F12020VR held left depth");
        if(auto log=logger.load(); log && gen.reports++<8)
            log("XR frame generation: holding the G-buffer depth %llux%u format=%u (state 0x%x)",static_cast<unsigned long long>(desc.Width),desc.Height,
                unsigned(desc.Format),unsigned(depthState));
    }
    if(!state.copier.DepthPlane(texture.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,depth.Get(),depthState)) { ++gen.depthMissing; return; }
    slot.haveDepth[eye]=true;
    // Lab: the left eye's depth with each capture, saved with the pair (SaveDepthCapture).
    if(eye==0) gen.depthCaptured=state.pairCapture && gen.depthCapture.PrepareWhole(state.device.Get(),texture.Get()) &&
                                 state.copier.ReadSubresource(texture.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,gen.depthCapture);
}

// Lab: the held left depth as a grey picture, near white to far black on a log scale of the distance, from the camera's
// near and far planes (reversed Z: depth 1 at near, 0 at far). The plane is 32 bits a texel: a float, or 24-bit UNORM in
// the low bits (D24S8, the game's G-buffer depth).
void SaveDepthCapture(ScreenState& state,const ScreenState::Generation::Slot& slot,uint64_t frame) {
    auto& gen=state.gen;
    if(!gen.depthCaptured) return;
    gen.depthCaptured=false;
    auto log=logger.load();
    if(!slot.depth[0]) return;
    const bool unorm24=DepthStorage(slot.depth[0]->GetDesc().Format)==DXGI_FORMAT_R24G8_TYPELESS;
    const uint8_t* data=state.copier.WaitIdle() ? gen.depthCapture.Map() : nullptr;
    if(!data) { if(log) log("XR depth capture unavailable"); return; }
    const float n=slot.haveCamera[0] ? slot.cameras[0].nearPlane : .1f,f=slot.haveCamera[0] ? slot.cameras[0].farPlane : 15000.f;
    const UINT w=gen.depthCapture.width,h=gen.depthCapture.height,pitch=gen.depthCapture.footprint.Footprint.RowPitch;
    std::vector<uint8_t> grey(size_t(w)*h*4);
    double minD=1e30,maxD=0,minRaw=1e30,maxRaw=-1e30; unsigned sky{};
    for(UINT y=0;y<h;++y) for(UINT x=0;x<w;++x) {
        float d{};
        if(unorm24) { uint32_t texel{}; std::memcpy(&texel,data+size_t(y)*pitch+size_t(x)*4,4); d=float(double(texel&0xffffffu)/16777215.0); }
        else std::memcpy(&d,data+size_t(y)*pitch+size_t(x)*4,4);
        const double distance=d>0.f ? double(n)*f/(double(d)*(f-n)+n) : double(f);
        if(d<=0.f) ++sky;
        minRaw=std::min(minRaw,double(d)); maxRaw=std::max(maxRaw,double(d));
        minD=std::min(minD,distance); maxD=std::max(maxD,distance);
        const double t=std::clamp(std::log(std::max(distance,double(n))/n)/std::log(double(f)/n),0.0,1.0);
        const uint8_t v=uint8_t(255.0*(1.0-t));
        auto* p=grey.data()+(size_t(y)*w+x)*4; p[0]=p[1]=p[2]=v; p[3]=255;
    }
    gen.depthCapture.Unmap();
    const auto image=screenshot::Bmp(w,h,grey.data(),w*4,false);
    const auto path=std::filesystem::path(state.folder)/(L"headset-depth-left-"+std::to_wstring(frame)+L".bmp");
    std::ofstream output(path,std::ios::binary|std::ios::trunc);
    output.write(reinterpret_cast<const char*>(image.data()),std::streamsize(image.size()));
    if(log) log("XR depth capture frame=%llu %ux%u%s near=%.3f far=%.0f depth min=%.7f max=%.7f distance min=%.3f max=%.1f sky=%u camera=%u",
                static_cast<unsigned long long>(frame),w,h,unorm24 ? " unorm24" : "",double(n),double(f),minRaw,maxRaw,minD,maxD,sky,unsigned(slot.haveCamera[0]));
}

// Frame generation (docs/research/frame-generation.md). The eye just rendered goes into the pair's slot, through FSR when
// it upscales, as it would go into its eye image; the slot's textures follow the eye images' description.
bool HoldEye(ScreenState& state,ID3D12Resource* back,UINT width,UINT height,unsigned eye) {
    auto& gen=state.gen;
    auto& slot=gen.slots[gen.slot];
    D3D12_RESOURCE_DESC desc{};
    if(!state.xr.EyeImageDesc(desc) || desc.Width!=EyeWidth(state,width) || desc.Height!=EyeHeight(state,height)) return false;
    // Typeless, so the generator reads it through a UNORM view whatever the eye images' (sRGB) format.
    const unsigned family=FormatFamily(desc.Format);
    if(!family) return false;
    desc.Format=family==1 ? DXGI_FORMAT_R8G8B8A8_TYPELESS : DXGI_FORMAT_B8G8R8A8_TYPELESS;
    slot.renderWidth=width; slot.renderHeight=height;
    auto& texture=slot.eyes[eye];
    if(texture) {
        const auto have=texture->GetDesc();
        if(have.Width!=desc.Width || have.Height!=desc.Height || have.Format!=desc.Format) texture.Reset();
    }
    if(!texture) {
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        desc.Alignment=0;
        if(FAILED(state.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&texture)))) {
            if(auto log=logger.load(); log && gen.reports++<8) log("XR frame generation: no texture for a held eye (%llux%u format=%u)",
                                                                    static_cast<unsigned long long>(desc.Width),desc.Height,unsigned(desc.Format));
            return false;
        }
        texture->SetName(eye ? L"F12020VR held right eye" : L"F12020VR held left eye");
    }
    if(eye==0) state.pairCapture=CaptureDue(state,state.pairs+1) && state.capture.Prepare(state.device.Get(),texture.Get(),UINT(desc.Width),desc.Height) &&
                                 state.captureRight.Prepare(state.device.Get(),texture.Get(),UINT(desc.Width),desc.Height);
    auto* readback=!state.pairCapture ? nullptr : eye==0 ? &state.capture : &state.captureRight;
    const auto backDesc=back->GetDesc();
    if(!state.mirror || state.mirror->GetDesc().Width!=backDesc.Width || state.mirror->GetDesc().Height!=backDesc.Height || state.mirror->GetDesc().Format!=backDesc.Format)
        state.mirror=CreateMirror(state.device.Get(),backDesc);
    const auto mirrorCopy=!state.mirror ? MirrorCopy::None : eye==0 ? MirrorCopy::Save : MirrorCopy::Restore;
    if(!state.copier.Copy(back,texture.Get(),width,height,readback,state.mirror.Get(),mirrorCopy,Upscale(state))) return false;
    HoldDepth(state,slot,eye);
    slot.haveCamera[eye]=cockpit::CameraFor(state.expectId,slot.cameras[eye]);
    if(!slot.haveCamera[eye]) ++gen.cameraMissing;
    return true;
}

// A stereo headset frame (state.pair, just begun) showing a slot's eyes with the views they have.
Outcome SubmitSlot(ScreenState& state,const ScreenState::Generation::Slot& slot,UINT width,UINT height) {
    for(unsigned eye=0;eye<2;++eye) {
        auto image=state.pair->AcquireEye(eye);
        auto* resource=image.Resource12();
        if(!resource || !slot.eyes[eye] ||
           !state.copier.Whole(resource,D3D12_RESOURCE_STATE_RENDER_TARGET,slot.eyes[eye].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET) || !image.Complete()) {
            Stop(state,"stereo-eye-incomplete"); return Outcome::Stopped;
        }
    }
    if(!state.pair->SetLayerViews(slot.views)) { Stop(state,"stereo-views-invalid"); return Outcome::Stopped; }
    return SubmitStereo(state,width,height);
}

// Begins a headset frame for frame generation, counted as the game's wait for the headset.
Outcome BeginGenerationFrame(ScreenState& state) {
    LARGE_INTEGER waitStart{}; QueryPerformanceCounter(&waitStart);
    auto frame=state.xr.BeginFrame(++state.sequence);
    TimingWait(state,waitStart);
    if(!frame) {
        if(state.xr.Exiting()) { Stop(state,"runtime-unavailable"); return Outcome::Stopped; }
        return Outcome::Dropped;
    }
    state.pair.emplace(std::move(frame));
    return Outcome::Submitted;
}

// Whether a slot has what the reprojection needs for both eyes.
bool Reprojectable(const ScreenState::Generation::Slot& slot) {
    return slot.complete && slot.eyes[0] && slot.eyes[1] && slot.haveDepth[0] && slot.haveDepth[1] && slot.haveCamera[0] && slot.haveCamera[1];
}

// Records the generated frame's eyes (state.pair, just begun: its own views, for its display time) from the last pair
// (b) and the pair before (a, or null) into the reprojection's outputs. framemotion.h has the conventions.
bool Reproject(ScreenState& state,const ScreenState::Generation::Slot& b,const ScreenState::Generation::Slot* a) {
    auto& gen=state.gen;
    auto& reprojection=gen.reprojection;
    const auto desc=b.eyes[0]->GetDesc();
    if(!reprojection.Ready() || reprojection.Width()!=desc.Width || reprojection.Height()!=desc.Height) {
        if(!state.copier.WaitIdle()) return false; // the GPU may still read the last outputs
        if(!reprojection.Initialize(state.device.Get(),desc.Format,UINT(desc.Width),desc.Height)) {
            gen.reproject=false;
            if(auto log=logger.load()) log("XR frame generation: the reprojection could not start (%llux%u format=%u); the frame between pairs repeats the last pair",
                                           static_cast<unsigned long long>(desc.Width),desc.Height,unsigned(desc.Format));
            return false;
        }
        if(auto log=logger.load()) log("XR frame generation: reprojection ready %llux%u",static_cast<unsigned long long>(desc.Width),desc.Height);
    }
    using namespace framemotion;
    const auto& g=state.pair->Views();
    const XrTime gTime=state.xr.DisplayTime();
    // How far the game's camera goes on past b: the share of a's step to b that the display time adds.
    double t=0;
    if(a && b.displayTime>a->displayTime && gTime>b.displayTime) t=std::clamp(double(gTime-b.displayTime)/double(b.displayTime-a->displayTime),0.0,1.5);
    const auto toFloats=[](const M4& m) { FrameReprojection::Matrix out{}; for(unsigned i=0;i<16;++i) out[i]=float(m[i]); return out; };
    std::array<FrameReprojection::Motion,2> motion;
    std::array<FrameReprojection::Eye,2> eyesB,eyesA;
    for(unsigned eye=0;eye<2;++eye) {
        const M4 eB=FromPose(EyePose(state,b.views[eye].pose)),eG=FromPose(EyePose(state,g[eye].pose));
        const M4 wB=FromFloats(b.cameras[eye].world);
        const M4 wG=a ? Extrapolate(FromFloats(a->cameras[eye].world),wB,t) : wB;
        const M4 mB=Multiply(eB,wB),mG=Multiply(eG,wG);
        auto& m=motion[eye];
        m.bToG={toFloats(Multiply(mB,InverseAffine(mG))),toFloats(Multiply(eB,InverseRigid(eG)))};
        m.gToB={toFloats(Multiply(mG,InverseAffine(mB))),toFloats(Multiply(eG,InverseRigid(eB)))};
        if(a) {
            const M4 eA=FromPose(EyePose(state,a->views[eye].pose)),mA=Multiply(eA,FromFloats(a->cameras[eye].world));
            const M4 mAInverse=InverseAffine(mA),eAInverse=InverseRigid(eA);
            m.bToA={toFloats(Multiply(mB,mAInverse)),toFloats(Multiply(eB,eAInverse))};
            m.gToA={toFloats(Multiply(mG,mAInverse)),toFloats(Multiply(eG,eAInverse))};
            eyesA[eye]={a->eyes[eye].Get(),a->depth[eye].Get(),a->views[eye].fov,a->cameras[eye].nearPlane,a->cameras[eye].farPlane,
                        a->renderWidth,a->renderHeight};
        } else {
            m.bToA=m.bToG; m.gToA=m.gToB;
        }
        eyesB[eye]={b.eyes[eye].Get(),b.depth[eye].Get(),b.views[eye].fov,b.cameras[eye].nearPlane,b.cameras[eye].farPlane,b.renderWidth,b.renderHeight};
    }
    return state.copier.Run([&](ID3D12GraphicsCommandList* list) {
        return reprojection.Record(list,0,eyesB[0],eyesA[0],g[0].fov,motion[0]) && reprojection.Record(list,1,eyesB[1],eyesA[1],g[1].fov,motion[1]);
    });
}

// The generated eyes into the frame's images, shown with the frame's own views.
Outcome SubmitGenerated(ScreenState& state,UINT width,UINT height) {
    for(unsigned eye=0;eye<2;++eye) {
        auto image=state.pair->AcquireEye(eye);
        auto* resource=image.Resource12();
        if(!resource || !state.copier.Whole(resource,D3D12_RESOURCE_STATE_RENDER_TARGET,state.gen.reprojection.Output(eye),D3D12_RESOURCE_STATE_UNORDERED_ACCESS) ||
           !image.Complete()) {
            Stop(state,"stereo-eye-incomplete"); return Outcome::Stopped;
        }
    }
    return SubmitStereo(state,width,height);
}

// Lab: the generated left eye and the left eye it came from, with the pair captured next (headset-left-<pair>.bmp).
void SaveGeneratedCapture(ScreenState& state,const ScreenState::Generation::Slot& source) {
    auto& gen=state.gen;
    auto* output=gen.reprojection.Output(0);
    if(!output || !source.eyes[0]) return;
    if(gen.generatedCapture[0].PrepareWhole(state.device.Get(),output) &&
       state.copier.ReadSubresource(output,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,gen.generatedCapture[0]))
        SaveCapture(state,gen.generatedCapture[0],L"generated-left",state.pairs+1);
    if(gen.generatedCapture[1].PrepareWhole(state.device.Get(),source.eyes[0].Get()) &&
       state.copier.ReadSubresource(source.eyes[0].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,gen.generatedCapture[1]))
        SaveCapture(state,gen.generatedCapture[1],L"generated-source-left",state.pairs+1);
}

// The headset frame between two real pairs, at a left eye's Present: the last pair (b) moved to this frame's views and
// display time with its depth (Reproject), the world carried on as the pair before (a) moved to b; or b repeated with
// its own views, which the runtime turns to the head's pose at display. None before a stretch of 3D's first complete
// pair: the headset keeps its last frame.
Outcome GeneratedFrame(ScreenState& state,UINT width,UINT height) {
    auto& gen=state.gen;
    const auto& source=gen.slots[(gen.slot+2)%3];
    const auto& before=gen.slots[(gen.slot+1)%3];
    if(!source.complete) { ++gen.skipped; return Outcome::Dropped; }
    auto outcome=BeginGenerationFrame(state);
    if(outcome!=Outcome::Submitted) { if(outcome==Outcome::Dropped) ++gen.failures; return outcome; }
    const bool haveBefore=Reprojectable(before) && before.pair+1==source.pair;
    const bool reprojected=gen.reproject && Reprojectable(source) && Reproject(state,source,haveBefore ? &before : nullptr);
    outcome=reprojected ? SubmitGenerated(state,width,height) : SubmitSlot(state,source,width,height);
    if(outcome==Outcome::Submitted) { ++gen.generated; if(reprojected) ++gen.reprojected; }
    else if(outcome==Outcome::Dropped) ++gen.failures;
    if(reprojected && outcome==Outcome::Submitted && state.pairCapture) SaveGeneratedCapture(state,source);
    auto log=logger.load();
    if(log && outcome==Outcome::Submitted && (gen.generated<=3 || gen.generated%600==0))
        log("XR frame generation generated=%llu reprojected=%llu skipped=%llu failures=%llu pairs=%llu (%s pair %llu%s) depth_missing=%llu camera_missing=%llu",
            static_cast<unsigned long long>(gen.generated),static_cast<unsigned long long>(gen.reprojected),static_cast<unsigned long long>(gen.skipped),
            static_cast<unsigned long long>(gen.failures),static_cast<unsigned long long>(state.pairs),reprojected ? "reprojected" : "repeated",
            static_cast<unsigned long long>(source.pair),reprojected && haveBefore ? " with the one before" : "",
            static_cast<unsigned long long>(gen.depthMissing),static_cast<unsigned long long>(gen.cameraMissing));
    return outcome;
}

// The real pair at its right eye's Present, with the views it was rendered with. Its slot then becomes the generator's
// newest source and the next pair takes the oldest slot.
Outcome RealFrame(ScreenState& state,UINT width,UINT height) {
    auto& gen=state.gen;
    auto& slot=gen.slots[gen.slot];
    auto outcome=BeginGenerationFrame(state);
    if(outcome!=Outcome::Submitted) return outcome;
    slot.views=state.renderViews;
    slot.displayTime=state.xr.DisplayTime();
    outcome=SubmitSlot(state,slot,width,height);
    if(outcome!=Outcome::Submitted) return outcome;
    slot.complete=true; slot.pair=state.pairs+1;
    if(state.pairCapture) SaveDepthCapture(state,slot,state.pairs+1);
    gen.slot=(gen.slot+1)%3; gen.slots[gen.slot].complete=false;
    return outcome;
}

// One stereo Present with frame generation: one headset frame per game frame, so each game frame has a whole headset
// period. The left eye's Present submits the generated frame, the right eye's the real pair. Each pair's views are
// predicted for the headset frame after next when its left eye is asked for (a generated frame comes between). Returns
// false when this Present is not part of a stereo pair: the caller shows it on the virtual screen.
bool GeneratedStereoPresent(ScreenState& state,ID3D12Resource* back,UINT width,UINT height) {
    uint64_t id{}; unsigned eye{};
    const bool seen=cockpit::TakeSeen() && !videoplayback::Playing();
    const bool rendered=cockpit::TakeUsed(id,eye);
    auto log=logger.load();
    auto& gen=state.gen;
    if(gen.open) {
        if(rendered && id==state.expectId && eye==state.expectEye) {
            if(!HoldEye(state,back,width,height,eye)) { Stop(state,"stereo-eye-incomplete"); return true; }
            TaaHistory(state,int(eye));
            if(eye==0) {
                WallPicture(state,false);
                if(GeneratedFrame(state,width,height)==Outcome::Stopped) return true;
                PublishEye(state,1);
                return true;
            }
            WallPicture(state,true);
            const auto outcome=RealFrame(state,width,height);
            if(outcome==Outcome::Stopped) return true;
            if(outcome==Outcome::Dropped) { ++state.dropped; state.pairCapture=false; }
            else PairSubmitted(state);
        } else {
            // The main view rendered another eye or not at all: never show half a pair, nor generate from an old one.
            gen.open=false; cockpit::Withdraw(); ++state.dropped; state.pairCapture=false; state.wallKept=false; TaaHistory(state,-1);
            for(auto& slot:gen.slots) slot.complete=false;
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
    } else {
        for(auto& slot:gen.slots) slot.complete=false; // a new stretch of 3D never shows the last one's pair
    }
    const XrTime last=state.xr.DisplayTime();
    const XrDuration period=state.xr.DisplayPeriod();
    std::array<XrView,2> views{{{XR_TYPE_VIEW},{XR_TYPE_VIEW}}};
    if(last<=0 || period<=0 || !state.xr.LocateViews(last+2*period,views)) {
        gen.open=false;
        if(state.xr.Exiting()) { Stop(state,"runtime-unavailable"); return true; }
        return false; // Not centred yet: the screen path waits too.
    }
    state.renderViews=views; gen.open=true;
    PublishEye(state,0);
    // This Present's image was rendered before the pair began, without an eye: the headset keeps its last frame.
    return true;
}

// Stop VR (Launcher > Stop VR, or its notification-area icon; DIRT3VR's xr-stop.request): once the file the launcher
// named exists, the headset session ends as on any stop and F1 2020 goes on on the monitor. The file stays until the
// session ends, so the request holds.
constexpr ULONGLONG StopPollMs=250;
bool StopRequested(ScreenState& state) noexcept {
    try {
        if(!state.stopFileRead) { state.stopFileRead=true; state.stopFile=screen::EnvironmentPath(L"F12020VR_XR_STOP_FILE"); }
        if(state.stopFile.empty()) return false;
        const auto now=GetTickCount64();
        if(now<state.stopNext) return false;
        state.stopNext=now+StopPollMs;
        const DWORD attributes=GetFileAttributesW(state.stopFile.c_str());
        return attributes!=INVALID_FILE_ATTRIBUTES && !(attributes&FILE_ATTRIBUTE_DIRECTORY);
    } catch(...) { return false; }
}

struct RenderingScope {
    ScreenState& state;
    explicit RenderingScope(ScreenState& value):state(value) { state.rendering=true; }
    ~RenderingScope() { state.rendering=false; }
};
}

bool Requested() noexcept { return screen::Flag(L"F12020VR_ACTIVE"); }

void BeforePresent(IDXGISwapChain* chain,ID3D12CommandQueue* queue,Logger log) noexcept {
    // One-frame stereo's record: the game's submissions up to here are this frame; ours from here on (copies, the XR
    // runtime's, the replay) never are, and whatever this Present does, the next submissions start the next frame.
    struct FrameScope { FrameScope() { hudredirect::FrameFreeze(); } ~FrameScope() { hudredirect::FrameEnd(); } } frameScope;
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
        if(StopRequested(state)) { Stop(state,"launcher-stop-vr"); return; }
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
        // Graphics > Performance > Recommend for this PC: the 3D session's measured frame rate (performance-summary.json).
        if(state.stereo && !state.timingStarted) {
            state.timingStarted=true;
            HeadsetResolutionRequest request;
            frametiming12::Headset headset{};
            if(ReadResolution(request)) headset={request.width,request.height,request.scale};
            const bool timing=!state.folder.empty() && frametiming12::Start(state.device.Get(),chain,state.folder,headset);
            log("XR performance summary %s headset=%ux%u render_scale=%u",timing ? "on" : "unavailable",headset.width,headset.height,headset.scale);
        }
        if(state.stereo && !state.window) {
            DXGI_SWAP_CHAIN_DESC chainDesc{};
            if(SUCCEEDED(chain->GetDesc(&chainDesc)) && chainDesc.OutputWindow) {
                state.window=chainDesc.OutputWindow;
                const bool attached=menuinput::Attach(state.window);
                if(state.settings.toggleSet) menuinput::WithholdToggle(state.settings.toggleKey.key);
                const auto devices=menuinput::Seen();
                log("XR menu keys attached=%u xinput_hooked=%u gaming_input_hooked=%u (Tab or the left-stick click opens the seat and HUD menu in 3D)",
                    unsigned(attached),unsigned(devices.xinputHooked),unsigned(devices.gamingInputHooked));
                if(devices.padScript) log("XR research pad script taps=%u (F12020VR_RESEARCH_PAD)",devices.padScript);
            }
        }
        // The Toggle VR key, or the launcher's request for a bound controller or wheel button (Controls tab). The button's
        // request is taken every frame, so a press while 3D can't switch is dropped rather than kept for later.
        const bool toggleKey=state.stereo && state.settings.toggleSet && screen::RecenterPressed(state.settings.toggleKey,state.togglePoll);
        const bool toggleButton=screen::ToggleRequested(state.togglePoll);
        if(state.stereo && (toggleKey || toggleButton)) {
            state.forcedScreen=!state.forcedScreen;
            // The game's own camera comes back at once: no eye is asked for and a pair in progress is dropped.
            if(state.forcedScreen) { state.pair.reset(); state.gen.open=false; cockpit::Withdraw(); }
            log("XR toggle %s: the headset shows %s",toggleKey ? ("key="+state.settings.toggleKey.Describe()).c_str() : "button",
                state.forcedScreen ? "the virtual screen until it is pressed again" : "3D when the game drives");
        }
        menuinput::ResearchGameKeys(state.window);
        // Research: whether the game reads the scripted controller (F12020VR_RESEARCH_PAD), every 600 frames.
        if(state.window && ++state.padReports%300==0) {
            const auto devices=menuinput::Seen();
            if(state.diagnostics && devices.wheelScans!=state.wheelScans) {
                state.wheelScans=devices.wheelScans;
                log("XR wheel scan %u took %u ms on its own thread, wheels=%u",devices.wheelScans,devices.wheelScanMs,devices.wheels);
            }
            if(devices.padScript) log("XR research pad calls=%u taps=%u of %u gaming_input_reads=%u",devices.padCalls,devices.padTaps,devices.padScript,devices.gamingInputReads);
            if(devices.gameKeys) log("XR research game keys posted=%u of %u read=%u window=%p readers=%s focus_posted=%u %s",devices.gameKeysPosted,devices.gameKeys,
                                    devices.gameKeysRead,static_cast<void*>(state.window),menuinput::GameKeyReaders().c_str(),menuinput::FocusPosted(),
                                    menuinput::FocusState(state.window).c_str());
        }
        // The recenter key, or the launcher's request for a bound controller or wheel button (Controls tab).
        const bool recenterKey=screen::RecenterPressed(state.settings.recenterKey,state.recenter);
        if(screen::RecenterRequested(state.recenter) || recenterKey) {
            state.xr.RequestRecenter(state.settings.recenterTilt);
            RuntimeLog(((recenterKey ? "XR recenter requested key="+state.settings.recenterKey.Describe() : std::string("XR recenter requested by controller/wheel button"))+
                        (state.settings.recenterTilt ? " tilt=1" : "")).c_str());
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
            const bool stereo=!state.forcedScreen && (state.gen.requested ? GeneratedStereoPresent(state,back.Get(),width,height) : StereoPresent(state,back.Get(),width,height));
            if(stereo!=state.lastStereo && state.switches<64) {
                ++state.switches; state.lastStereo=stereo;
                log("XR headset shows %s (pairs=%llu)",stereo ? "3D" : "the virtual screen",static_cast<unsigned long long>(state.pairs));
            }
            if(!stereo) {
                hudredirect::SetSkipShared(false);
                state.perfRate={}; state.perfDrawn=0; // the strip's next 3D starts a new count
                // 3D stopped: the menu closes as Esc would, and its keys reach the game again.
                state.menu.Dismiss(); state.hud=state.menu.CurrentHud(); state.panelPlaced=false; state.menuLast={};
                menuinput::Withhold(false,false);
            }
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
        frametiming12::Submitted(false);
        const auto submitted=state.xr.ScreenSubmitted();
        if(submitted<=3 || submitted%600==0) log("XR screen submitted=%llu source=%ux%u format=%u",static_cast<unsigned long long>(submitted),width,height,unsigned(desc.Format));
        if(capture) { ++state.captures; SaveCapture(state,state.capture,L"screen",submitted); }
    } catch(...) { Stop(*State(),"present-exception"); }
}
}
