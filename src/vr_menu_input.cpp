#include "vr_menu_input.h"
#include "wheel_instances.h"
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <Xinput.h>
#include <MinHook.h>
#include <bcrypt.h>
#include <dbt.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <intrin.h>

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
// The Toggle VR key (screen_settings.h): never reaches the game in a 3D session, which binds most keys itself.
std::atomic<UINT> toggleKey{};
// After the panel closes, the game sees an idle pad until every button is released (a held A never reaches it).
std::atomic<bool> padHold{};
WNDPROC original{};
HWND subclassed{};

bool PanelKey(UINT key) {
    for(const auto& binding:Bindings) for(const UINT k:binding.keys) if(k && k==key) return true;
    return false;
}
bool Withheld(UINT key) {
    if(key && key==toggleKey.load()) return true;
    if(key==VK_TAB) return withholdOpen.load();
    return withholdPanel.load() && PanelKey(key);
}
bool WithheldChar(WPARAM c) {
    if(c==L'\t') return withholdOpen.load();
    if(!withholdPanel.load()) return false;
    return c==L'\r' || c==0x1b || c==0x08 || c==L'-' || c==L'+' || c==L'=' || std::towlower(wint_t(c))==L'f' || std::towlower(wint_t(c))==L'h';
}
void RequestScan() noexcept;
LRESULT CALLBACK Procedure(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    try {
        switch(message) {
        case WM_DEVICECHANGE:
            // A device came or went: look for wheels now rather than at the next 20 s scan.
            if(wParam==DBT_DEVNODES_CHANGED || wParam==DBT_DEVICEARRIVAL) RequestScan();
            break;
        case WM_INPUT: {
            if(!withholdOpen.load() && !withholdPanel.load() && !toggleKey.load()) break;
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

// Research (F12020VR_RESEARCH_PAD="12:A,14.5:DOWN,16:A+B"): Xbox controller taps for the game itself, at seconds since
// the hook was installed, to drive F1 2020's own menus in a lab session (each tap holds its buttons for 150 ms). While
// a script is set, controller 0 reads as connected. Our own menu reads the real controller and never sees them.
struct PadTap { double at; WORD buttons; };
std::vector<PadTap> padScript;
ULONGLONG padStart{};
std::atomic<unsigned> padTaps{},padCalls{};
std::atomic<DWORD> padPacket{};
void LoadPadScript() {
    wchar_t text[4096]{};
    const DWORD length=GetEnvironmentVariableW(L"F12020VR_RESEARCH_PAD",text,4096);
    if(!length || length>=4096) return;
    static const struct { const wchar_t* name; WORD button; } names[]={
        {L"A",XINPUT_GAMEPAD_A},{L"B",XINPUT_GAMEPAD_B},{L"X",XINPUT_GAMEPAD_X},{L"Y",XINPUT_GAMEPAD_Y},
        {L"UP",XINPUT_GAMEPAD_DPAD_UP},{L"DOWN",XINPUT_GAMEPAD_DPAD_DOWN},{L"LEFT",XINPUT_GAMEPAD_DPAD_LEFT},{L"RIGHT",XINPUT_GAMEPAD_DPAD_RIGHT},
        {L"START",XINPUT_GAMEPAD_START},{L"BACK",XINPUT_GAMEPAD_BACK},{L"LB",XINPUT_GAMEPAD_LEFT_SHOULDER},{L"RB",XINPUT_GAMEPAD_RIGHT_SHOULDER},
        {L"LS",XINPUT_GAMEPAD_LEFT_THUMB},{L"RS",XINPUT_GAMEPAD_RIGHT_THUMB}};
    const std::wstring all(text,length);
    size_t position=0;
    while(position<all.size()) {
        const auto end=all.find_first_of(L" ,",position);
        const auto item=all.substr(position,end==std::wstring::npos ? std::wstring::npos : end-position);
        position=end==std::wstring::npos ? all.size() : end+1;
        const auto colon=item.find(L':');
        if(colon==std::wstring::npos) continue;
        PadTap tap{_wtof(item.substr(0,colon).c_str()),0};
        const auto keys=item.substr(colon+1);
        size_t start=0;
        bool ok=true;
        while(start<=keys.size()) {
            const auto plus=keys.find(L'+',start);
            const auto name=keys.substr(start,plus==std::wstring::npos ? std::wstring::npos : plus-start);
            WORD found{};
            for(const auto& n:names) if(name==n.name) found=n.button;
            ok&=found!=0; tap.buttons|=found;
            if(plus==std::wstring::npos) break;
            start=plus+1;
        }
        if(ok) padScript.push_back(tap);
    }
}

// Research (F12020VR_RESEARCH_GAME_KEYS="20:RETURN,24:DOWN,30:Q/20"): keyboard taps for the game itself, at seconds since
// the first frame, to drive F1 2020's own menus in a background lab session; "/20" holds the key for 20 s instead (a
// driving test: docs/research/driving-controls.md). Keys: the names below, any letter or digit. The game reads the keyboard through Raw Input
// and its controllers through Windows.Gaming.Input (CM.Windows.Gaming.Input.dll), so posted WM_KEYDOWN and XInput reach
// nothing. Each tap posts a WM_INPUT whose handle is a marker; GetRawInputData, hooked only while a script is set,
// answers a marker with that key's event and passes every real handle on.
struct GameKey { double at; USHORT key; int phase; double hold; };
std::vector<GameKey> gameKeys;
ULONGLONG gameKeysStart{};
std::once_flag gameKeysOnce;
std::atomic<unsigned> gameKeysPosted{},gameKeysRead{};
// Which code read the taps' events (return addresses, up to four, with counts): the game's keyboard listener
// (13dbf80, its read at 13dc02b) only reads events for its own window.
std::atomic<uintptr_t> gameKeyReaders[4]{};
std::atomic<unsigned> gameKeyReaderReads[4]{};
constexpr ULONG_PTR MarkerBase=0x7f12'0000'0000ull;
using GetRawInputDataFn=UINT (WINAPI*)(HRAWINPUT,UINT,LPVOID,PUINT,UINT);
GetRawInputDataFn realGetRawInputData{};
UINT WINAPI HookedGetRawInputData(HRAWINPUT input,UINT command,LPVOID data,PUINT size,UINT headerSize) {
    const auto value=reinterpret_cast<ULONG_PTR>(input);
    if((value&~ULONG_PTR(0xffff'ffff))!=MarkerBase || !size || headerSize!=sizeof(RAWINPUTHEADER)) return realGetRawInputData(input,command,data,size,headerSize);
    // Marker: low 16 bits the virtual key, bit 16 the release.
    RAWINPUT event{};
    event.header.dwType=RIM_TYPEKEYBOARD; event.header.dwSize=sizeof(RAWINPUT); event.header.wParam=RIM_INPUT;
    const auto key=USHORT(value&0xffff);
    const bool up=(value&0x10000)!=0;
    event.data.keyboard.VKey=key; event.data.keyboard.MakeCode=USHORT(MapVirtualKeyW(key,MAPVK_VK_TO_VSC));
    event.data.keyboard.Flags=up ? RI_KEY_BREAK : RI_KEY_MAKE; event.data.keyboard.Message=up ? WM_KEYUP : WM_KEYDOWN;
    const UINT needed=command==RID_HEADER ? sizeof(RAWINPUTHEADER) : sizeof(RAWINPUT);
    if(!data) { *size=needed; return 0; }
    if(*size<needed) { *size=needed; SetLastError(ERROR_INSUFFICIENT_BUFFER); return UINT(-1); }
    std::memcpy(data,&event,needed);
    gameKeysRead.fetch_add(1);
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    for(unsigned i=0;i<4;++i) {
        uintptr_t expected=0;
        if(gameKeyReaders[i].load()==caller || gameKeyReaders[i].compare_exchange_strong(expected,caller) || expected==caller) { gameKeyReaderReads[i].fetch_add(1); break; }
    }
    return needed;
}
void LoadGameKeys() {
    wchar_t text[4096]{};
    const DWORD length=GetEnvironmentVariableW(L"F12020VR_RESEARCH_GAME_KEYS",text,4096);
    if(!length || length>=4096) return;
    static const struct { const wchar_t* name; USHORT key; } names[]={
        {L"RETURN",VK_RETURN},{L"ESCAPE",VK_ESCAPE},{L"UP",VK_UP},{L"DOWN",VK_DOWN},{L"LEFT",VK_LEFT},{L"RIGHT",VK_RIGHT},
        {L"SPACE",VK_SPACE},{L"BACK",VK_BACK},{L"PRIOR",VK_PRIOR},{L"NEXT",VK_NEXT},{L"Q",'Q'},{L"E",'E'},{L"F1",VK_F1},{L"F3",VK_F3},
        {L"F5",VK_F5},{L"F6",VK_F6},{L"F7",VK_F7},{L"F8",VK_F8},{L"F12",VK_F12},{L"TAB",VK_TAB},
        {L"COMMA",VK_OEM_COMMA},{L"PERIOD",VK_OEM_PERIOD}};
    const std::wstring all(text,length);
    size_t position=0;
    while(position<all.size()) {
        const auto end=all.find_first_of(L" ,",position);
        const auto item=all.substr(position,end==std::wstring::npos ? std::wstring::npos : end-position);
        position=end==std::wstring::npos ? all.size() : end+1;
        const auto colon=item.find(L':');
        if(colon==std::wstring::npos) continue;
        auto name=item.substr(colon+1);
        double hold=.12;
        if(const auto slash=name.find(L'/'); slash!=std::wstring::npos) { hold=std::clamp(_wtof(name.substr(slash+1).c_str()),.12,600.0); name=name.substr(0,slash); }
        const double at=_wtof(item.substr(0,colon).c_str());
        if(name.size()==1 && ((name[0]>=L'A' && name[0]<=L'Z') || (name[0]>=L'0' && name[0]<=L'9'))) { gameKeys.push_back({at,USHORT(name[0]),0,hold}); continue; }
        for(const auto& n:names) if(name==n.name) gameKeys.push_back({at,n.key,0,hold});
    }
    if(gameKeys.empty()) return;
    void* target=reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetRawInputData"));
    const auto initialized=MH_Initialize();
    if(!target || (initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) ||
       MH_CreateHook(target,reinterpret_cast<void*>(&HookedGetRawInputData),reinterpret_cast<void**>(&realGetRawInputData))!=MH_OK ||
       MH_EnableHook(target)!=MH_OK) gameKeys.clear();
}

// The research script's buttons held now (XInput bits).
WORD ScriptedButtons() noexcept {
    if(padScript.empty()) return 0;
    const double t=double(GetTickCount64()-padStart)/1000.0;
    WORD scripted{};
    for(const auto& tap:padScript) if(t>=tap.at && t<tap.at+.15) scripted|=tap.buttons;
    return scripted;
}

// Xbox controllers: the game's XInputGetState, hooked, and our own reads through the original.
using XInputGetStateFn=DWORD (WINAPI*)(DWORD,XINPUT_STATE*);
XInputGetStateFn realXInputGetState{};
std::atomic<bool> xinputHooked{};
std::atomic<unsigned> padsSeen{};
DWORD WINAPI HookedXInputGetState(DWORD user,XINPUT_STATE* state) {
    DWORD result=realXInputGetState(user,state);
    if(user==0 && state && !padScript.empty()) {
        padCalls.fetch_add(1);
        if(result!=ERROR_SUCCESS) { *state={}; result=ERROR_SUCCESS; }
        const WORD scripted=ScriptedButtons();
        static WORD last{};
        if(scripted && scripted!=last) padTaps.fetch_add(1);
        last=scripted;
        state->Gamepad.wButtons|=scripted;
        state->dwPacketNumber=padPacket.fetch_add(1)+1;
        return result;
    }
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
// The game's controllers (ProJict 7f314d20). F1 2020 reads Xbox controllers through Codemasters' wrapper
// CM.Windows.Gaming.Input.dll, not XInput: its one export, UwpWrapper_WindowsGamingInput_GetInterface, returns a table
// of plain functions over Windows.Gaming.Input (docs/research/controllers.md). Two are hooked, pinned to the wrapper's
// SHA-256 and their entry bytes: the gamepad count (RVA 0x1110) and a gamepad's reading (RVA 0x11a0, int(int index,
// reading*), 0 on success). The game calls them through a pointer into another module, so it keeps no live values in
// volatile registers across the call: plain detours are safe here (unlike F1 2020's own functions).
struct CmGamepadReading { uint32_t buttons; uint32_t padding; double leftTrigger,rightTrigger,leftX,leftY,rightX,rightY; };
static_assert(sizeof(CmGamepadReading)==56);
constexpr char WgiSha256[]="1c9490208d3138d07646f888c643d634a7b07d174f7d20792e8c06a187aa5408";
constexpr uintptr_t WgiCountRva=0x1110,WgiReadingRva=0x11a0;
constexpr uint8_t WgiCountBytes[]={0x40,0x53,0x48,0x83,0xec,0x40,0x48,0xc7,0x44,0x24,0x20,0xfe,0xff,0xff,0xff,0x48};
constexpr uint8_t WgiReadingBytes[]={0x48,0x8b,0xc4,0x57,0x48,0x81,0xec,0x90,0x00,0x00,0x00,0x48,0xc7,0x40,0x88,0xfe};
constexpr uint32_t WgiLeftThumbstick=0x1000;
using WgiCountFn=int (*)();
using WgiReadingFn=int (*)(int,CmGamepadReading*);
WgiCountFn realWgiCount{};
WgiReadingFn realWgiReading{};
std::atomic<bool> wgiHooked{};
std::atomic<unsigned> wgiReads{};
// XInput button bits as Windows.Gaming.Input's GamepadButtons (for the research script).
uint32_t WgiButtons(WORD x) noexcept {
    const struct { WORD x; uint32_t w; } map[]={{XINPUT_GAMEPAD_START,1},{XINPUT_GAMEPAD_BACK,2},{XINPUT_GAMEPAD_A,4},{XINPUT_GAMEPAD_B,8},
        {XINPUT_GAMEPAD_X,0x10},{XINPUT_GAMEPAD_Y,0x20},{XINPUT_GAMEPAD_DPAD_UP,0x40},{XINPUT_GAMEPAD_DPAD_DOWN,0x80},{XINPUT_GAMEPAD_DPAD_LEFT,0x100},
        {XINPUT_GAMEPAD_DPAD_RIGHT,0x200},{XINPUT_GAMEPAD_LEFT_SHOULDER,0x400},{XINPUT_GAMEPAD_RIGHT_SHOULDER,0x800},
        {XINPUT_GAMEPAD_LEFT_THUMB,0x1000},{XINPUT_GAMEPAD_RIGHT_THUMB,0x2000}};
    uint32_t result{};
    for(const auto& m:map) if(x&m.x) result|=m.w;
    return result;
}
int HookedWgiCount() {
    const int count=realWgiCount();
    return !padScript.empty() && count<1 ? 1 : count; // research: a scripted controller 0
}
int HookedWgiReading(int index,CmGamepadReading* reading) {
    int result=realWgiReading(index,reading);
    if(!reading) return result;
    if(index==0 && !padScript.empty()) {
        if(result!=0) { *reading={}; result=0; }
        reading->buttons|=WgiButtons(ScriptedButtons());
    }
    if(result!=0) return result;
    wgiReads.fetch_add(1,std::memory_order_relaxed);
    // The same withholding as the XInput hook: an idle controller while the panel is open (and after it closes until
    // everything is released), and in 3D never the left-stick click that opens the menu.
    if(withholdPanel.load() || padHold.load()) {
        const bool idle=!reading->buttons && reading->leftTrigger<.12 && reading->rightTrigger<.12;
        if(!withholdPanel.load() && idle) padHold.store(false);
        else *reading={};
    } else if(withholdOpen.load()) {
        reading->buttons&=~WgiLeftThumbstick;
    }
    return result;
}
std::string FileSha256(const std::filesystem::path& path) {
    BCRYPT_ALG_HANDLE algorithm{}; BCRYPT_HASH_HANDLE hash{};
    if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) return {};
    const bool created=BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
    std::ifstream input(path,std::ios::binary);
    bool valid=created && input.good();
    std::array<char,16384> buffer{};
    while(valid && input) {
        input.read(buffer.data(),buffer.size());
        valid=BCryptHashData(hash,reinterpret_cast<PUCHAR>(buffer.data()),static_cast<ULONG>(input.gcount()),0)>=0;
    }
    std::array<UCHAR,32> digest{};
    valid=valid && !input.bad() && BCryptFinishHash(hash,digest.data(),static_cast<ULONG>(digest.size()),0)>=0;
    if(hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm,0);
    if(!valid) return {};
    char text[65]{};
    for(size_t i=0;i<digest.size();++i) sprintf_s(text+i*2,3,"%02x",digest[i]);
    return text;
}
void HookGamingInput() {
    const HMODULE module=KnownGamingInput();
    if(!module) return;
    auto* count=reinterpret_cast<uint8_t*>(module)+WgiCountRva;
    auto* reading=reinterpret_cast<uint8_t*>(module)+WgiReadingRva;
    if(std::memcmp(count,WgiCountBytes,sizeof(WgiCountBytes)) || std::memcmp(reading,WgiReadingBytes,sizeof(WgiReadingBytes))) return;
    const auto initialized=MH_Initialize();
    if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) return;
    if(MH_CreateHook(count,reinterpret_cast<void*>(&HookedWgiCount),reinterpret_cast<void**>(&realWgiCount))!=MH_OK) return;
    if(MH_CreateHook(reading,reinterpret_cast<void*>(&HookedWgiReading),reinterpret_cast<void**>(&realWgiReading))!=MH_OK) { MH_RemoveHook(count); return; }
    if(MH_EnableHook(count)!=MH_OK || MH_EnableHook(reading)!=MH_OK) { MH_DisableHook(count); MH_RemoveHook(count); MH_RemoveHook(reading); return; }
    wgiHooked.store(true);
}

void HookXInput() {
    LoadPadScript();
    padStart=GetTickCount64();
    HookGamingInput();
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
    bool reported{}; // its first state went to the log (wheel_instances.h)
};
std::vector<Wheel> wheels; // the frame path's own
// Looking for wheels (EnumDevices) takes about 200 ms: on the frame path it stalled the headset every 20 s. A thread
// of its own looks once the window is attached, then every 20 s and when Windows reports a device change, and opens
// the new ones; the frame path takes them over (TakeScanned) and hands back the guids of unplugged ones (forget), so
// they are opened again when they return. The thread never holds the lock while it looks.
std::mutex scanMutex;
std::condition_variable scanWake;
bool scanRequested{};
HWND scanWindow{};
std::vector<Wheel> scanned;
std::vector<std::string> forget;
std::atomic<unsigned> scans{},scanMs{};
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
// The scan thread: the attached game controllers not opened yet (known), opened in opened.
void OpenWheels(IDirectInput8W* input,HWND window,std::vector<std::string>& known,std::vector<Wheel>& opened) {
    std::vector<DIDEVICEINSTANCEW> found;
    {
        wheelinstances::Unfiltered every; // buttons are read on every controller, also one the game is not shown
        if(FAILED(input->EnumDevices(DI8DEVCLASS_GAMECTRL,&CollectDevice,&found,DIEDFL_ATTACHEDONLY))) return;
    }
    for(const auto& instance:found) {
        wchar_t text[64]{};
        if(!StringFromGUID2(instance.guidInstance,text,64)) continue;
        const auto guid=Utf8(text);
        if(std::find(known.begin(),known.end(),guid)!=known.end()) continue;
        Microsoft::WRL::ComPtr<IDirectInputDevice8W> device;
        if(FAILED(input->CreateDevice(instance.guidInstance,&device,nullptr))) continue;
        // An Xbox pad shows here too ("IG_" in its device path): XInput reads it.
        DIPROPGUIDANDPATH path{}; path.diph.dwSize=sizeof(path); path.diph.dwHeaderSize=sizeof(DIPROPHEADER); path.diph.dwHow=DIPH_DEVICE;
        if(SUCCEEDED(device->GetProperty(DIPROP_GUIDANDPATH,&path.diph))) {
            std::wstring lower(path.wszPath);
            for(auto& c:lower) c=wchar_t(std::towlower(c));
            if(lower.find(L"ig_")!=std::wstring::npos) continue;
        }
        if(FAILED(device->SetDataFormat(&c_dfDIJoystick2)) || FAILED(device->SetCooperativeLevel(window,DISCL_BACKGROUND|DISCL_NONEXCLUSIVE))) continue;
        device->Acquire();
        known.push_back(guid);
        opened.push_back({device,guid,Utf8(instance.tszProductName),{},0});
    }
}
void ScanWheels() noexcept {
    try {
        HMODULE self{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&ScanWheels),&self);
        Microsoft::WRL::ComPtr<IDirectInput8W> input;
        if(FAILED(DirectInput8Create(self,DIRECTINPUT_VERSION,IID_IDirectInput8W,reinterpret_cast<void**>(input.GetAddressOf()),nullptr))) return;
        std::vector<std::string> known;
        for(;;) {
            HWND window{};
            {
                std::unique_lock lock(scanMutex);
                scanWake.wait_for(lock,std::chrono::seconds(20),[] { return scanRequested; });
                scanRequested=false;
                for(const auto& guid:forget) std::erase(known,guid);
                forget.clear();
                window=scanWindow;
            }
            const ULONGLONG start=GetTickCount64();
            std::vector<Wheel> opened;
            try { OpenWheels(input.Get(),window,known,opened); } catch(...) { }
            scanMs.store(unsigned(GetTickCount64()-start)); scans.fetch_add(1);
            if(opened.empty()) continue;
            std::lock_guard lock(scanMutex);
            for(auto& wheel:opened) scanned.push_back(std::move(wheel));
        }
    } catch(...) { }
}
void RequestScan() noexcept {
    try {
        { std::lock_guard lock(scanMutex); scanRequested=true; }
        scanWake.notify_one();
    } catch(...) { }
}
// The frame path: the wheels the scan opened, unless the scan holds the lock this moment (then next frame).
void TakeScanned() {
    std::unique_lock lock(scanMutex,std::try_to_lock);
    if(!lock.owns_lock() || scanned.empty()) return;
    for(auto& wheel:scanned) wheels.push_back(std::move(wheel));
    scanned.clear();
}
void ReadWheels(const vrmenu::WheelBindings& bindings,bool listening,Frame& frame) {
    for(auto& wheel:wheels) {
        DIJOYSTATE2 state{};
        if(FAILED(wheel.device->Poll())) wheel.device->Acquire();
        if(FAILED(wheel.device->GetDeviceState(sizeof(state),&state))) { ++wheel.failures; continue; }
        wheel.failures=0;
        if(!wheel.reported) {
            wheel.reported=true;
            const long axes[8]={state.lX,state.lY,state.lZ,state.lRx,state.lRy,state.lRz,state.rglSlider[0],state.rglSlider[1]};
            wheelinstances::Report(wheel.name.c_str(),wheel.guid.c_str(),axes);
        }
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
    // Unplugged wheels go, and the scan opens them again when they return.
    for(const auto& wheel:wheels)
        if(wheel.failures>300) { std::lock_guard lock(scanMutex); forget.push_back(wheel.guid); }
    std::erase_if(wheels,[](const Wheel& w) { return w.failures>300; });
}
}

HMODULE KnownGamingInput() noexcept {
    try {
        static std::once_flag once;
        static HMODULE known{};
        std::call_once(once,[] {
            // The game's own copy, from the game folder (loaded now if the game has not yet: its DllMain does nothing else).
            wchar_t exe[MAX_PATH]{};
            if(!GetModuleFileNameW(nullptr,exe,MAX_PATH)) return;
            const auto path=std::filesystem::path(exe).parent_path()/L"CM.Windows.Gaming.Input.dll";
            HMODULE module=GetModuleHandleW(L"CM.Windows.Gaming.Input.dll");
            if(!module) module=LoadLibraryExW(path.c_str(),nullptr,LOAD_WITH_ALTERED_SEARCH_PATH);
            wchar_t loaded[MAX_PATH]{};
            if(module && GetModuleFileNameW(module,loaded,MAX_PATH) && FileSha256(loaded)==WgiSha256) known=module;
        });
        return known;
    } catch(...) { return nullptr; }
}

bool Attach(HWND window) noexcept {
    try {
        if(attached.load()) return subclassed==window;
        if(!window || !IsWindow(window)) return false;
        SetLastError(0);
        const auto previous=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(window,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(&Procedure)));
        if(!previous) return false;
        original=previous; subclassed=window; attached.store(true);
        HookXInput();
        { std::lock_guard lock(scanMutex); scanWindow=window; scanRequested=true; }
        try { std::thread(ScanWheels).detach(); } catch(...) { }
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
            TakeScanned();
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
void WithholdToggle(UINT key) noexcept { toggleKey.store(key); }

// Research (F12020VR_RESEARCH_FOCUS="15:KILL,31:SET"): posts WM_KILLFOCUS or WM_SETFOCUS to the game's window at
// seconds since the first frame (the game key script's clock), as Windows sends them when the window loses or gets the
// keyboard focus: whether F1 2020 takes input after a focus loss (ProJict 96d8a50c, docs/research/direct-start.md).
struct FocusEvent { double at; UINT message; bool done; };
std::vector<FocusEvent> focusEvents;
std::atomic<unsigned> focusPosted{};
void LoadFocusEvents() {
    wchar_t text[512]{};
    const DWORD length=GetEnvironmentVariableW(L"F12020VR_RESEARCH_FOCUS",text,512);
    if(!length || length>=512) return;
    const std::wstring all(text,length);
    size_t position=0;
    while(position<all.size()) {
        const auto end=all.find_first_of(L" ,",position);
        const auto item=all.substr(position,end==std::wstring::npos ? std::wstring::npos : end-position);
        position=end==std::wstring::npos ? all.size() : end+1;
        const auto colon=item.find(L':');
        if(colon==std::wstring::npos) continue;
        const auto name=item.substr(colon+1);
        const UINT message=name==L"KILL" ? WM_KILLFOCUS : name==L"SET" ? WM_SETFOCUS : 0;
        if(message) focusEvents.push_back({_wtof(item.substr(0,colon).c_str()),message,false});
    }
}
unsigned FocusPosted() noexcept { return focusPosted.load(); }
// Research: the game's window object (GWLP_USERDATA, NeWindowWin), its focus flag [+293h] and the focus callback
// setOnFocus (1378520) calls, [+2c0h] (with [+2c8h]), as text for the session log.
bool ReadWindowObject(uintptr_t object,uint8_t& flag,uintptr_t& callback,uintptr_t& context) noexcept {
    __try {
        flag=*reinterpret_cast<const uint8_t*>(object+0x293);
        callback=*reinterpret_cast<const uintptr_t*>(object+0x2c0);
        context=*reinterpret_cast<const uintptr_t*>(object+0x2c8);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
std::string FocusState(HWND window) {
    const auto object=window ? static_cast<uintptr_t>(GetWindowLongPtrW(window,GWLP_USERDATA)) : 0;
    uint8_t flag{}; uintptr_t callback{},context{};
    if(!object || !ReadWindowObject(object,flag,callback,context)) return "none";
    const auto game=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    char text[160]{};
    sprintf_s(text,"has_focus=%u callback=%llx context=%llx",unsigned(flag),static_cast<unsigned long long>(callback>=game ? callback-game : callback),
              static_cast<unsigned long long>(context));
    return text;
}

void ResearchGameKeys(HWND window) noexcept {
    try {
        std::call_once(gameKeysOnce,[] { LoadGameKeys(); LoadFocusEvents(); gameKeysStart=GetTickCount64(); });
        if(!window) return;
        const double t=double(GetTickCount64()-gameKeysStart)/1000.0;
        for(auto& event:focusEvents)
            if(!event.done && t>=event.at) { PostMessageW(window,event.message,0,0); event.done=true; focusPosted.fetch_add(1); }
        if(gameKeys.empty()) return;
        for(auto& key:gameKeys) {
            if(key.phase==0 && t>=key.at) { PostMessageW(window,WM_INPUT,RIM_INPUT,LPARAM(MarkerBase|key.key)); key.phase=1; gameKeysPosted.fetch_add(1); }
            else if(key.phase==1 && t>=key.at+key.hold) { PostMessageW(window,WM_INPUT,RIM_INPUT,LPARAM(MarkerBase|0x10000|key.key)); key.phase=2; }
        }
    } catch(...) { }
}

std::string GameKeyReaders() {
    std::string text;
    const auto game=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    for(unsigned i=0;i<4;++i) {
        const auto caller=gameKeyReaders[i].load();
        if(!caller) break;
        HMODULE module{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(caller),&module);
        char item[64]{};
        sprintf_s(item,"%s+%llx:%u ",reinterpret_cast<uintptr_t>(module)==game ? "game" : "other",
                  static_cast<unsigned long long>(caller-reinterpret_cast<uintptr_t>(module)),gameKeyReaderReads[i].load());
        text+=item;
    }
    return text;
}
Devices Seen() noexcept { return {padsSeen.load(),unsigned(wheels.size()),xinputHooked.load(),unsigned(padScript.size()),padTaps.load(),padCalls.load(),unsigned(gameKeys.size()),gameKeysPosted.load(),gameKeysRead.load(),
                                     wgiHooked.load(),wgiReads.load(),scans.load(),scanMs.load()}; }
}
