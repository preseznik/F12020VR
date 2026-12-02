#pragma once

// Steady camera in VR (ProJict 463ba39c): F1 2020 moves its onboard cameras by itself, through camera modifiers each
// camera's data lists (G-force push and tilt, rotation lag, cornering roll, a turn towards the apex, speed lag, and
// shakes for speed, the surface, collisions and the wheels locking, sliding or spinning). In the headset the
// player's own head moves the view, so a VR session turns these off: each modifier class's per-frame apply (the slot
// before its bind in its vtable, docs/research/camera-modifiers.md) is pointed at F1 2020's own `xor eax,eax; ret`
// (0, the status of a modifier that applied). The game calls them only through these slots.
namespace f12020vr::steadycamera {
using Logger=void (*)(const char*,...);
// F12020VR_STEADY_CAMERA=1 (the launcher's "Steady camera in VR", on by default).
bool Requested() noexcept;
// F1_2020_dx12.exe 5fd6ac64… only (the caller checked the hash). Every slot must still hold the game's own function
// and the replacement its own bytes, or nothing is changed. Returns how many modifiers were turned off.
unsigned Install(Logger log) noexcept;
}
