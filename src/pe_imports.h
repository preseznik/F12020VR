#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>

// Import-table (IAT) hooks on the game's own imports by ordinal (controller rumble, ProJict 782d9df5; DIRT3VR 6aaa92b
// src/pe_imports.h, unchanged but for the namespace and this comment). F1_2020_dx12.exe imports XINPUT1_4.dll and
// WS2_32.dll by ordinal only. Swapping the game's import slot sees only the game's calls, never another module's
// (overlays, SimHub plugins, the runtime), and chains over an inline hook of the same export (the seat menu's
// XInputGetState, vr_menu_input.cpp), which the game then still reaches through the slot's old value.
namespace f12020vr::peimports {

// The import slot of dll!#ordinal in a mapped image, or nullptr: the DLL name is matched
// without case, and only by-ordinal imports count. image may be a module loaded as an image
// resource (the low flag bits of its handle cleared).
inline void** FindImportSlot(const uint8_t* image,const char* dll,WORD ordinal) noexcept {
    if(!image || !dll) return nullptr;
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE || dos->e_lfanew<=0) return nullptr;
    const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS*>(image+dos->e_lfanew);
    if(nt->Signature!=IMAGE_NT_SIGNATURE || nt->OptionalHeader.NumberOfRvaAndSizes<=IMAGE_DIRECTORY_ENTRY_IMPORT) return nullptr;
    const auto& directory=nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if(!directory.VirtualAddress || directory.Size<sizeof(IMAGE_IMPORT_DESCRIPTOR)) return nullptr;
    for(auto* entry=reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(image+directory.VirtualAddress);entry->Name;++entry) {
        if(_stricmp(reinterpret_cast<const char*>(image+entry->Name),dll)) continue;
        // The original thunks keep the ordinals after the loader fills the slots with addresses.
        if(!entry->OriginalFirstThunk || !entry->FirstThunk) continue;
        const auto* names=reinterpret_cast<const IMAGE_THUNK_DATA*>(image+entry->OriginalFirstThunk);
        auto* slots=reinterpret_cast<IMAGE_THUNK_DATA*>(const_cast<uint8_t*>(image)+entry->FirstThunk);
        for(;names->u1.AddressOfData;++names,++slots)
            if(IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal) && IMAGE_ORDINAL(names->u1.Ordinal)==ordinal)
                return reinterpret_cast<void**>(&slots->u1.Function);
    }
    return nullptr;
}

// Puts replacement into the slot and returns the old value in original (set before the swap,
// so a call racing the swap already finds it). False leaves the slot unchanged.
inline bool SwapImportSlot(void** slot,void* replacement,void** original) noexcept {
    if(!slot || !replacement || !original) return false;
    DWORD protection{};
    if(!VirtualProtect(slot,sizeof(void*),PAGE_READWRITE,&protection)) return false;
    *original=*slot;
    InterlockedExchangePointer(slot,replacement);
    DWORD ignored{};
    VirtualProtect(slot,sizeof(void*),protection,&ignored);
    return true;
}

}
