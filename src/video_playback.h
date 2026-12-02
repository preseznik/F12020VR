#pragma once
#include <cstdint>

// F1 2020 plays its videos (intros, stings, the swipe transitions before a session) with Bink 2 (bink2w64.dll,
// videos/*.bk2). While Bink decodes frames the headset shows the virtual screen, never 3D: a video drawn over the 3D
// scene would otherwise reach the eyes as alternate frames.
namespace f12020vr::videoplayback {
using Logger=void (*)(const char*,...);
// Observes BinkNextFrame and BinkDoFrameAsync (plain exports of a separate DLL: the x64 convention holds for their
// callers, unlike the game's own functions). Never changes a call or its result.
bool Install(Logger log) noexcept;
// A Bink frame was decoded within the last 250 ms.
bool Playing() noexcept;
}
