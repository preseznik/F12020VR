#pragma once
#include "vr_menu.h"
#include <cstdint>
#include <memory>
#include <vector>

namespace f12020vr {
// The seat and HUD menu's picture (vr_menu.h): GDI+ into memory, premultiplied BGRA rows of Width*4 bytes, for the
// headset's panel quad (XrRuntime's seat panel, Width x Height). Redrawn only when the menu's version changes.
class MenuPanelImage {
public:
    static constexpr unsigned Width=768,Height=1024;
    MenuPanelImage();
    ~MenuPanelImage();
    MenuPanelImage(const MenuPanelImage&)=delete;
    MenuPanelImage& operator=(const MenuPanelImage&)=delete;
    // The picture for the menu's state, or nullptr if GDI+ is unavailable. changed: drawn anew by this call.
    const uint8_t* Render(const vrmenu::Menu& menu,bool& changed) noexcept;
private:
    struct Gdi;
    std::unique_ptr<Gdi> gdi_;
    std::vector<uint8_t> pixels_;
    uint64_t drawn_{};
};
}
