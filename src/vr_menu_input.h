#pragma once
#include "vr_menu.h"
#include <windows.h>

// The seat and HUD menu's keyboard (vr_menu.h). F1 2020 reads the keyboard through Raw Input (RegisterRawInputDevices,
// GetRawInputData) and window messages; it imports no GetAsyncKeyState. The game window is subclassed: while 3D shows,
// the open key never reaches the game, and while the panel is open none of its keys do (WM_INPUT keyboard events go to
// DefWindowProc, which frees them, instead of the game; WM_KEYDOWN / WM_KEYUP / WM_CHAR are dropped).
namespace f12020vr::menuinput {
// Once, with the game's window (the swapchain's output window). False when it cannot be subclassed: the menu then
// stays closed, so its keys would never reach both the menu and the game.
bool Attach(HWND window) noexcept;
bool Attached() noexcept;
// What withholding applies from now on: the open key (3D shows) and the panel's keys (the panel is open).
void Withhold(bool openKey,bool panelKeys) noexcept;
// The actions held now: the keyboard while the game window has the focus, or the lab's script
// (F12020VR_RESEARCH_MENU_KEYS="3.0:TAB,3.5:UP,4:SHIFT+LEFT,...", key taps at seconds of 3D, comma or space separated).
vrmenu::Held Poll(HWND window,double seconds) noexcept;
}
