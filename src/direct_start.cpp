#include "direct_start.h"
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <mutex>

namespace f12020vr::directstart {
namespace {
// F1_2020_dx12.exe (SHA-256 5fd6ac64…): the end of GameModeBenchmark::onSessionEnter's flag call, from the setup of
// its arguments (mov r9d,7; mov rcx,rdi; movzx ebx,[rax+3a]; lea r8d,[r9-6]; movzx edx,bl) to the call itself.
constexpr uintptr_t CallSite=0xe07590;
constexpr uint8_t Context[]={0x41,0xb9,0x07,0x00,0x00,0x00,0x48,0x8b,0xcf,0x0f,0xb6,0x58,0x3a,0x45,0x8d,0x41,0xfa,0x0f,0xb6,0xd3};
constexpr uint8_t Call[]={0xe8,0x8b,0x46,0x43,0x00}; // call 123bc20 (setControllerFlag)
constexpr uint8_t Nop5[]={0x0f,0x1f,0x44,0x00,0x00};

bool Flag(const wchar_t* name) noexcept {
    wchar_t value[8]{};
    return GetEnvironmentVariableW(name,value,8)==1 && value[0]==L'1';
}
}

bool Requested() noexcept { return Flag(L"F12020VR_DIRECT_START") || Flag(L"F12020VR_RESEARCH_DIRECT_START"); }

bool Install(Logger log) noexcept {
    static std::once_flag once;
    static bool installed{};
    try {
        std::call_once(once,[&] {
            auto* site=reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr))+CallSite;
            if(std::memcmp(site-sizeof(Context),Context,sizeof(Context)) || std::memcmp(site,Call,sizeof(Call))) {
                if(log) log("Direct start: unexpected code at RVA %llx; the benchmark start stays AI-driven",static_cast<unsigned long long>(CallSite));
                return;
            }
            DWORD old{};
            if(!VirtualProtect(site,sizeof(Nop5),PAGE_EXECUTE_READWRITE,&old)) {
                if(log) log("Direct start: VirtualProtect %lu; the benchmark start stays AI-driven",GetLastError());
                return;
            }
            std::memcpy(site,Nop5,sizeof(Nop5));
            DWORD ignored{};
            VirtualProtect(site,sizeof(Nop5),old,&ignored);
            FlushInstructionCache(GetCurrentProcess(),site,sizeof(Nop5));
            installed=true;
            if(log) log("Direct start: the benchmark start leaves the followed car to the player (BENCHMARK controller flag not set)");
        });
    } catch(...) { }
    return installed;
}
}
