#pragma once
#include "PartAnchor.h"
#include "LiveSwitch.h"

namespace vr {
inline LiveSwitch seatStride{"seat-stride"};

// The game can publish the same avatar coordinate for two changing
// poses. Estimate only the common horizontal translation *relative* to
// the reported feet. Never integrate world velocity, use an eye pose,
// or point to a game buffer here.
class Stride {
public:
    using Point=scenery::Point;
    struct Vote {
        std::array<Point,24> part{};
        unsigned count{};
        static float middle(float* v,unsigned n) noexcept {
            std::nth_element(v,v+n/2,v+n);
            if(n&1) return v[n/2];
            return .5f*(v[n/2]+*std::max_element(v,v+n/2));
        }
        // Match the same registers between verified versions of one draw.
        // Taking differences before medians avoids changing which hand
        // represents the centre of the body as the gait changes.
        void compare(const PartAnchor& a,const uint8_t* before,const PartAnchor& b,const uint8_t* now,
                     unsigned bytes,unsigned first) noexcept {
            if(count==part.size()) return;
            Point here,there;
            const auto key=b.find(now,bytes,first,here);
            if(!key || !a.at(before,bytes/16,key,there)) return;
            const unsigned rows=std::min(bytes/16,PartAnchor::maxRows),columns=(key-1)&1;
            float x[16],z[16];
            unsigned n=0;
            for(unsigned r=(key-1)/2; r+3<=rows && n<std::size(x);) {
                const unsigned slot=2*r+1+columns;
                if(!b.at(now,rows,slot,here) || !a.at(before,rows,slot,there)) {++r;continue;}
                r+=3+columns;
                if(here.x*here.x+here.z*here.z>1.44f || there.x*there.x+there.z*there.z>1.44f) continue;
                x[n]=here.x-there.x;z[n++]=here.z-there.z;
            }
            if(n>=3) part[count++]={middle(x,n),0,middle(z,n)};
        }
        Point consensus(unsigned& agreed) const noexcept {
            agreed=0;
            if(!count) return {};
            float x[24],z[24];
            for(unsigned i=0;i<count;++i) {x[i]=part[i].x;z[i]=part[i].z;}
            const Point delta={middle(x,count),0,middle(z,count)};
            for(unsigned i=0;i<count;++i) agreed+=scenery::nearPoint(delta,part[i],.055f);
            return delta;
        }
    };
    struct Sample {
        Point feet{},step{},delta{},offset{},axis{},camera{},pivot{};
        unsigned candidates{},votes{},agreed{},game{};
        float gap{},age{},confidence{};
    };
private:
    Point axis_{},phase_{};
    float elapsed_{};
    // Some rows retain a prior packet. They keep its correction as well.
    // A stamp is valid only for a game frame the display actually used.
    struct Stamp {unsigned game{};Point sample{},corrected{};};
    std::array<Stamp,24> stamps_{};
    unsigned serial_{};
public:
    bool active() const noexcept {return axis_.norm2()>.9f && elapsed_<85;}
    Point recorded(unsigned game,Point feet) const noexcept {
        if(game) for(const auto& s:stamps_) if(s.game==game && scenery::nearPoint(s.sample,feet,.6f))
            return s.corrected;
        return feet;
    }
    // Rotate the old arm into the new camera. The horizontal remainder
    // is avatar motion plus any real changes in zoom or collision.
    static bool residual(const good_render::Camera& before,Point oldFeet,
                         const good_render::Camera& now,Point feet,Point& out) noexcept {
        float p[3],q[3];oldFeet.write(p);feet.write(q);
        const auto a=OrbitSample::read(before.position,before.front,p);
        const auto b=OrbitSample::read(now.position,now.front,q);
        if(!a.valid || !b.valid || a.reach<1 || b.reach<1)return false;
        const auto view=scenery::Rigid::from(now);
        const auto d=view.p+view.z*a.reach-view.x*a.side-feet;
        out={d.x,0,d.z};
        return out.norm2()<.5f*.5f;
    }
    void next(Sample& s,const Vote& votes,Point step,float ms,bool reliable,bool use) noexcept {
        step.y=0;
        s.step=step;s.gap=ms;s.votes=votes.count;
        s.delta=votes.consensus(s.agreed);
        if(!(ms>0 && ms<=100 && step.norm2()<1.6f*1.6f)) {*this={};return;}
        const float advance=std::sqrt(step.norm2());
        if(advance>.025f) {
            const Point dir=step*(1.f/advance);
            if(axis_.dot(dir)<.55f) phase_={};
            axis_=dir;elapsed_=0;
        } else elapsed_+=ms;
        s.axis=axis_;s.age=elapsed_;
        const float joint=s.delta.dot(axis_);
        const float camera=s.camera.dot(axis_);
        const auto aside=s.camera-axis_*camera;
        const bool moving=elapsed_<70 && axis_.norm2()>.9f;
        const bool proof=moving && votes.count>=2 && s.delta.norm2()<.5f*.5f;
        const bool agree=proof && s.agreed>=2 && 2*s.agreed>=s.votes;
        // Camera and parts have independent failure modes. A wheel or a
        // wall can travel along the very same axis. Never take that for a
        // stride without evidence from the actual bones.
        const bool cameraOnly=std::abs(camera)>.035f && std::abs(joint)<.012f;
        const bool unanimous=agree && s.agreed==s.votes;
        const float old=phase_.dot(axis_);
        const bool consistent=proof && reliable && !cameraOnly && aside.norm2()<.12f*.12f;
        // A delayed position report can contain two strides at once.
        // Only let an unusually large residual *pay back* an existing
        // lead, never initiate one. Require two parts and the camera.
        const bool payback=consistent && advance>.5f && old>.06f && s.agreed>=2 &&
            camera<-.39f && camera>-.50f && std::abs(camera-joint)<.065f;
        const bool direct=payback || (consistent && std::abs(camera)<.43f &&
            std::abs(camera-joint)<(unanimous?.045f:.15f));
        if(direct || agree) {
            float change=direct?camera+.15f*std::clamp(joint-camera,-.08f,.08f):joint;
            if(std::abs(change)<.015f || (!payback && std::abs(change)>.43f))change=0;
            // Centre decay on the interval. Otherwise a long frame
            // attenuates the entire old lead before repaying it.
            // A first observation has no older phase to decay.
            const float half=.5f*change;
            const float x=old==0 ? change : (old+half)*std::exp(-ms/130.f)+half;
            phase_=axis_*std::clamp(x,-.35f,.35f);
            s.confidence=direct?2.f:1.f;
        } else {
            // A missing palette during a stride is not a stop. A fast
            // return here would manufacture a jump of its own.
            phase_=phase_*std::exp(-ms/(moving?130.f:60.f));
        }
        if(phase_.norm2()<1.e-6f) phase_={};
        s.offset=phase_;
        if(use && s.game)stamps_[serial_++%stamps_.size()]={s.game,s.feet,s.feet+s.offset};
    }
};
} // namespace vr
