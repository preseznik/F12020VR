#pragma once

// Controls > Driving > Cockpit steering wheel: Follow (ProJict 717c3ff5, docs/research/cockpit-wheel.md). F1 2020 turns
// the cockpit wheel 180° each way at full steering, whatever the player's wheel rotation (less at speed). With Follow
// (F12020VR_WHEEL_ROTATION=<the real wheel's rotation lock to lock, 180-2520°>) the wheel and the driver's hands turn
// degree for degree with the real wheel up to the game's 180° and stay there. F1_2020_dx12.exe's steering clip setter
// (16a570) computes one phase for the cockpit clip and its companion; a thunk (cockpit_wheel_x64.asm) replaces it
// from the car's steering in place, changing only that register. Handling and force feedback are unchanged.
namespace f12020vr::cockpitwheel {
using Logger=void (*)(const char*,...);
// The real wheel's rotation lock to lock from F12020VR_WHEEL_ROTATION, or 0 when Follow is off or the value is invalid.
int RequestedRotation() noexcept;
// F1_2020_dx12.exe 5fd6ac64… only (the caller checked the hash); the original bytes are checked first.
void Install(int rotation,Logger log) noexcept;
}
