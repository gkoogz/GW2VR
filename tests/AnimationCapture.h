#pragma once
#include "AnimationFrame.h"
#include "JointReadback.h"
#include "ConstantReadback.h"
#include "CameraTrack.h"
#include "StagePool.h"
#include <d3d11_1.h>
#include <unordered_map>

namespace vr {
#ifdef GW2VR_TEST_DELAY
namespace test {
// Simulate pending queries in WorldTransitionTests only. No CPU sleep,
// GPU work or command-line timing override in the add-on.
inline unsigned sceneDelayMs{},poseDelayMs{},decodeDelayMs{};
// CPU time of the pose capture on the game's thread. Tests only.
struct Producer {
    static inline double ms{},cycles{}; // the second leaves out other programs
    static inline unsigned depth{};
    static ULONG64 spent() noexcept {ULONG64 n{};QueryThreadCycleTime(GetCurrentThread(),&n);return n;}
    const bool outer=!depth++;
    const double began=outer?CameraTrack::now():0;
    const ULONG64 first=outer?spent():0;
    ~Producer() {
        --depth;
        if(outer) {cycles+=double(spent()-first);ms+=CameraTrack::now()-began;}
    }
};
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
        bool compact{},opening{},preview{},across{};
        bool ordinary{}; // an opening pose of a scene that is still unread
        uint8_t released{}; // his parts went ahead of an unread scene, 2 across two
        unsigned views{};   // witnesses in the packet that goes ahead
        // Once nobody reads the copies any more. A packet that only went
        // ahead can still be needed for its own scene, with its cloth.
        void recycle() {
            for(auto& row:copies) if(row.geometry) pool.recycle(row.geometry);
            pool.nextFrame();
        }
        // The same copies can be read twice, his parts first.
        void restart() noexcept {partial.reset();nextCopy=0;views=0;preview=false;}
        bool ahead(const Copy& row) const noexcept {
            if(row.grouped) return false;
            if(need[row.slot]==Body) return true;
            return feed->witness[row.slot].binding && views<viewRows;
        }
        unsigned rowLimit() const noexcept { return compact?bodyRows:AnimationFrame::maxRows; }
        unsigned byteLimit() const noexcept { return compact?bodyBytes:AnimationFrame::maxBytes; }
        unsigned sequence{},ordinal{},game{},instant{},bytes{},verified{},animated{},requested{},skinned{},immutable{},staticSkipped{};
        uint64_t time{};
        double clock{};
        good_render::Camera camera{};
        DrawCamera::Ticket view;
        WalkAvatar player{};
        bool waiting{},retried{};
        void clear() noexcept {
            waiting=retried=false;copies.clear();feed.reset();view.reset();
            fencedCopies=0;opaque={};filtered=false;released=0;instant=0;restart();
            game=bytes=verified=animated=requested=skinned=immutable=staticSkipped=0;
            seen.fill(0);hits.fill(0);need.fill(Optional);compact=opening=preview=across=ordinary=false;
            vertexBytes=reservedRows=reservedBytes=0;
        }
        void release() noexcept {clear();ready.Reset();opaqueReady.Reset();pool.clear();constants.clear();}
        bool early() const noexcept {return fencedCopies && fencedCopies==copies.size();}
    };
    std::unordered_map<Mesh,Binding,Hash> entries_,previous_;
    std::shared_ptr<AnimationFeed> previousFeed_;
    std::shared_ptr<AnimationFeed> olderFeed_; // only while captures overlap
    std::shared_ptr<AnimationFeed> source_;
    JointReadback joints_;
#ifdef GW2VR_TEST_POSE_STORAGE
    std::shared_ptr<pose::Storage> storage_;
#endif
    std::array<Pending,regularSlots+2> ring_;
    Ptr<ID3D11Device> device_;
    Ptr<ID3D11DeviceContext1> ctx1_;
    Pending* writing_{};
    unsigned sequence_{},ordinal_{},slots_{};
    PlayerGeometry::Inspection inspection_;
    bool streamKeys_{},triedOpening_{};
    unsigned priorOrdinal_{};
    std::shared_ptr<PoseJournal> journal_=std::make_shared<PoseJournal>();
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
        const bool his=p.compact || p.preview;
        const auto prior=std::atomic_load(his ? &p.feed->completePlayer : &p.feed->latest);
        if(prior && (prior->scene>p.sequence || (prior->scene==p.sequence && prior->ordinal>=p.ordinal))) {
            if(his && p.feed->journal) p.feed->journal->mark(p.game,PoseJournal::Overtook);
            return S_FALSE;
        }
        // Retain completed *copies*, never mapped resources. If a late
        // vertex range is busy, retry that row on the next nonblocking
        // poll without re-reading hundreds of preceding constant buffers.
        if(!p.partial) {
            p.partial=p.feed->packet();
            p.partial->camera=p.camera;p.partial->player=p.player;
            p.partial->compact=p.compact;
            using Capture=AnimationFrame::Capture;
            p.partial->capture=p.opening && !p.ordinary ? Capture::Boundary : p.preview ? Capture::Early : Capture::Update;
            p.partial->time=p.time;p.partial->clock=p.clock;p.partial->ordinal=p.ordinal;p.partial->game=p.game;
            p.partial->instant=p.instant;
            if(p.opaque.valid && std::abs(p.opaqueFov-p.camera.fov)<.0001f &&
               std::abs(p.opaqueAspect-p.camera.aspect)<.0001f)p.partial->opaque=p.opaque;
            p.feed->reservePacket(*p.partial,p.preview ? std::min(p.bytes,Pending::bodyBytes) : p.bytes,p.vertexBytes);
            p.filtered=p.feed->ready.load(std::memory_order_acquire);
        }
        // The new table only contains unambiguous direct links until
        // its own anchors arrive. Read a streamed piece against the last
        // complete scene, including the live indices and player bounds.
        auto front=p.preview ? p.feed->prior.lock() : nullptr;
        const auto between=p.preview && p.across ? front : nullptr;
        if(between) front=between->prior.lock();
        if(p.preview && !front) return S_FALSE;
        const auto earlier=[&](unsigned slot) {
            slot=p.feed->toPrevious[slot];
            return between ? between->toPrevious[slot] : slot;
        };
        auto& fresh=p.partial;
        fresh->retried=p.retried;
        fresh->earlyFence=p.early();
        const bool filtered=p.filtered;
        const auto whole=[&](const auto& row) {
            return !his || row.grouped || p.need[row.slot]==Pending::Body ||
                (front ? front->his(earlier(row.slot)) : !filtered || p.feed->his(row.slot));
        };
        ConstantReadback::Reader<Context> input(ctx);
        for(;p.nextCopy<p.copies.size();++p.nextCopy) {
            auto& row=p.copies[p.nextCopy];
            if(p.preview && !p.compact && !p.ahead(row)) continue;
            // For shared meshes this slot names a staging position.
            // Filtering it as a character before matching loses the
            // update whenever two actors trade submission order.
            if(p.seen[row.slot]==1 && (!filtered || row.grouped || p.feed->selected[row.slot])) {
                const uint8_t* cb=nullptr;
                auto result=input.get(row.constants,cb);
                if(result!=S_OK) return result;
                // A witness only testifies to the camera. In a packet of his
                // nothing else of it is ever drawn, so the matrix will do.
                if(!row.geometry) fresh->place(row.slot,cb,whole(row) ? row.bytes : std::min(row.bytes,scenery::Placement::searched));
                else if(const auto* part=front ? front->piece(earlier(row.slot)) : p.feed->piece(row.slot);
                        part && part->vertexBytes==row.vertexBytes) {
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
                p.views+=p.need[row.slot]!=Pending::Body;
            }
        }
        // No checkout may be reused until the complete packet was read.
        if(!p.preview) p.recycle();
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
        p.feed->publish(std::move(fresh),p.opening ? DrawCamera::Ticket{} : p.view);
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
        stage(c,mesh);
    }
    void stage(ID3D11DeviceContext* c,const Mesh& mesh) {
        auto& p=*writing_;
        const auto& table=p.opening?previous_:entries_;
        auto it=table.find(mesh);
        if(it==table.end() && (p.opening || streamKeys_) && mesh.count<=PlayerGeometry::maxIndices)
            it=table.find(mesh.streamKey());
        if(it==table.end() || it->second.ambiguous) return;
        const auto& entry=it->second;
        if(p.seen[entry.slot]==2 || (p.compact && p.need[entry.slot]==Pending::Optional)) return;
        const PlayerGeometry::Piece* part=nullptr;
        if(!it->first.vb) {
            part=p.feed->piece(entry.slot);
            if(unsigned old=entry.slot;!part && !p.feed->origin)
                if(const auto* front=known(*p.feed,old)) part=front->piece(old);
            if(!part) return;
        }
        unsigned before=entry.slot;
        const auto* settled=filtered_ ? nullptr : known(*p.feed,before);
        if((filtered_ && !entry.wanted(*p.feed)) ||
           (!filtered_ && !entry.skin && settled && before &&
            settled->ready.load(std::memory_order_acquire) &&
            !settled->selected[before])) {++p.staticSkipped;return;}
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
#ifdef GW2VR_TEST_COPY_TIME
        ++audit::copyFrame.poses;
#endif
        p.bytes+=AnimationFrame::rounded(entry.bytes);
        p.copies.push_back(std::move(row));
        ++p.verified;
        p.animated+=entry.skin;
    }
public:
    void cancel() noexcept {
        writing_=nullptr;armed_=false;
        joints_.reset();
        entries_.clear();previous_.clear();source_.reset();previousFeed_.reset();olderFeed_.reset();
#ifdef GW2VR_TEST_POSE_STORAGE
        storage_.reset();
#endif
        for(auto& p:ring_) p.release();
        ctx1_.Reset();device_.Reset();
    }
    void scene(ID3D11Device* device,unsigned sequence,bool active,ClipSource reference,bool overlapped=false) noexcept {
        if(!device || !active) {cancel();return;}
        if(device_.Get()!=device) {cancel();device_=device;}
        joints_.scene();
        if(writing_) {writing_->clear();writing_=nullptr;}
        armed_=false;
        previous_.clear();
        olderFeed_=overlapped && sequence_+1==sequence ? std::move(previousFeed_) : nullptr;
        previousFeed_.reset();
        triedOpening_=false;priorOrdinal_=ordinal_;
        if(sequence_+1==sequence) {
            entries_.swap(previous_);
            previousFeed_=std::move(source_);
        }
        entries_.clear();source_.reset();sequence_=sequence;ordinal_=1;slots_=0;building_=true;
        inspection_={};streamKeys_=false;
        try {
            source_=std::make_shared<AnimationFeed>();
#ifdef GW2VR_TEST_POSE_STORAGE
            if(audit::poseStorage.mode.load()==audit::PoseStorageTrial::Recycle) {
                if(!storage_)try {storage_=std::make_shared<pose::Storage>();} catch(...) {}
                source_->storage=storage_;
            } else storage_.reset();
#endif
            source_->scene=sequence_;
            source_->journal=journal_;
            source_->reference=reference;
            if(previousFeed_) source_->metric=previousFeed_->metric;
            source_->prior=previousFeed_;
            source_->overlapped=overlapped && previousFeed_;
            if(source_->overlapped) previousFeed_->lastOrdinal=priorOrdinal_;
        } catch(...) {}
    }
    const std::shared_ptr<AnimationFeed>& feed() const noexcept {return source_;}
    PoseJournal& journal() noexcept {return *journal_;}
    // The poses of one particular scene. Two can be on their way at once.
    std::shared_ptr<AnimationFeed> feed(unsigned scene) const noexcept {
        for(const auto& f:{source_,previousFeed_}) if(f && f->scene==scene) return f;
        return {};
    }
    bool reserveInspection(UINT& prefix,UINT whole,size_t spare) noexcept {
        return source_ && inspection_.reserve(prefix,whole,spare);
    }
#ifdef GW2VR_MOTION_AUDIT
    bool observeSkin(const Snapshot& s,ID3D11Buffer* vb,ID3D11Buffer* ib,
                     ID3D11VertexShader* vs,ID3D11InputLayout* input,UINT vo,UINT io,
                     UINT count,UINT first,INT base,DXGI_FORMAT fmt,UINT bytes) const noexcept {
        const Mesh key{vb,ib,vs,input,s.stride,vo,io,count,first,base,fmt};
        if(!previousFeed_)return false;
        const auto it=previous_.find(key);
        if(it==previous_.end())return false;
        const auto& e=it->second;
        if(!e.immutable || !e.skin || e.bytes!=bytes)return false;
        if(audit::checkJoints.load(std::memory_order_relaxed)) {
            if(e.ambiguous || e.members.count!=1 || s.splitVertices || s.singlePlacement ||
               !e.slot || e.slot>AnimationFrame::maxSlots)return false;
            if(previousFeed_->jointKeys) {
                const auto& key=(*previousFeed_->jointKeys)[e.slot];
                if(key && key->known())return false;
            }
        }
        // This preference changes staging only. No worker-owned flags
        // may be read while it is still choosing its player parts.
        if(!previousFeed_->ready.load(std::memory_order_acquire))return true;
        for(unsigned j=0;j<e.members.count;++j) {
            const auto i=e.members.slot[j];
            if(i && i<previousFeed_->selected.size() && previousFeed_->selected[i] &&
               previousFeed_->his(i))return true;
        }
        return false;
    }
    void trackJoints(const Snapshot& s,bool requested) noexcept {
        if(source_ && previousFeed_ && s.animationSlot && !s.splitVertices && !s.singlePlacement &&
           !s.transientGeometry && scenery::skinned(s) && audit::checkJoints.load(std::memory_order_relaxed))
            source_->linkJoint(s.animationSlot,*previousFeed_,requested);
    }
#endif
    // The identity here is the direct, unique binding just established by
    // remember(). A second draw with the same key calls unlink(). It can
    // no longer inherit or apply a verification from that scene.
    void verifySkin(ID3D11DeviceContext* c,const Snapshot& s,ID3D11Buffer* vb,UINT firstV,UINT bytesV,
                    ID3D11Buffer* ib,UINT firstI,UINT bytesI,UINT width,UINT bytes) noexcept {
        const auto k=s.animationSlot;
        if(!source_ || !previousFeed_ || !k || k>AnimationFrame::maxSlots || !source_->toPrevious[k] ||
           !s.vs || !s.vs->joints || s.vs->joints.rows>bytes/16 || s.transientGeometry ||
           s.splitVertices || s.singlePlacement || !scenery::skinned(s))return;
        source_->linkJoint(k,*previousFeed_,true);
        if(!source_->jointKeys)return;
        const auto& key=(*source_->jointKeys)[k];
        if(!key || key->known() || JointReadback::restore(s,*key,bytes) || !key->needed())return;
        joints_.offer(c,key,s,vb,firstV,bytesV,ib,firstI,bytesI,width,bytes);
    }
    void remember(ID3D11DeviceContext* c,Snapshot& s,ID3D11Buffer* vb,ID3D11Buffer* ib,
                  ID3D11VertexShader* vs,ID3D11InputLayout* input,UINT vo,UINT io,
                  UINT count,UINT first,INT base,DXGI_FORMAT fmt,UINT bytes,bool immutable,bool streamed=false,uint64_t began=0,double clock=0) noexcept {
        if(!source_ || !vb || !ib || !vs || !input || !bytes || bytes%16 || bytes>65536 ||
           s.transientGeometry!=streamed || s.instanceStride || s.instanceCount!=1 || s.surfaceOnly ||
           s.overlay!=OverlayBlend::None || !s.stride) return;
        try {
            Mesh mesh{vb,ib,vs,input,s.stride,vo,io,count,first,base,fmt};
            // The full-scene frame would otherwise have no independent
            // pose. Reuse its already observed draw arguments. The old
            // table stays alive through this draw interval only.
#ifdef GW2VR_TEST_DELAY
            const test::Producer timed;
#endif
            if(began && !triedOpening_) {
                triedOpening_=true;
                source_->began=began;source_->clock=clock;
                begin(c,began,clock);
            }
            if(writing_ && writing_->opening && arguments_.possible(count,first,base)) {
                try {stage(c,mesh);}
                catch(...) {writing_->clear();writing_=nullptr;}
            }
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
                // While the scenery is still pending his complete group
                // takes the direct links on the preceding table at once.
                // Everybody else waits for the scene with the same copies.
                const bool latest=p.feed && p.feed==source_;
                if(p.feed && (latest || (olderFeed_ && p.feed==previousFeed_)) && !p.feed->origin &&
                   (!p.feed->repeated.empty() || streamKeys_ || p.vertexBytes)) {
                    // With both captures still unread the headset shows
                    // the scene before them. Age counts from the first.
                    const bool across=latest && olderFeed_ && previousFeed_ &&
                        !previousFeed_->ready.load(std::memory_order_acquire);
                    const auto& front=latest && !across?previousFeed_:olderFeed_;
                    const uint8_t way=across?2:1;
                    if(p.released==way) continue;
                    if(!p.vertexBytes || !p.animated || !front ||
                       !front->ready.load(std::memory_order_acquire) ||
                       front->pieces.empty()) {journal_->mark(p.game,PoseJournal::Waited);continue;}
                    const auto began=across?previousFeed_->began:p.feed->began;
                    if(GetTickCount64()-began<AnimationFrame::splitAfter && p.feed->splits(*front)) {
                        journal_->mark(p.game,PoseJournal::Waited);continue;
                    }
                    if(p.preview && p.across!=across) p.restart();
                    p.preview=true;p.across=across;
                    try {
                        if(publish(ctx,p)==DXGI_ERROR_WAS_STILL_DRAWING) {p.retried=true;continue;}
                    } catch(...) {}
                    p.released=way;
                    // A small packet is done once it was taken. The new
                    // scene may still accept one that the old one could not.
                    const auto taken=std::atomic_load(&(across?previousFeed_:p.feed)->standby);
                    if(p.compact && taken && taken->game==p.game) {
                        try {p.recycle();} catch(...) {}
                        p.clear();
                    } else p.restart();
                    continue;
                }
                // A retry can straddle scene completion. The staged copies
                // still belong to this poll, so recheck the entire packet
                // against the now authoritative table.
                if(p.preview) p.restart();
                // A nonblocking read can be busy even after the event.
                // Keep this packet intact for the next normal poll, with
                // its original expiry and sequence. Newer frames can win.
                try {
                    if(publish(ctx,p)==DXGI_ERROR_WAS_STILL_DRAWING) {p.retried=true;continue;}
                } catch(...) {}
            } else journal_->mark(p.game,PoseJournal::Late);
            p.clear();
        }
    }
public:
    void poll(ID3D11DeviceContext* ctx) noexcept {
        joints_.poll(ctx);
#ifdef GW2VR_TEST_DELAY
        const test::Producer timed;
#endif
        collect(ctx);
    }
    bool available() const noexcept {return armed_ && source_ && !entries_.empty();}
    bool active() const noexcept {return writing_!=nullptr;}
private:
    // The nearest earlier scene whose roster is known, and this binding in
    // it. With overlapping captures the previous one can still be unread.
    const AnimationFeed* known(const AnimationFeed& feed,unsigned& slot) const noexcept {
        slot=feed.toPrevious[slot];
        if(&feed==previousFeed_.get()) return olderFeed_.get();
        if(previousFeed_ && !previousFeed_->origin && olderFeed_) {
            slot=previousFeed_->toPrevious[slot];
            return olderFeed_.get();
        }
        return previousFeed_.get();
    }
    void begin(ID3D11DeviceContext* c,uint64_t opening=0,double clock=0) noexcept {
        const auto& table=opening?previous_:entries_;
        const auto& owner=opening?previousFeed_:source_;
        if(!c || !owner || table.empty() || writing_) return;
        // His pose in the new scene's own frame would travel with all of
        // it and arrive after the next two. A compact copy goes to the last
        // scene. If that is still unread the one before it is on display,
        // and this is simply one more pose of the unread one.
        const bool unread=opening && olderFeed_ && !owner->ready.load(std::memory_order_acquire);
        const auto& resident=unread?olderFeed_:owner;
        if(opening && (!resident->origin || opening<=resident->origin ||
           opening-resident->origin>AnimationFrame::liveSpan ||
           !resident->ready.load(std::memory_order_acquire) || resident->pieces.empty()))return;
        if(!ctx1_ && FAILED(c->QueryInterface(IID_PPV_ARGS(&ctx1_)))) return;
        for(size_t n=0;n<ring_.size();++n) {
            // Leave the large slots to the packets that need them.
            const size_t index=opening ? ring_.size()-1-n : n;
            auto& p=ring_[index];
            if(p.waiting)continue;
            const bool compact=opening!=0 || index>=regularSlots;
            unsigned none=0;
            const auto* before=owner->origin ? nullptr : known(*owner,none);
            if(compact && owner->pieces.empty() && (!before || before->pieces.empty())) return;
            const D3D11_QUERY_DESC query{D3D11_QUERY_EVENT,0};
            if(!p.ready && FAILED(device_->CreateQuery(&query,&p.ready))) return;
            p.clear();p.constants.reset();p.feed=owner;p.time=opening?opening:GetTickCount64();
            p.clock=clock>0 ? clock : CameraTrack::now()-double(GetTickCount64()-p.time);
            p.instant=opening ? sequence_ : 0;
            p.sequence=owner->scene;
            p.ordinal=opening ? priorOrdinal_+1 : ++ordinal_;
            p.opening=opening!=0;p.ordinary=unread;
            p.compact=compact;
            filtered_=owner->ready.load(std::memory_order_acquire);
            const auto his=[&](const AnimationFeed& feed,unsigned slot) {
                const bool known=feed.ready.load(std::memory_order_acquire);
                return compact && known ? feed.his(slot) : feed.priority[slot] || (known && feed.member[slot]);
            };
            arguments_={};
            unsigned witnesses=0;
            // Hold space until each player binding arrives. A repeated
            // mesh needs all candidates for the identity check.
            for(const auto& pair:table) {
                const auto& item=pair.second;
                if(item.ambiguous || (filtered_ && !item.wanted(*owner))) continue;
                const auto& m=item.members;
                bool protect=false;
                for(unsigned j=0;j<m.count && !protect;++j) {
                    const auto k=m.slot[j];
                    unsigned old=k;
                    protect=his(*owner,k) || (!owner->origin && known(*owner,old) && his(*before,old));
                }
                if(compact && !protect) {
                    if(witnesses>=Pending::viewRows || !item.immutable || m.count!=1 ||
                       !owner->witness[item.slot].binding) continue;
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
            for(auto& item:table) if(!item.second.ambiguous) {
                const auto n=item.second.members.count;
                p.requested+=n;p.skinned+=item.second.skin*n;p.immutable+=item.second.immutable*n;
            }
#endif
            writing_=&p;return;
        }
    }
public:
    void start(ID3D11DeviceContext* c) noexcept {
        if(!c || !available() || writing_) return;
#ifdef GW2VR_TEST_DELAY
        const test::Producer timed;
#endif
        poll(c);
        begin(c);
    }
    void observe(ID3D11DeviceContext* c,UINT count,UINT first,INT base) noexcept {
#ifdef GW2VR_TEST_DELAY
        const test::Producer timed;
#endif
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
#ifdef GW2VR_TEST_DELAY
        const test::Producer timed;
#endif
        armed_=walking && m.context && m.camera && !m.map && m.linear_depth;
        const unsigned game=armed_ && player.valid ? journal_->open(*m.camera,player,CameraTrack::now()) : 0;
        // The pose of a scene's own frame travels with the whole scene.
        if(source_ && building_) {source_->game=game;journal_->mark(game,PoseJournal::Copied|PoseJournal::Waited);}
        finishGroups();
        previous_.clear();
        poll(m.context);
        auto* p=writing_;
        writing_=nullptr;
        if(!p) return;
        if(!armed_ || !p->feed || p->copies.empty()) {p->clear();return;}
        p->camera=*m.camera;p->player=player;p->view=view;p->game=game;
        journal_->mark(game,PoseJournal::Copied);
        if(!p->early()) m.context->End(p->ready.Get());
        p->waiting=true;
    }
};
} // namespace vr
