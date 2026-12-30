#pragma once
#include "PartAnchor.h"
#include "Stride.h"
#include "PoseContinuity.h"
#include "PoseConstants.h"
#include "LiveSwitch.h"
#ifdef GW2VR_MOTION_AUDIT
#include "ActorDelta.h"
#include "PoseArrival.h"
#include "ScalarPose.h"
#endif
#include <bitset>
#include <cmath>

namespace vr {
// The game shows a new pose perhaps twenty or thirty times a second. The
// headset draws more often and moves its seat every time. Two things then
// go wrong. Every character steps instead of moving, and the player's own
// body stays at an old place while the view glides on, so he saws back and
// forth in front of the wearer.
//
// Fill the time between two confirmed poses, and carry the parts that
// travel with the player to the seat this pair is drawn from. Both ends
// are always real samples. Nothing is ever extrapolated, and a part that
// can't be paired reliably simply shows its newest pose.
class PoseBlend {
public:
    using Point=scenery::Point;
    using Slice=AnimationFrame::Slice;
    static constexpr unsigned slots=AnimationFrame::maxSlots+1;
    // Why a part of this pose does not glide from the one on display. Fresh:
    // that one has no row for it. Size: another length of constants. Place:
    // no placement can be read. Far, Turned, Joints: it is not the same pose
    // seen a little later. Cloth, Flown: its own vertices have another length
    // or lie too far from the last ones. Only named, nothing depends on it.
    enum Why:unsigned {Fresh,Size,Place,Far,Turned,Joints,Cloth,Flown,whys};
    struct Report {
        unsigned blended{},seated{},snapped{};float carry{},span{},ms{},sway[2]{};unsigned swayed{};bool refused{},riding{};
        // Of the parts of this pose: by the reason they do not glide, how
        // many are left to themselves, and whether one stopped all the others.
        unsigned why[whys]{},alone{},stopped{};
        Stride::Sample stride{};
        unsigned halt[whys]{}; // the reason of the part that stopped them
    };
private:
    struct Part {
        UINT first{},bytes{},vertexFirst{},vertexBytes{};
        int row=-2;            // -2 not searched, -1 none
        bool transpose{},blend{};
        int8_t follow{};       // evidence that it travels with the player
        bool placed{};
        Point at{};            // last confirmed place relative to the player
        Point shifted{};       // the same from the feet moved by the pivot
        Point from{};          // his feet when the blend's first pose was shown
        uint8_t failed{};      // packets in a row it could not be paired
        bool alone{};
        bool held{};           // a first pose is kept for it, see hold()
        uint8_t lately{};      // the last reason it did not glide, a Why
        double heldClock{};    // the moment of that pose
    };
    std::array<Part,slots> parts_{};
    std::vector<uint8_t> from_,vertices_,next_,nextVertices_;
    std::shared_ptr<const AnimationFrame> goal_;
    unsigned scene_{};
    AnimationFeed::Lane lane_;
    ClipSource clip_{};
    Point fromPlayer_{},player_{},here_{};
    double fromClock_{},goalClock_{},begun_{},span_{};
#ifdef GW2VR_MOTION_AUDIT
    PoseArrival arrival_;
    bool allowProof_{true};
    // Only the timing host records why confirmed parts had to stop. Count
    // their first cause before group() unsets the remaining blend bits.
    unsigned decision_{},blocker_{},interrupted_{};
    unsigned otherCoat_{},jointShape_{},jointFar_{};
    audit::ActorSource sourceReport_{};
    std::vector<audit::JointSurvey> jointSurveys_;
    void block(unsigned i) noexcept {
        if(blocker_ || lane_==AnimationFeed::Lane::Others || !audit::actorProbe.load(std::memory_order_relaxed))return;
        blocker_=i;
        if(decision_==1)for(const auto& j:jointSurveys_)if(j.slot==i) {sourceReport_.joint=j;break;}
        for(const auto& part:parts_)interrupted_+=part.follow>0 && part.blend;
    }
#endif
    float gap_{40},spread_{8};
    bool wide_{true}; // switches::longGlide, read once per pair
    float shown_{1};
    // One rule for all the player's parts. Each is moved by the way from
    // the feet of the sample it shows to one shared place. A blended part
    // shows other feet than one that jumped to the newest pose.
    CameraDelta goalSeat_{};
    std::vector<CameraDelta> blendSeats_; // per slot, parts can start apart
    Point target_{};
    bool moves_{},goalMoves_{},refused_{};
    Report report_{};
    Stride stride_;
    Stride::Sample strideSample_;
    bool strideEnabled_{};

    static const Slice& source(const AnimationFrame& f,unsigned base,unsigned slot) noexcept {
        if(f.scene!=base) slot=f.fromPrevious[slot];
        return f.rows[slot<slots ? slot : 0];
    }
    static bool matrix(const uint8_t* data,UINT bytes,const ClipSource& clip,Part& p,scenery::Placement& out) noexcept {
        const UINT rows=std::min(bytes,1024u)/16;
        float m[16];
        if(p.row>=0 && UINT(p.row)+4<=rows) {
            std::memcpy(m,data+16*p.row,sizeof m);
            if(scenery::Placement::extract(m,p.transpose,clip,out)) return true;
        }
        if(p.row==-1) return false;
        for(UINT r=0;r+4<=rows;++r) {
            std::memcpy(m,data+16*r,sizeof m);
            for(bool t:{false,true}) if(scenery::Placement::extract(m,t,clip,out)) {
                p.row=int(r);p.transpose=t;
                return true;
            }
        }
        // A part without a readable projection is never blended or carried.
        p.row=-1;
        return false;
    }
    // Where a part stands on display. That matrix can lie between two poses,
    // and then its axes are not quite square any more. extract() would refuse
    // it, so ask that only of real poses.
    static bool standing(const float* m,bool transpose,const ClipSource& s,scenery::Rigid& out) noexcept {
        Point v[3];
        const auto read=[&](unsigned r,unsigned c){return m[transpose?4*c+r:4*r+c];};
        for(unsigned i=0;i<3;++i) {
            v[i]={read(i,0)*s.lens.tanX,read(i,1)*s.lens.tanY,read(i,3)};
            const float n=v[i].norm2();
            if(!(n>1.e-12f && n<1.e12f)) return false;
            v[i]=v[i]*(1.f/std::sqrt(n));
        }
        const float k=1.f/s.unitsPerMeter;
        out={v[0],v[1],v[2],{read(3,0)*s.lens.tanX*k,read(3,1)*s.lens.tanY*k,read(3,3)*k}};
        return out.p.norm2()<1.e8f;
    }
    // Express a projection made for one game camera in another. The rows
    // are points and directions in clip space. The homogeneous part is
    // known exactly, so it isn't recovered from two large numbers.
    static void turn(float* m,bool transpose,const ClipSource& s,const CameraDelta& d) noexcept {
        for(unsigned i=0;i<4;++i) {
            auto at=[&](unsigned c)->float& {return m[transpose?4*c+i:4*i+c];};
            const double x=at(0)*double(s.lens.tanX),y=at(1)*double(s.lens.tanY),z=at(3),h=i==3?at(2)-double(s.zScale)*at(3):0;
            const double one=i==3 ? h/s.zBias : 0;
            double v[3];
            for(unsigned k=0;k<3;++k)
                v[k]=x*d.rotation[k]+y*d.rotation[3+k]+z*d.rotation[6+k]+one*s.unitsPerMeter*d.translation[k];
            at(0)=float(v[0]/s.lens.tanX);
            at(1)=float(v[1]/s.lens.tanY);
            at(2)=float(s.zScale*v[2]+s.zBias*one);
            at(3)=float(v[2]);
        }
    }
    // Some streamed pieces carry a transposed projection followed by a
    // static object transform and a view-space copy. The three can pass
    // the joint search. A small pan moves that copy by metres at map
    // scale. Express it in the same camera as the projection before the
    // ordinary distance check. Both real endpoints have to prove the
    // relationship, including all basis directions, not just the origin.
    static bool carryView(uint8_t* out,const uint8_t* previous,const uint8_t* current,
                          const Part& p,const PoseLandmarks& run,const ClipSource& lens,
                          const CameraDelta& d) noexcept {
        if(!p.transpose || run.first!=unsigned(p.row) || run.count!=3 || sameCamera(d))return false;
#ifdef GW2VR_MOTION_AUDIT
        if(audit::legacyView.load(std::memory_order_relaxed))return false;
#endif
        // read() proved that each real 3x4 block fits and has perpendicular
        // axes. The fourth register may hold unrelated flags or colours.
        const size_t model=16u*(run.first+4),view=model+64;
        // Interpolating two negative zeroes may produce positive zero.
        // Compare numeric values exactly, including small nonzero motion.
        float fixed[12],now[12],shown[12];
        std::memcpy(fixed,previous+model,sizeof fixed);
        std::memcpy(now,current+model,sizeof now);
        std::memcpy(shown,out+model,sizeof shown);
        for(unsigned i=0;i<12;++i)if(fixed[i]!=now[i] || fixed[i]!=shown[i])return false;
        float before[12],after[12],presented[12];
        std::memcpy(before,previous+view,48);std::memcpy(after,current+view,48);
        std::memcpy(presented,out+view,48);
        const auto move=[&](float* m) {
            for(unsigned i=0;i<4;++i) {
                const double x=m[i],y=m[4+i],z=m[8+i];
                for(unsigned j=0;j<3;++j)m[4*j+i]=float(
                    x*d.rotation[j]+y*d.rotation[3+j]+z*d.rotation[6+j]+
                    (i==3?double(lens.unitsPerMeter)*d.translation[j]:0.));
            }
        };
        const auto agrees=[&](const float* source,const float* target) {
            for(unsigned i=0;i<12;++i) {
                const float eps=i%4==3?.01f*lens.unitsPerMeter:.0002f;
                if(!(std::abs(source[i]-target[i])<=eps))return false;
            }
            return true;
        };
        // A small, unverified change might have blended normally one
        // sample ago. Its unfinished motion is not evidence of a camera.
        if(!agrees(presented,before))return false;
        move(before);
        if(!agrees(before,after))return false;
        move(presented);
        std::memcpy(out+view,presented,sizeof presented);
        return true;
    }
    static void mix(uint8_t* out,const uint8_t* a,const uint8_t* b,size_t bytes,float t) noexcept {
#ifdef GW2VR_MOTION_AUDIT
        if(audit::legacyMix.load(std::memory_order_relaxed))
            return pose_constants::original(out,a,b,bytes,t);
#endif
        pose_constants::interpolate(out,a,b,bytes,t);
    }
    float progress(double clock) const noexcept {
        return span_>0 && clock<begun_+span_ ? std::clamp(float((clock-begun_)/span_),0.f,1.f) : 1.f;
    }
    template<class Place> void overlay(uint8_t* data,uint8_t* stream,unsigned base,Place&& place) const noexcept {
        const auto& f=*goal_;
        for(unsigned i=1;i<slots;++i) {
            const auto& p=parts_[i];
            if(!p.blend) continue;
            const auto& row=source(f,base,i);
            const Slice& to=place(i,row);
            if(to.bytes!=p.bytes) continue;
            mix(data+to.first,from_.data()+p.first,f.data.data()+row.first,p.bytes,shown_);
            if(!stream || !p.vertexBytes || !pieceOf_[i] || to.vertexBytes!=p.vertexBytes) continue;
            mixVertices(stream+to.vertexOffset,vertices_.data()+p.vertexFirst,
                        f.vertices.data()+row.vertexOffset,p.vertexBytes,layouts_[pieceOf_[i]-1],shown_);
        }
    }
    std::array<uint8_t,slots> pieceOf_{};
    std::vector<std::pair<unsigned,unsigned>> layouts_; // stride, offset
    // Only positions move. Every other attribute is the newest one.
    static void mixVertices(uint8_t* out,const uint8_t* a,const uint8_t* b,UINT bytes,
                            std::pair<unsigned,unsigned> layout,float t) noexcept {
        std::memcpy(out,b,bytes);
        for(UINT v=layout.second;v+12<=bytes;v+=layout.first) {
            float x[3],y[3];
            std::memcpy(x,a+v,12);std::memcpy(y,b+v,12);
            for(int k=0;k<3;++k) y[k]=x[k]+(y[k]-x[k])*t;
            std::memcpy(out+v,y,12);
        }
    }
    static bool nearVertices(const uint8_t* a,const uint8_t* b,UINT bytes,unsigned stride,unsigned offset,float limit) noexcept {
        for(UINT v=offset;v+12<=bytes;v+=stride) {
            float x[3],y[3];
            std::memcpy(x,a+v,12);std::memcpy(y,b+v,12);
            for(int k=0;k<3;++k) if(!(std::abs(x[k]-y[k])<limit)) return false;
        }
        return true;
    }
    static bool apart(Point d,Point way,float limit) noexcept {
        return std::min(d.norm2(),(d-way).norm2())<limit*limit;
    }
    // The way of the player in the units and axes of the constants.
    Point constantsWay(const scenery::Placement& view,const good_render::Camera& camera,Point way) const noexcept {
        const auto p=view.model.then(scenery::Rigid::from(camera)).unrotate(way)*clip_.unitsPerMeter;
        return {p.x/view.scale.x,p.y/view.scale.y,p.z/view.scale.z};
    }
    static bool sameJoints(const PoseLandmarks& a,PoseLandmarks b,Point way) noexcept {
        for(unsigned j=0;j<b.count;++j) b.point[j]=b.point[j]-way;
        return a.distance2(b)<68.f*68.f;
    }
    // Where a part is, in metres from the player's feet along world axes.
    static Point place(const uint8_t* data,UINT bytes,const scenery::Placement& view,const ClipSource& clip,
                       const good_render::Camera& camera,const Point& player) noexcept {
        const auto model=view.model.then(scenery::Rigid::from(camera));
        const auto bones=PoseLandmarks::read(data,bytes);
        // With a shared projection the origin is the corner of the map.
        Point found;
        if(bones.count<3 && !PartAnchor::close(model.p-player) &&
           PartAnchor(view,clip,scenery::Rigid::from(camera),player).find(data,bytes,0,found)) return found;
        Point p=model.p;
        if(bones.count>=3) {
            const float k=1.f/clip.unitsPerMeter;
            const auto b=bones.point[0];
            p=model.world({b.x*view.scale.x*k,b.y*view.scale.y*k,b.z*view.scale.z*k});
        }
        return p-player;
    }
    void judge(Part& p,Point at,const Point& moved,bool beside) noexcept {
        const float d2=moved.norm2();
        const bool local=at.norm2()<49.f;
        if(!local) p.follow=0;
        else if(p.placed && d2>.05f*.05f) {
            const float d=std::sqrt(d2);
            const float with=std::sqrt((at-p.at).norm2()),still=std::sqrt((at-p.at+moved).norm2());
            if(with<.35f*d+.08f && with<still) p.follow=int8_t(std::min(4,p.follow+1));
            else if(still<with) p.follow=int8_t(std::max(-4,p.follow-2));
        } else if(!p.placed && beside) p.follow=1;
        p.at=at;p.placed=local;
    }
public:
    void reset() noexcept {
        goal_.reset();scene_=0;span_=0;shown_=1;moves_=goalMoves_=refused_=false;
        stride_={};strideSample_={};strideEnabled_=false;
        parts_.fill({});from_.clear();vertices_.clear();gap_=40;spread_=8;
#ifdef GW2VR_MOTION_AUDIT
        arrival_={};
        decision_=blocker_=interrupted_=otherCoat_=jointShape_=jointFar_=0;
#endif
        report_={};
    }
    // His parts and everybody else may be at different moments.
    explicit PoseBlend(AnimationFeed::Lane lane=AnimationFeed::Lane::All) noexcept:lane_(lane) {}
    const Report& report() const noexcept {return report_;}
    bool active() const noexcept {return bool(goal_);}
    // The place all of the player's parts share on this pair.
    Point target() const noexcept {return target_;}
    Point recorded(unsigned game,Point feet) const noexcept {
        return strideEnabled_ ? stride_.recorded(game,feet) : feet;
    }
    bool refused() const noexcept {return refused_;}
#ifdef GW2VR_MOTION_AUDIT
    using ActorSlots=std::bitset<slots>;
    void allowProof(bool enabled) noexcept {allowProof_=enabled;}
    bool sameInput(const PoseBlend& peer) const noexcept {
        return goal_ && goal_==peer.goal_ && scene_==peer.scene_ && lane_==peer.lane_ &&
               decision_==peer.decision_ && goalClock_==peer.goalClock_;
    }
    void arrival(audit::ActorDelta& out,double now,const AnimationFeed& feed,const ActorSlots& submitted,
                 const ActorSlots& drawn,const ActorSlots& held,double period) const noexcept {
        if(!goal_)return;
        static_cast<audit::ActorSource&>(out)=sourceReport_;
        out.jointReads=feed.jointReads;
        out.jointHits=feed.jointHits;
        out.jointEligible=feed.jointEligible;
        out.jointRejected=feed.jointRejected;
        out.jointRestored=audit::restoredJoints.load(std::memory_order_relaxed);
        if(out.joint.slot && out.joint.slot<slots && feed.jointKeys) {
            const auto& key=(*feed.jointKeys)[out.joint.slot];
            out.jointRoute=!key?1:!key->known()?2:!key->bones()?3:4;
            if(key) {out.jointMask=key->bones();out.jointFirst=key->row(65536);}
        }
        if(out.joint.slot && feed.skinSurveyRows && out.joint.slot<feed.skinSurveyRows->size() && decision_==1)
            out.skin=(*feed.skinSurveyRows)[out.joint.slot];
        out.legacyViewRows=audit::legacyView.load(std::memory_order_relaxed);
#ifdef GW2VR_TEST_LOCAL_BASE
        out.completeBase=feed.localBase!=nullptr;
        out.useBase=feed.localBase==goal_;
        out.sourceBase=AnimationFeed::supplySource.load(std::memory_order_relaxed);
        out.repaired=feed.base?feed.base->recoveredRows:0;
        out.sourceRows=goal_->recoveredRows;
#endif
        std::array<uint8_t,slots> presence{};
        out.time=now;
        out.pose=content();
        out.sample=goalClock_;
        out.offered=goal_->offeredMs;
        out.shadow=arrival_.value(now);
        out.credit=arrival_.credit();
        out.action=decision_;
        out.capture=unsigned(goal_->capture);
        out.stopped=report_.stopped;
        out.alone=report_.alone;
        out.blocker=blocker_;
        out.wasGliding=interrupted_;
        out.groupOther=otherCoat_!=0;
        out.otherSeen=otherCoat_ && submitted[otherCoat_];
        out.shapeChanged=jointShape_;
        out.jointFar=jointFar_;
        for(unsigned i=0;i<whys;++i)if(report_.halt[i])out.halt=i+1;
        for(unsigned i=1;i<slots;++i) {
            const auto& p=parts_[i];
            if(i==blocker_) {
                const auto& row=source(*goal_,feed.scene,i);
                out.reason=p.lately+1;
                out.failures=p.failed;
                out.cohort=feed.cohort[i]!=0;
                out.owner=feed.member[i];
                out.present=submitted[i];
                out.size=row.bytes;
                out.streamed=row.vertexBytes!=0;
                out.hasLink=feed.toPrevious[i]!=0;
            }
            if(const auto id=feed.cohort[i];id && id<slots && drawn[i]) {
                if(submitted[i]) {++out.live;presence[id]|=p.blend && between()?4:8;}
                else if(held[i]) {++out.held;presence[id]|=2;}
                else {++out.raw;presence[id]|=1;}
                if(feed.member[i])presence[id]|=16;
            }
            if(p.follow<=0)continue;
            ++out.members;
            out.linked+=feed.toPrevious[i]!=0;
            out.rendered+=submitted[i];
            if(blending() && p.blend) {
                ++out.glides;
                out.joined+=submitted[i];
                out.sliding=1;
            }
        }
        out.groupSaved=out.groupOther && out.joined>0;
        out.advance=out.sliding ? fromClock_+(goalClock_-fromClock_)*progress(now+period) : out.pose;
        for(const auto mask:presence) if(mask) {
            out.mixed+=(mask&12)==12;
            if(((mask&3) && (mask&12)) || (mask&3)==3) {++out.split;out.playerSplit+=(mask&16)!=0;}
        }
    }
#endif
    // The moment the shown body belongs to, on the clock of the draws.
    // Where none of his parts glides he shows the new pose itself, whatever
    // the clock says.
    double content() const noexcept {
        bool his=false,glides=false;
        for(const auto& p:parts_) if(p.follow>0) {his=true;glides|=p.blend;}
        return his && !glides ? goalClock_ : fromClock_+(goalClock_-fromClock_)*shown_;
    }
    // Feet of the sample a slot shows.
    Point feet(unsigned slot) const noexcept {
        return slot<slots && parts_[slot].blend ? parts_[slot].from+(player_-parts_[slot].from)*shown_ : player_;
    }
    // Farther than a scene, its next pose and a seat can be apart.
    static constexpr float reach=8;
    static bool shift(CameraDelta& camera,const good_render::Camera& base,Point d) noexcept {
        const auto local=scenery::Rigid::from(base).unrotate(d);
        camera.translation[0]+=local.x;
        camera.translation[1]+=local.y;
        camera.translation[2]+=local.z;
        return d.norm2()>1.e-8f;
    }
    bool follows(unsigned slot) const noexcept {return slot && slot<slots && parts_[slot].follow>0;}
    // The next complete scene numbers the same draws differently.
    void rebase(const AnimationFeed& feed) noexcept {
        if(!goal_ || scene_+1!=feed.scene) {reset();return;}
        // The pose on display can stay the goal, so nothing else would
        // read where the cloth stands in the new numbering.
        try {readLayouts(feed);}
        catch(const std::bad_alloc&) {reset();return;}
        auto old=parts_;
        parts_.fill({});
        for(unsigned i=1;i<slots;++i)
            if(const unsigned was=feed.toPrevious[i];was && was<slots && feed.owns(lane_,i)) parts_[i]=old[was];
        scene_=feed.scene;
#ifdef GW2VR_TEST_LOCAL_BASE
        if(lane_==AnimationFeed::Lane::Player) goal_=feed.local(goal_);
#endif
        // A piece without a link shows the pose itself. So must the rest.
#ifdef GW2VR_MOTION_AUDIT
        decision_=3;blocker_=interrupted_=otherCoat_=jointShape_=jointFar_=0;
#endif
        if(goal_->scene==scene_) {
            group(feed,*goal_);
            // The first step on this scene can immediately adopt a
            // newer packet. Give it the real starting pose now.
            alignStoppedBody(feed);
        }
        rebased_=true;
    }
    bool rebased_{};

    // Call once per pair, after the newest packet was chosen. Returns true
    // if the shared buffers have to be written again for this pair. Without
    // smoothing every sample is shown as it is, but he stays at the seat.
    bool step(const AnimationFeed& feed,const std::shared_ptr<const AnimationFrame>& frame,
              const good_render::Camera& base,const CameraDelta& toBase,double clock,const WalkAvatar* seat,const WalkAvatar* origin=nullptr,
              bool smooth=true) {
        report_={};
        moves_=goalMoves_=refused_=false;
        if(!frame || !(clock>0) || !feed.reference.valid() || !frame->player.valid) {reset();return false;}
        if(goal_ && scene_!=feed.scene) reset();
        const bool use=feed.sorted && lane_!=AnimationFeed::Lane::Others && seat && seat->valid && seatStride.on();
        if(strideEnabled_!=use) {reset();strideEnabled_=use;}
        const bool fresh=goal_!=frame;
#ifdef GW2VR_MOTION_AUDIT
        if(fresh || !rebased_) {decision_=fresh?2u:0u;blocker_=interrupted_=otherCoat_=jointShape_=jointFar_=0;}
        sourceReport_={};
#endif
        if(!smooth) settle();
        wide_=switches::longGlide.on();
        if(fresh && !renumber(feed,frame)) adopt(feed,frame,clock,smooth);
        if(fresh) alignStoppedBody(feed);
#ifdef GW2VR_MOTION_AUDIT
        if(!smooth)arrival_.snap(goalClock_);
        arrival_.pair(clock);
#endif
        const float t=progress(clock);
        const float before=shown_;
        shown_=t;
        // The worker looked at every draw. Its list replaces the evidence
        // gathered here, which knows bound parts only.
        if(feed.sorted) for(unsigned i=1;i<slots;++i) parts_[i].follow=follows(feed,i);
        here_=fromPlayer_+(player_-fromPlayer_)*t;
        // Without a seat, or with one out of reach, the shown body is the
        // place. A part never decides on its own or the player falls apart.
        target_=here_;
        if(seat && seat->valid) {
            const auto p=Point::read(seat->position);
            const auto within=[&](Point q){return scenery::nearPoint(p,q,reach);};
            refused_=!within(here_) || !within(player_) || (origin && origin->valid && !within(Point::read(origin->position)));
            if(!refused_) {target_=p;report_.carry=std::sqrt((p-here_).norm2());}
        }
        report_.stride=strideSample_;
        goalSeat_=toBase;
        goalMoves_=shift(goalSeat_,base,target_-player_);
        moves_=true;
        blendSeats_.resize(slots);
        for(unsigned i=1;i<slots;++i) {
            const auto& p=parts_[i];
            report_.blended+=p.blend;
            if(p.follow<=0) continue;
            bool moved=goalMoves_;
            if(p.blend) {blendSeats_[i]=toBase;moved=shift(blendSeats_[i],base,target_-feet(i));}
            report_.seated+=moved;
        }
        report_.span=float(span_);
        // The last step has to land on the exact sample once.
        const bool write=blending() && (t<1 || before<1 || fresh || rebased_);
        rebased_=false;
        return write;
    }
    // Do not unproject and fit Z again at an unchanged camera. The
    // fitted slope is measured, not necessarily bit-identical to the
    // game's projection. Even one ULP would create a false pose change.
    static bool sameCamera(const CameraDelta& d) noexcept {
        for(unsigned i=0;i<9;++i)
            if(!(std::abs(d.rotation[i]-(i%4==0?1.f:0.f))<1.e-7f)) return false;
        for(float t:d.translation) if(!(std::abs(t)<1.e-7f)) return false;
        return true;
    }
    bool between() const noexcept {return blending() && shown_<1;}
#ifdef GW2VR_MOTION_AUDIT
    // Advance the existing endpoints on paper. Do not step the real blend,
    // acquire a new sample, touch the seat, or duplicate the pose buffers.
    void actorDelta(audit::ActorDelta& out,unsigned slot,const AnimationFrame& frame,unsigned base,
                    const Slice& placed,double clock,double period) const noexcept {
        if(goal_.get()!=&frame || scene_!=base || !between() || !slot || slot>=slots) return;
        const auto& p=parts_[slot];
        if(!p.blend || p.row<0 || 16u*unsigned(p.row)+64>p.bytes ||
           placed.bytes!=p.bytes || uint64_t(p.first)+p.bytes>from_.size()) return;
        const auto& row=source(frame,base,slot);
        if(!row.valid(frame.data.size(),p.bytes)) return;
        const auto piece=pieceOf_[slot];
        if(p.vertexBytes && (!piece || piece>layouts_.size() || row.vertexBytes!=p.vertexBytes ||
           placed.vertexBytes!=p.vertexBytes || !row.verticesFit(frame.vertices.size()) ||
           uint64_t(p.vertexFirst)+p.vertexBytes>vertices_.size())) return;
        ++out.gliding;
        const float t[]{shown_,progress(clock+period),progress(clock+2*period)};
        if(!(t[2]>t[0])) return;
        // Bit i means different output bytes on interval i. Jumping to the
        // exact goal at t=1 follows AnimationPair::upload. Packed flags that
        // always take the newest value do not count as movement.
        const unsigned possible=(t[1]>t[0]?1u:0u)|(t[2]>t[1]?2u:0u);
        const auto compare=[&](const uint8_t* a,const uint8_t* b,size_t n,bool xyz) noexcept {
            if(!std::memcmp(a,b,n)) return 0u;
            uint8_t samples[3][64];
            for(unsigned k=0;k<3;++k) {
                if(t[k]>=1) std::memcpy(samples[k],b,n);
                else if(xyz) mixVertices(samples[k],a,b,12,{12,0},t[k]);
                else mix(samples[k],a,b,n,t[k]);
            }
            unsigned changed=0;
            for(unsigned k=0;k<2;++k) if(t[k+1]>t[k] && std::memcmp(samples[k],samples[k+1],n))
                changed|=1u<<k;
            return changed;
        };
        const auto* a=from_.data()+p.first;
        const auto* b=frame.data.data()+row.first;
        const size_t clip=16u*unsigned(p.row);
        const auto constants=[&](size_t start,size_t end,unsigned changed) noexcept {
            for(size_t i=start;i<end && changed!=possible;i+=64)
                changed|=compare(a+i,b+i,std::min<size_t>(64,end-i),false);
            return changed;
        };
        const unsigned nonClip=constants(clip+64,p.bytes,constants(0,clip,0));
        unsigned xyz=0;
        if(p.vertexBytes) {
            const auto [stride,offset]=layouts_[piece-1];
            if(stride>=12 && offset<=stride-12)
                for(size_t v=offset;v+12<=p.vertexBytes && xyz!=possible;v+=stride)
                    xyz|=compare(vertices_.data()+p.vertexFirst+v,
                                 frame.vertices.data()+row.vertexOffset+v,12,true);
        }
        const unsigned changed=constants(clip,clip+64,nonClip|xyz);
        if(lane_==AnimationFeed::Lane::Player && p.follow>0 && (changed&1u)) {
            ++out.actual;
            out.outside+=((nonClip|xyz)&1u)!=0;
            out.stream+=xyz&1u;
        }
        for(unsigned k=0;k<2;++k) if(changed&(1u<<k)) {
            auto& step=out.step[k];
            if(lane_==AnimationFeed::Lane::Player) ++step.player;
            else ++step.other;
            step.nonClip+=(nonClip>>k)&1u;
            step.xyz+=(xyz>>k)&1u;
        }
    }
#endif
    // "between" applies to an entire feed. Many slots do not have a
    // previous pose at all, or have the very same bytes at both ends.
    bool changes(unsigned slot,const uint8_t* latest,UINT bytes) const noexcept {
        if(!slot || slot>=slots || !latest) return true;
        const auto& p=parts_[slot];
        if(!p.blend) return false;
        return p.bytes!=bytes || p.first>from_.size() || bytes>from_.size()-p.first ||
               std::memcmp(from_.data()+p.first,latest,bytes)!=0;
    }
    bool blending() const noexcept {return span_>0 && !from_.empty();}
    // Fill one entire verified row directly in a WRITE_DISCARD allocation.
    // A carried row belongs to an older packet and must take the ordinary
    // copy path. Never consult the (potentially write-combined) destination.
    bool writePlaced(unsigned i,const AnimationFrame& frame,unsigned base,const Slice& row,
                     uint8_t* data,uint8_t* stream) const noexcept {
        if(!i || i>=slots || !between() || goal_.get()!=&frame || scene_!=base ||
           &source(frame,base,i)!=&row || !data || (row.vertexBytes && !stream))return false;
        const auto& p=parts_[i];
        if(!p.blend || !row.valid(frame.data.size(),p.bytes) || !row.verticesFit(frame.vertices.size()) ||
           size_t(p.first)+p.bytes>from_.size())return false;
        const auto* now=frame.data.data()+row.first;
        mix(data,from_.data()+p.first,now,p.bytes,shown_);
        // VSSetConstantBuffers1 exposes whole 256-byte units. Preserve the
        // original tail, including any future use of those padding words.
        const size_t padding=AnimationFrame::rounded(p.bytes)-p.bytes;
        if(padding)std::memcpy(data+p.bytes,now+p.bytes,padding);
        if(row.vertexBytes) {
            const auto* vertices=frame.vertices.data()+row.vertexOffset;
            if(pieceOf_[i] && pieceOf_[i]<=layouts_.size() && row.vertexBytes==p.vertexBytes &&
               size_t(p.vertexFirst)+p.vertexBytes<=vertices_.size())
                mixVertices(stream,vertices_.data()+p.vertexFirst,vertices,p.vertexBytes,layouts_[pieceOf_[i]-1],shown_);
            else std::memcpy(stream,vertices,row.vertexBytes);
        }
        return true;
    }
    // Over a copy of the newest packet, or over the rows a pair has placed.
    void write(void* data,void* stream,unsigned base) const noexcept {
        overlay(static_cast<uint8_t*>(data),static_cast<uint8_t*>(stream),base,[](unsigned,const Slice& row)->const Slice& {return row;});
    }
    void write(void* data,void* stream,unsigned base,const std::array<Slice,slots>& placed) const noexcept {
        overlay(static_cast<uint8_t*>(data),static_cast<uint8_t*>(stream),base,[&](unsigned i,const Slice&)->const Slice& {return placed[i];});
    }
    const CameraDelta* camera(unsigned slot) const noexcept {
        if(!moves_ || !follows(slot)) return nullptr;
        return parts_[slot].blend ? &blendSeats_[slot] : goalMoves_ ? &goalSeat_ : nullptr;
    }
    // A piece that missed the last packet still stands where its own
    // sample was. Bring that place to the seat instead.
    static bool carry(CameraDelta& camera,const WalkAvatar& actor,const good_render::Camera& base,
                      Point target) noexcept {
        const auto d=target-Point::read(actor.position);
        if(!actor.valid || !(d.norm2()<reach*reach)) return false;
        shift(camera,base,d);
        return true;
    }
private:
    int8_t follows(const AnimationFeed& feed,unsigned slot) const noexcept {
        return feed.member[slot] && feed.owns(lane_,slot) ? 4 : 0;
    }
    void alignStoppedBody(const AnimationFeed& feed) noexcept {
        // A hard stop already put every part on the new pose. Its clock
        // and feet must land there too, including a stop during rebase or
        // renumber. Keep held rows so the next complete pose can rejoin
        // a missing weapon at the body's actual time. Never advance an
        // independently gliding bystander in a shared lane.
        if(lane_==AnimationFeed::Lane::Player && span_>0) {
            bool any=false,body=false,moving=false;
            for(unsigned i=1;i<slots;++i) {
                any|=parts_[i].blend;
                if(travels(feed,i) && source(*goal_,feed.scene,i).bytes) {
                    body=true;
                    moving|=parts_[i].blend;
                }
            }
            if(!any || (body && !moving)) {
                fromClock_=goalClock_;
                fromPlayer_=player_;
                // Other actors can share this packet. Preserve their
                // interpolation interval when only the player stopped.
                if(!any) span_=0;
#ifdef GW2VR_MOTION_AUDIT
                arrival_.snap(goalClock_);
#endif
            }
        }
    }
    void settle() noexcept {
        if(from_.empty()) return;
        for(auto& p:parts_) p.blend=p.held=false;
        from_.clear();vertices_.clear();
        fromPlayer_=player_;fromClock_=goalClock_;span_=0;
    }
    bool sameLens(const AnimationFeed& feed,const AnimationFrame& f) const noexcept {
        return std::abs(goal_->camera.fov-f.camera.fov)<.0001f &&
            std::abs(goal_->camera.aspect-f.camera.aspect)<.0001f &&
            std::abs(clip_.zScale-feed.reference.zScale)<.0001f && std::abs(clip_.zBias-feed.reference.zBias)<.001f*std::abs(clip_.zBias) &&
            std::abs(clip_.unitsPerMeter-feed.reference.unitsPerMeter)<.001f;
    }
    void readLayouts(const AnimationFeed& feed) {
        pieceOf_.fill(0);layouts_.clear();
        for(const auto& p:feed.pieces) if(p.slot<slots && p.stride && layouts_.size()<255) {
            layouts_.push_back({p.stride,p.offset});
            pieceOf_[p.slot]=uint8_t(layouts_.size());
        }
    }
    void turnRow(uint8_t* data,const Part& p,const CameraDelta& d) const noexcept {
        if(sameCamera(d)) return;
        float m[16];
        std::memcpy(m,data+16*p.row,sizeof m);
        turn(m,p.transpose,clip_,d);
        std::memcpy(data+16*p.row,m,sizeof m);
    }
    void turnRenumbered(const AnimationFeed& feed,const AnimationFrame& f,unsigned i,
                        const Slice& row,const CameraDelta& d) noexcept {
        const auto& p=parts_[i];
        auto* shown=from_.data()+p.first;
        turnRow(shown,p,d);
        if(!row.vertexBytes || !p.transpose)return;
        const auto& was=shownRow(*goal_,feed,i);
        if(was.vertexBytes!=row.vertexBytes || !was.valid(goal_->data.size(),row.bytes))return;
        const auto* previous=goal_->data.data()+was.first;
        const auto* next=f.data.data()+row.first;
        const auto run=PoseLandmarks::read(previous,row.bytes);
        if(run.first!=unsigned(p.row) || run.count!=3)return;
        const auto end=PoseLandmarks::read(next,row.bytes);
        if(run.first!=end.first || run.count!=end.count)return;
        const auto calibrated=[&](const uint8_t* data) {
            float m[16];scenery::Placement view;
            std::memcpy(m,data+16*p.row,sizeof m);
            return scenery::Placement::extract(m,true,clip_,view);
        };
        if(calibrated(previous) && calibrated(next))carryView(shown,previous,next,p,run,clip_,d);
    }
    // The scene's own frame arrives twice, his parts ahead and then whole.
    // The second packet only names the rows anew. The way to it goes on.
    bool renumber(const AnimationFeed& feed,const std::shared_ptr<const AnimationFrame>& frame) {
        const auto& f=*frame;
        CameraDelta d{};
        if(!goal_ || !f.sameInstant(*goal_) || !sameLens(feed,f) || !relativeCamera(goal_->camera,f.camera,d)) return false;
        // The two can still have been measured apart by a hair.
        float off=0;
        for(int k=0;k<9;++k) off=std::max(off,std::abs(d.rotation[k]-(k%4?0.f:1.f)));
        for(float v:d.translation) off=std::max(off,std::abs(v));
        readLayouts(feed);
        bool whole=true;
        const bool moving=blending() && shown_<1;
        for(unsigned i=1;i<slots;++i) {
            auto& p=parts_[i];
            const auto& row=source(f,feed.scene,i);
            const bool joins=p.held && row.bytes && moving && join(p,f,row);
            if(p.held && row.bytes) {p.blend=joins;p.held=false;}
            if(p.blend) {
                p.blend=row.bytes==p.bytes && row.valid(f.data.size(),row.bytes) && row.vertexBytes==p.vertexBytes &&
                        row.verticesFit(f.vertices.size()) && (!p.vertexBytes || pieceOf_[i]);
                if(p.blend && off>1.e-6f)turnRenumbered(feed,f,i,row,d);
                if(p.blend && joins) level(p,from_.data()+p.first,f.data.data()+row.first,fromClock_,goalClock_,
                                            strideEnabled_ ? player_ : Point::read(f.player.position));
            } else if(moving && row.bytes && travels(feed,i) && newcomer(feed,f,i) && !shownRow(*goal_,feed,i).bytes) {
                whole&=arrive(p);
#ifdef GW2VR_MOTION_AUDIT
                if(!whole)block(i);
#endif
            }
        }
        if(!whole) for(unsigned i=1;i<slots;++i) if(travels(feed,i)) parts_[i].blend=false;
        group(feed,f);
        goal_=frame;scene_=feed.scene;
        if(!strideEnabled_)player_=Point::read(f.player.position);
        return true;
    }
    // One of two equal weapons is told from the other by the whole scene only,
    // so his poses that go ahead have no row for it. It stays at the pose it
    // showed and gets the body's moment with the next whole packet. Keep that
    // pose as the start of its way, or it could only jump there and stand
    // beside the hand while the rest of him is still between two poses.
    bool hold(const AnimationFeed& feed,const AnimationFrame& before,unsigned slot,Part& p,float t,const CameraDelta& turnTo) {
        const auto& was=shownRow(before,feed,slot);
        const auto first=next_.size();
        if(was.bytes && was.valid(before.data.size(),was.bytes) && !was.vertexBytes) {
            if(p.row<0 || 16u*(unsigned(p.row)+4)>was.bytes) return false;
            next_.resize(first+was.bytes);
            const auto* goal=before.data.data()+was.first;
            if(p.blend && p.bytes==was.bytes) mix(next_.data()+first,from_.data()+p.first,goal,was.bytes,t);
            else std::memcpy(next_.data()+first,goal,was.bytes);
            p.from=p.blend ? p.from+(player_-p.from)*t : player_;
            p.heldClock=p.blend ? fromClock_+(goalClock_-fromClock_)*t : goalClock_;
            p.bytes=was.bytes;
        } else if(p.held && size_t(p.first)+p.bytes<=from_.size()) {
            next_.resize(first+p.bytes);
            std::memcpy(next_.data()+first,from_.data()+p.first,p.bytes);
        } else return false;
        turnRow(next_.data()+first,p,turnTo);
        p.first=UINT(first);p.vertexFirst=p.vertexBytes=0;
        return true;
    }
    // The kept pose is older than the one the rest of him starts from, by the
    // poses that went ahead without it. Begin where it stood at that moment,
    // on the straight way between its two known poses, so that it is with the
    // body from the first picture on and not only at the end of the way.
    void level(Part& p,uint8_t* mine,const uint8_t* theirs,double from,double goal,Point feet) const noexcept {
        const double whole=goal-p.heldClock;
        const float s=whole>1 ? std::clamp(float((from-p.heldClock)/whole),0.f,1.f) : 0.f;
        mix(mine,mine,theirs,p.bytes,s);
        p.from=p.from+(feet-p.from)*s;
    }
    // The whole packet of the moment he is on the way to has its row.
    bool join(Part& p,const AnimationFrame& f,const Slice& row) const noexcept {
        if(row.bytes!=p.bytes || row.vertexBytes || !row.valid(f.data.size(),row.bytes) || size_t(p.first)+p.bytes>from_.size()) return false;
        const auto *mine=from_.data()+p.first,*theirs=f.data.data()+row.first;
        scenery::Placement view;
        scenery::Rigid old;
        float m[16];
        if(!matrix(theirs,row.bytes,clip_,p,view) || 16u*(unsigned(p.row)+4)>p.bytes) return false;
        std::memcpy(m,mine+16*p.row,sizeof m);
        const Point way=(strideEnabled_ ? player_ : Point::read(f.player.position))-p.from;
        const auto b=PoseLandmarks::read(theirs,row.bytes),a=b.along(mine,row.bytes);
        return standing(m,p.transpose,clip_,old) &&
            apart(old.p-view.model.p,scenery::Rigid::from(f.camera).unrotate(way)*-1.f,3) &&
            old.x.dot(view.model.x)>.3f && old.y.dot(view.model.y)>.3f &&
            a.count==b.count && (a.count<3 || a.distance2(b)<68.f*68.f || sameJoints(a,b,constantsWay(view,f.camera,way)));
    }
    // A part of his that the packet before did not hold, a weapon just drawn,
    // has no way to go and shows the newest pose at once. The rest of him would
    // be a moment behind it, the blade beside the hand. It counts like a part
    // that could not be paired: all of him shows the newest pose once. False
    // if he has to.
    static bool arrive(Part& p) noexcept {
        p.failed=uint8_t(std::min(3,p.failed+1));
        p.alone=p.alone ? p.failed>0 : p.failed==3;
        return p.alone;
    }
    // New to the scene on display: the scene before had no such part. One of
    // two equal weapons is not, its rows only never go ahead. It joins the
    // moment of the body with every whole packet, and the rest of him must
    // not lose its way for that each time.
    static bool newcomer(const AnimationFeed& feed,const AnimationFrame& f,unsigned slot) noexcept {
        return f.scene==feed.scene && !feed.toPrevious[slot];
    }
    bool travels(const AnimationFeed& feed,unsigned slot) const noexcept {
        return feed.sorted ? follows(feed,slot)>0 : parts_[slot].follow>0;
    }
    // Cohorts pair cloth to the skin beneath it, even when neither
    // belongs to the player. Only a cohort that travels with the player
    // can stop his other parts. Until ownership is known keep the whole
    // group together. Never infer separation from just the failing row.
    void group(const AnimationFeed& feed,const AnimationFrame& f) noexcept {
        std::bitset<slots> broken;
        unsigned first=0;
        for(unsigned i=1;i<slots;++i) {
            const auto id=feed.cohort[i];
            if(!id || parts_[i].blend || !source(f,feed.scene,i).bytes) continue;
            if(!first) first=i;
            if(id>=slots) {broken.set();break;}
            broken[id]=true;
        }
        if(!first) return;
        bool stops=!feed.sorted;
        for(unsigned j=1;j<slots && !stops;++j) {
            const auto id=feed.cohort[j];
            stops=id && (id>=slots || (broken[id] && feed.member[j]));
        }
#ifdef GW2VR_MOTION_AUDIT
        if(!stops) otherCoat_=first;
        if(audit::legacyGroups.load(std::memory_order_relaxed)) stops=true;
        if(stops) block(first);
#endif
        for(unsigned j=1;j<slots;++j) {
            const auto id=feed.cohort[j];
            if(id>=slots || broken[id] || (stops && travels(feed,j))) parts_[j].blend=false;
        }
    }
    void adopt(const AnimationFeed& feed,const std::shared_ptr<const AnimationFrame>& frame,double clock,bool smooth) {
#ifdef GW2VR_MOTION_AUDIT
        decision_=1;
        jointSurveys_.clear();
#endif
        const auto& f=*frame;
        const auto before=goal_;
        const float t=progress(clock);
        auto feet=Point::read(f.player.position);
        const double content=f.clock>0 ? f.clock : double(f.time);
        const double lead=before ? content-goalClock_ : 0;
        CameraDelta turnTo{};
        const bool joined=before && sameLens(feed,f) && lead>0 && lead<260 && (feet-player_).norm2()<36.f &&
            relativeCamera(before->camera,f.camera,turnTo);
        clip_=feed.reference;
        const bool playerLane=feed.sorted && lane_!=AnimationFeed::Lane::Others;
        strideSample_={};
        // The rig also measures the inactive route to compare exactly
        // the same packets. Production never inspects disabled controls.
        bool measure=strideEnabled_;
#ifdef GW2VR_RIG
        measure=true;
#endif
        if(!joined || !playerLane || !measure) stride_={};
        else {
            const auto prior=Point::read(before->player.position);
            const auto step=feet-prior;
            Stride::Vote votes;
            strideSample_.feet=feet;strideSample_.game=f.game;
            strideSample_.pivot=Point::read(f.pivot);
            const bool good=Stride::residual(before->camera,prior,f.camera,feet,strideSample_.camera);
            if(step.norm2()>.0001f || f.player.moving || before->player.moving || stride_.active()) {
                for(unsigned i=1;i<slots && votes.count<votes.part.size();++i) if(follows(feed,i)) {
                    const auto& row=source(f,feed.scene,i);
                    const auto& was=shownRow(*before,feed,i);
                    if(!row.valid(f.data.size(),row.bytes) || !was.valid(before->data.size(),row.bytes))continue;
                    // Inspect a copy. Failed probe matrices must not change the blend decision.
                    auto part=parts_[i];
                    scenery::Placement view,old;
                    const auto* now=f.data.data()+row.first;
                    const auto* previous=before->data.data()+was.first;
                    if(!matrix(now,row.bytes,clip_,part,view))continue;
                    float m[16];
                    std::memcpy(m,previous+16*part.row,sizeof m);
                    if(!scenery::Placement::extract(m,part.transpose,clip_,old)) continue;
                    ++strideSample_.candidates;
                    votes.compare({old,clip_,scenery::Rigid::from(before->camera),prior},previous,
                                  {view,clip_,scenery::Rigid::from(f.camera),feet},now,row.bytes,part.row+4);
                }
            }
            stride_.next(strideSample_,votes,step,float(lead),good,strideEnabled_);
            if(strideEnabled_)feet=feet+strideSample_.offset;
        }
        const Point moved=joined ? feet-player_ : Point{};
        const float covered=std::sqrt(moved.norm2());
        const Point shownFeet=fromPlayer_+(player_-fromPlayer_)*t;
        const double shownClock=fromClock_+(goalClock_-fromClock_)*t;
        next_.clear();nextVertices_.clear();
        readLayouts(feed);
        for(unsigned i=1;i<slots;++i) {
            auto& p=parts_[i];
            const auto& row=source(f,feed.scene,i);
            if(!feed.owns(lane_,i) || !row.bytes || !row.valid(f.data.size(),row.bytes)) {
                p.held=!row.bytes && joined && smooth && feed.owns(lane_,i) && travels(feed,i) && hold(feed,*before,i,p,t,turnTo);
                p.blend=false;continue;
            }
            // What was kept for a part without a row is its pose on display.
            const bool kept=p.held && !p.blend && joined && smooth && p.bytes==row.bytes && !row.vertexBytes &&
                            size_t(p.first)+p.bytes<=from_.size() && !shownRow(*before,feed,i).bytes;
            p.held=false;
            const auto* now=f.data.data()+row.first;
            scenery::Placement view,real;
            scenery::Rigid old;
            if(!matrix(now,row.bytes,clip_,p,view)) {
                p.blend=false;if(!feed.sorted) p.follow=feed.cohort[i]?1:0;
                if(joined && smooth) {++report_.why[Place];p.lately=Place;}
                continue;
            }
            // Show what is on display now, seen by the new game camera.
            bool blend=false,compared=false;
            const Point start=kept ? p.from : p.blend ? p.from+(player_-p.from)*t : player_;
            // A runner covers metres between two poses. Compare the pose
            // itself, whichever part of the constants holds the way.
            const bool rides=feed.sorted ? feed.member[i]!=0 : p.follow>0;
            const Point way=rides && joined ? feet-start : Point{};
            if(joined && smooth) if(const auto& was=shownRow(*before,feed,i);kept || (was.bytes==row.bytes && was.valid(before->data.size(),was.bytes))) {
                compared=true;
                const auto first=next_.size();
                next_.resize(first+row.bytes);
                auto* out=next_.data()+first;
                const auto* goal=kept ? from_.data()+p.first : before->data.data()+was.first;
                if(!kept && p.blend && p.bytes==row.bytes) mix(out,from_.data()+p.first,goal,row.bytes,t);
                else std::memcpy(out,goal,row.bytes);
                turnRow(out,p,turnTo);
                float m[16];
                std::memcpy(m,out+16*p.row,sizeof m);
                // Whether both are poses of the same thing is asked of the two
                // real ones. How far it is, of what is on display. That lies
                // between two poses most of the time, where a joint that
                // turned is no exact rotation: from some five degrees on it
                // was not known again, and a runner stopped at every other
                // pose. What was kept has no real pose behind it any more.
                const auto theirs=PoseLandmarks::read(now,row.bytes),last=kept ? theirs : PoseLandmarks::read(goal,row.bytes);
                const bool same=last.count==theirs.count && (theirs.count<3 || last.first==theirs.first);
                float g[16];
                std::memcpy(g,goal+16*p.row,sizeof g);
                const bool read=standing(m,p.transpose,clip_,old) && (kept || scenery::Placement::extract(g,p.transpose,clip_,real));
                const bool close=read && apart(old.p-view.model.p,scenery::Rigid::from(f.camera).unrotate(way)*-1.f,3);
                const bool upright=close && old.x.dot(view.model.x)>.3f && old.y.dot(view.model.y)>.3f;
                const auto matches=[&](const PoseLandmarks& candidate){
                    return upright && same && candidate.count==theirs.count &&
                       (candidate.count<3 || candidate.distance2(theirs)<68.f*68.f ||
                        (rides && sameJoints(candidate,theirs,constantsWay(view,f.camera,way))));
                };
                const bool streamed=upright && same && row.vertexBytes && !kept;
#ifdef GW2VR_MOTION_AUDIT
                const bool monitor=streamed && playerLane && audit::actorProbe.load(std::memory_order_relaxed);
                const bool original=monitor && matches(theirs.along(out,row.bytes));
                const bool carried=streamed && carryView(out,goal,now,p,theirs,clip_,turnTo);
#else
                if(streamed)carryView(out,goal,now,p,theirs,clip_,turnTo);
#endif
                const auto mine=same ? theirs.along(out,row.bytes) : PoseLandmarks{};
                blend=matches(mine);
                Why why=!read ? Place : !close ? Far : !upright ? Turned : Joints;
                // Never substitute a pose. A veto can be lifted only after
                // the immutable draw proves exactly which transforms are
                // reachable. The camera, ownership, placement, turn, and
                // clothing checks still apply independently.
                if(!blend && upright && !kept && !row.vertexBytes && !was.vertexBytes &&
                   playerLane && feed.his(i) && feed.selected[i] && !feed.streamed[i] &&
#ifdef GW2VR_MOTION_AUDIT
                   allowProof_ && audit::checkJoints.load(std::memory_order_relaxed) &&
#endif
                   feed.toPrevious[i] && feed.jointKeys) {
                    const auto& evidence=(*feed.jointKeys)[i];
                    if(evidence && !evidence->known() && useJointDemand())evidence->request();
                    if(evidence && evidence->row(row.bytes)) {
#ifdef GW2VR_MOTION_AUDIT
                        ++sourceReport_.jointTested;
                        if(!useJointDemand()) {
                            blend=evidence->agrees(row.bytes,unsigned(p.row),goal,now,out,
                                                   audit::checkPalette.load(std::memory_order_relaxed));
                            if(!blend && same && audit::checkTail.load(std::memory_order_relaxed))
                                blend=evidence->samePrefix(row.bytes,unsigned(p.row),last,theirs,mine);
                        }
                        if(!blend && (useJointDemand() || audit::checkAffine.load(std::memory_order_relaxed)))
#endif
                        {
                            const auto failure=evidence->compare(row.bytes,unsigned(p.row),goal,now,out);
                            blend=!failure;
#ifdef GW2VR_MOTION_AUDIT
                            sourceReport_.failure|=failure;
                            sourceReport_.affine+=blend;
#endif
                        }
#ifdef GW2VR_MOTION_AUDIT
                        sourceReport_.jointAccepted+=blend;
#endif
                    }
                }
#ifdef GW2VR_MOTION_AUDIT
                if(monitor) {
                    ++sourceReport_.streamsChecked;
                    sourceReport_.streamsMoved+=carried;
                    sourceReport_.streamsRescued+=!original && blend;
                    sourceReport_.streamsLost+=original && !blend;
                }
                if(!blend && why==Joints && rides) {
                    if(!same || mine.count!=theirs.count) ++jointShape_;
                    else ++jointFar_;
                }
                if(!blend && why==Joints && !kept && playerLane && audit::actorProbe.load(std::memory_order_relaxed)) {
                    const auto a=scenery::Rigid::from(before->camera),b=scenery::Rigid::from(f.camera);
                    jointSurveys_.push_back(audit::JointSurvey::make(i,now,goal,theirs,last,mine,row.bytes,
                        unsigned(p.row),p.transpose,clip_,{view,clip_,b,Point::read(f.player.position)},
                        {real,clip_,a,Point::read(before->player.position)},a,b));
                }
                if(!blend && why==Joints && !sourceReport_.beyond && (rides || row.vertexBytes)) {
                    auto& a=sourceReport_;
                    a.beyond=row.vertexBytes?2:1;
                    a.first=theirs.first;a.count=theirs.count;
                    a.priorFirst=last.first;a.priorCount=last.count;
                }
#endif
                const auto vat=nextVertices_.size();
                if(blend && row.vertexBytes) {
                    const auto id=pieceOf_[i];
                    blend=id && was.vertexBytes==row.vertexBytes && was.verticesFit(before->vertices.size()) &&
                          row.verticesFit(f.vertices.size());
                    why=blend ? Flown : Cloth;
                    if(blend) {
                        nextVertices_.resize(vat+row.vertexBytes);
                        const auto* v=before->vertices.data()+was.vertexOffset;
                        if(p.blend && p.vertexBytes==row.vertexBytes)
                            mixVertices(nextVertices_.data()+vat,vertices_.data()+p.vertexFirst,v,row.vertexBytes,layouts_[id-1],t);
                        else std::memcpy(nextVertices_.data()+vat,v,row.vertexBytes);
                        blend=nearVertices(nextVertices_.data()+vat,f.vertices.data()+row.vertexOffset,row.vertexBytes,
                                           layouts_[id-1].first,layouts_[id-1].second,2*clip_.unitsPerMeter);
                        if(!blend) nextVertices_.resize(vat);
                    }
                }
                if(blend) {
#ifdef GW2VR_MOTION_AUDIT
                    if(monitor && !original)++sourceReport_.streamsUsed;
#endif
                    p.first=UINT(first);p.bytes=row.bytes;p.from=start;
                    p.vertexFirst=UINT(vat);p.vertexBytes=row.vertexBytes;
                    if(kept) level(p,out,now,shownClock,content,feet);
                } else {next_.resize(first);++report_.snapped;++report_.why[why];p.lately=uint8_t(why);}
            } else {
                p.lately=uint8_t(was.bytes ? Size : Fresh);++report_.why[p.lately];
#ifdef GW2VR_MOTION_AUDIT
                if(!was.bytes && row.vertexBytes && !sourceReport_.gap)
                    missingStream(feed,*before,i,rides);
#endif
            }
            p.blend=blend;
            if(compared) {
                p.failed=uint8_t(blend ? p.failed-(p.failed>0) : std::min(3,p.failed+1));
                p.alone=p.alone ? p.failed>0 : p.failed==3;
            } else if(joined && smooth && newcomer(feed,f,i) && !shownRow(*before,feed,i).bytes) arrive(p);
            if(feed.sorted) continue;
            const auto at=place(now,row.bytes,view,clip_,f.camera,feet);
            if(feed.cohort[i]) {p.follow=4;p.placed=false;}
            else judge(p,at,moved,feed.priority[i] && PlayerGeometry::Local::nearby(at));
        }
        // So must a hand and what it holds. A part that keeps failing is
        // left alone, or it would take the smooth motion from all others.
        const auto member=[&](unsigned i){return parts_[i].follow>0 && source(f,feed.scene,i).bytes;};
        if(feed.sorted) for(unsigned i=1;i<slots;++i) parts_[i].follow=follows(feed,i);
        if(playerLane && joined) sway(feed,f,covered);
        bool whole=true;
        std::bitset<slots> refused;
        for(unsigned i=1;i<slots;++i) {
            refused[i]=member(i) && parts_[i].failed && !parts_[i].alone && !parts_[i].blend;
#ifdef GW2VR_MOTION_AUDIT
            if(refused[i])block(i);
#endif
            whole&=!refused[i];
        }
        if(!whole) for(unsigned i=1;i<slots;++i) if(member(i)) parts_[i].blend=false;
        if(joined && smooth) {
            report_.stopped=!whole;
            // The first one that did not glide names the reason for all.
            if(!whole) for(unsigned i=1;i<slots;++i) if(member(i) && parts_[i].failed && !parts_[i].alone && refused[i]) {++report_.halt[parts_[i].lately];break;}
            for(unsigned i=1;i<slots;++i) report_.alone+=member(i) && parts_[i].alone;
        }
        group(feed,f);
#ifdef GW2VR_MOTION_AUDIT
        if(joined && blocker_ && blocker_<slots && source(f,feed.scene,blocker_).vertexBytes &&
           !shownRow(*before,feed,blocker_).bytes)
            missingStream(feed,*before,blocker_,feed.sorted ? feed.member[blocker_]!=0 : travels(feed,blocker_));
#endif
        from_.swap(next_);vertices_.swap(nextVertices_);
        goal_=frame;scene_=feed.scene;
        player_=feet;goalClock_=content;
        begun_=clock;
        if(!joined || from_.empty()) {
            fromPlayer_=feet;fromClock_=content;span_=0;
#ifdef GW2VR_MOTION_AUDIT
            arrival_.snap(content);
#endif
            for(auto& p:parts_) p.blend=p.held=false;
            return;
        }
        fromPlayer_=shownFeet;fromClock_=shownClock;
        // Play at the speed the game animates. Keep just enough in hand
        // for the usual gap between two samples, and catch up after a
        // longer one instead of falling behind. A game the eyes leave little
        // of the card shows four to ten poses a second. That is its usual
        // gap then: with at most 100 ms in hand he ran through every way and
        // stood until the next pose, a third of the time at six a second.
        // Poses further apart than 260 ms are not joined: a part that turns
        // goes straight from one pose to the other, and the longer the way,
        // the further that is from the arc the rest of him takes.
        // One long frame of a fast game must not keep him far behind after
        // it, so the usual gap can at most double with each pose.
        const float longest=wide_?std::clamp(2*gap_,120.f,260.f):120.f;
        const float pace=std::clamp(float(lead),8.f,longest);
        gap_+=.2f*(pace-gap_);
        spread_+=.2f*(std::min(112.f,std::abs(pace-gap_))-spread_);
        // Above 100 ms no more than the usual gap itself: what is still in hand
        // when the next pose comes makes the next way longer, and while he
        // turns a longer way is a straighter one.
        const float reserve=std::clamp(gap_+1.6f*spread_,12.f,wide_?std::max(100.f,gap_):100.f);
        const float remaining=float(content-shownClock);
        span_=remaining/std::clamp(remaining/reserve,.8f,4.f);
#ifdef GW2VR_MOTION_AUDIT
        arrival_.adopt(content,clock,f.offeredMs,reserve);
#endif
    }
    // A tick between the reported player and his draws shakes the body on
    // its feet while he runs. Compare both readings, change nothing.
    void sway(const AnimationFeed& feed,const AnimationFrame& f,float way) noexcept {
        const auto feet=Point::read(f.player.position);
        for(unsigned i=1;i<slots;++i) {
            auto& p=parts_[i];
            const auto& row=source(f,feed.scene,i);
            scenery::Placement view;
            if(p.follow<=0 || !row.bytes || p.row<0 || !matrix(f.data.data()+row.first,row.bytes,clip_,p,view)) {p.placed=false;continue;}
            const PartAnchor anchor(view,clip_,scenery::Rigid::from(f.camera),feet);
            Point at;
            const auto key=anchor.find(f.data.data()+row.first,row.bytes,p.row+4,at);
            if(!key || anchor.middle(f.data.data()+row.first,row.bytes,key,at)<3 || TravelTrace::radius(at)>.75f) {p.placed=false;continue;}
            const auto moved=Point::read(f.pivot);
            if(p.placed && way>.05f && !report_.swayed) {
                report_.sway[0]=TravelTrace::radius(at-p.at);
                report_.sway[1]=TravelTrace::radius(at-moved-p.shifted);
                report_.swayed=1;
            }
            p.at=at;p.shifted=at-moved;p.placed=true;
        }
    }
#ifdef GW2VR_MOTION_AUDIT
    // The first missing row need not be the one that vetoed the body.
    void missingStream(const AnimationFeed& feed,const AnimationFrame& before,unsigned i,bool rides) noexcept {
        auto& a=sourceReport_;
        a.gapSlot=i;a.gap=rides?2:1;a.prior=1+unsigned(before.capture);
        const auto slot=before.scene==feed.scene ? i : before.scene==feed.scene+1 ?
            unsigned(before.fromPrevious[i]) : before.scene+1==feed.scene ? unsigned(feed.toPrevious[i]) : 0u;
        a.relation=before.scene==feed.scene?1:before.scene>feed.scene?2:3;
        a.cause=slot && slot<slots ? before.baseCause[slot] : 10;
        a.sibling=slot && slot<slots ? before.baseSibling[slot] : 0;
    }
#endif
    // The previous packet may belong to the scene before this one.
    static const Slice& shownRow(const AnimationFrame& f,const AnimationFeed& feed,unsigned slot) noexcept {
        unsigned id=0;
        if(f.scene==feed.scene) id=slot;
        else if(f.scene==feed.scene+1) id=f.fromPrevious[slot];
        else if(f.scene+1==feed.scene) id=feed.toPrevious[slot];
        return f.rows[id<slots ? id : 0];
    }
};
} // namespace vr
