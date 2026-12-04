#include "research_controllers.h"
#include <windows.h>
#include <MinHook.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>

// The setter's thunk (research_controllers_x64.asm) calls f12020vrControllerFlagTrace before the original.
extern "C" void* f12020vrRealControllerFlag=nullptr;
extern "C" void f12020vrControllerFlagThunk();

namespace f12020vr::researchcontrollers {
namespace {
// F1_2020_dx12.exe (SHA-256 5fd6ac64…), docs/research/direct-start.md. The controller flag setter
// 123bc20(set, car index dl, value r8d 0/1, flag r9d): the car's entry is [[set+30h]+index*8] (count from [set+38h]);
// it sets or clears bit flag of [entry+20h] and 1239f00 then makes the car's controller [entry+0ch] AI (1) while any
// flag is set and HUMAN (0) when none is ([entry+10h] the human controller, [entry+18h] the AI one, [entry+24h] the
// car's index).
constexpr uintptr_t SetterRva=0x123bc20;
constexpr uint8_t SetterEntry[]={0x40,0x53,0x48,0x83,0xec,0x40,0x4c,0x8b,0x51,0x30,0x48,0x8b,0x41,0x38,0x48,0x89,
                                 0x6c,0x24,0x50,0x49,0x2b,0xc2,0x48,0x89,0x74,0x24,0x58,0x41,0x8b,0xe9,0x48,0x89};
// The steering target's participant state in 167dd0 (168308): index byte [participant+e8] (< 1ah), state
// [[[[2485540]+88]+index*10h+68h]+4]; states 9 and 11 give the car no steering target.
constexpr uintptr_t StateReadRva=0x168308,ManagerRva=0x2485540;
constexpr uint8_t StateRead[]={0x41,0x0f,0xb6,0x80,0xe8,0x00,0x00,0x00,0x3c,0x1a,0x73,0x1d,0x0f,0xb6,0xd0,0x48,0x8b,0x05,0x22,0xd2,
                               0x31,0x02,0x48,0x03,0xd2,0x48,0x8b,0x88,0x88,0x00,0x00,0x00,0x48,0x8b,0x44,0xd1,0x68,0x44,0x8b,0x78,0x04};
// The flags' names (the game's table at 21b5710, read by 1239d40).
const char* const FlagNames[]={"PIT_LANE","ROLLING_START","DISQUALIFIED","IN_SESSION","RETIRED","PAUSE","DEV","BENCHMARK",
    "CUTSCENE","TERMINAL_DAMAGE","SESSION_NOT_STARTED","SAFETY_CAR","DROP_IN","FORMATION_LAP_REFORM_GRID","ROBODRIVER"};
constexpr unsigned MaxEntries=32,Participants=0x1a,MaxLines=60000,SampleMs=100;

struct Entry { int type=-1; uint32_t mask=0xffffffffu; int index=-1; bool human=false,ai=false; };

uintptr_t base{};
Logger logger{};
std::mutex mutex;
FILE* file{};
bool fileFailed{};
unsigned lines{};
LARGE_INTEGER frequency{},start{};
std::atomic<uintptr_t> latestSet{};
Entry entries[MaxEntries]{};
int states[Participants]{};

double Ms() noexcept {
    LARGE_INTEGER now{}; QueryPerformanceCounter(&now);
    return 1000.0*double(now.QuadPart-start.QuadPart)/double(frequency.QuadPart);
}

bool Same(uintptr_t rva,const uint8_t* bytes,size_t size) noexcept { return !std::memcmp(reinterpret_cast<const void*>(base+rva),bytes,size); }

const char* FlagName(uint32_t flag) noexcept { return flag<std::size(FlagNames) ? FlagNames[flag] : "?"; }

// Caller holds the mutex.
bool OpenFile() {
    if(file) return true;
    if(fileFailed) return false;
    fileFailed=true;
    char folder[1024]{};
    const DWORD length=GetEnvironmentVariableA("F12020VR_LOG_DIR",folder,sizeof(folder));
    if(!length || length>=sizeof(folder)) return false;
    if(fopen_s(&file,(std::string(folder,length)+"\\controllers.csv").c_str(),"w") || !file) { file=nullptr; return false; }
    fileFailed=false;
    // call: slot = the car index, value, flag and its name, type and mask = the entry's before the call, caller = the
    // return address's RVA. entry: slot = the entry's position, index = [entry+24h]. participant: slot = the index.
    fputs("ms,kind,set,slot,index,value,flag,name,type,mask,human,ai,caller\n",file);
    return true;
}

bool ReadEntry(uintptr_t set,unsigned slot,Entry& out,unsigned& count) noexcept {
    __try {
        const auto begin=*reinterpret_cast<const uintptr_t*>(set+0x30);
        const auto end=*reinterpret_cast<const uintptr_t*>(set+0x38);
        count=begin && end>begin ? unsigned((end-begin)/8) : 0;
        if(slot>=count) return false;
        const auto entry=*reinterpret_cast<const uintptr_t*>(begin+uintptr_t(slot)*8);
        if(!entry) return false;
        out.type=*reinterpret_cast<const int*>(entry+0xc);
        out.mask=*reinterpret_cast<const uint32_t*>(entry+0x20);
        out.index=*reinterpret_cast<const uint8_t*>(entry+0x24);
        out.human=*reinterpret_cast<const uintptr_t*>(entry+0x10)!=0;
        out.ai=*reinterpret_cast<const uintptr_t*>(entry+0x18)!=0;
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The entry of car index, found by [entry+24h].
bool FindEntry(uintptr_t set,unsigned index,Entry& out) noexcept {
    unsigned count=MaxEntries;
    for(unsigned slot=0;slot<count && slot<MaxEntries;++slot) {
        Entry entry{};
        if(ReadEntry(set,slot,entry,count) && unsigned(entry.index)==index) { out=entry; return true; }
    }
    return false;
}

int ReadState(unsigned index) noexcept {
    __try {
        const auto manager=*reinterpret_cast<const uintptr_t*>(base+ManagerRva);
        if(!manager) return -1;
        const auto table=*reinterpret_cast<const uintptr_t*>(manager+0x88);
        if(!table) return -1;
        const auto participant=*reinterpret_cast<const uintptr_t*>(table+uintptr_t(index)*0x10+0x68);
        if(!participant) return -1;
        return *reinterpret_cast<const int*>(participant+4);
    } __except(EXCEPTION_EXECUTE_HANDLER) { return -2; }
}

void Sample() {
    const double ms=Ms();
    std::lock_guard lock(mutex);
    if(!OpenFile() || lines>=MaxLines) return;
    bool wrote=false;
    if(const auto set=latestSet.load()) {
        unsigned count=MaxEntries;
        for(unsigned slot=0;slot<count && slot<MaxEntries;++slot) {
            Entry entry{};
            if(!ReadEntry(set,slot,entry,count)) continue;
            auto& last=entries[slot];
            if(entry.type==last.type && entry.mask==last.mask && entry.index==last.index && entry.human==last.human && entry.ai==last.ai) continue;
            last=entry;
            fprintf(file,"%.1f,entry,%p,%u,%d,,,,%d,%x,%u,%u,\n",ms,reinterpret_cast<void*>(set),slot,entry.index,entry.type,entry.mask,
                    unsigned(entry.human),unsigned(entry.ai));
            ++lines; wrote=true;
        }
    }
    for(unsigned index=0;index<Participants;++index) {
        const int state=ReadState(index);
        if(state==states[index]) continue;
        states[index]=state;
        fprintf(file,"%.1f,participant,,%u,,%d,,,,,,,\n",ms,index,state);
        ++lines; wrote=true;
    }
    if(wrote) fflush(file);
}

void Sampler() {
    for(;;) {
        Sleep(SampleMs);
        try { Sample(); } catch(...) { }
    }
}

void Trace(uintptr_t set,uint32_t index,uint32_t value,uint32_t flag,uintptr_t caller) {
    const double ms=Ms();
    latestSet.store(set);
    Entry entry{};
    const bool found=FindEntry(set,index,entry);
    std::lock_guard lock(mutex);
    if(!OpenFile() || lines>=MaxLines) return;
    const auto rva=caller>=base ? caller-base : caller;
    if(found)
        fprintf(file,"%.1f,call,%p,%u,%d,%u,%u,%s,%d,%x,%u,%u,%llx\n",ms,reinterpret_cast<void*>(set),index,entry.index,value,flag,FlagName(flag),
                entry.type,entry.mask,unsigned(entry.human),unsigned(entry.ai),static_cast<unsigned long long>(rva));
    else
        fprintf(file,"%.1f,call,%p,%u,,%u,%u,%s,,,,,%llx\n",ms,reinterpret_cast<void*>(set),index,value,flag,FlagName(flag),
                static_cast<unsigned long long>(rva));
    ++lines;
    fflush(file);
}
}

bool Requested() noexcept {
    wchar_t value[8]{};
    return GetEnvironmentVariableW(L"F12020VR_RESEARCH_CONTROLLERS",value,8)==1 && value[0]==L'1';
}

void Install(Logger log) noexcept {
    static std::once_flag once;
    try {
        std::call_once(once,[&] {
            logger=log;
            base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
            if(!Same(SetterRva,SetterEntry,sizeof(SetterEntry)) || !Same(StateReadRva,StateRead,sizeof(StateRead))) {
                if(log) log("Research controllers: unexpected code; no trace");
                return;
            }
            for(auto& state:states) state=-3;
            QueryPerformanceFrequency(&frequency); QueryPerformanceCounter(&start);
            const auto initialized=MH_Initialize();
            if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { if(log) log("Research controllers: MinHook=%d",initialized); return; }
            auto* target=reinterpret_cast<void*>(base+SetterRva);
            const auto created=MH_CreateHook(target,reinterpret_cast<void*>(&f12020vrControllerFlagThunk),&f12020vrRealControllerFlag);
            const auto enabled=created==MH_OK ? MH_EnableHook(target) : created;
            if(log) log("Research controllers: flag setter hook create=%d enable=%d",created,enabled);
            if(enabled==MH_OK) std::thread(Sampler).detach();
        });
    } catch(...) { }
}
}

extern "C" void f12020vrControllerFlagTrace(uintptr_t set,uint32_t index,uint32_t value,uint32_t flag,uintptr_t caller) noexcept {
    if(!set) return;
    try { f12020vr::researchcontrollers::Trace(set,index&0xff,value,flag,caller); } catch(...) { }
}
