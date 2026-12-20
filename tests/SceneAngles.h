#pragma once
#include "PanoramaStereo.h"
#include "AngleSweep.h"
#include "LitStereo.h"
#include "ViewHistory.h"
#include "OrbitCapture.h"
#include <utility>

namespace vr {
// Only the XR thread owns this list. Inputs must be independent snapshots
// from MatchedFrame::read or ViewReserve, never mutable reader surfaces.
class SceneAngles {
    struct Entry { Sample frame; uint64_t time{}; WalkAvatar avatar{}; };
    std::array<Entry,4> saved_{};
    unsigned manualCount_{};
    bool manual_{};
    FrameInfo previous_{};
    WalkAvatar previousAvatar_{};
    uint64_t previousTime_{};
    unsigned movementCount_{};
    bool tracked_{},movementEnabled_{};
    PanoramaStereo multi_;
    // One rear observation taken during an explicit camera sweep. Keep
    // its actual camera for projection and the returned front for travel.
    Entry rear_{};
    good_render::Camera seedOrigin_{};
    PanoramaStereo rearLight_;
    bool disabled_{};
    static bool within(const CameraDelta& d,float maxDistance) {
        const auto& t=d.translation;
        return std::hypot(t[0],t[1],t[2])<=maxDistance;
    }
    bool ready(ID3D11Device* device) noexcept {
        if(disabled_) return false;
        try {multi_.init(device);return true;}
        catch(...) {disabled_=true;multi_.reset();return false;}
    }
public:
    unsigned count() const {
        // The two passes share their primary.
        return rearLight_.count() ? std::max(1u,multi_.count())+1 : multi_.count();
    }
    unsigned movementCount() const {return movementCount_;}
    void clear() {
        saved_={};manualCount_=0;manual_=false;multi_.reset();
        rear_={};seedOrigin_={};rearLight_={};
        previous_={};previousAvatar_={};previousTime_=0;movementCount_=0;tracked_=false;
    }
    void start(ID3D11Device* device,const Sample& primary) {
        clear();
        manual_=true;
        previous_=primary.info;
        if(primary.world && primary.depth && ready(device)) multi_.add(primary);
    }
    bool append(ID3D11Device* device,const Sample& frame,const CameraDelta& toAnchor) {
        // Frozen third-person orbit can span twice the zoom distance.
        // Automatic history below keeps the stricter 25 m displacement cap.
        if(!frame.world || !frame.depth || !within(toAnchor,42.f) || manualCount_>=saved_.size()) return false;
        if(!manual_) {clear();manual_=true;}
        if(!ready(device) || !multi_.add(frame,toAnchor)) return false;
        // Retain only original off-axis pairs, never the HUD or primary.
        auto& copy=saved_[manualCount_++].frame;
        copy.info=frame.info;
        copy.world=frame.world;
        copy.depth=frame.depth;
        return true;
    }
    bool rebase(ID3D11Device* device,const Sample& newPrimary) {
        if(!manual_ || disabled_ || !device || !newPrimary.world || !newPrimary.depth) return false;
        ComPtr<ID3D11Device> owner;
        newPrimary.world->GetDevice(&owner);
        if(owner.Get()!=device) return false;
        CameraDelta delta;
        const auto& anchor=newPrimary.info.camera;
        if(!relativeCamera(anchor,anchor,delta)) return false;
        // Share the compiled shaders and device objects. Rebuild just the
        // SRV list so a failed refresh cannot publish half a panorama.
        auto next=multi_;
        next.reset();
        if(!next.add(newPrimary)) return false;
        for(unsigned i=0;i<manualCount_;++i) {
            const auto& original=saved_[i].frame;
            if(!relativeCamera(original.info.camera,anchor,delta) || !within(delta,42.f) ||
               !next.add(original,delta)) return false;
        }
        multi_=std::move(next);
        return true;
    }
    // Explicit one-way handoff. Update the current frame even if no
    // eligible rear observation can be retained. Ordinary update() still
    // clears all manual observations on a mode switch.
    bool seedWalk(ID3D11Device* device,const Sample& frame,uint64_t now,const WalkAvatar& avatar={}) {
        Entry pick{};
        const auto& current=frame.info;
        if(manual_ && nearStart(previous_.camera,current.camera)) {
            float best=-.45f;
            for(unsigned i=0;i<manualCount_;++i) {
                const auto& v=saved_[i].frame;
                const auto& src=v.info;
                CameraDelta d;
                if(!src.capturedMs || now<src.capturedMs || now-src.capturedMs>120000 ||
                   src.generation!=current.generation || src.width!=current.width || src.height!=current.height ||
                   !relativeCamera(src.camera,current.camera,d) || !within(d,42.f) || d.rotation[8]>best)
                    continue;
                best=d.rotation[8];
                pick={v,now,avatar};
            }
        }
        clear();
        if(pick.frame.world) {
            rear_=std::move(pick);
            seedOrigin_=current.camera;
            // Share compiled programs, constants and states. Only the
            // view list is different. Draws run serially on the XR thread.
            rearLight_=multi_;
        }
        update(device,frame,now,true,avatar);
        return rearLight_.count()!=0;
    }
    // Compare to the last input to catch jumps, and to the last stored
    // positions to accumulate small steps. Refreshing the latter on every
    // frame would erase all translation when the camera faces forward.
    void update(ID3D11Device* device,const Sample& frame,uint64_t now,bool movement=true,
                const WalkAvatar& avatar={}) {
        if(manual_) clear();
        multi_.reset();
        movementCount_=0;
        if(!device || !frame.world || !frame.depth) {clear();return;}
        const auto& current=frame.info;
        const uint64_t pixels=uint64_t(current.width)*current.height;
        CameraDelta change;
        if(!pixels || pixels>16000000 || !current.lens.valid() || !std::isfinite(current.lens.tanX) ||
           !std::isfinite(current.lens.tanY) || !(current.zFar>.08f && std::isfinite(current.zFar)) ||
           !relativeCamera(current.camera,current.camera,change)) {clear();return;}
        if(tracked_ && (movementEnabled_!=movement || previous_.generation!=current.generation ||
           previous_.width!=current.width || previous_.height!=current.height ||
           !relativeCamera(previous_.camera,current.camera,change) ||
           !ViewHistory::step(change,previousTime_,now,previousAvatar_,avatar))) clear();
        previous_=current;
        previousAvatar_=avatar;
        previousTime_=now;
        tracked_=true;
        movementEnabled_=movement;
        if(rear_.frame.world) {
            CameraDelta travel{},toCurrent{};
            rearLight_.reset();
            if(!movement || !relativeCamera(seedOrigin_,current.camera,travel) ||
               !ViewHistory::valid(travel,rear_.time,now,rear_.avatar,avatar) ||
               !relativeCamera(rear_.frame.info.camera,current.camera,toCurrent) ||
               !rearLight_.add(frame) || !rearLight_.add(rear_.frame,toCurrent)) {
                rear_={};seedOrigin_={};rearLight_={};
            }
        }
        auto remember=[&](Entry& entry) {
            // Only independent world/depth SRVs, no HUD or new GPU copies.
            entry.frame.info=current;
            entry.frame.world=frame.world;
            entry.frame.depth=frame.depth;
            entry.time=now;
            entry.avatar=avatar;
        };
        // Charge the old rear view against the same four slots and 32 MP.
        const auto limit=int(std::min<uint64_t>(4,32000000/pixels-1))-int(bool(rear_.frame.world));
        for(int i=limit;i<4;++i) saved_[i]={};
        if(!limit) return;
        int slot=-1;
        bool distinct=true;
        uint64_t youngest=UINT64_MAX;
        for(int i=0;i<limit;++i) {
            auto& v=saved_[i];
            if(!v.frame.world) {slot=i;continue;}
            CameraDelta d;
            auto& old=v.frame.info;
            if(!relativeCamera(old.camera,current.camera,d) || !ViewHistory::valid(d,v.time,now,v.avatar,avatar)) {
                v={};slot=i;continue;
            }
            const bool rotated=ViewHistory::turned(d);
            if(!(movement ? ViewHistory::distinct(d) : rotated)) {
                distinct=false;
                if(d.rotation[8]>.99999f && (!movement || ViewHistory::distance(d)<.002f)) {
                    remember(v);
                    continue;
                }
            }
            if(!(movement ? ViewHistory::visible(d) : rotated)) continue;
            if(!multi_.count()) {
                if(!ready(device) || !multi_.add(frame)) return;
            }
            if(multi_.add(v.frame,d)) {
                if(!rotated) {
                    ++movementCount_;
                    multi_.movementView(multi_.count()-1);
                }
                if(movement && now-v.time<=2000 && now-v.time<youngest && within(d,12.f)) {
                    youngest=now-v.time;
                    multi_.skyBackup(multi_.count()-1);
                }
            }
        }
        if(!distinct) return;
        if(slot<0) slot=int(std::min_element(saved_.begin(),saved_.begin()+limit,
                     [](const Entry& a,const Entry& b){return a.time<b.time;})-saved_.begin());
        remember(saved_[slot]);
    }
    bool sky(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* target,UINT w,UINT h,
             const Eye& eye,ID3D11ShaderResourceView* depth) {
        return multi_.draw(ctx,target,w,h,eye,depth,true,true,true,true);
    }
    bool draw(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* target,UINT w,UINT h,
              const Eye& eye,ID3D11ShaderResourceView* depth,bool fill,bool soften,bool keepPrimary=false) {
        // Older, manually captured actors must not fill holes. Shade only
        // matching native depth before the ordinary walking composite.
        const bool seeded=rearLight_.count() && rearLight_.draw(ctx,target,w,h,eye,depth,false,soften,keepPrimary);
        if(multi_.count()) return multi_.draw(ctx,target,w,h,eye,depth,fill,soften,keepPrimary);
        return seeded;
    }
};
}
