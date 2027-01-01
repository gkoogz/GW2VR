#pragma once
#include "DeskTurn.h"
#include "FootTrack.h"
#include "MotionSegment.h"
#include "View.h"
#include "WheelZoom.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>

namespace vr {
// A view of the existing mouse trajectory, never a second input source.
// A cut starts a new clock. Its time must match on both sides of a pair
// before a newer mouse observation may move the displayed camera.
struct PanWindow {
    static constexpr double maxAge=80;
    static constexpr float maxDifference=.55f; // radians from the drawn desk
    double clock{},sample{},drag{};
    MotionSegment segment{};
    float age{};
    bool dragging{};
    // Unlimited in open space. In contact this is a symmetric angular
    // interval in radians measured about the collision-tested heading.
    float turnArc{1.f};
    // Contact clearance includes both eye offsets from the seat. A large
    // physical lean still moves the eyes, but spends the room set aside
    // for advancing the mouse angle between two wall tests.
    static constexpr float contactLean=.40f;
    bool covers(const Eye (&views)[2]) const noexcept {
        if(turnArc==1.f)return true;
        if(!(turnArc>0 && turnArc<1.f))return false;
        for(const auto& view:views) {
            const auto& p=view.position;
            if(!(p[0]*p[0]+p[1]*p[1]+p[2]*p[2]<=contactLean*contactLean))return false;
        }
        return true;
    }
    bool steering() const noexcept {return drag>0 && sample>=drag && sample-drag<=100;}
    // Only locate the native reference along a segment GW2VR already owns.
    // No change to the trajectory, input, physical head pose or game camera.
    float advance(float ahead) const noexcept {
        if(!steering() || !(ahead>0 && age>=0 && age<100))return 0;
        const float end=age+std::min({ahead,32.f,100.f-age});
        const float delta=segment.at(end).offset-segment.at(age).offset;
        const float limit=std::min(.07853982f,std::max(0.f,turnArc*.5f));
        return std::isfinite(delta)?std::clamp(delta,-limit,limit):0.f;
    }
    bool meets(const PanWindow& newer) const noexcept {
        if(!(clock>0 && clock==newer.clock && newer.sample>=sample))return false;
        const auto ageMs=newer.sample-sample;
        if(ageMs<=maxAge)return steering() || newer.steering();
        // A slow render may overlap a second window of measured steering.
        // Require a new GW2 drag packet after this picture. Repeated XR
        // poses cannot extend the window. Spatial limits stay the same.
        return ageMs<=2*maxAge && dragging && newer.dragging && steering() &&
               newer.drag>sample && newer.drag<=newer.sample &&
               newer.sample-newer.drag<=maxAge;
    }
};

// CPU-only source poses, independent of the texture and mesh queues.
// The depth texture must keep its ORIGINAL lens and camera. Change only
// the observer around it. Never apply filtering to an input pixel.
struct TrackedView {
    float position[3]{};
    float desk=DeskTurn::unset;
    float x=-1,y=-1;
    bool valid{};
    float feet[3]{};
    bool hasFeet{};
    uint64_t sourceTick{};
    // GW2 supplies the zoom, vertical pivot and shoulder displacement.
    // Preserve those lengths across a turn instead of interpolating a
    // chord between two out-of-date world positions.
    OrbitSample arm{};
    PanWindow turn{};
    // A source may name the last held packet it is retiring. Only the
    // display may cap a repeat of its own already submitted correction.
    double retiredDrag{};
    float shownLimit{};
};

// The display can see the same pair many times. When it becomes too
// old for new mouse input, retain the last turn approved for this pair.
// The tracked head, lean, lens and IPD are still located on every refresh.
// When another pair is already late on arrival, a sampled desk heading
// may belong to both exposures. Recheck it against the new pair and
// recompute the motion from that pair. Never carry a pose or a delta.
class PairTurn {
    PanWindow reference_{};
    float desk_=DeskTurn::unset;
    double request_{},source_{},sampled_{},retiring_{},limitedDrag_{};
    float shown_{};

    double heldDrag() const noexcept {return limitedDrag_?limitedDrag_:reference_.drag;}

    // A sustained drag can travel outside the picture's angular range
    // even though every game packet belongs to the same turn. Keep only
    // the previous in-range reference, never the new out-of-range angle.
    bool atLimit(double request,const PanWindow& picture,const TrackedView& latest,float drawn) const noexcept {
        if(!(shown_>0 && request==request_ && picture.sample==source_ &&
             latest.turn.sample>sampled_ && picture.dragging && reference_.dragging &&
             picture.meets(reference_) && std::isfinite(drawn)))return false;
        const float target=std::remainder(latest.desk-drawn,6.28318530718f);
        if(!(std::abs(target)>=PanWindow::maxDifference))return false;
        // A release cannot renew the hold or identify a different drag.
        if(latest.turn.dragging) {
            if(!latest.turn.steering() || latest.turn.drag<heldDrag())return false;
        } else if(!limitedDrag_ || latest.turn.drag!=limitedDrag_)return false;
        const float prior=std::remainder(desk_-drawn,6.28318530718f);
        return std::abs(prior)<PanWindow::maxDifference && prior*target>0;
    }
public:
    // Called after submission. An unshown target (including a rejected eye)
    // cannot grant permission on the following refresh.
    void submitted(float radians) noexcept {
        shown_=std::isfinite(radians)?std::abs(radians):0.f;
    }
    TrackedView forDisplay(double request,const PanWindow& picture,
                           const TrackedView& latest,bool active,float drawn=DeskTurn::unset) noexcept {
        if(request!=request_ && (retiring_ || limitedDrag_ || !(request>request_ && picture.sample>source_ &&
                                                picture.meets(reference_)))) *this={};
        if(!active || !(request>0 && std::isfinite(request)) || !latest.valid || !std::isfinite(latest.desk) || !std::isfinite(latest.turn.sample) ||
           !(picture.clock>0) || latest.turn.sample<picture.sample ||
           latest.turn.sample<reference_.sample || (limitedDrag_ && latest.turn.sample<=sampled_)) {
            *this={};
            return {};
        }
        float limit=0;
        const bool eligible=picture.meets(latest.turn);
        if(picture.clock!=latest.turn.clock || retiring_) {
            // No new turn crosses a cut. Only this very picture may hold
            // the target it already used, for the exact released packet.
            // Do not advance the reference or borrow the newer desk.
            if(!(shown_>0 && request==request_ && picture.sample==source_ &&
                 latest.turn.sample>sampled_ && latest.turn.sample>=latest.turn.clock &&
                 (retiring_ ? latest.turn.clock==retiring_ : latest.turn.clock>sampled_) &&
                 !latest.turn.dragging && !latest.turn.drag && reference_.dragging &&
                 heldDrag()>0 && latest.retiredDrag==heldDrag() && picture.meets(reference_))) {
                *this={};
                return {};
            }
            retiring_=latest.turn.clock;
            limit=shown_;
        } else if((eligible || limitedDrag_) && atLimit(request,picture,latest,drawn)) {
            // Recheck room and wall clearance every time. If either eye
            // loses space, the next refresh can only retain the smaller turn.
            if(eligible)limitedDrag_=latest.turn.drag;
            limit=shown_;
        } else if(eligible) {
            limitedDrag_=0;
            desk_=latest.desk;
            reference_=latest.turn;
        } else if(limitedDrag_ || !(latest.turn.sample-picture.sample>PanWindow::maxAge && picture.meets(reference_))) {
            *this={};
            return {};
        }
        request_=request;
        source_=picture.sample;
        sampled_=latest.turn.sample;
        shown_=0;
        TrackedView turn{};
        turn.shownLimit=limit;
        turn.valid=true;
        turn.desk=desk_;
        turn.turn=reference_;
        return turn;
    }
};

class CameraTrack {
    struct Key {
        double time{};
        TrackedView view;
    };
    Key previous_{},current_{};
    uint64_t generation_{};
    double interval_{};
    // Only the desk angle is reconstructed here. The HMD is always
    // located directly for the current XR display time. A linear ramp
    // stopped between packets and changed speed abruptly on every step.
    // Coast briefly through a late frame, then brake and hold. Only a
    // new packet can reverse the view. Unwinding a forecast on a timer
    // used to produce a counter-turn just before the next mouse sample.
    struct Pan {
        MotionSegment segment{};
        float start{},velocity{},silence{};
        // Ease from rest over the final sixteenth of requested motion.
        // Both arguments have the same units and demand is positive.
        static float movingFraction(float remaining,float demand) noexcept {
            return std::min(1.f,16.f*remaining/demand);
        }
        float angle(float t) const noexcept {return start+segment.at(t).offset;}
        void begin(float from,float to,double dt,double period,bool warm,float delta,bool steering) noexcept {
            float speed=warm?segment.at(float(dt)).speed:0;
            start=from;
            float distance=std::remainder(to-from,6.28318530718f);
            float rise=float(period),cruise=0;
            if(!steering || !warm) velocity=silence=0;
            if(!warm) {
                // No earlier velocity exists on the first segment.
                segment=MotionSegment::timed(distance,distance/rise,rise,0,0);
                return;
            }
            // Both captured drags use the same desk trajectory. Clear
            // the velocity estimate on reversal and never extrapolate
            // headset rotation. A real stop retires the bounded lead.
            constexpr float cruiseRatio=.4f,brakeRatio=.8f;
            if(steering) {
                constexpr float degree=.01745329252f;
                const auto rate=delta/float(dt);
                if(rate*velocity<0)velocity=0;
                silence=delta!=0 ? 0.f : silence+float(dt);
                velocity+=float(dt/(dt+26.))*(rate-velocity);
                velocity=std::clamp(velocity,-0.24f*degree,0.24f*degree);
                rise=std::clamp(rise*1.3f,12.f,37.f);
                // A single mouse count should move the next eye image
                // even at low frame rates. Limit the faster start to
                // short strokes from rest. Longer turns keep their ramp.
                if(delta!=0) {
                    // A tiny count can arrive while several degrees of an
                    // earlier forecast are outstanding. Size the correction
                    // for the larger of the stroke and the distance due.
                    // Ease into the fast start as the prior curve stops.
                    const float arc=std::max(std::abs(delta),std::abs(distance));
                    const float quick=std::clamp(arc*16.f/degree,4.f,rise);
                    const float moving=movingFraction(std::abs(speed)*rise,arc);
                    rise=quick+(rise-quick)*moving;
                }
                // At uniform speed the segment covers rise + cruise + brake/2.
                // Keep 7 ms of that interval in reserve for a correction
                // and never forecast further than a game movement tick.
                const float horizon=std::min(40.f,rise*(1.f+cruiseRatio+.5f*brakeRatio)-7.f);
                // Fade the final 8 ms of the 30 ms coast. A delayed zero
                // count on either side of the old deadline used to remove
                // the entire forecast in one step.
                const float trust=std::clamp((30.f-silence)/8.f,0.f,1.f);
                distance+=trust*std::clamp(velocity*horizon,-5.3f*degree,5.3f*degree);
                cruise=rise*cruiseRatio;
            }
            if(speed*distance<=0) speed=0;
            if(!steering)rise=std::max(10.f,rise);
            const float brake=rise*(steering?brakeRatio:.75f);
            // Give the first packet and counter-steers immediate weight.
            // With constant speed this is just uniform travel. The
            // area under the velocity curve must match the whole segment.
            const float rate=distance/(rise+cruise+.5f*brake);
            float blend=.4f*speed+.6f*rate;
            if(steering && rate!=0) {
                const float moving=movingFraction(std::abs(speed),std::abs(rate));
                blend=rate+.92f*moving*(speed-rate);
            }
            segment=MotionSegment::timed(distance,blend,rise,cruise,brake);
        }
    } pan_;
    FootTrack feet_;
    static float distance(const float* a,const float* b) noexcept {
        return std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
    }
public:
    // The current source interval, before any interpolation or lead.
    // Only packets observed along the same continuous track may share it.
    double sourceClock() const noexcept {return current_.view.turn.clock;}
    static double now() {
        return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    // The opaque callback can precede post-render by a sizable part of
    // a frame. Admit a small, witnessed step from an established world
    // now. Zoom, yaw, mouse coordinates and frame identity still belong
    // to the completed frame. A duplicate position cannot restart it.
    bool earlyStep(uint64_t generation,double ms,const float* p,const float* feet) noexcept {
        const double dt=ms-current_.time;
        if(!generation || generation!=generation_ || !p || !feet || !feet_.valid() ||
           !(dt>0 && dt<=100) || !(distance(p,feet)<=42.f) ||
           !(distance(feet,feet_.target())<=std::min(1.,.42+.02*dt)))return false;
        feet_.record(ms,p,feet,true);
        return true;
    }
    void record(uint64_t generation,double ms,const float* p,float desk,float x,float y,
                const float* feet=nullptr,uint64_t tick=0,const float* front=nullptr,bool mousePan=false) noexcept {
        if(!generation || !p || !std::isfinite(ms) || !std::isfinite(p[0]) ||
           !std::isfinite(p[1]) || !std::isfinite(p[2])) { *this={};return; }
        const auto& old=current_.view;
        const double dt=ms-current_.time;
        const auto arm=front && feet ? OrbitSample::read(p,front,feet) : OrbitSample{};
        // A long boom can move several metres between two samples of
        // the same turn. A continuous pivot and arm distinguish it from
        // a cut. Never join an avatar teleport even if the camera held.
        const bool pivot=arm.valid && old.arm.valid && feet_.valid();
        const bool nearby=distance(p,old.position)<6.f;
        const bool joined=pivot ? distance(feet,feet_.target())<6.f && (nearby ||
            std::hypot(arm.reach-old.arm.reach,arm.rise-old.arm.rise,arm.side-old.arm.side)<.5f) : nearby;
        // A held drag can bridge a slow frame while the previous heading
        // is still eligible for display. Never join unrelated camera cuts.
        const float turn=std::remainder(desk-old.desk,6.28318530718f);
        const bool sameView=generation_==generation && dt>0 && dt<=100 && joined && std::abs(turn)<.55f;
        const bool adjacent=sameView && (mousePan || dt<=65);
        // A packet can arrive early, while the displayed view is still
        // travelling. Begin at the point already reached, without a jump
        // to the previous packet or a visible correction on arrival.
        const bool warm=previous_.view.valid;
        // A late release revokes input authority immediately. Let only the
        // already displayed yaw settle onto an unchanged, verified heading.
        // Neither pose interpolation nor a turn lease crosses the gap.
        const bool settle=sameView && !adjacent && warm && old.turn.dragging && turn==0;
        previous_=(adjacent || settle) ? Key{current_.time,at(generation,ms)} : Key{};
        interval_=(adjacent || settle) ? (interval_?interval_+.12*(dt-interval_):dt) : 0;
        if(adjacent || settle)pan_.begin(previous_.view.desk,desk,dt,std::min(interval_,34.),warm,turn,mousePan);
        else pan_={};
        feet_.record(ms,p,feet,generation_==generation && dt>0 && dt<=100);
        const double clock=adjacent?old.turn.clock:ms;
        const double drag=mousePan?ms:(adjacent?old.turn.drag:0.);
        const double retired=settle?old.turn.drag:
            (adjacent && !mousePan && turn==0 ? old.retiredDrag:0.);
        current_={ms,{{p[0],p[1],p[2]},desk,x,y,true}};
        current_.view.retiredDrag=retired;
        current_.view.turn={clock,ms,drag};
        current_.view.turn.dragging=mousePan;
        current_.view.sourceTick=tick;
        if(feet_.valid()) current_.view.arm=arm;
        generation_=generation;
    }
    TrackedView at(uint64_t generation,double ms) const noexcept {
        const auto age=ms-current_.time;
        if(generation!=generation_ || !(age>=0 && age<=100) || !current_.view.valid) return {};
        auto view=current_.view;
        view.turn.sample=ms;
        if(previous_.view.valid) {
            view.turn.segment=pan_.segment;
            view.turn.age=float(age);
            // One source interval of interpolation fills the gaps between
            // game frames with a coherent position and yaw. No extrapolation
            // across stalls, teleports, map loads, or changes of reference.
            const auto& v=previous_.view;
            const auto t=current_.time-previous_.time<=65 ?
                float(std::max(1.-age/std::min(interval_,34.),0.)):0.f;
            for(int k=0;k<3;++k) view.position[k]+=t*(v.position[k]-view.position[k]);
            if(view.arm.valid && v.arm.valid) {
                view.arm.reach+=t*(v.arm.reach-view.arm.reach);
                view.arm.rise+=t*(v.arm.rise-view.arm.rise);
                view.arm.side+=t*(v.arm.side-view.arm.side);
            }
            view.desk=std::remainder(pan_.angle(float(age)),6.28318530718f);
        }
        if(feet_.valid()) {feet_.position(ms,view.feet);view.hasFeet=true;}
        return view;
    }
};
// Presentation only. If the camera stream expires before the texture
// queue, that older texture's heading and orbit cannot rewind the seat.
// The direction and the arm always come from the same observation.
// This type has no hand, tracking validity or game input authority.
struct SeatPose {
    float desk=DeskTurn::unset;
    float position[3]{};
    OrbitSample arm{};
    uint64_t tick{},generation{};
    unsigned mode{};
    void reset() noexcept {*this={};}
    void sample(bool active,uint64_t world,unsigned origin,uint64_t packet,
                const TrackedView& track) noexcept {
        if(!active || !world || generation!=world || mode!=origin)reset();
        if(!active || !world)return;
        if(track.valid && std::isfinite(track.desk) && track.sourceTick>=packet &&
           track.sourceTick>=tick) {
            mode=origin;generation=world;tick=track.sourceTick;
            desk=track.desk;arm=track.hasFeet?track.arm:OrbitSample{};
            std::copy_n(track.position,3,position);
        } else if(packet>tick)reset();
    }
};

} // namespace vr
