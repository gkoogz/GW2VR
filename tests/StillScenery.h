#pragma once
#include "HistoryBounds.h"
#include "SceneryMotion.h"
#include "ViewHistory.h"
#include "../src/LiveSwitch.h"
#include <unordered_map>

namespace vr::scenery {
// Still surfaces that just left the game's picture, kept until they come
// back, move, change or grow old. Each is stored once, with only the resources
// it needs. The capture side names the missing ones in every scene. A saved
// copy never extends its own life.
struct StillLimits {
    size_t calls=1500,shelves=96,bytes=192ull<<20;
    uint64_t indices=3000000;
};
// One shelf holds what a single scene lost, in that scene's own camera.
template<class Frame> class StillScenery {
    using Call=typename decltype(Frame::draws)::value_type;
    using Id=MotionPermits::Id;
    static constexpr unsigned slots=4096,unmeasuredMs=1600;
    struct Shelf : Frame {bool compact{};};
    std::vector<Shelf> shelves_; // oldest first
    std::shared_ptr<HistorySurvey> survey_;
    unsigned nextSlot_{};
    size_t calls_{},bytes_{};
    uint64_t indices_{};
    struct Held {unsigned uses{};size_t bytes{};};
    std::unordered_map<const void*,Held> held_;
    // Missing although their place is in plain view. Destroyed, or hidden
    // for a reason we cannot see. No older copy may stand in for them.
    std::vector<Id> gone_; // sorted
    unsigned late_{};
    good_render::Camera source_{};
    EyePlanes view_;
    const void* viewOf_{};
    ClipSource viewLens_{};

    static size_t size(ID3D11View* view) noexcept {
        Microsoft::WRL::ComPtr<ID3D11Resource> resource;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> image;
        view->GetResource(&resource);
        if(FAILED(resource.As(&image))) return 1u<<20;
        D3D11_TEXTURE2D_DESC d{};
        image->GetDesc(&d);
        size_t bits=32;
        if(d.Format>=DXGI_FORMAT_BC1_TYPELESS && d.Format<=DXGI_FORMAT_BC7_UNORM_SRGB)
            bits=d.Format<=DXGI_FORMAT_BC1_UNORM_SRGB || (d.Format>=DXGI_FORMAT_BC4_TYPELESS && d.Format<=DXGI_FORMAT_BC4_SNORM) ? 4:8;
        else if(d.Format<=DXGI_FORMAT_R32G32_SINT) bits=d.Format<=DXGI_FORMAT_R32G32B32_SINT?128:64;
        const size_t base=size_t(d.Width)*d.Height*bits/8*d.ArraySize;
        return d.MipLevels==1?base:base+base/3;
    }
    static size_t size(ID3D11Buffer* buffer) noexcept {
        D3D11_BUFFER_DESC d{};
        buffer->GetDesc(&d);
        return d.ByteWidth;
    }
    // Shared pages count once, at their full size. One small mesh keeps all
    // of its page alive.
    template<class Visit> static void resources(const Call& d,Visit visit) {
        for(auto* b:{d.vb.Get(),d.ib.Get(),d.cb.Get(),d.constants[0].Get(),d.constants[1].Get(),
                     d.constants[2].Get(),d.constants[3].Get()}) if(b) visit(b);
        for(const auto& t:d.textures) if(t) visit(static_cast<ID3D11View*>(t.Get()));
    }
    void hold(const Call& d) {
        resources(d,[&](auto* r){
            auto& h=held_[r];
            if(!h.uses++) bytes_+=h.bytes=size(r);
        });
        ++calls_;indices_+=d.count;
    }
    void drop(const Call& d) {
        resources(d,[&](auto* r){
            const auto it=held_.find(r);
            if(it==held_.end() || --it->second.uses) return;
            bytes_-=it->second.bytes;
            held_.erase(it);
        });
        --calls_;indices_-=d.count;
    }
    void dropShelf(size_t i) {
        for(const auto& d:shelves_[i].draws) drop(d);
        shelves_.erase(shelves_.begin()+ptrdiff_t(i));
    }
    // Room in the size table for a new shelf. Surfaces keep their place for
    // life, so an answer that arrives later still finds the right one.
    void makeRoom(size_t n) {
        if(!survey_ || nextSlot_+n>slots) {
            // An answer still on its way belongs to the old table and is
            // measured again.
            auto fresh=std::make_shared<HistorySurvey>(slots);
            nextSlot_=0;
            for(auto& shelf:shelves_) for(auto& d:shelf.draws) {
                auto& item=fresh->items[nextSlot_];
                item.extent=survey_->items[d.slot].extent;
                item.issued=item.extent.valid();
                d.slot=nextSlot_++;
            }
            survey_=std::move(fresh);
        }
        survey_->depleted=false;
    }
    // The game draws what its camera can see. A surface whose middle lies
    // well inside that picture and still is not drawn has not just been left
    // outside: it was destroyed, faded out or hidden by the game. With
    // hiddenScenery the depth of the scene tells these apart, see mayHide.
    static bool exposed(const EyePlanes& view,const ClipBox& box) noexcept {
        if(!view.ready || !box.valid()) return false;
        const float at[]{.5f*(box.low[0]+box.high[0]),.5f*(box.low[1]+box.high[1]),1,.5f*(box.low[3]+box.high[3])};
        for(const auto& p:view.plane) {
            float margin=-.0001f;
            for(unsigned i=0;i<4;++i) margin+=p[i]*at[i]-view.guard[i]*std::abs(at[i]);
            if(margin<=0) return false;
        }
        return true;
    }
    // Asked once for a scene, so that no surface is judged by both rules.
    bool mayHide_{};
    bool retired(Id id) const noexcept {return std::binary_search(gone_.begin(),gone_.end(),id);}
    bool retire(Id id) {
        const auto at=std::lower_bound(gone_.begin(),gone_.end(),id);
        if(at!=gone_.end() && *at==id) return false;
        gone_.insert(at,id);
        return true;
    }
    bool exposed(const Frame& kept,const Call& d) noexcept {
        const auto& box=survey_->items[d.slot].extent;
        if(!box.valid()) return false;
        if(!view_.ready || viewOf_!=&kept || std::memcmp(&viewLens_,&d.source,sizeof viewLens_)) {
            view_.set(d.source,sourceEye(source_,d.source),kept.transform);
            viewOf_=&kept;viewLens_=d.source;
        }
        return exposed(view_,box);
    }
    static Eye sourceEye(const good_render::Camera& c,const ClipSource& projection) noexcept {
        const auto optics=Lens::perspective(c.fov,c.aspect);
        const auto& l=optics.valid()?optics:projection.lens;
        Eye e;
        e.left=-.97f*l.tanX;e.right=.97f*l.tanX;e.down=-.97f*l.tanY;e.up=.97f*l.tanY;
        return e;
    }
public:
    struct Report {unsigned added{},evicted{},gone{};};
    Report report{};
    bool empty() const noexcept {return shelves_.empty();}
    // Surfaces inside the picture are kept and compared with its depth.
    bool mayHide() const noexcept {return mayHide_;}
    size_t calls() const noexcept {return calls_;}
    size_t bytes() const noexcept {return bytes_;}
    size_t resourcesHeld() const noexcept {return held_.size();}
    uint64_t indices() const noexcept {return indices_;}
    const std::vector<Shelf>& shelves() const noexcept {return shelves_;}
    // Before both eyes. A size that arrived since the scene did can already
    // show that a surface was destroyed.
    void beginPair(uint64_t now) {
        for(auto& kept:shelves_) for(auto& d:kept.draws)
            if(!d.hidden && exposed(kept,d)) {
                if(mayHide_) d.inPicture=true;
                else {d.hidden=true;late_+=retire(d.stationary);}
            }
        if(now) for(auto& kept:shelves_) {
            kept.visible=now>=kept.time && now-kept.time<=MotionPermits::duration;
            // Without a measured size nothing can tell whether either eye
            // sees it. Allow that only for a moment.
            kept.locatedExpired=now<kept.time || now-kept.time>unmeasuredMs;
        }
    }
    // Bring the store to a new scene.
    template<class Blocks,class Lighting,class Locate>
    void roll(StillScenery&& old,const std::vector<Call>& draws,const Blocks& blocks,const Lighting& light,
              bool packed,const good_render::Camera& previous,uint64_t previousMs,const WalkAvatar& previousAvatar,
              const good_render::Camera& current,uint64_t currentMs,const WalkAvatar& avatar,
              MotionPermits& permits,const StillLimits& limit,Locate locate) {
        *this=std::move(old);
        old=StillScenery{};
        report={};
        source_=current;
        view_={};
        report.gone=late_;late_=0;
        mayHide_=switches::hiddenScenery.on();
        gone_.erase(std::remove_if(gone_.begin(),gone_.end(),[&](Id id){return !permits.find(id);}),gone_.end());
        for(const auto& e:permits.absent)
            if(e.exposed && !mayHide_) report.gone+=retire(e.id);
        for(size_t i=0;i<shelves_.size();) {
            auto& kept=shelves_[i];
            view_={};
            if(!relativeCamera(kept.camera,current,kept.transform) ||
               !ViewHistory::valid(kept.transform,kept.time,currentMs,kept.avatar,avatar)) {dropShelf(i);continue;}
            kept.draws.erase(std::remove_if(kept.draws.begin(),kept.draws.end(),[&](const Call& d) {
                bool stay=permits.find(d.stationary)!=nullptr && !retired(d.stationary) &&
                          (survey_->items[d.slot].extent.valid() || currentMs-kept.time<=unmeasuredMs);
                if(stay && !mayHide_ && exposed(kept,d)) {report.gone+=retire(d.stationary);stay=false;}
                if(!stay) drop(d);
                return !stay;
            }),kept.draws.end());
            if(kept.draws.empty()) shelves_.erase(shelves_.begin()+ptrdiff_t(i));
            else ++i;
        }
        harvest(draws,blocks,light,packed,previous,previousMs,previousAvatar,current,permits,limit,locate);
        while(!shelves_.empty() && (calls_>limit.calls || indices_>limit.indices || bytes_>limit.bytes || shelves_.size()>limit.shelves)) {
            report.evicted+=unsigned(shelves_.front().draws.size());
            dropShelf(0);
        }
        for(auto id:gone_) permits.claim(id);
        for(auto& kept:shelves_) {
            kept.survey=survey_;
            kept.visible=true;
            kept.locatedExpired=currentMs-kept.time>unmeasuredMs;
            view_={};
            for(auto& d:kept.draws) {
                const auto* missing=permits.find(d.stationary);
                d.hidden=!permits.claim(d.stationary);
                d.inPicture=mayHide_ && ((missing && missing->exposed) || exposed(kept,d));
            }
        }
        // The other old views are not compared with the depth.
        if(mayHide_) for(const auto& e:permits.absent) if(e.exposed) permits.claim(e.id);
        view_={};
    }
private:
    template<class Blocks,class Lighting,class Locate>
    void harvest(const std::vector<Call>& draws,const Blocks& blocks,const Lighting& light,bool packed,
                 const good_render::Camera& previous,uint64_t previousMs,const WalkAvatar& previousAvatar,
                 const good_render::Camera& current,MotionPermits& permits,const StillLimits& limit,Locate locate) {
        Shelf kept;
        if(permits.absent.empty() || !relativeCamera(previous,current,kept.transform)) return;
        std::vector<Id> known;
        known.reserve(calls_);
        for(const auto& s:shelves_) for(const auto& d:s.draws) known.push_back(d.stationary);
        std::sort(known.begin(),known.end());
        uint64_t indices=0;
        for(const auto& d:draws) {
            if(!d.stationary || !d.retainable || d.perInstance || d.surface || d.refractive ||
               !permits.find(d.stationary) || retired(d.stationary) ||
               std::binary_search(known.begin(),known.end(),d.stationary)) continue;
            if(kept.draws.size()>=limit.calls || indices+d.count>limit.indices) break;
            indices+=d.count;
            auto& copy=kept.draws.emplace_back(d);
#ifdef GW2VR_TEST_INDEX_PAGES
            // A small shelf must not pin or pay for a whole index page.
            // Restore the original per-mesh buffer before counting owners.
            if(copy.stillIndex) {
                copy.ib=std::move(copy.stillIndex);
                copy.firstIndex=0;
                copy.indexPage.reset();
            }
#endif
            // The renderer replaces the light of an old picture. Keeping it
            // would tie up a full-screen texture for every shelf.
            if(copy.lightW) copy.textures[14].Reset();
            if(copy.auxLightW) copy.textures[13].Reset();
        }
        if(kept.draws.empty()) return;
        // A lease keeps its texture out of the pool. A plain reference would
        // let the pool overwrite it with another picture.
        std::unordered_map<const void*,size_t> tile;
        for(size_t i=0;i<blocks.size();++i) if(blocks[i]) tile.emplace(blocks[i]->view.Get(),i);
        std::vector<bool> taken(blocks.size());
        for(const auto& d:kept.draws) for(const auto& t:d.textures) if(t) {
            if(const auto it=tile.find(t.Get());it!=tile.end()) {
                if(!taken[it->second]) kept.blocks.push_back(blocks[it->second]);
                taken[it->second]=true;
            }
            if(light.source && light.source->srv==t) kept.lighting.source=light.source;
            if(light.atlas && light.atlas->srv==t) kept.lighting.atlas=light.atlas;
            if(light.comparison && light.comparison->srv==t) kept.lighting.comparison=light.comparison;
        }
        kept.slotted=true;
        kept.packed=packed;
        kept.camera=previous;kept.avatar=previousAvatar;kept.time=previousMs;
        locate(kept);
        makeRoom(kept.draws.size());
        for(auto& d:kept.draws) {hold(d);d.slot=nextSlot_++;}
        report.added=unsigned(kept.draws.size());
        shelves_.push_back(std::move(kept));
        // Oldest first makes room for what was just seen.
        while(shelves_.size()>1 && (calls_>limit.calls || indices_>limit.indices || bytes_>limit.bytes)) {
            report.evicted+=unsigned(shelves_.front().draws.size());
            dropShelf(0);
        }
    }
public:
    // One list over all shelves for the size measurement. Free places stay
    // empty, so a late answer can never reach a different surface.
    struct Probe {
        struct List {
            std::vector<const Call*> at;
            size_t size() const noexcept {return at.size();}
            const Call& operator[](size_t i) const noexcept {static const Call none{};return at[i]?*at[i]:none;}
        } draws;
        std::shared_ptr<HistorySurvey> survey;
        bool packed{};
    };
    bool waiting() const noexcept {return survey_ && !shelves_.empty() && !survey_->depleted;}
    Probe probe() const {
        Probe p;
        p.survey=survey_;
        p.draws.at.resize(nextSlot_);
        for(const auto& kept:shelves_) {
            p.packed|=kept.packed;
            for(const auto& d:kept.draws) p.draws.at[d.slot]=&d;
        }
        return p;
    }
    // A few vertices would otherwise keep the whole page of their scene
    // alive. Copy them out of at most one shelf per pair, on the XR thread.
    void compact(ID3D11Device* device,ID3D11DeviceContext* ctx) {
        for(auto shelf=shelves_.rbegin();shelf!=shelves_.rend();++shelf) if(!shelf->compact) {
            shelf->compact=true;
            struct Page {UINT used{};Microsoft::WRL::ComPtr<ID3D11Buffer> source,copy;};
            std::unordered_map<ID3D11Buffer*,Page> pages;
            const auto span=[](const Call& d){return (d.vertices*d.stride+15u)&~15u;};
            for(const auto& d:shelf->draws) {
                auto& page=pages[d.vb.Get()];
                page.source=d.vb;
                page.used+=span(d);
            }
            for(auto& [buffer,page]:pages) {
                if(2*size_t(page.used)+65536>size(buffer)) continue;
                D3D11_BUFFER_DESC d{};
                d.ByteWidth=page.used;d.BindFlags=D3D11_BIND_VERTEX_BUFFER;
                if(FAILED(device->CreateBuffer(&d,nullptr,&page.copy))) page.copy.Reset();
                page.used=0;
            }
            for(auto& call:shelf->draws) {
                auto& page=pages[call.vb.Get()];
                if(!page.copy) continue;
                const D3D11_BOX range{call.vbOffset,0,0,call.vbOffset+call.vertices*call.stride,1,1};
                ctx->CopySubresourceRegion(page.copy.Get(),0,page.used,0,0,page.source.Get(),0,&range);
                drop(call);
                call.vb=page.copy;
                call.vbOffset=page.used;
                page.used+=span(call);
                call.changes.streams=true;
                hold(call);
            }
            return;
        }
    }
    // Filtering breaks the chain of binding differences between draws.
    template<class Compare> void relink(Compare compare) {
        for(auto& kept:shelves_) for(size_t i=0;i<kept.draws.size();++i)
            kept.draws[i].changes=i?compare(kept.draws[i-1],kept.draws[i]):decltype(Call::changes){};
    }
};
}
