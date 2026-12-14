#include "eye_time.h"
#include "eye_step.h"
#include "research_threads.h"
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>

namespace f12020vr::eyetime {
namespace {
// F1_2020_dx12.exe (SHA-256 5fd6ac64…), the application's frame tick 17e5f40 after its time manager's update:
//   17e5f6d  maxsd xmm0,[2288c88]        the step's floor, 0.0001 s
//   17e5f75  movsd [app+158h],xmm0
//   17e5f7d  mov rcx,[2bfb5c8] ; mov rax,[2bfb5c0] ; test rcx,rcx ; jne +5 ; test rax,rax ; je +15h
//   17e5f95  lea rdx,[app+158h] ; call rax
//   17e5f9e  movsd xmm0,[app+158h] ; mov rdx,[app+68h]
// An ordinary indirect call (the game reloads what it needs after it), so the callback is plain C++.
constexpr uintptr_t TickCode=0x17e5f6d,Callback=0x2bfb5c0,Context=0x2bfb5c8,Floor=0x2288c88;
constexpr uint8_t TickBytes[]={0xf2,0x0f,0x5f,0x05,0x13,0x2d,0xaa,0x00, 0xf2,0x0f,0x11,0x83,0x58,0x01,0x00,0x00,
                               0x48,0x8b,0x0d,0x44,0x56,0x41,0x01, 0x48,0x8b,0x05,0x35,0x56,0x41,0x01, 0x48,0x85,0xc9, 0x75,0x05,
                               0x48,0x85,0xc0, 0x74,0x15, 0x48,0x8d,0x93,0x58,0x01,0x00,0x00, 0xff,0xd0,
                               0xf2,0x0f,0x10,0x83,0x58,0x01,0x00,0x00, 0x48,0x8b,0x53,0x68};
constexpr ULONGLONG PairedMs=100;

std::atomic<ULONGLONG> pairedAt{}; // when the Present thread last asked the game for an eye
std::atomic<unsigned> whole{},held{},plain{};
std::atomic<unsigned> recent{}; // the last two frames' steps (eyestep::Step): the latest in bits 0-1, the one before in 2-3
eyestep::PairSteps steps; // the game's main thread only

void Tick(void*,double* step) noexcept {
    if(researchthreads::Requested()) researchthreads::MarkTick();
    if(!step) return;
    const auto last=pairedAt.load(std::memory_order_relaxed);
    *step=steps.Next(*step,last && GetTickCount64()-last<=PairedMs);
    const auto kind=steps.Last();
    (kind==eyestep::Step::Held ? held : kind==eyestep::Step::Whole ? whole : plain).fetch_add(1,std::memory_order_relaxed);
    recent.store(((recent.load(std::memory_order_relaxed)&3u)<<2)|unsigned(kind),std::memory_order_release);
}

bool Read(uintptr_t address,void* target,size_t size) noexcept {
    __try { std::memcpy(target,reinterpret_cast<const void*>(address),size); return true; } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Write(uintptr_t address,void* value) noexcept {
    __try {
        // One aligned 8-byte exchange: the tick reads the old or the new pointer.
        InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(address),value); return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}

bool Requested() noexcept {
    wchar_t value[8]{};
    return !(GetEnvironmentVariableW(L"F12020VR_RESEARCH_EYE_TIME",value,8)==1 && value[0]==L'0');
}

bool Install(Logger log) noexcept {
    static std::once_flag once;
    static bool installed{};
    try {
        std::call_once(once,[&] {
            const auto module=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
            uint8_t code[sizeof(TickBytes)]{};
            double floor{};
            uintptr_t callback{},context{};
            if(!Read(module+TickCode,code,sizeof(code)) || std::memcmp(code,TickBytes,sizeof(code)) || !Read(module+Floor,&floor,sizeof(floor)) ||
               floor!=eyestep::HeldStep) {
                if(log) log("Eye time: unexpected frame tick at RVA %llx; both eyes keep their own game step",static_cast<unsigned long long>(TickCode));
                return;
            }
            if(!Read(module+Callback,&callback,sizeof(callback)) || !Read(module+Context,&context,sizeof(context)) || callback || context) {
                if(log) log("Eye time: the game's step callback is in use (%llx, %llx); both eyes keep their own game step",
                            static_cast<unsigned long long>(callback),static_cast<unsigned long long>(context));
                return;
            }
            installed=Write(module+Callback,reinterpret_cast<void*>(&Tick));
            if(log) log("Eye time: %s (the game's step callback at RVA %llx; a pair's second frame takes %.4f s)",
                        installed ? "both eyes of a pair from one game step" : "the step callback could not be set",
                        static_cast<unsigned long long>(Callback),eyestep::HeldStep);
        });
    } catch(...) { }
    return installed;
}

unsigned Recent() noexcept { return recent.load(std::memory_order_acquire)&15u; }

void Hold() noexcept { pairedAt.store(GetTickCount64(),std::memory_order_relaxed); }

Counts Take() noexcept {
    return {whole.exchange(0,std::memory_order_relaxed),held.exchange(0,std::memory_order_relaxed),plain.exchange(0,std::memory_order_relaxed)};
}
}
