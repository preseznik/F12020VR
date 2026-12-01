#include "cockpit_vr.h"
#include "eye_camera.h"
#include <windows.h>
#include <MinHook.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

// The set-camera thunk (game_hooks_x64.asm) calls f12020vrCameraCommand with the original arguments before the
// handler runs, and restores every register before entering it (AGENTS.md: whole-program optimisation).
extern "C" void* f12020vrRealCameraHandler=nullptr;
extern "C" void f12020vrCameraHandlerThunk();

namespace f12020vr::cockpit {
namespace {
// F1_2020.exe 1.0.75.9689 (SHA-256 c3b62b2f…, checked by the proxy before anything is installed).
constexpr uintptr_t CameraHandlerRva=0x148a2e0;
constexpr uint8_t CameraHandlerBytes[16]={0x48,0x89,0x74,0x24,0x18,0x48,0x89,0x7c,0x24,0x20,0x55,0x48,0x8d,0xac,0x24,0x00};
// Command types (148a2e0's switch): 4 world matrix, 5 projection parameters, 8 both (parameters at +0x10, world +0x80).
constexpr int SetWorld=4,SetProjection=5,SetCamera=8;

Logger logger{};
CameraObserver observer{};
uintptr_t imageBase{};

// Present thread → job threads: a seqlock, so a reader never applies half of a request.
std::atomic<uint64_t> requestSequence{};
EyeRequest request;
std::atomic<bool> requestActive{};
// Job threads → Present thread.
std::atomic<uint64_t> usedId{};
std::atomic<unsigned> usedEye{};
std::atomic<bool> used{},seen{};
std::atomic<float> sceneAspect{};
std::atomic<uintptr_t> mainHandler{};
std::atomic<unsigned> reports{};

bool ReadRequest(EyeRequest& output) noexcept {
    for(unsigned attempt=0;attempt<8;++attempt) {
        const auto before=requestSequence.load(std::memory_order_acquire);
        if(before&1) continue;
        std::memcpy(&output,&request,sizeof(output));
        std::atomic_thread_fence(std::memory_order_acquire);
        if(requestSequence.load(std::memory_order_relaxed)==before) return true;
    }
    return false;
}

// The main view: a plain perspective camera whose window has the back buffer's aspect and a far plane of at least
// 1 km, recognised by its projection command (type 5, as the cockpit benchmark sets it, or 8). The first such
// handler is kept for the session and logged; its world and projection commands then carry the eye.
bool MainView(uintptr_t handler,int type,const float* payload) noexcept {
    const auto known=mainHandler.load(std::memory_order_acquire);
    if(known) return handler==known;
    if(type!=SetCamera && type!=SetProjection) return false;
    const float* p=type==SetCamera ? payload+4 : payload;
    const float aspect=sceneAspect.load();
    if(!eyecamera::PlainPerspective(p) || aspect<=0.f || std::fabs(p[eyecamera::Width]/p[eyecamera::Height]-aspect)>.01f*aspect || p[0x30/4]<1000.f) return false;
    uintptr_t expected{};
    if(mainHandler.compare_exchange_strong(expected,handler) && logger)
        logger("XR stereo main view handler=%p width=%.4f height=%.4f near=%.3f far=%.1f",reinterpret_cast<void*>(handler),p[eyecamera::Width],p[eyecamera::Height],p[0x2c/4],p[0x30/4]);
    return true;
}
}
}

extern "C" void f12020vrCameraCommand(uintptr_t handler,const int* command,float* payload,uintptr_t returnAddress) noexcept {
    using namespace f12020vr::cockpit;
    try {
        if(observer) observer(handler,command,payload,returnAddress);
        if(!command || !payload) return;
        const int type=*command;
        if(type!=SetWorld && type!=SetProjection && type!=SetCamera) return;
        if(!MainView(handler,type,payload)) return;
        seen.store(true,std::memory_order_release);
        if(!requestActive.load(std::memory_order_acquire)) return;
        EyeRequest eye;
        if(!ReadRequest(eye)) return;
        bool applied=true;
        if(type==SetCamera) applied=f12020vr::eyecamera::ApplyFov(payload+4,eye.fov) && f12020vr::eyecamera::ApplyPose(payload+32,eye.pose);
        else if(type==SetProjection) applied=f12020vr::eyecamera::ApplyFov(payload,eye.fov);
        else applied=f12020vr::eyecamera::ApplyPose(payload,eye.pose);
        if(applied) {
            usedId.store(eye.id,std::memory_order_relaxed); usedEye.store(eye.eye,std::memory_order_relaxed);
            used.store(true,std::memory_order_release);
        } else if(logger && reports.fetch_add(1)<8) logger("XR stereo camera type=%d not applied: unexpected camera values",type);
    } catch(...) { }
}

namespace f12020vr::cockpit {
bool Requested() noexcept {
    wchar_t value[8]{};
    return GetEnvironmentVariableW(L"F12020VR_STEREO",value,8)==1 && value[0]==L'1';
}

bool Install(Logger log,CameraObserver cameraObserver) noexcept {
    static std::once_flag once;
    static bool installed{};
    std::call_once(once,[&] {
        logger=log; observer=cameraObserver;
        imageBase=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
        auto* target=reinterpret_cast<uint8_t*>(imageBase+CameraHandlerRva);
        if(std::memcmp(target,CameraHandlerBytes,sizeof(CameraHandlerBytes))) { if(log) log("XR stereo refused: camera handler bytes differ"); return; }
        const auto initialized=MH_Initialize();
        if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { if(log) log("XR stereo unavailable: MinHook=%d",initialized); return; }
        const auto created=MH_CreateHook(target,reinterpret_cast<void*>(&f12020vrCameraHandlerThunk),&f12020vrRealCameraHandler);
        const auto enabled=created==MH_OK ? MH_EnableHook(target) : created;
        installed=enabled==MH_OK;
        if(log) log("XR stereo camera hook at 0x%llx create=%d enable=%d observer=%u",static_cast<unsigned long long>(CameraHandlerRva),created,enabled,unsigned(cameraObserver!=nullptr));
    });
    return installed;
}

void Publish(const EyeRequest& value) noexcept {
    requestSequence.fetch_add(1,std::memory_order_acq_rel);
    std::memcpy(&request,&value,sizeof(request));
    requestSequence.fetch_add(1,std::memory_order_release);
    requestActive.store(true,std::memory_order_release);
}

void Withdraw() noexcept { requestActive.store(false,std::memory_order_release); }

bool TakeUsed(uint64_t& id,unsigned& eye) noexcept {
    if(!used.exchange(false,std::memory_order_acq_rel)) return false;
    id=usedId.load(std::memory_order_relaxed); eye=usedEye.load(std::memory_order_relaxed);
    return true;
}

bool TakeSeen() noexcept { return seen.exchange(false,std::memory_order_acq_rel); }

void SetSceneAspect(float aspect) noexcept { if(std::isfinite(aspect) && aspect>0.f) sceneAspect.store(aspect); }
}
