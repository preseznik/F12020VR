#include "research_wheel.h"
#include <windows.h>
#include <MinHook.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

// The cockpit update's thunk (research_wheel_x64.asm) calls f12020vrWheelTrace with the car before the original.
extern "C" void* f12020vrRealCockpitUpdate=nullptr;
extern "C" void f12020vrCockpitUpdateThunk();

namespace f12020vr::researchwheel {
namespace {
// F1_2020_dx12.exe (SHA-256 5fd6ac64…), docs/research/cockpit-wheel.md. The cockpit update, a virtual of the car's
// visual object (vtable slot at 203dee0): push rdi; sub rsp,80h; mov rdi,rcx; mov rcx,[rcx+1200h].
constexpr uintptr_t UpdateRva=0x16d3f0;
constexpr uint8_t UpdateEntry[]={0x40,0x57,0x48,0x81,0xec,0x80,0x00,0x00,0x00,0x48,0x8b,0xf9,0x48,0x8b,0x89,0x00,0x12,0x00,0x00};
// The pose's getter (slot 1 of the table at car+1260): [[car+1290]+98]+10. Local matrices at [pose], 30h per node; the
// skeleton at [pose+38]: node count (u16) at +0, name ids (u32) at +8 (1547930's fallback), bind pose at +18.
constexpr uintptr_t PoseGetterRva=0x16eb70;
constexpr uint8_t PoseGetter[]={0x48,0x8b,0x41,0x30,0x48,0x85,0xc0,0x74,0x0c,0x48,0x8b,0x80,0x98,0x00,0x00,0x00,0x48,0x83,0xc0,0x10,0xc3};
// The cockpit setup's node index stores (mov [rdi+0fd4h],eax …): left hand, right hand, steer_master, driver position.
constexpr uintptr_t NodeStoreRva=0x165af2;
constexpr uint8_t NodeStore[]={0x89,0x87,0xd4,0x0f,0x00,0x00};
// The interned-name lookup 13afab0(djb2 hash, name) -> id or -1 (13af810 takes a lock and interns; this only reads).
constexpr uintptr_t InternLookupRva=0x13afab0;
constexpr uint8_t InternLookup[]={0x89,0x4c,0x24,0x08,0x53,0x48,0x83,0xec,0x30,0x48,0x8b,0xda,0x4c,0x8d,0x44,0x24,0x40,0x48,0x8d,0x54,0x24,0x20};
constexpr uintptr_t PoseHolder=0x1290,LHand=0xfd4,RHand=0xfd8,SteerMaster=0xfdc,DriverPosition=0xfe0;
constexpr uintptr_t SteeringSlot=0x1350,SlotSize=0x48;
constexpr unsigned MaxCars=8,MaxNodes=1024,MaxStateLines=120000,MaxNodeSamples=400;
constexpr double NodeIntervalMs=500;
using InternLookupFn=int (*)(uint32_t hash,const char* name);

uintptr_t base{};
Logger logger{};
std::mutex mutex;
FILE* stateFile{};
FILE* nodeFile{};
bool filesFailed{};
LARGE_INTEGER frequency{},start{};
uintptr_t cars[MaxCars]{};
unsigned calls[MaxCars]{};
double lastNodes[MaxCars]{};
unsigned stateLines{},nodeSamples{};

// Cockpit names from the executable (strings beside steer_master) and guesses; their interned ids name the nodes.
const char* const Names[]={"steer_master","steering_wheel","steering","steer","wheel","steeringwheel","steering_steer",
    "d_steering_wheel","d_steer","steer_wheel","d_wheel","sw","d_lhand_dummy","d_rhand_dummy","dummy_driver_position",
    "d_tyre_ik_helper","d_mix_ik_helper","d_rearwing_ik_helper","d_radio_ik_helper","ik_button_neutral","ik_button_pit_limiter",
    "ik_brake_bias","ik_gear_lever","ik_brake_bias_up","ik_brake_bias_down","d_mix_dummy","d_tyre_dummy","d_needle_tach",
    "needle_tach","needle_petrol","needle_limiter","driver_cornering","halo","body_incar_x","eyes_x","hands_x","female_arms_x",
    "harness_x","harness_classic_x","root","body","head","neck","driver","l_hand","r_hand","hand_l","hand_r","lhand","rhand",
    "l_arm","r_arm","arm_l","arm_r","bip01","bip01_l_hand","bip01_r_hand","gear_up","gear_down","paddle_l","paddle_r"};

double Ms() noexcept {
    LARGE_INTEGER now{}; QueryPerformanceCounter(&now);
    return 1000.0*double(now.QuadPart-start.QuadPart)/double(frequency.QuadPart);
}

bool Same(uintptr_t rva,const uint8_t* bytes,size_t size) noexcept { return !std::memcmp(reinterpret_cast<const void*>(base+rva),bytes,size); }

uint32_t Djb2(const char* text) noexcept {
    uint32_t hash=5381;
    for(; *text; ++text) hash=hash*33+uint8_t(*text);
    return hash;
}

struct State {
    float f60,f40,f4c,a14,a18,a1c,a20; // f40 the steering target, f4c the speed
    int a24,a2c,a38;
    float slot[14];      // the steering slot's dwords from +10h as floats
    uint32_t slotIndex;  // [slot+28h]
    float steer[12];     // steer_master's local matrix
    int lhand,rhand,steerMaster,driverPosition;
    unsigned nodes;
};

// Reads through raw pointers only, under SEH: a car that is being torn down reads as a failure.
bool ReadState(uintptr_t car,State& out) noexcept {
    __try {
        out.f60=*reinterpret_cast<const float*>(car+0xf60);
        out.f40=*reinterpret_cast<const float*>(car+0xf40); out.f4c=*reinterpret_cast<const float*>(car+0xf4c);
        out.a14=*reinterpret_cast<const float*>(car+0x1a14); out.a18=*reinterpret_cast<const float*>(car+0x1a18);
        out.a1c=*reinterpret_cast<const float*>(car+0x1a1c); out.a20=*reinterpret_cast<const float*>(car+0x1a20);
        out.a24=*reinterpret_cast<const int*>(car+0x1a24); out.a2c=*reinterpret_cast<const int*>(car+0x1a2c);
        out.a38=*reinterpret_cast<const int*>(car+0x1a38);
        std::memcpy(out.slot,reinterpret_cast<const void*>(car+SteeringSlot+0x10),sizeof(out.slot));
        out.slotIndex=*reinterpret_cast<const uint32_t*>(car+SteeringSlot+0x28);
        out.lhand=*reinterpret_cast<const int*>(car+LHand); out.rhand=*reinterpret_cast<const int*>(car+RHand);
        out.steerMaster=*reinterpret_cast<const int*>(car+SteerMaster); out.driverPosition=*reinterpret_cast<const int*>(car+DriverPosition);
        std::memset(out.steer,0,sizeof(out.steer)); out.nodes=0;
        const auto holder=*reinterpret_cast<const uintptr_t*>(car+PoseHolder);
        if(!holder) return true;
        const auto instance=*reinterpret_cast<const uintptr_t*>(holder+0x98);
        if(!instance) return true;
        const auto pose=instance+0x10;
        const auto locals=*reinterpret_cast<const uintptr_t*>(pose);
        const auto skeleton=*reinterpret_cast<const uintptr_t*>(pose+0x38);
        if(!locals || !skeleton) return true;
        out.nodes=*reinterpret_cast<const uint16_t*>(skeleton);
        if(out.steerMaster>=0 && unsigned(out.steerMaster)<out.nodes)
            std::memcpy(out.steer,reinterpret_cast<const void*>(locals+uintptr_t(out.steerMaster)*0x30),sizeof(out.steer));
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Every node's name id and local matrix (12 floats).
bool ReadNodes(uintptr_t car,unsigned& count,uint32_t* ids,float* matrices) noexcept {
    __try {
        count=0;
        const auto holder=*reinterpret_cast<const uintptr_t*>(car+PoseHolder);
        if(!holder) return false;
        const auto instance=*reinterpret_cast<const uintptr_t*>(holder+0x98);
        if(!instance) return false;
        const auto pose=instance+0x10;
        const auto locals=*reinterpret_cast<const uintptr_t*>(pose);
        const auto skeleton=*reinterpret_cast<const uintptr_t*>(pose+0x38);
        if(!locals || !skeleton) return false;
        unsigned nodes=*reinterpret_cast<const uint16_t*>(skeleton);
        if(nodes>MaxNodes) nodes=MaxNodes;
        const auto names=*reinterpret_cast<const uint32_t* const*>(skeleton+8);
        for(unsigned i=0;i<nodes;++i) {
            ids[i]=names ? names[i] : 0xffffffffu;
            std::memcpy(matrices+i*12,reinterpret_cast<const void*>(locals+uintptr_t(i)*0x30),12*sizeof(float));
        }
        count=nodes;
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int LookupName(const char* name) noexcept {
    __try { return reinterpret_cast<InternLookupFn>(base+InternLookupRva)(Djb2(name),name); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return -2; }
}

bool OpenFiles() {
    if(stateFile) return true;
    if(filesFailed) return false;
    char folder[1024]{};
    const DWORD length=GetEnvironmentVariableA("F12020VR_LOG_DIR",folder,sizeof(folder));
    filesFailed=true;
    if(!length || length>=sizeof(folder)) return false;
    const std::string root(folder,length);
    if(fopen_s(&stateFile,(root+"\\wheel-state.csv").c_str(),"w") || !stateFile) return false;
    if(fopen_s(&nodeFile,(root+"\\wheel-nodes.csv").c_str(),"w") || !nodeFile) { fclose(stateFile); stateFile=nullptr; return false; }
    filesFailed=false;
    fputs("ms,car,calls,f60,a14,a18,a1c,a20,a24,a2c,a38,s10,s14,s18,s1c,s20,s24,s28,s2c,s30,s34,s38,s3c,s40,s44,slotIndex,"
          "m00,m01,m02,m10,m11,m12,m20,m21,m22,m30,m31,m32,f40,f4c\n",stateFile);
    fputs("ms,car,node,id,m00,m01,m02,m10,m11,m12,m20,m21,m22,m30,m31,m32\n",nodeFile);
    // The names' ids, once (-1: not interned).
    for(const char* name:Names) fprintf(nodeFile,"#name,%s,%d\n",name,LookupName(name));
    return true;
}

void Trace(uintptr_t car) {
    std::lock_guard lock(mutex);
    if(!OpenFiles()) return;
    unsigned index=MaxCars;
    for(unsigned i=0;i<MaxCars;++i) if(cars[i]==car) { index=i; break; }
    State state{};
    if(index==MaxCars) {
        for(unsigned i=0;i<MaxCars;++i) if(!cars[i]) { index=i; break; }
        if(index==MaxCars) return;
        if(!ReadState(car,state)) return;
        cars[index]=car;
        fprintf(nodeFile,"#car,%u,%p,nodes=%u,lhand=%d,rhand=%d,steer_master=%d,driver_position=%d\n",index,reinterpret_cast<void*>(car),
                state.nodes,state.lhand,state.rhand,state.steerMaster,state.driverPosition);
        if(logger) logger("Research wheel: car %u nodes=%u steer_master=%d hands=%d/%d",index,state.nodes,state.steerMaster,state.lhand,state.rhand);
    } else if(!ReadState(car,state)) return;
    ++calls[index];
    const double ms=Ms();
    if(stateLines<MaxStateLines) {
        ++stateLines;
        fprintf(stateFile,"%.2f,%u,%u,%.5f,%.5f,%.5f,%.5f,%.5f,%d,%d,%d",ms,index,calls[index],state.f60,state.a14,state.a18,state.a1c,state.a20,state.a24,state.a2c,state.a38);
        for(float value:state.slot) fprintf(stateFile,",%.5g",value);
        fprintf(stateFile,",%u",state.slotIndex);
        for(float value:state.steer) fprintf(stateFile,",%.5f",value);
        fprintf(stateFile,",%.5f,%.3f\n",state.f40,state.f4c);
        if(stateLines%2000==0) fflush(stateFile);
    }
    if(nodeSamples<MaxNodeSamples && ms-lastNodes[index]>=NodeIntervalMs) {
        lastNodes[index]=ms;
        static uint32_t ids[MaxNodes];
        static float matrices[MaxNodes*12];
        unsigned count{};
        if(ReadNodes(car,count,ids,matrices)) {
            ++nodeSamples;
            for(unsigned i=0;i<count;++i) {
                fprintf(nodeFile,"%.2f,%u,%u,%d",ms,index,i,int(ids[i]));
                for(unsigned j=0;j<12;++j) fprintf(nodeFile,",%.5f",matrices[i*12+j]);
                fputc('\n',nodeFile);
            }
            fflush(nodeFile);
        }
    }
}
}

bool Requested() noexcept {
    wchar_t value[8]{};
    return GetEnvironmentVariableW(L"F12020VR_RESEARCH_WHEEL",value,8)==1 && value[0]==L'1';
}

void Install(Logger log) noexcept {
    static std::once_flag once;
    try {
        std::call_once(once,[&] {
            logger=log;
            base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
            if(!Same(UpdateRva,UpdateEntry,sizeof(UpdateEntry)) || !Same(PoseGetterRva,PoseGetter,sizeof(PoseGetter)) ||
               !Same(NodeStoreRva,NodeStore,sizeof(NodeStore)) || !Same(InternLookupRva,InternLookup,sizeof(InternLookup))) {
                if(log) log("Research wheel: unexpected code; no trace");
                return;
            }
            QueryPerformanceFrequency(&frequency); QueryPerformanceCounter(&start);
            const auto initialized=MH_Initialize();
            if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { if(log) log("Research wheel: MinHook=%d",initialized); return; }
            auto* target=reinterpret_cast<void*>(base+UpdateRva);
            const auto created=MH_CreateHook(target,reinterpret_cast<void*>(&f12020vrCockpitUpdateThunk),&f12020vrRealCockpitUpdate);
            const auto enabled=created==MH_OK ? MH_EnableHook(target) : created;
            if(log) log("Research wheel: cockpit update hook create=%d enable=%d",created,enabled);
        });
    } catch(...) { }
}
}

extern "C" void f12020vrWheelTrace(uintptr_t car) noexcept {
    if(!car) return;
    try { f12020vr::researchwheel::Trace(car); } catch(...) { }
}
