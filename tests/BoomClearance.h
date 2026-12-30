#pragma once
#include "WalkAnchor.h"
#include <array>
#include <cstdint>

namespace vr {

// Test the requested boom, even while using a shorter one. Casting from
// the avatar outwards finds the near face of a thick wall and avoids
// repeatedly extending into it as soon as the avatar is visible again.
struct BoomRay {
    static constexpr unsigned side=65;
    static constexpr float xSlope=.95f,ySlope=.34f;
    static constexpr float start=1.8f;
    static constexpr float clearance=.70f;
    float pivot[3]{},axis[3]{},length{};
    Eye eye{};

    static BoomRay from(const good_render::Camera& scene,const WalkObserver& requested) noexcept {
        if(!requested.valid) return {};
        BoomRay ray;
        for(int k=0;k<3;++k) {
            ray.pivot[k]=requested.avatar[k]+(k==1?1.65f:0.f);
            ray.axis[k]=requested.pos[k]-ray.pivot[k];
        }
        auto& f=ray.axis;
        ray.length=std::hypot(f[0],f[1],f[2]);
        if(!(ray.length>start+clearance && ray.length<36.f)) return {};
        for(float& v:f) v/=ray.length;
        const float flat=std::hypot(f[0],f[2]);
        if(!(flat>.05f)) return {};
        WalkObserver cast;
        cast.valid=true;
        float origin[3]{};
        for(int k=0;k<3;++k) {
            origin[k]=ray.pivot[k]+start*f[k];cast.forward[k]=f[k];
            cast.up[k]=k==1?flat:-f[k]*f[1]/flat;
        }
        // The probe has no dependence on a particular headset's IPD,
        // view tangents or look direction. Include adjacent bearings so
        // a turn can still use an earlier result without another GPU wait.
        ray.eye.left=-xSlope;ray.eye.right=xSlope;
        ray.eye.down=-ySlope;ray.eye.up=ySlope;
        if(!cast.place(scene,origin) || !cast.apply(scene,ray.eye)) return {};
        return ray;
    }
    bool matches(const BoomRay& next) const noexcept {
        float dot=0,distance=0;
        for(int k=0;k<3;++k) {
            dot+=axis[k]*next.axis[k];
            float d=next.pivot[k]-pivot[k];
            distance+=d*d;
        }
        return dot>.86f && distance<4.f && length>0 && next.length>0;
    }

    bool shorten(const good_render::Camera& scene,float reach,WalkObserver& out) const noexcept {
        if(!(reach>=start && reach<length)) return false;
        float position[3]{};
        for(int k=0;k<3;++k) position[k]=pivot[k]+reach*axis[k];
        return out.place(scene,position,80.f);
    }
};

// Recover a small local point cloud. Test only the tube around the
// requested path, never the minimum depth across the whole fan.
class BoomField {
    struct Point {float xyz[3];};
    std::array<Point,BoomRay::side*BoomRay::side> points_{};
    BoomRay source_{};
    unsigned count_{};
    uint64_t at_{};
public:
    void clear() noexcept {source_={};at_=0;count_=0;}
    bool read(const BoomRay& ray,const void* bytes,unsigned pitch,uint64_t at) noexcept {
        clear();
        constexpr auto n=BoomRay::side;
        const float* f=ray.axis;
        float flat=std::hypot(f[0],f[2]);
        if(!bytes || pitch<n*sizeof(float) || !at || !(ray.length>0 && flat>.05f)) return false;
        const float right[]{f[2]/flat,0,-f[0]/flat};
        const float up[]{-f[0]*f[1]/flat,flat,-f[2]*f[1]/flat};
        const auto* row=static_cast<const unsigned char*>(bytes);
        for(unsigned y=0;y<n;++y,row+=pitch) {
            const float v=(1.f-2.f*(y+.5f)/n)*BoomRay::ySlope;
            for(unsigned x=0;x<n;++x) {
                float depth{};
                std::memcpy(&depth,row+x*sizeof(float),sizeof(float));
                if(!(depth>=0 && depth<=1)) {clear();return false;}
                if(depth<=.002f) continue;
                const float u=(2.f*(x+.5f)/n-1.f)*BoomRay::xSlope;
                const float z=.08f/depth;
                auto& p=points_[count_++];
                for(int i=0;i<3;++i)
                    p.xyz[i]=(BoomRay::start+z)*f[i]+z*(u*right[i]+v*up[i]);
            }
        }
        source_=ray;at_=at;
        return true;
    }
    uint64_t stamp() const noexcept {return at_;}
    // Bound a small horizontal turn around a SHORTENED arm. The depth
    // probe already covers neighbouring headings. Retain the original
    // seat distance and use only room proved by its current point field.
    // The reference and both presentation eyes share this one budget.
    float turnArc(const BoomRay& ray,float seated,uint64_t now) const noexcept {
        if(!at_ || now<at_ || now-at_>165 || count_<5 || !source_.matches(ray) ||
           !(seated>3.f && seated<ray.length)) return 0;
        float offset[3],motion2=0,cosine=0;
        for(int k=0;k<3;++k) {
            offset[k]=source_.pivot[k]-ray.pivot[k];
            motion2+=offset[k]*offset[k];
            cosine+=ray.axis[k]*source_.axis[k];
        }
        if(!(motion2<.64f && cosine>.95f)) return 0;
        const auto& d=ray.axis;
        const float flat=std::hypot(d[0],d[2]),radius=seated*flat;
        if(!(radius>=2.f && radius<=25.f)) return 0;
        const float nx=d[0]/flat,nz=d[2]/flat;
        // In a frame aligned with the current horizontal arm, a point of
        // the arm can travel at most R*a sideways and R*a*a/2 inwards.
        // Enlarge a capsule about the arm by the latter, and clip the
        // former against every measured obstacle. This bounds the whole
        // swept interval, including between and opposite the end poses.
        constexpr float maximum=.149f; // 4.5 deg render + 4 deg display
        float side=radius*maximum;
        const float guard=PanWindow::contactLean+.06f+.016f*(seated-BoomRay::start)
                         +.5f*radius*maximum*maximum;
        const float guard2=guard*guard;
        for(unsigned i=0;i<count_;++i) {
            const auto* p=points_[i].xyz;
            const float x=p[0]+offset[0],y=p[1]+offset[1],z=p[2]+offset[2];
            const float lateral=std::abs(nx*z-nz*x);
            if(lateral>side+guard) continue;
            const float radial=x*nx+z*nz;
            const float t=std::clamp(radial*flat+y*d[1],BoomRay::start,seated);
            const float a=radial-t*flat,b=y-t*d[1],gap2=a*a+b*b;
            if(gap2>=guard2) continue;
            side=std::min(side,lateral-std::sqrt(guard2-gap2));
            if(!(side>0)) return 0;
        }
        return side/radius;
    }
    float distance(const BoomRay& ray,uint64_t now) const noexcept {
        if(!at_ || now<at_ || now-at_>340 || !source_.matches(ray)) return 0;
        float offset[3];
        for(int i=0;i<3;++i) offset[i]=source_.pivot[i]-ray.pivot[i];
        // Several supporting rays reject a single sliver or a fringe.
        // The radius also gives room for eye separation and ordinary lean.
        float hits[]{40.f,40.f,40.f,40.f,40.f};
        for(unsigned j=0;j<count_;++j) {
            const auto* p=points_[j].xyz;
            const float x=p[0]+offset[0],y=p[1]+offset[1],z=p[2]+offset[2];
            const float t=x*ray.axis[0]+y*ray.axis[1]+z*ray.axis[2];
            if(t<BoomRay::start || t>=hits[4]) continue;
            const float radius=std::clamp(.11f*t,.32f,.84f);
            if(x*x+y*y+z*z-t*t>radius*radius) continue;
            int k=4;
            for(;k && t<hits[k-1];--k) hits[k]=hits[k-1];
            hits[k]=t;
        }
        return hits[4]>=40?40.f:std::max(BoomRay::start,hits[4]-BoomRay::clearance);
    }
};

// A turn of the head changes which meshes GW2 submits, even though
// the segment from the player to the Fixed Mode seat has not moved.
// A newly empty probe is not evidence that a wall has gone away.
// Retain only independently confirmed contacts on the same path.
class BoomContact {
    BoomRay path_{};
    uint64_t changed_{},last_{},sample_{},candidateAt_{};
    float candidate_{},held_{40.f};
    unsigned openSamples_{},candidateSamples_{};
    bool establishedOpen_{};

    bool samePath(const BoomRay& ray) const noexcept {
        if(!path_.length) return false;
        float start=0,end=0;
        for(int k=0;k<3;++k) {
            const float a=ray.pivot[k]-path_.pivot[k];
            const float b=a+ray.axis[k]*ray.length-path_.axis[k]*path_.length;
            start+=a*a;
            end+=b*b;
        }
        // Compare to the last accepted path, so sub-threshold movement
        // still accumulates when the player starts walking slowly.
        return start<=.025f*.025f && end<=.025f*.025f;
    }
public:
    float observe(const BoomRay& ray,float hit,uint64_t sample,uint64_t now) noexcept {
        if(now<last_ || now-last_>1000 || !samePath(ray)) {
            *this={};
            path_=ray;
            changed_=now;
        }
        last_=now;
        const bool moving=now-changed_<160;
        const bool solid=hit>=BoomRay::start && hit<ray.length;
        // Re-evaluating a single depth field between XR pairs is never
        // an independent observation. Do not lock a pre-turn sample.
        const bool fresh=sample>sample_ && sample>=changed_ && sample<=now && now-sample<=340;
        // The first GPU result may arrive after the motion grace period,
        // especially at startup. Use it for immediate clearance. It must
        // still be confirmed independently before it can persist.
        const bool initial=fresh && !sample_;
        if(fresh) {
            const bool adjacent=sample-sample_<=320;
            sample_=sample;
            if(!solid || hit>=held_-.08f) {
                candidateAt_=0;candidateSamples_=0;
                if(hit>=ray.length && held_>=40.f) {
                    if(!adjacent) openSamples_=0;
                    if(openSamples_<4) ++openSamples_;
                    if(!moving && openSamples_>=4) establishedOpen_=true;
                } else openSamples_=0;
            } else {
                openSamples_=0;
                // At the near stop all distances inside the clearance band
                // collapse to the same value. A passing object can therefore
                // look like a stationary wall in several successive probes.
                // After an established open path demand both elapsed time
                // and distinct, consistent samples before latching a wall.
                // This never delays the response during travel or zoom.
                if(!candidateAt_ || !adjacent || std::abs(candidate_-hit)>.35f) {
                    candidate_=hit;candidateAt_=sample;candidateSamples_=1;
                } else {
                    ++candidateSamples_;
                    const bool sustained=candidateSamples_>=4 && sample-candidateAt_>=320;
                    if(!establishedOpen_ || sustained) {
                        held_=std::min(candidate_,hit);
                        candidateAt_=0;candidateSamples_=0;establishedOpen_=false;
                    }
                }
            }
        }
        // During real travel, react immediately to walls. At rest,
        // reject a transient sliver and sub-clearance surface noise.
        if(moving || initial) return hit;
        if(held_<40.f) return held_;
        return solid ? 0.f : hit;
    }
};

class BoomLimit {
    float limit_{40.f},current_{40.f};
    uint64_t sample_{},advance_{},hold_{};
public:
    void measured(float reach,uint64_t now) noexcept {
        if(!(reach>=BoomRay::start && reach<=40.f) || now<sample_) return;
        sample_=now;
        if(reach<=limit_) {
            limit_=reach;
            hold_=now+380;
        } else if(now>=hold_) limit_=reach;
    }
    float distance(float desired,uint64_t now) noexcept {
        // Contract on positive evidence. Never pull back abruptly or
        // let a single missed mesh cause an in/out oscillation.
        if(now<advance_) *this={};
        const auto dt=advance_?std::min<uint64_t>(now-advance_,50):0;
        advance_=now;
        if(now>sample_ && now-sample_>900) limit_=40.f;
        current_=std::min(limit_,current_+float(dt)*.0027f);
        return std::min(desired,current_);
    }
};
} // namespace vr
