#pragma once

// Research, lab only (F12020VR_RESEARCH_WHEEL=1; docs/research/cockpit-wheel.md, ProJict 717c3ff5): which cockpit node
// the steering turns and how far. Hooks the cockpit update (F1_2020_dx12.exe RVA 16d3f0, register-transparent thunk in
// research_wheel_x64.asm) and writes, per car, its steering animation state (wheel-state.csv) and the local matrix of
// every node of its model (wheel-nodes.csv) into the session's log folder. Reads only; failures keep pass-through.
namespace f12020vr::researchwheel {
using Logger=void (*)(const char*,...);
bool Requested() noexcept;
// F1_2020_dx12.exe 5fd6ac64… only (the caller checked the hash); the original bytes are checked first.
void Install(Logger log) noexcept;
}
