#pragma once
#include <windows.h>
#include <objbase.h>
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

// One preset, one wheel (ProJict d59bbe77, docs/research/driving-controls.md). F1 2020 gives a DirectInput device its
// preset by product (the preset's typeid), and a wheel base can be two game controllers of one product: a Fanatec CSL DD
// is "FANATEC Wheel" twice. Both then take the launcher's bindings, and the one without the pedals holds its idle axes
// against them: the game read throttle and brake half pressed with the car standing (the user's test, 2026-12-09). So
// the launcher names the instances its bindings were made on, and the game is not shown the others of that product.
namespace f12020vr::wheelrule {
struct Bound { GUID product{}; std::vector<GUID> instances; };
struct Seen { GUID instance{},product{}; };

// F12020VR_WHEELS: "{product}={instance},{instance};{product}={instance}" (GUIDs as Windows writes them). False for
// anything else; rules then stays empty.
inline bool Parse(std::wstring_view text,std::vector<Bound>& rules) {
    rules.clear();
    const auto guid=[](std::wstring_view part,GUID& value) {
        return part.size()==38 && SUCCEEDED(CLSIDFromString(std::wstring(part).c_str(),&value));
    };
    while(!text.empty()) {
        const auto end=std::min(text.find(L';'),text.size());
        const auto item=text.substr(0,end);
        text.remove_prefix(std::min(end+1,text.size()));
        const auto equals=item.find(L'=');
        Bound bound;
        if(equals==std::wstring_view::npos || !guid(item.substr(0,equals),bound.product)) { rules.clear(); return false; }
        auto list=item.substr(equals+1);
        while(!list.empty()) {
            const auto comma=std::min(list.find(L','),list.size());
            GUID instance{};
            if(!guid(list.substr(0,comma),instance)) { rules.clear(); return false; }
            bound.instances.push_back(instance);
            list.remove_prefix(std::min(comma+1,list.size()));
        }
        if(bound.instances.empty() || rules.size()>=16) { rules.clear(); return false; }
        rules.push_back(std::move(bound));
    }
    return !rules.empty();
}

// Whether the game is not shown this controller: another instance of a bound product, while an instance the bindings
// were made on is connected. A wheel Windows gave a new instance (none of the bound ones is there) is never hidden.
inline bool Hidden(const std::vector<Bound>& rules,const std::vector<Seen>& connected,const GUID& instance,const GUID& product) noexcept {
    for(const auto& rule:rules) {
        if(!IsEqualGUID(rule.product,product)) continue;
        const auto bound=[&](const GUID& id) { return std::any_of(rule.instances.begin(),rule.instances.end(),[&](const GUID& b) { return IsEqualGUID(b,id)!=0; }); };
        if(bound(instance)) return false;
        return std::any_of(connected.begin(),connected.end(),[&](const Seen& seen) { return IsEqualGUID(seen.product,product) && bound(seen.instance); });
    }
    return false;
}
}
