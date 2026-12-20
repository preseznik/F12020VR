#pragma once
#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <cstdint>

// The picture on F1 2020's trackside video walls (ProJict 15dd1eec, docs/research/last-frame.md). In the middle of each
// frame the game copies the scene so far (mainRenderTarget.image) into lastframe.image; what it draws afterwards
// (refraction) reads this frame's copy, but the video walls are drawn before it and show the frame before's. In
// alternate-eye 3D that is the other eye's picture: each eye saw another picture on the same wall. This finds the
// texture (by the debug name the game gives it) and follows its resource state, so the Present thread can keep one
// picture for both eyes of a pair (screen_vr12.cpp).
namespace f12020vr::lastframe {
using Logger=void (*)(const char*,...);
// 3D sessions, unless a lab turns it off (F12020VR_RESEARCH_VIDEO_WALLS=0) to compare.
bool Requested() noexcept;
// Hooks the command lists' CopyResource, CopyTextureRegion and ResourceBarrier; no call is ever changed.
bool Install(ID3D12Device* device,Logger log) noexcept;
// The game's last-frame texture and the state the frame's command lists leave it in, once both are known.
bool Current(Microsoft::WRL::ComPtr<ID3D12Resource>& texture,D3D12_RESOURCE_STATES& state) noexcept;
}

// The main view's depth for frame generation (docs/research/frame-generation.md): F1 2020's G-buffer depth texture, found
// by the debug name the game gives it among the textures its command lists move into or out of DEPTH_WRITE (the same
// hooks as the video walls': lastframe::Install), and the state the last recorded barrier left its depth plane in.
namespace f12020vr::eyedepth {
// 3D sessions with frame generation (F12020VR_FRAME_GENERATION=2x).
bool Requested() noexcept;
// The G-buffer depth as the game left its frame: by default our copy of it, made in the game's own command list where
// its depth pass ends (sequence: how many such copies so far); with F12020VR_RESEARCH_DEPTH_COPY=present the game's own
// texture in the state its last recorded barrier left it in (sequence 0).
bool Current(Microsoft::WRL::ComPtr<ID3D12Resource>& texture,D3D12_RESOURCE_STATES& state,uint64_t* sequence=nullptr) noexcept;
}

// Research (F12020VR_RESEARCH_TAA_EYES=own, ProJict 7f002fdd, docs/research/each-eye.md "Each eye its own TAA history"):
// F1 2020's TAA ping-pongs taa_result1 / taa_result2, so in alternate-eye 3D each eye's frame reads the other eye's
// output as its history. This finds both textures by their debug names among the textures the command lists move into
// or out of RENDER_TARGET or UNORDERED_ACCESS (the same hooks as the video walls': lastframe::Install), follows their
// states, and tells which one the frame wrote last: the one the next frame reads as its history.
namespace f12020vr::taahistory {
bool Requested() noexcept;
// With Requested, F12020VR_RESEARCH_TAA_PARITY=hold: a pair's right-eye frame keeps the left one's frame parity (the global
// the camera's per-frame copy 128b070 flips, which picks each ping-pong pair's current half), so it reads the previous
// pair's data as the left frame does (cockpit_vr.cpp).
bool ParityHeld() noexcept;
// written: the texture moved into RENDER_TARGET or UNORDERED_ACCESS most recently (this frame's TAA output), other: the
// other one; each with the state its last recorded barrier left it in. writes: how many such moves so far (diagnostics).
bool Current(Microsoft::WRL::ComPtr<ID3D12Resource>& written,D3D12_RESOURCE_STATES& writtenState,Microsoft::WRL::ComPtr<ID3D12Resource>& other,
             D3D12_RESOURCE_STATES& otherState,uint64_t& writes) noexcept;
}
