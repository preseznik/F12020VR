#pragma once
#include <dxgi.h>

namespace f12020vr::screenvr {
// The first headset picture (ProJict 10b42357): the whole game on a seated virtual screen. Game-independent:
// before each Present of the game window, the back buffer is drawn into an OpenXR quad that stays level and
// fixed in front of the player until recentered (DIRT3VR's screen frame, src/game_vr.cpp 0bb2fdf).
using Logger=void (*)(const char*,...);
// The launcher's VR session (F12020VR_ACTIVE=1) asked for it.
bool Requested() noexcept;
// On the game's render thread, before the native Present; never changes the Present call or its result.
void BeforePresent(IDXGISwapChain* chain,Logger log) noexcept;
}
