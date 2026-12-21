#pragma once
#include "PoseContinuity.h"
#include <d3d11_1.h>
#include <wrl/client.h>

namespace vr {
// A whole pose sample is latched on the private graphics thread before
// either eye. One DISCARD upload holds all matching vertex uniforms.
// Never mutate the base scene, its lighting reference, or saved views.
class AnimationPair {
    Microsoft::WRL::ComPtr<ID3D11Buffer> buffer_;
    unsigned capacity_{},ordinal_{};
    std::shared_ptr<AnimationFeed> feed_;
    std::shared_ptr<const AnimationFrame> frame_,carried_;
    CameraDelta delta_{};
    std::shared_ptr<const PoseContinuity> kept_,incoming_;
    bool enabled_{};
    scenery::TravelEvidence travel_{};
public:
    void scene(std::shared_ptr<AnimationFeed> feed) noexcept {
        feed_=std::move(feed);frame_.reset();carried_.reset();
        kept_.reset();incoming_.reset();enabled_=false;ordinal_=0;
    }
    // On the presentation thread only. The outgoing view may already
    // have shown an update from the incoming scene. Carry only that
    // scene's own sample, never a mesh or pose from the preceding world.
    void inherit(const AnimationPair& old) noexcept {
        if(feed_ && old.enabled_ && old.frame_ && old.frame_->scene==feed_->scene &&
           old.feed_ && old.feed_==feed_->prior.lock()) {
            carried_=old.frame_;
            incoming_=old.kept_;
        }
    }
    const scenery::TravelEvidence& travel() const noexcept {return travel_;}
    bool active() const noexcept {return enabled_;}
    unsigned ordinal() const noexcept {return enabled_?ordinal_:0;}
    unsigned sceneId() const noexcept {return enabled_?frame_->scene:0;}
    uint64_t captured() const noexcept {return enabled_?frame_->time:0;}
    PoseContinuity::Binding lookup(unsigned slot,UINT size) const noexcept {
        if(!enabled_) return {};
        return PoseContinuity::lookup(*frame_,delta_,kept_.get(),feed_->scene,slot,size);
    }
    void bind(ID3D11DeviceContext1* ctx,const AnimationFrame::Slice& slice) const noexcept {
        const UINT offset=slice.first/16;
        const UINT size=AnimationFrame::rounded(slice.bytes)/16;
        ctx->VSSetConstantBuffers1(0,1,buffer_.GetAddressOf(),&offset,&size);
    }
    void select(ID3D11DeviceContext* ctx,const good_render::Camera& base,const WalkAvatar& player,
                uint64_t start,uint64_t now) noexcept {
        travel_={};
        if(!now || !feed_ || !ctx || !player.valid || !start || now<start) {
            carried_.reset();kept_.reset();incoming_.reset();enabled_=false;return;
        }
        // Expiry closes admission. An already latched pose lasts exactly
        // as long as its scene. Returning to the base pose would rewind it.
        auto candidate=std::atomic_load(&feed_->latest);
        CameraDelta delta;
        bool inherited=false;
        if(!candidate || (frame_ && !candidate->newerThan(*frame_)) ||
           (candidate->scene!=feed_->scene && candidate->scene!=feed_->scene+1) ||
           (carried_ && !candidate->newerThan(*carried_)) ||
           !candidate->relative(base,player,start,now,delta)) {
            candidate=carried_;
            inherited=true;
            if(!candidate || !candidate->relative(base,player,start,now,delta,true)) return;
        }
        std::shared_ptr<const PoseContinuity> kept;
        try {
            if(enabled_) {
                kept=PoseContinuity::prepare(*feed_,*candidate,*frame_,delta_,kept_.get());
            } else if(carried_ && (!inherited || incoming_)) {
                CameraDelta shown;
                if(carried_->relative(base,player,start,now,shown,true)) {
                    PoseContinuity::Handoff handoff{base,player,start,now};
                    kept=PoseContinuity::prepare(*feed_,*candidate,*carried_,shown,incoming_.get(),&handoff);
                }
            }
        } catch(const std::bad_alloc&) {
            // Preserve the last good pair under allocation pressure.
            return;
        }
        const UINT bytes=UINT(candidate->data.size())+(kept?kept->bytes():0);
        Microsoft::WRL::ComPtr<ID3D11Buffer> larger;
        const UINT required=(bytes+65535u)&~65535u;
        if(capacity_<bytes) {
            Microsoft::WRL::ComPtr<ID3D11Device> device;
            ctx->GetDevice(&device);
            D3D11_BUFFER_DESC d{};
            d.Usage=D3D11_USAGE_DYNAMIC;
            d.ByteWidth=required;
            d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
            if(!device || FAILED(device->CreateBuffer(&d,nullptr,&larger))) return;
        }
        auto* target=larger?larger.Get():buffer_.Get();
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if(FAILED(ctx->Map(target,0,D3D11_MAP_WRITE_DISCARD,0,&mapped))) return;
        std::memcpy(mapped.pData,candidate->data.data(),candidate->data.size());
        if(kept) kept->append(mapped.pData);
        ctx->Unmap(target,0);
        // Commit offsets, storage and cameras only after a successful upload.
        if(larger) {capacity_=required;buffer_=std::move(larger);}
        carried_.reset();incoming_.reset();
        kept_=std::move(kept);
        delta_=delta;
        // Count an adopted pose once, even when several headset
        // frames (or a scene handoff) reuse its constants.
        if(!inherited) {
            travel_=candidate->travel;
            travel_.continued=kept_ ? kept_->count() : 0;
            travel_.freshOnOlderScene=now-start>AnimationFrame::lifetime;
        }
        frame_=candidate;
        ordinal_=candidate->ordinal;
        enabled_=true;
    }
};
} // namespace vr
