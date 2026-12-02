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

// The in-game seat and HUD menu (GRIDAUTOSPORTVR's panel): one panel with Seat, HUD and Wheel pages, worked from the
// keyboard, an Xbox controller or wheel buttons (vr_menu_input.h maps them to actions). Game independent; the renderer
// feeds it the actions held each frame and shows its state.
//
// Open (Tab, left-stick click or a bound wheel button) opens the panel and, pressed again, saves and closes it; Save
// (Enter, A) saves and closes; Cancel (Esc, B) closes and puts back what the panel opened with; Page (H, Y) goes to the
// next page; Reset (Backspace, View) resets the page. The modifier (Shift, X) changes what the directions do.
// - Seat page: Up / Down move the head up and down, Left / Right back and forward, with the modifier left and right:
//   5 mm a press, then 5 cm/s while held (DiRT2VR). The offset is millimetres right / up / forward of the tracked head,
//   within 500.
// - HUD page: the directions move the HUD 1 cm; with the modifier, Up / Down bring it closer or further (5 cm within
//   1 m, else 10 cm) and Left / Right make it smaller or larger (5 %), as Page Up / Page Down (LB / RB) and - / + (LT /
//   RT) do. Follow (F, right-stick click) switches following the view.
// - Wheel page: a wheel button for each action. Up / Down pick the action, Save listens for the next wheel button,
//   Cancel stops listening, Reset clears the binding. A wheel's hat works as the directions without a binding.
// Held directions and sizes repeat ten times a second after 0.35 s.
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
enum class PageKind { Seat, Hud, Wheel };

// The Wheel page's rows: the actions a wheel button can be bound to, and their names in wheel.txt.
constexpr Action Bindable[]={Open,Up,Down,Left,Right,Sideways,Page,Save,Cancel,Reset,Follow};
constexpr unsigned BindableCount=sizeof(Bindable)/sizeof(Bindable[0]);
constexpr const char* BindableNames[BindableCount]={"open","up","down","left","right","modifier","page","save","cancel","reset","follow"};
// A wheel button: the device (DirectInput instance GUID, as text) and its button index; button -1: none.
struct WheelButton {
    std::string device;
    int button=-1;
    bool operator==(const WheelButton&) const=default;
    bool Bound() const { return button>=0 && !device.empty(); }
};
using WheelBindings=std::array<WheelButton,BindableCount>;
// wheel.txt: a line for each bound action, "name device button", e.g. "open {6f1d2b61-d5a0-11cf-bfc7-444553540000} 4".
inline std::string FormatBindings(const WheelBindings& bindings) {
    std::string text;
    for(unsigned i=0;i<BindableCount;++i)
        if(bindings[i].Bound()) text+=std::string(BindableNames[i])+" "+bindings[i].device+" "+std::to_string(bindings[i].button)+"\n";
    return text;
}
// Unknown lines and malformed values are skipped; the rest is kept.
inline WheelBindings ParseBindings(std::string_view text) {
    WheelBindings bindings{};
    while(!text.empty()) {
        const auto end=text.find('\n');
        auto line=text.substr(0,end);
        text=end==std::string_view::npos ? std::string_view{} : text.substr(end+1);
        while(!line.empty() && (line.back()=='\r' || line.back()==' ')) line.remove_suffix(1);
        const auto first=line.find(' '),last=line.rfind(' ');
        if(first==std::string_view::npos || last==first) continue;
        const auto name=line.substr(0,first),device=line.substr(first+1,last-first-1),number=line.substr(last+1);
        int button{};
        const auto result=std::from_chars(number.data(),number.data()+number.size(),button);
        if(result.ec!=std::errc{} || result.ptr!=number.data()+number.size() || button<0 || button>=128 || device.empty() || device.size()>64) continue;
        for(unsigned i=0;i<BindableCount;++i) if(name==BindableNames[i]) bindings[i]={std::string(device),button};
    }
    return bindings;
}

class Menu {
public:
    static constexpr double RepeatDelay=.35,RepeatInterval=.1;
    static constexpr int SeatStep=5,HudStep=1,SizeStep=5;

    Menu(Seat seat={},HudPlacement hud={},WheelBindings wheel={}) : seat_(seat),hud_(hud),wheel_(std::move(wheel)) {}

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
        const auto pressed=[&](Action a) { return ticks[a] && heldFor_[a]==0; }; // once per press, no repeat
        bool changed{};
        if(pressed(Open)) {
            if(open_) Close(true);
            else { open_=true; openedSeat_=seat_; openedHud_=hud_; openedWheel_=wheel_; page_=PageKind::Seat; listening_=false; }
            return Changed();
        }
        if(!open_) return false;
        if(page_==PageKind::Wheel && listening_) {
            // Waiting for a wheel button (WheelPressed): Cancel stops waiting, nothing else counts.
            if(pressed(Cancel)) { listening_=false; return Changed(); }
            return false;
        }
        if(pressed(Cancel)) { seat_=openedSeat_; hud_=openedHud_; wheel_=openedWheel_; open_=false; return Changed(); }
        if(pressed(Page)) { page_=page_==PageKind::Seat ? PageKind::Hud : page_==PageKind::Hud ? PageKind::Wheel : PageKind::Seat; changed=true; }
        const bool modifier=held[Sideways];
        if(page_==PageKind::Wheel) {
            if(pressed(Save)) { listening_=true; return Changed(); }
            if(pressed(Reset)) { wheel_[selected_]={}; changed=true; }
            const int steps=int(ticks[Down])-int(ticks[Up]);
            const unsigned next=unsigned(std::clamp(int(selected_)+steps,0,int(BindableCount)-1));
            if(next!=selected_) { selected_=next; changed=true; }
        } else {
            if(pressed(Save)) { Close(true); return Changed(); }
            if(pressed(Reset)) { if(page_==PageKind::Seat) seat_={}; else hud_=HudPlacement{}; changed=true; }
        }
        if(page_==PageKind::Seat) {
            const auto move=[&](int& value,int steps) { const int next=std::clamp(value+steps*SeatStep,-Seat::Limit,Seat::Limit); changed|=next!=value; value=next; };
            move(seat_.up,int(ticks[Up])-int(ticks[Down]));
            if(modifier) move(seat_.right,int(ticks[Right])-int(ticks[Left]));
            else move(seat_.forward,int(ticks[Right])-int(ticks[Left]));
        } else if(page_==PageKind::Hud) {
            const auto move=[&](int& value,int steps,int low,int high,int step) { const int next=std::clamp(value+steps*step,low,high); changed|=next!=value; value=next; };
            // The modifier turns the directions into distance (up: closer) and size (right: larger).
            const unsigned closer=ticks[Closer]+(modifier ? ticks[Up] : 0),further=ticks[Further]+(modifier ? ticks[Down] : 0);
            const unsigned smaller=ticks[Smaller]+(modifier ? ticks[Left] : 0),larger=ticks[Larger]+(modifier ? ticks[Right] : 0);
            if(!modifier) {
                move(hud_.up,int(ticks[Up])-int(ticks[Down]),HudPlacement::MinUp,HudPlacement::MaxUp,HudStep);
                move(hud_.right,int(ticks[Right])-int(ticks[Left]),HudPlacement::MinRight,HudPlacement::MaxRight,HudStep);
            }
            move(hud_.size,int(larger)-int(smaller),HudPlacement::MinSize,HudPlacement::MaxSize,SizeStep);
            for(unsigned i=0;i<closer+further;++i) {
                const bool nearer=i<closer;
                // Centimetre steps: 5 within 1 m, else 10.
                int centimetres=int(std::lround(hud_.distance*100.f));
                const int step=(nearer ? centimetres<=100 : centimetres<100) ? 5 : 10;
                centimetres=std::clamp(centimetres+(nearer ? -step : step),int(std::lround(HudPlacement::MinDistance*100)),int(std::lround(HudPlacement::MaxDistance*100)));
                const float distance=float(centimetres)/100.f;
                changed|=distance!=hud_.distance; hud_.distance=distance;
            }
            if(pressed(Follow)) { hud_.follow=!hud_.follow; changed=true; }
        }
        // The modifier changes what the directions do: the panel shows it.
        if(modifier!=sideways_) { sideways_=modifier; changed|=page_!=PageKind::Wheel; }
        return changed ? Changed() : false;
    }

    // A wheel button went down (vr_menu_input.h): on the Wheel page, while listening, it is bound to the selected action
    // (and taken off any other action it had).
    bool WheelPressed(const std::string& device,int button) {
        if(!open_ || page_!=PageKind::Wheel || !listening_ || device.empty() || button<0) return false;
        const WheelButton bound{device,button};
        for(auto& binding:wheel_) if(binding==bound) binding={};
        wheel_[selected_]=bound; listening_=false;
        return Changed();
    }

    bool IsOpen() const { return open_; }
    PageKind CurrentPage() const { return page_; }
    bool SidewaysHeld() const { return sideways_; }
    bool Listening() const { return open_ && page_==PageKind::Wheel && listening_; }
    unsigned Selected() const { return selected_; }
    const Seat& CurrentSeat() const { return seat_; }
    const HudPlacement& CurrentHud() const { return hud_; }
    const WheelBindings& Wheel() const { return wheel_; }
    // Bumps on every change shown: the panel's picture is redrawn when it differs.
    uint64_t Version() const { return version_; }
    // True once after the panel saved (Open again or Save): the caller writes the values.
    bool TakeSaved() { const bool saved=saved_; saved_=false; return saved; }
    // 3D stopped (a menu, a pause, a video): the panel closes as Cancel would close it.
    void Dismiss() { if(open_) { seat_=openedSeat_; hud_=openedHud_; wheel_=openedWheel_; open_=false; listening_=false; Changed(); } }

private:
    void Close(bool save) { open_=false; listening_=false; if(save) saved_=true; }
    bool Changed() { ++version_; return true; }
    Seat seat_,openedSeat_;
    HudPlacement hud_,openedHud_;
    WheelBindings wheel_,openedWheel_;
    PageKind page_=PageKind::Seat;
    unsigned selected_{};
    bool open_{},saved_{},sideways_{},listening_{};
    uint64_t version_{1};
    std::array<double,ActionCount> heldFor_{[] { std::array<double,ActionCount> a{}; a.fill(-1); return a; }()};
};
}
