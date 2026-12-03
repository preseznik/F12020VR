#include "cockpit_wheel.h"
#include <windows.h>
#include <MinHook.h>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <mutex>

// The thunk (cockpit_wheel_x64.asm) computes the phase from the car's steering times this scale (the real wheel's
// rotation / 360: its turn per unit of steering as a share of the game's 180°) and jumps on into MinHook's trampoline.
extern "C" float f12020vrWheelScale=1.0f;
extern "C" void* f12020vrRealSteeringPhase=nullptr;
extern "C" void f12020vrSteeringPhaseThunk();

namespace f12020vr::cockpitwheel {
namespace {
// F1_2020_dx12.exe (SHA-256 5fd6ac64…), the steering clip setter 16a570(car), from its entry to the call that sets the
// cockpit steering slot's time (docs/research/cockpit-wheel.md):
//   speed = [car+1258] ? 1 : max(1 - [car+f4c] * 0.0072, 0.7)
//   phase = [car+125a] ? 0.5 - 0.5 * speed * [car+f60] : 0.5        (xmm6; [car+f60] the steering, -1..1, +1 left;
//           [car+125a] the steering animation on, from [[car+1a60]+62d], set in 166d70)
//   16a480(car, car+598, phase); 16e990(_, car+1350, phase)          (the slot's time: its clip range times phase)
// The hook replaces the phase at 16a5d6 (lea rdx,[rcx+598h]; rbx = rcx = car), before both calls.
constexpr uintptr_t SetterRva=0x16a570,HookRva=0x16a5d6;
constexpr uint8_t Setter[]={
    0x48,0x89,0x5c,0x24,0x08,0x57,0x48,0x83,0xec,0x30,0x80,0xb9,0x58,0x12,0x00,0x00,0x00,0x48,0x8b,0xd9,
    0xf3,0x0f,0x10,0x0d,0x48,0xe8,0x11,0x02,0x0f,0x29,0x74,0x24,0x20,0x75,0x1c,0xf3,0x0f,0x10,0x81,0x4c,
    0x0f,0x00,0x00,0xf3,0x0f,0x59,0x05,0xbd,0xe3,0x11,0x02,0xf3,0x0f,0x5c,0xc8,0xf3,0x0f,0x5f,0x0d,0x1d,
    0xe7,0x11,0x02,0x80,0xb9,0x5a,0x12,0x00,0x00,0x00,0xf3,0x0f,0x10,0x05,0x92,0xe6,0x11,0x02,0xf3,0x0f,
    0x59,0x89,0x60,0x0f,0x00,0x00,0x0f,0x28,0xf0,0xf3,0x0f,0x59,0xc8,0xf3,0x0f,0x5c,0xf1,0x75,0x03,0x0f,
    0x28,0xf0,0x48,0x8d,0x91,0x98,0x05,0x00,0x00,0x0f,0x28,0xd6,0xe8,0x9b,0xfe,0xff,0xff,0x0f,0x28,0xd6,
    0x48,0x8d,0x93,0x50,0x13,0x00,0x00,0xe8,0x9c,0x43,0x00,0x00};
static_assert(HookRva-SetterRva==0x66 && sizeof(Setter)==0x84);
// The constants it reads, as their bits: 0.5 (the centre phase and the half turn), 1.0, about 0.0072 (not the nearest
// float to it) and 0.7 (the reduction at speed).
struct Constant { uintptr_t rva; uint32_t bits; };
constexpr Constant Constants[]={{0x2288c50,0x3f000000},{0x2288dd4,0x3f800000},{0x2288960,0x3bebedfc},{0x2288ccc,0x3f333333}};
// The thunk reads [car+f60] (the steering) and [car+125a] (the game's steering animation on) itself.
constexpr int MinRotation=180,MaxRotation=2520;
}

int RequestedRotation() noexcept {
    wchar_t value[16]{};
    const auto length=GetEnvironmentVariableW(L"F12020VR_WHEEL_ROTATION",value,16);
    if(!length || length>=16) return 0;
    wchar_t* end{};
    const long rotation=std::wcstol(value,&end,10);
    return end && *end==0 && rotation>=MinRotation && rotation<=MaxRotation ? static_cast<int>(rotation) : 0;
}

void Install(int rotation,Logger log) noexcept {
    static std::once_flag once;
    try {
        std::call_once(once,[&] {
            const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
            if(rotation<MinRotation || rotation>MaxRotation) return;
            bool same=!std::memcmp(reinterpret_cast<const void*>(base+SetterRva),Setter,sizeof(Setter));
            for(const auto& constant:Constants) same=same && *reinterpret_cast<const uint32_t*>(base+constant.rva)==constant.bits;
            if(!same) { if(log) log("Cockpit wheel: unexpected code at RVA %llx; the game's own wheel",static_cast<unsigned long long>(SetterRva)); return; }
            f12020vrWheelScale=static_cast<float>(rotation)/360.0f;
            const auto initialized=MH_Initialize();
            if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { if(log) log("Cockpit wheel: MinHook=%d; the game's own wheel",initialized); return; }
            auto* target=reinterpret_cast<void*>(base+HookRva);
            const auto created=MH_CreateHook(target,reinterpret_cast<void*>(&f12020vrSteeringPhaseThunk),&f12020vrRealSteeringPhase);
            const auto enabled=created==MH_OK ? MH_EnableHook(target) : created;
            if(log) log("Cockpit wheel: Follow for a %d degree wheel (%.3f of the game's turn per unit of steering); hook create=%d enable=%d",
                        rotation,static_cast<double>(f12020vrWheelScale),created,enabled);
        });
    } catch(...) { }
}
}

