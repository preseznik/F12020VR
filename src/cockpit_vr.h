#pragma once
#include <openxr/openxr.h>
#include <cstdint>

// Head-tracked stereo for F1 2020's main view (ProJict 67f01b81, 463ba39c). The set-camera command handler (DX11
// 148a2e0, docs/research/render-boundary.md; DX12 1497ae0, docs/research/dx12-camera.md) receives each eye's pose and
// field of view in its payload, so the engine derives projection, view, g_scene and shadow cascades itself. One eye per game frame for now (alternate-eye rendering);
// the Present thread owns the headset frame and publishes the eye, the render job threads apply it.
namespace f12020vr::cockpit {
using Logger=void (*)(const char*,...);
using CameraObserver=void (*)(uintptr_t handler,const int* command,const float* payload,uintptr_t returnAddress);

// The executable the proxy gated on (its SHA-256): each has its own handler RVA, entry bytes and payload layout.
enum class Executable { Dx11, Dx12 };

// The launcher's stereo session (F12020VR_STEREO=1) asked for it.
bool Requested() noexcept;
// Hooks the executable's set-camera handler after its bytes match. The research proxy's camera observer, when given,
// sees every command first.
bool Install(Executable executable,Logger log,CameraObserver observer=nullptr) noexcept;

// Present thread: the eye the next game frame renders (relative to the recentered reference, metres).
struct EyeRequest {
    uint64_t id{};
    unsigned eye{};
    XrPosef pose{{0,0,0,1},{0,0,0}};
    XrFovf fov{};
};
void Publish(const EyeRequest& request) noexcept;
// No eye: the game renders its own camera (menus, the virtual screen, a stopped headset session).
void Withdraw() noexcept;
// Which request the main view's camera used since the last call, or false when it was not seen.
bool TakeUsed(uint64_t& id,unsigned& eye) noexcept;
// Whether the main view showed a 3D scene (the driving view) since the last call, with or without a request.
// Intro videos, menus and loading screens never count: they stay on the virtual screen.
bool TakeSeen() noexcept;
// Diagnostics only: whether a video plays (videoplayback::Playing), for the camera activity log.
void SetVideoQuery(bool (*playing)() noexcept) noexcept;
// The back buffer's aspect (width / height), for recognising the main view.
void SetSceneAspect(float aspect) noexcept;
}
