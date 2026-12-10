#pragma once

// Both eyes of a stereo pair from one simulation step (eye_step.h, ProJict 435e5393): F1 2020's frame tick (17e5f40,
// docs/research/eye-timing.md) hands each frame's step to a callback the game itself provides and never sets
// (pointer 2bfb5c0, context 2bfb5c8), so no game code is changed: the pointer is set to ours, which gives the frames
// of a pair their steps (eyestep::PairSteps) while the headset shows 3D.
namespace f12020vr::eyetime {
using Logger=void (*)(const char*,...);
// Alternate-eye 3D sessions, unless a lab turns it off (F12020VR_RESEARCH_EYE_TIME=0) to compare.
bool Requested() noexcept;
// F1_2020_dx12.exe 5fd6ac64… only (the caller checked the hash). The tick's code and floor must be the game's own and
// the callback unset, or nothing is changed.
bool Install(Logger log) noexcept;
// Present thread: the game was just asked for an eye of a pair. Frames are paired until this stops for a tenth of a second.
void Hold() noexcept;
// The last two frames' steps (eyestep::Step): the latest in bits 0-1, the one before in bits 2-3. One of them is the
// step of the frame whose render commands play now (eyestep::FrameSteps).
unsigned Recent() noexcept;
// Diagnostics: the game's frames since the last call, by the step they took.
struct Counts { unsigned whole{},held{},plain{}; };
Counts Take() noexcept;
}
