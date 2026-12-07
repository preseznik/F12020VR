#pragma once
// The seated virtual screen's settings and window checks, shared by the D3D11 (screen_vr.cpp) and D3D12
// (screen_vr12.cpp) presenters. Game-independent apart from the window class.
#include <windows.h>
#include <dxgi.h>
#include "recenter_shortcut.h"
#include <charconv>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>

namespace f12020vr::screen {
// The game window's class (launcher session of 2026-12-01). A splash or another surface never starts the headset.
constexpr wchar_t GameWindowClass[]=L"EGO_WindowClass";

inline bool Flag(const wchar_t* name) noexcept {
    wchar_t value[8]{};
    return GetEnvironmentVariableW(name,value,8)==1 && value[0]==L'1';
}

// An absolute path from the environment, or empty.
inline std::wstring EnvironmentPath(const wchar_t* variable) {
    const DWORD size=GetEnvironmentVariableW(variable,nullptr,0);
    if(!size || size>32768) return {};
    std::wstring value(size,L'\0');
    const DWORD copied=GetEnvironmentVariableW(variable,value.data(),size);
    if(!copied || copied>=size) return {};
    value.resize(copied);
    return std::filesystem::path(value).is_absolute() ? value : std::wstring{};
}

// The screen's size and distance in metres (F12020VR_SCREEN="width distance"), within the angular bounds of a seated
// screen: 0.5-12 m wide, 1-10 m away, at most 110 degrees wide. Default 3 m wide at 3 m (DIRT3VR's seated screen). The
// launcher's Graphics > VR screen sets 1.5-6 m away (GRID Autosport VR's range) and 50-200 % of the distance wide.
struct Placement {
    float width=3.f,distance=3.f;
    static bool Parse(std::string_view text,Placement& output) {
        Placement value;
        const char* begin=text.data(); const char* end=begin+text.size();
        const auto first=std::from_chars(begin,end,value.width);
        if(first.ec!=std::errc{} || first.ptr==end || *first.ptr!=' ') return false;
        const auto second=std::from_chars(first.ptr+1,end,value.distance);
        if(second.ec!=std::errc{} || second.ptr!=end) return false;
        if(!std::isfinite(value.width) || !std::isfinite(value.distance) || value.width<.5f || value.width>12.f ||
           value.distance<1.f || value.distance>10.f || 2.f*std::atan(value.width/(2.f*value.distance))>1.92f) return false;
        output=value; return true;
    }
};

// The launcher's screen placement and recenter key; a rejected value keeps the default and is reported.
struct Settings {
    Placement placement;
    RecenterShortcut recenterKey;
    bool recenterTilt{};
    // The Toggle VR key (F12020VR_TOGGLE_KEY="key modifiers", DIRT3VR's): in a 3D session it switches the headset between
    // 3D and the virtual screen with the game's own view and menus; key 0 when the player chose none.
    RecenterShortcut toggleKey{};
    bool toggleSet{};
    static Settings Read(void (*report)(const char*) noexcept) {
        Settings result;
        char text[32]{};
        DWORD length=GetEnvironmentVariableA("F12020VR_SCREEN",text,sizeof(text));
        if(length && (length>=sizeof(text) || !Placement::Parse(std::string_view(text,length),result.placement))) report("XR screen placement rejected; using 3 m wide at 3 m");
        length=GetEnvironmentVariableA("F12020VR_RECENTER_KEY",text,sizeof(text));
        if(length && (length>=sizeof(text) || !RecenterShortcut::Parse(std::string_view(text,length),result.recenterKey))) {
            result.recenterKey={}; report("XR recenter key setting rejected; using F11");
        }
        result.recenterTilt=Flag(L"F12020VR_RECENTER_TILT");
        length=GetEnvironmentVariableA("F12020VR_TOGGLE_KEY",text,sizeof(text));
        if(length && length<sizeof(text) && RecenterShortcut::Parse(std::string_view(text,length),result.toggleKey)) result.toggleSet=result.toggleKey.key!=0;
        else if(length) report("XR toggle key setting rejected; no toggle key");
        return result;
    }
};

// The swapchain presents this process's game window.
inline bool GameWindow(IDXGISwapChain* chain) noexcept {
    DXGI_SWAP_CHAIN_DESC desc{}; DWORD process{}; wchar_t name[64]{};
    return chain && SUCCEEDED(chain->GetDesc(&desc)) && desc.OutputWindow &&
           GetWindowThreadProcessId(desc.OutputWindow,&process) && process==GetCurrentProcessId() &&
           GetClassNameW(desc.OutputWindow,name,64) && wcscmp(name,GameWindowClass)==0;
}

inline unsigned HeldModifiers() noexcept {
    return (GetAsyncKeyState(VK_CONTROL)<0?1u:0u)|(GetAsyncKeyState(VK_MENU)<0?2u:0u)|(GetAsyncKeyState(VK_SHIFT)<0?4u:0u);
}
inline bool GameInFront() noexcept {
    DWORD process{};
    GetWindowThreadProcessId(GetForegroundWindow(),&process);
    return process==GetCurrentProcessId();
}
// Polled once per game frame: true when the recenter key was just pressed in the game.
inline bool RecenterPressed(const RecenterShortcut& key,RecenterPoll& poll) noexcept {
    const bool down=GetAsyncKeyState(static_cast<int>(key.key))<0;
    return poll.Update(key,down,HeldModifiers(),GameInFront());
}
// The launcher's request for a controller or wheel button's action (recenter_shortcut.h RecenterRequest), taken by that
// action's key poll: the file's path comes from the environment variable the first time.
inline bool ButtonRequested(RecenterPoll& poll,const wchar_t* variable) noexcept {
    try {
        if(!poll.request.Configured()) poll.request.Configure(EnvironmentPath(variable));
        return poll.request.Poll(GetTickCount64(),[](const std::wstring& path) { return DeleteFileW(path.c_str())!=FALSE; });
    } catch(...) { return false; }
}
// Recenter by button (F12020VR_RECENTER_REQUEST_FILE), for the recenter key's poll only. Call it every frame beside
// RecenterPressed, so a key press in the same frame can't leave the request for a second recenter.
inline bool RecenterRequested(RecenterPoll& poll) noexcept { return ButtonRequested(poll,L"F12020VR_RECENTER_REQUEST_FILE"); }
// Toggle VR by button (F12020VR_TOGGLE_REQUEST_FILE, DIRT3VR's DIRT3VR_TOGGLE_REQUEST_FILE), for the toggle key's poll.
inline bool ToggleRequested(RecenterPoll& poll) noexcept { return ButtonRequested(poll,L"F12020VR_TOGGLE_REQUEST_FILE"); }
}
