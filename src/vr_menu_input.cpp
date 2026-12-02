#include "vr_menu_input.h"
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <Xinput.h>
#include <MinHook.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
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
// After the panel closes, the game sees an idle pad until every button is released (a held A never reaches it).
std::atomic<bool> padHold{};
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

// Xbox controllers: the game's XInputGetState, hooked, and our own reads through the original.
using XInputGetStateFn=DWORD (WINAPI*)(DWORD,XINPUT_STATE*);
XInputGetStateFn realXInputGetState{};
std::atomic<bool> xinputHooked{};
std::atomic<unsigned> padsSeen{};
DWORD WINAPI HookedXInputGetState(DWORD user,XINPUT_STATE* state) {
    const DWORD result=realXInputGetState(user,state);
    if(result!=ERROR_SUCCESS || !state) return result;
    auto& pad=state->Gamepad;
    if(withholdPanel.load() || padHold.load()) {
        const bool idle=!pad.wButtons && pad.bLeftTrigger<30 && pad.bRightTrigger<30;
        if(!withholdPanel.load() && idle) padHold.store(false);
        else pad={};
    } else if(withholdOpen.load()) {
        pad.wButtons&=WORD(~XINPUT_GAMEPAD_LEFT_THUMB);
    }
    return result;
}
void HookXInput() {
    const HMODULE module=LoadLibraryW(L"xinput1_4.dll");
    void* target=module ? reinterpret_cast<void*>(GetProcAddress(module,"XInputGetState")) : nullptr;
    const auto initialized=MH_Initialize();
    if(!target || (initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED)) return;
    if(MH_CreateHook(target,reinterpret_cast<void*>(&HookedXInputGetState),reinterpret_cast<void**>(&realXInputGetState))==MH_OK &&
       MH_EnableHook(target)==MH_OK) xinputHooked.store(true);
}
// A pad's buttons for the menu (vr_menu_input.h's list).
void ReadPad(const XINPUT_GAMEPAD& pad,vrmenu::Held& held,bool& used) {
    const struct { WORD button; Action action; } map[]={
        {XINPUT_GAMEPAD_DPAD_UP,vrmenu::Up},{XINPUT_GAMEPAD_DPAD_DOWN,vrmenu::Down},{XINPUT_GAMEPAD_DPAD_LEFT,vrmenu::Left},
        {XINPUT_GAMEPAD_DPAD_RIGHT,vrmenu::Right},{XINPUT_GAMEPAD_X,vrmenu::Sideways},{XINPUT_GAMEPAD_A,vrmenu::Save},
        {XINPUT_GAMEPAD_B,vrmenu::Cancel},{XINPUT_GAMEPAD_Y,vrmenu::Page},{XINPUT_GAMEPAD_BACK,vrmenu::Reset},
        {XINPUT_GAMEPAD_RIGHT_THUMB,vrmenu::Follow},{XINPUT_GAMEPAD_LEFT_THUMB,vrmenu::Open},
        {XINPUT_GAMEPAD_LEFT_SHOULDER,vrmenu::Closer},{XINPUT_GAMEPAD_RIGHT_SHOULDER,vrmenu::Further}};
    for(const auto& m:map) if(pad.wButtons&m.button) { held[m.action]=true; used=true; }
    if(pad.bLeftTrigger>100) { held[vrmenu::Smaller]=true; used=true; }
    if(pad.bRightTrigger>100) { held[vrmenu::Larger]=true; used=true; }
}

// Wheels: DirectInput game controllers other than Xbox pads, read without taking them from the game.
struct Wheel {
    Microsoft::WRL::ComPtr<IDirectInputDevice8W> device;
    std::string guid,name;
    std::array<bool,128> down{};
    unsigned failures{};
};
Microsoft::WRL::ComPtr<IDirectInput8W> directInput;
std::vector<Wheel> wheels;
ULONGLONG lastEnumeration{};
// Buttons pressed to make a binding: ignored until released, so the new binding does not act at once.
std::vector<std::pair<std::string,int>> suppressed;
std::string Utf8(const wchar_t* text) {
    const int length=WideCharToMultiByte(CP_UTF8,0,text,-1,nullptr,0,nullptr,nullptr);
    std::string value(size_t(std::max(length,1)),'\0');
    if(length>0) WideCharToMultiByte(CP_UTF8,0,text,-1,value.data(),length,nullptr,nullptr);
    value.resize(std::strlen(value.c_str()));
    return value;
}
BOOL CALLBACK CollectDevice(const DIDEVICEINSTANCEW* instance,void* context) {
    static_cast<std::vector<DIDEVICEINSTANCEW>*>(context)->push_back(*instance);
    return DIENUM_CONTINUE;
}
void EnumerateWheels(HWND window) {
    lastEnumeration=GetTickCount64();
    if(!directInput) {
        HMODULE self{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&EnumerateWheels),&self);
        if(FAILED(DirectInput8Create(self,DIRECTINPUT_VERSION,IID_IDirectInput8W,reinterpret_cast<void**>(directInput.GetAddressOf()),nullptr))) return;
    }
    std::vector<DIDEVICEINSTANCEW> found;
    if(FAILED(directInput->EnumDevices(DI8DEVCLASS_GAMECTRL,&CollectDevice,&found,DIEDFL_ATTACHEDONLY))) return;
    for(const auto& instance:found) {
        wchar_t text[64]{};
        if(!StringFromGUID2(instance.guidInstance,text,64)) continue;
        const auto guid=Utf8(text);
        if(std::any_of(wheels.begin(),wheels.end(),[&](const Wheel& w) { return w.guid==guid; })) continue;
        Microsoft::WRL::ComPtr<IDirectInputDevice8W> device;
        if(FAILED(directInput->CreateDevice(instance.guidInstance,&device,nullptr))) continue;
        // An Xbox pad shows here too ("IG_" in its device path): XInput reads it.
        DIPROPGUIDANDPATH path{}; path.diph.dwSize=sizeof(path); path.diph.dwHeaderSize=sizeof(DIPROPHEADER); path.diph.dwHow=DIPH_DEVICE;
        if(SUCCEEDED(device->GetProperty(DIPROP_GUIDANDPATH,&path.diph))) {
            std::wstring lower(path.wszPath);
            for(auto& c:lower) c=wchar_t(std::towlower(c));
            if(lower.find(L"ig_")!=std::wstring::npos) continue;
        }
        if(FAILED(device->SetDataFormat(&c_dfDIJoystick2)) || FAILED(device->SetCooperativeLevel(window,DISCL_BACKGROUND|DISCL_NONEXCLUSIVE))) continue;
        device->Acquire();
        wheels.push_back({device,guid,Utf8(instance.tszProductName),{},0});
    }
}
void ReadWheels(const vrmenu::WheelBindings& bindings,bool listening,Frame& frame) {
    for(auto& wheel:wheels) {
        DIJOYSTATE2 state{};
        if(FAILED(wheel.device->Poll())) wheel.device->Acquire();
        if(FAILED(wheel.device->GetDeviceState(sizeof(state),&state))) { ++wheel.failures; continue; }
        wheel.failures=0;
        for(int b=0;b<128;++b) {
            const bool down=(state.rgbButtons[b]&0x80)!=0;
            if(down && !wheel.down[b]) {
                frame.wheelPresses.push_back({wheel.guid,b});
                if(listening) suppressed.push_back({wheel.guid,b});
            }
            if(!down && wheel.down[b]) std::erase(suppressed,std::pair<std::string,int>{wheel.guid,b});
            wheel.down[b]=down;
        }
        // The first hat: the directions (diagonals give two).
        const DWORD pov=state.rgdwPOV[0];
        if(LOWORD(pov)!=0xFFFF && !listening) {
            const DWORD a=pov%36000;
            if(a<=4500 || a>=31500) frame.held[vrmenu::Up]=true;
            if(a>=4500 && a<=13500) frame.held[vrmenu::Right]=true;
            if(a>=13500 && a<=22500) frame.held[vrmenu::Down]=true;
            if(a>=22500 && a<=31500) frame.held[vrmenu::Left]=true;
        }
        if(listening) continue;
        for(unsigned i=0;i<vrmenu::BindableCount;++i) {
            const auto& binding=bindings[i];
            if(!binding.Bound() || binding.device!=wheel.guid || !wheel.down[size_t(binding.button)]) continue;
            if(std::find(suppressed.begin(),suppressed.end(),std::pair<std::string,int>{wheel.guid,binding.button})!=suppressed.end()) continue;
            frame.held[vrmenu::Bindable[i]]=true;
        }
    }
    // Unplugged wheels go; new ones are looked for every 20 s.
    std::erase_if(wheels,[](const Wheel& w) { return w.failures>300; });
}
HWND inputWindow{};
}

bool Attach(HWND window) noexcept {
    try {
        if(attached.load()) return subclassed==window;
        if(!window || !IsWindow(window)) return false;
        SetLastError(0);
        const auto previous=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(window,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(&Procedure)));
        if(!previous) return false;
        original=previous; subclassed=window; attached.store(true);
        inputWindow=window;
        HookXInput();
        EnumerateWheels(window);
        return true;
    } catch(...) { return false; }
}
bool Attached() noexcept { return attached.load(); }
void Withhold(bool open,bool panel) noexcept {
    withholdOpen.store(open && attached.load()); withholdPanel.store(panel && attached.load());
    if(panel && attached.load()) padHold.store(true);
}

Frame Poll(HWND window,double seconds,const vrmenu::WheelBindings& bindings,bool listening) noexcept {
    Frame frame;
    try {
        std::call_once(scriptOnce,LoadScript);
        for(const auto& tap:script)
            if(seconds>=tap.at && seconds<tap.at+.06)
                for(unsigned a=0;a<vrmenu::ActionCount;++a) frame.held[a]=frame.held[a] || tap.held[a];
        // Xbox controllers: connected slots every frame, empty ones every 2 s (a read of an empty slot is slow).
        static ULONGLONG lastProbe[4]{};
        static bool connected[4]{};
        const auto read=xinputHooked.load() ? realXInputGetState : nullptr;
        const ULONGLONG now=GetTickCount64();
        unsigned pads{};
        for(DWORD user=0;read && user<4;++user) {
            if(!connected[user] && now-lastProbe[user]<2000) continue;
            lastProbe[user]=now;
            XINPUT_STATE state{};
            connected[user]=read(user,&state)==ERROR_SUCCESS;
            if(!connected[user]) continue;
            ++pads;
            ReadPad(state.Gamepad,frame.held,frame.pad);
        }
        padsSeen.store(pads);
        if(attached.load()) {
            if(now-lastEnumeration>20000) EnumerateWheels(inputWindow);
            ReadWheels(bindings,listening,frame);
        }
        const HWND foreground=GetForegroundWindow();
        if(!window || !foreground || (foreground!=window && GetAncestor(foreground,GA_ROOT)!=GetAncestor(window,GA_ROOT))) return frame;
        for(const auto& binding:Bindings)
            for(const UINT key:binding.keys)
                if(key && (GetAsyncKeyState(int(key))&0x8000)) { frame.held[binding.action]=true; frame.keyboard=true; }
    } catch(...) { }
    return frame;
}
std::string WheelName(const std::string& device) noexcept {
    try { for(const auto& wheel:wheels) if(wheel.guid==device) return wheel.name; } catch(...) { }
    return {};
}
Devices Seen() noexcept { return {padsSeen.load(),unsigned(wheels.size()),xinputHooked.load()}; }
}
