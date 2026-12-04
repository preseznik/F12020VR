#include "research_game_log.h"
#include <windows.h>
#include <MinHook.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

// The thunks (research_game_log_x64.asm): the channels' hashes they answer as on, and the trampolines.
extern "C" uint32_t f12020vrGameLogChannels[8]{};
extern "C" void* f12020vrRealLogEnabled=nullptr;
extern "C" void* f12020vrRealLogWrite=nullptr;
extern "C" void f12020vrLogEnabledThunk();
extern "C" void f12020vrLogWriteThunk();

namespace f12020vr::researchgamelog {
namespace {
// F1_2020_dx12.exe (SHA-256 5fd6ac64…): 225850(hash) looks the channel's hash up in the enabled set at 2c07370 (filled
// from the "trace_channels" setting, f63a60); 225900(channel, format, ...) formats and writes a message. A channel's
// hash is djb2 with xor over its name from the last character to the first (INPUT 0d797ad3, CONTROLLER_SET 0c3b2c64).
constexpr uintptr_t EnabledRva=0x225850,WriteRva=0x225900;
constexpr uint8_t EnabledEntry[]={0x48,0x89,0x5c,0x24,0x08,0x44,0x8b,0xc1,0x4c,0x8d,0x1d,0x11,0x1b,0x9e,0x02,0x48,
                                  0xbb,0x0f,0xdf,0x6f,0x49,0xa1,0x21,0xb3,0xaf,0x44,0x8b,0xc9,0x48,0x8b,0xc3,0x49};
constexpr uint8_t WriteEntry[]={0x48,0x8b,0xc4,0x48,0x89,0x50,0x10,0x4c,0x89,0x40,0x18,0x4c,0x89,0x48,0x20,0x53,
                                0x55,0x56,0x57,0x41,0x56,0x48,0x83,0xec,0x40,0x48,0x8b,0x2d,0xf8,0xfc,0x25,0x02};
constexpr unsigned MaxChannels=8,MaxLines=100000;

uintptr_t base{};
std::mutex mutex;
FILE* file{};
bool fileFailed{};
unsigned lines{};
LARGE_INTEGER frequency{},start{};

uint32_t ChannelHash(const char* name,size_t length) noexcept {
    uint32_t hash=5381;
    for(size_t i=length;i>0;--i) hash=(hash*33)^uint32_t(uint8_t(name[i-1]));
    return hash;
}

bool Same(uintptr_t rva,const uint8_t* bytes,size_t size) noexcept { return !std::memcmp(reinterpret_cast<const void*>(base+rva),bytes,size); }

// No C++ objects here: the game's own format and arguments, under SEH.
int Format(char* buffer,size_t size,const char* format,va_list args) noexcept {
    __try { return vsnprintf(buffer,size,format,args); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

bool CopyName(char* out,size_t size,const char* name) noexcept {
    __try {
        size_t i=0;
        for(;i+1<size && name && name[i];++i) out[i]=name[i];
        out[i]=0;
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { out[0]=0; return false; }
}

// Static buffers under the lock: the game's own writer formats into the heap, so callers may run on small stacks.
char message[2048];

// True when the channel is one this trace turned on: the thunk then skips the game's own writer.
bool Write(const char* channel,const char* format,va_list args,uintptr_t caller) {
    char channelName[48]{};
    CopyName(channelName,sizeof(channelName),channel);
    const uint32_t hash=ChannelHash(channelName,std::strlen(channelName));
    bool ours=false;
    for(const uint32_t on:f12020vrGameLogChannels) ours=ours || (on && on==hash);
    if(!format) return ours;
    LARGE_INTEGER now{}; QueryPerformanceCounter(&now);
    const double ms=1000.0*double(now.QuadPart-start.QuadPart)/double(frequency.QuadPart);
    std::lock_guard lock(mutex);
    if(!file && !fileFailed) {
        fileFailed=true;
        char folder[1024]{};
        const DWORD length=GetEnvironmentVariableA("F12020VR_LOG_DIR",folder,sizeof(folder));
        if(length && length<sizeof(folder) && !fopen_s(&file,(std::string(folder,length)+"\\game-log.txt").c_str(),"w") && file) fileFailed=false;
        else file=nullptr;
    }
    if(!file || lines>=MaxLines) return ours;
    ++lines;
    const auto rva=caller>=base ? caller-base : caller;
    if(Format(message,sizeof(message),format,args)<0) { CopyName(message,sizeof(message),format); strcat_s(message," (format failed)"); }
    // The time, the log call's return address and channel, and the message.
    fprintf(file,"%.1f %llx [%s] %s\n",ms,static_cast<unsigned long long>(rva),channelName,message);
    fflush(file);
    return ours;
}
}

bool Requested() noexcept {
    wchar_t value[8]{};
    const DWORD length=GetEnvironmentVariableW(L"F12020VR_RESEARCH_GAME_LOG",value,8);
    return length>0;
}

void Install(Logger log) noexcept {
    static std::once_flag once;
    try {
        std::call_once(once,[&] {
            base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
            if(!Same(EnabledRva,EnabledEntry,sizeof(EnabledEntry)) || !Same(WriteRva,WriteEntry,sizeof(WriteEntry))) {
                if(log) log("Research game log: unexpected code; no log");
                return;
            }
            char text[512]{};
            const DWORD length=GetEnvironmentVariableA("F12020VR_RESEARCH_GAME_LOG",text,sizeof(text));
            if(!length || length>=sizeof(text)) return;
            std::string names;
            unsigned count=0;
            for(const char* item=text;*item && count<MaxChannels;) {
                const char* end=item;
                while(*end && *end!=',' && *end!=' ') ++end;
                if(end>item) {
                    f12020vrGameLogChannels[count++]=ChannelHash(item,size_t(end-item));
                    names.append(item,size_t(end-item)).push_back(' ');
                }
                item=*end ? end+1 : end;
            }
            if(!count) return;
            QueryPerformanceFrequency(&frequency); QueryPerformanceCounter(&start);
            const auto initialized=MH_Initialize();
            if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { if(log) log("Research game log: MinHook=%d",initialized); return; }
            auto* write=reinterpret_cast<void*>(base+WriteRva);
            auto* enabled=reinterpret_cast<void*>(base+EnabledRva);
            // The writer first, so no message of a channel turned on is missed.
            const auto writeCreated=MH_CreateHook(write,reinterpret_cast<void*>(&f12020vrLogWriteThunk),&f12020vrRealLogWrite);
            const auto writeEnabled=writeCreated==MH_OK ? MH_EnableHook(write) : writeCreated;
            const auto enabledCreated=writeEnabled==MH_OK ? MH_CreateHook(enabled,reinterpret_cast<void*>(&f12020vrLogEnabledThunk),&f12020vrRealLogEnabled) : writeEnabled;
            const auto enabledEnabled=enabledCreated==MH_OK ? MH_EnableHook(enabled) : enabledCreated;
            if(log) log("Research game log: channels %s(%u); writer hook %d/%d, channel hook %d/%d",names.c_str(),count,writeCreated,writeEnabled,
                        enabledCreated,enabledEnabled);
        });
    } catch(...) { }
}
}

extern "C" int f12020vrGameLogWrite(const char* channel,const char* format,va_list args,uintptr_t caller) noexcept {
    try { return f12020vr::researchgamelog::Write(channel,format,args,caller) ? 1 : 0; } catch(...) { return 0; }
}
