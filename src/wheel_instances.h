#pragma once

// The game is shown one controller per bound wheel (wheel_rule.h): DirectInput's EnumDevices, as F1 2020 and anything
// else in its process calls it, leaves out the other instances of a product the launcher's bindings were made on
// (F12020VR_WHEELS). Every controller found is named in the log once, hidden or not.
namespace f12020vr::wheelinstances {
using Logger=void (*)(const char*,...);
// Once per process. Hooks only when the session wrote driving presets for DirectInput devices (F12020VR_WHEELS);
// without them it only takes the log for Report().
bool Install(Logger log) noexcept;
// While one lives on a thread, that thread's enumerations see every controller (the proxy's own readers).
struct Unfiltered {
    Unfiltered() noexcept;
    ~Unfiltered();
    Unfiltered(const Unfiltered&)=delete;
    Unfiltered& operator=(const Unfiltered&)=delete;
};
// Diagnostics: a controller's axes as the proxy's reader first read them (DIJOYSTATE2's X, Y, Z, Rx, Ry, Rz and the
// two sliders, 0 to 65535), to tell a wheel's second, idle controller from the one with the pedals.
void Report(const char* name,const char* instance,const long axes[8]) noexcept;
}
