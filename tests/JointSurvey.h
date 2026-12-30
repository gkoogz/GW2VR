#pragma once
#ifndef GW2VR_MOTION_AUDIT
#error "Only in the timing host"
#endif
#include "PartAnchor.h"
#include "PoseMatch.h"

namespace vr::audit {
// Keep masks for the particular row that stopped the body. Never persist
// a position, player identity, uniform contents or a vertex.
struct JointSurvey {
    unsigned slot{},first{},count{},clip{},transpose{},touch{},nearFeet{},perspective{};
    unsigned farRaw{},farShown{},turn{},stationary{},nearOld{},seated{},samePlace{};
    unsigned oldFirst{},oldCount{};
    static constexpr float distanceLimit=68.f;
    static JointSurvey make(unsigned slot,const uint8_t* now,const uint8_t* old,
                     const PoseLandmarks& current,const PoseLandmarks& prior,const PoseLandmarks& shown,
                     unsigned bytes,unsigned start,bool columns,const ClipSource& source,
                     const PartAnchor& here,const PartAnchor& before,
                     const scenery::Rigid& oldView,const scenery::Rigid& newView) noexcept {
        JointSurvey r{};
        r.oldFirst=prior.first;r.oldCount=prior.count;
        r.slot=slot;r.first=current.first;r.count=current.count;r.clip=start+1;r.transpose=columns;
        const unsigned rows=bytes/16;
        for(unsigned j=0;j<current.count;++j) {
            const unsigned index=current.first+4*j,bit=1u<<j;
            if(index<start+4 && index+3>start)r.touch|=bit;
            if(index+4<=rows) {
                float m[16];std::memcpy(m,now+16*index,sizeof m);
                scenery::Placement q;
                if(scenery::Placement::extract(m,false,source,q) || scenery::Placement::extract(m,true,source,q))r.perspective|=bit;
            }
            const auto a=here.local(current.point[j]);
            if(PartAnchor::close(a))r.nearFeet|=bit;
            if(shown.first==current.first && j<shown.count &&
               !scenery::nearPoint(shown.point[j],current.point[j],distanceLimit))r.farShown|=bit;
            if(prior.first!=current.first || j>=prior.count)continue;
            const auto b=before.local(prior.point[j]);
            if(PartAnchor::close(b))r.nearOld|=bit;
            if(scenery::nearPoint(a,b,.05f))r.samePlace|=bit;
            if(!scenery::nearPoint(prior.point[j],current.point[j],distanceLimit))r.farRaw|=bit;
            // Does a view-only change explain the movement? Compare all
            // axes and translation in addition to reporting its magnitude.
            const auto load=[&](const uint8_t* p){
                scenery::RigidBlock block;
                block.read(p+16*index);
                const auto x=block.row(0),y=block.row(1),z=block.row(2);
                return scenery::Rigid{{x.x,y.x,z.x},{x.y,y.y,z.y},{x.z,y.z,z.z},
                                      block.translation()*(1.f/source.unitsPerMeter)};
            };
            const auto n=load(now),o=load(old);
            if(n.agrees(o,.002f,.05f))r.stationary|=bit;
            if(n.then(newView).agrees(o.then(oldView),.002f,.05f))r.turn|=bit;
            if(scenery::nearPoint(newView.world(n.p),here.feet,PartAnchor::reach) &&
               scenery::nearPoint(oldView.world(o.p),before.feet,PartAnchor::reach))r.seated|=bit;
        }
        return r;
    }
};
} // namespace vr::audit
