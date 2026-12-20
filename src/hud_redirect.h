#pragma once
#include <windows.h>
#include <d3d12.h>
#include <dxgi.h>
#include <cstddef>
#include <cstdint>

// F1 2020's HUD on its own panel (docs/research/dx12-hud.md). Each frame the game composes the 3D scene into the back
// buffer through an sRGB view (one fullscreen triangle), then draws the HUD and menus through a UNORM view of the same
// back buffer (alpha-blended quads). While a HUD target is set, every bind of a back buffer's UNORM view is switched
// to that target, so the HUD leaves the eye images; each UI pipeline gets a twin that also accumulates coverage in
// alpha (one, inverse source alpha), so the target holds premultiplied colour with its true coverage.
namespace f12020vr::hudredirect {
using Logger=void (*)(const char*,...);
// A render target of the view's own (once per pair never skips it): the back buffer's shape, from its size down to 1/64
// of it, within a pixel's rounding per axis. That covers the back buffer's halvings and an upscaler's smaller render
// sizes (DLSS Quality renders 3392x2656 at 2261x1770); the mirrors' 512x512 and 1024x384 and square maps aren't.
constexpr bool SameShape(uint64_t width,uint32_t height,uint32_t backWidth,uint32_t backHeight) noexcept {
    if(!backWidth || !backHeight || width>backWidth+1ull || height>backHeight+1u) return false;
    if(width+1ull<(backWidth>>6) || height+1u<(backHeight>>6) || !width || !height) return false;
    const long long cross=static_cast<long long>(width)*backHeight-static_cast<long long>(height)*backWidth;
    return (cross<0 ? -cross : cross)<=static_cast<long long>(backWidth)+backHeight;
}
// When the game's swapchain is attached. Hooks pipeline and render-target-view creation and the command lists'
// OMSetRenderTargets and SetPipelineState; nothing changes while no target is set.
// With F12020VR_SHARED_ONCE_PER_PAIR=1 it also classifies every command list by the render targets it binds and may
// leave shared ones out of a frame's ExecuteCommandLists (SetSkipShared).
bool Install(ID3D12Device* device,ID3D12CommandQueue* queue,IDXGISwapChain* chain,Logger log) noexcept;
// After ResizeBuffers: the swapchain's new buffers.
void RefreshBackBuffers(IDXGISwapChain* chain) noexcept;
// The Present thread: the RTV (R8G8B8A8_UNORM, the back buffer's size, in RENDER_TARGET) the HUD draws into from the
// next recorded frame on, or a null handle to leave the back buffer alone (menus and the virtual screen keep their UI).
void SetTarget(D3D12_CPU_DESCRIPTOR_HANDLE target) noexcept;
// Graphics > Performance "shared work once per stereo pair" (F12020VR_SHARED_ONCE_PER_PAIR=1): command lists that bind
// only shared colour targets (mirrors, the reflection cube: anything without the back buffer's shape, SameShape) are
// left out of the game queue's submissions while skip is set, so that frame reuses the other eye's mirrors and
// reflections. Shadow maps (square depth-only binds of 1024 and up) always render: their cascades follow each frame's
// camera.
bool SharedRequested() noexcept;
void SetSkipShared(bool skip) noexcept;
// Diagnostics: lists submitted and lists left out since the last call.
void TakeSharedCounts(unsigned& submitted,unsigned& skipped) noexcept;

// Both eyes from one game frame (ProJict 67f01b81, F12020VR_RESEARCH_ONE_FRAME_STEREO=1, lab only for now,
// docs/research/one-frame-stereo.md). The game renders each frame with the left eye's camera; at its Present the
// frame's view lists run a second time for the right eye.
// - As the game submits, its lists are recorded with their classes, and every g_scene view of the main camera
//   (SubmitPatch says which) is pointed at a copy of ours in GPU memory, filled by a GPU copy of the game's data just
//   before its lists run.
// - ReplayRight lets the caller write the right eye's constants for those copies, copies them over on the GPU, clears
//   the HUD target (the replay draws the HUD again) and executes again every list from the first view-sized one on,
//   except lists that bind only shared targets (shadow maps, mirrors, the reflection cube): the right eye reuses those.
//   Everything is ordered on the game's queue: the CPU never waits for the GPU.
// - The game's async compute queue takes part: its submissions and both queues' fence signals and waits are recorded
//   in order, and the replay walks that timeline on both queues. Compute lists that read a main-view g_scene run again,
//   and the game's fences are mirrored with one of ours, so the two queues keep the order the frame had.
bool ReplayRequested() noexcept;
struct ReplayStats { unsigned recorded{},replayed{},computeReplayed{},fences{},scenes{},redirected{},skipped{}; double waitMs{}; };
// The bytes of each main-view g_scene the right eye replaces: scene_view and scene_view_prev.
constexpr size_t ReplayBytes=2432;
// On the Present thread before the replay: for each main-view g_scene of this frame (the game's address), the right eye's
// first ReplayBytes go to targets[i]. False cancels the replay.
using ReplayPatch=bool (*)(void* context,const D3D12_GPU_VIRTUAL_ADDRESS* scenes,unsigned count,uint8_t* const* targets) noexcept;
bool ReplayRight(D3D12_CPU_DESCRIPTOR_HANDLE hud,ReplayPatch patch,void* context,ReplayStats& stats) noexcept;
// Called for each game-queue submission of the frame before it reaches the GPU, with the g_scene addresses its lists
// bind: main[i] marks the main view's, whose views get our copies; the left eye's constants can still change there
// (one-frame stereo sets their previous view).
using SubmitPatch=void (*)(void* context,const D3D12_GPU_VIRTUAL_ADDRESS* scenes,unsigned count,bool* main) noexcept;
void SetSubmitPatch(SubmitPatch patch,void* context) noexcept;
// At the start of our Present processing: the record holds the game's frame; our own copies and the runtime's
// submissions from here on stay out of it.
void FrameFreeze() noexcept;
// After each Present: the next frame's submissions start a new record.
void FrameEnd() noexcept;
// Diagnostics: switched binds and twin pipelines since the start.
unsigned Redirects() noexcept;
unsigned Twins() noexcept;
}
