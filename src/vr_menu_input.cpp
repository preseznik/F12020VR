#include "vr_menu_input.h"
#include <atomic>
#include <cwctype>
#include <mutex>
#include <string>
#include <vector>

namespace f12020vr::menuinput {
namespace {
using vrmenu::Action;
// Virtual keys per action; 0 ends a list.
struct Binding { Action action; UINT keys[3]; };
constexpr Binding Bindings[]={
    {vrmenu::Open,{VK_TAB}},{vrmenu::Up,{VK_UP}},{vrmenu::Down,{VK_DOWN}},{vrmenu::Left,{VK_LEFT}},{vrmenu::Right,{VK_RIGHT}},
    {vrmenu::Sideways,{VK_SHIFT,VK_LSHIFT,VK_RSHIFT}},{vrmenu::Closer,{VK_PRIOR}},{vrmenu::Further,{VK_NEXT}},
    {vrmenu::Smaller,{VK_OEM_MINUS,VK_SUBTRACT}},{vrmenu::Larger,{VK_OEM_PLUS,VK_ADD}},{vrmenu::Follow,{'F'}},{vrmenu::Page,{'H'}},
    {vrmenu::Save,{VK_RETURN}},{vrmenu::Cancel,{VK_ESCAPE}},{vrmenu::Reset,{VK_BACK}}};

std::atomic<bool> withholdOpen{},withholdPanel{},attached{};
WNDPROC original{};
HWND subclassed{};

bool PanelKey(UINT key) {
    for(const auto& binding:Bindings) for(const UINT k:binding.keys) if(k && k==key) return true;
    return false;
}
bool Withheld(UINT key) {
    if(key==VK_TAB) return withholdOpen.load();
    return withholdPanel.load() && PanelKey(key);
}
bool WithheldChar(WPARAM c) {
    if(c==L'\t') return withholdOpen.load();
    if(!withholdPanel.load()) return false;
    return c==L'\r' || c==0x1b || c==0x08 || c==L'-' || c==L'+' || c==L'=' || std::towlower(wint_t(c))==L'f' || std::towlower(wint_t(c))==L'h';
}
LRESULT CALLBACK Procedure(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    try {
        switch(message) {
        case WM_INPUT: {
            if(!withholdOpen.load() && !withholdPanel.load()) break;
            RAWINPUT input{}; UINT size=sizeof(input);
            const auto read=GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam),RID_INPUT,&input,&size,sizeof(RAWINPUTHEADER));
            // A withheld key's event goes to DefWindowProc, which frees it, and never to the game.
            if(read!=UINT(-1) && input.header.dwType==RIM_TYPEKEYBOARD && Withheld(input.data.keyboard.VKey))
                return DefWindowProcW(window,message,wParam,lParam);
            break;
        }
        case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
            if(Withheld(UINT(wParam))) return 0;
            break;
        case WM_CHAR: case WM_SYSCHAR:
            if(WithheldChar(wParam)) return 0;
            break;
        default: break;
        }
    } catch(...) { }
    return CallWindowProcW(original,window,message,wParam,lParam);
}

// The lab's key taps: seconds of 3D and the actions pressed for one 60 ms tap.
struct Tap { double at; vrmenu::Held held; };
std::vector<Tap> script;
std::once_flag scriptOnce;
bool Named(const std::wstring& name,vrmenu::Held& held) {
    static const struct { const wchar_t* name; Action action; } names[]={
        {L"TAB",vrmenu::Open},{L"UP",vrmenu::Up},{L"DOWN",vrmenu::Down},{L"LEFT",vrmenu::Left},{L"RIGHT",vrmenu::Right},
        {L"SHIFT",vrmenu::Sideways},{L"PGUP",vrmenu::Closer},{L"PGDN",vrmenu::Further},{L"MINUS",vrmenu::Smaller},{L"PLUS",vrmenu::Larger},
        {L"F",vrmenu::Follow},{L"H",vrmenu::Page},{L"ENTER",vrmenu::Save},{L"ESC",vrmenu::Cancel},{L"BACK",vrmenu::Reset}};
    for(const auto& n:names) if(name==n.name) { held[n.action]=true; return true; }
    return false;
}
void LoadScript() {
    wchar_t text[2048]{};
    const DWORD length=GetEnvironmentVariableW(L"F12020VR_RESEARCH_MENU_KEYS",text,2048);
    if(!length || length>=2048) return;
    const std::wstring all(text,length);
    size_t position=0;
    while(position<all.size()) {
        const auto end=all.find_first_of(L" ,",position);
        const auto item=all.substr(position,end==std::wstring::npos ? std::wstring::npos : end-position);
        position=end==std::wstring::npos ? all.size() : end+1;
        const auto colon=item.find(L':');
        if(colon==std::wstring::npos) continue;
        Tap tap{_wtof(item.substr(0,colon).c_str()),{}};
        auto keys=item.substr(colon+1);
        bool ok=true;
        size_t start=0;
        while(start<=keys.size()) {
            const auto plus=keys.find(L'+',start);
            ok&=Named(keys.substr(start,plus==std::wstring::npos ? std::wstring::npos : plus-start),tap.held);
            if(plus==std::wstring::npos) break;
            start=plus+1;
        }
        if(ok) script.push_back(tap);
    }
}
}

bool Attach(HWND window) noexcept {
    try {
        if(attached.load()) return subclassed==window;
        if(!window || !IsWindow(window)) return false;
        SetLastError(0);
        const auto previous=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(window,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(&Procedure)));
        if(!previous) return false;
        original=previous; subclassed=window; attached.store(true);
        return true;
    } catch(...) { return false; }
}
bool Attached() noexcept { return attached.load(); }
void Withhold(bool openKey,bool panelKeys) noexcept { withholdOpen.store(openKey && attached.load()); withholdPanel.store(panelKeys && attached.load()); }

vrmenu::Held Poll(HWND window,double seconds) noexcept {
    vrmenu::Held held{};
    try {
        std::call_once(scriptOnce,LoadScript);
        for(const auto& tap:script)
            if(seconds>=tap.at && seconds<tap.at+.06)
                for(unsigned a=0;a<vrmenu::ActionCount;++a) held[a]=held[a] || tap.held[a];
        const HWND foreground=GetForegroundWindow();
        if(!window || !foreground || (foreground!=window && GetAncestor(foreground,GA_ROOT)!=GetAncestor(window,GA_ROOT))) return held;
        for(const auto& binding:Bindings)
            for(const UINT key:binding.keys)
                if(key && (GetAsyncKeyState(int(key))&0x8000)) held[binding.action]=true;
    } catch(...) { }
    return held;
}
}
