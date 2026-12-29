#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vr {
// Angular limits of the headset. Positive pitch is up. A missing
// calibration must preserve the original free-look controller.
struct StereoFraming {
    static constexpr float rad=.0174532925199433f;
    float bottom{},top{},lowerSlope{},left{},right{};

    static StereoFraming from(float leftDown,float leftUp,float rightDown,float rightUp,
                              float outerLeft=0.f,float outerRight=0.f) noexcept {
        if(!(leftDown<0 && rightDown<0 && leftUp>0 && rightUp>0 &&
             std::min(leftDown,rightDown)>-1.56f && std::max(leftUp,rightUp)<1.56f)) return {};
        // Keep a small margin inside both submitted images at level gaze.
        const auto lower=[](float d,float u){return -.95f*std::tan(d)-.05f*std::tan(u);};
        const bool sides=outerLeft<0 && outerRight>0 && outerLeft>-1.56f && outerRight<1.56f;
        return {std::min(leftDown,rightDown),std::max(leftUp,rightUp),
                std::max(0.f,std::min(lower(leftDown,leftUp),lower(rightDown,rightUp))),
                sides?-outerLeft:0.f,sides?outerRight:0.f};
    }
    struct Offset { float yaw{},pitch{}; };
    struct Aim {
        float back{},abovePivot{},centre{},budget{},left{},right{},halfGame{},reach{};
        float verticalRatio{};
        // The desktop orbits the avatar. Bring its axis towards the
        // middle of the eye views 20 m away, keeping an angular margin
        // for real head motion. Never move the seat or steer the body.
        Offset offset(float yaw,float pitch) const noexcept {
            if(!(budget>0) || !std::isfinite(yaw) || !std::isfinite(pitch)) return {};
            constexpr float distance=20.f;
            const float behind=back*std::cos(yaw);
            const float lift=abovePivot*std::cos(pitch)+behind*std::sin(pitch);
            const float depth=distance+abovePivot*std::sin(pitch)-behind*std::cos(pitch);
            if(!(depth>0.f)) return {};
            const float vertical=centre+std::atan2(lift,depth);
            // Keep exact yaw at the horizon. Looking up or down tilts
            // the vertical bounds across a side view, so spend a fraction
            // of the parallax correction proportional to that slope.
            // Fade at the poles where azimuth becomes poorly defined.
            const float horizontal=.5f*std::atan2(back*std::sin(yaw),
                std::max(1.f,distance*std::cos(pitch)-behind));
            const float side=std::min(budget,4.f*rad)*std::clamp(3.f*std::cos(pitch),0.f,1.f);
            // A depressed gaze already spends vertical field on ground
            // close to the avatar. Adding the full height correction can
            // clip the skyline above distant buildings. Ease that bias
            // back toward zero over the first two margins of downward
            // gaze. Never lift the axis above the viewer's direction.
            const float low=std::min(0.f,-budget-.5f*std::min(pitch,0.f));
            float elevation=std::clamp(vertical,low,budget);
            if(verticalRatio>0 && verticalRatio<1) {
                // A wide lower lens still sees the river when the head
                // rises. Keep the horizon at its fraction of the vertical
                // angular field instead of pushing it past the desktop's
                // lower edge. Bound the correction so an overhead target
                // stays in the game lens. This affects capture only.
                const float horizon=(pitch+centre)*verticalRatio;
                elevation=std::min(elevation,std::max(-2*budget,horizon-pitch));
            }
            return {std::abs(std::sin(pitch))*std::clamp(horizontal,-side,side),elevation};
        }
        // The display sees beyond the game's horizontal lens. While
        // turning, request the emerging edge early. Check the trailing
        // ray at the same time, since an excessive lead just trades a
        // hole on one side for a new one behind us.
        Offset cover(float yaw,float pitch,float advance) const noexcept {
            const auto base=offset(yaw,pitch);
            if(!(budget>0 && reach>0 && halfGame>0 && left>0 && right>0 &&
                 std::isfinite(yaw) && std::isfinite(pitch) && std::isfinite(advance) &&
                 std::abs(advance)>0 && std::abs(pitch)<1.30f)) return base;
            const float sign=advance>0 ? 1.f : -1.f;
            const float leading=sign>0 ? left : right;
            const float trailing=sign>0 ? right : left;
            // Budget at most the uncovered angle of the leading eye.
            const float start=sign*base.yaw;
            const float limit=std::min({leading-halfGame,budget,8.f*rad});
            if(limit<=0 || limit<=start) return base;
            const float ask=std::min(limit,start+std::abs(advance)*
                                     std::clamp(3.f*std::cos(pitch),0.f,1.f));
            // Project the opposite edge of the horizontal meridian into
            // the proposed orbit. Include margin for IPD, lean and feedback.
            constexpr float range=28.f;
            const float x=range*std::tan(trailing)-sign*back*std::sin(yaw)+.10f;
            const float y=abovePivot+range*std::sin(pitch);
            const float z=range*std::cos(pitch)-back*std::cos(yaw);
            const float side=std::tan(halfGame-1.5f*rad);
            const float cp=std::cos(pitch+base.pitch),sp=std::sin(pitch+base.pitch);
            auto fits=[&](float a) {
                const float c=std::cos(a),s=std::sin(a);
                return x*c+z*s <= side*(reach+cp*(z*c-x*s)+y*sp);
            };
            if(!fits(start)) return base;
            if(fits(ask)) return {sign*ask,base.pitch};
            float lo=start,hi=ask;
            for(int i=0;i<6;++i) {
                const float mid=.5f*(lo+hi);
                if(fits(mid)) lo=mid; else hi=mid;
            }
            return {sign*lo,base.pitch};
        }
    };
    // Retain an exposed edge through a pause. Spend only travel the
    // headset actually made, so a noisy angular velocity cannot pan the
    // scene. A reverse turn consumes the old allowance first. Reset at
    // the desk heading or any break in the tracking clock.
    struct Sweep {
        float last{},advance{};
        uint64_t epoch{},stamp{};
        bool valid{};
        Offset update(const Aim& lens,float yaw,float pitch,float rate,
                      uint64_t now,uint64_t tracking) noexcept {
            if(!std::isfinite(yaw) || !std::isfinite(pitch) || !(lens.budget>0 && lens.reach>0)) {
                *this={};
                return lens.offset(yaw,pitch);
            }
            float travel=std::remainder(yaw-last,360.f*rad);
            if(!valid || now<stamp || now-stamp>125 || epoch!=tracking ||
               std::abs(travel)>35.f*rad || std::abs(pitch)>=1.30f) {
                advance=0;
            } else if(std::isfinite(rate) && std::abs(rate)>.15f && travel*rate>0.f) {
                if(advance*travel<0) {
                    const float remove=std::clamp(-advance,-std::abs(travel),std::abs(travel));
                    advance+=remove;
                    travel-=remove;
                }
                advance+=.25f*travel;
            }
            const float fromDesk=std::abs(std::remainder(yaw,360.f*rad));
            const float limit=std::clamp(.25f*(fromDesk-8.f*rad),0.f,8.f*rad);
            advance=std::clamp(advance,-limit,limit);
            last=yaw;stamp=now;epoch=tracking;valid=true;
            return lens.cover(yaw,pitch,advance);
        }
    };
    Aim aim(float back,float abovePivot,float verticalFov,float aspect=0,float reach=0) const noexcept {
        if(!(lowerSlope>0.f && top-bottom>verticalFov && verticalFov>0 &&
             back>0 && back<20.f && std::abs(abovePivot)<20.f)) return {};
        // Reserve the central 40 degrees plus five degrees on each side
        // for tracking error, even on games with narrower vertical FOV.
        const float spare=std::clamp(.5f*verticalFov-25.f*rad,0.f,10.f*rad);
        const float half=aspect>0 && aspect<=5 ? std::atan(aspect*std::tan(.5f*verticalFov)) : 0.f;
        return {back,abovePivot,.5f*(top+bottom),spare,left,right,half,reach>0 && reach<42?reach:0.f,
                half>0 && left>0 && right>0 ? std::clamp(verticalFov/(top-bottom),.5f,1.f) : 0.f};
    }
    // The asymmetric headset lens asks the game to put the horizon at
    // this elevation at neutral gaze. Use the same fixed calibration
    // for the desk boom, without sampling the user's current pitch.
    // The angle is a property of the lens. A unit arm keeps the range
    // checks on the live leading-edge solver out of this calculation.
    float deskPitch(float verticalFov,float aspect) const noexcept {
        const auto lens=aim(1.f,0,verticalFov,aspect);
        return std::clamp(lens.centre*lens.verticalRatio,-lens.budget,lens.budget);
    }

};
} // namespace vr
