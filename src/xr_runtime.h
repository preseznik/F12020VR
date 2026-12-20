#pragma once
#include <windows.h>
#include <d3d11.h>
#include <d3d12.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
#include <vector>

namespace f12020vr {
// Render-thread-owned. Initialize only after the caller's explicit VR opt-in.
// Runtime selection comes from this process's existing XR_RUNTIME_JSON value.
class XrRuntime {
public:
    using Logger = void (*)(const char*);
    enum class FrameMode { Stereo, Screen };
    class Eye;
    class Frame {
    public:
        Frame(const Frame&) = delete;
        Frame& operator=(const Frame&) = delete;
        Frame(Frame&& other) noexcept;
        Frame& operator=(Frame&&) = delete;
        ~Frame();
        explicit operator bool() const noexcept;
        FrameMode Mode() const noexcept { return mode_; }
        const std::array<XrView,2>& Views() const;
        XrPosef RelativeEyePose(unsigned eye) const;
        Eye AcquireEye(unsigned eye);
        Eye AcquireOverlay();
        // The seat menu's panel (SeatPanelWidth × SeatPanelHeight), after a complete stereo pair.
        // A completed panel needs ShowSeatPanel before Submit / SubmitOverlay, or nothing submits.
        Eye AcquireSeatPanel();
        bool ShowSeatPanel(const XrPosef& pose,float width,float height) noexcept;
        // The FPS / GPU strip (PerfPanelWidth × PerfPanelHeight, opaque), after a complete stereo
        // pair; ShowPerfPanel places it below the view (follow) or below the recentered HUD.
        Eye AcquirePerfPanel();
        bool ShowPerfPanel(bool follow) noexcept;
        // Frame generation (screen_vr12.cpp): the stereo layer carries these views instead of this frame's, the ones its
        // images were rendered or generated with (LocateViews). Until the frame ends.
        bool SetLayerViews(const std::array<XrView,2>& views) noexcept;
        bool Submit() noexcept;
        // follow: the panel stays ahead of the current view instead of the recentered reference; right and up move it
        // sideways and up (metres, in the panel's own frame). Distance 0.15-20 m, width 0.1-2 x distance (the HUD size 10-200 %), height at most
        // 3 × distance. D3D12 panels hold premultiplied colour (the HUD target), D3D11 ones straight colour.
        bool SubmitOverlay(float aspect,float distance=2.f,float width=1.6f,bool follow=false,float right=0.f,float up=0.f) noexcept;
        // A recognized movie/startup screen replaces a COMPLETE stereo pair with the
        // current overlay image. Never a fallback for a failed/partial pair.
        bool SubmitVideo(float aspect,float distance=3.f,float width=3.f) noexcept;
        // Screen mode owns only image zero. Aspect is the original game's
        // width/height; the physical quad restores it after texture scaling.
        // imageWidth/imageHeight: the part of image zero that holds the picture (D3D12 copies the back buffer
        // 1:1 into its top-left corner); 0 shows the whole image.
        bool SubmitScreen(float aspect,float distance=3.f,float width=3.f,uint32_t imageWidth=0,uint32_t imageHeight=0) noexcept;
        void Abort() noexcept;
    private:
        friend class XrRuntime;
        Frame(XrRuntime& owner,uint64_t gameSequence,FrameMode mode) noexcept;
        XrRuntime* owner_{};
        uint64_t generation_{};
        FrameMode mode_;
    };
    class Eye {
    public:
        Eye(const Eye&) = delete;
        Eye& operator=(const Eye&) = delete;
        Eye(Eye&&) = delete;
        Eye& operator=(Eye&&) = delete;
        ~Eye();
        explicit operator bool() const noexcept;
        ID3D11Texture2D* Texture() const noexcept;
        ID3D11RenderTargetView* Target() const noexcept;
        // D3D12 sessions: the acquired image, in D3D12_RESOURCE_STATE_RENDER_TARGET (XR_KHR_D3D12_enable); return
        // it to that state before Complete.
        ID3D12Resource* Resource12() const noexcept;
        uint32_t Width() const noexcept;
        uint32_t Height() const noexcept;
        // Call after successful rendering/copy and restoring all game bindings.
        // Omitting Complete invalidates the frame; a partial pair never submits.
        bool Complete() noexcept;
    private:
        friend class Frame;
        Eye(XrRuntime& owner,uint64_t generation,unsigned eye) noexcept;
        XrRuntime* owner_{};
        uint64_t generation_{};
        unsigned eye_{};
        bool acquired_{};
    };

    static constexpr uint32_t SeatPanelWidth=768,SeatPanelHeight=1024,PerfPanelWidth=832,PerfPanelHeight=64;
    explicit XrRuntime(Logger logger=nullptr) noexcept : logger_(logger) {}
    ~XrRuntime();
    XrRuntime(const XrRuntime&) = delete;
    XrRuntime& operator=(const XrRuntime&) = delete;
    bool Initialize(ID3D11Device* device,float outputScale=1.f,uint32_t expectedWidth=0,uint32_t expectedHeight=0,bool overlay=false,bool seatPanel=false,bool perfPanel=false) noexcept;
    // D3D12 (F1_2020_dx12.exe): the game's device and the command queue its swapchain presents on
    // (XR_KHR_D3D12_enable). Images are copy destinations, no views. screenWidth/screenHeight size both eye images (the
    // virtual screen uses image zero) to the back buffer (0: the recommended eye size); screenFormat is the back
    // buffer's, which the images' format family must match for CopyTextureRegion (8-bit RGBA or BGRA).
    // overlay: image two (the HUD panel), also at the screen size.
    // seatPanel: image three, the seat and HUD menu's panel (SeatPanelWidth x SeatPanelHeight, premultiplied).
    // perfPanel: image four, the FPS / GPU strip (PerfPanelWidth x PerfPanelHeight, opaque).
    // eyeWidth/eyeHeight: the eye images (zero and one) larger than the screen size, for an upscale into them
    // (fsr_upscale.h); 0 keeps the screen size. The virtual screen still shows the screen size's rectangle of image zero.
    bool Initialize(ID3D12Device* device,ID3D12CommandQueue* queue,uint32_t screenWidth,uint32_t screenHeight,DXGI_FORMAT screenFormat,bool overlay=false,bool seatPanel=false,
                    bool perfPanel=false,uint32_t eyeWidth=0,uint32_t eyeHeight=0) noexcept;
    bool D3D12() const noexcept { return d3d12_; }
    bool PollEvents() noexcept;
    Frame BeginFrame(uint64_t monotonicGameSequence) noexcept { return Frame(*this,monotonicGameSequence,FrameMode::Stereo); }
    Frame BeginScreenFrame(uint64_t monotonicGameSequence) noexcept { return Frame(*this,monotonicGameSequence,FrameMode::Screen); }
    void Shutdown() noexcept;
    // Narrows each stereo eye's field of view to width (0.7-1) / height (0.5-1) of the runtime's, in tangent
    // space: the game renders and the runtime shows the same narrower view (#16a86c75, #47d16d40).
    bool CropFieldOfView(float width,float height) noexcept;
    // Research (F12020VR_RESEARCH_TAA_EYES=matched, docs/research/foveated-rendering.md): from the next stereo frame both
    // eyes' views get the union of their horizontal extents, for the game's projection and the submitted layer alike, so
    // the eyes' projections differ only by their pose. Until Shutdown.
    void MatchHorizontalFov() noexcept;
    // includeTilt also resets pitch and roll (the player's choice); automatic centering never does.
    void RequestRecenter(bool includeTilt=false) noexcept { recenterPending_=true; recenterTilt_=includeTilt; }
    // Centering waits for a focused pose the runtime reports as tracked. Some runtimes never set the
    // tracked bits although the pose is valid (a Pico Neo 3 over SteamVR showed only black, #e7d536b4):
    // after this long focused with valid, untracked poses, the valid pose centres the view instead.
    static constexpr XrDuration UntrackedGrace=3'000'000'000; // nanoseconds of display time
    bool Initialized() const noexcept { return session_!=XR_NULL_HANDLE && !failed_; }
    bool Running() const noexcept { return running_ && !failed_; }
    bool Exiting() const noexcept { return failed_ || exiting_; }
    bool CanRecenter() const noexcept { return canRecenter_; }
    bool Centered() const noexcept { return centered_; }
    // Advances only when the tracked reference is actually established.
    uint64_t ReferenceRevision() const noexcept { return referenceRevision_; }
    bool Visible() const noexcept { return visible_; }
    // Existing counter retains stereo-only semantics.
    uint64_t Submitted() const noexcept { return submitted_; }
    uint64_t ScreenSubmitted() const noexcept { return screenSubmitted_; }
    DXGI_FORMAT Format() const noexcept { return format_; }
    // The headset's frame period from the last xrWaitFrame, 0 before the first frame.
    XrDuration DisplayPeriod() const noexcept { return displayPeriod_; }
    // The predicted display time of the last frame begun, 0 before the first.
    XrTime DisplayTime() const noexcept { return displayTime_; }
    // Frame generation: both eyes' views at a display time of the caller's choosing (a later headset frame), cropped and
    // matched as a stereo frame's are. Owner thread, between frames, once centred.
    bool LocateViews(XrTime displayTime,std::array<XrView,2>& views) noexcept;
    // A pose in the reference space (LocateViews, Frame::Views) relative to the recentered reference.
    XrPosef RelativePose(const XrPosef& pose) const;
    std::array<uint32_t,4> EyeDimensions() const noexcept;
    // D3D12: an eye image's description (size, format, flags), for textures that hold an eye's picture until its frame.
    bool EyeImageDesc(D3D12_RESOURCE_DESC& desc) const noexcept;
private:
    friend struct XrRuntimeTestAccess;
    struct Swapchain {
        XrSwapchain handle{};
        uint32_t width{},height{},index{};
        std::vector<XrSwapchainImageD3D11KHR> images;
        std::vector<XrSwapchainImageD3D12KHR> images12;
        std::vector<Microsoft::WRL::ComPtr<ID3D11RenderTargetView>> targets;
        bool acquired{},waited{},completed{};
    };
    static constexpr unsigned NoImage=99; // AcquireEye's refusal for an index outside the pair.
    bool InitializeResources(ID3D11Device*,float,uint32_t,uint32_t);
    bool CreateSwapchain(ID3D11Device*,unsigned index,uint64_t& textureBytes,bool limitImages);
    uint32_t ImageCount(unsigned index) const noexcept;
    bool ShowSeat(uint64_t,const XrPosef&,float,float) noexcept;
    bool ShowPerf(uint64_t,bool) noexcept;
    bool StartFrame(uint64_t,FrameMode) noexcept;
    bool Acquire(uint64_t,unsigned) noexcept;
    bool Release(uint64_t,unsigned,bool completed) noexcept;
    bool EndFrame(uint64_t,bool submit,FrameMode mode=FrameMode::Stereo,
                  float aspect=0,float distance=3.f,float width=3.f,bool overlay=false,bool video=false,bool follow=false) noexcept;
    bool Current(uint64_t) const noexcept;
    bool EyeCurrent(uint64_t,unsigned) const noexcept;
    bool Check(XrResult,const char*) noexcept;
    void Report(const char*,...) noexcept;
    void ReportRefreshRate(bool enabled) noexcept;
    void ReportOrientation(const char* reason) noexcept;
    void ReportWait(bool shouldRender,XrViewStateFlags flags) noexcept;
    Logger logger_{};
    DWORD ownerThread_{};
    XrInstance instance_{};
    XrSystemId system_{};
    XrSession session_{};
    XrSpace space_{};
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D12Device> device12_;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue12_;
    bool d3d12_{};
    uint32_t screenWidth_{},screenHeight_{},screenImageWidth_{},screenImageHeight_{},eyeWidth_{},eyeHeight_{};
    DXGI_FORMAT screenFormat_=DXGI_FORMAT_UNKNOWN;
    float overlayRight_{},overlayUp_{};
    std::array<Swapchain,5> eyes_; // [2]: optional shared UI panel; [3]: seat menu panel; [4]: FPS / GPU strip.
    bool overlayEnabled_{},seatPanelEnabled_{},seatShown_{},perfPanelEnabled_{},perfShown_{},perfFollow_{};
    XrPosef seatPose_{{0,0,0,1},{0,0,0}};
    XrExtent2Df seatSize_{};
    std::array<XrView,2> views_{{{XR_TYPE_VIEW},{XR_TYPE_VIEW}}};
    std::array<XrView,2> layerViews_{{{XR_TYPE_VIEW},{XR_TYPE_VIEW}}};
    bool layerViewsSet_{};
    void ShapeViews(std::array<XrView,2>& views); // throws std::invalid_argument for a view that isn't finite
    float fovWidth_=1.f,fovHeight_=1.f;
    bool matchHorizontal_{},matchReported_{},fovWritten_{};
    XrPosef reference_{{0,0,0,1},{0,0,0}};
    XrTime displayTime_{};
    XrDuration displayPeriod_{};
    XrTime spaceChangeTime_{};
    XrTime untrackedSince_{}; // display time of the first focused, valid, untracked pose in a row
    bool untracked_{};
    uint64_t lastWait_=~0ull; unsigned waitReports_{};
    DXGI_FORMAT format_=DXGI_FORMAT_UNKNOWN;
    uint64_t generation_{},lastGameSequence_{},submitted_{},screenSubmitted_{},referenceRevision_{};
    unsigned orientationReports_{},orientationModes_{};
    FrameMode frameMode_=FrameMode::Stereo;
    bool haveGameSequence_{},running_{},visible_{},focused_{},failed_{},exiting_{};
    bool frameOpen_{},frameRenderable_{},frameFailed_{},canRecenter_{},centered_{},recenterPending_=true,recenterTilt_{};
};
}
