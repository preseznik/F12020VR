#pragma once
#include <windows.h>
#include <d3d11.h>
#include <memory>

namespace f12020vr {
struct GpuCounterState;
// The adapter to sample: its LUID names it in the Windows counters; the PCI ids find it in NVML.
struct GpuAdapter { LUID luid{}; unsigned vendorId{},deviceId{},subSysId{}; };
// GRID2VR's GPU usage: Windows adapter counters sampled once per second on a worker that owns
// no D3D/XR objects; the busiest engine of the game's adapter, -1 while unknown. On NVIDIA
// adapters the driver's own utilization (NVML, as nvidia-smi reads it) counts too, the higher of
// the two: for F1 2020's DX12 renderer the Windows 3D engine read 48-56% while NVIDIA read
// 86-99%, and the frame rate followed the pixel count (GPU-bound). Stop signals the worker and
// never waits for it.
class GpuUsageSampler {
public:
    GpuUsageSampler()=default;
    GpuUsageSampler(const GpuUsageSampler&)=delete;
    GpuUsageSampler& operator=(const GpuUsageSampler&)=delete;
    ~GpuUsageSampler() {Stop();}
    bool Start(ID3D11Device* device);
    bool Start(const GpuAdapter& adapter);
    double Percent() const;
    // Whether NVML found the adapter (after the first sample): its reading counts besides the Windows counters.
    bool UsesDriver() const;
    void Stop();
private:
    std::shared_ptr<GpuCounterState> state_;
};
}
