#pragma once
#include "Bridge.h"
#include "EyeWarp.h"
#include <cmath>

namespace vr {
// Information attached to a finished True Depth pair. A long camera arm
// moves metres in a few degrees, even when the headset is perfectly still.
// Distinguish that turn from a new view, a teleport or a room discontinuity.
struct DepthTurn {
    FrameInfo::Pivot pivot{};
    uint64_t captured{},sequence{};
    uint32_t map{};
    OrbitSample arm{};
    bool witnessed{};

    static DepthTurn read(const FrameInfo& f) noexcept {
        if(!f.trueDepth || !f.cameraOnly || f.panel!=GamePanel::Ordinary ||
           !(f.pivot.clock>0 && std::isfinite(f.pivot.clock)) || !f.sequence || !f.capturedMs)return {};
        const auto sample=OrbitSample::read(f.camera.position,f.camera.front,f.pivot.feet);
        if(!sample.valid || !(sample.reach>.05f))return {};
        return {f.pivot,f.capturedMs,f.sequence,f.map,sample,
                f.pivot.sweep.matches(f.pivot.clock,sample,f.camera.front)};
    }

    bool continues(const FrameInfo& frame,const Eye (&room)[2],const Eye (&now)[2],
                   SweepResult* why=nullptr) const noexcept {
        if(why)*why={SweepGate::Source};
        if(!arm.valid || map!=frame.map || sequence>=frame.sequence || captured>frame.capturedMs)return false;
        const auto next=read(frame);
        if(!next.arm.valid)return false;
        const auto ms=frame.capturedMs-captured;
        const auto apart=[](const float* a,const float* b) {
            return std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
        };
        // Neither a camera curve nor a busy GPU authorizes a room jump
        // or transport across the map. Keep both hard checks independent.
        if(why)why->gate=SweepGate::Room;
        for(int i=0;i<2;++i)
            if(!(apart(room[i].position,now[i].position)<.28f))return false;
        if(why)why->gate=SweepGate::Pivot;
        if(!(apart(pivot.feet,next.pivot.feet)<std::min(3.f,.42f+.020f*float(ms))))return false;
        const auto gate=pivot.clock!=frame.pivot.clock ? SweepGate::Clock :
            ms>250 ? SweepGate::Gap :
            !(std::hypot(arm.reach-next.arm.reach,arm.rise-next.arm.rise,arm.side-next.arm.side)
             <.75f+.004f*float(ms)) ? SweepGate::Arm : SweepGate::Geometry;
        if(why)why->gate=gate;
        if(gate==SweepGate::Geometry)return true;
        // Older pairs without the additional measured path still use
        // the endpoint rule. Never bridge a cut or a missing interval
        // by widening a radius or estimating a user's mouse velocity.
        if(!witnessed || !next.witnessed || !pivot.sweep.reaches(next.pivot.sweep,ms))return false;
        if(why)why->extended=true;
        return true;
    }

    // A single translation applied ONLY to the old surround lookup.
    // Keep the measured orientation, stereo separation and disparity axis.
    // Use all but the last small margin of the verified 3 m orbit span,
    // then approach the limit continuously, with unit slope at the join.
    static bool surround(const Eye (&drawn)[2],const Eye (&live)[2],EyeWarp::Surround& out) noexcept {
        float mid[3]{},half[3]{};
        for(int k=0;k<3;++k) {
            const float l=live[0].position[k]-drawn[0].position[k];
            const float r=live[1].position[k]-drawn[1].position[k];
            mid[k]=.5f*(l+r);
            half[k]=.5f*(r-l);
        }
        // ||mid +/- half|| <= ||mid|| + ||half|| for both eyes.
        const float distance=std::hypot(mid[0],mid[1],mid[2]);
        const float budget=2.99f-std::hypot(half[0],half[1],half[2]);
        if(!(budget>2.f && std::isfinite(distance)))return false;
        EyeWarp::Surround result;
        constexpr float knee=.22f;
        const float extra=distance-(budget-knee);
        if(extra>0) {
            const float correction=-extra*extra/((extra+knee)*distance);
            for(int k=0;k<3;++k)result.shift[k]=correction*mid[k];
        }
        for(int i=0;i<2;++i)
            if(!EyeWarp::withinTravel(result.sample(live[i]),drawn[i],true))return false;
        out=result;
        return true;
    }
};
} // namespace vr
