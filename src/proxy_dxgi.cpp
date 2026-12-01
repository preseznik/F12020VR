// The DX12 proxy (dxgi.dll in the game folder, loaded by F1_2020_dx12.exe's import table). Forwards every export
// to the system dxgi.dll; the three factory constructors are observed after the system call returns.
#include "dx12_observer.h"
#include <intrin.h>
#include <filesystem>

// Resolve only the Windows DLL by absolute path; never search the game folder. On the caller's thread, never in
// DllMain.
static FARPROC RealProc(const char* name) {
    static HMODULE real=[] {
        wchar_t system[MAX_PATH]{};
        const auto length=GetSystemDirectoryW(system,MAX_PATH);
        if(!length || length>=MAX_PATH) return HMODULE{};
        return LoadLibraryExW((std::filesystem::path(system)/L"dxgi.dll").c_str(),nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    }();
    FARPROC proc=real ? GetProcAddress(real,name) : nullptr;
    if(!proc) __fastfail(FAST_FAIL_FATAL_APP_EXIT);
    return proc;
}

extern "C" HRESULT WINAPI ProxyCreateDXGIFactory(REFIID riid,void** factory) {
    const auto fn=reinterpret_cast<HRESULT (WINAPI*)(REFIID,void**)>(RealProc("CreateDXGIFactory"));
    const HRESULT result=fn(riid,factory);
    if(SUCCEEDED(result) && factory) f12020vr::dx12::ObserveFactory(static_cast<IUnknown*>(*factory));
    return result;
}

extern "C" HRESULT WINAPI ProxyCreateDXGIFactory1(REFIID riid,void** factory) {
    const auto fn=reinterpret_cast<HRESULT (WINAPI*)(REFIID,void**)>(RealProc("CreateDXGIFactory1"));
    const HRESULT result=fn(riid,factory);
    if(SUCCEEDED(result) && factory) f12020vr::dx12::ObserveFactory(static_cast<IUnknown*>(*factory));
    return result;
}

extern "C" HRESULT WINAPI ProxyCreateDXGIFactory2(UINT flags,REFIID riid,void** factory) {
    const auto fn=reinterpret_cast<HRESULT (WINAPI*)(UINT,REFIID,void**)>(RealProc("CreateDXGIFactory2"));
    const HRESULT result=fn(flags,riid,factory);
    if(SUCCEEDED(result) && factory) f12020vr::dx12::ObserveFactory(static_cast<IUnknown*>(*factory));
    return result;
}

extern "C" BOOL __cdecl F12020VRGetStatus(F12020VRStatus* status,UINT size) {
    if(!status || size!=sizeof(F12020VRStatus)) return FALSE;
    f12020vr::dx12::ReadStatus(*status);
    return TRUE;
}

BOOL WINAPI DllMain(HINSTANCE,DWORD reason,LPVOID) {
    if(reason==DLL_PROCESS_ATTACH) f12020vr::dx12::ProcessAttach();
    return TRUE;
}

#include "forwarders.inc"
