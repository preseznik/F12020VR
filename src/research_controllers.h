#pragma once

// Research, lab only (F12020VR_RESEARCH_CONTROLLERS=1; docs/research/direct-start.md, ProJict 96d8a50c): who controls
// each car. Hooks F1_2020_dx12.exe's controller flag setter 123bc20(set, car index, value, flag) through a
// register-transparent thunk (research_controllers_x64.asm) and logs every call with its caller, and samples every
// car's controller entry (type HUMAN / AI, flag mask) and participant state ([[2485540]+88]'s table) every 100 ms,
// logging changes, to controllers.csv in the session's log folder. Reads only; failures keep pass-through.
namespace f12020vr::researchcontrollers {
using Logger=void (*)(const char*,...);
bool Requested() noexcept;
// F1_2020_dx12.exe 5fd6ac64… only (the caller checked the hash); the original bytes are checked first.
void Install(Logger log) noexcept;
}
