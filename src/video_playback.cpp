#include "video_playback.h"
#include <windows.h>
#include <MinHook.h>
#include <atomic>
#include <cctype>
#include <cstring>
#include <mutex>
#include <string>

namespace f12020vr::videoplayback {
namespace {
constexpr ULONGLONG RecentMs=250;
using OpenFn=void* (__stdcall*)(const char*,unsigned);
OpenFn realOpen{};
Logger logger{};
std::atomic<unsigned> skipped{};
using NextFrameFn=void (__stdcall*)(void*);
using DoFrameAsyncFn=int (__stdcall*)(void*,unsigned,unsigned);
NextFrameFn realNextFrame{};
DoFrameAsyncFn realDoFrameAsync{};
std::atomic<ULONGLONG> lastFrame{};

std::atomic<unsigned> opened{};
void* __stdcall Open(const char* name,unsigned flags) {
    if(logger && opened.fetch_add(1)<48) logger("Video open: %s",name ? name : "(null)"); // the paths the game uses (bounded)
    if(SkippedVideo(name)) {
        if(logger && skipped.fetch_add(1)<32) logger("Video skipped: %s",name);
        return nullptr; // as for a missing file: the game goes on without the video
    }
    return realOpen(name,flags);
}

void __stdcall NextFrame(void* bink) {
    lastFrame.store(GetTickCount64(),std::memory_order_relaxed);
    realNextFrame(bink);
}
int __stdcall DoFrameAsync(void* bink,unsigned yPlaneThread,unsigned otherThread) {
    lastFrame.store(GetTickCount64(),std::memory_order_relaxed);
    return realDoFrameAsync(bink,yPlaneThread,otherThread);
}

bool Hook(HMODULE module,const char* name,void* detour,void** original,Logger log) {
    auto* target=reinterpret_cast<void*>(GetProcAddress(module,name));
    if(!target) { if(log) log("Video observer: %s not exported",name); return false; }
    const auto created=MH_CreateHook(target,detour,original);
    const auto enabled=created==MH_OK ? MH_EnableHook(target) : created;
    if(enabled!=MH_OK) {
        if(created==MH_OK) MH_RemoveHook(target);
        *original=nullptr;
        if(log) log("Video observer: %s create=%d enable=%d",name,created,enabled);
        return false;
    }
    return true;
}
}

bool Install(Logger log) noexcept {
    static std::once_flag once;
    static bool installed{};
    try {
        std::call_once(once,[&] {
            // F1_2020_dx12.exe imports bink2w64.dll, so it is loaded with the game.
            const HMODULE bink=GetModuleHandleW(L"bink2w64.dll");
            if(!bink) { if(log) log("Video observer: bink2w64.dll not loaded"); return; }
            const auto initialized=MH_Initialize();
            if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { if(log) log("Video observer: MinHook=%d",initialized); return; }
            const bool next=Hook(bink,"BinkNextFrame",reinterpret_cast<void*>(&NextFrame),reinterpret_cast<void**>(&realNextFrame),log);
            const bool async=Hook(bink,"BinkDoFrameAsync",reinterpret_cast<void*>(&DoFrameAsync),reinterpret_cast<void**>(&realDoFrameAsync),log);
            wchar_t skip[8]{};
            const bool skipping=GetEnvironmentVariableW(L"F12020VR_SKIP_MOVIES",skip,8)==1 && skip[0]==L'1';
            logger=log;
            const bool open=skipping && Hook(bink,"BinkOpen",reinterpret_cast<void*>(&Open),reinterpret_cast<void**>(&realOpen),log);
            if(log) log("Video observer: skip intro and transition videos=%u",unsigned(open));
            installed=next || async || open;
            if(installed) {
                // The detours must outlive every call: the process owns this module from here on.
                HMODULE pinned{};
                GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&NextFrame),&pinned);
            }
            if(log) log("Video observer: BinkNextFrame=%u BinkDoFrameAsync=%u",unsigned(next),unsigned(async));
        });
    } catch(...) { }
    return installed;
}

bool SkippedVideo(const char* path) noexcept {
    try {
        if(!path) return false;
        std::string name(path);
        for(auto& c:name) c=char(std::tolower(static_cast<unsigned char>(c))=='\\' ? '/' : std::tolower(static_cast<unsigned char>(c)));
        // Only the videos folder's own files, never a subfolder's (menus, maps, facilities).
        const auto slash=name.find_last_of('/');
        const std::string file=slash==std::string::npos ? name : name.substr(slash+1);
        const std::string folder=slash==std::string::npos ? std::string{} : name.substr(0,slash);
        if(!folder.empty() && folder!="videos" && (folder.size()<7 || folder.compare(folder.size()-7,7,"/videos")!=0)) return false;
        for(const char* skip:{"cm_f1_sting.bk2","f1_sting.bk2","f2_sting.bk2","f2_intro.bk2","f1_swipe_full.bk2","f1_swipe_short.bk2","f2_swipe_full.bk2","f2_swipe_short.bk2"})
            if(file==skip) return true;
    } catch(...) { }
    return false;
}

bool Playing() noexcept {
    const auto last=lastFrame.load(std::memory_order_relaxed);
    return last && GetTickCount64()-last<RecentMs;
}
}
