#pragma once
#include "vr_menu.h"
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace f12020vr {
// What the picture shows besides the menu's state: the Xbox controller's hints instead of the keyboard's, and the
// Wheel page's bound buttons as text ("" when unbound).
struct MenuPanelStyle {
    bool pad{};
    std::array<std::wstring,vrmenu::BindableCount> wheel{};
    bool operator==(const MenuPanelStyle&) const=default;
};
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
    const uint8_t* Render(const vrmenu::Menu& menu,const MenuPanelStyle& style,bool& changed) noexcept;
private:
    struct Gdi;
    std::unique_ptr<Gdi> gdi_;
    std::vector<uint8_t> pixels_;
    uint64_t drawn_{};
    MenuPanelStyle drawnStyle_;
};
}
