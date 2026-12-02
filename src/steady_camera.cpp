#include "steady_camera.h"
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <mutex>

namespace f12020vr::steadycamera {
namespace {
// F1_2020_dx12.exe (SHA-256 5fd6ac64…): each modifier's vtable slot (RVA in .rdata) and the apply it holds.
struct Modifier { const char* name; uintptr_t slot,apply; };
constexpr Modifier Modifiers[]={
    {"AccelerationDecelerationForces (onboard)",0x226c640,0x18b9bf0},
    {"AccelerationDecelerationForces (chase)",0x226cf50,0x18c0730},
    {"AngularVelocityBasedPitchLag",0x226c920,0x18ba0b0},
    {"AngularVelocityBasedYawLag",0x226d240,0x18ba2e0},
    {"CorneringRoll",0x226dea8,0x18bcc70},
    {"CorneringLookToApex",0x226d860,0x18bc850},
    {"SpeedBasedLag",0x226da50,0x18c3a40},
    {"CollisionBasedShake",0x226d318,0x18bc3f0},
    {"SpeedBasedShake",0x226bf40,0x18c3f80},
    {"SurfaceBasedShake",0x226e280,0x18c4270},
    {"WheelLateralSlipBasedShake",0x226bd68,0x18c6470},
    {"WheelLockupBasedShake",0x226c500,0x18c67a0},
    {"WheelSpinBasedShake",0x226d068,0x18c6bb0},
};
// The game's own `xor eax,eax; ret` (one of its default vtable entries).
constexpr uintptr_t ReturnZero=0xc65b0;
constexpr uint8_t ReturnZeroBytes[]={0x33,0xc0,0xc3};

bool Flag(const wchar_t* name) noexcept {
    wchar_t value[8]{};
    return GetEnvironmentVariableW(name,value,8)==1 && value[0]==L'1';
}

bool WriteSlot(uintptr_t address,uintptr_t value) noexcept {
    DWORD old{};
    if(!VirtualProtect(reinterpret_cast<void*>(address),sizeof(uintptr_t),PAGE_READWRITE,&old)) return false;
    // One aligned 8-byte exchange: a game thread reading the slot meanwhile sees the old or the new pointer.
    InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(address),reinterpret_cast<PVOID>(value));
    DWORD ignored{};
    VirtualProtect(reinterpret_cast<void*>(address),sizeof(uintptr_t),old,&ignored);
    return true;
}
}

bool Requested() noexcept { return Flag(L"F12020VR_STEADY_CAMERA"); }

unsigned Install(Logger log) noexcept {
    static std::once_flag once;
    static unsigned off{};
    try {
        std::call_once(once,[&] {
            const auto module=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
            if(std::memcmp(reinterpret_cast<const void*>(module+ReturnZero),ReturnZeroBytes,sizeof(ReturnZeroBytes))) {
                if(log) log("Steady camera: unexpected code at RVA %llx; the game's camera modifiers stay on",static_cast<unsigned long long>(ReturnZero));
                return;
            }
            for(const auto& modifier:Modifiers) {
                const auto held=*reinterpret_cast<const uintptr_t*>(module+modifier.slot);
                if(held!=module+modifier.apply) {
                    if(log) log("Steady camera: vtable slot %llx holds RVA %llx, not %llx (%s); the game's camera modifiers stay on",
                                static_cast<unsigned long long>(modifier.slot),static_cast<unsigned long long>(held-module),
                                static_cast<unsigned long long>(modifier.apply),modifier.name);
                    return;
                }
            }
            for(const auto& modifier:Modifiers) {
                if(WriteSlot(module+modifier.slot,module+ReturnZero)) ++off;
                else if(log) log("Steady camera: %s stays on (VirtualProtect %lu)",modifier.name,GetLastError());
            }
            if(log) log("Steady camera: %u of %u camera modifiers off (G-force push and tilt, rotation lag, cornering roll, look to apex, speed lag, shakes)",
                        off,unsigned(std::size(Modifiers)));
        });
    } catch(...) { }
    return off;
}
}
