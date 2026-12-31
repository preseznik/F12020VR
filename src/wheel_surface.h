#pragma once
#include <cmath>
#include <cstdint>

namespace f12020vr::wheelsurface {
// F1 alternates the sign of a suspension change on every wheel update. With whole/held
// steps the change itself can alternate too, producing a steady force. Compare each sign
// with its own last sample, one stereo pair back. A sustained pull cancels, bumps remain,
// and half the difference cannot exceed the larger of the two magnitudes.
class Surface {
public:
    float Next(uintptr_t effect,bool phase,bool paired,uint64_t ms,float force) noexcept {
        if(!paired || !std::isfinite(force)) {
            *this={};
            return force;
        }
        const auto last=previous_[phase];
        previous_[phase]={effect,ms,force};
        // Keep a sample across a slow pair, never across a long pause (eye_step.h, MostCarried).
        if(last.effect!=effect || ms-last.ms>250) return force;
        return 0.5f*force-0.5f*last.force;
    }
private:
    struct Sample { uintptr_t effect{}; uint64_t ms{}; float force{}; };
    Sample previous_[2]{};
};

// Called once on the supported DX12 build, only if paired eye timing installed.
void Install(void (*log)(const char*,...)) noexcept;
}
