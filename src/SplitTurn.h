#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vr {
// The mouse owns the view, one to one, on every frame of a right hold.
// This controller only makes the character's body follow it, the way a
// native right drag does. The game accepts a turn key, not an angle, so
// it turns at its own speed and in steps. Nothing here can move the view:
// a slow, coarse or blocked body never holds back or rewinds the player.
// There is deliberately no headset angle in this interface.
struct SplitTurn {
    static constexpr float rad=.017453292519943295f;
    static constexpr float whole=6.28318530718f;
    static float strokeAngle(int x,float degreesPerCount) noexcept {
        return -float(x)*std::clamp(degreesPerCount,.02f,.50f)*rad;
    }
    struct Step { int direction{}; bool following{}; float rate{}; };
    // Key to first visible turn, and the turning speed. Both depend on
    // the frame rate, the mount and the connection, so measure them.
    float lag=.070f,speed=120.f*rad;
    // Smoothed mouse speed, a forecast for the source camera only.
    float strokeRate{};
    int down{};
    bool blocked{};
private:
    int side{},strokeSide{};
    double pressed{},released{},responded{},began{},stamp{},retry{};
    float previous{},travelled{};
    bool answered{},armed{},clean{};
    double settled{};
    unsigned measured{},turnedBack{};
    // Travel of the shortest press the game answered. A slow frame rate
    // or a fast mount makes this much larger than one keyboard step.
    float tap=4.8f*rad,burst{};
    bool brief{};
    // Turning already requested but not yet visible in the measured body.
    float pending(double now) const noexcept {
        if(!side)return 0;
        const double end=down?now:released;
        return speed*float(std::max(0.,end-std::max(pressed,now-lag)));
    }
    void release(double now) noexcept {down=0;released=now;}
public:
    void halt() noexcept {down=0;strokeRate=0;side=strokeSide=0;blocked=answered=armed=brief=false;turnedBack=0;stamp=retry=settled=0;}
    // A new right hold lines the body up with the view, once. Afterwards
    // only the mouse asks for more. A skill, a mount or a cutscene can
    // turn the character by itself. Never wrestle the game over that.
    void engage() noexcept {armed=true;settled=0;}
    // Seconds are the monotonic frame clock. Angles are absolute.
    Step update(double now,float body,float view,bool permitted,float stroke) noexcept {
        if(!std::isfinite(now) || !std::isfinite(body) || !std::isfinite(view) || !std::isfinite(stroke)) {
            halt();return {};
        }
        const double gap=stamp?now-stamp:0;
        if(gap<0 || gap>.265)halt();
        const float dt=stamp?float(now-stamp):0.f;
        const float change=stamp?std::remainder(body-previous,whole):0.f;
        stamp=now;previous=body;
        if(dt>0) {
            const float amount=stroke/dt;
            const float keep=amount*strokeRate<0 ? .006f : std::abs(amount)<.5f*std::abs(strokeRate) ? .012f : .030f;
            strokeRate=std::clamp((strokeRate*keep+stroke)/(keep+dt),-6.f,6.f);
        }
        if(stroke) {
            engage();
            strokeSide=stroke>0?1:-1;
            turnedBack=0;
            // Fresh intent may try again after a stun or a cast.
            if(blocked && now>=retry-.34)blocked=false;
        }
        if(blocked && now>=retry)blocked=false;
        if(side && change*side>0)burst+=std::abs(change);
        if(brief && side && !down && now-released>=lag+.075) {
            tap+=.5f*(std::clamp(burst,2.f*rad,20.f*rad)-tap);
            brief=false;
        }
        if(side && change*side>.05f*rad) {
            if(down && !answered) {
                // Only a press from rest has an unambiguous first answer.
                if(clean) {
                    const float share=std::max(.30f,1.f/float(++measured));
                    lag+=share*(std::clamp(float(now-pressed)-.35f*dt,.012f,.230f)-lag);
                }
                answered=true;travelled=0;began=now;
            } else if(down) {
                travelled+=std::abs(change);
                const double held=now-began;
                if(held>.11)speed+=.30f*(std::clamp(travelled/float(held),40.f*rad,200.f*rad)-speed);
            }
            responded=now;
        }
        if(!permitted || !armed) {
            if(down)release(now);
            return {0,following(now),strokeRate};
        }
        float error=std::remainder(view-body,whole);
        // Half way round, either direction is right. Keep the one chosen.
        const int prefer=down?down:strokeSide;
        if(prefer && std::abs(error)>150.f*rad && error*prefer<0)error+=whole*prefer;
        const float left=error-side*pending(now);
        if(down) {
            // A blocked character must stop turning, but the view does not.
            if(now-std::max(pressed,responded)>.30) {
                release(now);blocked=true;retry=now+.50;
            } else if(now-pressed>=.040-1e-6 && left*down<=std::max(.8f*rad,.5f*speed*dt))
                {release(now);brief=clean && now-pressed<.040+1.5*dt;}
        } else if(!blocked) {
            const int want=left>0?1:-1;
            // The body turns in steps of several degrees. Accept the
            // remainder instead of twitching the character back and forth.
            const bool back=side && want!=side && want!=strokeSide;
            const float needed=back ? std::max(7.f*rad,.85f*tap) : std::max(2.4f*rad,.53f*tap);
            const bool landed=!side || now-released>=lag+.075;
            const bool sure=landed || (std::abs(left)>6.f*rad && (want==side || want==strokeSide));
            if(std::abs(left)>needed && sure && back && ++turnedBack>2)armed=false;
            else if(std::abs(left)>needed && sure) {
                clean=landed;brief=false;burst=0;
                down=side=want;pressed=now;answered=false;travelled=0;
            }
            if(down || !landed || std::abs(left)>needed)settled=now;
            else if(!settled)settled=now;
            else if(now-settled>.25)armed=false;
        }
        return {down,following(now),strokeRate};
    }
    bool following(double now) const noexcept {
        return down!=0 || (side && now-released<=lag+.12);
    }
};

// Aggregate one grip, keeping coordinates only until the next sample.
// The path is resolved along the avatar's initial right/forward axes.
// Report the excursion too, so a turn that returns to zero stays visible.
struct GripTrace {
    float start{},lastX{},lastZ{};
    float firstLook{},firstCone{},headChange{},cameraChange{},maxLateral{};
    float lateral{},forward{},maxForward{},bodySpan{},gazeSpan{},cameraSpan{},sumError{},peakError{};
    unsigned count{},turnSamples{};
    float bodyError{},lastBodyError{},peakScene{},leastCentre{1.f};
    unsigned measured{},below95{},oldest{};
    void view(float angle,float centre,unsigned ageMs) noexcept {
        if(!(angle>=0.f && angle<=3.141593f && centre>=0.f && centre<=1.f)) return;
        peakScene=std::max(peakScene,angle);
        leastCentre=std::min(leastCentre,centre);
        oldest=std::max(oldest,ageMs);
        below95+=centre<.95f;
        ++measured;
    }
    void put(float x,float z,float body,float gaze,float camera,float desk,bool steering) noexcept {
        if(!std::isfinite(x) || !std::isfinite(z) || !std::isfinite(body) ||
           !std::isfinite(gaze) || !std::isfinite(camera) || !std::isfinite(desk)) return;
        if(!count) {start=body;lastX=x;lastZ=z;firstLook=gaze;firstCone=camera-desk;}
        auto wrap=[](float v){return std::abs(std::remainder(v,6.28318530718f));};
        const float dx=x-lastX,dz=z-lastZ;
        if(dx*dx+dz*dz<4.f) {
            lateral+=dx*std::cos(start)+dz*std::sin(start);
            forward+=dz*std::cos(start)-dx*std::sin(start);
            maxForward=std::max(maxForward,std::abs(forward));
            maxLateral=std::max(maxLateral,std::abs(lateral));
        }
        lastX=x;lastZ=z;
        bodySpan=std::max(bodySpan,wrap(body-start));
        lastBodyError=wrap(body-desk);
        bodyError=std::max(bodyError,lastBodyError);
        headChange=std::max(headChange,wrap(gaze-firstLook));
        cameraChange=std::max(cameraChange,wrap(camera-desk-firstCone));
        gazeSpan=std::max(gazeSpan,wrap(gaze));
        cameraSpan=std::max(cameraSpan,wrap(camera-desk));
        const auto error=wrap(desk+gaze-camera);
        sumError+=error;peakError=std::max(peakError,error);
        ++count;if(steering) ++turnSamples;
    }
};
} // namespace vr
