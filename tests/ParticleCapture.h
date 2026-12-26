#pragma once
#include "rig/CopyCensus.h"
#include "ParticleFrame.h"
#include "StagePool.h"
#include "BetweenFrames.h"
#include <d3d11_1.h>
#include <unordered_map>

namespace vr {
// A recurring GPU stream is identified by its immutable pipeline, never
// by vertex offsets (GW2 reuses those every frame). All COM references
// below stay on the producer. Do not retain any render target.
class ParticleCapture {
    using Key=BetweenFrames::Key;
    template<typename T> using Ptr=Microsoft::WRL::ComPtr<T>;
    using Buf=Ptr<ID3D11Buffer>;
    struct Hash {size_t operator()(const Key& k) const noexcept {return k.hash();}};
    struct Binding {
        Ptr<ID3D11VertexShader> vs;
        Ptr<ID3D11PixelShader> ps;
        Ptr<ID3D11InputLayout> layout;
        Ptr<ID3D11BlendState> bs;
        Ptr<ID3D11DepthStencilState> depth;
        Ptr<ID3D11RasterizerState> raster;
        std::array<Ptr<ID3D11ShaderResourceView>,8> views{};
        std::array<Ptr<ID3D11SamplerState>,16> samplers{};
        UINT textures{},sampling{},screen{},stride{},vsBytes{},psBytes{};
        bool encoded{};
        bool same(const Binding& b) const noexcept {
            return vs==b.vs && ps==b.ps && layout==b.layout && bs==b.bs && depth==b.depth && raster==b.raster &&
                   textures==b.textures && sampling==b.sampling && screen==b.screen && encoded==b.encoded &&
                   stride==b.stride && vsBytes==b.vsBytes && psBytes==b.psBytes && views==b.views && samplers==b.samplers;
        }
    };
    struct Entry {Binding state;std::shared_ptr<ParticleGroup> group;};
    struct Copy {
        ParticleFrame::Row row{};
        UINT vertices{},slot{},vsBytes{},psBytes{};
        Buf vs,ps;
    };
    struct Pending {
        Buf geometry;
        Ptr<ID3D11Query> ready;
        StagePool pool{ParticleFrame::constantBytes};
        std::shared_ptr<ParticleFeed> feed;
        std::vector<Copy> copies;
        std::array<UINT,ParticleFrame::maxRows> seen{};
        UINT bytes{},constants{},scene{};
        uintptr_t target{};
        uint64_t time{},ordinal{};
        good_render::Camera camera{};
        DrawCamera::Ticket view;
        WalkAvatar player{};
        bool waiting{},checked{},interrupted{},retry{};
        void clear() noexcept {
            for(auto& c:copies) {
                try {pool.recycle(c.vs);pool.recycle(c.ps);} catch(...) {pool.clear();}
            }
            pool.nextFrame();
            copies.clear();seen.fill(0);feed.reset();view.reset();
            waiting=checked=interrupted=retry=false;
            bytes=constants=0;target=0;
        }
    };
    std::shared_ptr<ParticleFeed> feed_;
    std::unordered_map<Key,Entry,Hash> entries_,old_;
    Ptr<ID3D11Device> device_;
    Ptr<ID3D11DeviceContext1> newer_;
    std::array<Pending,3> ring_;
    Pending* writing_{};
    uint64_t ordinal_{},token_{};
    UINT sequence_{},slots_{};
    bool active_{};
    static bool ordinary(ID3D11ShaderResourceView* view) noexcept {
        if(!view) return false;
        Ptr<ID3D11Resource> res;
        Ptr<ID3D11Texture2D> tex;
        view->GetResource(&res);
        if(!res || FAILED(res.As(&tex))) return false;
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        return d.BindFlags==D3D11_BIND_SHADER_RESOURCE && !d.CPUAccessFlags && d.Usage<=D3D11_USAGE_IMMUTABLE;
    }
    static bool resources(ID3D11DeviceContext* c,Binding& b,bool check) noexcept {
        for(unsigned i=0;i<b.views.size();++i) if(b.textures&(1u<<i)) {
            Ptr<ID3D11ShaderResourceView> view;
            c->PSGetShaderResources(i,1,&view);
            if(!view || (!check && !ordinary(view.Get()))) return false;
            b.views[i]=std::move(view);
        }
        for(unsigned i=0;i<b.samplers.size();++i) if(b.sampling&(1u<<i)) {
            c->PSGetSamplers(i,1,&b.samplers[i]);
            if(!b.samplers[i]) return false;
        }
        c->IAGetInputLayout(&b.layout);
        return b.layout.Get()!=nullptr;
    }
    bool constants(ID3D11DeviceContext* c,Binding& state,Buf& vs,Buf& ps) noexcept {
        if(!newer_ && FAILED(c->QueryInterface(IID_PPV_ARGS(&newer_)))) return false;
        UINT start[2]{},size[2]{};
        newer_->VSGetConstantBuffers1(0,1,&vs,start,size);
        newer_->PSGetConstantBuffers1(0,1,&ps,start+1,size+1);
        if(!vs || !ps || start[0] || start[1]) return false;
        auto bytes=[](ID3D11Buffer* buf,UINT available) {
            D3D11_BUFFER_DESC d{};buf->GetDesc(&d);
            return d.MiscFlags || d.ByteWidth>ParticleFrame::maxConstant || d.ByteWidth%16 ||
                   (available && available*16<d.ByteWidth) ? 0u:d.ByteWidth;
        };
        state.vsBytes=bytes(vs.Get(),size[0]);state.psBytes=bytes(ps.Get(),size[1]);
        return state.vsBytes && state.psBytes;
    }
    struct Step {
        ID3D11DeviceContext* ctx{};
        Binding binding;
        Buf vb,ib,vs,ps;
        UINT vertex{},index{},size{};
        bool streams(UINT n,UINT first) noexcept {
            UINT offset{};
            DXGI_FORMAT fmt{};
            ctx->IAGetVertexBuffers(0,1,&vb,&binding.stride,&vertex);
            ctx->IAGetIndexBuffer(&ib,&fmt,&offset);
            if(!vb || !ib || fmt!=DXGI_FORMAT_R16_UINT || !binding.stride || binding.stride%4 ||
               binding.stride>128 || (offset&1) || (vertex&3)) return false;
            D3D11_BUFFER_DESC v{},i{};
            vb->GetDesc(&v);ib->GetDesc(&i);
            const uint64_t begin=offset+2ull*first;
            if(v.Usage!=D3D11_USAGE_DYNAMIC || i.Usage!=D3D11_USAGE_DYNAMIC || v.MiscFlags || i.MiscFlags ||
               vertex>=v.ByteWidth || begin+2ull*n>i.ByteWidth) return false;
            index=UINT(begin);
            size=std::min(n,(v.ByteWidth-vertex)/binding.stride)*binding.stride;
            return size!=0;
        }
    };
    void queue(Pending& p,Step& s,const ParticleGroup& g,UINT n) {
        auto& hits=p.seen[g.slot];
        const auto part=hits++;
        const auto total=(s.size+n*2+3)&~3u;
        const auto vc=ParticleFrame::align(g.vsBytes),pc=ParticleFrame::align(g.psBytes);
        if(part>=g.count || p.copies.size()>=ParticleFrame::maxRows ||
           total>ParticleFrame::maxBytes-p.bytes || vc+pc>ParticleFrame::constantBytes-p.constants) return;
        Copy r;
        if(!p.pool.buffer(device_.Get(),g.vsBytes,r.vs) || !p.pool.buffer(device_.Get(),g.psBytes,r.ps)) return;
        r.vertices=s.size/g.stride;r.slot=g.slot;r.vsBytes=g.vsBytes;r.psBytes=g.psBytes;
        r.row={g.token,part,p.bytes,p.bytes+s.size,n,p.constants,p.constants+vc,g.count};
        D3D11_BOX box{s.vertex,0,0,s.vertex+s.size,1,1};
        s.ctx->CopySubresourceRegion(p.geometry.Get(),0,r.row.vertex,0,0,s.vb.Get(),0,&box);
        vr::copies::add(vr::copies::particles,s.size);
        box.left=s.index;box.right=s.index+2*n;
        s.ctx->CopySubresourceRegion(p.geometry.Get(),0,r.row.index,0,0,s.ib.Get(),0,&box);
        vr::copies::add(vr::copies::particles,2ull*n);
        s.ctx->CopyResource(r.vs.Get(),s.vs.Get());
        vr::copies::add(vr::copies::constants,vc);
        s.ctx->CopyResource(r.ps.Get(),s.ps.Get());
        vr::copies::add(vr::copies::constants,pc);
        p.copies.push_back(std::move(r));
        p.bytes+=total;p.constants+=vc+pc;
    }
    // Poll only on the game thread. The packet is disjoint from the
    // primary capture's staging pages, query and worker lifetime.
    static bool publish(ID3D11DeviceContext* c,Pending& p) {
        auto frame=std::make_shared<ParticleFrame>();
        frame->time=p.time;frame->scene=p.scene;frame->ordinal=p.ordinal;
        frame->camera=p.camera;frame->player=p.player;
        frame->view=p.view;
        frame->geometry.resize(p.bytes);frame->constants.resize(p.constants);
        auto copy=[&](ID3D11Buffer* buf,uint8_t* out,UINT size) noexcept {
            D3D11_MAPPED_SUBRESOURCE map{};
            if(FAILED(c->Map(buf,0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&map))) return false;
            std::memcpy(out,map.pData,size);c->Unmap(buf,0);
            return true;
        };
        if(!copy(p.geometry.Get(),frame->geometry.data(),p.bytes)) return false;
        for(auto& r:p.copies) {
            const auto& row=r.row;
            if(p.seen[r.slot]!=row.expected ||
               !ParticleFrame::valid(frame->geometry.data()+row.index,row.count,r.vertices)) continue;
            if(!copy(r.vs.Get(),frame->constants.data()+row.vs,r.vsBytes) ||
               !copy(r.ps.Get(),frame->constants.data()+row.ps,r.psBytes)) return false;
            frame->rows.push_back(row);
        }
        if(!frame->rows.empty()) {
            frame->sort();
            p.feed->publish(frame);
        }
        return true;
    }
    void poll(ID3D11DeviceContext* c) noexcept {
        if(!c) return;
        for(auto& p:ring_) if(p.waiting) {
            auto hr=c->GetData(p.ready.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if(hr==S_FALSE) continue;
            if(hr==S_OK && GetTickCount64()-p.time<=100) {
                try {if(!publish(c,p) && !p.retry) {p.retry=true;continue;}} catch(...) {}
            }
            p.clear();
        }
    }
public:
    void cancel() noexcept {
        writing_=nullptr;entries_.clear();old_.clear();feed_.reset();
        sequence_=slots_=0;active_=false;
        for(auto& p:ring_) {p.clear();p.geometry.Reset();p.ready.Reset();p.pool.clear();}
        device_.Reset();newer_.Reset();
    }
    void scene(ID3D11Device* dev,UINT sequence,bool enabled) noexcept {
#ifdef GW2VR_FRAME_AUDIT
        static const bool disabled=GetFileAttributesA(GW2VR_AUDIT_DIR "full-effects-only")!=INVALID_FILE_ATTRIBUTES;
        enabled&=!disabled;
#endif
        if(!enabled || !dev) {cancel();return;}
        if(device_.Get()!=dev || sequence_+1!=sequence) cancel();
        device_=dev;slots_=0;sequence_=sequence;
        if(writing_) {writing_->clear();writing_=nullptr;}
        old_.swap(entries_);entries_.clear();
        try {
            if(!feed_) feed_=std::make_shared<ParticleFeed>();
            active_=true;
        } catch(...) {cancel();}
    }
    void begin(ID3D11DeviceContext* c) noexcept {
        if(writing_) {writing_->clear();writing_=nullptr;}
        if(!active_ || !c || entries_.empty()) return;
        // The boundary can be announced from inside a game query. No
        // context call until the first ordinary draw or WORLD_FINISHED.
        for(auto& p:ring_) if(!p.waiting) {
            p.feed=feed_;p.time=GetTickCount64();p.ordinal=++ordinal_;p.scene=sequence_;
            writing_=&p;break;
        }
    }
    void boundary(ID3D11RenderTargetView* rt) noexcept {
        if(writing_) writing_->checked=rt && writing_->target==reinterpret_cast<uintptr_t>(rt);
    }
    void finish(const good_render::Moment& m,const WalkAvatar& player,
                const DrawCamera::Ticket& view={}) noexcept {
        auto* p=writing_;writing_=nullptr;
        if(m.map || !m.context || !m.camera || !m.linear_depth || !player.valid) {
            if(p) p->clear();
            return;
        }
        poll(m.context);
        if(!p) return;
        if(!p->checked || p->interrupted || p->copies.empty()) {p->clear();return;}
        p->camera=*m.camera;p->player=player;p->view=view;
        m.context->End(p->ready.Get());
        p->waiting=true;
    }
    void truncate() noexcept {if(writing_) writing_->interrupted=true;}
    // Full captures learn the exact associations. Later interval frames
    // may update only those associations, in the existing material order.
    void observe(ID3D11DeviceContext* c,const Key& key,ID3D11VertexShader* vs,ID3D11PixelShader* ps,
                 ID3D11BlendState* bs,ID3D11DepthStencilState* depth,ID3D11RasterizerState* raster,
                 ID3D11RenderTargetView* rt,UINT n,UINT first,bool ordinaryDraw,
                 bool between,Snapshot* draw=nullptr,const Material* material=nullptr) noexcept {
        if(!active_ || (between && (!writing_ || writing_->interrupted))) return;
        auto it=entries_.find(key);
        if(between && it==entries_.end()) return;
        auto fail=[&] {
            if(it!=entries_.end() && it->second.group) {
                if(between) writing_->seen[it->second.group->slot]=ParticleFrame::maxRows+1;
                else it->second.group->invalid=true;
            }
        };
        if(!ordinaryDraw || !key.texture || !n || n%3 || n>ParticleFrame::maxIndices ||
           (!between && (!draw || !material || !draw->transientGeometry || !material->program ||
            draw->vertexSample || draw->singlePlacement || draw->splitVertices ||
            material->program->needsDiffuse || material->program->constants!=1 || material->refractive ||
            (material->screenInputs&~Material::softDepth) ||
            (material->program->textures&~(255u|Material::softDepth)) ||
            !(material->program->textures&1)))) {fail();return;}
        try {
            if(it!=entries_.end() && it->second.group->invalid) return;
            Step s;s.ctx=c;
            auto& b=s.binding;
            b.vs=vs;b.ps=ps;b.bs=bs;b.depth=depth;b.raster=raster;
            b.textures=between?it->second.state.textures:material->program->textures;
            b.sampling=between?it->second.state.sampling:material->program->samplers;
            b.screen=between?it->second.state.screen:material->screenInputs;
            D3D11_RENDER_TARGET_VIEW_DESC d{};
            rt->GetDesc(&d);b.encoded=d.Format==DXGI_FORMAT_B8G8R8A8_UNORM;
            if(!s.streams(n,first) || !constants(c,b,s.vs,s.ps) || !resources(c,b,between)) {fail();return;}
            if(it==entries_.end()) {
                if(slots_>=ParticleFrame::maxRows) return;
                auto g=std::make_shared<ParticleGroup>();
                g->feed=feed_;g->slot=slots_++;g->scene=sequence_;
                g->stride=b.stride;g->vsBytes=b.vsBytes;g->psBytes=b.psBytes;
                auto last=old_.find(key);
                g->token=last!=old_.end() && !last->second.group->invalid && last->second.state.same(b) ?
                         last->second.group->token:++token_;
                it=entries_.emplace(key,Entry{std::move(b),std::move(g)}).first;
            } else if(!it->second.state.same(b)) {fail();return;}
            auto& group=*it->second.group;
            if(!between) {
                draw->particle={it->second.group,group.count++};
                return;
            }
            auto& p=*writing_;
            const auto target=reinterpret_cast<uintptr_t>(rt);
            if(!p.target) p.target=target;
            if(p.target!=target) {p.interrupted=true;return;}
            if(!p.ready) {
                D3D11_QUERY_DESC query{D3D11_QUERY_EVENT,0};
                if(FAILED(device_->CreateQuery(&query,&p.ready))) {p.interrupted=true;return;}
            }
            if(!p.geometry) {
                D3D11_BUFFER_DESC desc{};
                desc.ByteWidth=ParticleFrame::maxBytes;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                if(FAILED(device_->CreateBuffer(&desc,nullptr,&p.geometry))) {p.interrupted=true;return;}
            }
            queue(p,s,group,n);
        } catch(...) {if(between) truncate();else active_=false;}
    }
};
} // namespace vr
