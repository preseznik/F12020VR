#pragma once
#include <windows.h>
#include <d3d12.h>
#include <dxgi.h>

// Research only (ProJict: the HUD panel): which draws reach the game's back buffer, with which pipeline (vertex and
// pixel shader hashes, render target format, blending), to tell F1 2020's HUD from the 3D scene. Enabled with
// F12020VR_RESEARCH_DRAWS="<seconds>": that many seconds after the first observed Present, three frames are recorded
// and logged. Never changes a call or its result.
namespace f12020vr::drawrecorder {
using Logger=void (*)(const char*,...);
bool Requested() noexcept;
// When the game's swapchain is attached: hooks pipeline and render-target-view creation on the device and the
// command list methods that set targets and pipelines, draw, clear and copy.
void Install(ID3D12Device* device,IDXGISwapChain* chain,Logger log) noexcept;
// Before each Present of the game window: counts frames and logs the recording once it is complete.
void OnPresent() noexcept;
}
