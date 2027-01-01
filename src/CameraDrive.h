#pragma once
#include "CameraAim.h"
#include "CameraSmoothing.h"
#include "HeadSample.h"
#include "SceneClock.h"
#include "StereoFraming.h"
#include <iterator>

namespace vr {
// Estimate unobserved camera travel from sent vs measured deltas. This
// controller has no input API. Steps are only produced for fresh XR and
// game ticks. The caller owns cancellation and the game-only transport.
struct CameraDrive {
    static constexpr double pi=3.141592653589793;
    static constexpr double rad=pi/180;
    static double wrap(double a) {return std::remainder(a,2*pi);}
    // A scene's GPU latency is independent of the age of the camera and
    // HMD feedback. Require fresh completed *new* scenes, displayed or
    // withheld, never repeat
    // presentations of the last pair. Bound total capture latency too.
    static unsigned progressAge(uint64_t now,uint64_t adopted,unsigned captureAge) {
        if(!adopted || now<adopted || now-adopted>250 || captureAge>650) return 251;
        return unsigned(now-adopted);
    }
    struct Motion {
        int dx{},dy{};
        const char* failure{};
        bool foreign{}; // a tick that was left out, see settling()
    };
    CameraAim aim;
    SceneClock sceneClock;
    CameraCadence cadence;
    // The automatic orbit can receive several XR samples between game
    // frames, or the same pose on two adjacent ticks. Estimate velocity
    // over elapsed game time instead of differentiating each display frame.
    struct Trend {
        double last{},rate{},peak{};
        double lead(double value,double dt,bool initial,double horizon,double warmRate=0.) {
            const auto delta=wrap(value-last);
            last=value;
            // 300 deg/s is possible during ordinary quick checks behind
            // the shoulder. A fast sample must not zero the prediction.
            if(initial) rate=std::isfinite(warmRate) ? std::clamp(warmRate,-6.,6.) : 0.;
            else if(!(dt>0) || std::abs(delta)>std::max(.13,dt*11.)) rate=0;
            else {
                const double speed=delta/dt;
                const bool braking=rate*speed<0 || (std::abs(rate)>1.7 && std::abs(speed)<.3*std::abs(rate));
                const double lag=braking?.013:.049;
                rate=std::clamp((rate*lag+delta)/(lag+dt),-6.,6.);
            }
            // A turn is finite. As the head decelerates, erode the
            // lead already in the camera queue before a correction
            // in the opposite direction would be visible.
            double bound=11*rad;
            if(initial || !(dt>0)) peak=std::abs(rate);
            else {
                const double speed=std::abs(delta/dt);
                peak=std::max(peak*std::exp(-dt/.13),speed);
                if(peak>2.1 && speed<peak*.86) bound=std::max(0.,bound*speed/peak*.68);
            }
            return std::clamp(rate*horizon,-bound,bound);
        }
    } horizontal,vertical;
    struct Velocity {
        double previous{},interval{},acceleration{};
        double advance(double secant,double dt,double filteredRate,double horizon) {
            if(dt<.003 || dt>.085 || !std::isfinite(secant) || std::abs(secant)>10.) {
                *this={};return 0;
            }
            // Long predictions magnify noise in short game intervals.
            // Only then lean more heavily on the intervening XR samples.
            // Keep the latest direction for quick turns and braking.
            const auto blend=std::clamp((dt-.033)/.030,0.,1.);
            const double pace=std::max(std::abs(secant),std::abs(filteredRate));
            const double longLead=std::clamp((horizon-.15)/.055,0.,1.);
            const double steady=longLead*(1.-std::clamp((pace-1.5)/1.5,0.,1.));
            const double rate=secant+(.10+.75*std::max(blend,steady))*(filteredRate-secant);
            const double window=.008+.032*steady;
            if(interval && previous*rate>0) {
                const double slope=std::clamp(2*(rate-previous)/(dt+interval),-75.,75.);
                acceleration=(window*acceleration+dt*slope)/(window+dt);
            } else acceleration=0;
            previous=rate;interval=dt;
            // The rate is centred on the sampling interval. During
            // braking integrate only up to a stop, never past it. A new
            // opposing look requires a new measurement in that direction.
            if(std::abs(secant)<.02 || rate*secant<=0) return 0;
            const auto velocity=std::clamp(rate+(.5+.5*steady)*dt*acceleration,-6.,6.);
            if(velocity*rate<=0) return 0;
            if(acceleration*velocity>=0) {
                // While a turn is accelerating the last interval's mean
                // trails the instantaneous speed. Allow half a sample of
                // follow-through. A deceleration immediately cancels it.
                const auto growing=std::min(.060,horizon);
                return velocity*(horizon+.5*dt)+std::clamp(.40*acceleration*growing*growing,-.12,.12);
            }
            const double span=std::min(horizon,-velocity/acceleration);
            return span*(velocity+.5*acceleration*span);
        }
    } panVelocity,tiltVelocity;
    bool filtered{};
    double captureDelay{},poseAge{},interval{};
    struct Axis {
        double gain{},pending{};
        double recent[4]{};
        unsigned unconfirmed{};
        static bool matches(double measured,double predicted) {
            return measured*predicted>0 &&
                std::abs(measured-predicted)<=.06*rad+.10*std::abs(predicted);
        }
        bool expected(double measured,double dt) const {
            if(std::abs(measured)<=2*rad) return true;
            // At low game rates the original stroke can age out of the
            // command queue while the camera is still braking. The same
            // fitted model must agree before and after that queue rolls.
            // Only a confirmed tail in the measured direction qualifies.
            if(!period && delay>=0 && coasting*measured>0 &&
               matches(measured,(1-decay)*(coasting+recent[delay]))) return true;
            if(period && dt && std::abs(measured-timedTravel(dt))<=.16*rad+.08*std::abs(measured))
                return true;
            // A long frame can drain a previously confirmed tail in one
            // update. Require the same direction and a close match to the
            // remaining travel, not just an arbitrary gain on the last packet.
            if(period && dt>=.04 && coasting*measured>0 &&
                std::abs(measured-(coasting+recent[0]))<=.12*rad+.08*std::abs(measured))
                return true;
            double burst=0.;
            for(double sent:recent) {
                if(sent*measured>0 && std::abs(measured)<=std::abs(sent)*2.5+.5*rad) return true;
                if(sent*measured>0) burst+=std::abs(sent);
            }
            // A long update can drain a whole smoothed turn, including
            // the tail of a stroke that has just reversed. Require an
            // actual command, matching motion on the preceding tick,
            // and a prediction from earlier intervals alone. A delayed
            // packet would need a different timing model.
            if(delay<=0 && dt>=.032 && previousMotion*measured>0 &&
               (burst>0 || measured*(pending+coasting)>0) &&
               elapsed.explains(dt,recent[0],measured,gain)) return true;
            // GW2 can apply several pending deltas in one camera tick.
            // Require matching direction and still outstanding travel.
            return measured*pending>0 && std::abs(measured)<=std::min(burst,std::abs(pending))*1.25+.5*rad;
        }
        // Match measured angular movement to the previous one to four
        // commands. Never send a calibration movement. Require two
        // consistent responses in the commanded direction before adapting.
        struct Fit {
            double cross{},energy{},observed{};
            unsigned matched{};
        } fits[4];
        bool calibrated{},responded{};
        // Unlike a delayed all-at-once move, a smoothed camera returns
        // part of the remaining angle on each game frame. Fit that
        // first-order response and mouse sensitivity together in radians.
        struct Response {
            double vv{},vu{},uu{},vy{},uy{},yy{},previous{};
            unsigned count{};
            bool fit(double measured,double requested,double& pole,double& ratio) {
                const auto v=previous;
                previous=measured;
                if(std::abs(v)+std::abs(requested)<.12*rad && std::abs(measured)<.05*rad) return false;
                vv=.89*vv+v*v; vu=.89*vu+v*requested; uu=.89*uu+requested*requested;
                vy=.89*vy+v*measured; uy=.89*uy+requested*measured; yy=.89*yy+measured*measured;
                const auto det=vv*uu-vu*vu;
                if(++count<6 || yy<1.5*rad*rad || uu<3*rad*rad || det<.022*vv*uu || det<1e-15) return false;
                const double a=(vy*uu-uy*vu)/det,b=(uy*vv-vy*vu)/det;
                if(a<-.03 || a>.95 || b<=0 || (yy-a*vy-b*uy)>.008*yy) return false;
                pole=std::max(a,0.);
                ratio=b/(1-pole);
                return ratio>=.30 && ratio<=2.40;
            }
        } responses[4];
        bool theater{};
        // A variable frame time changes the per-frame damping. Integrate
        // the delivered angle and requested counts over several turns and
        // estimate the remaining motion from the last measured step.
        // Use only the gain and average lag, never the estimated distance
        // as actual travel. All camera and input limits still apply.
        struct TravelFit {
            double input{},output{},xx{},xy{},xz{},yy{},yz{},zz{},tail{};
            unsigned count{};
            bool fit(double sent,double measured,double& ratio) {
                input=.985*input+sent;
                output=.985*output+measured;
                if(std::abs(sent)+std::abs(measured)<.08*rad) return false;
                xx=.96*xx+input*input;xy=.96*xy+input*output;
                xz=.96*xz+input*measured;yy=.96*yy+output*output;
                yz=.96*yz+output*measured;zz=.96*zz+measured*measured;
                // Solve output = ratio * input + tail * measured. A delayed
                // response has a negative coefficient on the latest step.
                const auto det=xx*zz-xz*xz;
                if(++count<32 || xx<625*rad*rad || yy<625*rad*rad ||
                    zz<5*rad*rad || det<.22*xx*zz) return false;
                ratio=(xy*zz-yz*xz)/det;
                tail=(yz*xx-xy*xz)/det;
                return ratio>=.30 && ratio<=2.40 && tail<=.05 && tail>=-6. &&
                    (yy-ratio*xy-tail*yz)<.012*yy;
            }
        } travel;
        CameraSmoothing elapsed;
        double period{},lastResponse{};
        double candidate{};
        unsigned matching{};
        // With the gain and packet delay established, a new damping
        // factor is observable when the preceding motion and queued
        // command differ. Require three consistent moving samples.
        void adapt(double step,double prior,double sent) {
            if(std::abs(step)<.03*rad || std::abs(prior-sent)<.5*rad) return;
            const double a=(step-sent)/(prior-sent);
            if(a<-.01 || a>.95 || std::abs(a-decay)<.03) {matching=0;return;}
            if(!matching || std::abs(a-candidate)>.025) {candidate=a;matching=1;return;}
            candidate+=(a-candidate)/++matching;
            if(matching>=3) {decay=std::max(0.,candidate);matching=0;}
        }
        double damp(double dt) const {
            if(elapsed.averaged && elapsed.clockDecay>=0.) return elapsed.clockDecay;
            return CameraSmoothing::remaining(dt,period,elapsed.linear);
        }
        double timedTravel(double dt) const {
            return (lastResponse+recent[0])*(1-damp(dt));
        }
        int delay=-1;
        double decay{},previousMotion{},coasting{},smoothedDelay{};
        // A delayed game tick and a smoothed response are different.
        // Fit the command delay together with sensitivity and damping.
        // Confirm every sample against that fit before treating any of
        // the outstanding angle as already moving inside the camera.
        // Check the cadence model even when the first few responses fit
        // a constant fraction per frame. A changing game cadence quickly
        // invalidates that fraction. All observations stay in radians.
        void refine(double dt,double measured) {
            const auto previous=elapsed.linear,averaged=elapsed.averaged;
            double ratio=0,tail=0;
            const auto fit=elapsed.measure(dt,recent[0],measured,ratio,tail);
            const bool strong=elapsed.count>=14 && elapsed.residual<.00005;
            // A few even frames can make the fixed response look much
            // slower than it is. Let a sustained time fit replace that
            // first guess. Once the period is established keep the
            // tighter limits on sensitivity changes.
            const bool consistent=!period && elapsed.count>=24 && elapsed.residual<.00060;
            const double drift=consistent ? 1.20 : strong ? (period?.25:.60) : .10;
            // Short, regularly spaced strokes can falsely resemble a
            // delayed camera. A sustained independent timing fit can
            // disprove that guess. Do not accept an early coincidence.
            if(fit && (delay==0 || consistent) &&
               (!period || (elapsed.count>=14 && previous==elapsed.linear &&
                             std::abs(elapsed.period-period)<=.35*period)) &&
               std::abs(ratio-1.)<drift && std::abs(gain*ratio)>=.02*rad &&
               std::abs(gain*ratio)<=.50*rad &&
               (elapsed.period!=period || averaged!=elapsed.averaged || std::abs(ratio-1.)>.015)) {
                delay=0;
                period=elapsed.period;
                gain*=ratio;
                for(auto& value:recent) value*=ratio;
                lastResponse=tail+measured-recent[0];
                elapsed.scale(ratio);
            } else {elapsed.linear=previous;elapsed.averaged=averaged;}
        }
        bool observed(double measured,double budget,double dt) {
            if(delay>=0 && dt) refine(dt,measured);
            if(delay<0 && dt) {
                double ratio=0,tail=0;
                if(elapsed.measure(dt,recent[0],measured,ratio,tail) &&
                   (!calibrated || std::abs(ratio-1.)<=.1) &&
                   std::abs(gain*ratio)>=.02*rad && std::abs(gain*ratio)<=.50*rad) {
                    calibrated=true;delay=0;period=elapsed.period;
                    elapsed.scale(ratio);
                    gain*=ratio;
                    for(auto& value:recent) value*=ratio;
                    lastResponse=tail+measured-recent[0];
                }
            }
            if(delay<0) {
                for(int i=0;i<(theater?4:3);++i) {
                    double pole=0,ratio=0;
                    if(!responses[i].fit(measured,recent[i],pole,ratio) ||
                       std::abs(gain*ratio)<.02*rad || std::abs(gain*ratio)>.50*rad ||
                       (calibrated && std::abs(ratio-1.)>.10)) continue;
                    calibrated=true;delay=i;decay=pole;
                    elapsed.scale(ratio);
                    gain*=ratio;
                    for(auto& value:recent) value*=ratio;
                    break;
                }
            }
            // A known mouse sensitivity says nothing about delivery
            // time. Keep fitting delay across a grip handoff, without
            // replacing an established sensitivity with a rough fit.
            if(delay<0 && !smoothedDelay) {
                double ratio=0;
                if(travel.fit(recent[0],measured,ratio) && std::abs(gain*ratio)>=.02*rad && std::abs(gain*ratio)<=.5*rad) {
                    if(!calibrated || std::abs(ratio-1.)<.10) smoothedDelay=1.-travel.tail;
                    if(!calibrated) {
                        gain*=ratio;
                        for(auto& value:recent) value*=ratio;
                        for(auto& fit:responses) fit={};
                        elapsed.scale(ratio);
                        calibrated=true;
                    }
                }
            }
            const double old=previousMotion;
            previousMotion=measured;
            if(delay<0) return false;
            if(period && dt) decay=damp(dt);
            else if(!period) adapt(measured,old,recent[delay]);
            const auto expected=period ? (1-decay)*(lastResponse+recent[delay]) : decay*old+(1-decay)*recent[delay];
            lastResponse=std::clamp(measured*decay/(1-decay),-1.66*budget,1.66*budget);
            double flight=0;
            for(int i=0;i<delay;++i) flight+=recent[i];
            // Do not accept an absent response. A lost or reversed packet
            // still goes through the conservative stall/disagreement guards.
            if(std::abs(measured)<.03*rad || !matches(measured,expected) || std::abs(flight)>budget)
                return false;
            coasting=lastResponse;
            pending=flight;
            responded=true;unconfirmed=0;
            return true;
        }
        void learn(double measured) {
            if(calibrated) return;
            int best=-1;
            double error=.003,scale=1.;
            for(int i=0;i<4;++i) {
                auto& f=fits[i];
                const double sent=recent[i];
                f.cross=f.cross*.8+measured*sent;
                f.energy=f.energy*.8+sent*sent;
                f.observed=f.observed*.8+measured*measured;
                if(std::abs(sent)<.35*rad || std::abs(measured)<.10*rad || measured*sent<=0) {
                    f.matched=0;
                    continue;
                }
                if(++f.matched<2) continue;
                const double ratio=f.cross/f.energy;
                const double residual=std::max(0.,1.-f.cross*f.cross/(f.energy*f.observed));
                if(residual>=error || ratio<.3 || ratio>2.4 ||
                   std::abs(gain*ratio)<.02*rad || std::abs(gain*ratio)>.50*rad) continue;
                best=i;error=residual;scale=ratio;
            }
            if(best<0) return;
            calibrated=true;
            if(std::abs(scale-1.)<.04) return;
            gain*=scale;
            for(auto& value:recent) value*=scale;
            // command() subtracts the current measurement next.
            pending=measured;
            for(int i=0;i<best;++i) pending+=recent[i];
            unconfirmed=0;
        }
        int command(double measured,double error,double limit,double budget,bool smoothed=false,double sourceDt=0.) {
            if(!smoothed) learn(measured);
            const auto priorTail=coasting;
            coasting=0;
            const bool confirmed=smoothed && observed(measured,budget,sourceDt);
            if(!confirmed) pending=std::clamp(pending+priorTail,-budget,budget);
            // A short correction during deceleration can oppose the
            // still-moving tail of the previous command for several ticks.
            // Credit actual matching motion against that prior direction
            // once. A silent or independently moving axis never qualifies.
            if(smoothed && responded && unconfirmed>=2 && pending*measured<0 &&
               std::abs(measured)>.035*rad && std::abs(measured)<1.5*rad && std::abs(pending)<3*rad) {
                const bool delayed=std::any_of(std::begin(recent),std::end(recent),
                    [&](double prior){return prior*measured>0 && std::abs(prior)>.12*rad;});
                if(delayed) {pending*=.5;unconfirmed=0;responded=false;}
            }
            // Allow a short queue, never integrate indefinitely. A move
            // opposite the command must not increase the prediction.
            if(!confirmed && pending*measured>0) {
                pending=std::copysign(std::max(0.,std::abs(pending)-std::abs(measured)),pending);
                if(std::abs(measured)>.03*rad) {
                    unconfirmed=0;
                    responded=true;
                    // A filtered GW2 camera distributes a turn over
                    // several samples. An old, unconsumed count must
                    // not survive a whole orbit as a permanent debt.
                    // Use measured travel to bound the remaining tail.
                    // Only shorten a prediction after positive feedback.
                    // An unresponsive or opposing camera still times out.
                    if(smoothed) {
                        const auto tail=std::abs(measured)*2.25;
                        const auto excess=std::max(0.,std::abs(pending)-tail);
                        pending-=std::copysign(excess*.46,pending);
                    }
                }
            }
            // A moving camera may have consumed fewer counts than sent.
            // Four silent feedback intervals later there is no longer a
            // command in flight. Retire the residual once, conditional on
            // actual movement. A stopped camera still hits the same limit.
            if(responded && std::abs(error)<.75*budget && std::abs(measured)<.03*rad &&
               !recent[0] && !recent[1] && !recent[2] && !recent[3]) {
                pending=0;
                unconfirmed=0;
                responded=false;
            }
            const double needed=error-.9*(pending+coasting);
            // The whole theater image follows a camera command. Bound the
            // first uncalibrated steps until the response model separates
            // sensitivity from counts still in flight.
            const double fraction=theater ? (confirmed?.55:.23):.78;
            const double delta=std::clamp(fraction*needed,-limit,limit);
            // Slow down before the outstanding queue reaches its safety
            // limit. At 30 Hz two otherwise valid steps can exhaust it.
            const double sign=std::copysign(1.,delta);
            double room=std::max(0.,std::min(budget-sign*pending,
                (confirmed && delay==0 ? 2.5:1.55)*budget-sign*(pending+coasting)));
            // A tick-based camera consumes a fixed fraction per call.
            // Apply the single-step limit during calibration or when a
            // longer update can deliver the whole outstanding movement.
            if(smoothed && delay<=0 && room>0 && (!calibrated || (period && elapsed.linear)))
                room=elapsed.headroom(sign,gain,room,1.5*budget);
            const int cap=std::min(48,int(room/std::abs(gain)));
            const int px=std::abs(needed)<.25*rad ? 0 : std::clamp(int(std::round(delta/gain)),-cap,cap);
            for(int i=3;i>0;--i) recent[i]=recent[i-1];
            recent[0]=px*gain;
            pending+=recent[0];
            // Duplicate display poses can retire a packet but cannot send
            // one. Count only independent steering opportunities here.
            if(std::abs(pending)<=.9*rad) unconfirmed=0;
            else if(limit>0 || !smoothed) ++unconfirmed;
            return px;
        }
    } x,y;
    uint64_t epoch{},seq{},lastAt{},fresh{},lastTick{};
    int64_t predicted{};
    double previousSeconds{},previousYaw{},previousPitch{},origin{},lastError{},maxError{},maxTilt{};
    unsigned commands{},samples{};
    bool ready{};
    static bool sane(double gain) {
        return std::abs(gain)>=.0001 && std::abs(gain)<=.009;
    }
    bool start(double anchor,double yaw,double pitch,double scaleX,double scaleY,
               uint64_t now,const HeadPoseSample& h) {
        *this={};
        if(!std::isfinite(anchor) || !std::isfinite(yaw) || !(std::abs(pitch)<pi/2) ||
           !sane(scaleX) || !sane(scaleY) || !h.valid || now<h.stamp || now-h.stamp>85) return false;
        ready=true;epoch=h.epoch;origin=anchor;
        previousYaw=yaw;previousPitch=pitch; x.gain=scaleX;y.gain=scaleY;
        fresh=lastAt=now;
        return true;
    }
    Motion fail(const char* why) {ready=false;return {0,0,why};}
    bool stalled() const {
        return x.unconfirmed>=7 || y.unconfirmed>=7 ||
            std::abs(x.pending)>14*rad || std::abs(y.pending)>12*rad;
    }
    bool expected(double dx,double dy,double dt) const {
        return std::abs(dx)<=22*rad && std::abs(dy)<=18*rad &&
            x.expected(dx,dt) && y.expected(dy,dt);
    }
    // The camera can still be turning for a reason of its own when the game
    // takes our button: carried along by a turn key, or in the tail of its
    // own smoothing. Stopping for that cost a release, a new press and 120
    // to 135 ms without a camera each time, 47 times in two sessions of
    // play. Leave such a tick out instead: nothing is sent and nothing is
    // learned from it. Motion that goes on is still a failure, at most
    // three ticks later, and a jump is one at once.
    unsigned foreign{};
    bool settling(double dx,double dy) {
        if(samples>4 || foreign>=3 || std::abs(dx)>22*rad || std::abs(dy)>18*rad) return false;
        ++foreign;
        return true;
    }
    Motion update(const HeadPoseSample& h,uint64_t now,uint32_t tick,double yaw,double pitch,
                  double anchor,double ageMs,double deskRate=0.,double seconds=0.,
                  SceneClock::Sample packet={},StereoFraming::Offset footprint={}) {
        if(!ready || !h.valid || h.epoch!=epoch || now<h.stamp || now-h.stamp>85 ||
           now<lastAt || now-lastAt>125) return fail("Head tracking interrupted");
        if(!(std::abs(wrap(anchor-origin))<.002) || !(ageMs>=0 && ageMs<=250))
            return fail("World view changed or too old");
        if(!tick || now-fresh>125 || !std::isfinite(yaw) || !(std::abs(pitch)<pi/2))
            return fail("Camera feedback lost");
        if(lastTick && uint32_t(tick-uint32_t(lastTick))>=0x80000000u) return fail("Camera clock reset");
        if(lastTick==tick || (now==lastAt && (!filtered || !seq))) return {};
        double sourceDt=seconds-previousSeconds;
        if(!(sourceDt>=.002 && sourceDt<=.085)) sourceDt=0;
        previousSeconds=seconds;
        // Track the game clock separately from the headset. When GW2
        // is faster than OpenXR, several camera updates can share a pose.
        if(filtered && sourceDt) interval=interval?interval+.12*(sourceDt-interval):sourceDt;
        if(filtered) {
            sceneClock.record(now,yaw,pitch);
            const auto steps=lastTick ? uint32_t(tick-uint32_t(lastTick)) : 1u;
            x.elapsed.clockDecay=y.elapsed.clockDecay=cadence.observe(sourceDt,steps);
        }
        if(seq==h.sequence) {
            // A fresh game tick can consume counts between two XR frames.
            // Advance the response model with a zero command. Never issue
            // motion or extend the lifetime of the last headset pose here.
            if(filtered && seq) {
                const auto dx=wrap(yaw-previousYaw), dy=pitch-previousPitch;
                if(!expected(dx,dy,sourceDt)) {
                    if(!settling(dx,dy)) return fail("Unexpected camera motion");
                    previousYaw=yaw;previousPitch=pitch;lastTick=tick;
                    return {0,0,nullptr,true};
                }
                x.command(dx,0,0,13.9*rad,true,sourceDt);
                y.command(dy,0,0,11.9*rad,true,sourceDt);
                previousYaw=yaw;previousPitch=pitch;lastTick=tick;
                if(stalled())
                    return fail("Camera stopped following");
            }
            return {};
        }
        if(seq && (h.sequence<seq || h.displayTimeNs<=predicted)) return fail("Headset clock reset");
        // GetTickCount64 can return the same value for two game frames.
        // Independent, monotonic XR timestamps distinguish those frames.
        double dt=std::min(.033,(now-lastAt)*.001);
        double poseDt=dt;
        if(filtered && seq) {
            const auto sampleDt=double(h.displayTimeNs-predicted)*1.e-9;
            if(sampleDt>=.003 && sampleDt<=.085) {
                poseDt=sampleDt;
                dt=std::clamp(.45*dt+.55*sampleDt,.006,.033);
            }
            else if(!dt) return {};
        }
        predicted=h.displayTimeNs;lastAt=fresh=now;seq=h.sequence;lastTick=tick;
        auto target=aim.target(h.orientation,predicted*1.e-9,wrap(yaw-origin),pitch,ageMs*.001,true);
        if(!target.valid) return fail("No reliable heading");
        const double framedYaw=wrap(double(h.yaw)+footprint.yaw-(yaw-origin));
        if(filtered && x.theater) {
            // Geometry needs the next cone of visible objects. In a
            // fixed theater that lead would visibly pan past a stop.
            target.yawError=framedYaw;
            target.pitch=h.pitch;
        } else if(filtered) {
            // Bound and smooth the lead as well. A completed packet can
            // reset the measured image age by 50-100 ms in a single tick.
            const double latency=std::min(.16,ageMs*.001);
            captureDelay=samples?captureDelay+(latency-captureDelay)*dt/(.14+dt):latency;
            const double elapsed=std::min(.035,.001*double(now-h.stamp));
            poseAge=samples ? poseAge+(elapsed-poseAge)*dt/(.14+dt) : elapsed;
            const double ahead=std::min(.140,.055+.85*captureDelay);
            const double rise=samples && poseDt>0 ? (h.pitch-vertical.last)/poseDt : h.pitchRate;
            const double secant=samples && poseDt>0 ? wrap(h.yaw-horizontal.last)/poseDt : h.yawRate;
            double lead=horizontal.lead(h.yaw,h.rateValid?poseDt:dt,samples==0,ahead,h.rateValid?h.yawRate:0.);
            double lift=vertical.lead(h.pitch,dt,samples==0,ahead,h.rateValid?h.pitchRate:0.);
            if(!sourceDt) interval=interval?interval+.12*(dt-interval):dt;
            double panTime=.024+.72*captureDelay;
            if(h.rateValid && interval>0 && (x.delay>=0 || x.smoothedDelay>0)) {
                const double travelSamples=x.period && x.elapsed.averaged ? std::max(1.,x.period/interval) :
                    x.period ? 1./(1.-x.damp(interval)) :
                    x.delay>=0 ? x.delay+1./(1.-x.decay) : x.smoothedDelay;
                const double lag=interval*(.25+travelSamples);
                // The input pose may have been acquired between game frames.
                // A reported scene starts at capture, after the game camera
                // was sampled for it. Include that frame of preparation.
                // GetTickCount64 can move in 16 ms steps. Filter its age
                // and ignore one timer quantum before adding any lead.
                // Only credit the extra pipeline time when a delivered
                // camera actually matches recent game feedback.
                const auto preparation=sceneClock.offset(now,packet);
                const auto budget=2*rad/std::max(1.,std::abs(secant));
                const double extra=std::min(budget,.5*std::max(0.,interval+poseAge-.016))+preparation;
                const double base=std::min(.21,lag+.90*captureDelay);
                const double horizon=std::min(.23,base+extra);
                // The XR clock continues between game ticks. Its shorter
                // rate filter identifies acceleration and braking sooner.
                // Old packets can miss an entire side of a fast pan.
                // Give only the source camera extra room for that delay.
                const double late=std::max(0.,captureDelay-.070);
                const double limit=std::min(38*rad,9*rad+(lag+extra+late)*std::min(5.,std::abs(secant)));
                lead=std::clamp(panVelocity.advance(secant,poseDt,h.yawRate,horizon),-limit,limit);
                lift=std::clamp(tiltVelocity.advance(rise,poseDt,h.pitchRate,horizon),-13*rad,13*rad);
                panTime=std::max(0.,base-interval+preparation);
            } else {panVelocity={};tiltVelocity={};}
            // Body motion changes the desk reference itself. Only aim the
            // game camera ahead of a confirmed turn. Preserve the measured
            // desk and XR pose used by the renderer and the input controller.
            // Mouse deltas describe travel across a game update. Center
            // their lead on that interval so we do not count it twice.
            const double pan=std::clamp(deskRate*std::max(0.,panTime-.5*interval),-20*rad,20*rad);
            // Choose the shorter route to the measured view before
            // adding prediction. A 170 degree error plus 20 degrees of
            // lead must not send the camera 170 degrees the other way.
            // Only a tie at float precision lets motion choose the side.
            const double aheadYaw=lead+pan;
            const double turn=std::abs(framedYaw)>=pi-1.e-6 && aheadYaw!=0. ?
                std::copysign(pi,aheadYaw):framedYaw;
            target.yawError=std::clamp(turn+aheadYaw,-pi,pi);
            target.pitch=h.pitch+lift;
        } else target.yawError=wrap(target.yawError+footprint.yaw);
        // Apply only to the game camera command. The XR pose, body
        // heading and velocity estimators all stay in their original axes.
        target.pitch+=footprint.pitch;
        const double dx=wrap(yaw-previousYaw), dy=pitch-previousPitch;
        previousYaw=yaw;previousPitch=pitch;
        if(!expected(dx,dy,sourceDt)) {
            if(!settling(dx,dy)) return fail("Unexpected camera motion");
            return {0,0,nullptr,true};
        }
        lastError=std::abs(framedYaw);
        maxError=std::max(maxError,lastError);
        maxTilt=std::max(maxTilt,std::abs(h.pitch-pitch));
        ++samples;
        // Theater pitch already includes the player's chosen angle and
        // has been bounded by DepthOrbitLook. The regular cone has its own limits.
        const double tilt=(y.theater ? std::clamp(double(h.pitch),-83*rad,83*rad) :
                                         std::clamp(target.pitch,-60*rad,55*rad))-pitch;
        // Faster correction is available only after positive feedback.
        // The one-step and total unacknowledged count limits still apply.
        const bool advancing=h.rateValid && h.yawRate*target.yawError>0 && std::abs(h.yawRate)>1.;
        const bool aligned=advancing && deskRate*target.yawError>0 && x.responded;
        const double rate=filtered && std::abs(target.yawError)>6*rad &&
            (x.responded || (x.calibrated && advancing)) ?
            (aligned && std::abs(target.yawError)>15*rad ? 570.:460.):250.;
        const int mx=x.command(dx,target.yawError,dt*rate*rad,13.9*rad,filtered,sourceDt);
        const int my=y.command(dy,tilt,dt*150*rad,11.9*rad,filtered,sourceDt);
        if(stalled())
            return fail("Camera stopped following");
        commands+=mx||my;
        return {mx,my};
    }
};
}
