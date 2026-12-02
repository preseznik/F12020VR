#include "cockpit_vr.h"
#include "eye_camera.h"
#include <windows.h>
#include <MinHook.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>

// The set-camera thunk (game_hooks_x64.asm) calls f12020vrCameraCommand with the original arguments before the
// handler runs, and restores every register before entering it (AGENTS.md: whole-program optimisation).
extern "C" void* f12020vrRealCameraHandler=nullptr;
extern "C" void f12020vrCameraHandlerThunk();

namespace f12020vr::cockpit {
namespace {
// Command types (the handler's switch): 4 world matrix, 5 projection parameters, 8 both.
constexpr int SetWorld=4,SetProjection=5,SetCamera=8;

// Steam build 6711724; the proxy checks the executable's SHA-256 before anything is installed.
struct Profile {
    const char* name;
    uintptr_t handlerRva;
    const uint8_t* bytes;
    size_t byteCount;
    unsigned cameraParameters,cameraWorld; // type 8's payload offsets, in floats
};
// F1_2020.exe (SHA-256 c3b62b2f…): 148a2e0, type 8 parameters at +0x10 and world at +0x80.
constexpr uint8_t Dx11HandlerBytes[]={0x48,0x89,0x74,0x24,0x18,0x48,0x89,0x7c,0x24,0x20,0x55,0x48,0x8d,0xac,0x24,0x00};
// F1_2020_dx12.exe (SHA-256 5fd6ac64…): 1497ae0, the same code with a 0x10 larger frame; type 8 parameters at +0x20
// and world at +0x90 (docs/research/dx12-camera.md).
constexpr uint8_t Dx12HandlerBytes[]={0x48,0x89,0x74,0x24,0x18,0x48,0x89,0x7c,0x24,0x20,0x55,0x48,0x8d,0xac,0x24,0xf0,0xfa,0xff,0xff,
                                      0x48,0x81,0xec,0x10,0x06};
constexpr Profile Profiles[]={{"F1_2020.exe",0x148a2e0,Dx11HandlerBytes,sizeof(Dx11HandlerBytes),0x10/4,0x80/4},
                              {"F1_2020_dx12.exe",0x1497ae0,Dx12HandlerBytes,sizeof(Dx12HandlerBytes),0x20/4,0x90/4}};
const Profile* profile{};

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

bool surveyOn{}; // research (F12020VR_RESEARCH_CAMERAS=1): the camera survey, activity and still periods
bool (*videoPlaying)() noexcept{}; // diagnostics: the video observer's state, when the proxy has one

// The scenes the headset shows in 3D. Everything else (intro videos, menus, loading screens) stays on the virtual
// screen; further scenes are added one by one (ProJict 0e7d894a). The main view's camera runs all the time, so the
// scene is told by the camera itself (docs/research/dx12-camera.md, survey of 2026-12-02):
// - intro videos: far 15 km but the camera at the world origin (no scene placed);
// - the menu scene: far 256 m or 1 km;
// - the loading screen: far 15 km with a 4.7 degree lens;
// - driving: far 15 km, a lens of about 50 degrees, the camera on the track;
// - the pause menu: the game stops, so the driving camera freezes (its matrix stays bit for bit the same) and the
//   car's reflection camera (a 90 degree square lens, near 0.001, far 200, ~2,900 commands a second while driving)
//   stops, while the main view and the mirrors keep rendering. A still camera alone is not a pause: before the
//   start the camera stands still too, with the reflection camera running in a real race (lab of 2026-12-02).
// The latest lens and place of the main view's camera (job threads).
std::atomic<float> mainFar{},mainWidth{},mainX{},mainY{},mainZ{};
// When the main camera's matrix last changed (GetTickCount64), and the matrix itself.
constexpr ULONGLONG FrozenMs=400,ReflectionStoppedMs=300;
std::atomic<ULONGLONG> mainMoved{},reflectionSeen{};
std::array<float,16> mainWorld{};
std::mutex mainWorldMutex;
std::atomic<unsigned> stillReports{};

// The game is paused: the main camera stands still and the reflection camera, which was running, has stopped. Without
// a reflection camera (reflections off) a pause can't be told from a still car, so it stays 3D.
bool Paused() noexcept {
    const auto now=GetTickCount64(),moved=mainMoved.load(std::memory_order_relaxed),reflection=reflectionSeen.load(std::memory_order_relaxed);
    return moved && now-moved>=FrozenMs && reflection && now-reflection>=ReflectionStoppedMs;
}

bool DrivingView() noexcept {
    const float farPlane=mainFar.load(std::memory_order_relaxed),width=mainWidth.load(std::memory_order_relaxed);
    const float x=mainX.load(std::memory_order_relaxed),y=mainY.load(std::memory_order_relaxed),z=mainZ.load(std::memory_order_relaxed);
    // width = 2 tan(fov / 2): 0.3 is 17 degrees, 4 is 127 degrees.
    return farPlane>=5000.f && width>=.3f && width<=4.f && std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && x*x+y*y+z*z>=1.f &&
           mainMoved.load(std::memory_order_relaxed) && !Paused();
}

// Any other camera's lens: the car's reflection camera marks the game running (see Paused).
void OtherCamera(int type,const float* payload) noexcept {
    if(type!=SetCamera && type!=SetProjection) return;
    const float* p=type==SetCamera ? payload+profile->cameraParameters : payload;
    if(std::fabs(p[eyecamera::Width]-2.f)<.01f && std::fabs(p[eyecamera::Height]-2.f)<.01f && p[0x30/4]<=1000.f && p[0x2c/4]<.01f)
        reflectionSeen.store(GetTickCount64(),std::memory_order_relaxed);
}

// A world command of the main view: records when the camera last moved, and (diagnostics) each still period of at
// least FrozenMs with its length, to check that driving never freezes the camera that long.
void MainWorld(const float* world) noexcept {
    const auto now=GetTickCount64();
    bool changed{};
    {
        std::lock_guard lock(mainWorldMutex);
        changed=std::memcmp(mainWorld.data(),world,sizeof(float)*16)!=0;
        if(changed) std::memcpy(mainWorld.data(),world,sizeof(float)*16);
    }
    const auto previous=mainMoved.load(std::memory_order_relaxed);
    if(!changed) return;
    mainMoved.store(now,std::memory_order_relaxed);
    if(surveyOn && logger && previous && now-previous>=FrozenMs && stillReports.fetch_add(1)<64)
        logger("XR main camera was still for %llu ms (pause menu or a frozen game) at pos=(%.1f,%.1f,%.1f)",
               static_cast<unsigned long long>(now-previous),world[12],world[13],world[14]);
}

// Diagnostics (F12020VR_DIAGNOSTICS=1): every perspective camera's projection and position, logged when it first
// appears and whenever its lens or its place changes, to tell the race view from intros and menus (bounded).
struct SurveyEntry { uintptr_t handler; float width,height,nearPlane,farPlane,x,y,z; unsigned commands,lines,windowStart; };
std::mutex surveyMutex;
std::array<SurveyEntry,32> survey{};
unsigned surveyUsed{},surveyLines{};
constexpr unsigned SurveyLines=400;

bool Changed(float a,float b,float tolerance) noexcept { return std::fabs(a-b)>tolerance*std::max(1.f,std::fabs(a)); }

// Every 2 s (diagnostics): the commands each camera got and how long the main camera has been still.
ULONGLONG activityStart{};
unsigned activityLines{};
void Activity() {
    const auto now=GetTickCount64();
    if(!activityStart) { activityStart=now; return; }
    if(now-activityStart<2000 || activityLines>=200) return;
    char text[512]{}; size_t length{};
    for(unsigned i=0;i<surveyUsed && length<sizeof(text)-40;++i) {
        auto& entry=survey[i];
        const auto count=entry.commands-entry.windowStart;
        entry.windowStart=entry.commands;
        if(count) length+=std::snprintf(text+length,sizeof(text)-length," %llx:%u",static_cast<unsigned long long>(entry.handler&0xfff),count);
    }
    const auto moved=mainMoved.load(std::memory_order_relaxed);
    ++activityLines; activityStart=now;
    logger("XR camera activity main_still_ms=%llu driving=%u paused=%u video=%u handlers%s",static_cast<unsigned long long>(moved ? now-moved : 0),
           unsigned(DrivingView()),unsigned(Paused()),unsigned(videoPlaying && videoPlaying()),text);
}

void Survey(uintptr_t handler,int type,const float* payload) noexcept {
    if(!surveyOn || !logger) return;
    try {
        const float* p=type==SetCamera ? payload+profile->cameraParameters : type==SetProjection ? payload : nullptr;
        const float* w=type==SetCamera ? payload+profile->cameraWorld : type==SetWorld ? payload : nullptr;
        if(p && !eyecamera::PlainPerspective(p)) return;
        std::lock_guard lock(surveyMutex);
        if(surveyLines>=SurveyLines) return;
        SurveyEntry* entry{};
        for(unsigned i=0;i<surveyUsed;++i) if(survey[i].handler==handler) { entry=&survey[i]; break; }
        if(!entry) {
            if(!p || surveyUsed>=survey.size()) return; // a handler joins with its first projection
            entry=&survey[surveyUsed++]; *entry={handler,0,0,0,0,0,0,0,0,0,0};
        }
        ++entry->commands;
        Activity();
        bool report=entry->commands==1;
        if(p) {
            report|=Changed(entry->width,p[eyecamera::Width],.01f) || Changed(entry->height,p[eyecamera::Height],.01f) ||
                    Changed(entry->nearPlane,p[0x2c/4],.01f) || Changed(entry->farPlane,p[0x30/4],.01f);
            entry->width=p[eyecamera::Width]; entry->height=p[eyecamera::Height]; entry->nearPlane=p[0x2c/4]; entry->farPlane=p[0x30/4];
        }
        if(w) {
            // A move of more than 50 m: another place (menu garage, track), not driving.
            const float dx=w[12]-entry->x,dy=w[13]-entry->y,dz=w[14]-entry->z;
            report|=std::sqrt(dx*dx+dy*dy+dz*dz)>50.f;
            entry->x=w[12]; entry->y=w[13]; entry->z=w[14];
        }
        if(!report || entry->lines>=24) return; // the rear-view mirrors switch lens every frame
        ++surveyLines; ++entry->lines;
        logger("XR camera survey handler=%p type=%d main=%u width=%.4f height=%.4f near=%.3f far=%.1f pos=(%.1f,%.1f,%.1f) commands=%u driving=%u",
               reinterpret_cast<void*>(handler),type,unsigned(handler==mainHandler.load()),entry->width,entry->height,entry->nearPlane,entry->farPlane,
               entry->x,entry->y,entry->z,entry->commands,unsigned(handler==mainHandler.load() && DrivingView()));
    } catch(...) { }
}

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
    const float* p=type==SetCamera ? payload+profile->cameraParameters : payload;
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
        if(!command || !payload || !profile) return;
        const int type=*command;
        if(type!=SetWorld && type!=SetProjection && type!=SetCamera) return;
        Survey(handler,type,payload);
        if(!MainView(handler,type,payload)) { OtherCamera(type,payload); return; }
        // The game's own values, before an eye replaces them.
        if(type==SetCamera || type==SetProjection) {
            const float* p=type==SetCamera ? payload+profile->cameraParameters : payload;
            mainFar.store(p[0x30/4],std::memory_order_relaxed); mainWidth.store(p[f12020vr::eyecamera::Width],std::memory_order_relaxed);
        }
        if(type==SetCamera || type==SetWorld) {
            const float* w=type==SetCamera ? payload+profile->cameraWorld : payload;
            mainX.store(w[12],std::memory_order_relaxed); mainY.store(w[13],std::memory_order_relaxed); mainZ.store(w[14],std::memory_order_relaxed);
            MainWorld(w);
        }
        if(!DrivingView()) return; // not a 3D scene: no eye, and the Present thread shows the virtual screen
        seen.store(true,std::memory_order_release);
        if(!requestActive.load(std::memory_order_acquire)) return;
        EyeRequest eye;
        if(!ReadRequest(eye)) return;
        bool applied=true;
        if(type==SetCamera) applied=f12020vr::eyecamera::ApplyFov(payload+profile->cameraParameters,eye.fov) &&
                                    f12020vr::eyecamera::ApplyPose(payload+profile->cameraWorld,eye.pose);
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

bool Install(Executable executable,Logger log,CameraObserver cameraObserver) noexcept {
    static std::once_flag once;
    static bool installed{};
    std::call_once(once,[&] {
        logger=log; observer=cameraObserver;
        // Research only (F12020VR_RESEARCH_CAMERAS=1): it takes a lock on every camera command of every thread.
        wchar_t research[8]{};
        surveyOn=GetEnvironmentVariableW(L"F12020VR_RESEARCH_CAMERAS",research,8)==1 && research[0]==L'1';
        const auto& selected=Profiles[executable==Executable::Dx12 ? 1 : 0];
        imageBase=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
        auto* target=reinterpret_cast<uint8_t*>(imageBase+selected.handlerRva);
        if(std::memcmp(target,selected.bytes,selected.byteCount)) { if(log) log("XR stereo refused: %s camera handler bytes differ",selected.name); return; }
        profile=&selected;
        const auto initialized=MH_Initialize();
        if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) { if(log) log("XR stereo unavailable: MinHook=%d",initialized); return; }
        const auto created=MH_CreateHook(target,reinterpret_cast<void*>(&f12020vrCameraHandlerThunk),&f12020vrRealCameraHandler);
        const auto enabled=created==MH_OK ? MH_EnableHook(target) : created;
        installed=enabled==MH_OK;
        if(!installed) profile=nullptr;
        if(log) log("XR stereo camera hook %s at 0x%llx create=%d enable=%d observer=%u",selected.name,static_cast<unsigned long long>(selected.handlerRva),
                    created,enabled,unsigned(cameraObserver!=nullptr));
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

void SetVideoQuery(bool (*playing)() noexcept) noexcept { videoPlaying=playing; }

void SetSceneAspect(float aspect) noexcept { if(std::isfinite(aspect) && aspect>0.f) sceneAspect.store(aspect); }
}
