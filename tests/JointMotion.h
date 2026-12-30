#pragma once
#include "JointAddress.h"
#include "PoseMatch.h"
#include <atomic>

namespace vr {
#ifdef GW2VR_MOTION_AUDIT
namespace audit {
inline std::atomic<bool> demandPose{};
inline std::atomic<unsigned> jointSamples{};
inline std::atomic<bool> residentJoints{};
inline std::atomic<unsigned> restoredJoints{};
}
inline bool useJointDemand() noexcept {return audit::demandPose.load(std::memory_order_relaxed);}
inline bool reuseJointSet() noexcept {return audit::residentJoints.load(std::memory_order_relaxed);}
#else
inline constexpr bool useJointDemand() noexcept {return true;}
inline constexpr bool reuseJointSet() noexcept {return true;}
#endif

// One certificate belongs to the entire immutable draw key. Its owner
// retains the actual vertex/index buffers, input layout and shader. It
// can be shared only across a verified unique linkage. No stationarity
// is cached. The real and displayed transforms are checked each time.
struct JointCertificate {
    static constexpr uint64_t rejected=~uint64_t{};
    std::atomic<uint64_t> stamp{};
    std::atomic<bool> requested{};
    void request() noexcept {requested.store(true,std::memory_order_relaxed);}
    bool needed() const noexcept {
        return requested.load(std::memory_order_relaxed) && !known();
    }
    bool known() const noexcept {return stamp.load(std::memory_order_relaxed)!=0;}
    void publish(JointAddress a,unsigned mask=1) noexcept {
        unsigned high=0;
        for(unsigned left=mask;left>1;left>>=1)++high;
        const uint64_t word=mask && a && a.rows<=4096 && a.first<a.rows && a.first+4*high+3<=a.rows ?
            (uint64_t(mask)<<32)|(a.rows<<16)|a.first : rejected;
        uint64_t empty{};
        if(!stamp.compare_exchange_strong(empty,word,std::memory_order_relaxed) && empty!=word)
            stamp.store(rejected,std::memory_order_relaxed);
    }
    unsigned row(unsigned bytes) const noexcept {
        const auto w=stamp.load(std::memory_order_relaxed);
        return !w || w==rejected || bytes%16 || ((w>>16)&65535)>bytes/16 ? 0 : unsigned(w&65535);
    }
    unsigned bones() const noexcept {
        const auto w=stamp.load(std::memory_order_relaxed);
        return w==rejected ? 0 : unsigned(w>>32);
    }
    // Use the same three sets of landmarks as the normal matcher. Only
    // omit rows proven unreachable on this exact draw. The interpolated
    // pose can include non-orthogonal matrices. Check every position in
    // both comparisons, without averaging away a single extreme motion.
    bool samePrefix(unsigned bytes,unsigned projection,const PoseLandmarks& before,
                    const PoseLandmarks& current,const PoseLandmarks& shown) const noexcept {
        const auto w=stamp.load(std::memory_order_relaxed);
        const unsigned r=unsigned(w&65535),mask=unsigned(w>>32),n=current.count;
        if(!mask || w==rejected || bytes%16 || ((w>>16)&65535)>bytes/16 ||
           r<4 || projection>r-4 || n<3 || n>PoseLandmarks::limit || mask>>n ||
           r!=before.first || r!=current.first || r!=shown.first ||
           n!=before.count || n!=shown.count)return false;
        for(unsigned j=0;j<n;++j) if(mask&(1u<<j)) {
            const auto nearEnough=[&](const PoseLandmarks& pose) {
                return (pose.point[j]-current.point[j]).norm2()<68.f*68.f;
            };
            if(!nearEnough(before) || !nearEnough(shown))return false;
        }
        return true;
    }
    // With a verified address set, orthogonality is no longer needed to
    // find the joints. Even the midpoint between two valid rotations
    // may have non-orthogonal axes. Bound deformation of all three rows
    // and the position for EVERY index in both time intervals.
    enum Failure : unsigned {
        Bounds=1, Nonfinite=2, Scale=4, Skew=8, Flip=16, Basis=32, Travel=64,
        FromSample=128, FromDisplay=256
    };
    unsigned compare(unsigned bytes,unsigned projection,const uint8_t* before,
                     const uint8_t* current,const uint8_t* shown) const noexcept {
        const auto w=stamp.load(std::memory_order_relaxed);
        const unsigned r=unsigned(w&65535);
        unsigned mask=unsigned(w>>32);
        if(!mask || w==rejected || bytes%16 || ((w>>16)&65535)>bytes/16 ||
           !before || !current || !shown || r<4 || projection>r-4)return Bounds;
        const auto load=[](const uint8_t* ptr,scenery::RigidBlock& out,float& determinant) -> unsigned {
            std::memcpy(out.data.data(),ptr,sizeof out.data);
            for(float v:out.data)if(!(std::abs(v)<1.e8f))return Nonfinite;
            const auto x=out.row(0),y=out.row(1),z=out.row(2);
            const float a=x.norm2(),b=y.norm2(),c=z.norm2();
            if(!(std::min({a,b,c})>1.e-8f && std::max({a,b,c})<1.e7f))return Scale;
            determinant=x.cross(y).dot(z);
            // At least 90% of the volume of orthogonal axes of these lengths.
            if(!(determinant*determinant>.81f*a*b*c))return Skew;
            return 0;
        };
        unsigned why=0;
        for(unsigned j=0;mask;mask>>=1,++j) {
            if(!(mask&1u))continue;
            const unsigned at=16*(r+4*j);
            scenery::RigidBlock b;
            float det{};
            if(const auto reason=load(current+at,b,det)) {why|=reason;continue;}
            const auto check=[&](const uint8_t* p) -> unsigned {
                scenery::RigidBlock a;
                float d{};
                if(const auto reason=load(p+at,a,d))return reason;
                if((det<0)!=(d<0))return Flip;
                unsigned failed=0;
                for(unsigned i=0;i<3;++i) {
                    const auto x=a.row(i),y=b.row(i);
                    if(!((x-y).norm2()<.09f*std::min(x.norm2(),y.norm2())))failed|=Basis;
                }
                if(!((a.translation()-b.translation()).norm2()<16.f))failed|=Travel;
                return failed;
            };
            if(const auto reason=check(before))why|=reason|FromSample;
            if(const auto reason=check(shown))why|=reason|FromDisplay;
        }
        return why;
    }
    bool agrees(unsigned bytes,unsigned projection,const uint8_t* before,
                const uint8_t* current,const uint8_t* shown,bool full=false) const noexcept {
        const auto w=stamp.load(std::memory_order_relaxed);
        const unsigned r=unsigned(w&65535);
        unsigned mask=unsigned(w>>32);
        if(!mask || w==rejected || bytes%16 || ((w>>16)&65535)>bytes/16 || (!full && mask!=1))return false;
        if(!before || !current || !shown || r<4 || projection>r-4)return false;
        // Require every referenced joint to be close, instead of averaging
        // a heuristic prefix. Check both endpoints and the displayed pose.
        for(unsigned j=0;mask;mask>>=1,++j) {
            if(!(mask&1u))continue;
            const unsigned at=16*(r+4*j);
            scenery::RigidBlock a,b,c;
            if(!a.read(before+at) || !b.read(current+at) || !c.read(shown+at))return false;
            const auto stableTransform=[&](const scenery::RigidBlock& q) {
                for(unsigned i=0;i<3;++i) {
                    const float limit=full ? .09f*b.row(i).norm2() : .002f*.002f;
                    if(!((b.row(i)-q.row(i)).norm2()<limit))return false;
                }
                return (b.translation()-q.translation()).norm2()<(full ? 16.f : .05f*.05f);
            };
            if(!stableTransform(a) || !stableTransform(c))return false;
        }
        return true;
    }
};
} // namespace vr
