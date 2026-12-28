#pragma once
// Developer-only in-world motion check. Virtual WASD is a lateral view
// offset, virtual grip output is an observer angle. Neither can reach
// a game key, the physical button handler, or the player's avatar.
#include "FakeXR.h"
#include "SplitTurn.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>

namespace vr::audit {
struct MotionCheck {
    static constexpr unsigned duration=13200;
    static constexpr unsigned snapshots=12;
    static constexpr unsigned deadline=32;
    static constexpr unsigned sizeX=560,sizeY=500;
    static constexpr unsigned times[snapshots]={600,1900,2600,3300,4100,5000,5900,6600,7850,9300,10700,duration};
    static_assert(snapshots>0 && times[snapshots-1]==duration);
    // Move one material readback within its own interval. Keep the
    // endpoints, neighbouring samples, head trajectory and budget fixed.
    static constexpr bool canProbe(unsigned index,unsigned ms) noexcept {
        return index>0 && index<snapshots-1 && ms>=times[index-1]+100 && ms<=times[index+1]-100;
    }
    // Only the recorder writes these. The game thread reads the last time
    // actually sampled by the simulated HMD, even on a slow first frame.
    std::atomic<unsigned> ms{};
    std::atomic<bool> observerOnly{};
    // Two material captures fit the full-resolution staging budget.
    // Replace one sample instead of allocating a third set of targets.
    struct StagePair {
        unsigned first,last,trace;
        constexpr bool has(unsigned at) const noexcept {return at==first || at==last;}
    };
    static constexpr StagePair stages(bool revolution,bool side,unsigned probe=0) noexcept {
        const unsigned first=revolution?6u:(side?3u:5u);
        const unsigned last=revolution?8u:snapshots-1;
        if(!probe || probe>=snapshots) return {first,last,last};
        return {first,probe==first?last:probe,probe};
    }
    // Small side-to-side head turns with steady endpoints and no mouse
    // or avatar motion. Finish in the same pose as the first interval.
    static fake::Head gentle(unsigned at) noexcept {
        constexpr float rad=.01745329252f;
        const float s=at*.001f;
        const auto wave=[](float t,float cycles,float length) {
            if(t<=0 || t>=length) return 0.f;
            constexpr float tau=6.283185307f;
            return std::sin(t*tau*cycles/length)*std::clamp(std::min(t,length-t)*5.f,0.f,1.f);
        };
        return {rad*(5.f*wave(s-1.5f,2.f,4.f)+10.f*wave(s-6.f,3.f,3.f)+
                     18.f*wave(s-9.5f,1.f,3.f)),-.18f};
    }
    // Pure rotation for comparing the same headset path at rest, under
    // a desk turn and while strafing. No synthetic translation of the seat.
    // Model the small residual movement of a nominally still viewer.
    // Both axes cross sub-pixel boundaries. This is synthetic motion,
    // not a calibration or an estimate of any device's tracking noise.
    static fake::Head micro(unsigned at) noexcept {
        const float s=.001f*std::min(at,duration);
        const float k=std::clamp(std::min(s-.4f,12.8f-s)/.5f,0.f,1.f);
        return {k*(.0026f*std::sin(5.8f*s)+.0005f*std::sin(23.3f*s)),
                k*(.002f*std::cos(4.2f*s)+.0004f*std::cos(16.1f*s)),
                k*.0009f*std::sin(3.7f*s),k*.0006f*std::cos(4.9f*s),0.f};
    }
    static fake::Head circles(unsigned at) noexcept {
        const float s=.001f*std::min(at,duration);
        const float blend=std::clamp(std::min(s-.4f,12.8f-s)/.9f,0.f,1.f);
        const float k=blend*blend*(3.f-2.f*blend);
        return {k*.175f*std::sin(3.14f*s),-.14f+k*.122f*std::cos(3.14f*s)};
    }
    struct Pan {
        SplitTurn turn;
        int requested{},previous{},lastCount{},lastTick{};
        float body{},rate{},view{};
        int still{};
        struct Sample {float desk{},rate{};};
        bool moving() const noexcept {return previous && previous-still<=130;}
        double base{};
        Sample advance(unsigned at,double seconds=0) noexcept {
            // Once the recorder starts, sample on each real game frame.
            // A temporarily hovered audit button cannot inject the mouse
            // counts accumulated over the entire off-camera interval.
            if(seconds>0 && at && at<duration) {
                if(!previous || std::abs((seconds-base)*1000.-at)>120.)base=seconds-at*.001;
                at=unsigned(std::clamp((seconds-base)*1000.,0.,double(duration))+.5);
            }
            if(!at || at<=unsigned(previous) || at>duration) return {0,rate};
            const float t=.001f*float(at);
            const int tick=int(at/40);
            const bool holding=t>=1.f && t<12.5f;
            const float a=std::clamp((t-1.3f)*1.25f,0.f,1.f)*std::clamp((12.f-t)*1.25f,0.f,1.f);
            const int position=int(std::round(a*(76*std::sin(4.1f*t)+15*std::sin(7.6f*t))));
            if(at>unsigned(previous)+120) {
                turn.halt();requested=0;rate=0;lastCount=position;lastTick=tick;
            }
            // Same 40 ms step model as the paired CPU trial. This local
            // angle stands in for the game-facing input only in this rig.
            body+=requested*std::min(2,tick-lastTick)*(4.8f*SplitTurn::rad);
            const float stroke=holding?SplitTurn::strokeAngle(position-lastCount,.22f):0.f;
            view+=stroke;
            const auto step=turn.update(1.+t,body,view,holding,stroke);
            if(stroke)still=int(at);
            previous=int(at);lastCount=position;lastTick=tick;requested=step.direction;rate=step.rate;
            return {stroke,rate};
        }
    } pan;
    // Repeat the reported upward sweep at the same pitch on both
    // sides. Hold still across each detailed pair. These are only
    // simulated display poses, with no movement or combat commands.
    struct Key {unsigned ms;float yaw,pitch;};
    template<size_t N> static fake::Head path(unsigned at,const Key (&keys)[N]) noexcept {
        const Key* a=keys;
        for(const auto& b:keys) {
            if(b.ms==a->ms) continue;
            if(at<=b.ms) {
                const float t=float(at-a->ms)/float(b.ms-a->ms);
                const float f=t*t*(3-2*t);
                return {a->yaw+(b.yaw-a->yaw)*f,a->pitch+(b.pitch-a->pitch)*f};
            }
            a=&b;
        }
        return {a->yaw,a->pitch};
    }
    // Follow a level look with a gradual lift, two circles and the same
    // high view again. Hold the two stage captures still long enough for
    // the desktop orbit to settle below the character.
    static fake::Head canopy(unsigned at) noexcept {
        static constexpr Key keys[]{
            {0,0,0},{950,0,0},{2350,0,.44f},{3170,0,.44f},{4150,0,.83f},{5360,0,.83f},
            {6100,-.12f,.60f},{6590,0,.49f},{7100,.12f,.60f},{7580,0,.71f},
            {8070,-.12f,.60f},{8560,0,.49f},{9050,.12f,.60f},{9540,0,.71f},
            {9950,0,.83f},{10900,0,.83f},{12400,0,0},{duration,0,0}
        };
        return path(at,keys);
    }
    // Give the same riverbank and distant ridgeline several crossings
    // of the desktop frustum. No translation or simulated player input.
    static fake::Head shoreSweep(unsigned at) noexcept {
        static constexpr Key keys[]{
            {0,0,0},{900,0,0},{1900,-.36f,-.26f},{2550,-.75f,-.16f},
            {3030,-.97f,.23f},{3970,-1.f,.68f},{4700,-1.f,.68f},
            {5900,-1.10f,-.28f},{6500,-.84f,-.58f},{7290,-.34f,-.37f},
            {7950,.19f,-.29f},{9200,1.20f,-.24f},{9850,1.20f,.14f},
            {11220,.4f,.12f},{12400,0,0},{duration,0,0}
        };
        return path(at,keys);
    }
    static fake::Head skyline(unsigned at) noexcept {
        static constexpr Key keys[]{
            {0,0,0},{800,0,0},{1900,-.5f,.3f},{2650,-.5f,.3f},
            {3950,-1.f,.68f},{5150,-1.f,.68f},{6900,0,.32f},
            {8200,.4f,.22f},{9550,1.f,.68f},{10800,1.f,.68f},
            {12400,0,.27f},{duration,0,.27f}
        };
        return path(at,keys);
    }
    // Save the same sight line at two inclinations after real rotation
    // in both directions. A moving camera otherwise confounds a
    // disappearing translucent surface with a change of viewpoint.
    static fake::Head materials(unsigned at) noexcept {
        static constexpr Key keys[]{
            {0,0,0},{1000,0,0},{2200,-.43f,-.08f},{2700,-.43f,-.08f},
            {3980,0,0},{5650,0,0},{7150,.44f,.18f},{8050,.44f,.18f},
            {9520,-.36f,.28f},{10800,-.36f,.28f},{11900,0,.18f},{duration,0,.18f}
        };
        return path(at,keys);
    }
    // Two half-turns, with a pause looking straight back. Cross the
    // signed-yaw boundary on the second sweep. There is no desk pan,
    // avatar input or interruption of the normal camera feedback.
    static fake::Head revolution(unsigned at) noexcept {
        constexpr float pi=3.14159265f;
        auto step=[at](unsigned start,unsigned end) {
            const float u=std::clamp((float(at)-start)/float(end-start),0.f,1.f);
            return u*u*(3.f-2.f*u);
        };
        const float yaw=pi*(step(800,5550)+step(6950,12000));
        const float pitch=-.12f*(1.f-std::cos(yaw))+.14f*std::sin(2.f*yaw);
        return {std::remainder(yaw,2*pi),pitch};
    }
    static fake::Head head(unsigned at,bool sway) noexcept {
        const float t=.001f*std::min(at,duration);
        const float a=std::clamp((t-.95f)*1.3f,0.f,1.f)*std::clamp((12.3f-t)*1.35f,0.f,1.f);
        const float u=t-1.f;
        // Combine a slow look back with quick, smaller reversals. Headset
        // motion drives the real camera through the normal free look path.
        return {a*(.805f*std::sin(2.33f*u)+.145f*std::sin(5.27f*u)),
                a*(.111f*std::sin(2.7f*u)-.082f),
                sway?.72f*a*std::sin(5.6f*u):0.f};
    }
};
inline MotionCheck motionCheck;
} // namespace vr::audit
