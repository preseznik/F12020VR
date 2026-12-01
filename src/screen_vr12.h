#pragma once
#include <dxgi.h>
#include <d3d12.h>

namespace f12020vr::screenvr12 {
// The seated virtual screen on F1_2020_dx12.exe (ProJict d539104e), the D3D12 counterpart of screen_vr.h: before each
// Present of the game window, the back buffer is copied on the game's own command queue into the OpenXR quad's image,
// which stays level and fixed in front of the player until recentered. Nothing here reads or writes game memory.
using Logger=void (*)(const char*,...);
// The launcher's VR session (F12020VR_ACTIVE=1) asked for it.
bool Requested() noexcept;
// On the thread that presents the game window, before the native Present, with the command queue the swapchain was
// created on. Never changes the Present call or its result; any failure stops the headset and the game continues.
void BeforePresent(IDXGISwapChain* chain,ID3D12CommandQueue* queue,Logger log) noexcept;
}
