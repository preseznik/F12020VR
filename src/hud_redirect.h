#pragma once
#include <windows.h>
#include <d3d12.h>
#include <dxgi.h>

// F1 2020's HUD on its own panel (docs/research/dx12-hud.md). Each frame the game composes the 3D scene into the back
// buffer through an sRGB view (one fullscreen triangle), then draws the HUD and menus through a UNORM view of the same
// back buffer (alpha-blended quads). While a HUD target is set, every bind of a back buffer's UNORM view is switched
// to that target, so the HUD leaves the eye images; each UI pipeline gets a twin that also accumulates coverage in
// alpha (one, inverse source alpha), so the target holds premultiplied colour with its true coverage.
namespace f12020vr::hudredirect {
using Logger=void (*)(const char*,...);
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
// only shared colour targets (mirrors, the reflection cube: anything but the back buffer's size and its halvings) are
// left out of the game queue's submissions while skip is set, so that frame reuses the other eye's mirrors and
// reflections. Shadow maps (square depth-only binds of 1024 and up) always render: their cascades follow each frame's
// camera.
bool SharedRequested() noexcept;
void SetSkipShared(bool skip) noexcept;
// Diagnostics: lists submitted and lists left out since the last call.
void TakeSharedCounts(unsigned& submitted,unsigned& skipped) noexcept;
// Diagnostics: switched binds and twin pipelines since the start.
unsigned Redirects() noexcept;
unsigned Twins() noexcept;
}
