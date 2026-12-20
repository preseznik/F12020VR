#pragma once
#include "performance_stats.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdint>
#include <vector>

namespace f12020vr {
// GRID2VR's headset FPS / GPU strip (#4896ffd3) as GRID Autosport VR draws it (bridge/performance_display.cpp,
// d980898), with F12020VR's CPU: "FPS 89.9/90  GPU 72%  CPU 45%" in its small bitmap font, so it needs no desktop font
// services, with the frame rate in amber while it is below 95% of the headset's. FPS counts submitted stereo frames;
// GPU is the adapter's busiest engine; CPU is the game's busiest thread or all processors together, the higher
// (cpu_usage.h). Redrawn at most once per second. Render thread only.
class PerformanceStrip {
public:
    static constexpr unsigned Width=832,Height=64;
    static constexpr uint32_t Background=0xff181818,Accent=0xff3030df,Text=0xffeeeeee,Dipping=0xff20b0ff;
    // Opaque R8G8B8A8 pixels (0xAABBGGRR); a negative fps, GPU or CPU value shows N/A, a displayHz of 0 leaves the rate out.
    // multiplier: frame generation's headset frames per stereo pair ("FPS 45.0x2/90"; amber below 95% of the headset's
    // rate once multiplied).
    static std::vector<uint32_t> Pixels(double fps,double displayHz,double gpuPercent,double cpuPercent=-1,unsigned multiplier=1);
    void Submitted(uint64_t milliseconds) { rate_.Frame(milliseconds); }
    double Fps() const { return rate_.Fps(); }
    // The strip for TexturePresenter's Opaque mode, or nullptr.
    ID3D11Texture2D* Render(ID3D11Device* device,uint64_t milliseconds,double gpuPercent,double displayHz=0,double cpuPercent=-1) noexcept;
private:
    SubmittedFrameRate rate_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture_;
    uint64_t updated_{};
    bool drawn_{};
};
}
