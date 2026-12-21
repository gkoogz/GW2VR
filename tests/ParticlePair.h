#pragma once
#include "ParticleFrame.h"
#include <d3d11_1.h>
#include <wrl/client.h>

namespace vr {
// Private renderer. One feed load per stereo pair. A group is either
// entirely replaced or entirely left on the original scene.
class ParticlePair {
    using Buf=Microsoft::WRL::ComPtr<ID3D11Buffer>;
    struct Slot {
        std::shared_ptr<const ParticleGroup> group;
        ViewportScale scale{};
        UINT sourceW{},sourceH{},prepared{};
        bool scaled{},ambiguous{};
        const ParticleFrame::Row* first{};
    };
    std::vector<Slot> slots_;
    std::shared_ptr<ParticleFeed> feed_;
    std::shared_ptr<const ParticleFrame> frame_,uploaded_;
    CameraDelta delta_{};
    Buf geometry_,constants_;
    UINT capacity_{},cbSize_{},width_{},height_{},scene_{};
    bool tried_{},ready_{};
    static bool upload(ID3D11DeviceContext* c,ID3D11Device* d,Buf& out,UINT& capacity,UINT flags,
                       const std::vector<uint8_t>& bytes) noexcept {
        if(bytes.empty()) return false;
        if(capacity<bytes.size() || !out) {
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth=(UINT(bytes.size())+65535)&~65535u;
            desc.Usage=D3D11_USAGE_DYNAMIC;desc.BindFlags=flags;desc.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
            Buf b;
            if(FAILED(d->CreateBuffer(&desc,nullptr,&b))) return false;
            out=std::move(b);capacity=desc.ByteWidth;
        }
        D3D11_MAPPED_SUBRESOURCE map{};
        if(FAILED(c->Map(out.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&map))) return false;
        std::memcpy(map.pData,bytes.data(),bytes.size());c->Unmap(out.Get(),0);
        return true;
    }
    bool match(Slot& slot,std::vector<uint8_t>& constants,UINT w,UINT h) const {
        const auto& g=slot.group;
        if(!g || slot.ambiguous || slot.prepared!=g->count || g->invalid) return false;
        auto* first=frame_->match(g->token,g->count);
        if(!first) return false;
        for(unsigned i=0;i<g->count;++i) {
            const auto& r=first[i];
            if(!g->stride || r.vertex>=r.index || r.index>frame_->geometry.size() || r.count==0 ||
               r.count>(frame_->geometry.size()-r.index)/2 || r.count%3 || (r.index&1) ||
               ((r.vs|r.ps)&255) || r.vs>constants.size() || r.ps>constants.size() ||
               ParticleFrame::align(g->vsBytes)>constants.size()-r.vs ||
               ParticleFrame::align(g->psBytes)>constants.size()-r.ps) return false;
            if(slot.scaled) {
                auto* dst=constants.data()+r.ps;
                std::vector<uint8_t> raw(dst,dst+g->psBytes);
                if(!slot.scale.matches(raw,slot.sourceW,slot.sourceH)) return false;
                slot.scale.apply(raw,w,h);
                std::memcpy(dst,raw.data(),raw.size());
            }
        }
        slot.first=first;
        return true;
    }
public:
    void reset() noexcept {
        slots_.clear();feed_.reset();frame_.reset();uploaded_.reset();
        scene_=0;ready_=tried_=false;
    }
    void include(const Snapshot& s,const ViewportScale* scale) {
        const auto& tag=s.particle;
        const auto& g=tag.group;
        if(!g || g->invalid || !g->feed || g->count>ParticleFrame::maxRows ||
           g->slot>=ParticleFrame::maxRows || !s.material || !s.surfaceOnly || s.stride!=g->stride ||
           s.cb.size()!=g->vsBytes || s.material->constants[0].size()!=g->psBytes) return;
        if(!feed_) {feed_=g->feed;scene_=g->scene;}
        if(feed_!=g->feed || scene_!=g->scene) return;
        if(slots_.size()<=g->slot) slots_.resize(g->slot+1);
        auto& slot=slots_[g->slot];
        if(!slot.group) {
            slot.group=g;slot.sourceW=s.material->sourceW;slot.sourceH=s.material->sourceH;
            slot.scaled=scale!=nullptr;
            if(scale) slot.scale=*scale;
        }
        if(slot.group!=g || slot.prepared++!=tag.part || slot.scaled!=bool(scale) ||
           (scale && (!(slot.scale==*scale) || slot.sourceW!=s.material->sourceW || slot.sourceH!=s.material->sourceH)))
            slot.ambiguous=true;
    }
    void select(const good_render::Camera& base,const WalkAvatar& feet,uint64_t start,uint64_t now) noexcept {
        ready_=tried_=false;
        if(!feed_ || !now || !start || now<start) {frame_.reset();return;}
        auto fresh=std::atomic_load(&feed_->latest);
        CameraDelta transform;
        if(!fresh || fresh->scene<scene_ || fresh->scene-scene_>2 ||
           !fresh->locate(base,feet,start,now,transform)) {
            if(frame_ && (now<frame_->time || now-frame_->time>100)) frame_.reset();
            return;
        }
        frame_=std::move(fresh);delta_=transform;
    }
    bool prepare(ID3D11DeviceContext* c,ID3D11Device* d,UINT w,UINT h) noexcept {
        if(!frame_ || !w || !h) return false;
        if(tried_) return ready_ && width_==w && height_==h;
        tried_=true;
        if(uploaded_==frame_ && width_==w && height_==h) return ready_=true;
        uploaded_.reset();
        try {
            auto bytes=frame_->constants;
            bool any=false;
            for(auto& slot:slots_) {slot.first=nullptr;any|=match(slot,bytes,w,h);}
            if(!any || !upload(c,d,geometry_,capacity_,D3D11_BIND_VERTEX_BUFFER|D3D11_BIND_INDEX_BUFFER,frame_->geometry) ||
               !upload(c,d,constants_,cbSize_,D3D11_BIND_CONSTANT_BUFFER,bytes)) return false;
        } catch(...) {return false;}
        uploaded_=frame_;width_=w;height_=h;
        ready_=true;
        return true;
    }
    const ParticleFrame::Row* lookup(const ParticleTag& tag) const noexcept {
        const auto& g=tag.group;
        if(!ready_ || !g || g->slot>=slots_.size() || tag.part>=g->count) return nullptr;
        const auto& s=slots_[g->slot];
        return s.first && s.group==g ? s.first+tag.part : nullptr;
    }
    void bind(ID3D11DeviceContext1* c,const ParticleFrame::Row& row,const ParticleGroup& g) const noexcept {
        const UINT vi=row.vs/16,vc=ParticleFrame::align(g.vsBytes)/16;
        const UINT pi=row.ps/16,pc=ParticleFrame::align(g.psBytes)/16;
        c->VSSetConstantBuffers1(0,1,constants_.GetAddressOf(),&vi,&vc);
        c->PSSetConstantBuffers1(0,1,constants_.GetAddressOf(),&pi,&pc);
    }
    ID3D11Buffer* buffer() const noexcept {return geometry_.Get();}
    const CameraDelta* camera() const noexcept {return &delta_;}
    uint64_t time() const noexcept {return frame_?frame_->time:0;}
    uint64_t ordinal() const noexcept {return frame_?frame_->ordinal:0;}
};
} // namespace vr
