#pragma once
#include "vr_menu.h"
#include <windows.h>
#include <string>
#include <utility>
#include <vector>

// The seat and HUD menu's input (vr_menu.h): the keyboard, Xbox controllers and wheels, read inside the game.
// - Keyboard: F1 2020 reads it through Raw Input (RegisterRawInputDevices, GetRawInputData) and window messages; it
//   imports no GetAsyncKeyState. The game window is subclassed: while 3D shows the open key never reaches the game, and
//   while the panel is open none of its keys do (WM_INPUT keyboard events go to DefWindowProc, which frees them;
//   WM_KEYDOWN / WM_KEYUP / WM_CHAR are dropped). Read with GetAsyncKeyState while the game window has the focus.
// - Xbox controller: read through the original XInputGetState (xinput1_4.dll, which the game imports by ordinal). The
//   game's calls are hooked: while 3D shows it never sees the open button (left-stick click), and while the panel is
//   open, and after it closes until every button is released, it sees an idle pad. D-pad: directions, X: modifier,
//   A: save, B: cancel, Y: page, View: reset, right-stick click: follow, LB / RB: closer / further, LT / RT: smaller /
//   larger.
// - Wheels: our own non-exclusive, background DirectInput devices (the game keeps its own), looked for on a thread of
//   their own (at attach, every 20 s and on a device change). A hat works as the directions; buttons do what the Wheel
//   page bound them to. Wheel buttons always reach the game too.
namespace f12020vr::menuinput {
// Once, with the game's window (the swapchain's output window). False when it cannot be subclassed: the menu then
// stays closed, so its keys would never reach both the menu and the game. Controllers start here too.
bool Attach(HWND window) noexcept;
bool Attached() noexcept;
// What withholding applies from now on: the open key and button (3D shows) and the panel's keys and the pad (open).
void Withhold(bool open,bool panel) noexcept;
// One frame of input.
struct Frame {
    vrmenu::Held held{};
    bool pad{}; // an Xbox controller worked the menu this frame
    bool keyboard{}; // so did the keyboard
    std::vector<std::pair<std::string,int>> wheelPresses; // wheel buttons that went down: device, button
};
// The actions held now: the keyboard (while the game window has the focus), Xbox controllers, wheels (their hats and
// the buttons bound to actions; none while listening for a binding), and the lab's script
// (F12020VR_RESEARCH_MENU_KEYS="3.0:TAB,3.5:UP,4:SHIFT+LEFT,...", key taps at seconds of 3D, comma or space separated).
Frame Poll(HWND window,double seconds,const vrmenu::WheelBindings& bindings,bool listening) noexcept;
// A wheel's product name for the Wheel page ("" when it is not connected).
std::string WheelName(const std::string& device) noexcept;
// Diagnostics.
// padScript / padTaps: the research pad script's taps (F12020VR_RESEARCH_PAD) and how many reached the game so far.
// gameKeys / gameKeysPosted / gameKeysRead: the research game key script (F12020VR_RESEARCH_GAME_KEYS), taps posted, and
// events the game read through GetRawInputData.
// gamingInputHooked / gamingInputReads: the game's own controller reads (CM.Windows.Gaming.Input.dll) are hooked, and
// how many readings it took through them.
// wheelScans / wheelScanMs: looks for wheels so far, and how long the last one took (its own thread).
struct Devices { unsigned pads{},wheels{}; bool xinputHooked{}; unsigned padScript{},padTaps{},padCalls{},gameKeys{},gameKeysPosted{},gameKeysRead{};
                 bool gamingInputHooked{}; unsigned gamingInputReads{},wheelScans{},wheelScanMs{}; };
// The Toggle VR key (0: none), withheld from the game whenever it is pressed during the session.
void WithholdToggle(UINT key) noexcept;
// The game's CM.Windows.Gaming.Input.dll when it is the known build (its SHA-256), loaded from the game folder if the
// game hasn't yet (its DllMain does nothing else); nullptr otherwise. The seat menu hooks its count and reading, the
// controller rumble (rumble.h) its vibration. Not from DllMain.
HMODULE KnownGamingInput() noexcept;
// Research: posts the game key script's taps that are due (each frame, with the game's window).
void ResearchGameKeys(HWND window) noexcept;
Devices Seen() noexcept;
// Research: which code read the game key script's events (module+offset:reads), for the session log.
std::string GameKeyReaders();
// Research: focus messages posted by F12020VR_RESEARCH_FOCUS so far.
unsigned FocusPosted() noexcept;
// Research: the game window object's focus flag and focus callback, for the session log.
std::string FocusState(HWND window);
}
