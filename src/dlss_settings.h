#pragma once

#include <cstdint>

// Graphics > Anti-aliasing in 3D > DLSS mode and sharpening (docs/research/dlss-settings.md). F1 2020 has no DLSS
// mode or sharpening option: its DLSS pass's constructor (14b8140) sets the NGX quality value to 2 (MaxQuality,
// "Quality") at +a8h and a sharpness of 1.2 at +e8h, and creates the feature without the sharpening flag. The optimal
// settings query (12900b0) asks NGX for the render size of that quality value and stores NGX's recommended sharpness
// at +e8h; Evaluate (14b7700) passes +e8h as "Sharpness".
// - Mode: the constructor's quality value (0 Performance, 1 Balanced, 2 Quality, 3 Ultra Performance), so the game
//   renders at that mode's size.
// - Sharpening: the creation flags get DoSharpening (20h), the query no longer overwrites +e8h, and the constructor
//   sets the chosen sharpness (0.01-1.00, NGX's range is -1..1).
// Every site's bytes are checked first; a mismatch leaves all of them as they are.
namespace f12020vr::dlsssettings {
using Logger=void (*)(const char*,...);

// NGX's quality values (NVSDK_NGX_PerfQuality_Value).
enum class Mode : uint32_t { Performance=0, Balanced=1, Quality=2, UltraPerformance=3 };

struct Choice {
    Mode mode{Mode::Quality};
    unsigned sharpness{}; // 0: off (the game's own), 1-100: DLSS sharpening at that percentage of its range
    bool operator==(const Choice&) const=default;
};

// "quality", "balanced", "performance" or "ultra_performance"; false for anything else.
bool ParseMode(const char* text,Mode& mode) noexcept;
// "0" to "100"; false for anything else.
bool ParseSharpness(const char* text,unsigned& sharpness) noexcept;

// F12020VR_DLSS_MODE and F12020VR_DLSS_SHARPNESS (the launcher sets them for 3D sessions with DLSS). False when
// neither is set, or one is unreadable (logged by Install).
bool Requested() noexcept;

// F1_2020_dx12.exe 5fd6ac64… only (the caller checked the hash), before the game builds its renderer. Returns whether
// the requested choice is in place.
bool Install(Logger log) noexcept;
}
