#pragma once

// Direct start into a race with the player driving (ProJict 59618b65, docs/research/direct-start.md). F1 2020's
// benchmark start (-benchmark <file>) sets up the session straight away, but GameModeBenchmark::onSessionEnter
// (F1_2020_dx12.exe RVA e07510) sets the BENCHMARK controller flag (bit 7) on the followed car, and that flag makes the
// AI drive it. Install replaces that one call (RVA e07590, `call 123bc20`, setControllerFlag(car, 1, BENCHMARK)) with a
// 5-byte nop: the car keeps the controller the session gave it. The call's result is unused and the instructions after
// it reload every register they read, so nothing else changes. DIRT3VR and DiRT2VR made the same change in DiRT 3 and
// DiRT 2.
// The benchmark forces its camera_mode only at lights out (onStartLightsComplete, e058c0), so until then F1 2020 shows
// its default onboard camera, the T-cam. Install also hooks GameModeBenchmark::update (e07210, register-transparent
// thunk in direct_start_x64.asm) to set the run's forced camera, with the same call onStartLightsComplete makes, as soon
// as the followed car is in the camera manager, and again whenever F1 2020 puts its T-cam back before lights out.
// Difficulty and assists (F12020VR_DIRECT_ASSISTS, Launcher > Difficulty and assists): the benchmark keeps the player's
// own DifficultySystem settings, so Install also hooks DifficultySystem::getSetting (adb0b0, a thunk in
// direct_start_x64.asm) and answers the chosen ones (AI strength, assists, damage, flashbacks) for the primary player.
// Nothing is written to the player's profile; the game's other settings stay as they are.
// Two more benchmark limits go (docs/research/direct-start.md): onSessionEnter's inhibit of every camera control (e075d6,
// nop), so the player's change-camera and look buttons work, and the pause menu's Quit-only branch for GameModeBenchmark
// (c88288), which now shows the Settings tab a normal offline session has (controls, graphics, audio and more).
namespace f12020vr::directstart {
using Logger=void (*)(const char*,...);
// F12020VR_DIRECT_START=1, or the lab's F12020VR_RESEARCH_DIRECT_START=1.
bool Requested() noexcept;
// F1_2020_dx12.exe 5fd6ac64… only (the caller checked the hash); the original bytes are checked first.
bool Install(Logger log) noexcept;
}
