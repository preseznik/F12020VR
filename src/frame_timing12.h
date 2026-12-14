#pragma once
#include <windows.h>
#include <d3d12.h>
#include <dxgi.h>
#include <filesystem>

namespace f12020vr::frametiming12 {
// The 3D session's performance summary on the DX12 path: performance-summary.json in the session's log folder, GRID2VR's
// schema 1 (performance_summary.h, as frame_timing.h writes it for D3D11), read by the launcher's Recommend for this PC.
// One frame is one headset frame: alternate-eye 3D renders it as two game frames, so its blocked time is xrWaitFrame
// plus both game frames' Present (SessionPerformance::GamePresent). There are no GPU timestamps (gpuMs stays empty);
// the GPU's load comes from the Windows adapter counters. Written every 5 s, so a game closed any way leaves a summary.
// Every call is ignored unless made on the thread that started it (the game's Present thread), and none changes a call.
struct Headset { unsigned width{},height{},scale{}; }; // the headset's per-eye size and the render scale used, 0 if unknown
bool Start(ID3D12Device* device,IDXGISwapChain* chain,const std::filesystem::path& output,Headset headset) noexcept;
LONGLONG Now() noexcept;
// After xrWaitFrame returned; started is Now() taken before it.
void Wait(LONGLONG started,LONGLONG periodNanoseconds) noexcept;
// A headset frame was submitted: a stereo pair, or the virtual screen.
void Submitted(bool stereo) noexcept;
// After the game's own Present returned; started is Now() taken just before it.
void Presented(LONGLONG started) noexcept;
// Whether the GPU load includes the NVIDIA driver's own reading (NVML found the adapter; known after a second).
bool DriverLoad() noexcept;
// The adapter's GPU load in percent as the summary records it (the headset's FPS / GPU strip), -1 while unknown.
double GpuPercent() noexcept;
// The processor's load (cpu_usage.h): the higher of the game's busiest thread and all processors together, and each
// alone; -1 while unknown.
double CpuPercent() noexcept;
double CpuThreadPercent() noexcept;
double CpuTotalPercent() noexcept;
void Stop() noexcept;
}
