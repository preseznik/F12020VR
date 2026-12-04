#pragma once

// Research, lab only (F12020VR_RESEARCH_GAME_LOG=INPUT,ER_INPUT,CONTROLLER_SET; docs/research/direct-start.md, ProJict
// 96d8a50c): F1 2020's own log messages of the named channels, written to game-log.txt in the session's log folder.
// F1_2020_dx12.exe logs through 225900(channel, format, ...) when 225850(the channel's hash) says the channel is on
// (none are in a normal run). Two thunks (research_game_log_x64.asm) turn the named channels on and write their messages
// here instead of the game's writer, which needs state that exists only later in startup (with it the game stopped
// after the first INPUT message). Lab only: it changes which of the game's log calls run.
namespace f12020vr::researchgamelog {
using Logger=void (*)(const char*,...);
bool Requested() noexcept;
// F1_2020_dx12.exe 5fd6ac64… only (the caller checked the hash); the original bytes are checked first.
void Install(Logger log) noexcept;
}
