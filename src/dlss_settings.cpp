#include "dlss_settings.h"

#include <windows.h>

#include <cstring>

namespace f12020vr::dlsssettings {
namespace {
// The DLSS pass's constructor: mov qword [rbx+a8],2 (quality value 2 and RTX value 0), after mov [rbx+a0],r13.
constexpr uintptr_t ModeRva=0x14b8711;
constexpr uint8_t ModeContext[]={0x4c,0x89,0xab,0xa0,0x00,0x00,0x00};
constexpr uint8_t ModeSite[]={0x48,0xc7,0x83,0xa8,0x00,0x00,0x00,0x02,0x00,0x00,0x00};
constexpr size_t ModeValue=7; // the imm32's offset in ModeSite
// The constructor: mov dword [rbx+e8],3f99999ah (1.2), after mov [rbx+e0],r13.
constexpr uintptr_t SharpnessRva=0x14b8751;
constexpr uint8_t SharpnessContext[]={0x4c,0x89,0xab,0xe0,0x00,0x00,0x00};
constexpr uint8_t SharpnessSite[]={0xc7,0x83,0xe8,0x00,0x00,0x00,0x9a,0x99,0x99,0x3f};
constexpr size_t SharpnessValue=6;
// Feature creation: mov r8d,0bh (IsHDR | MVLowRes | DepthInverted) for "DLSS.Feature.Create.Flags", after the call
// that set "PerfQualityValue".
constexpr uintptr_t FlagsRva=0x14b759c;
constexpr uint8_t FlagsContext[]={0xe8,0x64,0x40,0x6b,0x00};
constexpr uint8_t FlagsSite[]={0x41,0xb8,0x0b,0x00,0x00,0x00};
constexpr uint8_t DoSharpening=0x20;
// The optimal settings query: call 1b6b2c0 (NGX GetF "Sharpness" into [rbx+e8]), after lea rdx,"Sharpness".
constexpr uintptr_t QueryRva=0x12901e0;
constexpr uint8_t QueryContext[]={0x48,0x8d,0x15,0x20,0x75,0xf8,0x00};
constexpr uint8_t QuerySite[]={0xe8,0xdb,0xb0,0x8d,0x00};
constexpr uint8_t Nop5[]={0x0f,0x1f,0x44,0x00,0x00};

uintptr_t base{};

size_t imageSize{};

// Within the loaded image (another executable may be far smaller), then the same bytes.
bool Same(uintptr_t rva,const uint8_t* bytes,size_t size) noexcept {
    return rva+size<=imageSize && !std::memcmp(reinterpret_cast<const void*>(base+rva),bytes,size);
}
bool Matches(uintptr_t rva,const uint8_t* context,size_t contextSize,const uint8_t* site,size_t size) noexcept {
    return Same(rva-contextSize,context,contextSize) && Same(rva,site,size);
}

bool Write(uintptr_t rva,const void* bytes,size_t size) noexcept {
    auto* target=reinterpret_cast<uint8_t*>(base+rva);
    DWORD old{};
    if(!VirtualProtect(target,size,PAGE_EXECUTE_READWRITE,&old)) return false;
    std::memcpy(target,bytes,size);
    DWORD ignored{};
    VirtualProtect(target,size,old,&ignored);
    FlushInstructionCache(GetCurrentProcess(),target,size);
    return true;
}

bool Read(const char* name,char* text,DWORD size) noexcept {
    const DWORD length=GetEnvironmentVariableA(name,text,size);
    return length && length<size;
}

const char* Name(Mode mode) noexcept {
    switch(mode) {
    case Mode::Performance: return "Performance";
    case Mode::Balanced: return "Balanced";
    case Mode::Quality: return "Quality";
    case Mode::UltraPerformance: return "Ultra Performance";
    }
    return "?";
}

// The environment's choice; false (and why, in error) when a variable is unreadable.
bool Load(Choice& choice,const char*& error) noexcept {
    char text[64]{};
    if(Read("F12020VR_DLSS_MODE",text,sizeof(text)) && !ParseMode(text,choice.mode)) { error="F12020VR_DLSS_MODE"; return false; }
    if(Read("F12020VR_DLSS_SHARPNESS",text,sizeof(text)) && !ParseSharpness(text,choice.sharpness)) { error="F12020VR_DLSS_SHARPNESS"; return false; }
    return true;
}
}

bool ParseMode(const char* text,Mode& mode) noexcept {
    if(!text) return false;
    struct Entry { const char* name; Mode mode; };
    static constexpr Entry Entries[]={{"quality",Mode::Quality},{"balanced",Mode::Balanced},{"performance",Mode::Performance},{"ultra_performance",Mode::UltraPerformance}};
    for(const auto& entry:Entries)
        if(!std::strcmp(text,entry.name)) { mode=entry.mode; return true; }
    return false;
}

bool ParseSharpness(const char* text,unsigned& sharpness) noexcept {
    if(!text || !*text || std::strlen(text)>3) return false;
    unsigned value{};
    for(const char* c=text;*c;++c) {
        if(*c<'0' || *c>'9') return false;
        value=value*10+unsigned(*c-'0');
    }
    if(value>100) return false;
    sharpness=value;
    return true;
}

bool Requested() noexcept {
    char text[8]{};
    return GetEnvironmentVariableA("F12020VR_DLSS_MODE",text,sizeof(text)) || GetEnvironmentVariableA("F12020VR_DLSS_SHARPNESS",text,sizeof(text));
}

bool Install(Logger log) noexcept {
    try {
        Choice choice;
        const char* error{};
        if(!Load(choice,error)) { if(log) log("DLSS settings: unreadable %s; DLSS stays as F1 2020 has it",error); return false; }
        if(choice==Choice{}) return true; // Quality without sharpening: the game's own
        base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
        const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        imageSize=reinterpret_cast<const IMAGE_NT_HEADERS*>(base+dos->e_lfanew)->OptionalHeader.SizeOfImage;
        const bool sharpen=choice.sharpness>0;
        // Every site first: all of them change, or none.
        if(!Matches(ModeRva,ModeContext,sizeof(ModeContext),ModeSite,sizeof(ModeSite)) ||
           (sharpen && (!Matches(SharpnessRva,SharpnessContext,sizeof(SharpnessContext),SharpnessSite,sizeof(SharpnessSite)) ||
                        !Matches(FlagsRva,FlagsContext,sizeof(FlagsContext),FlagsSite,sizeof(FlagsSite)) ||
                        !Matches(QueryRva,QueryContext,sizeof(QueryContext),QuerySite,sizeof(QuerySite))))) {
            if(log) log("DLSS settings: unexpected code; DLSS stays as F1 2020 has it");
            return false;
        }
        bool written=true;
        if(choice.mode!=Mode::Quality) {
            const auto value=static_cast<uint32_t>(choice.mode);
            written=Write(ModeRva+ModeValue,&value,sizeof(value));
        }
        if(written && sharpen) {
            const float sharpness=float(choice.sharpness)/100.f;
            const uint8_t flags=FlagsSite[2]|DoSharpening;
            written=Write(SharpnessRva+SharpnessValue,&sharpness,sizeof(sharpness)) && Write(FlagsRva+2,&flags,1) && Write(QueryRva,Nop5,sizeof(Nop5));
        }
        if(log) {
            if(written && sharpen) log("DLSS settings: mode %s (quality value %u), sharpening %u%%",Name(choice.mode),unsigned(choice.mode),choice.sharpness);
            else if(written) log("DLSS settings: mode %s (quality value %u), sharpening off",Name(choice.mode),unsigned(choice.mode));
            else log("DLSS settings: VirtualProtect %lu; DLSS may be partly changed",GetLastError());
        }
        return written;
    } catch(...) {
        return false;
    }
}
}
