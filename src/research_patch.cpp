// Research proxy only (F12020VR_RESEARCH_PATCHES). Adapted from DIRT3VR src/research_patch.cpp
// (0bb2fdf): the file-open trace and the guarded byte patch, which do not depend on the game.
// DiRT 3's traces (settings, saves, devices, AES keys, live seat) and the x86-only call counter and
// stack sampler were not carried over; an x64 sampler would walk frames with RtlVirtualUnwind.
#include "research_patch.h"
#include <windows.h>
#include <MinHook.h>
#include <intrin.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>

namespace f12020vr::research {
namespace {
void (*traceLog)(const char*,...){};
std::atomic<unsigned> traced{};
using CreateFileWFn=HANDLE(WINAPI*)(LPCWSTR,DWORD,DWORD,LPSECURITY_ATTRIBUTES,DWORD,DWORD,HANDLE);
using CreateFileAFn=HANDLE(WINAPI*)(LPCSTR,DWORD,DWORD,LPSECURITY_ATTRIBUTES,DWORD,DWORD,HANDLE);
CreateFileWFn realCreateFileW{};
CreateFileAFn realCreateFileA{};
// Logs each opened path once per call (capped), so a run shows which data files the game reads.
void Trace(const std::string& path,DWORD access) {
    if(path.rfind("\\\\?\\",0)==0 || path.rfind("\\\\.\\",0)==0) return; // Device polling (HID, pipes).
    if(traced.fetch_add(1)>=20000) return;
    traceLog("Research file open access=0x%lx path=%s",access,path.c_str());
}
HANDLE WINAPI TraceCreateFileW(LPCWSTR name,DWORD access,DWORD share,LPSECURITY_ATTRIBUTES security,DWORD disposition,DWORD flags,HANDLE templ) {
    if(name) {
        const int size=WideCharToMultiByte(CP_UTF8,0,name,-1,nullptr,0,nullptr,nullptr);
        if(size>0 && size<4096) { std::string text(size-1,'\0'); WideCharToMultiByte(CP_UTF8,0,name,-1,text.data(),size,nullptr,nullptr); Trace(text,access); }
    }
    return realCreateFileW(name,access,share,security,disposition,flags,templ);
}
HANDLE WINAPI TraceCreateFileA(LPCSTR name,DWORD access,DWORD share,LPSECURITY_ATTRIBUTES security,DWORD disposition,DWORD flags,HANDLE templ) {
    if(name) Trace(name,access);
    return realCreateFileA(name,access,share,security,disposition,flags,templ);
}
void InstallFileTrace(void (*log)(const char*,...)) {
    wchar_t flag[8]{};
    if(GetEnvironmentVariableW(L"F12020VR_RESEARCH_FILE_TRACE",flag,8)!=1 || flag[0]!=L'1') return;
    traceLog=log;
    const auto initialized=MH_Initialize();
    if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { log("Research file trace unavailable: MinHook=%d",initialized); return; }
    const auto wide=MH_CreateHookApi(L"kernel32",  "CreateFileW",reinterpret_cast<void*>(&TraceCreateFileW),reinterpret_cast<void**>(&realCreateFileW));
    const auto narrow=MH_CreateHookApi(L"kernel32","CreateFileA",reinterpret_cast<void*>(&TraceCreateFileA),reinterpret_cast<void**>(&realCreateFileA));
    const auto enabled=MH_EnableHook(MH_ALL_HOOKS);
    log("Research file trace installed wide=%d narrow=%d enabled=%d",wide,narrow,enabled);
}
// The loaded image's size from its own PE header; 0 when the header is not as expected.
size_t ImageSize(const uint8_t* image) {
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE) return 0;
    const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS*>(image+dos->e_lfanew);
    return nt->Signature==IMAGE_NT_SIGNATURE ? nt->OptionalHeader.SizeOfImage : 0;
}

// Projection observer (ProJict 77efeb41, docs/research/render-boundary.md). With
// F12020VR_RESEARCH_PROJECTIONS=1, hooks the camera projection builder 153aed0(params, out matrix, bool)
// after its first 16 bytes match, and records per call site (return address) how often it runs and the
// last camera parameters, with the first sighting's call stack. Tick logs a summary every 120 presents.
// Passive: the MASM entry thunk (research_observer_x64.asm) restores every register and tail-jumps into
// the original, because whole-program-optimised callers keep live values in volatile registers.
constexpr uintptr_t ProjectionBuilderRva=0x153aed0;
constexpr uint8_t ProjectionBuilderBytes[16]={0x48,0x83,0xec,0x78,0xf3,0x0f,0x10,0x61,0x24,0xf3,0x0f,0x10,0x59,0x2c,0x0f,0x29};
uintptr_t imageBase{};
struct ProjectionCaller {
    uintptr_t rva{};
    uint64_t total{},window{};
    float params[23]{}; // the camera parameter block up to the projection offsets (0x5c bytes)
    bool flag{};
    DWORD thread{};
    uintptr_t stack[6]{};
};
std::mutex projectionMutex;
ProjectionCaller projectionCallers[96];
size_t projectionCallerCount{};
std::atomic<uint64_t> projectionCalls{};

}
}

extern "C" void* f12020vrRealProjection=nullptr;
extern "C" void f12020vrProjectionThunk();
// Called by the thunk before the original runs; must not throw.
extern "C" void f12020vrRecordProjection(const float* params,float*,unsigned char flag,uintptr_t returnAddress) noexcept {
    using namespace f12020vr::research;
    ++projectionCalls;
    const auto site=returnAddress-imageBase;
    std::lock_guard lock(projectionMutex);
    ProjectionCaller* entry=nullptr;
    for(size_t i=0;i<projectionCallerCount;++i) if(projectionCallers[i].rva==site) { entry=&projectionCallers[i]; break; }
    if(!entry) {
        if(projectionCallerCount==std::size(projectionCallers)) return;
        entry=&projectionCallers[projectionCallerCount++];
        entry->rva=site;
        void* frames[7]{};
        const auto captured=RtlCaptureStackBackTrace(1,7,frames,nullptr);
        for(USHORT i=0;i<captured && i<6;++i) entry->stack[i]=reinterpret_cast<uintptr_t>(frames[i])-imageBase;
    }
    ++entry->total; ++entry->window;
    std::memcpy(entry->params,params,sizeof(entry->params));
    entry->flag=flag!=0;
    entry->thread=GetCurrentThreadId();
}

namespace f12020vr::research {
namespace {

void InstallProjectionObserver(void (*log)(const char*,...)) {
    wchar_t flag[8]{};
    if(GetEnvironmentVariableW(L"F12020VR_RESEARCH_PROJECTIONS",flag,8)!=1 || flag[0]!=L'1') return;
    imageBase=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    auto* target=reinterpret_cast<uint8_t*>(imageBase+ProjectionBuilderRva);
    if(std::memcmp(target,ProjectionBuilderBytes,sizeof(ProjectionBuilderBytes))) { log("Research projection observer refused: bytes at 0x%llx differ",static_cast<unsigned long long>(ProjectionBuilderRva)); return; }
    const auto initialized=MH_Initialize();
    if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { log("Research projection observer unavailable: MinHook=%d",initialized); return; }
    const auto created=MH_CreateHook(target,reinterpret_cast<void*>(&f12020vrProjectionThunk),&f12020vrRealProjection);
    const auto enabled=created==MH_OK ? MH_EnableHook(target) : created;
    log("Research projection observer installed at 0x%llx create=%d enable=%d",static_cast<unsigned long long>(ProjectionBuilderRva),created,enabled);
}
}

void Tick(void (*log)(const char*,...)) {
    if(!f12020vrRealProjection) return;
    static uint64_t presents{};
    if(++presents%120) return;
    std::lock_guard lock(projectionMutex);
    log("Research projections present=%llu calls=%llu sites=%zu",static_cast<unsigned long long>(presents),
        static_cast<unsigned long long>(projectionCalls.load()),projectionCallerCount);
    for(size_t i=0;i<projectionCallerCount;++i) {
        auto& c=projectionCallers[i];
        if(!c.window) continue;
        const float* p=c.params;
        const float depth=p[0x44/4]-p[0x50/4];
        const float hfov=depth!=0.f ? 2.f*std::atan(p[0x34/4]*.5f/std::fabs(depth))*57.29578f : 0.f;
        const float vfov=depth!=0.f ? 2.f*std::atan(p[0x38/4]*.5f/std::fabs(depth))*57.29578f : 0.f;
        log("  site=%llx window=%llu total=%llu thread=%lu persp=%.2f near=%.3f far=%.1f w=%.4f h=%.4f center=(%.3f,%.3f,%.3f) origin=(%.3f,%.3f,%.3f) "
            "offset=(%.5f,%.5f) eyeSep=%.4f poi=%.3f hfov=%.1f vfov=%.1f flag=%d stack=%llx<%llx<%llx<%llx<%llx<%llx",
            static_cast<unsigned long long>(c.rva),static_cast<unsigned long long>(c.window),static_cast<unsigned long long>(c.total),c.thread,
            p[0x24/4],p[0x2c/4],p[0x30/4],p[0x34/4],p[0x38/4],p[0x3c/4],p[0x40/4],p[0x44/4],p[0x48/4],p[0x4c/4],p[0x50/4],
            p[0x54/4],p[0x58/4],p[0],p[1],hfov,vfov,int(c.flag),
            static_cast<unsigned long long>(c.stack[0]),static_cast<unsigned long long>(c.stack[1]),static_cast<unsigned long long>(c.stack[2]),
            static_cast<unsigned long long>(c.stack[3]),static_cast<unsigned long long>(c.stack[4]),static_cast<unsigned long long>(c.stack[5]));
        c.window=0;
    }
}

void Apply(void (*log)(const char*,...)) {
    static std::once_flag once;
    std::call_once(once,[log] {
        InstallFileTrace(log);
        InstallProjectionObserver(log);
        char text[513]{};
        const auto length=GetEnvironmentVariableA("F12020VR_RESEARCH_PATCH",text,sizeof(text));
        if(!length) return;
        std::vector<Patch> patches;
        if(length>=sizeof(text) || !Parse(text,patches)) { log("Research patch refused: malformed F12020VR_RESEARCH_PATCH"); return; }
        auto* image=reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
        const auto size=ImageSize(image);
        for(const auto& patch:patches) {
            if(patch.rva+patch.original.size()>size) {
                log("Research patch refused: rva=0x%llx is outside the image (0x%zx bytes); nothing written",
                    static_cast<unsigned long long>(patch.rva),size);
                return;
            }
            if(std::memcmp(image+patch.rva,patch.original.data(),patch.original.size())) {
                log("Research patch refused: bytes at rva=0x%llx differ; nothing written",static_cast<unsigned long long>(patch.rva));
                return;
            }
        }
        for(const auto& patch:patches) {
            auto* target=image+patch.rva;
            DWORD protection{},ignored{};
            if(!VirtualProtect(target,patch.replacement.size(),PAGE_EXECUTE_READWRITE,&protection)) { log("Research patch rva=0x%llx: VirtualProtect failed",static_cast<unsigned long long>(patch.rva)); continue; }
            std::memcpy(target,patch.replacement.data(),patch.replacement.size());
            FlushInstructionCache(GetCurrentProcess(),target,patch.replacement.size());
            VirtualProtect(target,patch.replacement.size(),protection,&ignored);
            log("Research patch applied rva=0x%llx bytes=%u",static_cast<unsigned long long>(patch.rva),static_cast<unsigned>(patch.replacement.size()));
        }
    });
}
}
