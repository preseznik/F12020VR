#pragma once
#include <charconv>
#include <cmath>
#include <type_traits>
#include <string>
#include <string_view>
#include <system_error>

namespace f12020vr {
// The HUD panel's placement (GRIDAUTOSPORTVR's settings): follow the view, or stay where the player recentered;
// distance 0.15-20 m, size 10-200 % (100 %: as wide as it is far away, about 53 degrees, so the panel keeps its
// angular size at any distance), sideways -100 to +100 cm and height -100 to +60 cm. The launcher passes
// F12020VR_HUD="follow distance size right up", e.g. "0 1.00 100 0 0" (invariant format, any locale).
struct HudPlacement {
    static constexpr float MinDistance=.15f,MaxDistance=20.f,DefaultDistance=1.f;
    static constexpr int MinSize=10,MaxSize=200,DefaultSize=100,MinRight=-100,MaxRight=100,MinUp=-100,MaxUp=60;
    bool follow{};
    float distance=DefaultDistance;
    int size=DefaultSize,right{},up{};

    bool Valid() const {
        return std::isfinite(distance) && distance>=MinDistance && distance<=MaxDistance && size>=MinSize && size<=MaxSize &&
               right>=MinRight && right<=MaxRight && up>=MinUp && up<=MaxUp;
    }
    float Width() const { return distance*float(size)/100.f; }
    float RightMetres() const { return float(right)/100.f; }
    float UpMetres() const { return float(up)/100.f; }

    // All five values or nothing: anything else keeps the defaults.
    static bool Parse(std::string_view text,HudPlacement& output) {
        HudPlacement value;
        const char* position=text.data(); const char* end=text.data()+text.size();
        int follow{};
        auto field=[&](auto& target,bool last,bool fixed) {
            std::from_chars_result result;
            if constexpr(std::is_same_v<std::decay_t<decltype(target)>,float>)
                result=std::from_chars(position,end,target,std::chars_format::fixed);
            else { (void)fixed; result=std::from_chars(position,end,target); }
            if(result.ec!=std::errc{} || result.ptr==position) return false;
            position=result.ptr;
            if(last) return position==end;
            if(position==end || *position!=' ') return false;
            ++position; return true;
        };
        if(text.empty() || !field(follow,false,false) || (follow!=0 && follow!=1) || !field(value.distance,false,true) || !field(value.size,false,false) ||
           !field(value.right,false,false) || !field(value.up,true,false)) return false;
        value.follow=follow==1;
        if(!value.Valid()) return false;
        output=value; return true;
    }
    // to_chars, not printf: the game's locale may write a decimal comma.
    std::string Format() const {
        char number[32]{};
        const auto written=std::to_chars(number,number+sizeof(number),distance,std::chars_format::fixed,2);
        return std::to_string(follow ? 1 : 0)+" "+std::string(number,written.ptr)+" "+std::to_string(size)+" "+std::to_string(right)+" "+std::to_string(up);
    }
};
}
