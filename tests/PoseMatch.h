#pragma once
#include "SceneryMotion.h"
#include <cfloat>

namespace vr {
// A skin may use the very same immutable buffers, program and material
// for many actors. Names, draw order, and the changing view matrix are
// not evidence of identity. Look for a run of affine skin transforms and
// retain a small set of corresponding joint positions for this scene only.
struct PoseLandmarks {
    static constexpr unsigned limit=8;
    std::array<scenery::Point,limit> point{};
    unsigned first{},count{};
    static PoseLandmarks read(const uint8_t* data,size_t bytes) noexcept {
        PoseLandmarks best;
        if(!data || bytes%16) return best;
        const auto rows=std::min<size_t>(bytes/16,96);
        for(unsigned i=0;i+11<=rows;++i) {
            scenery::RigidBlock bone;
            if(!bone.read(data+i*16)) continue;
            PoseLandmarks found;
            found.first=i;
            found.point[0]=bone.translation();
            found.count=1;
            float spread=0;
            for(unsigned j=i+4;j+3<=rows && found.count<limit;j+=4) {
                if(!bone.read(data+j*16)) break;
                found.point[found.count++]=bone.translation();
                spread=std::max(spread,(bone.translation()-found.point[0]).norm2());
            }
            // Common camera blocks and palettes padded with identity
            // transforms do not establish a location.
            if(found.count>=3 && found.count>best.count && spread>.01f) best=found;
            if(best.count==limit) break;
        }
        return best;
    }
    // The places of the same joints in a pose that lies between two others.
    // Joints that turned are no exact rotation there, so read() would not
    // know them again. Their places are what they look like on display.
    PoseLandmarks along(const uint8_t* data,size_t bytes) const noexcept {
        PoseLandmarks same=*this;
        for(unsigned j=0;j<count;++j) {
            const size_t row=16*(size_t(first)+4*j);
            if(!data || row+48>bytes) return {};
            float m[12];
            std::memcpy(m,data+row,sizeof m);
            same.point[j]={m[3],m[7],m[11]};
        }
        return same;
    }
    float distance2(const PoseLandmarks& other) const noexcept {
        const auto n=std::min(count,other.count);
        if(!first || first!=other.first || n<3) return FLT_MAX;
        float total=0;
        for(unsigned j=0;j<n;++j) total+=(point[j]-other.point[j]).norm2();
        return total/n;
    }
};

// Hard bounds also limit work on densely repeated mobs. Slot zero is
// reserved. An ambiguous group simply keeps the complete scene's poses.
struct PoseMembers {
    static constexpr unsigned limit=16;
    std::array<uint16_t,limit> slot{};
    unsigned count{};
    void add(unsigned id) noexcept {
        if(count<limit && id) slot[count++]=uint16_t(id);
    }
};
struct PoseGroup {
    PoseMembers here,before;
    struct Nearest {
        unsigned winner{};
        float cost=FLT_MAX,second=FLT_MAX;
        void offer(unsigned id,float d) noexcept {
            if(d<cost) {second=cost;cost=d;winner=id;}
            else if(d<second) second=d;
        }
        bool close(float maxDistance) const noexcept {
            // In GW2 model units (inches). Leave at least 0.45 m
            // separation, and require a clear match in both directions.
            return cost<=maxDistance*maxDistance && second>4*cost+18.f*18.f;
        }
    };
    template<class Left,class Right,class Accept>
    static void associate(const PoseMembers& a,const PoseMembers& b,uint64_t dt,
                          Left&& left,Right&& right,Accept&& accept) noexcept {
        if(!a.count || !b.count || dt>120) return;
        std::array<Nearest,PoseMembers::limit> to{},from{};
        for(unsigned i=0;i<a.count;++i) {
            const auto& x=left(a.slot[i]);
            if(x.count<3) return;
            for(unsigned j=0;j<b.count;++j) {
                const auto& y=right(b.slot[j]);
                const float d=x.distance2(y);
                if(d==FLT_MAX) return;
                to[i].offer(j,d);
                from[j].offer(i,d);
            }
        }
        const float reach=std::min(68.f,12.f+.8f*float(dt));
        for(unsigned i=0;i<a.count;++i) {
            const auto j=to[i].winner;
            if(to[i].close(reach) && from[j].winner==i && from[j].close(reach))
                accept(a.slot[i],b.slot[j]);
        }
    }
};
} // namespace vr
