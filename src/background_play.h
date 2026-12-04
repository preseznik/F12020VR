#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

// Keeps F1 2020 running and driveable when its window loses focus (alt+tab, the headset software, a lab run in the
// background). F1_2020_dx12.exe build 6711724 tells its subscribers of event 0xc (the window focus, 17edaf0 from
// NeWindowWin::setOnFocus on WM_SETFOCUS / WM_KILLFOCUS); background play changes two of them on focus loss
// (docs/research/background-play.md):
// - Pause: e348e0 ("*** LOSING FOCUS ***") posts interrupt 8 to the game's InterruptQueue (the pause menu), sets a
//   global inactive flag, changes window mode and mutes audio. One jump at e34977, the first instruction of that
//   branch, goes straight to the function's own epilogue at e34aea, skipping the branch's reference to the queue and
//   its release together. Same idea as DIRT3VR, DiRT2VR and GRID2VR's background play.
// - Input: the input system's handler 1820de0 copies the focus into [this+78h], and the game takes no input from any
//   device while it is 0 (ProJict 96d8a50c: a focus loss left the car without control). The store at 1820e22 becomes
//   a store of 1. The game's own smoke test setting (Testing.EnableSmokeTest) skips both handlers the same way.
// Focus gain is unchanged.
namespace f12020vr::backgroundplay {
struct Site { uintptr_t contextRva; const uint8_t* context; size_t contextSize; uintptr_t rva; const uint8_t* original; const uint8_t* replacement; size_t size;
              uintptr_t targetRva; const uint8_t* target; size_t targetSize; };

inline constexpr uintptr_t ContextRva=0xe3496c; // test bl,bl; mov rbx,rax; jne e34a48 (focus gained)
inline constexpr uint8_t Context[]{0x84,0xdb,0x48,0x8b,0xd8,0x0f,0x85,0xd1,0x00,0x00,0x00};
inline constexpr uintptr_t SiteRva=0xe34977;    // test rax,rax; je e34985
inline constexpr uint8_t Original[]{0x48,0x85,0xc0,0x74,0x09};
inline constexpr uint8_t Replacement[]{0xe9,0x6e,0x01,0x00,0x00}; // jmp e34aea
inline constexpr uintptr_t TargetRva=0xe34aea;  // mov rdi,[rsp+58h]; mov rbx,[rsp+60h]: the epilogue
inline constexpr uint8_t Target[]{0x48,0x8b,0x7c,0x24,0x58,0x48,0x8b,0x5c,0x24,0x60};
static_assert(SiteRva+5+0x16e==TargetRva && sizeof(Original)==sizeof(Replacement));

// The input system's focus handler 1820de0 (this, event), whole: unless Testing.EnableSmokeTest,
// [this+78h] = [event+10h] (the focus).
inline constexpr uintptr_t InputHandlerRva=0x1820de0;
inline constexpr uint8_t InputHandler[]{
    0x48,0x89,0x5c,0x24,0x10,0x57,0x48,0x83,0xec,0x20,0x48,0x8b,0x41,0x10,0x48,0x8b,0xfa,0x48,0x8b,0xd9,0x48,0x85,0xc0,0x74,
    0x29,0x48,0x8b,0x48,0x20,0x48,0x85,0xc9,0x74,0x20,0x45,0x33,0xc9,0xc6,0x44,0x24,0x30,0x00,0x4c,0x8d,0x44,0x24,0x30,0x48,
    0x8d,0x15,0xca,0x75,0x8b,0x00,0xe8,0x65,0x15,0xb9,0xff,0x80,0x7c,0x24,0x30,0x00,0x75,0x07,0x0f,0xb6,0x47,0x10,0x88,0x43,
    0x78,0x48,0x8b,0x5c,0x24,0x38,0x33,0xc0,0x48,0x83,0xc4,0x20,0x5f,0xc3};
inline constexpr uintptr_t InputSiteRva=0x1820e22;  // movzx eax,byte ptr [rdi+10h]; mov [rbx+78h],al
inline constexpr uint8_t InputOriginal[]{0x0f,0xb6,0x47,0x10,0x88,0x43,0x78};
inline constexpr uint8_t InputReplacement[]{0xc6,0x43,0x78,0x01,0x0f,0x1f,0x00}; // mov byte ptr [rbx+78h],1; nop
static_assert(sizeof(InputOriginal)==sizeof(InputReplacement) && InputSiteRva-InputHandlerRva==0x42 && sizeof(InputHandler)==0x56);

inline constexpr Site Sites[]{
    {ContextRva,Context,sizeof(Context),SiteRva,Original,Replacement,sizeof(Original),TargetRva,Target,sizeof(Target)},
    {InputHandlerRva,InputHandler,sizeof(InputHandler),InputSiteRva,InputOriginal,InputReplacement,sizeof(InputOriginal),0,nullptr,0}};

inline bool SiteMatches(const uint8_t* image,const Site& site) {
    return std::memcmp(image+site.contextRva,site.context,site.contextSize)==0 && std::memcmp(image+site.rva,site.original,site.size)==0 &&
           (!site.target || std::memcmp(image+site.targetRva,site.target,site.targetSize)==0);
}
inline bool SitesMatch(const uint8_t* image) {
    for(const auto& site:Sites) if(!SiteMatches(image,site)) return false;
    return true;
}

bool Requested() noexcept;
// Applies both changes to the running supported executable once, all or nothing; leaves the code unchanged when a
// byte differs or the memory protection cannot be handled.
bool Install(void (*log)(const char*,...)) noexcept;
}
