#define DIRECTINPUT_VERSION 0x0800
#include "wheel_instances.h"
#include "wheel_rule.h"
#include <dinput.h>
#include <MinHook.h>
#include <wrl/client.h>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace f12020vr::wheelinstances {
namespace {
using Microsoft::WRL::ComPtr;
using EnumWideFn=HRESULT (STDMETHODCALLTYPE*)(IDirectInput8W*,DWORD,LPDIENUMDEVICESCALLBACKW,LPVOID,DWORD);
using EnumNarrowFn=HRESULT (STDMETHODCALLTYPE*)(IDirectInput8A*,DWORD,LPDIENUMDEVICESCALLBACKA,LPVOID,DWORD);
EnumWideFn realEnumWide{};
EnumNarrowFn realEnumNarrow{};

Logger logger{};
std::vector<wheelrule::Bound> rules; // set once, before the hooks
std::mutex logMutex;
std::vector<GUID> logged;
std::atomic<unsigned> hiddenCount{},enumerations{};
thread_local int unfiltered{};

std::string Text(const GUID& value) {
    wchar_t wide[40]{}; char narrow[40]{};
    StringFromGUID2(value,wide,40);
    for(unsigned i=0;i<39 && wide[i];++i) narrow[i]=char(wide[i]);
    return narrow;
}

// One enumeration, kept whole: DIDEVICEINSTANCEA and W both start with their size and the instance and product GUIDs.
template<class Instance> BOOL CALLBACK Collect(const Instance* instance,void* context) {
    try { if(instance) static_cast<std::vector<Instance>*>(context)->push_back(*instance); } catch(...) { return DIENUM_STOP; }
    return DIENUM_CONTINUE;
}
std::string Name(const DIDEVICEINSTANCEW& instance) {
    char text[MAX_PATH*3]{};
    WideCharToMultiByte(CP_UTF8,0,instance.tszProductName,-1,text,sizeof(text)-1,nullptr,nullptr);
    return text;
}
std::string Name(const DIDEVICEINSTANCEA& instance) { return std::string(instance.tszProductName,strnlen(instance.tszProductName,MAX_PATH)); }

// The enumeration the caller asked for, without a bound wheel's other controllers. The game's callback gets the same
// structures DirectInput gave, in the same order.
template<class Input,class Instance,class Callback,class Real> HRESULT Enumerate(Real real,Input* self,DWORD type,Callback callback,void* reference,DWORD flags) {
    if(!callback || unfiltered>0 || rules.empty()) return real(self,type,callback,reference,flags);
    std::vector<Instance> found;
    std::vector<wheelrule::Seen> connected;
    try {
        const HRESULT result=real(self,type,&Collect<Instance>,&found,flags);
        if(FAILED(result)) return real(self,type,callback,reference,flags);
        for(const auto& instance:found) connected.push_back({instance.guidInstance,instance.guidProduct});
        if(logger && enumerations.fetch_add(1)<3) logger("Wheels: controllers enumerated in the game's process (class %lu, flags 0x%lx): %zu found",type,flags,found.size());
        for(const auto& instance:found) {
            const bool hide=wheelrule::Hidden(rules,connected,instance.guidInstance,instance.guidProduct);
            {
                std::lock_guard lock(logMutex);
                const bool known=std::any_of(logged.begin(),logged.end(),[&](const GUID& id) { return IsEqualGUID(id,instance.guidInstance)!=0; });
                if(!known && logged.size()<64) {
                    logged.push_back(instance.guidInstance);
                    if(hide) hiddenCount.fetch_add(1);
                    if(logger) logger("Wheels: %s instance=%s product=%s%s",Name(instance).c_str(),Text(instance.guidInstance).c_str(),Text(instance.guidProduct).c_str(),
                                      hide ? ": not shown to F1 2020 (another controller of a wheel with launcher bindings)" : "");
                }
            }
            if(hide) continue;
            if(callback(&instance,reference)!=DIENUM_CONTINUE) break;
        }
        return result;
    } catch(...) { return real(self,type,callback,reference,flags); }
}
HRESULT STDMETHODCALLTYPE EnumWide(IDirectInput8W* self,DWORD type,LPDIENUMDEVICESCALLBACKW callback,LPVOID reference,DWORD flags) {
    return Enumerate<IDirectInput8W,DIDEVICEINSTANCEW>(realEnumWide,self,type,callback,reference,flags);
}
HRESULT STDMETHODCALLTYPE EnumNarrow(IDirectInput8A* self,DWORD type,LPDIENUMDEVICESCALLBACKA callback,LPVOID reference,DWORD flags) {
    return Enumerate<IDirectInput8A,DIDEVICEINSTANCEA>(realEnumNarrow,self,type,callback,reference,flags);
}

bool Hook(void* target,void* detour,void** original) {
    return MH_CreateHook(target,detour,original)==MH_OK && MH_EnableHook(target)==MH_OK;
}
}

bool Install(Logger log) noexcept {
    static std::once_flag once;
    static bool installed{};
    try {
        std::call_once(once,[&] {
            logger=log;
            wchar_t text[2048]{};
            const DWORD length=GetEnvironmentVariableW(L"F12020VR_WHEELS",text,2048);
            if(!length) return; // no driving presets for wheels in this session: only Report() is used
            if(length>=2048 || !wheelrule::Parse(std::wstring_view(text,length),rules)) {
                if(log) log("Wheels: the launcher's list of bound wheels was refused; every controller is shown to F1 2020");
                return;
            }
            HMODULE self{};
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&EnumWide),&self);
            ComPtr<IDirectInput8W> wide;
            ComPtr<IDirectInput8A> narrow;
            const auto initialized=MH_Initialize();
            const HRESULT createdWide=DirectInput8Create(self,DIRECTINPUT_VERSION,IID_IDirectInput8W,reinterpret_cast<void**>(wide.GetAddressOf()),nullptr);
            const HRESULT createdNarrow=DirectInput8Create(self,DIRECTINPUT_VERSION,IID_IDirectInput8A,reinterpret_cast<void**>(narrow.GetAddressOf()),nullptr);
            void* enumWide=wide ? (*reinterpret_cast<void***>(wide.Get()))[4] : nullptr;
            void* enumNarrow=narrow ? (*reinterpret_cast<void***>(narrow.Get()))[4] : nullptr;
            const bool ready=(initialized==MH_OK || initialized==MH_ERROR_ALREADY_INITIALIZED) && enumWide && enumNarrow;
            const bool hookedWide=ready && Hook(enumWide,reinterpret_cast<void*>(&EnumWide),reinterpret_cast<void**>(&realEnumWide));
            const bool hookedNarrow=ready && enumNarrow!=enumWide && Hook(enumNarrow,reinterpret_cast<void*>(&EnumNarrow),reinterpret_cast<void**>(&realEnumNarrow));
            // F1 2020 asks for IID_IDirectInput8W only (1cf9bc8; the A interface's IID is not in the executable), so the wide
            // hook decides. The narrow one is for anything else in the process, where DirectInput lets it be hooked.
            installed=hookedWide;
            unsigned instances{};
            for(const auto& rule:rules) instances+=unsigned(rule.instances.size());
            if(log) log("Wheels: one controller per bound wheel installed=%u (%zu products, %u instances with launcher bindings; DirectInput wide=0x%08lx narrow=0x%08lx hooks=%u/%u)",
                        unsigned(installed),rules.size(),instances,static_cast<unsigned long>(createdWide),static_cast<unsigned long>(createdNarrow),unsigned(hookedWide),unsigned(hookedNarrow));
            if(!installed) rules.clear();
        });
    } catch(...) { }
    return installed;
}

Unfiltered::Unfiltered() noexcept { ++unfiltered; }
Unfiltered::~Unfiltered() { --unfiltered; }

void Report(const char* name,const char* instance,const long axes[8]) noexcept {
    try {
        if(logger && name && instance && axes)
            logger("Wheels: %s instance=%s first read x=%ld y=%ld z=%ld rx=%ld ry=%ld rz=%ld slider0=%ld slider1=%ld",name,instance,
                   axes[0],axes[1],axes[2],axes[3],axes[4],axes[5],axes[6],axes[7]);
    } catch(...) { }
}
}
