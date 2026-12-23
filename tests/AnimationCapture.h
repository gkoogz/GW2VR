#pragma once
#include "AnimationFrame.h"
#include "ConstantReadback.h"
#include "StagePool.h"
#include <d3d11_1.h>
#include <unordered_map>

namespace vr {
#ifdef GW2VR_TEST_DELAY
namespace test {
// Simulate pending queries in WorldTransitionTests only. No CPU sleep,
// GPU work or command-line timing override in the add-on.
inline unsigned sceneDelayMs{},poseDelayMs{};
}
#endif
// On intervening frames refresh vertex constants and a bounded set of
// player vertex streams. Keep references on the producer for one full scene
// so the driver cannot recycle a buffer address under a live match.
// No pipeline changes, draw calls, flushes or waits.
class AnimationCapture {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct Mesh {
        ID3D11Buffer* vb{};
        ID3D11Buffer* ib{};
        ID3D11VertexShader* vs{};
        ID3D11InputLayout* layout{};
        UINT stride{},vertexOffset{},indexOffset{},count{},first{};
        INT base{};
        DXGI_FORMAT format{};
        // Ring addresses and offsets change as the game streams vertices.
        // This key is only a candidate. Check shader, texture, topology,
        // exact index bytes and current player-relative bounds separately.
        Mesh streamKey() const noexcept {
            return {nullptr,nullptr,vs,layout,stride,0,0,count,0,0,format};
        }
        bool operator==(const Mesh& b) const noexcept {
            return vb==b.vb && ib==b.ib && vs==b.vs && layout==b.layout && stride==b.stride &&
                   vertexOffset==b.vertexOffset && indexOffset==b.indexOffset && count==b.count &&
                   first==b.first && base==b.base && format==b.format;
        }
    };
    // A negative answer means no captured draw can have these arguments.
    // Hash collisions only cost a normal Direct3D state check. A transient
    // stream can legally move in both buffers, so it is keyed by count alone.
    struct Arguments {
        std::array<uint64_t,256> fixed{};
        std::array<uint64_t,64> stream{};
        static UINT key(UINT count,UINT first,INT base) noexcept {
            return ((count*0x9e3779b9u)^(first*0x85ebca6bu)^(UINT(base)*0xc2b2ae35u))>>18;
        }
        void add(const Mesh& m) noexcept {
            if(!m.vb) stream[(m.count>>6)&63]|=uint64_t(1)<<(m.count&63);
            else {
                const UINT k=key(m.count,m.first,m.base);
                fixed[k>>6]|=uint64_t(1)<<(k&63);
            }
        }
        bool possible(UINT count,UINT first,INT base) const noexcept {
            const UINT k=key(count,first,base);
            return ((fixed[k>>6]>>(k&63))&1) || ((stream[(count>>6)&63]>>(count&63))&1);
        }
    } arguments_;
    struct Hash {
        size_t operator()(const Mesh& m) const noexcept {
            return (size_t(m.vb)>>4) ^ (size_t(m.ib)<<3) ^ size_t(m.count)*293 ^
                   m.first ^ m.vertexOffset ^ m.indexOffset ^ UINT(m.base) ^
                   (size_t(m.vs)>>5) ^ (size_t(m.layout)>>6);
        }
    };
    struct Binding {
        Ptr<ID3D11Buffer> vb,ib;
        Ptr<ID3D11VertexShader> vs;
        Ptr<ID3D11InputLayout> layout;
        Ptr<ID3D11PixelShader> ps;
        Ptr<ID3D11ShaderResourceView> diffuse;
        PoseMembers members;
        unsigned slot{},bytes{};
        bool skin{},immutable{},ambiguous{};
        bool wanted(const AnimationFeed& feed) const noexcept {
            for(unsigned j=0;j<members.count;++j)
                if(feed.selected[members.slot[j]]) return true;
            return false;
        }
    };
    struct Copy {
        unsigned slot{},bytes{};
        ConstantReadback::Range constants;
        bool grouped{};
        Ptr<ID3D11Buffer> geometry;
        UINT vertexBytes{},indexBytes{};
    };
    static constexpr size_t regularSlots=3;
    // Busy readbacks should not force the next game tick to miss the
    // player. Two smaller slots can carry the body and a limited set
    // of independent camera witnesses. They never wait on an older slot.
    struct Pending {
        enum Need : uint8_t { Optional, Body, Witness };
        static constexpr unsigned bodyRows=96,bodyBytes=2u<<20,viewRows=48;
        StagePool pool{AnimationFrame::maxBytes};
        ConstantReadback constants;
        std::shared_ptr<AnimationFeed> feed;
        std::vector<Copy> copies;
        std::array<uint8_t,AnimationFrame::maxSlots+1> seen{},hits{};
        Ptr<ID3D11Query> ready,opaqueReady;
        size_t nextCopy{},fencedCopies{};
        std::shared_ptr<AnimationFrame> partial;
        WalkAvatar::View opaque{};
        float opaqueFov{},opaqueAspect{};
        bool filtered{};
        unsigned vertexBytes{},reservedRows{},reservedBytes{};
        std::array<Need,AnimationFrame::maxSlots+1> need{};
        bool compact{};
        unsigned rowLimit() const noexcept { return compact?bodyRows:AnimationFrame::maxRows; }
        unsigned byteLimit() const noexcept { return compact?bodyBytes:AnimationFrame::maxBytes; }
        unsigned sequence{},ordinal{},bytes{},verified{},animated{},requested{},skinned{},immutable{},staticSkipped{};
        uint64_t time{};
        good_render::Camera camera{};
        DrawCamera::Ticket view;
        WalkAvatar player{};
        bool waiting{},retried{};
        void clear() noexcept {
            waiting=retried=false;copies.clear();feed.reset();view.reset();
            nextCopy=fencedCopies=0;partial.reset();opaque={};filtered=false;
            bytes=verified=animated=requested=skinned=immutable=staticSkipped=0;
            seen.fill(0);hits.fill(0);need.fill(Optional);compact=false;
            vertexBytes=reservedRows=reservedBytes=0;
        }
        void release() noexcept {clear();ready.Reset();opaqueReady.Reset();pool.clear();constants.clear();}
        bool early() const noexcept {return fencedCopies && fencedCopies==copies.size();}
    };
    std::unordered_map<Mesh,Binding,Hash> entries_,previous_;
    std::shared_ptr<AnimationFeed> previousFeed_;
    std::shared_ptr<AnimationFeed> source_;
    std::array<Pending,regularSlots+2> ring_;
    Ptr<ID3D11Device> device_;
    Ptr<ID3D11DeviceContext1> ctx1_;
    Pending* writing_{};
    unsigned sequence_{},ordinal_{},slots_{},inspected_{},inspectBytes_{};
    bool streamKeys_{};
    bool building_{};
    void finishGroups() noexcept {
        if(!source_ || !building_) return;
        building_=false;
        try {
            // These entries keep the actual views alive until this scene
            // retires. Pass only a local ordinal to the pose channel.
            std::unordered_map<ID3D11ShaderResourceView*,uint16_t> images;
            for(auto& pair:entries_) {
                auto& entry=pair.second;
                if(entry.ambiguous) continue;
                if(entry.diffuse && (entry.skin || source_->streamed[entry.slot])) {
                    auto tag=images.emplace(entry.diffuse.Get(),uint16_t(entry.slot)).first->second;
                    for(unsigned j=0;j<entry.members.count;++j)
                        source_->sourceImage[entry.members.slot[j]]=tag;
                }
                if(!entry.skin) continue;
                PoseMembers before;
                if(auto it=previous_.find(pair.first);it!=previous_.end()) {
                    const auto& old=it->second;
                    if(!old.ambiguous && old.skin && old.immutable && old.bytes==entry.bytes &&
                       old.ps==entry.ps && old.diffuse==entry.diffuse) before=old.members;
                }
                if(before.count>1 || entry.members.count>1)
                    source_->repeated.push_back({entry.members,before});
            }
        } catch(...) {
            // No partially configured group can use arbitrary draw order.
            for(auto& item:entries_) if(item.second.members.count>1) item.second.ambiguous=true;
        }
    }
    bool armed_{},filtered_{};
    // A publication cannot overwrite a newer frame, even if a driver
    // answers queries on a different poll or the consumer skips a frame.
    template<class Context>
    static HRESULT publish(Context* ctx,Pending& p) {
        if(!p.feed || !p.player.valid) return S_FALSE;
        const auto prior=std::atomic_load(&p.feed->latest);
        if(prior && (prior->scene>p.sequence || (prior->scene==p.sequence && prior->ordinal>=p.ordinal))) return S_FALSE;
        // Retain completed *copies*, never mapped resources. If a late
        // vertex range is busy, retry that row on the next nonblocking
        // poll without re-reading hundreds of preceding constant buffers.
        if(!p.partial) {
            p.partial=std::make_shared<AnimationFrame>();
            p.partial->camera=p.camera;p.partial->player=p.player;
            p.partial->compact=p.compact;
            p.partial->time=p.time;p.partial->ordinal=p.ordinal;
            if(p.opaque.valid && std::abs(p.opaqueFov-p.camera.fov)<.0001f &&
               std::abs(p.opaqueAspect-p.camera.aspect)<.0001f)p.partial->opaque=p.opaque;
            p.partial->data.reserve(p.bytes);
            p.partial->vertices.reserve(p.vertexBytes);
            p.filtered=p.feed->ready.load(std::memory_order_acquire);
        }
        auto& fresh=p.partial;
        fresh->retried=p.retried;
        fresh->earlyFence=p.early();
        const bool filtered=p.filtered;
        ConstantReadback::Reader<Context> input(ctx);
        for(;p.nextCopy<p.copies.size();++p.nextCopy) {
            auto& row=p.copies[p.nextCopy];
            // For shared meshes this slot names a staging position.
            // Filtering it as a character before matching loses the
            // update whenever two actors trade submission order.
            if(p.seen[row.slot]==1 && (!filtered || row.grouped || p.feed->selected[row.slot])) {
                const uint8_t* cb=nullptr;
                auto result=input.get(row.constants,cb);
                if(result!=S_OK) return result;
                if(!row.geometry) fresh->place(row.slot,cb,row.bytes);
                else if(const auto* part=p.feed->piece(row.slot);part && part->vertexBytes==row.vertexBytes) {
                    D3D11_MAPPED_SUBRESOURCE stream{};
                    result=ctx->Map(row.geometry.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&stream);
                    if(result==S_OK) {
                        const auto* vb=static_cast<const uint8_t*>(stream.pData);
                        if(part->matches(cb,row.bytes,vb+row.vertexBytes,
                                         row.indexBytes,vb,row.vertexBytes,p.feed->reference,p.camera,p.player))
                            fresh->place(row.slot,cb,row.bytes,vb,row.vertexBytes);
                        ctx->Unmap(row.geometry.Get(),0);
                    }
                }
                if(result!=S_OK) return result;
            }
        }
        // No checkout may be reused until the complete packet was read.
        for(auto& row:p.copies) {
            if(row.geometry) p.pool.recycle(row.geometry);
        }
        p.pool.nextFrame();
        p.feed->resolve(*fresh,filtered);
#ifdef GW2VR_FRAME_AUDIT
        FILE* file=nullptr;
        if(!fopen_s(&file,GW2VR_AUDIT_DIR "animation.tsv","a") && file) {
            std::fprintf(file,"%u %u %llu %llu %u %u %u %u %u %u %u %u %zu %u %u\n",
                p.sequence,p.ordinal,p.time,GetTickCount64(),p.requested,p.skinned,p.immutable,p.verified,
                p.animated,p.staticSkipped,p.bytes,fresh->count,fresh->data.size(),fresh->repeated,fresh->matched);
            std::fclose(file);
        }
#endif
        p.feed->publish(std::move(fresh),p.view);
        return S_OK;
    }
    // The two extra copies come from this exact draw, before the game
    // can discard either dynamic range. Pack both into one staging map.
    bool capturePiece(ID3D11DeviceContext* c,Pending& p,Copy& row,const Mesh& draw,
                      const PlayerGeometry::Piece& part) {
        if(draw.base<0 || !draw.vb || !draw.ib || !part.vertexBytes) return false;
        D3D11_BUFFER_DESC vb{},ib{};
        draw.vb->GetDesc(&vb);draw.ib->GetDesc(&ib);
        if(vb.Usage!=D3D11_USAGE_DYNAMIC || ib.Usage!=D3D11_USAGE_DYNAMIC || vb.MiscFlags || ib.MiscFlags)
            return false;
        const auto size=draw.format==DXGI_FORMAT_R16_UINT?2u:draw.format==DXGI_FORMAT_R32_UINT?4u:0u;
        const uint64_t vx=draw.vertexOffset+uint64_t(draw.base)*draw.stride;
        const uint64_t ix=draw.indexOffset+uint64_t(draw.first)*size;
        row.vertexBytes=part.vertexBytes;
        row.indexBytes=UINT(part.indices.size());
        if(!size || row.indexBytes!=uint64_t(draw.count)*size || vx+row.vertexBytes>vb.ByteWidth ||
           ix+row.indexBytes>ib.ByteWidth || vx%4 || ix%size ||
           p.vertexBytes+row.vertexBytes>PlayerGeometry::maxBytes) return false;
        if(!p.pool.buffer(device_.Get(),row.vertexBytes+row.indexBytes,row.geometry)) return false;
        const D3D11_BOX verts{UINT(vx),0,0,UINT(vx)+row.vertexBytes,1,1};
        const D3D11_BOX indices{UINT(ix),0,0,UINT(ix)+row.indexBytes,1,1};
        c->CopySubresourceRegion(row.geometry.Get(),0,0,0,0,draw.vb,0,&verts);
        c->CopySubresourceRegion(row.geometry.Get(),0,row.vertexBytes,0,0,draw.ib,0,&indices);
        p.vertexBytes+=row.vertexBytes;
        return true;
    }
    void copy(ID3D11DeviceContext* c,UINT count,UINT first,INT base) {
        if(!writing_ || count<6 || !arguments_.possible(count,first,base)) return;
        auto& p=*writing_;
        Ptr<ID3D11VertexShader> vs;
        Ptr<ID3D11Buffer> vb,ib;
        Ptr<ID3D11InputLayout> layout;
        Mesh mesh;
        c->IAGetVertexBuffers(0,1,&vb,&mesh.stride,&mesh.vertexOffset);
        c->IAGetIndexBuffer(&ib,&mesh.format,&mesh.indexOffset);
        c->VSGetShader(&vs,nullptr,nullptr);
        c->IAGetInputLayout(&layout);
        mesh.vb=vb.Get();mesh.ib=ib.Get();mesh.vs=vs.Get();mesh.layout=layout.Get();
        mesh.first=first;mesh.base=base;mesh.count=count;
        auto it=entries_.find(mesh);
        if(it==entries_.end() && streamKeys_ && count<=PlayerGeometry::maxIndices)
            it=entries_.find(mesh.streamKey());
        if(it==entries_.end() || it->second.ambiguous) return;
        const auto& entry=it->second;
        if(p.seen[entry.slot]==2 || (p.compact && p.need[entry.slot]==Pending::Optional)) return;
        const PlayerGeometry::Piece* part=nullptr;
        if(!it->first.vb) {
            part=p.feed->piece(entry.slot);
            if(!part && !p.feed->origin && previousFeed_)
                part=previousFeed_->piece(p.feed->toPrevious[entry.slot]);
            if(!part) return;
        }
        if((filtered_ && !entry.wanted(*p.feed)) ||
           (!filtered_ && !entry.skin && previousFeed_ && p.feed->toPrevious[entry.slot] &&
            previousFeed_->ready.load(std::memory_order_acquire) &&
            !previousFeed_->selected[p.feed->toPrevious[entry.slot]])) {++p.staticSkipped;return;}
        D3D11_PRIMITIVE_TOPOLOGY topology{};
        c->IAGetPrimitiveTopology(&topology);
        if(topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST) return;
        Ptr<ID3D11RenderTargetView> rt;
        Ptr<ID3D11DepthStencilView> z;
        c->OMGetRenderTargets(1,&rt,&z);
        if(!rt || !z) return;
        D3D11_RENDER_TARGET_VIEW_DESC view{};
        rt->GetDesc(&view);
        if(view.Format!=DXGI_FORMAT_B8G8R8A8_UNORM && view.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) return;
        Ptr<ID3D11DepthStencilState> depth;
        c->OMGetDepthStencilState(&depth,nullptr);
        if(depth) {
            D3D11_DEPTH_STENCIL_DESC desc{};
            depth->GetDesc(&desc);
            if(!desc.DepthEnable || desc.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ALL) return;
        }
        Ptr<ID3D11PixelShader> ps;
        Ptr<ID3D11ShaderResourceView> texture;
        c->PSGetShader(&ps,nullptr,nullptr);
        c->PSGetShaderResources(0,1,&texture);
        if(ps!=entry.ps || texture!=entry.diffuse) return;
        Ptr<ID3D11Buffer> constants;
        UINT offset{},length{};
        ctx1_->VSGetConstantBuffers1(0,1,&constants,&offset,&length);
        if(!constants || offset || (length && uint64_t(length)*16<entry.bytes)) return;
        D3D11_BUFFER_DESC desc{};
        constants->GetDesc(&desc);
        if(desc.MiscFlags || desc.ByteWidth!=entry.bytes) return;
        // Only a compatible body pass can consume a slot. The same
        // mesh also appears in depth, shadow, outline and effect draws.
        unsigned slot=entry.slot;
        if(entry.members.count>1) {
            const auto hit=p.hits[slot];
            if(hit>=entry.members.count) {
                for(unsigned j=0;j<entry.members.count;++j) p.seen[entry.members.slot[j]]=2;
                return;
            }
            ++p.hits[entry.slot];
            slot=entry.members.slot[hit];
        }
        if(p.seen[slot]) {p.seen[slot]=2;return;}
        p.seen[slot]=1;
        const auto rounded=AnimationFrame::rounded(entry.bytes);
        if(p.need[slot]==Pending::Body) {
            --p.reservedRows;p.reservedBytes-=rounded;
        }
        if(p.copies.size()+p.reservedRows>=p.rowLimit() ||
           p.bytes+rounded+p.reservedBytes>p.byteLimit()) return;
        Copy row{slot,entry.bytes,{},entry.members.count>1};
        if(part && !capturePiece(c,p,row,mesh,*part)) return;
        if(!p.constants.copy(device_.Get(),c,constants.Get(),entry.bytes,row.constants))return;
        p.bytes+=AnimationFrame::rounded(entry.bytes);
        p.copies.push_back(std::move(row));
        ++p.verified;
        p.animated+=entry.skin;
    }
public:
    void cancel() noexcept {
        writing_=nullptr;armed_=false;
        entries_.clear();previous_.clear();source_.reset();previousFeed_.reset();
        for(auto& p:ring_) p.release();
        ctx1_.Reset();device_.Reset();
    }
    void scene(ID3D11Device* device,unsigned sequence,bool active,ClipSource reference) noexcept {
        if(!device || !active) {cancel();return;}
        if(device_.Get()!=device) {cancel();device_=device;}
        if(writing_) {writing_->clear();writing_=nullptr;}
        armed_=false;
        previous_.clear();previousFeed_.reset();
        if(sequence_+1==sequence) {
            entries_.swap(previous_);
            previousFeed_=std::move(source_);
        }
        entries_.clear();source_.reset();sequence_=sequence;ordinal_=1;slots_=0;building_=true;
        inspected_=inspectBytes_=0;streamKeys_=false;
        try {
            source_=std::make_shared<AnimationFeed>();
            source_->scene=sequence_;
            source_->reference=reference;
            if(previousFeed_) source_->metric=previousFeed_->metric;
            source_->prior=previousFeed_;
        } catch(...) {}
    }
    const std::shared_ptr<AnimationFeed>& feed() const noexcept {return source_;}
    bool canInspect(UINT bytes) noexcept {
        if(!source_ || !bytes || inspected_>=PlayerGeometry::maxInputs ||
           bytes>(12u<<20)-inspectBytes_) return false;
        ++inspected_;inspectBytes_+=bytes;return true;
    }
    void remember(ID3D11DeviceContext* c,Snapshot& s,ID3D11Buffer* vb,ID3D11Buffer* ib,
                  ID3D11VertexShader* vs,ID3D11InputLayout* input,UINT vo,UINT io,
                  UINT count,UINT first,INT base,DXGI_FORMAT fmt,UINT bytes,bool immutable,bool streamed=false) noexcept {
        if(!source_ || !vb || !ib || !vs || !input || !bytes || bytes%16 || bytes>65536 ||
           s.transientGeometry!=streamed || s.instanceStride || s.instanceCount!=1 || s.surfaceOnly ||
           s.overlay!=OverlayBlend::None || !s.stride) return;
        try {
            Mesh mesh{vb,ib,vs,input,s.stride,vo,io,count,first,base,fmt};
            if(streamed) {mesh=mesh.streamKey();streamKeys_=true;}
            if(auto it=entries_.find(mesh);it!=entries_.end()) {
                auto& e=it->second;
                source_->unlink(e.slot);
                if(streamed) source_->streamed[e.slot]=0;
                if(e.ambiguous || !e.skin || !immutable || !e.immutable || bytes!=e.bytes ||
                   e.members.count>=PoseMembers::limit || slots_>=AnimationFrame::maxSlots ||
                   !scenery::skinned(s)) {e.ambiguous=true;return;}
                Ptr<ID3D11PixelShader> ps;
                Ptr<ID3D11ShaderResourceView> diffuse;
                c->PSGetShader(&ps,nullptr,nullptr);
                c->PSGetShaderResources(0,1,&diffuse);
                if(e.ps!=ps || e.diffuse!=diffuse) {e.ambiguous=true;return;}
                e.members.add(++slots_);s.animationSlot=slots_;
                source_->witness[slots_]=source_->witness[e.slot];
                return;
            }
            if(slots_>=AnimationFrame::maxSlots) return;
            Binding entry;
            c->PSGetShader(&entry.ps,nullptr,nullptr);
            if(!entry.ps) return;
            c->PSGetShaderResources(0,1,&entry.diffuse);
            entry.vb=vb;entry.ib=ib;entry.vs=vs;entry.layout=input;
            entry.slot=++slots_;entry.members.add(entry.slot);entry.bytes=bytes;
            entry.skin=scenery::skinned(s);entry.immutable=immutable;
            const auto& current=entries_.emplace(mesh,std::move(entry)).first->second;
            s.animationSlot=current.slot;
            source_->streamed[current.slot]=streamed;
            if(!streamed) source_->witness[current.slot]={reinterpret_cast<uintptr_t>(s.vs.get()),current.slot};
            if(auto old=previous_.find(mesh);(immutable || streamed) && old!=previous_.end()) {
                const auto& prev=old->second;
                if(!prev.ambiguous && prev.members.count==1 && (prev.immutable || streamed) && prev.skin==current.skin && prev.bytes==bytes &&
                   prev.ps==current.ps && prev.diffuse==current.diffuse)
                    source_->link(current.slot,prev.slot);
            }
        } catch(...) {s.animationSlot=0;}
    }
private:
    friend struct PoseReadbackTest;
    template<class Context>
    void collect(Context* ctx) noexcept {
        if(!ctx) return;
        for(auto& p:ring_) if(p.waiting) {
            auto hr=ctx->GetData(p.early()?p.opaqueReady.Get():p.ready.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
#ifdef GW2VR_TEST_DELAY
            if(hr==S_OK && test::poseDelayMs && p.sequence>3 &&
               GetTickCount64()-p.time<test::poseDelayMs)continue;
#endif
            if(hr==S_FALSE) continue;
            const auto expiry=p.animated && p.vertexBytes ? AnimationFrame::lastChance:AnimationFrame::lifetime;
            if(hr==S_OK && GetTickCount64()-p.time<=expiry) {
                // The query can complete earlier than the full scene's
                // depth readback. Leave it in the ring until the producer
                // has read that scene's anchors. Never wait for the GPU.
                if(p.feed && p.feed==source_ && !p.feed->origin &&
                   (!p.feed->repeated.empty() || streamKeys_ || p.vertexBytes)) continue;
                // A nonblocking read can be busy even after the event.
                // Keep this packet intact for the next normal poll, with
                // its original expiry and sequence. Newer frames can win.
                try {
                    if(publish(ctx,p)==DXGI_ERROR_WAS_STILL_DRAWING) {p.retried=true;continue;}
                } catch(...) {}
            }
            p.clear();
        }
    }
public:
    void poll(ID3D11DeviceContext* ctx) noexcept {collect(ctx);}
    bool available() const noexcept {return armed_ && source_ && !entries_.empty();}
    bool active() const noexcept {return writing_!=nullptr;}
    void start(ID3D11DeviceContext* c) noexcept {
        if(!c || !available() || writing_) return;
        poll(c);
        if(!ctx1_ && FAILED(c->QueryInterface(IID_PPV_ARGS(&ctx1_)))) return;
        for(size_t index=0;index<ring_.size();++index) {
            auto& p=ring_[index];
            if(p.waiting)continue;
            const bool compact=index>=regularSlots;
            if(compact && source_->pieces.empty() &&
               (source_->origin || !previousFeed_ || previousFeed_->pieces.empty())) return;
            const D3D11_QUERY_DESC query{D3D11_QUERY_EVENT,0};
            if(!p.ready && FAILED(device_->CreateQuery(&query,&p.ready))) return;
            p.clear();p.constants.reset();p.feed=source_;p.time=GetTickCount64();p.sequence=sequence_;p.ordinal=++ordinal_;
            p.compact=compact;
            filtered_=source_->ready.load(std::memory_order_acquire);
            arguments_={};
            unsigned witnesses=0;
            // Hold space until each player binding arrives. A repeated
            // mesh needs all candidates for the identity check.
            for(const auto& pair:entries_) {
                const auto& item=pair.second;
                if(item.ambiguous || (filtered_ && !item.wanted(*source_))) continue;
                const auto& m=item.members;
                bool protect=false;
                for(unsigned j=0;j<m.count && !protect;++j) {
                    const auto k=m.slot[j];
                    protect=source_->priority[k] || (!source_->origin && previousFeed_ &&
                        previousFeed_->priority[source_->toPrevious[k]]);
                }
                if(compact && !protect) {
                    if(witnesses>=Pending::viewRows || !item.immutable || m.count!=1 ||
                       !source_->witness[item.slot].binding) continue;
                    p.need[item.slot]=Pending::Witness;
                    ++witnesses;
                }
                arguments_.add(pair.first);
                if(!protect)continue;
                if(p.reservedRows+m.count>p.rowLimit() ||
                   p.reservedBytes+m.count*AnimationFrame::rounded(item.bytes)>p.byteLimit()) {
                    if(compact){p.clear();return;}
                    continue;
                }
                for(unsigned j=0;j<m.count;++j)p.need[m.slot[j]]=Pending::Body;
                p.reservedRows+=m.count;
                p.reservedBytes+=m.count*AnimationFrame::rounded(item.bytes);
            }
            if(compact && !p.reservedRows){p.clear();return;}
#ifdef GW2VR_FRAME_AUDIT
            for(auto& item:entries_) if(!item.second.ambiguous) {
                const auto n=item.second.members.count;
                p.requested+=n;p.skinned+=item.second.skin*n;p.immutable+=item.second.immutable*n;
            }
#endif
            writing_=&p;return;
        }
    }
    void observe(ID3D11DeviceContext* c,UINT count,UINT first,INT base) noexcept {
        try {copy(c,count,first,base);}
        catch(...) {if(writing_) writing_->clear();writing_=nullptr;}
    }
    void boundary(const good_render::Moment& m) noexcept {
        auto* p=writing_;
        if(!p || !m.context || m.map)return;
        if(m.moment==good_render::MOMENT_AFTER_OPAQUE && m.camera) {
            // This callback can be inside a game query. Scalars only.
            const auto& c=*m.camera;
            std::memcpy(p->opaque.p,c.position,sizeof p->opaque.p);
            std::memcpy(p->opaque.forward,c.front,sizeof p->opaque.forward);
            std::memcpy(p->opaque.up,c.up,sizeof p->opaque.up);
            p->opaque.valid=true;
            p->opaqueFov=c.fov;p->opaqueAspect=c.aspect;
        }
        // The animation consumer needs only depth-writing draws. On a
        // normal frame their transfers can finish before water, particles
        // and post effects. A later copy invalidates this early marker.
        if(m.moment!=good_render::MOMENT_AFTER_DECALS || p->copies.empty() || p->fencedCopies)return;
        const D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
        if(!p->opaqueReady && FAILED(device_->CreateQuery(&q,&p->opaqueReady)))return;
        m.context->End(p->opaqueReady.Get());
        p->fencedCopies=p->copies.size();
    }
    void end(const good_render::Moment& m,bool walking,const WalkAvatar& player,
             const DrawCamera::Ticket& view={}) noexcept {
        if(m.moment!=good_render::MOMENT_WORLD_FINISHED) return;
        armed_=walking && m.context && m.camera && !m.map && m.linear_depth;
        finishGroups();
        previous_.clear();
        poll(m.context);
        auto* p=writing_;
        writing_=nullptr;
        if(!p) return;
        if(!armed_ || !p->feed || p->copies.empty()) {p->clear();return;}
        p->camera=*m.camera;p->player=player;p->view=view;
        if(!p->early()) m.context->End(p->ready.Get());
        p->waiting=true;
    }
};
} // namespace vr
