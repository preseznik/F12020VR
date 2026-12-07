// Controller rumble (ProJict 782d9df5); what it does and why is in rumble.h, the game's side in
// docs/research/controller-rumble.md. Ported from DIRT3VR 6aaa92b src/rumble.cpp.
//
// Hooks. XInputGetState, XInputSetState and sendto are the game exe's own import slots (pe_imports.h), so other
// modules' calls (overlays, SimHub plugins) pass untouched; the XInputGetState slot chains over the seat menu's inline
// hook of the same export (vr_menu_input.cpp). Windows.Gaming.Input's vibration is the wrapper's slot 4
// (CM.Windows.Gaming.Input.dll RVA 0x12d0), pinned to the wrapper's SHA-256 and its entry bytes; the game calls it
// through a pointer into another module, so a plain detour is safe there (unlike F1 2020's own functions).
//
// Keeping the motors current. Should F1 2020 vibrate a pad only on changes (or not in the pause menu), a motor would
// keep whatever was sent last, engine rumble included. So each game read of a pad also checks that pad: when the game
// hasn't sent for 100 ms and the mix of its last rumble and the engine and braking rumble now differs from what the
// motors have, F12020VR sends that mix itself, the way the game sent last (Windows.Gaming.Input or XInput). A pad the
// game never vibrates (its vibration option off, say) counts as the game sending nothing, so a pad driven with still
// gets engine and braking rumble. The 10 s log line counts those sends, which shows the game's own cadence. One
// controller is the usual case: an index is taken as the same pad in XInput and Windows.Gaming.Input.
//
// The log (native-<pid>.log, when the session writes one): the configuration and each hook, the first vibration of
// each controller with its result, the first telemetry packet and the first full picture of the player's car (speed,
// revs, engine range, wheel speeds), every 10 s while telemetry flows its peaks and the engine and braking rumble they
// make (whether or not a controller is in use), and for each 10 s in which a controller vibrated, got engine or braking
// rumble or failed: sends, how many vibrated, each motor's peak and average while on as the game sent them (0-100%,
// before the strength; left is the heavy motor), the engine and braking peaks, locks, failures, F12020VR's own sends
// and whether it is in use.
#include <winsock2.h>
#include "rumble.h"
#include "pe_imports.h"
#include "vr_menu_input.h"
#include <MinHook.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>

namespace f12020vr::rumble {
namespace {
using GetStateFn=DWORD (WINAPI*)(DWORD,XINPUT_STATE*);
using SetStateFn=DWORD (WINAPI*)(DWORD,XINPUT_VIBRATION*);
using SendToFn=int (WINAPI*)(SOCKET,const char*,int,int,const sockaddr*,int);
using VibrateFn=int (*)(int,const double*);
GetStateFn stockGetState{};
SetStateFn stockSetState{};
SendToFn stockSendTo{};
VibrateFn stockVibrate{};
void (*logLine)(const char*,...){};

// CM.Windows.Gaming.Input.dll's vibration (docs/research/controllers.md, slot 4): int(int index, const double[4]).
constexpr uintptr_t WgiVibrateRva=0x12d0;
constexpr uint8_t WgiVibrateBytes[]={0x48,0x8b,0xc4,0x57,0x48,0x83,0xec,0x70,0x48,0xc7,0x40,0xa8,0xfe,0xff,0xff,0xff};

double strength=1.0;      // the game's rumble, g
Telemetry telemetry;      // engine and braking; port 0 without them

// Controllers in use: the game's own rumble reached it, or its input moved lately.
std::atomic<bool> gameRumbled[XUSER_MAX_COUNT];
std::atomic<ULONGLONG> lastInput[XUSER_MAX_COUNT];

// The player's car from the latest telemetry, written on the game's network thread.
SRWLOCK telemetryLock=SRWLOCK_INIT;
Car car;
float carTime;
ULONGLONG received,timeMoved;
std::atomic<unsigned> packets;
// Telemetry peaks over 10 s (for the log, whether or not a controller is in use).
struct TelemetryWindow { ULONGLONG start{}; unsigned used{},locks{}; double speed{},rpm{},throttle{},brake{},engine{},braking{}; };
TelemetryWindow telemetryWindow;
constexpr ULONGLONG WindowLength=10000;

uint16_t Port(const sockaddr_in& address) { return static_cast<uint16_t>((address.sin_port>>8)|(address.sin_port<<8)); }

int WINAPI ObservedSendTo(SOCKET socket,const char* buffer,int length,int flags,const sockaddr* to,int toLength) {
    if(to && toLength>=int(sizeof(sockaddr_in)) && to->sa_family==AF_INET && buffer && length>0 &&
       Port(*reinterpret_cast<const sockaddr_in*>(to))==telemetry.port) {
        const ULONGLONG now=GetTickCount64();
        const auto* data=reinterpret_cast<const uint8_t*>(buffer);
        bool full{},report{};
        Car seen;
        TelemetryWindow done;
        AcquireSRWLockExclusive(&telemetryLock);
        const bool complete=car.telemetry && car.status && car.motion;
        float time{};
        const Packet kind=Parse(data,size_t(length),car,time);
        if(kind==Packet::Used) {
            if(time!=carTime) timeMoved=now;
            carTime=time; received=now;
            full=!complete && car.telemetry && car.status && car.motion;
            seen=car;
            TelemetryWindow& w=telemetryWindow;
            if(!w.start) w.start=now;
            ++w.used;
            if(data[5]==udp::TelemetryId) {
                const Extra extra=Effects(car,telemetry.engine,telemetry.brake,now);
                w.speed=std::max(w.speed,car.speed); w.rpm=std::max(w.rpm,car.rpm);
                w.throttle=std::max(w.throttle,car.throttle); w.brake=std::max(w.brake,car.brake);
                w.engine=std::max(w.engine,extra.engine); w.braking=std::max(w.braking,extra.brake);
                if(extra.locked) ++w.locks;
            }
            if(now-w.start>=WindowLength) { done=w; report=true; w={}; w.start=now; }
        }
        ReleaseSRWLockExclusive(&telemetryLock);
        if(kind!=Packet::Other && ++packets==1 && logLine)
            logLine("Rumble telemetry: first packet on port %u (%s), %d bytes, format %u, packet id %u, player car %u",
                    unsigned(telemetry.port),telemetry.session ? "the session's, kept on this PC" : "the player's own, passed on",
                    length,unsigned(ReadAt<uint16_t>(data,0)),length>5 ? unsigned(data[5]) : 0u,length>22 ? unsigned(data[22]) : 0u);
        if(full && logLine)
            logLine("Rumble telemetry: the player's car: speed=%.1f m/s rpm=%.0f idle=%.0f max=%.0f throttle=%.2f brake=%.2f, wheel speeds RL=%.1f RR=%.1f FL=%.1f FR=%.1f",
                    seen.speed,seen.rpm,seen.idle,seen.max,seen.throttle,seen.brake,seen.wheels[0],seen.wheels[1],seen.wheels[2],seen.wheels[3]);
        if(report && logLine)
            logLine("Rumble telemetry, last %.0f s: %u packets for the player's car, peaks speed=%.1f m/s rpm=%.0f (idle %.0f, max %.0f) throttle=%.2f brake=%.2f, "
                    "engine rumble %.0f%%, braking rumble %.0f%% (%u locked), wheel speeds now RL=%.1f RR=%.1f FL=%.1f FR=%.1f",
                    (now-done.start)/1000.0,done.used,done.speed,done.rpm,seen.idle,seen.max,done.throttle,done.brake,done.engine*100.0,done.braking*100.0,done.locks,
                    seen.wheels[0],seen.wheels[1],seen.wheels[2],seen.wheels[3]);
        if(kind==Packet::Other) {
            static std::atomic<bool> told;
            if(!told.exchange(true) && logLine)
                logLine("Rumble telemetry: a %d-byte packet on port %u is not F1 2020's format 2020; engine and braking rumble need format 2020",length,unsigned(telemetry.port));
        }
        if(telemetry.session && kind!=Packet::Other) return length;
    }
    return stockSendTo(socket,buffer,length,flags,to,toLength);
}

Extra ExtraNow(ULONGLONG now) {
    if(!telemetry.port || (telemetry.engine<=0.0 && telemetry.brake<=0.0)) return {};
    Car known;
    ULONGLONG at,moved;
    AcquireSRWLockShared(&telemetryLock);
    known=car; at=received; moved=timeMoved;
    ReleaseSRWLockShared(&telemetryLock);
    if(!Fresh(now,at,moved)) return {};
    return Effects(known,telemetry.engine,telemetry.brake,now);
}

bool InUseNow(DWORD user,ULONGLONG now) {
    return user<XUSER_MAX_COUNT && InUse(gameRumbled[user].load(),lastInput[user].load(),now);
}

// Per controller, under motorLock: what the game sent last (strength applied; left, right, left trigger, right
// trigger, 0-1), what the motors have, which way the game sends, and the 10 s log window.
enum class Channel : uint8_t { None, XInput, GamingInput };
struct Motor { double game[4]{},sent[4]{}; ULONGLONG gameSent{},checked{}; Channel channel{}; bool seenXInput{},seenGamingInput{}; };
struct Window { unsigned sends{},on{},failed{},locks{},kept{}; long lastError{}; double peak[4]{},sum[4]{},engine{},brake{}; };
SRWLOCK motorLock=SRWLOCK_INIT;
Motor motors[XUSER_MAX_COUNT];
Window windows[XUSER_MAX_COUNT];
ULONGLONG windowStart;
constexpr ULONGLONG KeepAfter=100,KeepEvery=20;

WORD Word(double value) { return WORD(std::clamp(std::lround(std::clamp(value,0.0,1.0)*65535.0),0L,65535L)); }

// The game's last rumble with the engine and braking rumble mixed in: heavy on the left motor, light on the right.
void Mix(const Motor& motor,const Extra& extra,double (&out)[4]) {
    out[0]=MixedUnit(motor.game[0],extra.heavy); out[1]=MixedUnit(motor.game[1],extra.light);
    out[2]=motor.game[2]; out[3]=motor.game[3];
}

// Caller holds motorLock. game: the game's own values (before the strength), 0-1.
void Count(DWORD user,const double (&game)[4],bool failed,long error) {
    Window& window=windows[user];
    ++window.sends;
    if(failed) { ++window.failed; window.lastError=error; }
    if(game[0]>0.0 || game[1]>0.0 || game[2]>0.0 || game[3]>0.0) {
        ++window.on;
        for(int i=0;i<4;++i) { window.peak[i]=std::max(window.peak[i],game[i]); window.sum[i]+=game[i]; }
    }
}

// Caller holds motorLock.
void Record(DWORD user,const Extra& extra,ULONGLONG now) {
    Window& window=windows[user];
    window.engine=std::max(window.engine,extra.engine);
    window.brake=std::max(window.brake,extra.brake);
    if(extra.locked) ++window.locks;
    if(!windowStart) windowStart=now;
    if(now-windowStart<WindowLength) return;
    for(DWORD i=0;i<XUSER_MAX_COUNT;++i) {
        const Window& w=windows[i];
        const Motor& m=motors[i];
        if(logLine && (w.on || w.engine>0.0 || w.brake>0.0 || (w.failed && w.lastError!=long(ERROR_DEVICE_NOT_CONNECTED))))
            logLine("Rumble controller %lu, last %.0f s: %u sends (%s), %u vibrating, peak left=%.0f%% right=%.0f%% triggers=%.0f%%/%.0f%%, "
                    "average while on left=%.0f%% right=%.0f%%, engine peak=%.0f%% braking peak=%.0f%% (%u locked), telemetry packets=%u, failed=%u (last %ld), "
                    "kept up by F12020VR=%u, strength=%.0f%%, %s",
                    i,(now-windowStart)/1000.0,w.sends,m.channel==Channel::GamingInput ? "Windows.Gaming.Input" : m.channel==Channel::XInput ? "XInput" : "none",
                    w.on,w.peak[0]*100.0,w.peak[1]*100.0,w.peak[2]*100.0,w.peak[3]*100.0,
                    w.on ? w.sum[0]/w.on*100.0 : 0.0,w.on ? w.sum[1]/w.on*100.0 : 0.0,w.engine*100.0,w.brake*100.0,w.locks,
                    packets.load(),w.failed,w.lastError,w.kept,strength*100.0,
                    gameRumbled[i] ? "in use (the game rumbles it)" : InUseNow(i,now) ? "in use (input)" : "not in use");
        windows[i]={};
    }
    windowStart=now;
}

// The game's XInput vibration (no trigger rumble, or no Windows.Gaming.Input).
DWORD WINAPI RumbleSetState(DWORD user,XINPUT_VIBRATION* vibration) {
    if(!vibration || user>=XUSER_MAX_COUNT) return stockSetState(user,vibration);
    const ULONGLONG now=GetTickCount64();
    const WORD left=vibration->wLeftMotorSpeed,right=vibration->wRightMotorSpeed;
    if(left || right) gameRumbled[user]=true;
    const Extra extra=InUseNow(user,now) ? ExtraNow(now) : Extra{};
    AcquireSRWLockExclusive(&motorLock);
    Motor& motor=motors[user];
    motor.game[0]=Boosted(left,strength)/65535.0; motor.game[1]=Boosted(right,strength)/65535.0;
    motor.game[2]=motor.game[3]=0.0;
    double mix[4];
    Mix(motor,extra,mix);
    XINPUT_VIBRATION sent{Word(mix[0]),Word(mix[1])};
    const DWORD result=stockSetState(user,&sent);
    motor.sent[0]=sent.wLeftMotorSpeed/65535.0; motor.sent[1]=sent.wRightMotorSpeed/65535.0; motor.sent[2]=motor.sent[3]=0.0;
    motor.gameSent=motor.checked=now; motor.channel=Channel::XInput;
    if(!motor.seenXInput) {
        motor.seenXInput=true;
        if(logLine) logLine("Rumble: the game vibrates controller %lu through XInput, result=%lu%s",user,result,
                            result==ERROR_SUCCESS ? "" : result==ERROR_DEVICE_NOT_CONNECTED ? " (no controller connected there)" : "");
    }
    const double game[4]{left/65535.0,right/65535.0,0.0,0.0};
    Count(user,game,result!=ERROR_SUCCESS,long(result));
    Record(user,extra,now);
    ReleaseSRWLockExclusive(&motorLock);
    return result;
}

// The game's Windows.Gaming.Input vibration (CM.Windows.Gaming.Input.dll slot 4): 0 on success, -1 otherwise.
int RumbleVibrate(int index,const double* values) {
    if(!values || index<0 || index>=int(XUSER_MAX_COUNT)) return stockVibrate(index,values);
    const DWORD user=DWORD(index);
    const ULONGLONG now=GetTickCount64();
    double game[4];
    std::memcpy(game,values,sizeof(game));
    if(game[0]>0.0 || game[1]>0.0 || game[2]>0.0 || game[3]>0.0) gameRumbled[user]=true;
    const Extra extra=InUseNow(user,now) ? ExtraNow(now) : Extra{};
    AcquireSRWLockExclusive(&motorLock);
    Motor& motor=motors[user];
    for(int i=0;i<4;++i) motor.game[i]=BoostedUnit(game[i],strength);
    double sent[4];
    Mix(motor,extra,sent);
    const int result=stockVibrate(index,sent);
    std::memcpy(motor.sent,sent,sizeof(sent));
    motor.gameSent=motor.checked=now; motor.channel=Channel::GamingInput;
    if(!motor.seenGamingInput) {
        motor.seenGamingInput=true;
        if(logLine) logLine("Rumble: the game vibrates controller %d through Windows.Gaming.Input, result=%d",index,result);
    }
    for(double& value:game) if(!std::isfinite(value)) value=0.0;
    Count(user,game,result!=0,result);
    Record(user,extra,now);
    ReleaseSRWLockExclusive(&motorLock);
    return result;
}

// Each of the game's pad reads: input stamps the controller in use, and a motor the game left alone for a while gets
// the current mix (see the top of this file).
void ObservedInput(DWORD user,const XINPUT_GAMEPAD& pad) {
    if(user>=XUSER_MAX_COUNT) return;
    const ULONGLONG now=GetTickCount64();
    if(Moved(pad)) lastInput[user]=now;
    AcquireSRWLockExclusive(&motorLock);
    Motor& motor=motors[user];
    if((motor.channel==Channel::None || now-motor.gameSent>=KeepAfter) && now-motor.checked>=KeepEvery) {
        motor.checked=now;
        const Extra extra=InUseNow(user,now) ? ExtraNow(now) : Extra{};
        double mix[4];
        Mix(motor,extra,mix);
        if(std::memcmp(mix,motor.sent,sizeof(mix))) {
            bool sent{};
            if(motor.channel==Channel::GamingInput && stockVibrate) {
                sent=stockVibrate(int(user),mix)==0;
            } else if(stockSetState) {
                XINPUT_VIBRATION vibration{Word(mix[0]),Word(mix[1])};
                sent=stockSetState(user,&vibration)==ERROR_SUCCESS;
                mix[0]=vibration.wLeftMotorSpeed/65535.0; mix[1]=vibration.wRightMotorSpeed/65535.0;
            }
            if(sent) std::memcpy(motor.sent,mix,sizeof(mix));
            ++windows[user].kept;
        }
        Record(user,extra,now);
    }
    ReleaseSRWLockExclusive(&motorLock);
}

// The game's XInputGetState: unchanged, observed.
DWORD WINAPI ObservedGetState(DWORD user,XINPUT_STATE* state) {
    const DWORD result=stockGetState(user,state);
    if(result==ERROR_SUCCESS && state) ObservedInput(user,state->Gamepad);
    return result;
}

bool HookGameImport(const char* dll,WORD ordinal,void* replacement,void** original) {
    auto* image=reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
    return peimports::SwapImportSlot(peimports::FindImportSlot(image,dll,ordinal),replacement,original);
}

// The wrapper's vibration, when the wrapper is the known build and its entry bytes match.
const char* HookGamingInput() {
    const HMODULE module=menuinput::KnownGamingInput();
    if(!module) return "no known CM.Windows.Gaming.Input.dll";
    auto* target=reinterpret_cast<uint8_t*>(module)+WgiVibrateRva;
    if(std::memcmp(target,WgiVibrateBytes,sizeof(WgiVibrateBytes))) return "its vibration's bytes differ";
    const auto initialized=MH_Initialize();
    if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) return "MinHook failed";
    if(MH_CreateHook(target,reinterpret_cast<void*>(&RumbleVibrate),reinterpret_cast<void**>(&stockVibrate))!=MH_OK) return "the hook failed";
    if(MH_EnableHook(target)!=MH_OK) { MH_RemoveHook(target); stockVibrate=nullptr; return "the hook failed"; }
    return nullptr;
}

bool Variable(const wchar_t* name,wchar_t (&value)[64]) {
    const DWORD length=GetEnvironmentVariableW(name,value,64);
    return length && length<64;
}
}

bool Requested() {
    wchar_t value[64]{};
    return Variable(L"F12020VR_RUMBLE",value) || Variable(L"F12020VR_RUMBLE_FX",value);
}

void Install(void (*log)(const char*,...)) {
    static std::once_flag once;
    std::call_once(once,[log] {
        logLine=log;
        wchar_t value[64]{};
        if(Variable(L"F12020VR_RUMBLE",value) && !ParseStrength(value,strength)) {
            strength=1.0;
            log("Rumble: F12020VR_RUMBLE is not 100-400; the game's own rumble strength is kept");
        }
        if(Variable(L"F12020VR_RUMBLE_FX",value)) {
            Telemetry requested;
            if(!ParseTelemetry(value,requested)) {
                log("Rumble: F12020VR_RUMBLE_FX is not ENGINE,BRAKE,PORT,session|own; no engine or braking rumble");
            } else if(requested.engine>0.0 || requested.brake>0.0) {
                telemetry=requested;
                const bool hooked=HookGameImport("ws2_32.dll",20,reinterpret_cast<void*>(&ObservedSendTo),reinterpret_cast<void**>(&stockSendTo));
                if(!hooked) telemetry={};
                log("Rumble: engine=%.0f%% braking=%.0f%% from the game's UDP telemetry on port %u (%s), sendto watched=%d",
                    requested.engine*100.0,requested.brake*100.0,unsigned(requested.port),
                    requested.session ? "the session's, kept on this PC" : "the player's own",int(hooked));
            }
        }
        // Input decides which controller is in use; F12020VR's own sends ride on the game's reads too.
        const bool input=HookGameImport("xinput1_4.dll",2,reinterpret_cast<void*>(&ObservedGetState),reinterpret_cast<void**>(&stockGetState));
        const bool setState=HookGameImport("xinput1_4.dll",3,reinterpret_cast<void*>(&RumbleSetState),reinterpret_cast<void**>(&stockSetState));
        const char* refused=HookGamingInput();
        log("Rumble: Windows.Gaming.Input vibration watched=%d%s%s, XInputSetState watched=%d, strength=%.0f%%, controller input watched=%d "
            "(engine and braking rumble only for a controller in use)",
            int(!refused),refused ? ": " : "",refused ? refused : "",int(setState),strength*100.0,int(input));
    });
}
}
