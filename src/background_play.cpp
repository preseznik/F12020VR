#include "background_play.h"
#include <windows.h>
#include <iterator>
#include <mutex>

// After DIRT3VR src/background_play.cpp (0bb2fdf): the same install, verify and roll back; F1 2020's own bytes.
namespace f12020vr::backgroundplay {
namespace {
// Writes bytes into the image's code; false (with the protection put back where possible) when it cannot.
bool Write(uint8_t* at,const uint8_t* bytes,size_t size,unsigned& flushed,unsigned& restored) noexcept {
    DWORD protection{};
    if(!VirtualProtect(at,size,PAGE_EXECUTE_READWRITE,&protection)) { flushed=restored=0; return false; }
    std::memcpy(at,bytes,size);
    DWORD ignored{};
    flushed=FlushInstructionCache(GetCurrentProcess(),at,size)!=FALSE;
    restored=VirtualProtect(at,size,protection,&ignored)!=FALSE;
    return flushed && restored;
}
}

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
            if(!SitesMatch(image)) {
                log("Background play refused: focus-loss bytes differ; the game pauses and stops input and force feedback on focus loss as usual");
                return;
            }
            size_t written=0;
            unsigned flushed=1,restored=1;
            for(const auto& site:Sites) {
                if(!Write(image+site.rva,site.replacement,site.size,flushed,restored)) break;
                ++written;
            }
            if(written<std::size(Sites)) {
                // A failed install must not leave a partial behaviour change behind: every site gets its original back.
                unsigned ignoredFlush{},ignoredRestore{};
                for(size_t i=0;i<=written && i<std::size(Sites);++i) Write(image+Sites[i].rva,Sites[i].original,Sites[i].size,ignoredFlush,ignoredRestore);
                log("Background play refused: site %u flush=%u protection_restored=%u; original code kept",unsigned(written),flushed,restored);
                return;
            }
            installed=true;
            log("Background play: focus loss no longer pauses, mutes or changes the window (e34977 -> e34aea), stops input (1820e22) or "
                "force feedback (19834c4, 19834f4); DirectInput game controllers exclusive and background (13d9747); focus gain unchanged");
        });
    } catch(...) { }
    return installed;
}
}
