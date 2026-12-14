#include "direct_start.h"
#include <windows.h>
#include <MinHook.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

// The benchmark update's thunk (direct_start_x64.asm) calls f12020vrBenchmarkUpdate with the mode before the original.
extern "C" void* f12020vrRealBenchmarkUpdate=nullptr;
extern "C" void f12020vrBenchmarkUpdateThunk();
// The setting getter's thunk (direct_start_x64.asm) answers from these for the primary player: -1 is the game's own.
extern "C" void* f12020vrRealSetting=nullptr;
extern "C" int32_t f12020vrSettingOverrides[32]={-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1};
extern "C" uint32_t f12020vrSettingReads[32]={};
extern "C" void f12020vrSettingThunk();

namespace f12020vr::directstart {
namespace {
// F1_2020_dx12.exe (SHA-256 5fd6ac64…): the end of GameModeBenchmark::onSessionEnter's flag call, from the setup of
// its arguments (mov r9d,7; mov rcx,rdi; movzx ebx,[rax+3a]; lea r8d,[r9-6]; movzx edx,bl) to the call itself.
constexpr uintptr_t CallSite=0xe07590;
constexpr uint8_t Context[]={0x41,0xb9,0x07,0x00,0x00,0x00,0x48,0x8b,0xcf,0x0f,0xb6,0x58,0x3a,0x45,0x8d,0x41,0xfa,0x0f,0xb6,0xd3};
constexpr uint8_t Call[]={0xe8,0x8b,0x46,0x43,0x00}; // call 123bc20 (setControllerFlag)
constexpr uint8_t Nop5[]={0x0f,0x1f,0x44,0x00,0x00};

// The chosen camera from the start (docs/research/direct-start.md). GameModeBenchmark::update (e07210) runs every frame;
// its own reads pin the fields used here: the in-progress flag, true from lights out (cmp byte [rbx+8120c],0 at e07323;
// set by onStartLightsComplete at e05df8) and the camera
// system, the run index and the run's camera_mode (mov r10,[rbx+bd8]; ...; mov eax,[rbx+81200]; imul rcx,rax,98;
// cmp [rcx+rbx+80ca0],sil at e07393).
constexpr uintptr_t UpdateRva=0xe07210;
constexpr uint8_t UpdateEntry[]={0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57,0x48,0x83,0xec,0x30,0x48,0x8b,0x81,0x28,0x12,0x08,0x00};
constexpr uintptr_t InProgressCheckRva=0xe07323;
constexpr uint8_t InProgressCheck[]={0x80,0xbb,0x0c,0x12,0x08,0x00,0x00};
constexpr uintptr_t CycleRva=0xe07393;
constexpr uint8_t Cycle[]={0x4c,0x8b,0x93,0xd8,0x0b,0x00,0x00,0x4d,0x85,0xd2,0x74,0x49,0x8b,0x83,0x00,0x12,0x08,0x00,0x48,0x69,0xc8,0x98,0x00,0x00,0x00,
                           0x40,0x38,0xb4,0x19,0xa0,0x0c,0x08,0x00};
// onStartLightsComplete's forced camera (e05aa0): mov rdx,[r10+68]; xor r9d,r9d; mov rcx,r10; call 18cf2a0, the
// RacingVehicleCameraManager's setTargetVehicleAndCamera(manager, vehicle, name, viewport); its entry walks the
// manager's vehicles ([rcx+50] to [rcx+58], 38h apart, the vehicle at +8).
constexpr uintptr_t LightsCallRva=0xe05aa0;
constexpr uint8_t LightsCall[]={0x49,0x8b,0x52,0x68,0x45,0x33,0xc9,0x49,0x8b,0xca,0xe8,0xf1,0x97,0xac,0x00};
constexpr uintptr_t SetCameraRva=0x18cf2a0;
constexpr uint8_t SetCameraEntry[]={0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57,
                                    0x41,0x56,0x41,0x57,0x48,0x83,0xec,0x20,0x48,0x8b,0x59,0x50,0x49,0x8b,0xf8,0x48,
                                    0x8b,0x41,0x58,0x48,0x8b,0xf2,0x45,0x8b,0xf9,0x48,0x8b,0xe9,0x48,0x3b,0xd8,0x74,
                                    0x0f,0x48,0x39,0x73,0x08,0x74,0x4f,0x48,0x83,0xc3,0x38,0x48,0x3b,0xd8,0x75,0xf1};
constexpr uintptr_t InProgress=0x8120c,Cameras=0xbd8,RunIndex=0x81200,RunCamera=0x80ca0,RunStride=0x98;
constexpr uintptr_t TargetVehicle=0x68,VehiclesBegin=0x50,VehiclesEnd=0x58,VehicleStride=0x38,VehicleOffset=8;
constexpr uint32_t MaxRuns=9; // the runs' entries at 80ca0 end before the run index at 81200
// camera_mode (docs/research/benchmark.md) -> the game's camera name, as onStartLightsComplete passes them.
struct Forced { uint8_t mode; uintptr_t nameRva; const char* name; };
constexpr Forced ForcedCameras[]={{2,0x2060a20,"cockpit"},{3,0x21077b4,"chase"},{4,0x21077a0,"chasefar"},{5,0x2107954,"nose"},{6,0x2060a28,"pod"}};
// The manager's vehicle entry (setTargetVehicleAndCamera, 18cf326 on): its camera set at +10, looked up by name with
// 18ca3f0 (the set's cameras from [+38] to [+40]), and the camera shown at +18.
constexpr uintptr_t SetCameraTailRva=0x18cf326;
constexpr uint8_t SetCameraTail[]={0x48,0x85,0xdb,0x74,0xb5,0x48,0x8b,0x4b,0x10,0x48,0x8b,0xd7,0xe8,0xb9,0xb0,0xff,0xff,0x4c,0x8b,0xf0,
                                   0x48,0x85,0xc0,0x75,0x1a,0xb9,0x4a,0x6b,0xac,0x8a,0xe8,0x07,0x65,0x95,0xfe,0x84,0xc0,0x74,0xbe,0x4c,
                                   0x8b,0xcf,0x48,0x8d,0x15,0x29,0x12,0x9a,0x00,0xeb,0x9f,0x45,0x8b,0xcf,0x4d,0x8b,0xc6,0x48,0x8b,0xd6,
                                   0x48,0x8b,0xcd,0xe8,0x56,0x01,0x00,0x00,0x3c,0x01,0x74,0x9d,0x4a,0x8d,0x3c,0xfd,0x00,0x00,0x00,0x00,
                                   0x49,0x8b,0xc7,0x48,0x8b,0x54,0x2f,0x68,0x45,0x8b,0xc7,0x48,0x8b,0xcd,0xe8,0xa7,0xfd,0xff,0xff,0x48,
                                   0x89,0x74,0x2f,0x68,0x33,0xd2,0x48,0x8b,0xcb,0x4c,0x89,0x73,0x18,0x44,0x89,0x7b,0x34,0xe8,0xb0,0xf5,
                                   0xff,0xff,0xb0,0x01};
constexpr uintptr_t LookupRva=0x18ca3f0;
constexpr uint8_t LookupEntry[]={0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57,
                                 0x48,0x83,0xec,0x20,0x48,0x8b,0x59,0x38,0x48,0x8b,0xea,0x48,0x8b,0x79,0x40,0x48};
constexpr uintptr_t EntryCameras=0x10,EntryShown=0x18;
constexpr uintptr_t TCamNameRva=0x2060a28; // "pod", the T-cam F1 2020 shows until lights out
constexpr unsigned MaxReapplies=20;
using SetCamera=bool (*)(uintptr_t manager,uintptr_t vehicle,const char* name,uint32_t viewport);
using Lookup=uintptr_t (*)(uintptr_t cameras,const char* name);

// Difficulty and assists (docs/research/direct-start.md, "Difficulty and assists"): the benchmark start keeps the
// player's own DifficultySystem settings (it sets only safety car 15 and formation lap 18 to off, e06659..e066e6), so
// the launcher's choices are answered by DifficultySystem::getSetting (adb0b0)(system, index, player) for this process.
// The player's profile is never written. Indices from the settings' names (adf9c0's table at ae0794), ranges from the
// game's assist presets (adb300) and the options lists (8f9f90, 915830).
constexpr uintptr_t GetSettingRva=0xadb0b0;
constexpr uint8_t GetSettingEntry[]={0x40,0x53,0x55,0x56,0x48,0x83,0xec,0x30,0x48,0x63,0xf2,0x41,0x8b,0xd8,0x45,0x8b,0xc8,0x48,0x8d,0x54,0x24,0x68,
                                     0x44,0x8b,0xc6,0x48,0x8b,0xe9,0xe8,0x6f,0xfe,0xff,0xff}; // ...; call adaf40 (the fixed rules)
struct Setting { uint32_t index; int32_t maximum; const char* name; };
constexpr Setting Settings[]={{0,110,"ai_strength"},{1,1,"flashbacks"},{3,3,"braking_assist"},{4,1,"abs"},{5,2,"traction_control"},
                              {6,2,"dynamic_racing_line"},{7,1,"racing_line_type"},{8,3,"gearbox"},{9,1,"pit_assist"},{10,1,"pit_release_assist"},
                              {14,3,"vehicle_damage"}};
// driving_proficiency (2) stays the player's: getSetting reads it again through its own entry (adb1a4) to pick a
// preset's value, so a forced Custom (5) would give the settings left to the game the profile's stored custom values.
std::atomic<bool> assistsPending{};

uintptr_t base{};
Logger logger{};
std::atomic<bool> cameraDone{true};
unsigned updates{}, reapplies{};
const Forced* forced{};

bool Flag(const wchar_t* name) noexcept {
    wchar_t value[8]{};
    return GetEnvironmentVariableW(name,value,8)==1 && value[0]==L'1';
}

bool Same(uintptr_t rva,const uint8_t* bytes,size_t size) noexcept { return !std::memcmp(reinterpret_cast<const void*>(base+rva),bytes,size); }

// The vehicle's entry in the camera manager, or 0. Looked up every time: the entries are a vector.
uintptr_t Entry(uintptr_t manager,uintptr_t vehicle) noexcept {
    auto entry=*reinterpret_cast<const uintptr_t*>(manager+VehiclesBegin);
    const auto end=*reinterpret_cast<const uintptr_t*>(manager+VehiclesEnd);
    for(unsigned i=0; entry && entry<end && i<256; ++i,entry+=VehicleStride)
        if(*reinterpret_cast<const uintptr_t*>(entry+VehicleOffset)==vehicle) return entry;
    return 0;
}

bool Set(uintptr_t manager,uintptr_t vehicle) noexcept {
    return reinterpret_cast<SetCamera>(base+SetCameraRva)(manager,vehicle,reinterpret_cast<const char*>(base+forced->nameRva),0);
}

// On the game's thread, every benchmark update until lights out: the run's forced camera on the followed car as soon as
// the camera manager has it, as onStartLightsComplete does at lights out. F1 2020 puts its T-cam back as the start
// sequence begins (lab 2026-12-03), so the camera is set again whenever the T-cam shows before lights out. The run's
// in-progress flag is onStartLightsComplete's m_inProgress (set at e05df8), so it only says lights out has come.
void ApplyCamera(uintptr_t mode) noexcept {
    const bool lightsOut=*reinterpret_cast<const uint8_t*>(mode+InProgress)!=0;
    const auto manager=*reinterpret_cast<const uintptr_t*>(mode+Cameras);
    const auto vehicle=manager ? *reinterpret_cast<const uintptr_t*>(manager+TargetVehicle) : uintptr_t{};
    const auto entry=vehicle ? Entry(manager,vehicle) : uintptr_t{};
    if(lightsOut) {
        cameraDone=true;
        if(!logger) return;
        if(forced) logger("Direct start camera: lights out; %s set again %u times before it",forced->name,reapplies);
        else logger("Direct start camera: the car was not in the camera manager before lights out (%u updates); F1 2020 sets the camera",updates);
        return;
    }
    if(!entry) { if(!forced) ++updates; return; }
    if(!forced) {
        const auto run=*reinterpret_cast<const uint32_t*>(mode+RunIndex);
        const auto camera=run<MaxRuns ? *reinterpret_cast<const uint8_t*>(mode+RunCamera+uintptr_t(run)*RunStride) : uint8_t(0xff);
        for(const auto& item:ForcedCameras) if(item.mode==camera) forced=&item;
        if(!forced) { cameraDone=true; if(logger) logger("Direct start camera: camera_mode %u is not a forced camera; F1 2020 chooses",unsigned(camera)); return; }
        const bool changed=Set(manager,vehicle);
        if(logger) logger("Direct start camera: %s before lights out (%s, after %u updates)",forced->name,changed ? "set" : "already shown",updates);
        if(forced->nameRva==TCamNameRva) cameraDone=true;
        return;
    }
    const auto cameras=*reinterpret_cast<const uintptr_t*>(entry+EntryCameras);
    const auto tcam=cameras ? reinterpret_cast<Lookup>(base+LookupRva)(cameras,reinterpret_cast<const char*>(base+TCamNameRva)) : uintptr_t{};
    if(!tcam || *reinterpret_cast<const uintptr_t*>(entry+EntryShown)!=tcam) return;
    if(++reapplies>MaxReapplies) { cameraDone=true; if(logger) logger("Direct start camera: F1 2020 keeps showing the T-cam; %s comes at lights out",forced->name); return; }
    const bool changed=Set(manager,vehicle);
    if(logger && reapplies<=3) logger("Direct start camera: F1 2020 showed the T-cam again; %s %s",forced->name,changed ? "set again" : "not set");
}

// F12020VR_DIRECT_ASSISTS: "index=value" pairs separated by commas, from the launcher (DirectAssists.Environment).
// Anything unknown or out of range leaves the whole list to the game.
bool ParseAssists() noexcept {
    char text[256]{};
    const DWORD length=GetEnvironmentVariableA("F12020VR_DIRECT_ASSISTS",text,sizeof(text));
    if(!length || length>=sizeof(text)) return false;
    int32_t values[32]; for(auto& value:values) value=-1;
    bool any=false;
    for(const char* cursor=text; *cursor;) {
        char* end{};
        const long index=std::strtol(cursor,&end,10);
        if(end==cursor || *end!='=') return false;
        const char* number=end+1;
        const long value=std::strtol(number,&end,10);
        if(end==number || (*end && *end!=',')) return false;
        const Setting* known{};
        for(const auto& item:Settings) if(long(item.index)==index) known=&item;
        if(!known || value<0 || value>known->maximum) return false;
        values[index]=int32_t(value); any=true;
        cursor=*end ? end+1 : end;
    }
    if(!any) return false;
    // F1 2020 keeps ABS on while braking assist is on (adaf40); the launcher only turns ABS off with braking assist off.
    if(values[4]==0 && values[3]!=0) return false;
    std::memcpy(f12020vrSettingOverrides,values,sizeof(values));
    return true;
}

void InstallAssists() noexcept {
    if(!ParseAssists()) {
        char text[8]{};
        if(logger && GetEnvironmentVariableA("F12020VR_DIRECT_ASSISTS",text,sizeof(text))) logger("Direct start assists: unexpected F12020VR_DIRECT_ASSISTS; the game's own settings apply");
        return;
    }
    if(!Same(GetSettingRva,GetSettingEntry,sizeof(GetSettingEntry))) { if(logger) logger("Direct start assists: unexpected code at RVA %llx; the game's own settings apply",static_cast<unsigned long long>(GetSettingRva)); return; }
    const auto initialized=MH_Initialize();
    if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { if(logger) logger("Direct start assists: MinHook=%d; the game's own settings apply",initialized); return; }
    auto* target=reinterpret_cast<void*>(base+GetSettingRva);
    const auto created=MH_CreateHook(target,reinterpret_cast<void*>(&f12020vrSettingThunk),&f12020vrRealSetting);
    const auto enabled=created==MH_OK ? MH_EnableHook(target) : created;
    assistsPending=enabled==MH_OK;
    if(!logger) return;
    char chosen[384]{}; size_t used=0;
    for(const auto& item:Settings) {
        if(f12020vrSettingOverrides[item.index]<0 || used>=sizeof(chosen)) continue;
        const int written=std::snprintf(chosen+used,sizeof(chosen)-used," %s=%d",item.name,f12020vrSettingOverrides[item.index]);
        if(written>0) used+=size_t(written);
    }
    logger("Direct start assists: getSetting hook create=%d enable=%d;%s",created,enabled,chosen);
}

// At lights out: how often the game read each chosen setting by then (0: it reads that one elsewhere or later).
void LogAssistReads() noexcept {
    assistsPending=false;
    if(!logger) return;
    char reads[384]{}; size_t used=0;
    for(uint32_t index=0; index<32; ++index) {
        if(f12020vrSettingOverrides[index]<0 || used>=sizeof(reads)) continue;
        const char* name="?";
        for(const auto& item:Settings) if(item.index==index) name=item.name;
        const int written=std::snprintf(reads+used,sizeof(reads)-used," %s=%u",name,f12020vrSettingReads[index]);
        if(written>0) used+=size_t(written);
    }
    logger("Direct start assists: reads answered by lights out:%s",reads);
}

// The player's camera controls (docs/research/direct-start.md, "The camera button"). GameModeBenchmark::onSessionEnter
// also inhibits every camera control of every car for reason 0, BenchmarkMode (RacingVehicleCameraManagerInputControls
// at 25e2e58, 18d00b0(controls, 0)): change camera, look behind, look left and right, free look. A normal race clears
// its start's inhibit when the start lights end, but those state exits are skipped in benchmark mode, so the block
// stays all session. The call becomes a 5-byte nop: the controls work as in a normal race.
constexpr uintptr_t CameraBlockRva=0xe075d6;
// mov dword [r14+be0],0; test rcx,rcx; je e075db; xor edx,edx
constexpr uint8_t CameraBlockContext[]={0x41,0xc7,0x86,0xe0,0x0b,0x00,0x00,0x00,0x00,0x00,0x00,0x48,0x85,0xc9,0x74,0x07,0x33,0xd2};
constexpr uint8_t CameraBlockCall[]={0xe8,0xd5,0x8a,0xac,0x00}; // call 18d00b0 (inhibit all controls)

// Replaces code at rva after checking expected, and the bytes before it, against the game's.
bool Replace(uintptr_t rva,const uint8_t* context,size_t contextSize,const uint8_t* expected,const uint8_t* replacement,size_t size,const char* what) noexcept {
    if(!Same(rva-contextSize,context,contextSize) || !Same(rva,expected,size)) {
        if(logger) logger("Direct start %s: unexpected code at RVA %llx; left as it is",what,static_cast<unsigned long long>(rva));
        return false;
    }
    auto* site=reinterpret_cast<uint8_t*>(base+rva);
    DWORD old{};
    if(!VirtualProtect(site,size,PAGE_EXECUTE_READWRITE,&old)) {
        if(logger) logger("Direct start %s: VirtualProtect %lu; left as it is",what,GetLastError());
        return false;
    }
    std::memcpy(site,replacement,size);
    DWORD ignored{};
    VirtualProtect(site,size,old,&ignored);
    FlushInstructionCache(GetCurrentProcess(),site,size);
    return true;
}

void InstallCameraControls() noexcept {
    if(Replace(CameraBlockRva,CameraBlockContext,sizeof(CameraBlockContext),CameraBlockCall,Nop5,sizeof(Nop5),"camera controls") && logger)
        logger("Direct start camera controls: the player's camera buttons work (benchmark inhibit not set)");
}

// The pause menu's Settings tab (docs/research/direct-start.md, "The pause menu"). PauseAvailabilityViewModel's refresh
// (c88060) clears its 34 entries, and for GameModeBenchmark turns on Quit alone and returns (mov byte [rbx+17],1; jmp
// c88a70). The patch goes on to the Settings tab a normal offline session gets instead (c88a10..c88a6d: driving
// assists, gameplay, on-screen display, controls, audio, graphics, camera, telemetry, Tobii, then Quit), with dl=0 for
// the time-trial flag that path reads ([rsp+90], 0 in this branch) and ZF set, so Race Director ([rbx+9], setne) stays
// off. Every other input of that path is computed before c88283. Restart, retire and flashback stay hidden.
constexpr uintptr_t PauseQuitRva=0xc88288;
// mov [rsp+a8],r12b; cmp [rbx+28],rsi; je c88884; test dil,dil; je c88299 (dil: the mode is GameModeBenchmark)
constexpr uint8_t PauseContext[]={0x44,0x88,0xa4,0x24,0xa8,0x00,0x00,0x00,0x48,0x39,0x73,0x28,0x0f,0x84,0x01,0x06,0x00,0x00,0x40,0x84,0xff,0x74,0x11};
constexpr uint8_t PauseQuitOnly[]={0xc6,0x43,0x17,0x01,0xe9,0xdf,0x07,0x00,0x00}; // mov byte [rbx+17],1; jmp c88a70
constexpr uint8_t PauseSettings[]={0x31,0xd2,0xe9,0x81,0x07,0x00,0x00,0x90,0x90}; // xor edx,edx; jmp c88a10; nop; nop
static_assert(sizeof(PauseQuitOnly)==sizeof(PauseSettings));

void InstallPauseSettings() noexcept {
    if(Replace(PauseQuitRva,PauseContext,sizeof(PauseContext),PauseQuitOnly,PauseSettings,sizeof(PauseSettings),"pause menu") && logger)
        logger("Direct start pause menu: Settings tab added (controls, graphics, audio, assists and more)");
}

void InstallCamera() noexcept {
    if(!Same(UpdateRva,UpdateEntry,sizeof(UpdateEntry)) || !Same(InProgressCheckRva,InProgressCheck,sizeof(InProgressCheck)) || !Same(CycleRva,Cycle,sizeof(Cycle)) ||
       !Same(LightsCallRva,LightsCall,sizeof(LightsCall)) || !Same(SetCameraRva,SetCameraEntry,sizeof(SetCameraEntry)) ||
       !Same(SetCameraTailRva,SetCameraTail,sizeof(SetCameraTail)) || !Same(LookupRva,LookupEntry,sizeof(LookupEntry))) {
        if(logger) logger("Direct start camera: unexpected code; the camera comes at lights out");
        return;
    }
    for(const auto& item:ForcedCameras)
        if(std::strcmp(reinterpret_cast<const char*>(base+item.nameRva),item.name)) { if(logger) logger("Direct start camera: unexpected camera names; the camera comes at lights out"); return; }
    const auto initialized=MH_Initialize();
    if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { if(logger) logger("Direct start camera: MinHook=%d; the camera comes at lights out",initialized); return; }
    auto* target=reinterpret_cast<void*>(base+UpdateRva);
    cameraDone=false;
    const auto created=MH_CreateHook(target,reinterpret_cast<void*>(&f12020vrBenchmarkUpdateThunk),&f12020vrRealBenchmarkUpdate);
    const auto enabled=created==MH_OK ? MH_EnableHook(target) : created;
    if(enabled!=MH_OK) cameraDone=true;
    if(logger) logger("Direct start camera: update hook create=%d enable=%d",created,enabled);
}
}

bool Requested() noexcept { return Flag(L"F12020VR_DIRECT_START") || Flag(L"F12020VR_RESEARCH_DIRECT_START"); }

bool Install(Logger log) noexcept {
    static std::once_flag once;
    static bool installed{};
    try {
        std::call_once(once,[&] {
            logger=log;
            base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
            auto* site=reinterpret_cast<uint8_t*>(base)+CallSite;
            if(std::memcmp(site-sizeof(Context),Context,sizeof(Context)) || std::memcmp(site,Call,sizeof(Call))) {
                if(log) log("Direct start: unexpected code at RVA %llx; the benchmark start stays AI-driven",static_cast<unsigned long long>(CallSite));
                return;
            }
            DWORD old{};
            if(!VirtualProtect(site,sizeof(Nop5),PAGE_EXECUTE_READWRITE,&old)) {
                if(log) log("Direct start: VirtualProtect %lu; the benchmark start stays AI-driven",GetLastError());
                return;
            }
            std::memcpy(site,Nop5,sizeof(Nop5));
            DWORD ignored{};
            VirtualProtect(site,sizeof(Nop5),old,&ignored);
            FlushInstructionCache(GetCurrentProcess(),site,sizeof(Nop5));
            installed=true;
            if(log) log("Direct start: the benchmark start leaves the followed car to the player (BENCHMARK controller flag not set)");
            InstallAssists();
            InstallCamera();
            InstallCameraControls();
            InstallPauseSettings();
        });
    } catch(...) { }
    return installed;
}
}

extern "C" void f12020vrBenchmarkUpdate(uintptr_t mode) noexcept {
    using namespace f12020vr::directstart;
    if(!mode) return;
    if(assistsPending.load(std::memory_order_relaxed) && *reinterpret_cast<const uint8_t*>(mode+InProgress)) LogAssistReads();
    if(cameraDone.load(std::memory_order_relaxed)) return;
    ApplyCamera(mode);
}
