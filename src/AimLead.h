#pragma once
#include "PointerRig.h"
#include "LiveSwitch.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace vr {
namespace switches {
// Kept here, not in LiveSwitch.h, so that two areas adding a switch in the
// same round do not meet in one line. "Ground skill aim: Automatic" makes
// the pointer's pixel for the camera one game frame ahead while the camera
// moves. Off: for the last camera reported, as before this switch. The
// menu's other choices are not touched by it.
inline LiveSwitch aimAhead{"aim-ahead"};
}
// The ring is projected into the last camera the game reported. The game
// may resolve a cast with the next one. Carry the reported camera ahead at
// its own speed. Position, front and up only, its matrices stay behind.
class AimLead {
    using Camera=good_render::Camera;
    struct Turn {float axis[3]{},angle{};};
    Camera last_{};
    Turn turn_{};
    float shift_[3]{},distance_{};
    double lastMs_{},sampleMs_{},interval_{};
    uint64_t generation_{};
    unsigned repeats_{},frames_{};
    std::array<float,8> gaps_{};
    bool moving_{};
    static constexpr float rad=.01745329252f;
    static void cross(const float* a,const float* b,float* out) noexcept {
        out[0]=a[1]*b[2]-a[2]*b[1];out[1]=a[2]*b[0]-a[0]*b[2];out[2]=a[0]*b[1]-a[1]*b[0];
    }
    static Turn between(const Camera& a,const Camera& b) noexcept {
        float ra[3],rb[3];
        cross(a.up,a.front,ra);cross(b.up,b.front,rb);
        const float* from[]{ra,a.up,a.front};
        const float* to[]{rb,b.up,b.front};
        // The sum of from x to over a turned basis is twice the sine of
        // the angle along its axis, and the sum of the dots its cosine.
        float s[3]{},dots=0;
        for(int k=0;k<3;++k) {
            float c[3];
            cross(from[k],to[k],c);
            for(int i=0;i<3;++i) {s[i]+=.5f*c[i];dots+=from[k][i]*to[k][i];}
        }
        const float sine=std::hypot(s[0],s[1],s[2]);
        Turn t{};
        if(!(sine>1e-7f))return t;
        t.angle=std::atan2(sine,.5f*(dots-1));
        for(int i=0;i<3;++i)t.axis[i]=s[i]/sine;
        return t;
    }
    static void rotate(const Turn& t,float angle,float* v) noexcept {
        const float s=std::sin(angle),c=std::cos(angle);
        float side[3];
        cross(t.axis,v,side);
        const float along=(t.axis[0]*v[0]+t.axis[1]*v[1]+t.axis[2]*v[2])*(1-c);
        float out[3];
        for(int i=0;i<3;++i)out[i]=v[i]*c+side[i]*s+t.axis[i]*along;
        const float n=std::hypot(out[0],out[1],out[2]);
        for(int i=0;i<3;++i)v[i]=out[i]/n;
    }
    static bool same(const Camera& a,const Camera& b) noexcept {
        return std::equal(a.position,a.position+3,b.position) &&
            std::equal(a.front,a.front+3,b.front) && std::equal(a.up,a.up+3,b.up);
    }
public:
    void reset() noexcept {*this={};}
    // The menu's choice in game frames: 0 Automatic, 1, 2, 3 Off. The game
    // resolves a cast no sooner than with its next camera, and the pixel is
    // made for the last one reported, so none is never the best: with our
    // own drag let go at the key the camera still glides on by 0.5 to 2.1
    // of its last step until then (AimLeadTests), and one step ahead is
    // nearer to every case of that than standing still.
    static unsigned frames(unsigned choice,bool automatic) noexcept {
        return choice==3 ? 0 : choice ? std::min(choice,2u) : automatic ? 1u : 0u;
    }
    // The same in parts of a game frame. One whole frame was too much in the
    // game: the pixel was made 40 ms ahead and 18 would have been right, with
    // frames of 36 ms. Automatic takes what the casts themselves have taught
    // (CastDrift::Learned), half a frame until then.
    static double share(unsigned choice,bool automatic,double learned) noexcept {
        return choice==3 ? 0 : choice ? std::min(choice,2u) : automatic ? learned : 0;
    }
    // Once per game frame.
    void sample(double ms,const Camera& now,uint64_t generation) noexcept {
        if(!frames_ || generation!=generation_ || !(ms>sampleMs_) || ms-sampleMs_>250) {
            reset();
            last_=now;lastMs_=sampleMs_=ms;generation_=generation;frames_=1;
            return;
        }
        gaps_[(frames_-1)%gaps_.size()]=float(ms-sampleMs_);
        ++frames_;
        sampleMs_=ms;
        if(same(now,last_)) {++repeats_;return;}
        interval_=ms-lastMs_;
        turn_=between(last_,now);
        for(int i=0;i<3;++i)shift_[i]=now.position[i]-last_.position[i];
        distance_=std::hypot(shift_[0],shift_[1],shift_[2]);
        // A long gap, a cut and a camera at rest have no useful speed. The
        // camera rides up to 14 m behind the player, so a turn moves it far.
        // In a crowd a new camera is reported only ten times a second: at 90
        // ms this limit switched the lead off there altogether.
        moving_=interval_<=slowest && turn_.angle<=12*rad && distance_<=3 &&
            (turn_.angle>=.02f*rad || distance_>=.005f);
        last_=now;lastMs_=ms;repeats_=0;
    }
    double frameMs() const noexcept {
        const auto n=std::min<size_t>(gaps_.size(),frames_?frames_-1:0);
        if(!n)return 0;
        auto sorted=gaps_;
        std::nth_element(sorted.begin(),sorted.begin()+n/2,sorted.begin()+n);
        return sorted[n/2];
    }
    // The camera has stopped turning: its last step was next to nothing, or
    // it has been repeated for longer than its reports usually take. A walk
    // still moves it; lead() then carries that part ahead.
    bool rests() const noexcept {
        if(frames_<2)return false;
        return turn_.angle<=.03f*rad || (repeats_ && age()>=1.25*interval_);
    }
    // Two reports further apart than this teach no speed.
    static constexpr double slowest=180;
    // How long the camera has been reported unchanged.
    double age() const noexcept {return repeats_?sampleMs_-lastMs_:0;}
    // The reported camera is as old as it has been repeated, and the game
    // is `frames` of its own frames further on when it resolves the cast.
    // Reports that come less often than game frames (a crowd) repeat as a
    // rule: inside three quarters of their usual distance the camera is
    // still under way and gets both. A report that is due or a little late
    // can be a late one or a camera that has just stopped: its age alone,
    // half the error in either case (a whole frame on top put the pixel two
    // steps past a camera that stood). Later than that it has stopped.
    double lead(double frames) const noexcept {
        if(!(frames>0))return 0;
        if(!repeats_)return frames*frameMs();
        const double old=age();
        return old<.75*interval_ ? old+frames*frameMs() : old<1.25*interval_ ? old : 0;
    }
    // One limit for turn and travel. On its orbit the camera keeps the
    // player in view only if both stay in step.
    float steps(double leadMs) const noexcept {
        if(!(leadMs>0) || !moving_)return 0;
        return std::min({float(leadMs/interval_),turn_.angle>0?6*rad/turn_.angle:10.f,
                         distance_>0?1.5f/distance_:10.f});
    }
    // What at() really makes of a lead, in ms, for the log and the learning.
    double applied(double leadMs) const noexcept {return steps(leadMs)*interval_;}
    Camera at(double leadMs) const noexcept {
        auto out=last_;
        const float k=steps(leadMs);
        if(!(k>0))return out;
        const float angle=turn_.angle*k;
        rotate(turn_,angle,out.front);rotate(turn_,angle,out.up);
        for(int i=0;i<3;++i)out.position[i]+=shift_[i]*k;
        return out;
    }
};

// What the pixel of a cast was made with. Kept in memory for one or two
// frames, never written anywhere.
struct CastView {
    unsigned id{};
    PointerCamera source{};
    float local[3]{}; // the aimed point in that camera, in metres
};
// How far the aimed point would move if the game used one of the next two
// cameras instead. Sizes a delay in real play without knowing its cause.
class CastDrift {
    static constexpr size_t kept=64;
    CastView cast_{};
    unsigned seen_{},next_{};
    double since_{},stepAt_{};
    float front_[3]{},step_{},way_[3]{},castWay_[3]{},stepMs_{},rate_{},ahead_{},castAhead_{};
    float age_{},castAge_{},frame_{},castFrame_{},from_{};
    double fromAt_{},target_{};
    bool known_{},turned_{},owed_{};
    // What the cast teaches: the lead that would have met the camera at the
    // moment aimed for, between the report `from_` and the one `to` at `ms`.
    void learn(float to,double ms) noexcept {
        owed_=false;
        const double part=ms>fromAt_?std::clamp((target_-fromAt_)/(ms-fromAt_),0.,1.):0;
        learned.add((castAhead_-castAge_+from_+float(part)*(to-from_))/castFrame_);
    }
    static float between(const float* a,const float* b) noexcept {
        float d=0;
        for(int i=0;i<3;++i)d+=(a[i]-b[i])*(a[i]-b[i]);
        return 2*57.2957795f*std::asin(std::min(1.f,.5f*std::sqrt(d)));
    }
public:
    // Casts made while the camera turned, apart from the rest: how far it
    // turned in the frame before the key, and how far the camera the pixel
    // was made for is from the next two. Says in the game how many frames
    // the pixel is behind and whether the camera slows down after the key.
    static constexpr float turning=.15f;
    struct Lag {
        std::array<float,kept> metres{},degrees{};
        unsigned count{};
        float peakMetres{},peakDegrees{};
        void add(float m,float d) noexcept {
            metres[count%kept]=m;degrees[count%kept]=d;++count;
            peakMetres=std::max(peakMetres,m);peakDegrees=std::max(peakDegrees,d);
        }
        float median(std::array<float,kept> v) const noexcept {
            const auto n=std::min<size_t>(kept,count);
            if(!n)return 0;
            std::nth_element(v.begin(),v.begin()+n/2,v.begin()+n);
            return v[n/2];
        }
    } lag[2],before,turn[2];
    // For the casts made while it turned, in milliseconds of the turn before
    // the key: how much further ahead the pixel's camera would have had to
    // be to meet the next camera and the one after (below zero: it was too
    // far ahead), and how far ahead it was made. need + made is the lead
    // that would have been right, whatever the lead in use.
    Lag need[2],made;
    // The lead that would have been right, cast by cast, in parts of a game
    // frame on top of the age of the camera report: the one that meets the
    // camera half a game frame after the first frame that follows the key,
    // because no log says whether the game resolves the cast in that frame
    // or the next. Where the camera then was is read between the two reports
    // on either side of that moment, each taken at the time it was first
    // heard: in a crowd a report comes only every second or third frame, and
    // "the first two reports after the key" were then one camera twice, or
    // two cameras several frames apart. A camera that is not heard of again
    // for 200 ms stood. The middle one of the last nine, so one wild cast
    // moves nothing, and two entries of the starting value until five casts
    // are in.
    struct Learned {
        static constexpr size_t kept=9;
        static constexpr float start=.5f,most=2;
        std::array<float,kept> share{};
        unsigned count{};
        void add(float s) noexcept {share[count%kept]=std::clamp(s,0.f,most);++count;}
        float value() const noexcept {
            std::array<float,kept+2> v{};
            size_t n=std::min<size_t>(kept,count);
            std::copy_n(share.begin(),n,v.begin());
            if(count<5) {v[n++]=start;v[n++]=start;}
            std::sort(v.begin(),v.begin()+n);
            return n%2 ? v[n/2] : .5f*(v[n/2-1]+v[n/2]);
        }
    } learned;
    // Figures from here on only, for a before and after in one session. A
    // cast already counted stays counted, and what was learned stays.
    void restart() noexcept {const auto seen=seen_;const auto keep=learned;*this={};seen_=seen;learned=keep;next_=2;}
    // Once per game frame, with the camera as reported: the lead really
    // applied to this frame's pixel, how much of it was the report's age,
    // and the game's frame time.
    void sample(const CastView& cast,const good_render::Camera& camera,double ms,double leadMs=0,
                double ageMs=0,double frameMs=0) noexcept {
        // The last step that moved: a report can repeat a camera.
        const float swing=known_?between(front_,camera.front):0;
        const float step=swing>0?swing:step_;
        if(cast.id!=seen_) {
            seen_=cast.id;cast_=cast;next_=0;since_=ms;owed_=false;if(!(cast_.local[2]>0))next_=2;
            // Up to the report before this one: this one may already be the
            // frame that took the key.
            turned_=next_<2 && step_>=turning;
            if(turned_) {
                before.add(0,step_);
                // The field under the key was made a frame ago, with that lead.
                rate_=stepMs_>0 && stepMs_<=float(AimLead::slowest)?step_/stepMs_:0;castAhead_=ahead_;
                castAge_=age_;castFrame_=frame_;
                std::copy_n(way_,3,castWay_);
            }
        }
        // A report that only repeats a camera stands for the moment that
        // camera was first heard of.
        const double heard=swing>0 || !known_?ms:stepAt_;
        ahead_=float(leadMs);age_=float(ageMs);frame_=float(frameMs);
        if(swing>0 || !known_) {
            if(known_) {for(int i=0;i<3;++i)way_[i]=camera.front[i]-front_[i];stepMs_=float(ms-stepAt_);}
            stepAt_=ms;
            std::copy_n(camera.front,3,front_);known_=true;
        }
        step_=step;
        if(!seen_ || (next_>=2 && !owed_))return;
        if(ms-since_>200) {
            if(owed_)learn(from_,ms);
            next_=2;return;
        }
        const auto world=[&](const float* position,const float* front,const float* up,float* out) {
            const float right[]{up[1]*front[2]-up[2]*front[1],up[2]*front[0]-up[0]*front[2],up[0]*front[1]-up[1]*front[0]};
            for(int i=0;i<3;++i)
                out[i]=position[i]+cast_.local[0]*right[i]+cast_.local[1]*up[i]+cast_.local[2]*front[i];
        };
        const auto& s=cast_.source;
        float now[3],then[3],origin[3]{},moved[3];
        for(int i=0;i<3;++i)moved[i]=camera.position[i]-s.position[i];
        world(origin,s.front,s.up,then);world(moved,camera.front,camera.up,now);
        float turned=0;
        for(int i=0;i<3;++i)turned+=(camera.front[i]-s.front[i])*(camera.front[i]-s.front[i]);
        const float metres=std::hypot(now[0]-then[0],now[1]-then[1],now[2]-then[2]);
        const float degrees=2*57.2957795f*std::asin(std::min(1.f,.5f*std::sqrt(turned)));
        float short_=0;
        if(turned_ && rate_>0) {
            float along=0;
            for(int i=0;i<3;++i)along+=(camera.front[i]-s.front[i])*castWay_[i];
            short_=(along<0?-degrees:degrees)/rate_;
            if(!next_) {
                owed_=castFrame_>0;
                from_=short_;fromAt_=heard;target_=ms+.5*castFrame_;
            } else if(owed_ && swing>0) {
                if(ms>target_)learn(short_,ms);
                else {from_=short_;fromAt_=ms;}
            }
        }
        if(next_>=2)return;
        if(turned_) {
            turn[next_].add(metres,degrees);
            if(rate_>0) {
                need[next_].add(short_,0);
                if(!next_)made.add(castAhead_,0);
            }
        }
        lag[next_++].add(metres,degrees);
    }
};
} // namespace vr
