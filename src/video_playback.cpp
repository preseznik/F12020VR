#include "video_playback.h"
#include <windows.h>
#include <MinHook.h>
#include <atomic>
#include <mutex>

namespace f12020vr::videoplayback {
namespace {
constexpr ULONGLONG RecentMs=250;
using NextFrameFn=void (__stdcall*)(void*);
using DoFrameAsyncFn=int (__stdcall*)(void*,unsigned,unsigned);
NextFrameFn realNextFrame{};
DoFrameAsyncFn realDoFrameAsync{};
std::atomic<ULONGLONG> lastFrame{};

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
            installed=next || async;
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

bool Playing() noexcept {
    const auto last=lastFrame.load(std::memory_order_relaxed);
    return last && GetTickCount64()-last<RecentMs;
}
}
