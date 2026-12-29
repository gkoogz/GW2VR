#pragma once
#include "RigidScene.h"
#include <array>
#include <cstring>
#include <limits>

namespace vr::scenery {
// Applies only to the saved, wide views. Mesh identity alone cannot
// distinguish a tree at rest, another copy of it, and a blade in motion.
// The scene builder gets only short-lived permits, never uniform data.
struct MotionPermits {
    using Id=uint64_t;
    // Exposed: its pivot is in plain view, so the source did not merely
    // leave it out at the edge of the picture.
    struct Entry {Id id{};bool used{},resident{},exposed{};};
    std::vector<Id> tags;
    std::vector<Entry> absent;
    bool active{};
    static constexpr unsigned duration=12000;
    Id tag(unsigned i) const noexcept {return i<tags.size()?tags[i]:0;}
    Entry* find(Id id) noexcept {
        if(!id) return nullptr;
        auto it=std::lower_bound(absent.begin(),absent.end(),id,
            [](const Entry& e,Id key){return e.id<key;});
        return it!=absent.end() && it->id==id ? &*it : nullptr;
    }
    bool claim(Id id) noexcept {
        auto* e=find(id);
        if(!e || e->used) return false;
        e->used=true;
        return true;
    }
    // Decide which missing surfaces no saved view can supply, before
    // spending memory on another one.
    void resident(Id id) noexcept {if(auto* e=find(id)) e->resident=true;}
    bool needs(Id id) noexcept {
        const auto* e=find(id);
        return e && !e->resident;
    }
};

struct RigidBlock {
    std::array<float,12> data{};
    bool operator==(const RigidBlock& other) const noexcept {
        return data==other.data;
    }
    Point row(size_t i) const noexcept {return Point::read(data.data()+4*i);}
    Point translation() const noexcept {return {data[3],data[7],data[11]};}
    bool read(const uint8_t* bytes) noexcept {
        std::memcpy(data.data(),bytes,sizeof data);
        for(float v:data) if(!(std::abs(v)<1.e8f)) return false;
        const Point x=row(0),y=row(1),z=row(2);
        const float a=x.norm2(),b=y.norm2(),c=z.norm2();
        if(!(std::min({a,b,c})>1.e-8f && std::max({a,b,c})<1.e7f)) return false;
        auto square=[](float v){return v*v;};
        return square(x.dot(y))<1.e-6f*a*b && square(x.dot(z))<1.e-6f*a*c &&
               square(y.dot(z))<1.e-6f*b*c;
    }
};

// A common projection can be followed by both object-to-world and
// object-to-view transforms. Their order and offset vary by program.
// Recognize two neighbouring 4-register affine matrices structurally.
// Never infer stability from the common projection, zero rows or time.
struct ObjectSpace {
    RigidBlock a,b;
    unsigned row{};
    static bool read(const std::vector<uint8_t>& cb,ObjectSpace& out) noexcept {
        const size_t count=std::min<size_t>(cb.size()/16,64);
        if(count<14) return false;
        unsigned first=~0u;
        for(unsigned i=0;i+7<=count;++i) {
            RigidBlock candidate;
            if(!candidate.read(cb.data()+i*16)) continue;
            if(first==~0u) {first=i;continue;}
            if(i<first+4 || !out.b.read(cb.data()+(i+4)*16) || candidate==out.b) continue;
            out.a=candidate;
            out.row=i;
            return true;
        }
        return false;
    }
};

class MotionHistory {
    using Id=MotionPermits::Id;
    // A group with too many otherwise indistinguishable placements is
    // live-only. This bounds all matching work even in a crowd.
    static constexpr unsigned groupLimit=32;
    static constexpr unsigned capacity=3840,replacementMs=1600;
    struct Record {
        Id shape{},id{};
        ObjectSpace pose{};
        uint64_t first{},seen{};
        Point feet{},eye{},direction{},pivot[2]{};
        unsigned samples{},matches=3;
        bool baseline{};
        bool ready() const noexcept {
            return (matches==1 || matches==2) && baseline && samples>=3 && seen-first>=100;
        }
    };
    struct Item {
        Id shape{};
        ObjectSpace pose{};
        Point pivot[2]{};
        unsigned draw{};
        bool eligible{};
    };
    std::vector<Record> before_,after_;
    std::vector<Item> samples_;
    struct Placed {const RigidBlock* block{};uint64_t first{};bool present{};};
    std::vector<Placed> placed_;
    std::vector<unsigned> missing_;
    uint64_t previous_{},nextId_{};
    unsigned sequence_{};
    Point previousFeet_{};
    // An equipped prop can stay exactly still on an idle character.
    // Veto a nearby attachment even if its axes appear stationary while
    // the camera orbits. Only the placement from this draw is evidence.
    static bool nearPlayer(const Snapshot& s,const ClipSource& clip,const ObjectSpace& pose,
                           const Rigid& view,Point feet,Point (&pivot)[2]) noexcept {
        Placement basis;
        const float unknown=std::numeric_limits<float>::quiet_NaN();
        pivot[0]=pivot[1]={unknown,unknown,unknown};
        if(!Placement::read(s.cb,clip,basis)) return false;
        const Rigid model=basis.model.then(view);
        auto attached=[&](Point p,Point& at) {
            const Point v{p.x*basis.scale.x,p.y*basis.scale.y,p.z*basis.scale.z};
            at=model.world(v*(1.f/clip.unitsPerMeter));
            return nearPoint(at,feet,3.25f);
        };
        const bool first=attached(pose.a.translation(),pivot[0]),second=attached(pose.b.translation(),pivot[1]);
        // Only a projection shared by the whole scene leaves the translation
        // of a matrix in world coordinates.
        if(!model.agrees({{1,0,0},{0,1,0},{0,0,1},{}},.01f,1.f))
            pivot[0]=pivot[1]={unknown,unknown,unknown};
        return first || second;
    }
    static unsigned match(const Record& a,const Item& b) noexcept {
        if(a.pose.row!=b.pose.row) return 0;
        return a.matches & (unsigned(a.pose.a==b.pose.a) | (unsigned(a.pose.b==b.pose.b)<<1));
    }
    // A changed level of detail is a new shape at exactly the same
    // placement. Showing both would make the surface flicker. Geometry
    // baked in world space shares one placement, which proves nothing.
    static bool placed(const RigidBlock& b) noexcept {return b.translation().norm2()>1.f;}
    static bool inView(const good_render::Camera& c,const Rigid& view,Point pivot) noexcept {
        if(!(c.fov>0 && c.fov<3.14f && c.aspect>0)) return false;
        const Point p=view.local(pivot);
        const float t=.95f*std::tan(.5f*c.fov);
        return p.z>.5f && std::abs(p.y)<t*p.z && std::abs(p.x)<t*c.aspect*p.z;
    }
    static bool blockLess(const Placed& a,const Placed& b) noexcept {return a.block->data<b.block->data;}
    static const RigidBlock& still(const Record& r) noexcept {return r.matches==1?r.pose.a:r.pose.b;}
    bool replaced(const Record& r) const noexcept {
        const auto& block=still(r);
        if(!placed(block)) return false;
        const auto range=std::equal_range(placed_.begin(),placed_.end(),Placed{&block},blockLess);
        // Many surfaces at one origin are parts of a building or a map
        // tile. One entering the view says nothing about another.
        if(range.second-range.first>4) return false;
        return std::any_of(range.first,range.second,[&](const Placed& p){
            return p.present && p.first+replacementMs>=r.seen;
        });
    }
public:
    void reset() noexcept {
        previous_=sequence_=0;
        before_.clear();after_.clear();samples_.clear();
    }
    size_t size() const noexcept {return before_.size();}
    MotionPermits update(const good_render::Camera& camera,const WalkAvatar& avatar,
                         const std::vector<Snapshot>& draws,const SurfaceMesh& mesh,
                         unsigned sequence,uint64_t now) {
        MotionPermits out;
        out.active=true;
        const auto view=Rigid::from(camera);
        const Point feet=Point::read(avatar.position);
        if(!avatar.valid || !sequence || !now || !nearPoint(view.x.cross(view.y),view.z,.001f) ||
           !nearPoint(view.p,feet,43.f) || mesh.parts.empty() || draws.size()>8192) {
            reset();return out;
        }
        if(sequence!=sequence_+1 || now<previous_ || now-previous_>400 ||
           !nearPoint(feet,previousFeet_,6.f)) reset();
        previous_=now;sequence_=sequence;previousFeet_=feet;
        out.tags.resize(draws.size());
        after_.clear();samples_.clear();placed_.clear();missing_.clear();
        for(const auto& part:mesh.parts) {
            if(part.draw>=draws.size()) continue;
            const auto& s=draws[part.draw];
            if(s.surfaceOnly || s.instanceStride || !s.vs || s.triangles().size()<12) continue;
            auto& item=samples_.emplace_back();
            // A change between a CPU copy and a GPU page may not
            // conceal a moving copy of the same part from conflict checks.
            item.shape=signature(s,false);
            item.draw=part.draw;
            item.eligible=rigidDraw(s) && !s.transientGeometry &&
                          ObjectSpace::read(s.cb,item.pose) &&
                          !nearPlayer(s,part.source,item.pose,view,feet,item.pivot);
        }
        if(samples_.empty()) {reset();return out;}
        std::sort(samples_.begin(),samples_.end(),[](const Item& a,const Item& b){return a.shape<b.shape;});
        size_t a=0,b=0;
        while(a<before_.size() || b<samples_.size()) {
            const auto key=a==before_.size()?samples_[b].shape:b==samples_.size()?before_[a].shape:
                std::min(before_[a].shape,samples_[b].shape);
            const size_t older=a,fresh=b;
            while(a<before_.size() && before_[a].shape==key) ++a;
            while(b<samples_.size() && samples_[b].shape==key) ++b;
            if(a-older>groupLimit || b-fresh>groupLimit) continue;
            std::array<bool,groupLimit> used{};
            bool conflicting=false;
            for(size_t i=fresh;i<b;++i) {
                const auto& sample=samples_[i];
                if(!sample.eligible || after_.size()==capacity) {conflicting=true;continue;}
                size_t found=a;
                unsigned bits=0;
                for(size_t j=older;j<a;++j) {
                    const unsigned same=match(before_[j],sample);
                    if(!same) continue;
                    if(found!=a || used[j-older]) {found=a;break;}
                    found=j;bits=same;
                }
                auto& next=after_.emplace_back();
                if(found==a) {
                    // Includes rotation about a fixed pivot, an accessory
                    // moving with a body, and an uncertain change of LOD.
                    conflicting=true;
                    next.shape=key;next.id=++nextId_;
                    next.pose=sample.pose;next.first=now;
                    next.eye=view.p;next.direction=view.z;
                } else {
                    used[found-older]=true;
                    next=before_[found];
                    next.matches=bits;
                    next.baseline|=!nearPoint(next.eye,view.p,.09f) || !nearPoint(next.direction,view.z,.006f);
                    // GW2 can drop and restore the same surface several
                    // times in one turn. Its matrix still matches exactly,
                    // so copies saved before the gap have the right shape
                    // and place. Any other matrix starts a new identity.
                }
                next.seen=now;next.feet=feet;
                std::copy_n(sample.pivot,2,next.pivot);
                ++next.samples;
                if(next.ready()) out.tags[sample.draw]=next.id;
            }
            // A new or moving copy of a shape retires every unmatched
            // placement of that shape. Never infer which copy moved.
            if(conflicting) continue;
            for(size_t j=older;j<a;++j) if(!used[j-older]) {
                const auto& r=before_[j];
                if(!r.ready() || now-r.seen>MotionPermits::duration || !nearPoint(r.feet,feet,25.f) ||
                   after_.size()>=capacity) continue;
                missing_.push_back(unsigned(after_.size()));
                after_.push_back(r);
            }
        }
        if(!missing_.empty()) {
            // Until the camera has moved, either block of a new surface
            // can be the one that stays still.
            for(const auto& r:after_) for(unsigned k=0;k<2;++k) if(r.matches&(1u<<k)) {
                const auto& block=k?r.pose.b:r.pose.a;
                if(placed(block)) placed_.push_back({&block,r.first,r.seen==now});
            }
            std::sort(placed_.begin(),placed_.end(),blockLess);
            for(auto i:missing_) {
                if(replaced(after_[i])) after_[i].samples=0; // retire below
                else {
                    const auto& r=after_[i];
                    out.absent.push_back({r.id});
                    out.absent.back().exposed=placed(still(r)) && inView(camera,view,r.pivot[r.matches==1?0:1]);
                }
            }
            after_.erase(std::remove_if(after_.begin(),after_.end(),[](const Record& r){return !r.samples;}),after_.end());
            placed_.clear();
        }
        before_.swap(after_);
        std::sort(out.absent.begin(),out.absent.end(),[](auto& l,auto& r){return l.id<r.id;});
        return out;
    }
};
} // namespace vr::scenery
