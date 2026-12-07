#pragma once
#include <windows.h>
#include <xinput.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>

// Controller rumble (ProJict 782d9df5), ported from DIRT3VR 6aaa92b src/rumble.h (itself GRID Autosport VR 0.2.16's):
// the strength, the engine and braking effects, the rules for fresh telemetry and a controller in use, and the
// environment variables are DIRT3VR's. The telemetry is F1 2020's own UDP format 2020, not EGO's extradata floats.
//
// The game's rumble. F1 2020 vibrates an Xbox controller through Codemasters' CM.Windows.Gaming.Input.dll (its table's
// slot 4, int vibrate(int index, const double motors[4]): left, right, left trigger, right trigger, 0-1), and through
// XInputSetState (xinput1_4 ordinal 3) without trigger rumble or when Windows.Gaming.Input is missing
// (RacingFFBEffectXInput, docs/research/controller-rumble.md). F12020VR_RUMBLE=PERCENT (100-400, the launcher's
// Controller rumble) sets a strength g = PERCENT / 100: each motor's x (0-1) becomes 1 - (1 - x)^g, weak rumble about
// g times stronger, strong rumble easing towards full. The trigger motors get it too: they are the game's rumble.
//
// Engine and braking. F12020VR_RUMBLE_FX=ENGINE,BRAKE,PORT,session|own (0-100 percent each) makes them from F1 2020's
// UDP telemetry (hardware_settings_config.xml <motion><udp>, format 2020), which the game sends through ws2_32 sendto
// (ordinal 20). session: the launcher's session file turns it on to 127.0.0.1:PORT and the packets stay on this PC;
// own: the player's telemetry already sends format 2020 to PORT, and each packet goes on unchanged.
//
// Only a controller in use gets engine and braking: one the game's own rumble reached this session, or whose buttons,
// triggers or sticks moved in the last 20 s (the game reads its pads through XInputGetState, xinput1_4 ordinal 2).
namespace f12020vr::rumble {

inline constexpr ULONGLONG PacketHold=200,TimeHold=250,InputHold=20000;

// at is a GetTickCount64 stamp; a stamp from another thread may be a little after now.
inline bool Within(ULONGLONG now,ULONGLONG at,ULONGLONG hold) { return at && (now<=at || now-at<=hold); }

// The game's rumble with strength g; zero stays zero and any rumble stays at least 1.
inline WORD Boosted(WORD speed,double strength) {
    if(!speed || strength==1.0) return speed;
    const double x=speed/65535.0;
    return WORD(std::clamp(std::lround((1.0-std::pow(1.0-x,strength))*65535.0),1L,65535L));
}
// The same for Windows.Gaming.Input's 0-1 motors; anything outside 0-1 (or not a number) is left to the game.
inline double BoostedUnit(double value,double strength) {
    if(!(value>0.0) || value>1.0 || strength==1.0) return value;
    return std::clamp(1.0-std::pow(1.0-value,strength),value,1.0);
}
// The stronger of the game's (boosted) value and the extra rumble (0-1).
inline WORD Mixed(WORD game,double extra) {
    return std::max(game,WORD(std::clamp(std::lround(std::clamp(extra,0.0,1.0)*65535.0),0L,65535L)));
}
inline double MixedUnit(double game,double extra) {
    return std::isfinite(game) ? std::max(game,std::clamp(extra,0.0,1.0)) : game;
}

inline bool Moved(const XINPUT_GAMEPAD& pad) {
    return pad.wButtons || pad.bLeftTrigger>XINPUT_GAMEPAD_TRIGGER_THRESHOLD || pad.bRightTrigger>XINPUT_GAMEPAD_TRIGGER_THRESHOLD ||
           std::abs(pad.sThumbLX)>XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE || std::abs(pad.sThumbLY)>XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE ||
           std::abs(pad.sThumbRX)>XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE || std::abs(pad.sThumbRY)>XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE;
}
inline bool InUse(bool gameRumbled,ULONGLONG lastInput,ULONGLONG now) { return gameRumbled || Within(now,lastInput,InputHold); }

// The extra rumble stops when no packet came for 0.2 s or the session time stood still for 0.25 s (menus, loading,
// pause).
inline bool Fresh(ULONGLONG now,ULONGLONG received,ULONGLONG timeMoved) { return Within(now,received,PacketHold) && Within(now,timeMoved,TimeHold); }

// F1 2020's UDP telemetry, packet format 2020 (little-endian, packed; Codemasters' published "F1 2020 UDP
// Specification"). Header (24 bytes): packetFormat u16 @0, packetId u8 @5, sessionTime f32 @14, playerCarIndex u8 @22
// (255 when spectating). The three packets used, each for the player's car:
// - Motion (id 0, 1464 bytes): wheelSpeed[4] f32 @1392 (rear left, rear right, front left, front right);
// - CarTelemetry (id 6, 1307 bytes; 58 bytes per car from 24): speed u16 km/h @0, throttle f32 @2, brake f32 @10,
//   engineRPM u16 @16;
// - CarStatus (id 7, 1344 bytes; 60 bytes per car from 24): maxRPM u16 @17, idleRPM u16 @19.
namespace udp {
inline constexpr uint16_t Format=2020;
inline constexpr size_t HeaderSize=24,Cars=22;
inline constexpr uint8_t MotionId=0,TelemetryId=6,StatusId=7;
inline constexpr size_t MotionSize=1464,TelemetrySize=1307,StatusSize=1344,TelemetryCar=58,StatusCar=60,WheelSpeeds=1392;
}

template<class T> T ReadAt(const uint8_t* data,size_t offset) { T value; std::memcpy(&value,data+offset,sizeof(T)); return value; }
inline double Finite(double value) { return std::isfinite(value) ? value : 0.0; }

// The player's car as the latest packets tell it.
struct Car {
    bool telemetry{},status{},motion{}; // each packet seen at least once
    double speed{};                     // m/s
    double throttle{},brake{};          // 0-1
    double rpm{},idle{},max{};
    double wheels[4]{};                 // m/s
};
enum class Packet { Other, Telemetry, Used };
// Packet::Other: not F1 2020 telemetry. Telemetry: format 2020, but nothing the rumble reads (another packet, or
// spectating). Used: one of the three, and car took it; time is its session time.
inline Packet Parse(const uint8_t* data,size_t length,Car& car,float& time) {
    if(!data || length<udp::HeaderSize || ReadAt<uint16_t>(data,0)!=udp::Format) return Packet::Other;
    const uint8_t id=data[5],player=data[22];
    if(player>=udp::Cars) return Packet::Telemetry;
    switch(id) {
    case udp::MotionId:
        if(length<udp::MotionSize) return Packet::Telemetry;
        for(size_t i=0;i<4;++i) car.wheels[i]=Finite(ReadAt<float>(data,udp::WheelSpeeds+i*4));
        car.motion=true;
        break;
    case udp::TelemetryId: {
        if(length<udp::TelemetrySize) return Packet::Telemetry;
        const size_t at=udp::HeaderSize+player*udp::TelemetryCar;
        car.speed=ReadAt<uint16_t>(data,at)/3.6;
        car.throttle=std::clamp(Finite(ReadAt<float>(data,at+2)),0.0,1.0);
        car.brake=std::clamp(Finite(ReadAt<float>(data,at+10)),0.0,1.0);
        car.rpm=ReadAt<uint16_t>(data,at+16);
        car.telemetry=true;
        break;
    }
    case udp::StatusId: {
        if(length<udp::StatusSize) return Packet::Telemetry;
        const size_t at=udp::HeaderSize+player*udp::StatusCar;
        car.max=ReadAt<uint16_t>(data,at+17);
        car.idle=ReadAt<uint16_t>(data,at+19);
        car.status=true;
        break;
    }
    default: return Packet::Telemetry;
    }
    time=ReadAt<float>(data,14);
    return Packet::Used;
}

// Engine and braking rumble now: heavy (left) and light (right) motor, 0-1.
struct Extra { double heavy{},light{},engine{},brake{}; bool locked{}; };
inline Extra Effects(const Car& car,double engineShare,double brakeShare,ULONGLONG now) {
    Extra extra;
    if(!car.telemetry) return extra;
    const double speed=std::fabs(car.speed),throttle=car.throttle,brake=car.brake;
    // Engine, on the light motor: ENGINE x (0.15 + 0.85 r^2), r the engine's place between idle and max (CarStatus);
    // at the limiter (r > 0.97 with the throttle down) an 8 Hz pulse on the heavy motor.
    if(engineShare>0.0 && car.rpm>0.0 && car.status && car.max>car.idle+1.0) {
        const double r=std::clamp((car.rpm-car.idle)/(car.max-car.idle),0.0,1.0);
        extra.engine=engineShare*(0.15+0.85*r*r);
        extra.light=extra.engine;
        if(r>0.97 && throttle>0.8 && (now/62)%2) extra.heavy=engineShare*0.35;
    }
    // Braking, on the heavy motor: BRAKE x 0.6 x brake x min(1, speed / 20 m/s); a wheel turning at under 60% of the
    // car's speed while braking hard (a lock) adds a 12 Hz pulse. Wheel speeds come from the Motion packet.
    if(brakeShare>0.0 && brake>0.05 && speed>1.0) {
        extra.brake=brakeShare*0.6*brake*std::min(1.0,speed/20.0);
        if(car.motion && brake>0.2 && speed>3.0) {
            double slowest=1e9;
            for(double wheel:car.wheels) slowest=std::min(slowest,std::fabs(wheel));
            if(slowest<0.6*speed) {
                extra.locked=true;
                const double pulse=brakeShare*((now/40)%2 ? 1.0 : 0.35);
                extra.brake=std::max(extra.brake,pulse);
                extra.light=std::max(extra.light,pulse*0.8);
            }
        }
        extra.heavy=std::max(extra.heavy,extra.brake);
    }
    return extra;
}

// A decimal from at (digits only, no sign or spaces) within low..high; at moves past it.
inline bool Number(const wchar_t*& at,long low,long high,long& value) {
    if(!at || *at<L'0' || *at>L'9') return false;
    wchar_t* end{};
    value=wcstol(at,&end,10);
    if(end==at || value<low || value>high) return false;
    at=end;
    return true;
}
// F12020VR_RUMBLE: "PERCENT", 100-400.
inline bool ParseStrength(const wchar_t* text,double& strength) {
    long value{};
    if(!Number(text,100,400,value) || *text) return false;
    strength=value/100.0;
    return true;
}
// F12020VR_RUMBLE_FX: "ENGINE,BRAKE,PORT,session|own", 0-100 percent each.
struct Telemetry { double engine{},brake{}; unsigned short port{}; bool session{}; };
inline bool ParseTelemetry(const wchar_t* text,Telemetry& telemetry) {
    long engine{},brake{},port{};
    if(!Number(text,0,100,engine) || *text++!=L',' || !Number(text,0,100,brake) || *text++!=L',' ||
       !Number(text,1,65535,port) || *text++!=L',') return false;
    const bool session=!wcscmp(text,L"session");
    if(!session && wcscmp(text,L"own")) return false;
    telemetry={engine/100.0,brake/100.0,static_cast<unsigned short>(port),session};
    return true;
}

// Whether the launcher asked for anything (F12020VR_RUMBLE or F12020VR_RUMBLE_FX).
bool Requested();
// Installs once, after the supported-exe check; the hooks stay for the process.
void Install(void (*log)(const char*,...));
}
