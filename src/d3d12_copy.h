#pragma once
// The D3D12 virtual screen's copy (screen_vr12.cpp): the game's back buffer into an OpenXR image, recorded and
// submitted on the game's own command queue. Game-independent; tested on WARP with the debug layer
// (tests/native/d3d12_copy_test.cpp).
#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>

namespace f12020vr {
// CopyTextureRegion needs both resources in one format family: 8-bit RGBA = 1, BGRA = 2, anything else = 0.
unsigned FormatFamily(DXGI_FORMAT format) noexcept;
// CopyResource's rule: the same format, or two of one typeless group (the 8-bit colour families, and the depth formats
// with the typeless storage a copy of them is kept in).
bool CopyCompatible(DXGI_FORMAT a,DXGI_FORMAT b) noexcept;
// The typeless group a depth texture's copy is kept in (its depth plane read as R32 or R24), or UNKNOWN.
DXGI_FORMAT DepthStorage(DXGI_FORMAT format) noexcept;

// A CPU copy of the top-left width x height of an image, filled by D3D12QueueCopy::Copy (lab captures, tests).
struct D3D12Readback {
    Microsoft::WRL::ComPtr<ID3D12Resource> buffer;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 size{};
    UINT width{},height{};
    bool rgba{}; // RGBA byte order; BGRA otherwise
    // A readback buffer for image's first subresource; kept while the size stays the same.
    bool Prepare(ID3D12Device* device,ID3D12Resource* image,UINT width,UINT height);
    // The whole first subresource of a texture of any format (a depth texture's depth plane), for ReadSubresource.
    bool PrepareWhole(ID3D12Device* device,ID3D12Resource* texture);
    // After the copy completed (D3D12QueueCopy::WaitIdle): rows of width pixels, footprint.Footprint.RowPitch apart.
    const uint8_t* Map();
    void Unmap() noexcept;
};

// The monitor's copy of one eye (stereo): Save keeps the back buffer in the mirror texture, Restore puts the mirror
// back into the back buffer before the game presents it, so the game's window shows one eye, not both in turn.
enum class MirrorCopy { None, Save, Restore };

// The HUD target: an R8G8B8A8_UNORM render target of the back buffer's size in RENDER_TARGET, cleared to transparent
// black, with its RTV in a heap of its own.
struct D3D12HudTarget {
    Microsoft::WRL::ComPtr<ID3D12Resource> texture;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap;
    D3D12_CPU_DESCRIPTOR_HANDLE view{};
    UINT width{},height{};
    bool Create(ID3D12Device* device,UINT width,UINT height);
};

// A texture for MirrorCopy with the back buffer's size and format, resting in D3D12_RESOURCE_STATE_COMMON.
Microsoft::WRL::ComPtr<ID3D12Resource> CreateMirror(ID3D12Device* device,const D3D12_RESOURCE_DESC& back);

// A filter between the back buffer and an eye image in place of the 1:1 copy (FsrUpscale, fsr_upscale.h): it takes the
// back buffer's top-left input rectangle and fills the image's top-left output rectangle.
class D3D12ImageFilter {
public:
    virtual ~D3D12ImageFilter()=default;
    virtual UINT InputWidth() const noexcept=0;
    virtual UINT InputHeight() const noexcept=0;
    virtual UINT OutputWidth() const noexcept=0;
    virtual UINT OutputHeight() const noexcept=0;
    // back in COPY_SOURCE, image in COPY_DEST; both stay in those states.
    virtual void Record(ID3D12GraphicsCommandList* list,ID3D12Resource* back,ID3D12Resource* image)=0;
};

// A small ring of command allocators, each reused only after the fence shows the GPU finished with it.
class D3D12QueueCopy {
public:
    // Enough allocators that a copy never waits for one the GPU still uses while the game keeps frames in flight:
    // with three, the wait reached back about 1.5 game frames and held the game's queue short.
    static constexpr unsigned Slots=8;
    static constexpr DWORD FenceTimeout=2000; // ms: a longer wait means the GPU stopped
    D3D12QueueCopy()=default;
    D3D12QueueCopy(const D3D12QueueCopy&)=delete;
    D3D12QueueCopy& operator=(const D3D12QueueCopy&)=delete;
    ~D3D12QueueCopy() { Reset(); }
    // A DIRECT queue only (it holds the barriers for render targets).
    bool Initialize(ID3D12Device* device,ID3D12CommandQueue* queue);
    // The back buffer (PRESENT, as a game leaves it for Present) into the image's top-left corner (RENDER_TARGET, the
    // state XR_KHR_D3D12_enable hands images over in); both go back to those states. A readback also copies the image.
    // mirror (COMMON) is saved from or restored into the back buffer in the same command list, after the image copy.
    // A filter (its input width x height) fills the image's output rectangle instead of the copy; the readback then
    // takes the output's size.
    bool Copy(ID3D12Resource* back,ID3D12Resource* image,UINT width,UINT height,D3D12Readback* readback=nullptr,
              ID3D12Resource* mirror=nullptr,MirrorCopy mirrorCopy=MirrorCopy::None,D3D12ImageFilter* filter=nullptr);
    // The HUD target (RENDER_TARGET, drawn by hudredirect) into the overlay image (RENDER_TARGET) when one is given,
    // then cleared to transparent black for the next frame; both stay in RENDER_TARGET.
    bool Hud(ID3D12Resource* hud,D3D12_CPU_DESCRIPTOR_HANDLE hudView,ID3D12Resource* image,UINT width,UINT height,D3D12Readback* readback=nullptr);
    // A panel's picture (premultiplied BGRA rows of width*4 bytes) into the panel image (RENDER_TARGET, where it
    // stays), through an upload buffer of the image's format (RGBA images get the bytes swapped). pixels: a new
    // picture, or nullptr to copy the last one into another of the swapchain's images. Each PanelSlot keeps its own
    // upload buffer and picture: the seat menu and the FPS / GPU strip.
    enum PanelSlot : unsigned { MenuPanel, PerfPanel, PanelSlots };
    bool Panel(ID3D12Resource* image,const uint8_t* pixels,UINT width,UINT height,PanelSlot slot=MenuPanel);
    // One whole texture into another of the same size and format (the video walls' picture, last_frame.h); each is
    // taken from the state given for it and left in it.
    bool Whole(ID3D12Resource* target,D3D12_RESOURCE_STATES targetState,ID3D12Resource* source,D3D12_RESOURCE_STATES sourceState);
    // A depth texture's depth plane (subresource 0) into another texture of its typeless group: only that plane of the
    // source changes state (its stencil plane may be elsewhere); the target is taken from and left in targetState.
    bool DepthPlane(ID3D12Resource* target,D3D12_RESOURCE_STATES targetState,ID3D12Resource* source,D3D12_RESOURCE_STATES sourceState);
    // Any recording on this queue's list (frame generation's passes, frame_reprojection.h), submitted as the copies are;
    // record returns false only before it recorded anything.
    template<class Record> bool Run(Record&& record) {
        if(!Begin()) return false;
        const bool recorded=record(list_.Get());
        return Submit() && recorded;
    }
    // A texture's first subresource into a readback from PrepareWhole (lab captures); the texture stays in its state.
    bool ReadSubresource(ID3D12Resource* source,D3D12_RESOURCE_STATES sourceState,D3D12Readback& readback);
    bool WaitIdle() noexcept;
    // The HUD's coverage (a full-screen layer of UI over the 3D scene: a fade, a title card, a menu's dimmed backdrop).
    // Hud() with an image also copies ProbePoints texels of the HUD target (four corners 3 % in, and the centre) into a
    // readback ring. Never waits: true when a probe finished since the last call, with how many points were mostly
    // opaque (alpha of 160 or more).
    static constexpr unsigned ProbePoints=5;
    bool TakeCoverage(unsigned& opaque) noexcept;
    // Frees the allocators and list only once the GPU is done with them; after a timeout they are leaked instead.
    void Reset() noexcept;
    uint64_t Submitted() const noexcept { return signaled_; }
    // Diagnostics: milliseconds spent waiting for the GPU since the last call.
    double TakeWaitedMs() noexcept { const double value=waitedMs_; waitedMs_=0; return value; }
private:
    bool Wait(uint64_t value) noexcept;
    bool Begin();
    bool Submit();
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue_;
    Microsoft::WRL::ComPtr<ID3D12Fence> fence_;
    HANDLE event_{};
    std::array<Microsoft::WRL::ComPtr<ID3D12CommandAllocator>,Slots> allocators_;
    std::array<uint64_t,Slots> pending_{};
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> list_;
    uint64_t signaled_{};
    unsigned slot_{};
    struct PanelUpload {
        Microsoft::WRL::ComPtr<ID3D12Resource> upload;
        uint8_t* mapped{};
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        uint64_t pending{};
        UINT width{},height{};
        DXGI_FORMAT format{};
        bool filled{};
    };
    std::array<PanelUpload,PanelSlots> panels_;
    double waitedMs_{};
    Microsoft::WRL::ComPtr<ID3D12Resource> probe_;
    std::array<uint64_t,Slots> probeFence_{}; // the submission whose probe a slot holds, 0 when none
    uint64_t probeTaken_{};
};
}
