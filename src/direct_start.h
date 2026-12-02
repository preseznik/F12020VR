#pragma once

// Direct start into a race with the player driving (ProJict 59618b65, docs/research/direct-start.md). F1 2020's
// benchmark start (-benchmark <file>) sets up the session straight away, but GameModeBenchmark::onSessionEnter
// (F1_2020_dx12.exe RVA e07510) sets the BENCHMARK controller flag (bit 7) on the followed car, and that flag makes the
// AI drive it. Install replaces that one call (RVA e07590, `call 123bc20`, setControllerFlag(car, 1, BENCHMARK)) with a
// 5-byte nop: the car keeps the controller the session gave it. The call's result is unused and the instructions after
// it reload every register they read, so nothing else changes. DIRT3VR and DiRT2VR made the same change in DiRT 3 and
// DiRT 2.
namespace f12020vr::directstart {
using Logger=void (*)(const char*,...);
// F12020VR_DIRECT_START=1, or the lab's F12020VR_RESEARCH_DIRECT_START=1.
bool Requested() noexcept;
// F1_2020_dx12.exe 5fd6ac64… only (the caller checked the hash); the original bytes are checked first.
bool Install(Logger log) noexcept;
}
