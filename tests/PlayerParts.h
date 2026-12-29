#pragma once
#include "AnimationFrame.h"
#include "PartAnchor.h"

namespace vr {
// Decides which draws of a complete scene belong to the player: his body,
// clothes, weapons and mount. They are moved to the seat together. A draw
// that isn't in this list stays where the game drew it, whatever else moves.
// One owner, on the capture worker. No game object or address is kept.
//
// The rules in order of strength:
// 1. It travelled with him, or it stood still while he moved.
// 2. A new part that hangs closer to him than to any other body is his
//    until it proves otherwise. A drawn weapon shall not trail behind.
// 3. Anything else waits for proof and stays in place.
class PlayerParts {
public:
    enum Member : uint8_t { None, New, Proven };
    using Stats=scenery::PartsEvidence;
private:
    using Point=scenery::Point;
    using Sign=TravelTrace::Sign;
    static constexpr float touch=1.6f,range=5,axis=.75f; // metres
    static constexpr unsigned maxItems=512,maxRecords=1024,settle=8;
    enum class State : uint8_t { Open, New, Proven, Refused };
    struct Record {
        uint64_t key{};
        TravelTrace trace;
        Point at{},world{};
        scenery::RigidBlock block{};
        State state{};
        uint8_t same{};
        bool distant{},skeleton{},strict{};
        unsigned row{},seen{},steps{};
        float idle{};
        bool member() const noexcept {return state==State::New || state==State::Proven;}
    };
    struct Item {
        uint64_t key{};
        Snapshot* draw{};
        Point at{},world{};
        scenery::RigidBlock block{};
        unsigned row{},record{};
        bool skin{},skeleton{},matched{};
    };
    std::vector<Record> records_;
    std::vector<Item> items_;
    std::vector<Point> bodies_;
    Point feet_{},step_{};
    unsigned clock_{},born_{};
    bool valid_{};

    static uint64_t shape(const Snapshot& s) noexcept {
        // A stream keeps its triangles, not the length of its buffer.
        uint64_t h=uint64_t(s.stride)*31+s.triangles().size();
        const auto add=[&](uint64_t n){h=(h^n)*1099511628211ull;};
        const auto sample=[&](const auto& v){
            add(v.size());
            for(size_t i=0;i<24 && i<v.size();++i) add(v[(v.size()-1)*i/23]);
        };
        if(!s.transientGeometry) add(s.vertexRange()?s.vbBytes:s.vb.size());
        sample(s.triangles());sample(s.vs->code);add(s.cb.size());add(unsigned(s.overlay));
        return h?h:1;
    }
    // Neighbouring draws mostly share one projection. Reading it is the
    // expensive part, so remember the last few.
    struct Projections {
        struct Entry {float m[16];unsigned row{};bool used{};ClipSource clip{};scenery::Placement view{};};
        std::array<Entry,4> entries{};
        unsigned next{};
        const Entry* get(const std::vector<uint8_t>& cb,const ClipSource& clip) noexcept {
            for(const auto& e:entries)
                if(e.used && size_t(e.row)*16+64<=cb.size() && !std::memcmp(e.m,cb.data()+16*e.row,sizeof e.m) &&
                   !std::memcmp(&e.clip,&clip,sizeof clip)) return &e;
            const auto rows=std::min<size_t>(cb.size(),1024)/16;
            Entry e;
            for(unsigned r=0;r+4<=rows;++r) {
                std::memcpy(e.m,cb.data()+16*r,sizeof e.m);
                if(!scenery::Placement::extract(e.m,false,clip,e.view) && !scenery::Placement::extract(e.m,true,clip,e.view)) continue;
                e.row=r;e.used=true;e.clip=clip;
                auto& slot=entries[next++%entries.size()];
                slot=e;
                return &slot;
            }
            return nullptr;
        }
    };
    // Cloth can arrive already posed, without a transform of its own.
    static bool vertices(const Snapshot& s,const PartAnchor& anchor,Point& out) noexcept {
        const auto offset=PlayerGeometry::position(s);
        if(offset==UINT_MAX || s.vb.empty() || s.triangles().empty()) return false;
        Point lo{FLT_MAX,FLT_MAX,FLT_MAX},hi{-FLT_MAX,-FLT_MAX,-FLT_MAX};
        const size_t n=s.triangles().size(),step=std::max<size_t>(1,n/192);
        for(size_t i=0;i<n;i+=step) {
            const size_t at=size_t(s.triangles()[i])*s.stride+offset;
            if(at+12>s.vb.size()) return false;
            float v[3];
            std::memcpy(v,s.vb.data()+at,sizeof v);
            const auto p=anchor.local(Point::read(v));
            if(!PartAnchor::close(p)) return false;
            lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
            hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
        }
        out=(lo+hi)*.5f;
        return (hi-lo).norm2()<16;
    }
    void collect(std::vector<Snapshot>& draws,const ClipSource* sources,size_t count,const ClipSource& common,
                 const scenery::Rigid& camera,Projections& views,Stats& stats) {
        for(size_t i=0;i<draws.size();++i) {
            auto& s=draws[i];
            s.rider=None;
            const auto& clip=sources && i<count ? sources[i] : common;
            if(!clip.valid() || !s.vs || s.triangles().empty() || s.instanceStride || s.instanceCount!=1 ||
               !s.instances.empty() || s.particle.group || s.cb.size()<64 || s.cb.size()%16) continue;
            const auto* p=views.get(s.cb,clip);
            if(!p) continue;
            const PartAnchor anchor(p->view,clip,camera,feet_);
            const auto* data=s.cb.data();
            const auto bytes=unsigned(s.cb.size());
            Item item;
            item.skin=scenery::skinned(s);
            item.row=anchor.find(data,bytes,p->row+4,item.at,item.skin?PartAnchor::maxRows:PartAnchor::rigidRows);
            if(item.row) {
                item.block.data={};
                // By columns the place is in the last register.
                const unsigned first=(item.row-1)/2+((item.row-1)&1);
                std::memcpy(item.block.data.data(),data+16*first,sizeof item.block.data);
                item.skeleton=item.skin && anchor.middle(data,bytes,item.row,item.at)>=3;
            } else if(s.transientGeometry) {
                if(!vertices(s,anchor,item.at)) {
                    item.at=anchor.local({});
                    if(!PartAnchor::close(item.at)) {stats.unplaced+=s.vb.empty() && !s.animatedVertices;continue;}
                }
            } else {
                // The projection itself can place the object.
                item.at=anchor.local({});
                if(!PartAnchor::close(item.at)) continue;
            }
            if(TravelTrace::radius(item.at)>range || item.at.y<-3 || item.at.y>6) continue;
            item.world=item.at+feet_;
            item.draw=&s;
            item.key=shape(s);
            items_.push_back(item);
        }
    }
    static float distance(const Record& r,const Item& i) noexcept {
        const float with=(r.at-i.at).norm2(),still=(r.world-i.world).norm2();
        return r.state==State::Refused && !r.skeleton ? still : r.state==State::Proven ? with : std::min(with,still);
    }
    // Equal shapes are told apart by where they were. Work from the best
    // pair down, so two crossing bodies don't trade places.
    void match() {
        std::sort(items_.begin(),items_.end(),[](const Item& a,const Item& b){return a.key<b.key;});
        std::sort(records_.begin(),records_.end(),[](const Record& a,const Record& b){return a.key<b.key;});
        size_t r=0;
        for(size_t i=0;i<items_.size();) {
            const auto key=items_[i].key;
            size_t last=i;
            while(last<items_.size() && items_[last].key==key) ++last;
            while(r<records_.size() && records_[r].key<key) ++r;
            size_t end=r;
            while(end<records_.size() && records_[end].key==key) ++end;
            for(size_t round=std::min({last-i,end-r,size_t(24)});round;--round) {
                float best=4; // two metres
                size_t a=last,b=end;
                for(size_t x=i;x<last;++x) if(!items_[x].matched)
                    for(size_t y=r;y<end;++y) if(records_[y].seen!=clock_)
                        if(const float d=distance(records_[y],items_[x]);d<best) {best=d;a=x;b=y;}
                if(a==last) break;
                items_[a].matched=true;items_[a].record=unsigned(b);
                records_[b].seen=clock_;
            }
            r=end;i=last;
        }
    }
    static bool late(const Snapshot& s) noexcept {return s.surfaceOnly || s.overlay!=OverlayBlend::None;}
    float nearestBody(Point at) const noexcept {
        float best=FLT_MAX;
        for(const auto& b:bodies_) best=std::min(best,TravelTrace::radius(at-b));
        return best;
    }
    // May a part that was never seen before be taken for his? A weapon he
    // draws has to follow at once and can be as far away as a prop. Known
    // limit: a rigid prop that first appears within 1.6 m of him while he
    // runs moves along until the next scene shows it standing still. Only
    // in the first scenes after a map change is the distance 0.6 m.
    bool likely(const Item& i,bool settled) const noexcept {
        const float r=TravelTrace::radius(i.at);
        if(late(*i.draw)) return false;
        if(i.skeleton) return r<=axis;
        if(!PlayerGeometry::Local::nearby(i.at) || nearestBody(i.at)<=r) return false;
        // Something he ran up to since the last scene is new as well.
        if((i.at+step_).norm2()>=16) return false;
        return settled || r<=.6f;
    }
    void judge(Record& r,const Item& i,bool exact,bool foreign) noexcept {
        const float radius=TravelTrace::radius(i.at);
        const bool body=i.skeleton && radius>axis;
        // Somebody who walks about while he stands is somebody else.
        if(body && step_.norm2()<.01f*.01f) {
            r.idle+=std::sqrt((i.at-r.at).norm2());
            if(r.idle>1) refuse(r);
        }
        const auto sign=r.trace.observe(i.at,feet_,exact);
        // A living character never holds a tool at exactly one place.
        r.same=!i.skin && i.row && r.block==i.block ? uint8_t(std::min(255,r.same+1)) : uint8_t(0);
        if(r.state==State::New && r.same>=2) r.state=State::Open;
        if(sign==Sign::Still && (r.state==State::New || r.trace.apart>=(r.state==State::Proven?3.f:.25f))) refuse(r);
        // Someone running alongside keeps pace too, but not for long at
        // the same distance. Another body and what hangs on it have to
        // stay together with the player over a longer path, and lose
        // their place as soon as they drift away.
        const float spread=r.trace.high-r.trace.low;
        if(r.strict && r.state==State::Proven && spread>.4f) {r.state=State::Open;r.trace.path=0;r.steps=0;}
        r.steps=r.trace.path<=0 ? 0 : sign==Sign::With ? r.steps+1 : r.steps;
        if(sign!=Sign::With || r.state==State::Proven || radius>(i.skeleton?2.5f:3.5f)) return;
        const bool strict=r.distant || (foreign && !i.skeleton);
        if(r.trace.path<(strict?6.f:body?1.f:.25f) || ((strict || body) && spread>.25f) || (strict && r.steps<12)) return;
        r.state=State::Proven;r.strict=strict || body;
    }
    static void refuse(Record& r) noexcept {r.state=State::Refused;r.distant=true;r.steps=0;}
public:
    void reset() noexcept {
        records_.clear();items_.clear();bodies_.clear();
        clock_=born_=0;valid_=false;
    }
    // The set is written to the draws and, for parts with a pose binding,
    // to the feed. Call before the feed is released to the renderer.
    Stats update(const good_render::Camera& camera,const WalkAvatar& avatar,std::vector<Snapshot>& draws,
                 std::vector<Snapshot>& surfaces,const SurfaceMesh& mesh,AnimationFeed* feed,bool exact) {
        Stats stats;
        const auto view=scenery::Rigid::from(camera);
        const auto feet=Point::read(avatar.position);
        if(!avatar.valid || mesh.parts.empty() || !scenery::nearPoint(view.x.cross(view.y),view.z,.001f)) {
            valid_=false;
            for(auto* set:{&draws,&surfaces}) for(auto& s:*set) s.rider=None;
            return stats;
        }
        ++clock_;
        // In a new place nothing nearby is known, except his own gear.
        if(!valid_ || !scenery::nearPoint(feet,feet_,6)) {
            records_.erase(std::remove_if(records_.begin(),records_.end(),
                [](const Record& r){return r.state!=State::Proven;}),records_.end());
            for(auto& r:records_) {r.trace={};r.world=r.at+feet;}
            born_=clock_;
        }
        step_=valid_?feet-feet_:Point{};
        valid_=true;feet_=feet;
        items_.clear();bodies_.clear();
        std::vector<ClipSource> sources(draws.size());
        for(const auto& p:mesh.parts) if(p.draw<sources.size()) sources[p.draw]=p.source;
        const auto common=feed && feed->reference.valid() ? feed->reference : mesh.parts.front().source;
        Projections views;
        collect(draws,sources.data(),sources.size(),common,view,views,stats);
        collect(surfaces,nullptr,0,common,view,views,stats);
        if(items_.size()>maxItems) {
            std::nth_element(items_.begin(),items_.begin()+maxItems,items_.end(),
                [](const Item& a,const Item& b){return a.at.norm2()<b.at.norm2();});
            items_.resize(maxItems);
        }
        stats.close=unsigned(items_.size());
        match();
        const bool settled=clock_-born_>=settle;
        // Bodies first. A saddle belongs to whoever has the mount.
        for(const bool skeletons:{true,false}) for(auto& i:items_) {
            if(i.skeleton!=skeletons) continue;
            const bool foreign=nearestBody(i.at)<TravelTrace::radius(i.at);
            if(!i.matched) {
                if(records_.size()>=maxRecords) continue;
                Record r;
                r.key=i.key;r.distant=TravelTrace::radius(i.at)>touch || (i.skeleton && !settled && TravelTrace::radius(i.at)>axis);
                r.state=likely(i,settled)?State::New:State::Open;
                // Another level of detail of a thing known to stand here.
                for(const auto& old:records_) if(old.state==State::Refused) {
                    r.distant|=old.key==i.key; // or somebody who moved on
                    if(scenery::nearPoint(old.world,i.world,.02f)) {r.state=State::Refused;break;}
                }
                r.trace.observe(i.at,feet_,exact);
                i.record=unsigned(records_.size());i.matched=true;
                records_.push_back(r);
            } else judge(records_[i.record],i,exact,foreign);
            auto& r=records_[i.record];
            r.at=i.at;r.world=i.world;r.block=i.block;r.row=i.row;r.skeleton=i.skeleton;r.seen=clock_;
            if(i.skeleton && !r.member()) bodies_.push_back(i.at);
        }
        for(const auto& i:items_) if(i.matched) {
            const auto s=records_[i.record].state;
            i.draw->rider=s==State::Proven?Proven:s==State::New?New:None;
        }
        // Glow and trails hang on something. Take them along from the
        // first scene if that something is his.
        for(const auto& i:items_) if(i.matched && !i.draw->rider && records_[i.record].state==State::Open && late(*i.draw))
            for(const auto& j:items_) if(j.draw->rider && !late(*j.draw) && scenery::nearPoint(i.at,j.at,.1f)) {
                i.draw->rider=New;break;
            }
        if(feed) {
            // A body and the clothing streamed for it are one thing. Its
            // skin says whose it is.
            std::array<uint8_t,AnimationFrame::maxSlots+1> group{};
            const auto tag=[&](const Snapshot& s)->unsigned {
                return s.animationSlot && s.animationSlot<=AnimationFrame::maxSlots ? feed->cohort[s.animationSlot] : 0;
            };
            for(const auto& s:draws) if(const auto g=tag(s);g && scenery::skinned(s)) group[g]=std::max(group[g],s.rider);
            feed->member.fill(0);
            for(auto& s:draws) {
                if(const auto g=tag(s)) s.rider=group[g];
                if(s.animationSlot && s.animationSlot<=AnimationFrame::maxSlots) feed->member[s.animationSlot]=s.rider;
            }
            feed->sorted=true;
        }
        for(auto* set:{&draws,&surfaces}) for(const auto& s:*set) {
            stats.members+=s.rider!=None;stats.fresh+=s.rider==New;
        }
        records_.erase(std::remove_if(records_.begin(),records_.end(),[&](const Record& r){
            return clock_-r.seen>(r.state==State::Proven?120u:30u);
        }),records_.end());
        return stats;
    }
};
} // namespace vr
