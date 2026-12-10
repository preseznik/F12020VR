#pragma once
#include <algorithm>
#include <cmath>

// Both eyes of a stereo pair from one simulation step (ProJict 435e5393, docs/research/eye-timing.md). Alternate-eye 3D
// renders the left eye in one game frame and the right eye in the next, and the headset shows both at once: whatever
// the game moves between the two frames (the car, so the camera: speed x frame time) is added to the eyes' distance on
// one side of the view and taken from it on the other. So a pair's first frame takes the whole pair's time and its
// second frame the smallest step F1 2020 itself ever takes.
namespace f12020vr::eyestep {
// F1 2020's own floor for a frame's step, in seconds (the tick's maxsd at 17e5f6d).
constexpr double HeldStep=0.0001;
// Time kept for a pair's first frame never grows past this (a stalled game catches up as it would by itself).
constexpr double MostCarried=0.25;

// The step the game's tick gave a frame: its own (no pairs), a pair's whole time, or the held one.
enum class Step : unsigned { Plain, Whole, Held };

// The game thread's side: the step each frame takes. While pairs are rendered, frames alternate between a held one
// (HeldStep; the rest of its time is carried) and one that takes its own time and what was carried. Game time as a
// whole runs as before. The first paired frame is held: the game steps a frame ahead of its picture, so when the
// first left eye is asked for, its frame has taken its step and the next step is the right eye's (the render side
// refuses a pair that starts on the wrong frame, whatever the order here).
class PairSteps {
public:
    double Next(double step,bool paired) noexcept {
        if(!std::isfinite(step) || step<=0) { last_=Step::Plain; return step; }
        if(paired && hold_ && step>HeldStep) {
            hold_=false; last_=Step::Held;
            carried_=std::min(carried_+step-HeldStep,MostCarried);
            return HeldStep;
        }
        const double whole=step+carried_;
        carried_=0; hold_=true; last_=paired ? Step::Whole : Step::Plain;
        return whole;
    }
    Step Last() const noexcept { return last_; }
private:
    bool hold_=true; // the next paired frame is held
    Step last_=Step::Plain;
    double carried_{};
};

// The render side: which of a pair's two frames a frame is.
enum class Frame { Unknown, Whole, Held };
constexpr Frame FromStep(Step step) noexcept { return step==Step::Whole ? Frame::Whole : step==Step::Held ? Frame::Held : Frame::Unknown; }

// The same told by the picture: how far the main camera moved since the frame before (metres). A held frame moves a
// hundredth of the frame before it; the frame after a held one a hundred times more. Anything else is Unknown: a
// standing car, steps that don't alternate, a cut to another camera. Where it tells, it is the truth.
class FrameKinds {
public:
    static constexpr float Least=0.002f,Ratio=8.f,Cut=5.f;
    Frame Next(float moved) noexcept {
        if(!std::isfinite(moved) || moved<0 || moved>Cut) { compared_=false; return Frame::Unknown; }
        Frame kind=Frame::Unknown;
        if(compared_ && last_>=Least && moved*Ratio<last_) kind=Frame::Held;
        else if(compared_ && moved>=Least && last_*Ratio<moved) kind=Frame::Whole;
        last_=moved; compared_=true;
        return kind;
    }
private:
    float last_{};
    bool compared_{}; // last_ is the frame before's move (not the first frame, nor the one after a cut)
};

// Which of the tick's steps belongs to the frame whose render commands play. F1 2020's main thread steps one frame
// ahead of its render thread: the tick comes before the frame's sync point with it, so a frame's step is the one
// before the latest (lab 20261210-123401 and two more: every frame of three laps). The main loop has a second order
// (17e6674, by a start-up flag) that syncs before the tick; there the latest step may be the frame's own. So the
// camera's verdict, where it has one, teaches which it is, and decides alone while the tick's word is in doubt. A
// tick that has been right keeps its word against a few frames of the camera: a cut to another camera fools it.
class FrameSteps {
public:
    static constexpr int Most=8,Trusted=4;
    // A frame's first command. recent: the latest step in bits 0-1, the one before in bits 2-3.
    Frame Begin(unsigned recent) noexcept {
        before_=FromStep(Step((recent>>2)&3u)); latest_=FromStep(Step(recent&3u));
        return Told();
    }
    // Its first world command, with the camera's verdict: the frame's kind. Frames the tick did not pair stay Unknown.
    Frame Seen(Frame camera) noexcept {
        if(camera==Frame::Unknown || (before_==Frame::Unknown && latest_==Frame::Unknown)) return Told();
        if(before_==camera && latest_!=camera) trust_=std::min(trust_+1,Most);
        else if(latest_==camera && before_!=camera) trust_=std::max(trust_-1,-Most);
        return trust_>=Trusted || trust_<=-Trusted ? Told() : camera;
    }
private:
    Frame Told() const noexcept { return trust_>=0 ? before_ : latest_; }
    Frame before_=Frame::Unknown,latest_=Frame::Unknown;
    int trust_=Most; // above zero: the step before the latest is the frame's
};

// A pair's left eye must not be a held frame (its right eye would then be the next step), nor its right eye a frame
// that took a whole step.
constexpr bool Mismatch(Frame kind,unsigned eye) noexcept {
    return (kind==Frame::Held && eye==0) || (kind==Frame::Whole && eye==1);
}
}
