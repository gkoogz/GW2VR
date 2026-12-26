#pragma once
#include "rig/CopyCensus.h"
#include "GeometryPages.h"
#include <d3d11_1.h>
#include <map>
#include <sstream>
#include <tuple>
#include <cstring>
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM_FASTWALK) && !defined(GW2VR_SIM_SHADOW_ONCE))
#include "CapturedBatch.h"
#include "ShadowFit.h"
#include <future>
#endif

namespace vr {
// Opt-in lab and simulator. Sample immutable streams from the large
// shadow atlas on selected frames. Each stream is paired by *exact*
// resource, offsets and dimensions, but placement still needs independent
// validation against the camera pass. No game object leaves the producer.
class ShadowBridge {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    using Key=std::tuple<uintptr_t,uintptr_t,UINT,UINT,UINT,UINT,UINT>;
    using View=std::tuple<uintptr_t,FLOAT,FLOAT,FLOAT,FLOAT>;
    static Key key(ID3D11Buffer* vb,ID3D11Buffer* ib,UINT v,UINT i,UINT stride,UINT count,UINT size) {
        return {reinterpret_cast<uintptr_t>(vb),reinterpret_cast<uintptr_t>(ib),v,i,stride,count,size};
    }
    struct Capture {
        Snapshot draw;
        GeometryPages::Slice slice;
        Ptr<ID3D11Buffer> constants;
        // Pin both immutable resources through the matching camera pass.
        Ptr<ID3D11Buffer> vertices,indices;
    };
    struct Identity {uint64_t id;UINT tiles;};
    std::map<Key,Identity> ids_;
    std::map<View,UINT> views_;
    std::vector<Ptr<ID3D11DepthStencilView>> pins_;
    std::vector<Capture> pending_;
    std::vector<GeometryPages::Slice> slices_;
    StagePool pool_{0};
    GeometryPages pages_;
    GeometryPages::Indices indices_;
    static constexpr UINT budget=160*1024*1024,extraBudget=40*1024*1024;
    // The original first 80 secondary streams per tile and the full set
    // of 36-byte streams retain their entire staging budget. Limit the
    // separate tranche by stride as well, since calls sort by program.
    static constexpr UINT extensionBudget=16*1024*1024;
    struct Extension {
        UINT count{},bytes{},duplicates{},largeB0{},skipped{};
        UINT tile[8]{},stride[8][57]{};
    } ext_{};
    // Reserve some capacity for large, shared mesh families seen in
    // an earlier trace. Index counts affect sampling priority only.
    static constexpr UINT instanceBudget=24*1024*1024;
    // One opt-in frame only. Keep 128 MiB, 2,048 commands and 12M
    // elements in reserve for the original calibration streams. Extra
    // copies of a slice may use different transforms or instance ranges.
    static constexpr UINT expandedBudget=352u*1024*1024;
    struct Expanded {
        bool enabled{};
        UINT mutableStreams{},badInput{},invalidCB{},badLayout{},pageFailure{},budgetLimit{};
        UINT extraElements{},elements{},smallTile{},largeCB{},viewport[8]{};
        struct Counts { UINT seen{},staged{}; };
        Counts stride[257]{};
        std::map<UINT,Counts> hint;
    } wide_{};
    struct Instances {
        UINT seen{},count{},bytes{},elements{},tile[8]{},hints{},hintsStaged{},limit{},bad{};
    } inst_{};
    static bool priority(UINT n) noexcept {
        return n==28446 || n==25170 || n==14268 || n==1440;
    }
    UINT extra_[8]{};
    UINT extraBytes_{},bytes_{},constants_{},eligible_{},stride36_{},rejected_{},clamped_{},queued_{};
    bool active_{},mapped_{};
    UINT view(ID3D11DepthStencilView* z,const D3D11_VIEWPORT& v) {
        const View id{reinterpret_cast<uintptr_t>(z),v.TopLeftX,v.TopLeftY,v.Width,v.Height};
        const auto found=views_.find(id);
        if(found!=views_.end()) return found->second;
        if(views_.size()>=std::size(extra_)) return 0;
        pins_.emplace_back(z);
        const auto slot=UINT(views_.size()+1);
        views_.emplace(id,slot);
        return slot;
    }
public:
    void begin(bool expanded=false) noexcept {
        active_=true;
        wide_={};
        wide_.enabled=expanded;
        ext_={};
        inst_={};
        for(auto& n:extra_) n=0;
        extraBytes_=bytes_=constants_=eligible_=stride36_=rejected_=clamped_=queued_=0;
    }
    uint64_t match(ID3D11Buffer* vb,ID3D11Buffer* ib,UINT v,UINT i,UINT stride,UINT count,UINT size) const {
        if(!active_) return 0;
        const auto found=ids_.find(key(vb,ib,v,i,stride,count,size));
        return found==ids_.end()?0:found->second.id;
    }
    template<class Lookup>
    void sample(ID3D11DeviceContext* c,UINT n,UINT first,INT base,Lookup lookup,
                UINT copies=0,UINT startInstance=0) {
        if(!active_ || !c || n<6 || n>192000 || n%3 || base<0) return;
        Ptr<ID3D11RenderTargetView> target;
        Ptr<ID3D11DepthStencilView> z;
        c->OMGetRenderTargets(1,&target,&z);
        if(target || !z) return;
        D3D11_VIEWPORT vp{};
        UINT count=1;
        c->RSGetViewports(&count,&vp);
        const bool wide=wide_.enabled;
        if(count!=1 || !((vp.Width>=1024 || (wide && vp.Width==512)) && vp.Width<=8192 && vp.Width==vp.Height &&
            vp.TopLeftX>=0 && vp.TopLeftX<16384 && vp.TopLeftY>=0 && vp.TopLeftY<16384)) return;
        D3D11_PRIMITIVE_TOPOLOGY primitive{};
        c->IAGetPrimitiveTopology(&primitive);
        if(primitive!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST) return;
        Ptr<ID3D11DepthStencilState> depth;
        c->OMGetDepthStencilState(&depth,nullptr);
        if(depth) {
            D3D11_DEPTH_STENCIL_DESC state{};
            depth->GetDesc(&state);
            if(!state.DepthEnable || state.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ALL) return;
        }
        UINT stride{},vo{},io{};
        DXGI_FORMAT format{};
        Ptr<ID3D11Buffer> vb,ib;
        c->IAGetVertexBuffers(0,1,&vb,&stride,&vo);
        c->IAGetIndexBuffer(&ib,&format,&io);
        if(!vb || !ib || !stride || stride>256 ||
           (format!=DXGI_FORMAT_R16_UINT && format!=DXGI_FORMAT_R32_UINT)) { ++wide_.badInput;return; }
        D3D11_BUFFER_DESC v{},i{};
        vb->GetDesc(&v);ib->GetDesc(&i);
        if(v.Usage!=D3D11_USAGE_IMMUTABLE || i.Usage!=D3D11_USAGE_IMMUTABLE || v.MiscFlags || i.MiscFlags) {
            ++wide_.mutableStreams;return;
        }
        const bool hint=wide && (priority(n) || n==5184 || n==1302 || n==16734 || n==2394 ||
                                 n==2055 || n==33375 || n==4206);
        if(hint) ++wide_.hint[n].seen;
        ++wide_.stride[stride].seen;
        if(copies) { ++inst_.seen; inst_.hints+=priority(n); }
        else { ++eligible_; if(stride==36) ++stride36_; }
        const UINT cascade=view(z.Get(),vp);
        if(!cascade || (!wide && pending_.size()-ext_.count-inst_.count>=1536)) {++clamped_;return;}
        wide_.viewport[cascade-1]=UINT(vp.Width);
        const bool extended=!copies && stride!=36 && extra_[cascade-1]>=80;
        const bool special=priority(n);
        if(!wide && extended && ((stride!=28 && stride!=32 && stride!=40 && stride!=44 && stride!=56) ||
            ext_.count>=(special?128u:116u) || ext_.tile[cascade-1]>=(special?64u:58u) ||
            ext_.stride[cascade-1][stride]>=(special?26u:20u))) {
            ++clamped_;++ext_.skipped;return;
        }
        const uint64_t expanded=uint64_t(n)*copies;
        const auto elements=copies?expanded:uint64_t(n);
        if(wide && (elements>1200000 || pending_.size()>=8192 || wide_.elements+elements>48000000 ||
           ((extended || copies) && (inst_.count+ext_.count>=6144 || wide_.extraElements+elements>36000000)))) {
            ++wide_.budgetLimit;++clamped_;if(copies) ++inst_.limit;return;
        }
        if(!wide && copies && (expanded>1200000 || expanded+inst_.elements>(special?3400000u:1900000u) ||
            inst_.count>=(special?144u:112u) || inst_.tile[cascade-1]>=(special?80u:56u))) {
            ++clamped_;++inst_.limit;return;
        }
        const UINT size=format==DXGI_FORMAT_R16_UINT?2:4;
        const auto startV=uint64_t(base)*stride+vo,startI=uint64_t(first)*size+io;
        if(startV>=v.ByteWidth || startI+uint64_t(n)*size>i.ByteWidth) {++wide_.badInput;++rejected_;return;}
        const auto id=key(vb.Get(),ib.Get(),UINT(startV),UINT(startI),stride,n,size);
        const UINT tile=1u<<(cascade-1);
        if(!wide && extended) {
            auto it=ids_.find(id);
            if(it!=ids_.end() && (it->second.tiles&tile)) {++clamped_;++ext_.duplicates;return;}
        }
        Ptr<ID3D11Buffer> cb;
        Ptr<ID3D11DeviceContext1> newer;
        UINT begin{},length{};
        if(SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&newer)))) newer->VSGetConstantBuffers1(0,1,&cb,&begin,&length);
        else c->VSGetConstantBuffers(0,1,&cb);
        if(!cb || begin) { ++wide_.invalidCB;++rejected_;return; }
        D3D11_BUFFER_DESC b{};
        cb->GetDesc(&b);
        if(b.MiscFlags || !b.ByteWidth || b.ByteWidth>65536 || b.ByteWidth%16 ||
           (length && uint64_t(length)*16<b.ByteWidth)) { ++wide_.invalidCB;++rejected_;return; }
        if(!wide && extended && b.ByteWidth>512) { ++clamped_;++ext_.largeB0;return; }
        const UINT ibSize=n*size;
        UINT vbSize=std::min({v.ByteWidth-UINT(startV),stride*std::max(2048u,std::min(n+512u,65536u)),2097152u});
        vbSize-=vbSize%stride;
        Capture p{};
        Ptr<ID3D11Buffer> instances;
        UINT instanceBytes=0,instanceStart=0;
        if(copies) {
            UINT step{},offset{};
            c->IAGetVertexBuffers(1,1,&instances,&step,&offset);
            if(!instances || !step || step>256) {++inst_.bad;return;}
            D3D11_BUFFER_DESC desc{};
            instances->GetDesc(&desc);
            const auto beginByte=uint64_t(offset)+uint64_t(step)*startInstance;
            const auto total=uint64_t(step)*copies;
            if(desc.MiscFlags || total>8u*1024*1024 || beginByte+total>desc.ByteWidth) {++inst_.bad;return;}
            instanceBytes=UINT(total);instanceStart=UINT(beginByte);
            p.draw.instanceStride=step;
            p.draw.instanceCount=copies;
        }
        const UINT bytes=vbSize+ibSize+b.ByteWidth+instanceBytes;
        const UINT cap=wide?expandedBudget:budget+extensionBudget+instanceBudget;
        const bool full=wide ? (bytes_+bytes>cap ||
             ((extended || copies) && ext_.bytes+inst_.bytes+bytes>cap-128u*1024*1024)) :
           (copies ? inst_.bytes+bytes>(special?instanceBudget:16u*1024*1024) :
           extended ? ext_.bytes+bytes>(special?extensionBudget:13u*1024*1024) :
           bytes_-ext_.bytes-inst_.bytes+bytes>budget || (stride!=36 && extraBytes_+bytes>extraBudget));
        if(!vbSize || full) {
            if(!vbSize) ++wide_.badInput; else ++wide_.budgetLimit;
            ++clamped_;if(copies) ++inst_.limit;return;
        }
        p.draw.stride=stride;
        p.draw.cascade=cascade;
        p.draw.extendedShadow=extended || copies;
        p.vertices=vb;
        p.indices=ib;
        Ptr<ID3D11InputLayout> il;
        Ptr<ID3D11VertexShader> vs;
        c->IAGetInputLayout(&il);
        c->VSGetShader(&vs,nullptr,nullptr);
        lookup(vs.Get(),il.Get(),p.draw);
        if((extended || copies) && (!p.draw.vs || p.draw.layout.empty() ||
           std::any_of(p.draw.layout.begin(),p.draw.layout.end(),[](const Attribute& a){return a.slot==1;})!=bool(copies))) {
            ++wide_.badLayout;++clamped_;if(copies) ++inst_.bad; else ++ext_.skipped;return;
        }
        Ptr<ID3D11Device> device;
        c->GetDevice(&device);
        if(!pool_.buffer(device.Get(),b.ByteWidth,p.constants) ||
           !pages_.stage(c,pool_,cap-constants_-b.ByteWidth,
                         {ib.Get(),UINT(startI),ibSize},size,{vb.Get(),UINT(startV),vbSize},
                         {instances.Get(),instanceStart,instanceBytes},p.slice)) {
            ++wide_.pageFailure;++rejected_; return;
        }
        c->CopyResource(p.constants.Get(),cb.Get());
        vr::copies::add(vr::copies::constants,b.ByteWidth);
        auto& identity=ids_.emplace(id,Identity{uint64_t(ids_.size())+1,0}).first->second;
        p.draw.shadowId=identity.id;
        if(!copies) identity.tiles|=tile;
        pending_.push_back(std::move(p));
        ++queued_;bytes_+=bytes;constants_+=b.ByteWidth;
        if(wide) {
            ++wide_.stride[stride].staged;
            if(hint) ++wide_.hint[n].staged;
            wide_.elements+=UINT(elements);
            if(extended || copies) wide_.extraElements+=UINT(elements);
            wide_.smallTile+=vp.Width==512;
            wide_.largeCB+=b.ByteWidth>512;
        }
        if(copies) {
            ++inst_.count;inst_.bytes+=bytes;inst_.elements+=UINT(expanded);
            ++inst_.tile[cascade-1];inst_.hintsStaged+=special;
        } else if(extended) {
            ++ext_.count;ext_.bytes+=bytes;
            ++ext_.tile[cascade-1];
            if(stride<std::size(ext_.stride[0])) ++ext_.stride[cascade-1][stride];
        } else if(stride!=36) {++extra_[cascade-1]; extraBytes_+=bytes;}
    }
    // The normal colour-frame fence includes these copies. Only the small
    // b0 buffers are consumed by the producer. Resolve geometry on its
    // existing copy worker, and surrender all views before the next cycle.
    void map(ID3D11DeviceContext* ctx,std::vector<Snapshot>& out) {
        active_=false;
        if(pending_.empty()) { clear();return; }
        try {
            out.reserve(pending_.size());slices_.reserve(pending_.size());
            for(auto& p:pending_) {
                D3D11_BUFFER_DESC d{};
                p.constants->GetDesc(&d);
                p.draw.cb.resize(d.ByteWidth);
                D3D11_MAPPED_SUBRESOURCE m{};
                if(FAILED(ctx->Map(p.constants.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m))) {
                    ++rejected_; continue;
                }
                std::memcpy(p.draw.cb.data(),m.pData,d.ByteWidth);
                ctx->Unmap(p.constants.Get(),0);
                slices_.push_back(p.slice);
                out.push_back(std::move(p.draw));
            }
            pages_.map(ctx);
            mapped_=true;
        } catch(...) {
            out.clear();
            ++rejected_;
            pages_.unmap(ctx,pool_);
            clear();
        }
    }
    void resolve(std::vector<Snapshot>& out) noexcept {
        if(!mapped_) return;
        try {
            rejected_+=pages_.resolve(out,slices_,indices_);
            indices_.finish(out);
        } catch(...) { out.clear(); ++rejected_; }
    }
    void retire(ID3D11DeviceContext* ctx) {
        if(mapped_) {
            pages_.unmap(ctx,pool_);
            mapped_=false;
            clear();
        }
    }
    void read(ID3D11DeviceContext* ctx,std::vector<Snapshot>& out) {
        map(ctx,out);
        resolve(out);
        retire(ctx);
    }
    void clear() {
        active_=false;
        pending_.clear(); ids_.clear(); pins_.clear(); views_.clear();slices_.clear();
        pages_.reset(); indices_={};pool_.clear();
    }
    std::string report(const std::vector<Snapshot>& shadows,const std::vector<Snapshot>& camera) const {
        std::ostringstream out;
        out<<"Shadow inputs | immutable "<<eligible_<<" | stride36 "<<stride36_<<" | queued "<<queued_
           <<" | ready "<<shadows.size()<<" | rejected "<<rejected_<<" | limited "<<clamped_
           <<" | bytes "<<bytes_;
        out<<"\nShadow extension | staged "<<ext_.count<<" | bytes "<<ext_.bytes<<" | same slice "<<ext_.duplicates
           <<" | large b0 "<<ext_.largeB0<<" | other limits "<<ext_.skipped;
        out<<"\nShadow instances | observed "<<inst_.seen<<" | staged "<<inst_.count<<" | bytes "<<inst_.bytes
           <<" | expanded "<<inst_.elements<<" | priority "<<inst_.hintsStaged<<"/"<<inst_.hints
           <<" | limited "<<inst_.limit<<" | invalid "<<inst_.bad;
        if(wide_.enabled) {
            out<<"\nShadow expanded | elements "<<wide_.elements<<" | 512 staged "<<wide_.smallTile
               <<" | large b0 staged "<<wide_.largeCB<<" | skipped mutable/flags "<<wide_.mutableStreams
               <<" | input "<<wide_.badInput<<" | b0 "<<wide_.invalidCB<<" | layout "<<wide_.badLayout
               <<" | budget "<<wide_.budgetLimit<<" | staging "<<wide_.pageFailure
               <<" | map/bounds loss "<<(queued_>=shadows.size()?queued_-shadows.size():0);
            out<<"\nShadow expanded staged/seen | tile widths";
            for(auto width:wide_.viewport) if(width) out<<' '<<width;
            out<<" | stride";
            for(UINT i=1;i<std::size(wide_.stride);++i) {
                const auto& s=wide_.stride[i];
                if(s.seen) out<<' '<<i<<'='<<s.staged<<'/'<<s.seen;
            }
            out<<" | hint";
            for(const auto& [n,t]:wide_.hint) out<<' '<<n<<'='<<t.staged<<'/'<<t.seen;
        }
        struct Totals {UINT n{},vs{},layout{},pairs{},hints{},cbytes{},pos{},offset{},extended{},instanced{};};
        std::map<std::pair<UINT,UINT>,Totals> groups;
        for(const auto& s:shadows) {
            auto& t=groups[{s.cascade,s.stride}];
            ++t.n;
            t.extended+=s.extendedShadow;
            t.instanced+=!s.instances.empty();
            if(wide_.enabled?wide_.hint.count(UINT(s.indices.size()))!=0:priority(UINT(s.indices.size())))
                out<<"\nShadow extra hint "<<s.indices.size()<<" | stride "<<s.stride
                <<" | tile "<<s.cascade<<" | instance count "<<(s.instances.empty()?0u:s.instanceCount)
                <<" | camera stream "<<std::any_of(camera.begin(),camera.end(),[&](const Snapshot& d){return d.shadowId==s.shadowId;});
            if(s.vs) ++t.vs;
            if(!s.layout.empty()) ++t.layout;
            for(const auto& a:s.layout) if(!a.slot && _stricmp(a.semantic.c_str(),"POSITION")==0) {
                t.pos=UINT(a.format); t.offset=a.offset;break;
            }
            t.cbytes=std::max(t.cbytes,UINT(s.cb.size()));
            if(std::any_of(camera.begin(),camera.end(),[&](const Snapshot& d){return d.shadowId==s.shadowId;})) ++t.pairs;
            if(s.indices.size()==33375 || s.indices.size()==4206) ++t.hints;
        }
        for(auto& [key,t]:groups) out<<"\nShadow group "<<key.first<<" | stride "<<key.second<<" | draws "<<t.n
            <<" | vs "<<t.vs<<" | layout "<<t.layout<<" | camera pairs "<<t.pairs<<" | hint counts "<<t.hints
            <<" | max b0 bytes "<<t.cbytes<<" | position format "<<t.pos<<" | position offset "<<t.offset
            <<" | extended "<<t.extended<<" | instanced "<<t.instanced;
        return out.str();
    }
};

#if defined(GW2VR_LAB) || (defined(GW2VR_SIM_FASTWALK) && !defined(GW2VR_SIM_SHADOW_ONCE))
// One independent solve at a time. The next available primary packet
// carries the result, retaining the source camera and capture timestamp.
// No readback ticket, retained game resource, or mapped page enters WARP.
class ShadowRenewal {
    struct Result {
        ShadowSurface mesh;
        good_render::Camera camera{};
        ULONGLONG time{};
        std::string log;
    };
    std::future<Result> pending_;
    bool discard_{},paused_{};
    WalkAvatar anchor_{};
    ULONGLONG last_{};
    static Result fit(CapturedBatch f) {
        Result result;
        result.camera=f.camera;
        result.time=f.time;
        const auto start=monotonicMs();
        // The main VB usually travelled by GPU transfer. The paired atlas
        // slice has identical immutable VA/IA sources and effective offsets.
        // Verify rebased indices before borrowing its compact CPU copy.
        std::map<uint64_t,const Snapshot*> matches;
        for(const auto& s:f.shadows) if(s.shadowId) matches.emplace(s.shadowId,&s);
        UINT paired=0;
        for(auto& d:f.draws) if(d.shadowId) {
            auto it=matches.find(d.shadowId);
            if(it==matches.end()) continue;
            const auto& s=*it->second;
            if(s.stride!=d.stride || s.indices!=d.indices) continue;
            d.vb=s.vb;
            ++paired;
        }
        const auto message=calibrateShadows(f);
        result.mesh=std::move(f.supplement);
        std::ostringstream out;
        out<<"Shadow renewal | source "<<f.sequence<<" | CPU pairs "<<paired<<" | solve ms "
           <<monotonicMs()-start<<" | age ms "<<GetTickCount64()-f.time<<'\n'<<message;
        result.log=out.str();
        return result;
    }
public:
    // Producer only. The UI can pause capture while the previous packet
    // is still being copied. Defer touching pending_ until that worker
    // has joined at the beginning of the next capture.
    void pause() noexcept {paused_=true;}
    bool paused() const noexcept {return paused_;}
    void captured(const WalkAvatar& a,ULONGLONG now) noexcept {
        if(a.valid) anchor_=a;
        last_=now;
    }
    bool due(const WalkAvatar& avatar,ULONGLONG now) const noexcept {
        if(!avatar.valid) return false;
        if(paused_) return true;
        if(now<last_ || now-last_<1000) return false;
        if(!anchor_.valid) return true;
        const auto& a=avatar.position;
        const auto& b=anchor_.position;
        const float distance=std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
        if(!std::isfinite(distance)) return false;
        return distance>=11.f || now-last_>=90000;
    }
    bool available() const noexcept { return !pending_.valid(); }
    void invalidate() noexcept {
        paused_=false;
        discard_=pending_.valid();
        anchor_={};
        last_=0;
    }
    void submit(CapturedBatch& f) {
        if(pending_.valid() || f.shadows.empty() || !f.avatar.valid || !f.time) return;
        CapturedBatch sample;
        sample.camera=f.camera;
        sample.time=f.time;
        sample.sequence=f.sequence;
        sample.expandedShadow=f.expandedShadow;
        sample.avatar=f.avatar;
        sample.shadows=std::move(f.shadows);
        sample.mesh.parts=f.mesh.parts;
        sample.draws.resize(f.draws.size());
        for(size_t i=0;i<f.draws.size();++i) {
            const auto& d=f.draws[i];
            if(!d.shadowId) continue;
            auto& pair=sample.draws[i];
            pair.vs=d.vs;
            pair.stride=d.stride;
            pair.layout=d.layout;
            pair.cb=d.cb;
            pair.indices=d.indices;
            pair.shadowId=d.shadowId;
            pair.instances=d.instances;
            pair.instanceCount=d.instanceCount;
            pair.instanceStride=d.instanceStride;
            pair.overlay=d.overlay;
            pair.extendedShadow=d.extendedShadow;
            pair.cascade=d.cascade;
        }
        discard_=false;
        pending_=std::async(std::launch::async,&ShadowRenewal::fit,std::move(sample));
    }
    void collect(CapturedBatch& frame,bool enabled=true) {
        if(!pending_.valid() || pending_.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready) return;
        auto solved=pending_.get();
        if(discard_ || !enabled) return;
        frame.supplementStatus=std::move(solved.log);
        if(solved.mesh.points.empty()) return;
        frame.supplement=std::move(solved.mesh);
        frame.supplementCamera=solved.camera;
        frame.supplementTime=solved.time;
    }
    // Only at final shutdown, after the packet worker stops. No callbacks
    // from this DLL can remain on an auxiliary thread when the DLL unloads.
    void finish() noexcept {
        if(pending_.valid()) try { (void)pending_.get(); } catch(...) {}
    }
};
#endif
}
