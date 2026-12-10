#pragma once
#include <windows.h>
#include <d3d12.h>
#include <dxgi.h>

// Research only (ProJict 15dd1eec, docs/research/last-frame.md): where F1 2020 writes the last frame's picture
// (eaid://ego_package/lastframe: the trackside video walls and refraction read it). F12020VR_RESEARCH_LAST_FRAME=
// "<seconds>": that long after the first Present, four frames of every command list's copies between textures and
// binds of render targets of about the back buffer's size are logged in submission order, with the textures' debug
// names when the game gave them any. Excludes the HUD panel, the frame map and the draw recorder (the same hooks).
// Never changes a call or its result.
namespace f12020vr::researchlastframe {
using Logger=void (*)(const char*,...);
bool Requested() noexcept;
void Install(ID3D12Device* device,ID3D12CommandQueue* queue,IDXGISwapChain* chain,Logger log) noexcept;
// Before each Present of the game window.
void OnPresent() noexcept;
}
