#include "research_threads.h"
#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cwchar>
#include <unordered_map>
#include <vector>

namespace f12020vr::researchthreads {
namespace {
std::atomic<DWORD> presentThread{},tickThread{};
std::unordered_map<DWORD,ULONGLONG> lastTimes; // the diagnostics (Present) thread only

using NtQueryInformationThreadFn=LONG (NTAPI*)(HANDLE,int,void*,ULONG,ULONG*);
using GetThreadDescriptionFn=HRESULT (WINAPI*)(HANDLE,PWSTR*);
constexpr int ThreadQuerySetWin32StartAddress=9;

ULONGLONG Total(const FILETIME& kernel,const FILETIME& user) noexcept {
    return (ULONGLONG(kernel.dwHighDateTime)<<32 | kernel.dwLowDateTime)+(ULONGLONG(user.dwHighDateTime)<<32 | user.dwLowDateTime);
}

// "module+rva" for the thread's start address.
void StartName(HANDLE thread,char* text,size_t size) noexcept {
    text[0]=0;
    static const auto query=reinterpret_cast<NtQueryInformationThreadFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtQueryInformationThread"));
    void* start{};
    if(!query || query(thread,ThreadQuerySetWin32StartAddress,&start,sizeof(start),nullptr)<0 || !start) return;
    HMODULE module{};
    wchar_t path[MAX_PATH]{};
    if(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,static_cast<LPCWSTR>(start),&module) &&
       GetModuleFileNameW(module,path,MAX_PATH)) {
        const wchar_t* name=wcsrchr(path,L'\\'); name=name ? name+1 : path;
        snprintf(text,size,"%ls+%llx",name,static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(start)-reinterpret_cast<uintptr_t>(module)));
    } else snprintf(text,size,"%p",start);
}

void Description(HANDLE thread,char* text,size_t size) noexcept {
    text[0]=0;
    static const auto get=reinterpret_cast<GetThreadDescriptionFn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"GetThreadDescription"));
    PWSTR description{};
    if(get && SUCCEEDED(get(thread,&description)) && description) {
        snprintf(text,size,"%ls",description);
        LocalFree(description);
    }
}
}

bool Requested() noexcept {
    static const bool requested=[] { wchar_t v[4]{}; return GetEnvironmentVariableW(L"F12020VR_RESEARCH_THREADS",v,4)==1 && v[0]==L'1'; }();
    return requested;
}

void MarkPresent() noexcept { presentThread.store(GetCurrentThreadId(),std::memory_order_relaxed); }
void MarkTick() noexcept { tickThread.store(GetCurrentThreadId(),std::memory_order_relaxed); }

void Log(Logger log,double windowMs) noexcept {
    if(!log || windowMs<=0.0) return;
    try {
        struct Row { DWORD id; double percent; char start[96]; char name[64]; };
        std::vector<Row> rows;
        std::unordered_map<DWORD,ULONGLONG> now;
        const HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
        if(snapshot==INVALID_HANDLE_VALUE) return;
        const DWORD process=GetCurrentProcessId();
        THREADENTRY32 entry{}; entry.dwSize=sizeof(entry);
        double sum=0.0;
        for(BOOL more=Thread32First(snapshot,&entry);more;more=Thread32Next(snapshot,&entry)) {
            if(entry.th32OwnerProcessID!=process) continue;
            const HANDLE thread=OpenThread(THREAD_QUERY_INFORMATION,FALSE,entry.th32ThreadID);
            if(!thread) continue;
            FILETIME created{},exited{},kernel{},user{};
            if(GetThreadTimes(thread,&created,&exited,&kernel,&user)) {
                const ULONGLONG total=Total(kernel,user);
                now[entry.th32ThreadID]=total;
                const auto last=lastTimes.find(entry.th32ThreadID);
                const double percent=last!=lastTimes.end() && total>=last->second ? double(total-last->second)/(windowMs*100.0) : 0.0; // 100 ns units
                sum+=percent;
                if(percent>=2.0) {
                    Row row{entry.th32ThreadID,percent,{},{}};
                    StartName(thread,row.start,sizeof(row.start));
                    Description(thread,row.name,sizeof(row.name));
                    rows.push_back(row);
                }
            }
            CloseHandle(thread);
        }
        CloseHandle(snapshot);
        const bool first=lastTimes.empty();
        lastTimes.swap(now);
        if(first) return;
        std::sort(rows.begin(),rows.end(),[](const Row& a,const Row& b) { return a.percent>b.percent; });
        log("XR threads window_ms=%.0f process_cpu=%.0f%% threads_over_2%%=%zu",windowMs,sum,rows.size());
        const DWORD present=presentThread.load(std::memory_order_relaxed),tick=tickThread.load(std::memory_order_relaxed);
        for(size_t i=0;i<rows.size() && i<10;++i)
            log("XR thread %lu %.1f%%%s%s start=%s name=%s",rows[i].id,rows[i].percent,rows[i].id==present ? " [present]" : "",
                rows[i].id==tick ? " [tick]" : "",rows[i].start,rows[i].name);
    } catch(...) { }
}
}
