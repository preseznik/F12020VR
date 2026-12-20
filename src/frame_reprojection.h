#pragma once
// Frame generation's generator (docs/research/frame-generation.md): the last real pair's eye, moved with its G-buffer
// depth to the generated frame's eye. Each pixel moves either with the world (the game's camera moved: the car) or with
// the car (only the head moved: the cockpit and the car's body), whichever the pair before agrees with; where the last
// pair hides what the new view shows, the pair before fills in. Recorded on the game's queue (D3D12QueueCopy::Run) as
// four compute passes per eye (frame_reprojection.hlsl). Game-independent; the matrices come from the caller.
#include <windows.h>
#include <d3d12.h>
#include <openxr/openxr.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>

namespace f12020vr {
class FrameReprojection {
public:
    // Row-vector 4×4 transforms (v' = v · M) between eye spaces (metres, looking down -Z): [0] for what moves with the
    // world, [1] for what moves with the car.
    using Matrix=std::array<float,16>;
    struct Motion { std::array<Matrix,2> bToG,bToA,gToB,gToA; };
    // One eye of a real pair: its picture (typeless storage of the eye images' family, resting in RENDER_TARGET), its
    // depth plane (a depth typeless group, resting in NON_PIXEL_SHADER_RESOURCE), its view's angles and depth planes, and
    // the depth's top-left part that holds the picture (the game's render size; 0: all of it).
    struct Eye {
        ID3D12Resource* color{};
        ID3D12Resource* depth{};
        XrFovf fov{};
        float nearPlane{},farPlane{};
        UINT depthWidth{},depthHeight{};
    };
    static constexpr unsigned Tables=64; // descriptor tables and constants used in turn: never one the GPU still reads
    // colorFormat: the eye images' (8-bit RGBA or BGRA family); width x height: their size.
    bool Initialize(ID3D12Device* device,DXGI_FORMAT colorFormat,UINT width,UINT height);
    void Reset() noexcept;
    bool Ready() const noexcept { return resolve_!=nullptr; }
    UINT Width() const noexcept { return width_; }
    UINT Height() const noexcept { return height_; }
    // Records the passes for one eye (0 or 1) into Output(eye), left in UNORDERED_ACCESS. a.color null: no pair before.
    // b's and a's pictures go to NON_PIXEL_SHADER_RESOURCE and back to RENDER_TARGET.
    bool Record(ID3D12GraphicsCommandList* list,unsigned eye,const Eye& b,const Eye& a,const XrFovf& g,const Motion& motion);
    ID3D12Resource* Output(unsigned eye) const noexcept { return eye<2 ? output_[eye].Get() : nullptr; }
private:
    Microsoft::WRL::ComPtr<ID3D12Device> device_;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> root_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> clear_,splat_,fill_,resolve_;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap_;
    Microsoft::WRL::ComPtr<ID3D12Resource> keys_,filled_,constants_;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,2> output_;
    uint8_t* mapped_{};
    UINT width_{},height_{},descriptorSize_{};
    DXGI_FORMAT unorm_=DXGI_FORMAT_UNKNOWN;
    unsigned next_{};
};
}
