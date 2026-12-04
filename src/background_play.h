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
// - Force feedback: RacingFFBSubSystem's handler 19834b0 sets [this+2b1h] (its per-frame update 19829c0 then sends no
//   forces) and clears every effect (1984370) (ProJict 9fa145c7). The flag becomes a store of 0 and the loss branch
//   jumps to the handler's own epilogue, after its FFB_DEBUG message.
// And outside event 0xc, Windows itself: the game opens wheels and other DirectInput game controllers exclusive and
// foreground (13d9747, SetCooperativeLevel 5), so DirectInput unacquires them, input and force feedback, whenever the
// window loses the foreground. They become exclusive and background (9); force feedback still needs exclusive access.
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

// RacingFFBSubSystem's focus handler 19834b0 (this, event), whole: [this+2b1h] = !focus; on loss "Focus loss!"
// (FFB_DEBUG), [this+2b0h] = 1 and clearFFBEffects (1984370); on gain "Focus regained!", [this+2b0h] = 0 and
// resumeFFBEffects (1984460).
inline constexpr uintptr_t FfbHandlerRva=0x19834b0;
inline constexpr uint8_t FfbHandler[]{
    0x48,0x89,0x5c,0x24,0x08,0x57,0x48,0x83,0xec,0x20,0x80,0x7a,0x10,0x00,0x48,0x8b,0xf9,0x48,0x8b,0xda,0x0f,0x94,0xc0,0x88,
    0x81,0xb1,0x02,0x00,0x00,0xb9,0x89,0x34,0x9b,0xd2,0xe8,0x79,0x23,0x8a,0xfe,0x80,0x7b,0x10,0x00,0x75,0x33,0x84,0xc0,0x74,
    0x13,0x48,0x8d,0x15,0xf8,0xaf,0x8f,0x00,0x48,0x8d,0x0d,0xd1,0xc6,0x78,0x00,0xe8,0x0c,0x24,0x8a,0xfe,0x48,0x8b,0xcf,0xc6,
    0x87,0xb0,0x02,0x00,0x00,0x01,0xe8,0x6d,0x0e,0x00,0x00,0x33,0xc0,0x48,0x8b,0x5c,0x24,0x30,0x48,0x83,0xc4,0x20,0x5f,0xc3,
    0x84,0xc0,0x74,0x13,0x48,0x8d,0x15,0xd5,0xad,0x8f,0x00,0x48,0x8d,0x0d,0x9e,0xc6,0x78,0x00,0xe8,0xd9,0x23,0x8a,0xfe,0x48,
    0x8b,0xcf,0xc6,0x87,0xb0,0x02,0x00,0x00,0x00,0xe8,0x2a,0x0f,0x00,0x00,0x48,0x8b,0x5c,0x24,0x30,0x33,0xc0,0x48,0x83,0xc4,
    0x20,0x5f,0xc3};
inline constexpr uintptr_t FfbFlagRva=0x19834c4;     // sete al (then mov [rcx+2b1h],al)
inline constexpr uint8_t FfbFlagOriginal[]{0x0f,0x94,0xc0};
inline constexpr uint8_t FfbFlagReplacement[]{0x31,0xc0,0x90}; // xor eax,eax; nop: [this+2b1h] = 0
inline constexpr uintptr_t FfbLossRva=0x19834f4;     // mov rcx,rdi; mov byte ptr [rdi+2b0h],1; call 1984370
inline constexpr uint8_t FfbLossOriginal[]{0x48,0x8b};
inline constexpr uint8_t FfbLossReplacement[]{0xeb,0x0d};      // jmp 1983503: xor eax,eax and the epilogue
inline constexpr uintptr_t FfbEpilogueRva=0x1983503;
static_assert(sizeof(FfbHandler)==0x93 && FfbFlagRva-FfbHandlerRva==0x14 && FfbLossRva-FfbHandlerRva==0x44 &&
              FfbLossRva+2+0x0d==FfbEpilogueRva && FfbEpilogueRva-FfbHandlerRva==0x53);

// The DirectInput game controller setup in 13d96e0: SetDataFormat(c_dfDIJoystick2), then SetCooperativeLevel(hwnd, 5).
inline constexpr uintptr_t DirectInputContextRva=0x13d971b;
inline constexpr uint8_t DirectInputContext[]{
    0x48,0x8b,0x0f,0x48,0x8d,0x15,0x23,0x10,0x92,0x00,0x48,0x8b,0x01,0xff,0x50,0x58,0x3d,0x57,0x00,0x07,0x80,0x0f,0x84,0x6b,
    0x02,0x00,0x00,0x85,0xc0,0x74,0x0a,0xbb,0x58,0x00,0x00,0x00,0xe9,0x62,0x02,0x00,0x00,0x48,0x8b,0x0f,0x41,0xb8,0x05,0x00,
    0x00,0x00,0x48,0x8b,0x57,0x18,0x48,0x8b,0x01,0xff,0x50,0x68,0x3d,0x06,0x00,0x07,0x80};
inline constexpr uintptr_t DirectInputSiteRva=0x13d9747;  // mov r8d,5: DISCL_EXCLUSIVE | DISCL_FOREGROUND
inline constexpr uint8_t DirectInputOriginal[]{0x41,0xb8,0x05,0x00,0x00,0x00};
inline constexpr uint8_t DirectInputReplacement[]{0x41,0xb8,0x09,0x00,0x00,0x00}; // DISCL_EXCLUSIVE | DISCL_BACKGROUND
static_assert(sizeof(DirectInputContext)==0x41 && DirectInputSiteRva-DirectInputContextRva==0x2c);

inline constexpr Site Sites[]{
    {ContextRva,Context,sizeof(Context),SiteRva,Original,Replacement,sizeof(Original),TargetRva,Target,sizeof(Target)},
    {InputHandlerRva,InputHandler,sizeof(InputHandler),InputSiteRva,InputOriginal,InputReplacement,sizeof(InputOriginal),0,nullptr,0},
    {FfbHandlerRva,FfbHandler,sizeof(FfbHandler),FfbFlagRva,FfbFlagOriginal,FfbFlagReplacement,sizeof(FfbFlagOriginal),0,nullptr,0},
    {FfbHandlerRva,FfbHandler,sizeof(FfbHandler),FfbLossRva,FfbLossOriginal,FfbLossReplacement,sizeof(FfbLossOriginal),0,nullptr,0},
    {DirectInputContextRva,DirectInputContext,sizeof(DirectInputContext),DirectInputSiteRva,DirectInputOriginal,DirectInputReplacement,
     sizeof(DirectInputOriginal),0,nullptr,0}};

inline bool SiteMatches(const uint8_t* image,const Site& site) {
    return std::memcmp(image+site.contextRva,site.context,site.contextSize)==0 && std::memcmp(image+site.rva,site.original,site.size)==0 &&
           (!site.target || std::memcmp(image+site.targetRva,site.target,site.targetSize)==0);
}
inline bool SitesMatch(const uint8_t* image) {
    for(const auto& site:Sites) if(!SiteMatches(image,site)) return false;
    return true;
}

bool Requested() noexcept;
// Applies every change to the running supported executable once, all or nothing; leaves the code unchanged when a
// byte differs or the memory protection cannot be handled.
bool Install(void (*log)(const char*,...)) noexcept;
}
