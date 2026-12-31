#include "wheel_surface.h"
#include "eye_time.h"
#include <windows.h>
#include <MinHook.h>
#include <cstring>

extern "C" void* f12020vrRealSurface=nullptr;
extern "C" void f12020vrSurfaceThunk();

namespace f12020vr::wheelsurface {
namespace {
// F1_2020_dx12.exe 5fd6ac64..., docs/research/g25-steering-2026-12-30.md. The wheel
// surface effect reads its owner at +38h, alternates the sign (bit 1 at +b20h) and
// sums the four weighted suspension changes. Intervene before the mask and store,
// upstream of the mix with tyre alignment, damper and other effects.
constexpr uintptr_t Owner=0x1978984,Sign=0x1978b0d,Hook=0x1978b4e,DirectInput=0x2282540,Send=0x1980990;
constexpr uint8_t OwnerBytes[]={0x48,0x8b,0x69,0x38,0x48,0x8b,0xda,0x44,0x0f,0x29,0x4c,0x24,0x30,0x48,0x8b,0xf9};
constexpr uint8_t SignBytes[]={
    0xa8,0x01,0x74,0x09,0x0f,0x28,0x05,0x88,0x2a,0x91,0x00,0xeb,0x07,0x0f,0x28,0x05,
    0x0f,0x34,0x91,0x00,0x0f,0x29,0x44,0x24,0x20,0xf6,0xd0,0x0f,0x10,0x01,0x02,0xc0,
    0x32,0xc2,0x0f,0x59,0xd4,0x24,0x02,0x32,0xc2,0x0f,0x11,0x9f,0x10,0x0b,0x00,0x00,
    0x88,0x87,0x20,0x0b,0x00,0x00,0x0f,0x59,0xc2,0xf2,0x0f,0x7c,0xc0,0xf2,0x0f,0x7c,
    0xc0,0x0f,0x54,0x47,0x40,0x0f,0x11,0x03};
static_assert(Sign+sizeof(SignBytes)==Hook+7);
uintptr_t directInputTable{};
}

extern "C" float f12020vrSurfaceForce(float force,uintptr_t effect,uintptr_t deviceTable,unsigned flags) noexcept {
    if(deviceTable!=directInputTable) return force;
    thread_local Surface surface;
    return surface.Next(effect,(flags&2)!=0,(eyetime::Recent()&3)!=0,GetTickCount64(),force);
}

void Install(void (*log)(const char*,...)) noexcept {
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if(std::memcmp(reinterpret_cast<void*>(base+Owner),OwnerBytes,sizeof(OwnerBytes)) ||
       std::memcmp(reinterpret_cast<void*>(base+Sign),SignBytes,sizeof(SignBytes)) ||
       *reinterpret_cast<const uintptr_t*>(base+DirectInput+0x28)!=base+Send) {
        if(log) log("Wheel surface: unexpected game code, keeping original force feedback");
        return;
    }
    directInputTable=base+DirectInput;
    const auto init=MH_Initialize();
    const auto target=reinterpret_cast<void*>(base+Hook);
    const auto created=(init==MH_OK || init==MH_ERROR_ALREADY_INITIALIZED) ?
        MH_CreateHook(target,reinterpret_cast<void*>(&f12020vrSurfaceThunk),&f12020vrRealSurface) : init;
    const auto enabled=created==MH_OK ? MH_EnableHook(target) : created;
    if(log) log("Wheel surface: balance DirectInput road forces during paired steps, hook=%d",enabled);
}
}
