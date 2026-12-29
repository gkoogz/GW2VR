#pragma once
#include "InstanceHistory.h"
#include <limits>

namespace vr::scenery {
// Tokens have meaning only in a single capture stream. A token is never
// sufficient to draw an object. Every new scene must explicitly permit it.
// Unknown world batches and verified instance groups keep their old path.
using Token=uint64_t;
inline constexpr Token unlocated=0,liveOnly=1;
struct Fringe {
    struct Permit {
        Token token{};
        bool used{},resident{};
    };
#ifdef GW2VR_FRAME_AUDIT
    unsigned sample{};
#endif
    MotionPermits motion;
    InstancePlan instances;
    std::vector<Token> tags;
    std::vector<Permit> missing;
    static constexpr unsigned maxAge=1600;
    Token tag(unsigned index) const noexcept {return index<tags.size()?tags[index]:unlocated;}
    auto find(Token id) noexcept {
        return std::lower_bound(missing.begin(),missing.end(),id,
            [](const Permit& a,Token b){return a.token<b;});
    }
    bool available(Token id) noexcept {
        if(id<=liveOnly || missing.empty()) return false;
        auto it=find(id);
        return it!=missing.end() && it->token==id && !it->used;
    }
    void resident(Token id) noexcept {
        auto it=find(id);
        if(it!=missing.end() && it->token==id) it->resident=true;
    }
    bool needs(Token id) noexcept {
        auto it=find(id);
        return it!=missing.end() && it->token==id && !it->resident;
    }
    bool claim(Token id) noexcept {
        if(id<=liveOnly || missing.empty()) return false;
        auto it=find(id);
        if(it==missing.end() || it->token!=id || it->used) return false;
        it->used=true;
        return true;
    }
};

// Bounded, world-space, positive permission for off-screen static objects.
// No buffers, textures or pointers to the game outlive the capture. The
// renderer can reuse only resources it has already leased for eye replay.
class Catalog {
    struct Record {
        uint64_t key{};
        Placement pose{};
        Token id{};
        uint64_t first{},seen{};
        Point start{},direction{},feet{};
        unsigned count{};
        bool baseline{},inside{};
        bool stable() const noexcept {
            return baseline && inside && count>=3 && seen-first>=150;
        }
    };
    // Limit ambiguous duplicate groups rather than doing unbounded pair
    // matching on forests, particle bursts or scenes full of copies.
    static constexpr unsigned maxCopies=16;
    // Apply the same margin to the local player and other bodies. A
    // separate model on a mount may have a pivot beyond the rider.
    static constexpr float safetyRadius=3.25f;
    std::vector<Record> old_,next_;
    std::vector<Point> occupied_;
    std::vector<uint64_t> unplaced_;
    unsigned sequence_{};
    uint64_t time_{};
    Point lastFeet_{};
    Token serial_{liveOnly};
    struct View {
        Rigid camera;
        Point feet;
        float h,v;
        uint64_t now;
        const std::vector<Point>& actors;
        bool valid() const noexcept {
            return h>0 && v>0 && h<8 && v<8 &&
                nearPoint(camera.x.cross(camera.y),camera.z,.001f) &&
                nearPoint(camera.p,feet,43.f);
        }
        bool nearby(Point p) const noexcept {
            if(!nearPoint(p,feet,96.f) || nearPoint(p,feet,safetyRadius) ||
               nearPoint(p,camera.p,1.f)) return false;
            // Veto a second rigid draw near a skeletal actor, including
            // equipment whose own layout has no bone or weight fields.
            auto i=std::lower_bound(actors.begin(),actors.end(),p.x-safetyRadius,
                [](Point q,float x){return q.x<x;});
            for(;i!=actors.end() && i->x<=p.x+safetyRadius;++i)
                if(nearPoint(p,*i,safetyRadius)) return false;
            return true;
        }
        // Positive inset requires a previous witness IN the source view.
        // An expanded current view treats ambiguous edge cases as live.
        bool covers(Point p,float inset) const noexcept {
            const Point q=camera.local(p);
            return q.z>.05f && std::abs(q.x)+inset<=q.z*h && std::abs(q.y)+inset<=q.z*v;
        }
    };
    static bool sameObject(const Record& before,const Landmark& now) noexcept {
        return before.pose.sameScale(now.placement) &&
               before.pose.model.agrees(now.placement.model,.00035f,.022f);
    }
    bool replaced(Point p) const noexcept {
        // A different LOD, shader or model near this pivot wins even
        // if the original key is no longer present. Bound dense columns.
        auto i=std::lower_bound(occupied_.begin(),occupied_.end(),p.x-.35f,
            [](Point q,float x){return q.x<x;});
        unsigned checks=0;
        for(;i!=occupied_.end() && i->x<=p.x+.35f;++i)
            if(++checks>96 || nearPoint(*i,p,.35f)) return true;
        return false;
    }
    void carry(const Record& before,const View& view,Fringe& out,Evidence& stats) {
        const Point p=before.pose.model.p;
        if(!before.stable() || view.now-before.seen>Fringe::maxAge ||
           !nearPoint(before.feet,view.feet,5.f) || !view.nearby(p) ||
           view.covers(p,-.15f) || replaced(p) || next_.size()>=capacity) {
            ++stats.retired;
            return;
        }
        next_.push_back(before);
        out.missing.push_back({before.id});
    }
public:
    static constexpr unsigned capacity=2048;
    void reset() noexcept {
        sequence_=0;time_=0;old_.clear();next_.clear();occupied_.clear();unplaced_.clear();
        // Do not reuse a token from a previous map, even if its old
        // angle resources have not reached the retirement queue yet.
    }
    size_t size() const noexcept {return old_.size();}
    Fringe update(const good_render::Camera& camera,const WalkAvatar& avatar,
                  const std::vector<Snapshot>& draws,const std::vector<Landmark>& landmarks,
                  unsigned sequence,uint64_t now,Evidence& stats,const std::vector<Point>& actors={}) {
        Fringe out;
        const auto v=std::tan(camera.fov*.5f);
        const View view{Rigid::from(camera),Point::read(avatar.position),v*camera.aspect,v,now,actors};
        if(!avatar.valid || !view.valid() || !sequence || !now || landmarks.empty()) {
            reset();
            return out;
        }
        if(sequence!=sequence_+1 || now<time_ || now-time_>400 ||
           !nearPoint(lastFeet_,view.feet,6.f)) reset();
        sequence_=sequence;time_=now;lastFeet_=view.feet;
        out.tags.resize(draws.size());
        next_.clear();occupied_.clear();
        for(const auto& m:landmarks) {
            if(m.draw>=draws.size()) continue;
            const auto p=m.placement.model.p;
            // The common world-to-clip matrix identifies no particular
            // prop. Never infer an object at its arbitrary origin.
            if(p.norm2()<.0625f || !nearPoint(p,view.feet,96.f)) continue;
            occupied_.push_back(p);
            out.tags[m.draw]=liveOnly;
        }
        std::sort(occupied_.begin(),occupied_.end(),[](Point a,Point b){return a.x<b.x;});
        // Newly skinned, uncalibrated or unreadable placements are NOT
        // disappearance evidence. A known mesh drawing in any of those
        // paths must revoke its old location, including outside the cone.
        unplaced_.clear();
        if(!old_.empty()) {
            for(size_t i=0;i<draws.size();++i) {
                const auto& s=draws[i];
                if(out.tags[i]==unlocated && s.vs && s.triangles().size()>=36 && !s.surfaceOnly)
                    unplaced_.push_back(signature(s));
            }
            std::sort(unplaced_.begin(),unplaced_.end());
        }
        // Both streams are sorted by shape. The transform, not a mesh
        // hash alone, distinguishes two trees made from the same asset.
        size_t a=0,b=0;
        while(a<old_.size() || b<landmarks.size()) {
            const auto key=a==old_.size()?landmarks[b].key:b==landmarks.size()?old_[a].key:
                           std::min(old_[a].key,landmarks[b].key);
            const size_t earlier=a,fresh=b;
            while(a<old_.size() && old_[a].key==key) ++a;
            while(b<landmarks.size() && landmarks[b].key==key) ++b;
            if(b-fresh>maxCopies || a-earlier>maxCopies) {
                stats.retired+=unsigned(a-earlier);
                continue;
            }
            bool changed=std::binary_search(unplaced_.begin(),unplaced_.end(),key);
            std::array<bool,maxCopies> matched{};
            for(size_t i=fresh;i<b;++i) {
                const auto& m=landmarks[i];
                if(m.draw>=draws.size() || out.tag(m.draw)!=liveOnly) {changed=true;continue;}
                const auto& s=draws[m.draw];
                const auto p=m.placement.model.p;
                if(!view.nearby(p) || !rigidDraw(s) || !s.material->program ||
                   !s.material->program->fixedCoverage || s.transientGeometry ||
                   s.triangles().size()<36 || next_.size()>=capacity) {
                    changed=true;
                    continue;
                }
                ++stats.candidates;
                size_t found=a;
                for(size_t j=earlier;j<a;++j) if(sameObject(old_[j],m)) {
                    if(found!=a || matched[j-earlier]) {found=a;break;}
                    found=j;
                }
                Record record;
                if(found<a) {
                    record=old_[found];
                    matched[found-earlier]=true;
                    record.baseline|=!nearPoint(view.camera.p,record.start,.18f) ||
                                     !nearPoint(view.camera.z,record.direction,.012f);
                } else {
                    // A new placement of an old shape may be the same
                    // object in motion. Suppress unmatched older copies.
                    changed=true;
                    record.key=key;record.id=++serial_;record.pose=m.placement;
                    record.first=now;record.start=view.camera.p;record.direction=view.camera.z;
                }
                record.seen=now;record.feet=view.feet;
                ++record.count;
                record.inside|=view.covers(p,.15f);
                next_.push_back(record);
                if(record.stable()) {
                    ++stats.confirmed;
                    out.tags[m.draw]=record.id;
                }
            }
            for(size_t j=earlier;j<a;++j) if(!matched[j-earlier]) {
                if(changed) ++stats.retired;
                else carry(old_[j],view,out,stats);
            }
        }
        old_.swap(next_);
        std::sort(out.missing.begin(),out.missing.end(),
                  [](const auto& a,const auto& b){return a.token<b.token;});
        stats.missing=unsigned(out.missing.size());
        return out;
    }
};
} // namespace vr::scenery
