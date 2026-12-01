#pragma once
#include <windows.h>
#include <dxgi1_4.h>
#include "diagnostics.h"

// The DX12 proxy's observer (dxgi.dll, F1_2020_dx12.exe, the VR target since 2026-12-01). Gated on the executable's
// SHA-256 like the D3D11 proxy: any other host only gets the forwarded exports. Observes the factory's swapchain
// creation (the game's D3D12 command queue comes with it) and every Present; installs background play.
namespace f12020vr::dx12 {
// DllMain, process attach: only remembers which window was in front, for lab runs that give it back.
void ProcessAttach() noexcept;
// After the system CreateDXGIFactory* succeeded.
void ObserveFactory(IUnknown* factory) noexcept;
void ReadStatus(F12020VRStatus& status) noexcept;
}
