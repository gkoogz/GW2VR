#pragma once
#include "SceneryMotion.h"
#include <d3dcompiler.h>
#include <d3d11shader.h>
#include <wrl/client.h>
#include <map>
#include <array>
#include <cstring>

namespace vr::scenery {
// Extra slot-one rows for a current draw. This is a private eye stream.
// The capture, its depth and the data seen by the game remain unchanged.
struct InstancePlan {
    struct Extra {
        unsigned draw{},stride{};
        uint64_t oldest{};
        std::vector<uint8_t> bytes;
    };
    std::vector<Extra> groups;
    unsigned placements{},indices{};
    static constexpr unsigned lifetime=1600, maxPlacements=384, maxIndices=480000;
    const Extra* find(unsigned draw) const noexcept {
        const auto i=std::lower_bound(groups.begin(),groups.end(),draw,
            [](const Extra& e,unsigned key){return e.draw<key;});
        return i!=groups.end() && i->draw==draw ? &*i:nullptr;
    }
};

// GW2 can cull one occurrence of a repeated mesh without dropping
// the draw. Match unchanged placements across cameras, independent
// of batch order or count. Only the current draw supplies geometry,
// lighting, indices and programs. Never insert an entire old batch.
class InstanceHistory {
    using Key=uint64_t;
    using Row=std::array<uint8_t,64>;
    struct PlacementRow {
        Row data{};
        Point world{};
        bool inside{};
    };
    struct Record {
        Row data{};
        Point world{},feet{},front{};
        uint64_t first{},last{};
        unsigned count{};
        bool interior{},baseline{};
        bool stable() const noexcept {
            return count>=3 && last-first>=150 && interior && baseline;
        }
    };
    struct Group {
        Key key{};
        unsigned draw{},first{},end{};
        Rigid transform{};
        Point scale{};
    };
    struct Candidate {unsigned draw{},record{};float margin{};};
    struct Witness {Point p{};bool newPose{};};
    static constexpr unsigned capacity=8192, groupLimit=192, drawLimit=1024;
    std::vector<Record> previous_,next_;
    std::vector<Group> old_,fresh_,groups_;
    std::vector<PlacementRow> samples_;
    std::vector<Witness> occupied_;
    std::vector<Candidate> offers_;
    std::map<std::weak_ptr<Program>,bool,std::owner_less<std::weak_ptr<Program>>> programs_;
    Point feet_{};
    unsigned sequence_{};
    uint64_t time_{};

    // Appending an instance must never index another constant, bone or
    // texture array by SV_InstanceID. Check each shader once per lifetime.
    static bool independent(const Program& program) noexcept {
        Microsoft::WRL::ComPtr<ID3D11ShaderReflection> shader;
        D3D11_SHADER_DESC desc{};
        if(FAILED(D3DReflect(program.code.data(),program.code.size(),IID_PPV_ARGS(&shader))) ||
           !shader || FAILED(shader->GetDesc(&desc)) || !desc.InputParameters) return false;
        for(UINT i=0;i<desc.InputParameters;++i) {
            D3D11_SIGNATURE_PARAMETER_DESC p{};
            if(FAILED(shader->GetInputParameterDesc(i,&p)) || p.SystemValueType==D3D_NAME_INSTANCE_ID ||
               !p.SemanticName || !_stricmp(p.SemanticName,"SV_InstanceID")) return false;
        }
        return true;
    }
    bool supported(const Snapshot& s) {
        if(!s.vs || !s.material || !s.material->program || s.material->program->needsDiffuse ||
           s.surfaceOnly || s.overlay!=OverlayBlend::None || s.material->screenInputs ||
           s.material->refractive || s.transientGeometry || s.extendedShadow || skinned(s) ||
           s.triangles().size()<12 || s.triangles().size()>InstancePlan::maxIndices ||
           !s.instanceCount || s.instanceCount>groupLimit || s.splitVertices || s.singlePlacement ||
           (s.instanceStride!=48 && s.instanceStride!=64) ||
           s.instances.size()!=size_t(s.instanceStride)*s.instanceCount) return false;
        unsigned rows=0;
        for(const auto& a:s.layout) if(a.slot) {
            if(a.slot!=1 || a.step!=1 || a.offset>=s.instanceStride || a.offset%16 ||
               a.format!=DXGI_FORMAT_R32G32B32A32_FLOAT || (rows&(1u<<(a.offset/16)))) return false;
            rows|=1u<<(a.offset/16);
        }
        if(rows!=(s.instanceStride==48?7u:15u)) return false;
        if(programs_.size()>=256) programs_.clear();
        auto [it,inserted]=programs_.try_emplace(s.vs,false);
        if(inserted) it->second=independent(*s.vs);
        return it->second;
    }
    // This is a lookup hint. Reuse additionally requires the same
    // material shape and byte-identical, stationary live siblings.
    static Key key(const Snapshot& s) noexcept {
        Key k=signature(s,false);
        const auto add=[&](uint64_t v){k=(k^v)*1099511628211ull;};
        add(s.instanceStride);add(s.cull);add(s.frontCCW);
        for(const auto& a:s.layout) {
            add(a.index);add(a.slot);add(a.format);add(a.offset);
            for(auto c:a.semantic) add(uint8_t(c));
        }
        const auto& shader=s.material->program->code;
        add(shader.size());
        for(size_t i=0;i<24 && i<shader.size();++i) add(shader[i*(shader.size()-1)/23]);
        return k;
    }
    // A new placement near the old pivot can be a changed level of
    // detail, a rotating part or a competing copy in another stream.
    bool changed(Point p) const noexcept {
        auto a=std::lower_bound(occupied_.begin(),occupied_.end(),p.x-.35f,
            [](const Witness& q,float x){return q.p.x<x;});
        unsigned limit=0;
        for(;a!=occupied_.end() && a->p.x<=p.x+.35f;++a)
            if(++limit>128 || (a->newPose && nearPoint(a->p,p,.35f))) return true;
        return false;
    }
    static bool actor(Point p,const std::vector<Point>& actors) noexcept {
        auto a=std::lower_bound(actors.begin(),actors.end(),p.x-3.25f,
            [](Point q,float x){return q.x<x;});
        for(;a!=actors.end() && a->x<=p.x+3.25f;++a)
            if(nearPoint(*a,p,3.25f)) return true;
        return false;
    }
    void observe(const Snapshot& s,const ClipSource& source,unsigned draw,
                 const Rigid& camera,float h,float v) {
        Placement basis;
        if(!supported(s) || !Placement::read(s.cb,source,basis)) return;
        const auto toWorld=basis.model.then(camera);
        if(!(toWorld.p.norm2()<1.f)) return;
        const unsigned begin=unsigned(samples_.size());
        for(unsigned i=0;i<s.instanceCount;++i) {
            const auto* data=s.instances.data()+i*s.instanceStride;
            RigidBlock m;
            if(!m.read(data)) {samples_.resize(begin);return;}
            const auto p=m.translation();
            const Point t{p.x*basis.scale.x,p.y*basis.scale.y,p.z*basis.scale.z};
            const auto q=basis.model.world(t*(1.f/source.unitsPerMeter));
            auto& row=samples_.emplace_back();
            std::memcpy(row.data.data(),data,s.instanceStride);
            row.world=camera.world(q);
            row.inside=q.z>.05f && std::abs(q.x)+.25f<q.z*h && std::abs(q.y)+.25f<q.z*v;
        }
        std::sort(samples_.begin()+begin,samples_.end(),[](const auto& a,const auto& b){return a.data<b.data;});
        groups_.push_back({key(s),draw,begin,unsigned(samples_.size()),toWorld,
                           basis.scale*(1.f/source.unitsPerMeter)});
    }
    void match(Group group,const Group* prior,const Rigid& camera,float h,float v,
               Point feet,uint64_t now,const std::vector<Point>& actors) {
        const auto first=group.first,end=group.end;
        for(unsigned i=first+1;i<end;++i) if(samples_[i].data==samples_[i-1].data) return;
        if(prior && (!prior->transform.agrees(group.transform,.0005f,.18f) ||
           !nearPoint(prior->scale,group.scale,.0002f*std::min({group.scale.x,group.scale.y,group.scale.z}))))
            prior=nullptr;
        const unsigned last=prior?prior->end:0;
        unsigned j=prior?prior->first:0;
        group.first=unsigned(next_.size());
        const auto before=offers_.size();
        unsigned same=0;
        bool changedShape=false;
        for(unsigned i=first;i<end || j<last;) {
            if(j<last && (i==end || previous_[j].data<samples_[i].data)) {
                const auto& old=previous_[j++];
                if(!old.stable() || now-old.last>InstancePlan::lifetime ||
                   !nearPoint(feet,old.feet,5.f) || nearPoint(old.world,feet,5.f) ||
                   actor(old.world,actors)) continue;
                const auto q=camera.local(old.world);
                const float gap=std::max(std::abs(q.x)-q.z*h,std::abs(q.y)-q.z*v);
                if(!(q.z>.5f && gap>.15f && gap<q.z*2.f)) continue;
                offers_.push_back({group.draw,unsigned(next_.size()),gap/q.z});
                next_.push_back(old);
                continue;
            }
            const auto& sample=samples_[i++];
            const bool present=j<last && previous_[j].data==sample.data;
            const auto* old=present?&previous_[j++]:nullptr;
            const bool exact=old && nearPoint(old->world,sample.world,.18f);
            occupied_.push_back({sample.world,!exact});
            changedShape|=!exact;
            if(!nearPoint(sample.world,feet,550.f) || nearPoint(sample.world,feet,5.f) ||
               actor(sample.world,actors)) continue;
            auto& r=next_.emplace_back();
            if(exact && old->last==time_) {
                r=*old;
                r.baseline|=!nearPoint(camera.z,r.front,.006f);
                if(r.stable()) ++same;
            } else {
                r.data=sample.data;r.first=now;r.front=camera.z;
            }
            r.world=sample.world;r.feet=feet;r.last=now;r.interior|=sample.inside;
            ++r.count;
        }
        // An unexplained new member as an old one disappears could be
        // the same object in motion. Retire missing copies immediately.
        if(!same || changedShape) {
            for(size_t i=before;i<offers_.size();++i) next_[offers_[i].record].count=0;
            offers_.resize(before);
        }
        group.end=unsigned(next_.size());
        fresh_.push_back(group);
    }

public:
    void reset() noexcept {
        old_.clear();previous_.clear();time_=sequence_=0;
    }
    InstancePlan update(const good_render::Camera& camera,const WalkAvatar& avatar,
                        const std::vector<Snapshot>& draws,const SurfaceMesh& mesh,
                        unsigned sequence,uint64_t now,const std::vector<Point>& actors={}) {
        const Rigid view=Rigid::from(camera);
        const Point feet=Point::read(avatar.position);
        const float v=std::tan(camera.fov*.5f),h=v*camera.aspect;
        if(!avatar.valid || !sequence || !now || !(v>0 && v<8 && h>0 && h<8) ||
           !nearPoint(view.x.cross(view.y),view.z,.001f) || !nearPoint(view.p,feet,43.f)) {
            reset();return {};
        }
        if(sequence!=sequence_+1 || now<=time_ || now-time_>400 || !nearPoint(feet,feet_,6.f)) reset();
        groups_.clear();samples_.clear();next_.clear();fresh_.clear();offers_.clear();occupied_.clear();
        for(const auto& part:mesh.parts) if(part.draw<draws.size()) {
            const auto& s=draws[part.draw];
            if(!s.instanceStride) continue;
            if(groups_.size()>=drawLimit || samples_.size()+s.instanceCount>capacity) {
                reset();return {};
            }
            observe(s,part.source,part.draw,view,h,v);
        }
        auto byKey=[](const Group& a,const Group& b){return a.key<b.key;};
        std::sort(groups_.begin(),groups_.end(),byKey);
        size_t j=0;
        for(size_t i=0;i<groups_.size();++i) {
            const auto& group=groups_[i];
            while(j<old_.size() && old_[j].key<group.key) ++j;
            if((i && groups_[i-1].key==group.key) ||
               (i+1<groups_.size() && groups_[i+1].key==group.key)) continue;
            const auto* prior=j<old_.size() && old_[j].key==group.key ? &old_[j] : nullptr;
            match(group,prior,view,h,v,feet,now,actors);
            if(next_.size()>capacity) {reset();return {};}
        }
        std::sort(occupied_.begin(),occupied_.end(),[](const auto& a,const auto& b){return a.p.x<b.p.x;});
        // At the budget limit prefer the region just outside the current
        // view. Never substitute draws or copy vertex or texture resources.
        std::sort(offers_.begin(),offers_.end(),[](auto a,auto b){
            return a.margin<b.margin || (a.margin==b.margin && a.record<b.record);
        });
        InstancePlan plan;
        size_t count=0;
        for(auto pick:offers_) {
            auto& old=next_[pick.record];
            if(changed(old.world)) {old.count=0;continue;}
            const auto n=draws[pick.draw].triangles().size();
            if(plan.placements>=InstancePlan::maxPlacements || n>InstancePlan::maxIndices-plan.indices)
                continue;
            offers_[count++]=pick;
            ++plan.placements;plan.indices+=unsigned(n);
        }
        offers_.resize(count);
        std::sort(offers_.begin(),offers_.end(),[](auto a,auto b){
            return a.draw<b.draw || (a.draw==b.draw && a.record<b.record);
        });
        for(const auto& pick:offers_) {
            const auto& r=next_[pick.record];
            const auto stride=draws[pick.draw].instanceStride;
            if(plan.groups.empty() || plan.groups.back().draw!=pick.draw)
                plan.groups.push_back({pick.draw,stride,r.last,{}});
            auto& group=plan.groups.back();
            group.oldest=std::min(group.oldest,r.last);
            group.bytes.insert(group.bytes.end(),r.data.begin(),r.data.begin()+stride);
        }
        old_.swap(fresh_);previous_.swap(next_);
        sequence_=sequence;time_=now;feet_=feet;
        return plan;
    }
};
} // namespace vr::scenery
