#pragma once
#include <windows.h>
#include <cstdint>
#include <memory>
#include <unordered_map>

namespace f12020vr {
// The processor's share of the FPS / GPU / CPU strip, sampled once per second on a worker that owns no D3D/XR objects
// and runs below normal priority. Two loads: the game's busiest thread (its CPU time over the second, as a share of
// one logical processor: near 100 % the game waits on that thread) and all logical processors together (other
// programs included, as Task Manager's Performance tab). Percent() is the higher of the two, as GPU is the busiest
// engine; -1 while unknown. Reads times only. Stop signals the worker and never waits for it.
struct CpuCounterState;
class CpuUsageSampler {
public:
    CpuUsageSampler()=default;
    CpuUsageSampler(const CpuUsageSampler&)=delete;
    CpuUsageSampler& operator=(const CpuUsageSampler&)=delete;
    ~CpuUsageSampler() {Stop();}
    // Samples the threads of process processId (the game's own process by default).
    bool Start(DWORD processId=GetCurrentProcessId());
    double Percent() const;
    double ThreadPercent() const;
    double TotalPercent() const;
    void Stop();
private:
    std::shared_ptr<CpuCounterState> state_;
};

namespace cpuusage {
// All logical processors together from two GetSystemTimes readings (100 ns units; kernel includes idle): 0-100, or -1
// when the clock did not move forwards.
double TotalPercent(uint64_t idle0,uint64_t kernel0,uint64_t user0,uint64_t idle1,uint64_t kernel1,uint64_t user1) noexcept;
// The busiest thread between two readings of every thread's CPU time (kernel + user, 100 ns units).
class BusiestThread {
public:
    void Begin() noexcept {current_.clear();}
    void Add(DWORD thread,uint64_t cpu) {current_[thread]=cpu;}
    // The busiest thread's share of one logical processor over elapsed (100 ns units), 0-100; -1 on the first reading
    // or when elapsed is 0. A thread new since the last reading counts all its time.
    double End(uint64_t elapsed);
private:
    std::unordered_map<DWORD,uint64_t> previous_,current_;
    bool primed_{};
};
}
}
