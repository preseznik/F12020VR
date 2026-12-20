#include "cockpit_vr.h"
#include "eye_camera.h"
#include "eye_step.h"
#include <windows.h>
#include <MinHook.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <string_view>

// The set-camera thunk (game_hooks_x64.asm) calls f12020vrCameraCommand with the original arguments before the
// handler runs, and restores every register before entering it (AGENTS.md: whole-program optimisation).
extern "C" void* f12020vrRealCameraHandler=nullptr;
extern "C" void f12020vrCameraHandlerThunk();
extern "C" void* f12020vrRealTaaFill=nullptr;
extern "C" void f12020vrTaaFillThunk();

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
// Frame generation: the main view's game camera for the latest requests (CameraFor), by request id.
std::mutex cameraMutex;
std::array<FrameCamera,4> cameras{};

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
// Which of a stereo pair's two game steps each frame took (eye_step.h). The Present thread marks where a frame starts.
// The frame's first command of the main view takes the step the game's tick gave it (stepQuery); its first world
// command then looks at the game's own camera, whose move since the frame before checks the tick's word.
unsigned (*stepQuery)() noexcept{};
std::atomic<bool> frameStart{},frameWorld{},frameMismatch{};
std::atomic<int> frameKind{};
eyestep::FrameSteps frameSteps; // under mainWorldMutex, as the rest
eyestep::FrameKinds frameKinds;
float framePosition[3]{};
double wholeMoved{},heldMoved{};
unsigned wholeFrames{},heldFrames{},unknownFrames{},wholeSeen{},heldSeen{},stepsDiffered{};
std::atomic<unsigned> mismatches{};

// Which kind of view the main camera is (docs/research/dx12-camera.md, benchmark camera cycle of 2026-12-02), told by
// its distance from a camera fixed to the player's car: the car's reflection cube (90 degree square lens, near 0.001,
// far 200) sits in the car, 0.22-0.27 m from the cockpit camera, about 0.5 m from the T-cam, 1.9-2.0 m from the camera
// over the nose, 2.7-2.9 m from the nose camera and 5-7.5 m from the chase cameras; replays' TV cameras were 14-70 m
// away. With car reflections at Medium or below there is no cube; the rear-view mirrors' camera (near 0.05) is then the
// reference, about 1.9 m from the cockpit camera and 3 m or more from the others. Unknown (neither seen lately) counts
// as the cockpit, as before the classes existed. While the game switches cameras it sends both for about a second,
// so a new class must hold for SettleMs before it counts.
enum class View { Cockpit, Car, Cinematic };
std::atomic<uintptr_t> cubeHandler{},mirrorHandler{};
std::atomic<float> cubeX{},cubeY{},cubeZ{},mirrorX{},mirrorY{},mirrorZ{};
std::atomic<ULONGLONG> cubePlaced{},mirrorPlaced{};
std::atomic<unsigned> flatViews{}; // FlatCar | FlatCinematic: F12020VR_FLAT_VIEWS, the parts the player keeps flat
// The rear-view mirrors' camera alternates two lenses (left and right mirror); the first lens seen is the reference
// one, and its full matrix is kept: fixed to the car, it gives the car's frame (camera shake research and stabilizing).
std::atomic<float> mirrorLens{},mirrorReferenceLens{};
std::array<float,16> mirrorWorld{};
std::mutex mirrorWorldMutex;
std::atomic<ULONGLONG> mirrorWorldPlaced{};
// Research (F12020VR_RESEARCH_CAMERA_SHAKE=1): the main camera's pose in the reference mirror's frame, per world
// command, into camera-shake.csv in the session's log folder (bounded).
bool shakeOn{};
FILE* shakeFile{};
std::mutex shakeMutex;
unsigned shakeLines{};
LARGE_INTEGER shakeStart{},shakeFrequency{};
// Research (F12020VR_RESEARCH_PREV_CAMERA=1, ProJict 7f002fdd): the main view's camera holder before each of its
// commands, its current camera (+10h) and previous camera (+160h, docs/research/dx12-camera.md), 0x150 bytes each, into
// prev-camera.csv: whether the previous camera is the last frame's (per-eye TAA history). Reads only.
bool prevOn{};
FILE* prevFile{};
std::mutex prevMutex;
unsigned prevLines{};
// Research (F12020VR_RESEARCH_TAA_EYES=own, ProJict 7f002fdd, docs/research/each-eye.md "Each eye its own TAA history"):
// once a frame (128b420) the game copies each camera holder's current camera (+10h) into its previous one (+160h), so in
// alternate-eye 3D each eye's frame reprojects against the other eye's camera. At the main view's first command of a
// frame the holder's previous camera is the camera the frame before rendered with, jitter included; it is kept as that
// eye's. Once this frame's eye is known, that eye's own kept camera goes into +160h: what scene_view_prev and TAA's
// reprojection are built from. The texture side is in screen_vr12.cpp (TaaHistory).
bool ownOn{};
std::atomic<bool> ownFrame{};
std::mutex ownMutex;
constexpr size_t CameraBytes=0x150;
struct OwnCamera { bool valid{}; uint8_t bytes[CameraBytes]{}; };
OwnCamera ownCameras[2]; // under ownMutex
uintptr_t ownHolder{};
int ownLastEye=-1;
bool ownWritten{};
std::atomic<unsigned> ownSet{},ownKept{},ownUnreadable{};
// F12020VR_RESEARCH_TAA_PARITY=hold (as taahistory::ParityHeld): 128b070 flips the frame parity at 25dd28c each frame
// (eax=[25dd28c]-1 &1 -> 25dd28c, that -1 &1 -> 24222c8, bytes checked at 128b10c); a right-eye frame flips it back.
bool parityOn{};
std::atomic<unsigned> parityHeld{};
constexpr uintptr_t ParityRva=0x25dd28c,ParityOtherRva=0x24222c8,ParityFlipRva=0x128b10c;
constexpr uint8_t ParityFlipBytes[]={0x8b,0x05,0x7a,0x21,0x35,0x01,0xff,0xc8,0x44,0x88,0x25,0x5e,0x21,0x35,0x01,0x83,0xe0,0x01,0x89,0x05,0x68,0x21,0x35,0x01};
// Research (F12020VR_RESEARCH_TAA_FILL=1): at each call of the TAA pass's constant fill (1534930), the two camera blocks the
// pass reads (its +140h and +148h, constructor arguments from the view's +380h; cameraPosDiff is the distance between
// their translations at +120h) and the main view holder's current and previous camera, into taa-fill.csv. Reads only.
bool fillOn{};
FILE* fillFile{};
std::mutex fillMutex;
unsigned fillLines{};
LARGE_INTEGER fillStart{},fillFrequency{};
constexpr uintptr_t TaaFillRva=0x1534930;
constexpr uint8_t TaaFillBytes[]={0x48,0x8b,0xc4,0x55,0x53,0x57,0x41,0x57,0x48,0x8d,0xa8,0x88,0xfc,0xff,0xff,0x48,0x81,0xec,0x58,0x04,0x00,0x00};
constexpr unsigned FlatCar=1,FlatCinematic=2;
constexpr ULONGLONG PlacedMs=300,SettleMs=250;
std::atomic<int> lastView{-1},settledView{0},candidateView{0};
std::atomic<ULONGLONG> candidateSince{};
float Distance(float x,float y,float z) noexcept {
    const float dx=x-mainX.load(std::memory_order_relaxed),dy=y-mainY.load(std::memory_order_relaxed),dz=z-mainZ.load(std::memory_order_relaxed);
    return std::sqrt(dx*dx+dy*dy+dz*dz);
}
View Classify(float& distance) noexcept {
    const auto now=GetTickCount64();
    distance=-1.f;
    if(const auto placed=cubePlaced.load(std::memory_order_relaxed); placed && now-placed<=PlacedMs) {
        distance=Distance(cubeX.load(std::memory_order_relaxed),cubeY.load(std::memory_order_relaxed),cubeZ.load(std::memory_order_relaxed));
        return distance<1.f ? View::Cockpit : distance<10.f ? View::Car : View::Cinematic;
    }
    if(const auto placed=mirrorPlaced.load(std::memory_order_relaxed); placed && now-placed<=PlacedMs) {
        distance=Distance(mirrorX.load(std::memory_order_relaxed),mirrorY.load(std::memory_order_relaxed),mirrorZ.load(std::memory_order_relaxed));
        return distance<2.6f ? View::Cockpit : distance<12.f ? View::Car : View::Cinematic;
    }
    return View::Cockpit;
}
// The player keeps this kind of view flat (Graphics > 3D: other car cameras, replays and TV cameras).
bool FlatView() noexcept {
    const auto flat=flatViews.load(std::memory_order_relaxed);
    float distance{};
    const int instant=int(Classify(distance));
    const auto tick=GetTickCount64();
    if(instant==settledView.load(std::memory_order_relaxed)) candidateView.store(instant,std::memory_order_relaxed);
    else if(candidateView.exchange(instant,std::memory_order_relaxed)!=instant) candidateSince.store(tick,std::memory_order_relaxed);
    else if(tick-candidateSince.load(std::memory_order_relaxed)>=SettleMs) settledView.store(instant,std::memory_order_relaxed);
    const auto view=View(settledView.load(std::memory_order_relaxed));
    // Diagnostics: each change of the settled class, with what told it.
    const int now=int(view);
    if(logger && lastView.exchange(now)!=now && reports.fetch_add(1)<200)
        logger("XR view %s distance=%.2f m (reference %s)",view==View::Cockpit ? "cockpit" : view==View::Car ? "car camera" : "cinematic",double(distance),
               distance<0 ? "none" : cubePlaced.load() && GetTickCount64()-cubePlaced.load()<=PlacedMs ? "reflection cube" : "mirrors");
    return (view==View::Car && (flat&FlatCar)) || (view==View::Cinematic && (flat&FlatCinematic));
}

// The game is paused: the main camera stands still and the reflection camera, which was running, has stopped. Without
// a reflection camera (reflections off) a pause can't be told from a still car, so it stays 3D.
bool Paused() noexcept {
    const auto now=GetTickCount64(),moved=mainMoved.load(std::memory_order_relaxed),reflection=reflectionSeen.load(std::memory_order_relaxed);
    return moved && now-moved>=FrozenMs && reflection && now-reflection>=ReflectionStoppedMs;
}

bool GuardedCopy(void* target,const void* source,size_t size) noexcept {
    __try { memcpy(target,source,size); return true; } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void RecordPrevious(uintptr_t handler,int type,const float* payload,int eye) noexcept {
    if(!prevOn) return;
    try {
        std::lock_guard lock(prevMutex);
        if(!prevFile) {
            if(prevLines) return;
            char folder[1024]{};
            const DWORD length=GetEnvironmentVariableA("F12020VR_LOG_DIR",folder,sizeof(folder));
            if(!length || length>=sizeof(folder)) { prevLines=1; return; }
            const std::string path=std::string(folder,length)+"\\prev-camera.csv";
            if(fopen_s(&prevFile,path.c_str(),"w") || !prevFile) { prevLines=1; return; }
            fputs("ms,type,eye,wx,wy,wz,holder,current[84],previous[84]\n",prevFile);
        }
        if(prevLines>=6000) return;
        ++prevLines;
        uintptr_t reference{},holder{};
        float current[0x150/4]{},previous[0x150/4]{};
        const bool read=GuardedCopy(&reference,reinterpret_cast<const void*>(handler+0x10),sizeof(reference)) && reference &&
                        GuardedCopy(&holder,reinterpret_cast<const void*>(reference+8),sizeof(holder)) && holder &&
                        GuardedCopy(current,reinterpret_cast<const void*>(holder+0x10),sizeof(current)) &&
                        GuardedCopy(previous,reinterpret_cast<const void*>(holder+0x160),sizeof(previous));
        const float* w=type==SetCamera ? payload+profile->cameraWorld : type==SetWorld ? payload : nullptr;
        fprintf(prevFile,"%llu,%d,%d,%.4f,%.4f,%.4f,%u",static_cast<unsigned long long>(GetTickCount64()),type,eye,w ? w[12] : 0.f,w ? w[13] : 0.f,w ? w[14] : 0.f,unsigned(read));
        for(const float value : current) fprintf(prevFile,",%.5g",double(value));
        for(const float value : previous) fprintf(prevFile,",%.5g",double(value));
        fputc('\n',prevFile);
        if(prevLines%500==0) fflush(prevFile);
    } catch(...) { }
}

uintptr_t Holder(uintptr_t handler) noexcept {
    uintptr_t reference{},holder{};
    return GuardedCopy(&reference,reinterpret_cast<const void*>(handler+0x10),sizeof(reference)) && reference &&
           GuardedCopy(&holder,reinterpret_cast<const void*>(reference+8),sizeof(holder)) ? holder : 0;
}

// The main view's first command of a frame: the holder's previous camera is now the last frame's, that frame's eye's.
void OwnFrameStart(uintptr_t handler) noexcept {
    try {
        std::lock_guard lock(ownMutex);
        const auto holder=Holder(handler);
        if(!holder) { ownUnreadable.fetch_add(1,std::memory_order_relaxed); ownLastEye=-1; ownWritten=false; return; }
        if(holder!=ownHolder) { ownCameras[0].valid=ownCameras[1].valid=false; ownHolder=holder; }
        else if(ownLastEye==0 || ownLastEye==1) {
            auto& kept=ownCameras[ownLastEye];
            kept.valid=GuardedCopy(kept.bytes,reinterpret_cast<const void*>(holder+0x160),CameraBytes);
            if(kept.valid) ownKept.fetch_add(1,std::memory_order_relaxed);
        }
        ownLastEye=-1; ownWritten=false;
    } catch(...) { }
}

// This frame renders an eye: once a frame, that eye's own last camera becomes the holder's previous camera. A frame with
// no eye (the game's camera) leaves the previous camera as the game set it, and keeps no camera for an eye.
void OwnEye(uintptr_t handler,unsigned eye) noexcept {
    try {
        std::lock_guard lock(ownMutex);
        if(ownWritten || eye>1) return;
        ownWritten=true; ownLastEye=int(eye);
        const auto holder=Holder(handler);
        if(!holder || holder!=ownHolder || !ownCameras[eye].valid) return;
        if(GuardedCopy(reinterpret_cast<void*>(holder+0x160),ownCameras[eye].bytes,CameraBytes)) ownSet.fetch_add(1,std::memory_order_relaxed);
        else ownUnreadable.fetch_add(1,std::memory_order_relaxed);
        if(parityOn && eye==1) {
            auto* parity=reinterpret_cast<volatile uint32_t*>(imageBase+ParityRva);
            auto* other=reinterpret_cast<volatile uint32_t*>(imageBase+ParityOtherRva);
            const uint32_t now=*parity&1u;
            *parity=1u-now; *other=now;
            parityHeld.fetch_add(1,std::memory_order_relaxed);
        }
    } catch(...) { }
}

uintptr_t Holder(uintptr_t handler) noexcept;
void TaaFill(uintptr_t pass) noexcept {
    if(!fillOn) return;
    try {
        std::lock_guard lock(fillMutex);
        if(!fillFile) {
            if(fillLines) return;
            char folder[1024]{};
            const DWORD length=GetEnvironmentVariableA("F12020VR_LOG_DIR",folder,sizeof(folder));
            if(!length || length>=sizeof(folder)) { fillLines=1; return; }
            const std::string path=std::string(folder,length)+"\\taa-fill.csv";
            if(fopen_s(&fillFile,path.c_str(),"w") || !fillFile) { fillLines=1; return; }
            fputs("ms,used_eye,pass,a,b,holder,ax,ay,az,bx,by,bz,curx,cury,curz,prevx,prevy,prevz,paused_last\n",fillFile);
            QueryPerformanceFrequency(&fillFrequency); QueryPerformanceCounter(&fillStart);
        }
        if(fillLines>=20000) return;
        ++fillLines;
        LARGE_INTEGER now{}; QueryPerformanceCounter(&now);
        uintptr_t a{},b{};
        float at[3]{},bt[3]{},cur[3]{},prev[3]{},paused{-1.f};
        // The pass's smoothed "paused" (+168h): what the last call put in the constants' paused (+ACh), unless a cut reset it.
        GuardedCopy(&paused,reinterpret_cast<const void*>(pass+0x168),sizeof(paused));
        GuardedCopy(&a,reinterpret_cast<const void*>(pass+0x140),sizeof(a)); GuardedCopy(&b,reinterpret_cast<const void*>(pass+0x148),sizeof(b));
        if(a) GuardedCopy(at,reinterpret_cast<const void*>(a+0x120),sizeof(at));
        if(b) GuardedCopy(bt,reinterpret_cast<const void*>(b+0x120),sizeof(bt));
        const auto handler=mainHandler.load(std::memory_order_acquire);
        const auto holder=handler ? Holder(handler) : 0;
        if(holder) { GuardedCopy(cur,reinterpret_cast<const void*>(holder+0x10+0x120),sizeof(cur)); GuardedCopy(prev,reinterpret_cast<const void*>(holder+0x160+0x120),sizeof(prev)); }
        fprintf(fillFile,"%.3f,%u,%llx,%llx,%llx,%llx,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\n",
                1000.0*double(now.QuadPart-fillStart.QuadPart)/double(fillFrequency.QuadPart),usedEye.load(std::memory_order_relaxed),
                static_cast<unsigned long long>(pass),static_cast<unsigned long long>(a),static_cast<unsigned long long>(b),static_cast<unsigned long long>(holder),
                at[0],at[1],at[2],bt[0],bt[1],bt[2],cur[0],cur[1],cur[2],prev[0],prev[1],prev[2],double(paused));
        if(fillLines%500==0) fflush(fillFile);
    } catch(...) { }
}

bool DrivingView() noexcept {
    const float farPlane=mainFar.load(std::memory_order_relaxed),width=mainWidth.load(std::memory_order_relaxed);
    const float x=mainX.load(std::memory_order_relaxed),y=mainY.load(std::memory_order_relaxed),z=mainZ.load(std::memory_order_relaxed);
    // width = 2 tan(fov / 2): 0.3 is 17 degrees, 4 is 127 degrees.
    return farPlane>=5000.f && width>=.3f && width<=4.f && std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && x*x+y*y+z*z>=1.f &&
           mainMoved.load(std::memory_order_relaxed) && !Paused() && !FlatView();
}

// Any other camera's lens: the car's reflection camera marks the game running (see Paused). Its place, and the
// mirrors', tell the main view's class (Classify).
void OtherCamera(uintptr_t handler,int type,const float* payload) noexcept {
    if(type==SetCamera || type==SetProjection) {
        const float* p=type==SetCamera ? payload+profile->cameraParameters : payload;
        if(std::fabs(p[eyecamera::Width]-2.f)<.01f && std::fabs(p[eyecamera::Height]-2.f)<.01f && p[0x30/4]<=1000.f && p[0x2c/4]<.01f) {
            reflectionSeen.store(GetTickCount64(),std::memory_order_relaxed);
            cubeHandler.store(handler,std::memory_order_relaxed);
        } else if(std::fabs(p[0x2c/4]-.05f)<.005f && p[0x30/4]>=5000.f && p[eyecamera::Width]>.3f && p[eyecamera::Width]<2.f) {
            mirrorHandler.store(handler,std::memory_order_relaxed);
            mirrorLens.store(p[eyecamera::Width],std::memory_order_relaxed);
            float expected=0.f;
            mirrorReferenceLens.compare_exchange_strong(expected,p[eyecamera::Width]);
        }
    }
    if(type==SetCamera || type==SetWorld) {
        const float* w=type==SetCamera ? payload+profile->cameraWorld : payload;
        if(!std::isfinite(w[12]) || !std::isfinite(w[13]) || !std::isfinite(w[14])) return;
        if(handler==cubeHandler.load(std::memory_order_relaxed)) {
            cubeX.store(w[12],std::memory_order_relaxed); cubeY.store(w[13],std::memory_order_relaxed); cubeZ.store(w[14],std::memory_order_relaxed);
            cubePlaced.store(GetTickCount64(),std::memory_order_relaxed);
        } else if(handler==mirrorHandler.load(std::memory_order_relaxed)) {
            mirrorX.store(w[12],std::memory_order_relaxed); mirrorY.store(w[13],std::memory_order_relaxed); mirrorZ.store(w[14],std::memory_order_relaxed);
            mirrorPlaced.store(GetTickCount64(),std::memory_order_relaxed);
            // The reference mirror's whole matrix: the lens this world goes with is the last one its handler set.
            if(std::fabs(mirrorLens.load(std::memory_order_relaxed)-mirrorReferenceLens.load(std::memory_order_relaxed))<1e-4f) {
                std::lock_guard lock(mirrorWorldMutex);
                std::memcpy(mirrorWorld.data(),w,sizeof(float)*16);
                mirrorWorldPlaced.store(GetTickCount64(),std::memory_order_relaxed);
            }
        }
    }
}

// A world command of the main view: records when the camera last moved, and (diagnostics) each still period of at
// least FrozenMs with its length, to check that driving never freezes the camera that long.
// Research: one camera-shake.csv line, the main camera (the game's own matrix, before an eye is applied) in the
// reference mirror's frame: time, position (m, mirror axes), the main camera's three axes in mirror axes, and the
// mirror's own world position (from its speed: how far its matrix, set for another frame, is off the main one's).
void RecordShake(const float* world) noexcept {
    if(!shakeOn) return;
    try {
        if(GetTickCount64()-mirrorWorldPlaced.load(std::memory_order_relaxed)>100) return;
        std::array<float,16> mirror{};
        { std::lock_guard lock(mirrorWorldMutex); mirror=mirrorWorld; }
        std::lock_guard lock(shakeMutex);
        if(!shakeFile) {
            if(shakeLines) return;
            char folder[1024]{};
            const DWORD length=GetEnvironmentVariableA("F12020VR_LOG_DIR",folder,sizeof(folder));
            if(!length || length>=sizeof(folder)) { shakeLines=1; return; }
            const std::string path=std::string(folder,length)+"\\camera-shake.csv";
            if(fopen_s(&shakeFile,path.c_str(),"w") || !shakeFile) { shakeLines=1; return; }
            fputs("ms,x,y,z,xx,xy,xz,yx,yy,yz,zx,zy,zz,mx,my,mz\n",shakeFile);
            QueryPerformanceFrequency(&shakeFrequency); QueryPerformanceCounter(&shakeStart);
        }
        if(shakeLines>=200000) return;
        ++shakeLines;
        LARGE_INTEGER now{}; QueryPerformanceCounter(&now);
        const double ms=1000.0*double(now.QuadPart-shakeStart.QuadPart)/double(shakeFrequency.QuadPart);
        const float d[3]={world[12]-mirror[12],world[13]-mirror[13],world[14]-mirror[14]};
        float r[9]{};
        for(int i=0;i<3;++i) for(int j=0;j<3;++j) r[i*3+j]=world[i*4]*mirror[j*4]+world[i*4+1]*mirror[j*4+1]+world[i*4+2]*mirror[j*4+2];
        fprintf(shakeFile,"%.2f,%.4f,%.4f,%.4f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.3f,%.3f,%.3f\n",ms,
                d[0]*mirror[0]+d[1]*mirror[1]+d[2]*mirror[2],d[0]*mirror[4]+d[1]*mirror[5]+d[2]*mirror[6],d[0]*mirror[8]+d[1]*mirror[9]+d[2]*mirror[10],
                r[0],r[1],r[2],r[3],r[4],r[5],r[6],r[7],r[8],mirror[12],mirror[13],mirror[14]);
        if(shakeLines%2000==0) fflush(shakeFile);
    } catch(...) { }
}

void MainWorld(const float* world) noexcept {
    RecordShake(world);
    const auto now=GetTickCount64();
    bool changed{};
    {
        std::lock_guard lock(mainWorldMutex);
        if(frameWorld.exchange(false,std::memory_order_acq_rel)) {
            const float dx=world[12]-framePosition[0],dy=world[13]-framePosition[1],dz=world[14]-framePosition[2];
            const float moved=std::sqrt(dx*dx+dy*dy+dz*dz);
            std::memcpy(framePosition,world+12,sizeof(framePosition));
            const auto told=eyestep::Frame(frameKind.load(std::memory_order_acquire));
            const auto shown=frameKinds.Next(moved);
            if(shown==eyestep::Frame::Whole) { ++wholeSeen; wholeMoved+=moved; }
            else if(shown==eyestep::Frame::Held) { ++heldSeen; heldMoved+=moved; }
            if(shown!=eyestep::Frame::Unknown && told!=eyestep::Frame::Unknown && shown!=told) ++stepsDiffered;
            const auto kind=frameSteps.Seen(shown);
            frameKind.store(int(kind),std::memory_order_release);
            ++(kind==eyestep::Frame::Whole ? wholeFrames : kind==eyestep::Frame::Held ? heldFrames : unknownFrames);
        }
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
        // Research (camera classes): once a second, every camera's place relative to the main view and its activity, to
        // tell the cockpit from the other car cameras and the cinematic ones (benchmark camera_mode cycle).
        static ULONGLONG nextPlaces{};
        static unsigned placeLines{};
        const auto now=GetTickCount64();
        if(now>=nextPlaces && placeLines<240) {
            nextPlaces=now+1000; ++placeLines;
            const SurveyEntry* main{};
            for(unsigned i=0;i<surveyUsed;++i) if(survey[i].handler==mainHandler.load()) main=&survey[i];
            if(main) {
                char text[1024]{}; int length=snprintf(text,sizeof(text),"XR camera places main=(%.2f,%.2f,%.2f) w=%.3f near=%.3f far=%.0f driving=%u",
                                                     main->x,main->y,main->z,main->width,main->nearPlane,main->farPlane,unsigned(DrivingView()));
                for(unsigned i=0;i<surveyUsed && length>0 && length<int(sizeof(text))-96;++i) {
                    const auto& other=survey[i];
                    if(&other==main) continue;
                    const float dx=other.x-main->x,dy=other.y-main->y,dz=other.z-main->z;
                    length+=snprintf(text+length,sizeof(text)-length," | %llx d=%.2f w=%.2f near=%.3f far=%.0f n=%u",static_cast<unsigned long long>(other.handler&0xfff),
                                   std::sqrt(dx*dx+dy*dy+dz*dz),other.width,other.nearPlane,other.farPlane,other.commands);
                }
                logger("%s",text);
            }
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

extern "C" void f12020vrTaaFill(uintptr_t pass,uintptr_t,uintptr_t,uintptr_t) noexcept { f12020vr::cockpit::TaaFill(pass); }

extern "C" void f12020vrCameraCommand(uintptr_t handler,const int* command,float* payload,uintptr_t returnAddress) noexcept {
    using namespace f12020vr::cockpit;
    try {
        if(observer) observer(handler,command,payload,returnAddress);
        if(!command || !payload || !profile) return;
        const int type=*command;
        if(type!=SetWorld && type!=SetProjection && type!=SetCamera) return;
        Survey(handler,type,payload);
        if(!MainView(handler,type,payload)) { OtherCamera(handler,type,payload); return; }
        // The frame's first command: the step the game's tick gave this frame (eye_step.h).
        if(frameStart.exchange(false,std::memory_order_acq_rel)) {
            std::lock_guard lock(mainWorldMutex);
            frameKind.store(int(frameSteps.Begin(stepQuery ? stepQuery() : 0u)),std::memory_order_release);
        }
        if(ownOn && ownFrame.exchange(false,std::memory_order_acq_rel)) OwnFrameStart(handler);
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
        // A frame of the wrong step for this eye keeps the game's camera: the Present thread drops the pair, and the next
        // frame, of the other kind, starts a new one.
        if(f12020vr::eyestep::Mismatch(f12020vr::eyestep::Frame(frameKind.load(std::memory_order_acquire)),eye.eye)) {
            if(!frameMismatch.exchange(true,std::memory_order_acq_rel)) mismatches.fetch_add(1,std::memory_order_relaxed);
            return;
        }
        // The game's own camera for this eye, before the pose goes in (frame generation): the world and the depth planes
        // from whichever of this eye's commands carry them (the near plane changes from frame to frame).
        {
            std::lock_guard lock(cameraMutex);
            auto* slot=&cameras[eye.id%cameras.size()];
            if(slot->id!=eye.id) { *slot={}; slot->id=eye.id; }
            if(type==SetCamera || type==SetWorld) {
                std::memcpy(slot->world,type==SetCamera ? payload+profile->cameraWorld : payload,sizeof(slot->world)); slot->haveWorld=true;
            }
            if(type==SetCamera || type==SetProjection) {
                const float* p=type==SetCamera ? payload+profile->cameraParameters : payload;
                slot->nearPlane=p[0x2c/4]; slot->farPlane=p[0x30/4];
            }
        }
        bool applied=true;
        if(type==SetCamera) applied=f12020vr::eyecamera::ApplyFov(payload+profile->cameraParameters,eye.fov) &&
                                    f12020vr::eyecamera::ApplyPose(payload+profile->cameraWorld,eye.pose);
        else if(type==SetProjection) applied=f12020vr::eyecamera::ApplyFov(payload,eye.fov);
        else applied=f12020vr::eyecamera::ApplyPose(payload,eye.pose);
        // Before the probe, so prev-camera.csv shows the previous camera this frame's eye was given.
        if(applied && ownOn) OwnEye(handler,eye.eye);
        RecordPrevious(handler,type,payload,applied ? int(eye.eye) : -1);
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
        shakeOn=GetEnvironmentVariableW(L"F12020VR_RESEARCH_CAMERA_SHAKE",research,8)==1 && research[0]==L'1';
        prevOn=GetEnvironmentVariableW(L"F12020VR_RESEARCH_PREV_CAMERA",research,8)==1 && research[0]==L'1';
        wchar_t taaEyes[16]{};
        ownOn=GetEnvironmentVariableW(L"F12020VR_RESEARCH_TAA_EYES",taaEyes,16)==3 && !std::wcscmp(taaEyes,L"own");
        if(ownOn && log) log("XR research TAA eyes own: each eye's frame gets its own previous camera");
        fillOn=executable==Executable::Dx12 && GetEnvironmentVariableW(L"F12020VR_RESEARCH_TAA_FILL",research,8)==1 && research[0]==L'1';
        // As taahistory::ParityHeld (last_frame.cpp, not in the DX11 builds).
        parityOn=ownOn && executable==Executable::Dx12 && GetEnvironmentVariableW(L"F12020VR_RESEARCH_TAA_PARITY",research,8)==4 && !std::wcscmp(research,L"hold");
        // Graphics > 3D (F12020VR_FLAT_VIEWS="car,cinematic", DIRT3VR's list): the parts the player keeps on the flat screen.
        char flat[64]{};
        const DWORD flatLength=GetEnvironmentVariableA("F12020VR_FLAT_VIEWS",flat,sizeof(flat));
        unsigned groups{};
        bool flatValid=flatLength<sizeof(flat);
        for(std::string_view text(flat,flatValid ? flatLength : 0);flatValid && !text.empty();) {
            const auto comma=text.find(',');
            const auto word=text.substr(0,comma);
            if(word=="car") groups|=FlatCar; else if(word=="cinematic") groups|=FlatCinematic; else flatValid=false;
            if(comma==std::string_view::npos) break;
            text.remove_prefix(comma+1);
        }
        flatViews.store(flatValid ? groups : 0u);
        if(log) log("XR flat views car=%u cinematic=%u%s",unsigned((groups&FlatCar)!=0),unsigned((groups&FlatCinematic)!=0),flatValid ? "" : " (setting refused)");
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
        if(parityOn) {
            parityOn=!std::memcmp(reinterpret_cast<const void*>(imageBase+ParityFlipRva),ParityFlipBytes,sizeof(ParityFlipBytes));
            if(log) log("XR research TAA parity hold: right-eye frames keep the left frame's parity, bytes=%u",unsigned(parityOn));
        }
        if(installed && fillOn) {
            auto* fill=reinterpret_cast<uint8_t*>(imageBase+TaaFillRva);
            const bool match=!std::memcmp(fill,TaaFillBytes,sizeof(TaaFillBytes));
            const auto made=match ? MH_CreateHook(fill,reinterpret_cast<void*>(&f12020vrTaaFillThunk),&f12020vrRealTaaFill) : MH_UNKNOWN;
            const auto on=made==MH_OK ? MH_EnableHook(fill) : made;
            if(log) log("XR research TAA fill probe at 0x%llx bytes=%u create=%d enable=%d",static_cast<unsigned long long>(TaaFillRva),unsigned(match),made,on);
        }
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

bool CameraFor(uint64_t id,FrameCamera& camera) noexcept {
    try {
        std::lock_guard lock(cameraMutex);
        const auto& slot=cameras[id%cameras.size()];
        if(!id || slot.id!=id || !slot.haveWorld || !(slot.nearPlane>0.f) || !(slot.farPlane>slot.nearPlane)) return false;
        camera=slot; return true;
    } catch(...) { return false; }
}

bool TakeUsed(uint64_t& id,unsigned& eye) noexcept {
    // Once per Present: the main view's next commands belong to the next frame.
    frameStart.store(true,std::memory_order_release); frameWorld.store(true,std::memory_order_release); ownFrame.store(true,std::memory_order_release);
    const bool mismatch=frameMismatch.exchange(false,std::memory_order_acq_rel);
    if(!used.exchange(false,std::memory_order_acq_rel) || mismatch) return false;
    id=usedId.load(std::memory_order_relaxed); eye=usedEye.load(std::memory_order_relaxed);
    return true;
}

void SetStepQuery(unsigned (*recent)() noexcept) noexcept { stepQuery=recent; }

StepFrames TakeStepFrames() noexcept {
    StepFrames frames;
    try {
        std::lock_guard lock(mainWorldMutex);
        frames={wholeFrames,heldFrames,unknownFrames,mismatches.exchange(0,std::memory_order_relaxed),wholeSeen,heldSeen,stepsDiffered,
                wholeSeen ? float(wholeMoved/wholeSeen) : 0.f,heldSeen ? float(heldMoved/heldSeen) : 0.f};
        wholeFrames=heldFrames=unknownFrames=wholeSeen=heldSeen=stepsDiffered=0; wholeMoved=heldMoved=0;
    } catch(...) { }
    return frames;
}

bool TakeSeen() noexcept { return seen.exchange(false,std::memory_order_acq_rel); }

void SetVideoQuery(bool (*playing)() noexcept) noexcept { videoPlaying=playing; }

void SetSceneAspect(float aspect) noexcept { if(std::isfinite(aspect) && aspect>0.f) sceneAspect.store(aspect); }

OwnPreviousCounts TakeOwnPrevious() noexcept {
    return {ownSet.exchange(0,std::memory_order_relaxed),ownKept.exchange(0,std::memory_order_relaxed),ownUnreadable.exchange(0,std::memory_order_relaxed),
            parityHeld.exchange(0,std::memory_order_relaxed)};
}
}
