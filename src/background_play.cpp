#include "background_play.h"
#include <windows.h>
#include <mutex>

// After DIRT3VR src/background_play.cpp (0bb2fdf): the same install, verify and roll back; F1 2020's own bytes.
namespace f12020vr::backgroundplay {
bool Requested() noexcept {
    wchar_t value[8]{};
    return GetEnvironmentVariableW(L"F12020VR_BACKGROUND_PLAY",value,8)==1 && value[0]==L'1';
}

bool Install(void (*log)(const char*,...)) noexcept {
    static std::once_flag once;
    static bool installed{};
    try {
        std::call_once(once,[log] {
            auto* image=reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
            if(!SitesMatch(image)) { log("Background play refused: focus-loss bytes differ; the game pauses on focus loss as usual"); return; }
            auto* site=image+SiteRva;
            DWORD protection{};
            if(!VirtualProtect(site,sizeof(Replacement),PAGE_EXECUTE_READWRITE,&protection)) { log("Background play refused: VirtualProtect failed"); return; }
            std::memcpy(site,Replacement,sizeof(Replacement));
            DWORD ignored{};
            const bool flushed=FlushInstructionCache(GetCurrentProcess(),site,sizeof(Replacement))!=FALSE;
            const bool restored=VirtualProtect(site,sizeof(Replacement),protection,&ignored)!=FALSE;
            if(!flushed || !restored) {
                // A failed install must not leave a partial behaviour change behind.
                if(VirtualProtect(site,sizeof(Original),PAGE_EXECUTE_READWRITE,&ignored)) {
                    std::memcpy(site,Original,sizeof(Original));
                    FlushInstructionCache(GetCurrentProcess(),site,sizeof(Original));
                    VirtualProtect(site,sizeof(Original),protection,&ignored);
                }
                log("Background play refused: flush=%u protection_restored=%u; original code kept",unsigned(flushed),unsigned(restored));
                return;
            }
            installed=true;
            log("Background play: focus loss no longer pauses, mutes or changes the window (e34977 -> e34aea); focus gain unchanged");
        });
    } catch(...) { }
    return installed;
}
}
