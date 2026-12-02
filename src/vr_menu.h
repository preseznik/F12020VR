#pragma once
#include "hud_placement.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>

// The in-game seat and HUD menu (GRIDAUTOSPORTVR's panel, keyboard first): one panel with a Seat page and a HUD page.
// Game independent; the renderer feeds it the actions held each frame and shows its state.
//
// Keys (vr_menu_input.h maps them): Tab opens the panel and, pressed again, saves and closes it; Enter saves and closes;
// Esc closes and puts back the values the panel opened with; H switches the page; Backspace resets the page.
// - Seat page: Up / Down move the head up and down, Left / Right back and forward, Shift+Left / Right sideways: 5 mm a
//   press, then 5 cm/s while held (DiRT2VR). The offset is millimetres right / up / forward of the tracked head, ±500.
// - HUD page: arrows move the HUD 1 cm, Page Up / Page Down bring it closer or further (5 cm within 1 m, else 10 cm),
//   - and + make it smaller or larger (5 %), F switches following the view. Held keys repeat ten times a second.
namespace f12020vr::vrmenu {
struct Seat {
    static constexpr int Limit=500;
    int right{},up{},forward{}; // millimetres
    bool operator==(const Seat&) const=default;
    bool Valid() const { return std::abs(right)<=Limit && std::abs(up)<=Limit && std::abs(forward)<=Limit; }
    // F12020VR_SEAT and seat.txt: "right up forward", e.g. "0 -15 20".
    static bool Parse(std::string_view text,Seat& output) {
        Seat value; const char* position=text.data(); const char* end=text.data()+text.size();
        auto field=[&](int& target,bool last) {
            const auto result=std::from_chars(position,end,target);
            if(result.ec!=std::errc{} || result.ptr==position) return false;
            position=result.ptr;
            if(last) return position==end;
            if(position==end || *position!=' ') return false;
            ++position; return true;
        };
        if(text.empty() || !field(value.right,false) || !field(value.up,false) || !field(value.forward,true) || !value.Valid()) return false;
        output=value; return true;
    }
    std::string Format() const { return std::to_string(right)+" "+std::to_string(up)+" "+std::to_string(forward); }
};

enum Action : unsigned { Open, Up, Down, Left, Right, Sideways, Closer, Further, Smaller, Larger, Follow, Page, Save, Cancel, Reset, ActionCount };
using Held=std::array<bool,ActionCount>;
enum class PageKind { Seat, Hud };

class Menu {
public:
    static constexpr double RepeatDelay=.35,RepeatInterval=.1;
    static constexpr int SeatStep=5,HudStep=1,SizeStep=5;

    Menu(Seat seat={},HudPlacement hud={}) : seat_(seat),hud_(hud) {}

    // One frame: the actions held now and the seconds since the last call. True when anything shown changed.
    bool Update(const Held& held,double seconds) {
        seconds=std::clamp(seconds,0.0,.1);
        std::array<unsigned,ActionCount> ticks{};
        for(unsigned a=0;a<ActionCount;++a) {
            if(!held[a]) { heldFor_[a]=-1; continue; }
            if(heldFor_[a]<0) { heldFor_[a]=0; ticks[a]=1; continue; }
            // Held: after RepeatDelay, one more tick every RepeatInterval.
            const double before=heldFor_[a],after=before+seconds;
            heldFor_[a]=after;
            const auto count=[](double t) { return t<RepeatDelay ? 0.0 : std::floor((t-RepeatDelay)/RepeatInterval)+1; };
            ticks[a]=unsigned(count(after)-count(before));
        }
        const bool pressed[ActionCount]{
            ticks[Open] && heldFor_[Open]==0,ticks[Up]>0,ticks[Down]>0,ticks[Left]>0,ticks[Right]>0,false,ticks[Closer]>0,ticks[Further]>0,
            ticks[Smaller]>0,ticks[Larger]>0,ticks[Follow] && heldFor_[Follow]==0,ticks[Page] && heldFor_[Page]==0,ticks[Save] && heldFor_[Save]==0,
            ticks[Cancel] && heldFor_[Cancel]==0,ticks[Reset] && heldFor_[Reset]==0};
        bool changed{};
        if(pressed[Open]) {
            if(open_) { Close(true); }
            else { open_=true; openedSeat_=seat_; openedHud_=hud_; page_=PageKind::Seat; }
            return Changed();
        }
        if(!open_) return false;
        if(pressed[Cancel]) { seat_=openedSeat_; hud_=openedHud_; open_=false; return Changed(); }
        if(pressed[Save]) { Close(true); return Changed(); }
        if(pressed[Page]) { page_=page_==PageKind::Seat ? PageKind::Hud : PageKind::Seat; changed=true; }
        if(pressed[Reset]) { if(page_==PageKind::Seat) seat_={}; else hud_=HudPlacement{}; changed=true; }
        if(page_==PageKind::Seat) {
            const bool sideways=held[Sideways];
            const auto move=[&](int& value,int steps) { const int next=std::clamp(value+steps*SeatStep,-Seat::Limit,Seat::Limit); changed|=next!=value; value=next; };
            move(seat_.up,int(ticks[Up])-int(ticks[Down]));
            if(sideways) move(seat_.right,int(ticks[Right])-int(ticks[Left]));
            else move(seat_.forward,int(ticks[Right])-int(ticks[Left]));
        } else {
            const auto move=[&](int& value,int steps,int low,int high,int step) { const int next=std::clamp(value+steps*step,low,high); changed|=next!=value; value=next; };
            move(hud_.up,int(ticks[Up])-int(ticks[Down]),HudPlacement::MinUp,HudPlacement::MaxUp,HudStep);
            move(hud_.right,int(ticks[Right])-int(ticks[Left]),HudPlacement::MinRight,HudPlacement::MaxRight,HudStep);
            move(hud_.size,int(ticks[Larger])-int(ticks[Smaller]),HudPlacement::MinSize,HudPlacement::MaxSize,SizeStep);
            for(unsigned i=0;i<ticks[Closer]+ticks[Further];++i) {
                const bool closer=i<ticks[Closer];
                // Centimetre steps: 5 within 1 m, else 10.
                int centimetres=int(std::lround(hud_.distance*100.f));
                const int step=(closer ? centimetres<=100 : centimetres<100) ? 5 : 10;
                centimetres=std::clamp(centimetres+(closer ? -step : step),int(std::lround(HudPlacement::MinDistance*100)),int(std::lround(HudPlacement::MaxDistance*100)));
                const float distance=float(centimetres)/100.f;
                changed|=distance!=hud_.distance; hud_.distance=distance;
            }
            if(pressed[Follow]) { hud_.follow=!hud_.follow; changed=true; }
        }
        // Shift changes what Left / Right do on the seat page: the panel shows it.
        if(held[Sideways]!=sideways_) { sideways_=held[Sideways]; changed|=page_==PageKind::Seat; }
        return changed ? Changed() : false;
    }

    bool IsOpen() const { return open_; }
    PageKind CurrentPage() const { return page_; }
    bool SidewaysHeld() const { return sideways_; }
    const Seat& CurrentSeat() const { return seat_; }
    const HudPlacement& CurrentHud() const { return hud_; }
    // Bumps on every change shown: the panel's picture is redrawn when it differs.
    uint64_t Version() const { return version_; }
    // True once after the panel saved (Tab again or Enter): the caller writes the values.
    bool TakeSaved() { const bool saved=saved_; saved_=false; return saved; }
    // 3D stopped (a menu, a pause, a video): the panel closes as Esc would close it.
    void Dismiss() { if(open_) { seat_=openedSeat_; hud_=openedHud_; open_=false; Changed(); } }

private:
    void Close(bool save) { open_=false; if(save) saved_=true; }
    bool Changed() { ++version_; return true; }
    Seat seat_,openedSeat_;
    HudPlacement hud_,openedHud_;
    PageKind page_=PageKind::Seat;
    bool open_{},saved_{},sideways_{};
    uint64_t version_{1};
    std::array<double,ActionCount> heldFor_{[] { std::array<double,ActionCount> a{}; a.fill(-1); return a; }()};
};
}
