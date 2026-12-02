#pragma once
#include <windows.h>
#include <d3d12.h>
#include <dxgi.h>

// Research only (ProJict 67f01b81, both eyes from one game frame): a map of one game frame on the GPU. Every
// ExecuteCommandLists on the game's queue gets GPU timestamps before and after; each command list is summarised by its
// draws per render target (size, format, depth only), dispatches and indirect calls. That shows which work is per view
// (full-resolution scene, post-processing) and which is shared (shadow maps, simulation). Enabled with
// F12020VR_RESEARCH_FRAMEMAP="<seconds>": that many seconds after the first Present, three frames are mapped and
// logged. For each submission it also logs how the scene constant buffer g_scene (b4) is bound (root CBV or descriptor
// table, from the root signatures' blobs) and the cameras those buffers hold (position, near, far), which separates the
// main view's passes from shadows, mirrors and reflections. Excludes the HUD panel and the draw recorder (they hook the
// same methods). Never changes a call or its result.
namespace f12020vr::framemap {
using Logger=void (*)(const char*,...);
bool Requested() noexcept;
void Install(ID3D12Device* device,ID3D12CommandQueue* queue,IDXGISwapChain* chain,Logger log) noexcept;
// Before each Present of the game window.
void OnPresent() noexcept;
}
