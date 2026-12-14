#include "cpu_usage.h"
#include <tlhelp32.h>
#include <algorithm>
#include <atomic>

namespace f12020vr {
struct CpuCounterState {
    HANDLE stop{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    DWORD process{};
    std::atomic<double> thread{-1},total{-1};
    ~CpuCounterState() {if(stop)CloseHandle(stop);}
};
namespace cpuusage {
double TotalPercent(uint64_t idle0,uint64_t kernel0,uint64_t user0,uint64_t idle1,uint64_t kernel1,uint64_t user1) noexcept {
    if(idle1<idle0 || kernel1<kernel0 || user1<user0) return -1;
    const uint64_t all=(kernel1-kernel0)+(user1-user0),idle=idle1-idle0;
    if(!all || idle>all) return -1;
    return 100.*double(all-idle)/double(all);
}
double BusiestThread::End(uint64_t elapsed) {
    double busiest=-1;
    if(primed_ && elapsed) {
        uint64_t most{};
        for(const auto& [thread,cpu]:current_) {
            const auto before=previous_.find(thread);
            const uint64_t start=before==previous_.end() ? 0 : before->second;
            if(cpu>=start) most=std::max(most,cpu-start);
        }
        busiest=std::min(100.,100.*double(most)/double(elapsed));
    }
    previous_.swap(current_); current_.clear(); primed_=true;
    return busiest;
}
}
namespace {
struct CpuWorker {std::shared_ptr<CpuCounterState> state;HMODULE module;};
uint64_t Ticks(const FILETIME& time) noexcept {return (uint64_t(time.dwHighDateTime)<<32)|time.dwLowDateTime;}
uint64_t Now100ns() noexcept {
    LARGE_INTEGER counter{},frequency{};
    QueryPerformanceCounter(&counter); QueryPerformanceFrequency(&frequency);
    return frequency.QuadPart>0 ? uint64_t(double(counter.QuadPart)*1e7/double(frequency.QuadPart)) : 0;
}
// Every thread of the process: one system snapshot, each thread opened for its times only.
bool ReadThreads(DWORD process,cpuusage::BusiestThread& busiest) {
    const HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
    if(snapshot==INVALID_HANDLE_VALUE) return false;
    busiest.Begin();
    THREADENTRY32 entry{}; entry.dwSize=sizeof(entry);
    unsigned found{};
    for(BOOL more=Thread32First(snapshot,&entry);more;more=Thread32Next(snapshot,&entry)) {
        if(entry.th32OwnerProcessID!=process) continue;
        const HANDLE thread=OpenThread(THREAD_QUERY_LIMITED_INFORMATION,FALSE,entry.th32ThreadID);
        if(!thread) continue;
        FILETIME created{},exited{},kernel{},user{};
        if(GetThreadTimes(thread,&created,&exited,&kernel,&user)) { busiest.Add(entry.th32ThreadID,Ticks(kernel)+Ticks(user)); ++found; }
        CloseHandle(thread);
    }
    CloseHandle(snapshot);
    return found>0;
}
void Collect(CpuCounterState& self) {
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    cpuusage::BusiestThread busiest;
    FILETIME idle{},kernel{},user{};
    uint64_t idle0{},kernel0{},user0{},threadsAt{};
    bool system=GetSystemTimes(&idle,&kernel,&user)!=FALSE;
    if(system) { idle0=Ticks(idle); kernel0=Ticks(kernel); user0=Ticks(user); }
    if(const uint64_t now=Now100ns(); ReadThreads(self.process,busiest)) { busiest.End(0); threadsAt=now; }
    while(WaitForSingleObject(self.stop,1000)==WAIT_TIMEOUT) {
        // A failed snapshot keeps the last good reading and its time for the next one.
        double thread=-1;
        if(const uint64_t now=Now100ns(); ReadThreads(self.process,busiest)) {
            thread=busiest.End(threadsAt && now>threadsAt ? now-threadsAt : 0);
            threadsAt=now;
        }
        double total=-1;
        if(GetSystemTimes(&idle,&kernel,&user)) {
            if(system) total=cpuusage::TotalPercent(idle0,kernel0,user0,Ticks(idle),Ticks(kernel),Ticks(user));
            idle0=Ticks(idle); kernel0=Ticks(kernel); user0=Ticks(user); system=true;
        } else system=false;
        self.thread.store(thread); self.total.store(total);
    }
}
DWORD WINAPI Sample(void* raw) {
    auto* worker=static_cast<CpuWorker*>(raw); const auto module=worker->module;
    try { Collect(*worker->state); } catch(...) { worker->state->thread.store(-1); worker->state->total.store(-1); }
    delete worker;
    FreeLibraryAndExitThread(module,0);
}
}
bool CpuUsageSampler::Start(DWORD processId) {
    if(state_ || !processId) return false;
    auto state=std::make_shared<CpuCounterState>(); state->process=processId; HMODULE module{};
    if(!state->stop || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,reinterpret_cast<LPCWSTR>(&Sample),&module)) return false;
    auto* worker=new CpuWorker{state,module}; const auto handle=CreateThread(nullptr,0,Sample,worker,0,nullptr);
    if(!handle) { delete worker; FreeLibrary(module); return false; }
    CloseHandle(handle); state_=std::move(state); return true;
}
double CpuUsageSampler::ThreadPercent() const {return state_ ? state_->thread.load() : -1.;}
double CpuUsageSampler::TotalPercent() const {return state_ ? state_->total.load() : -1.;}
double CpuUsageSampler::Percent() const {
    const double thread=ThreadPercent(),total=TotalPercent();
    return thread<0 && total<0 ? -1. : std::max(thread,total);
}
void CpuUsageSampler::Stop() {
    if(state_ && state_->stop) SetEvent(state_->stop);
    state_.reset();
}
}
