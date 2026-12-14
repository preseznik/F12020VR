#include "frame_timing12.h"
#include "cpu_usage.h"
#include "gpu_usage.h"
#include "performance_summary.h"
#include <dxgi1_4.h>
#include <psapi.h>
#include <wrl/client.h>
#include <fstream>
#include <memory>
#include <string>
using Microsoft::WRL::ComPtr;

namespace f12020vr::frametiming12 {
namespace {
constexpr ULONGLONG WriteInterval=5000;
struct State {
    DWORD thread{};
    LONGLONG frequency{};
    perf::SessionPerformance summary;
    GpuUsageSampler gpu;
    CpuUsageSampler cpu;
    std::filesystem::path output;
    ULONGLONG nextWrite{};
};
// Deliberately leaked if Stop never runs: nothing is released from DllMain or a global destructor.
State* state{};
bool Owner() noexcept { return state && state->thread==GetCurrentThreadId(); }
double Milliseconds(LONGLONG ticks) noexcept { return 1000.*double(ticks)/double(state->frequency); }
void Write(bool final) noexcept {
    try {
        PROCESS_MEMORY_COUNTERS counters{}; MEMORYSTATUSEX memory{}; memory.dwLength=sizeof(memory);
        if(GetProcessMemoryInfo(GetCurrentProcess(),&counters,sizeof(counters)) && GlobalMemoryStatusEx(&memory)) {
            constexpr uint64_t mb=1024*1024;
            state->summary.Memory(counters.PeakPagefileUsage/mb,(memory.ullTotalVirtual-memory.ullAvailVirtual)/mb,memory.ullTotalVirtual/mb);
        }
        const auto text=state->summary.Json(final);
        const auto target=state->output/L"performance-summary.json",temporary=state->output/L"performance-summary.json.tmp";
        {
            std::ofstream file(temporary,std::ios::binary|std::ios::trunc);
            file<<text;
            if(!file) return;
        }
        MoveFileExW(temporary.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING);
    } catch(...) { }
}
}

LONGLONG Now() noexcept { LARGE_INTEGER value{}; QueryPerformanceCounter(&value); return value.QuadPart; }

bool Start(ID3D12Device* device,IDXGISwapChain* chain,const std::filesystem::path& output,Headset headset) noexcept {
    try {
        if(state || !device || output.empty()) return false;
        auto created=std::make_unique<State>();
        LARGE_INTEGER frequency{};
        if(!QueryPerformanceFrequency(&frequency) || frequency.QuadPart<=0) return false;
        created->frequency=frequency.QuadPart;
        created->summary.blockedShowsCpu=false; // the game's own fence waits look like busy time
        const LUID luid=device->GetAdapterLuid();
        auto& identity=created->summary.identity;
        // The adapter's name from the game's own factory (the swapchain's parent), never a factory of our own: this
        // module is the game's dxgi.dll.
        ComPtr<IDXGIFactory4> factory; ComPtr<IDXGIAdapter> adapter; DXGI_ADAPTER_DESC desc{};
        GpuAdapter ids{luid};
        if(chain && SUCCEEDED(chain->GetParent(IID_PPV_ARGS(&factory))) && SUCCEEDED(factory->EnumAdapterByLuid(luid,IID_PPV_ARGS(&adapter))) &&
           SUCCEEDED(adapter->GetDesc(&desc))) {
            char name[256]{};
            if(WideCharToMultiByte(CP_UTF8,0,desc.Description,-1,name,sizeof(name),nullptr,nullptr)) identity.adapter=name;
            identity.vendorId=desc.VendorId; identity.deviceId=desc.DeviceId; identity.dedicatedMb=desc.DedicatedVideoMemory/(1024*1024);
            ids.vendorId=desc.VendorId; ids.deviceId=desc.DeviceId; ids.subSysId=desc.SubSysId;
        }
        identity.headsetWidth=headset.width; identity.headsetHeight=headset.height; identity.scale=headset.scale;
        created->thread=GetCurrentThreadId(); created->output=output;
        created->gpu.Start(ids);
        created->cpu.Start();
        state=created.release();
        Write(false); state->nextWrite=GetTickCount64()+WriteInterval;
        return true;
    } catch(...) { return false; }
}

void Wait(LONGLONG started,LONGLONG periodNanoseconds) noexcept {
    if(!Owner()) return;
    state->summary.Wait(Milliseconds(Now()-started),double(periodNanoseconds)/1e6);
}

void Submitted(bool stereo) noexcept { if(Owner()) state->summary.Submitted(stereo); }

void Presented(LONGLONG started) noexcept {
    if(!Owner()) return;
    const auto now=Now();
    state->summary.GamePresent(Milliseconds(now),Milliseconds(now-started),state->gpu.Percent(),state->cpu.Percent());
    const auto tick=GetTickCount64();
    if(tick>=state->nextWrite) { Write(false); state->nextWrite=tick+WriteInterval; }
}

bool DriverLoad() noexcept { return Owner() && state->gpu.UsesDriver(); }

double GpuPercent() noexcept { return Owner() ? state->gpu.Percent() : -1.; }
double CpuPercent() noexcept { return Owner() ? state->cpu.Percent() : -1.; }
double CpuThreadPercent() noexcept { return Owner() ? state->cpu.ThreadPercent() : -1.; }
double CpuTotalPercent() noexcept { return Owner() ? state->cpu.TotalPercent() : -1.; }

void Stop() noexcept {
    if(!Owner()) return;
    Write(true);
    state->gpu.Stop();
    state->cpu.Stop();
    delete state; state=nullptr;
}
}
