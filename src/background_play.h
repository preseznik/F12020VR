#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

// Keeps F1 2020 running when its window loses focus (alt+tab, the headset software, a lab run in the background).
// F1_2020_dx12.exe build 6711724, focus handler e348e0 ("*** LOSING FOCUS ***"): on focus loss it posts interrupt 8
// to the game's InterruptQueue (the pause menu), sets a global inactive flag, changes window mode and mutes audio.
// One jump at e34977, the first instruction of that branch, goes straight to the function's own epilogue at e34aea,
// skipping the branch's reference to the queue and its release together. Focus gain is unchanged. Same idea as
// DIRT3VR, DiRT2VR and GRID2VR's background play (docs/research/background-play.md).
namespace f12020vr::backgroundplay {
inline constexpr uintptr_t ContextRva=0xe3496c; // test bl,bl; mov rbx,rax; jne e34a48 (focus gained)
inline constexpr uint8_t Context[]{0x84,0xdb,0x48,0x8b,0xd8,0x0f,0x85,0xd1,0x00,0x00,0x00};
inline constexpr uintptr_t SiteRva=0xe34977;    // test rax,rax; je e34985
inline constexpr uint8_t Original[]{0x48,0x85,0xc0,0x74,0x09};
inline constexpr uint8_t Replacement[]{0xe9,0x6e,0x01,0x00,0x00}; // jmp e34aea
inline constexpr uintptr_t TargetRva=0xe34aea;  // mov rdi,[rsp+58h]; mov rbx,[rsp+60h]: the epilogue
inline constexpr uint8_t Target[]{0x48,0x8b,0x7c,0x24,0x58,0x48,0x8b,0x5c,0x24,0x60};
static_assert(SiteRva+5+0x16e==TargetRva && sizeof(Original)==sizeof(Replacement));

inline bool SitesMatch(const uint8_t* image) {
    return std::memcmp(image+ContextRva,Context,sizeof(Context))==0 && std::memcmp(image+SiteRva,Original,sizeof(Original))==0 &&
           std::memcmp(image+TargetRva,Target,sizeof(Target))==0;
}

bool Requested() noexcept;
// Applies the jump to the running supported executable once; leaves the code unchanged when a byte differs or the
// memory protection cannot be handled.
bool Install(void (*log)(const char*,...)) noexcept;
}
