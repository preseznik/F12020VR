#pragma once
#include "performance_stats.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdint>
#include <vector>

namespace f12020vr {
// GRID2VR's headset FPS / GPU strip (#4896ffd3) as GRID Autosport VR draws it (bridge/performance_display.cpp,
// d980898): "FPS 89.9/90  GPU 72%" in its small bitmap font, so it needs no desktop font services, with the frame rate
// in amber while it is below 95% of the headset's. FPS counts submitted stereo frames; GPU is the adapter's busiest
// engine. Redrawn at most once per second. Render thread only.
class PerformanceStrip {
public:
    static constexpr unsigned Width=640,Height=64;
    static constexpr uint32_t Background=0xff181818,Accent=0xff3030df,Text=0xffeeeeee,Dipping=0xff20b0ff;
    // Opaque R8G8B8A8 pixels (0xAABBGGRR); a negative fps or GPU value shows N/A, a displayHz of 0 leaves the rate out.
    static std::vector<uint32_t> Pixels(double fps,double displayHz,double gpuPercent);
    void Submitted(uint64_t milliseconds) { rate_.Frame(milliseconds); }
    double Fps() const { return rate_.Fps(); }
    // The strip for TexturePresenter's Opaque mode, or nullptr.
    ID3D11Texture2D* Render(ID3D11Device* device,uint64_t milliseconds,double gpuPercent,double displayHz=0) noexcept;
private:
    SubmittedFrameRate rate_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture_;
    uint64_t updated_{};
    bool drawn_{};
};
}
