#pragma once
#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>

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
