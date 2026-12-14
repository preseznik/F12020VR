#pragma once
// AMD FidelityFX Super Resolution 1 for the 3D eyes (docs/research/fsr-upscaling.md): the game renders each eye at the
// render scale's size, and instead of the headset runtime stretching that image (bilinear, in its lens pass), EASU
// upscales it to the eye image's size and RCAS sharpens it. Recorded by D3D12QueueCopy::Copy on the game's queue, in
// place of the 1:1 copy. Game-independent; tested on WARP (tests/native/fsr_upscale_test.cpp).
#include "d3d12_copy.h"
#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>

namespace f12020vr {
class FsrUpscale final : public D3D12ImageFilter {
public:
    // AMD's default sharpness: 0.2 stops below the sharpest (0); 2 is soft.
    static constexpr float DefaultSharpness=0.2f;
    // backFormat: an 8-bit RGBA or BGRA format (the image's family); the output at least the input's size and at most
    // 16384 on a side. Creates the textures, views and pipelines; false leaves nothing behind.
    bool Initialize(ID3D12Device* device,DXGI_FORMAT backFormat,UINT inputWidth,UINT inputHeight,UINT outputWidth,UINT outputHeight,
                    float sharpness=DefaultSharpness);
    void Reset() noexcept;
    bool Ready() const noexcept { return easu_!=nullptr; }
    UINT InputWidth() const noexcept override { return inputWidth_; }
    UINT InputHeight() const noexcept override { return inputHeight_; }
    UINT OutputWidth() const noexcept override { return outputWidth_; }
    UINT OutputHeight() const noexcept override { return outputHeight_; }
    // back in COPY_SOURCE, image in COPY_DEST (both stay so): the back buffer's top-left input rectangle, upscaled and
    // sharpened, into the image's top-left output rectangle.
    void Record(ID3D12GraphicsCommandList* list,ID3D12Resource* back,ID3D12Resource* image) override;
private:
    Microsoft::WRL::ComPtr<ID3D12RootSignature> root_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> easu_,rcas_;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap_;
    // source: the back buffer's copy (COPY_DEST between uses); upscaled: EASU's output (UNORDERED_ACCESS); sharpened:
    // RCAS's output (UNORDERED_ACCESS), copied into the image.
    Microsoft::WRL::ComPtr<ID3D12Resource> source_,upscaled_,sharpened_;
    UINT descriptorSize_{};
    UINT inputWidth_{},inputHeight_{},outputWidth_{},outputHeight_{};
    std::array<uint32_t,16> easuConstants_{};
    std::array<uint32_t,4> rcasConstants_{};
};
}
