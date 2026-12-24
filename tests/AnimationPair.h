#pragma once
#include "PoseBlend.h"
#include <chrono>
#include <d3d11_1.h>
#include <utility>
#include <wrl/client.h>

namespace vr {
// A whole pose sample is latched on the private graphics thread before
// either eye. One DISCARD upload per pair holds all matching vertex
// uniforms, already moved between two poses if there are two.
// Never mutate the base scene, its lighting reference, or saved views.
class AnimationPair {
    Microsoft::WRL::ComPtr<ID3D11Buffer> buffer_;
    // WRITE_DISCARD invalidates the old contents. Alternate vertex
    // buffers so a failed constant upload leaves both old bindings valid.
    struct Stream {Microsoft::WRL::ComPtr<ID3D11Buffer> gpu;UINT capacity{};};
    std::array<Stream,2> streams_{};
    unsigned liveStream_{},streamBytes_{};
    unsigned capacity_{},ordinal_{};
    bool pending_{},mixed_{}; // latched but not written, holds a pose in between
    float ms_{};
    std::shared_ptr<AnimationFeed> feed_;
    std::shared_ptr<const AnimationFrame> frame_,carried_;
    CameraDelta delta_{};
    std::shared_ptr<const PoseContinuity> kept_,incoming_;
    bool enabled_{};
    uint64_t checked_{},observed_{};
    scenery::TravelEvidence travel_{};
    // Follows the display from one complete scene to the next.
    std::shared_ptr<PoseBlend> blend_;
    // Pieces of the player that show an older sample.
    struct Held {CameraDelta camera;scenery::Point feet,raw;enum : uint8_t {None,Carried,Lost} state{};};
    std::vector<Held> held_;
    // Everything of his that shows the complete scene itself.
    WalkAvatar origin_{};
    CameraDelta ride_{};
    scenery::Point target_{};
    scenery::Rigid view_{};
    bool rides_{},placed_{},refused_{};
    // The moment the last pair showed, to measure how evenly he moves.
    scenery::ShownEvidence shown_{};
    double content_{},pairClock_{};
    void measure(double clock,bool smooth) noexcept {
        shown_={};
        if(!(clock>0) || !feed_) return;
        const bool own=enabled_ && (feed_->pieces.empty() || feed_->joined(*frame_));
        const double newest=own ? frame_->clock : feed_->clock;
        if(feed_->journal) feed_->journal->shown(own?frame_->game:feed_->game,clock-newest);
        if(!(newest>0)) return;
        const double content=enabled_ && blend_ && blend_->active() ? blend_->content() : newest;
        shown_.note(clock-content,clock-newest,smooth);
        if(pairClock_>0 && clock>pairClock_ && clock-pairClock_<250) shown_.step(content-content_,clock-pairClock_);
        content_=content;pairClock_=clock;
    }
public:
    void scene(std::shared_ptr<AnimationFeed> feed) noexcept {
        feed_=std::move(feed);frame_.reset();carried_.reset();
        kept_.reset();incoming_.reset();enabled_=pending_=false;ordinal_=0;checked_=observed_=0;
        blend_.reset();held_.clear();origin_={};rides_=placed_=refused_=false;
        shown_={};content_=pairClock_=0;
    }
    // On the presentation thread only. The outgoing view may already
    // have shown an update from the incoming scene. Carry only that
    // scene's own sample, never a mesh or pose from the preceding world.
    void inherit(const AnimationPair& old) noexcept {
        content_=old.content_;pairClock_=old.pairClock_;
        if(feed_ && feed_->journal) feed_->journal->adopted(feed_->game);
        if(!feed_ || !old.feed_ || old.feed_->scene+1!=feed_->scene ||
           old.feed_!=feed_->prior.lock())return;
        // A new scene must not erase the previous display check. Its
        // first complete pose can have finished readback during that pair,
        // even if no animation was eligible on the outgoing scene.
        checked_=old.checked_;
        blend_=old.blend_;
        if(blend_) blend_->rebase(*feed_);
        observed_=old.observed_;
        if(old.enabled_ && old.frame_ && old.frame_->scene==feed_->scene && feed_->confirmed(*old.frame_)) {
            carried_=old.frame_;
            incoming_=old.kept_;
        }
    }
    const scenery::TravelEvidence& travel() const noexcept {return travel_;}
    bool active() const noexcept {return enabled_;}
    bool selected(unsigned slot) const noexcept {
        return feed_ && slot && slot<=AnimationFrame::maxSlots &&
               feed_->ready.load(std::memory_order_acquire) && feed_->selected[slot];
    }
    bool priority(unsigned slot) const noexcept {
        return feed_ && slot && slot<=AnimationFrame::maxSlots && feed_->priority[slot];
    }
    unsigned group(unsigned slot) const noexcept {return priority(slot)?feed_->cohort[slot]:0;}
    unsigned ordinal() const noexcept {return enabled_?ordinal_:0;}
    unsigned sceneId() const noexcept {return enabled_?frame_->scene:0;}
    uint64_t captured() const noexcept {return enabled_?frame_->time:0;}
    PoseContinuity::Binding lookup(unsigned slot,UINT size) const noexcept {
        if(!enabled_) return {};
        auto found=PoseContinuity::lookup(*frame_,delta_,kept_.get(),feed_->scene,slot,size);
        if(!found || !blend_) return found;
        if(!found.retained) {
            if(const auto* seat=blend_->camera(slot)) found.camera=seat;
        } else if(slot<held_.size() && held_[slot].state) {
            // Out of reach. Show the complete scene's piece at the seat.
            if(held_[slot].state==Held::Lost) return {};
            found.camera=&held_[slot].camera;
        }
        return found;
    }
    // For the player's parts without a pose of their own on this pair.
    const CameraDelta* ride() const noexcept {return rides_?&ride_:nullptr;}
    // How far a part of the player ends up from the place they all share.
    // Worked out from what is drawn, so an oversight shows in the log.
    float miss(unsigned slot,const PoseContinuity::Binding& found) const noexcept {
        using scenery::Point;
        if(!placed_) return 0;
        Point feet=Point::read(origin_.position),moved=rides_?Point::read(ride_.translation):Point{};
        if(found) {
            const bool own=found.retained && slot<held_.size() && held_[slot].state==Held::Carried;
            if(found.retained && !own) return 0; // its place is unknown here
            feet=own?held_[slot].feet:blend_->feet(slot);
            moved=view_.rotate(Point::read(found.camera->translation)-(own?held_[slot].raw:Point::read(delta_.translation)));
        } else moved=view_.rotate(moved);
        return std::sqrt((feet+moved-target_).norm2());
    }
    PoseBlend::Report motion() const noexcept {
        auto r=enabled_ && blend_ ? blend_->report() : PoseBlend::Report{};
        r.refused=refused_;r.riding=rides_;r.ms=ms_;
        return r;
    }
    const scenery::ShownEvidence& shown() const noexcept {return shown_;}
    // Always after select(), once per pair. Moves every character between its two
    // newest poses at the headset's rate, and the player's parts with the
    // seat. A clock of zero shows the newest pose as it was captured.
    void glide(ID3D11DeviceContext* ctx,const good_render::Camera& base,double clock,const WalkAvatar* seat,bool smooth=true) noexcept {
        place(ctx,base,smooth?clock:0,seat);
        measure(clock,smooth);
    }
private:
    void place(ID3D11DeviceContext* ctx,const good_render::Camera& base,double clock,const WalkAvatar* seat) noexcept {
        held_.clear();rides_=placed_=refused_=false;
        const auto began=std::chrono::steady_clock::now();
        // A pose from before the setting was changed is no start for a blend.
        if(!(clock>0)) blend_.reset();
        const bool moved=clock>0 && pose(base,clock,seat);
        if(!upload(ctx,moved)) {
            // Nothing was written. All of the player shows the scene.
            enabled_=false;held_.clear();blend_.reset();
        }
        ms_=std::chrono::duration<float,std::milli>(std::chrono::steady_clock::now()-began).count();
        if(!(clock>0)) return;
        view_=scenery::Rigid::from(base);
        if(!origin_.valid) return;
        const auto feet=scenery::Point::read(origin_.position);
        if(enabled_) {
            if(!blend_ || !blend_->active()) return;
            target_=blend_->target();refused_=blend_->refused();
        } else if(seat && seat->valid) target_=scenery::Point::read(seat->position);
        else return;
        if(!scenery::nearPoint(target_,feet,PoseBlend::reach)) {refused_=true;return;}
        placed_=true;
        ride_={{1,0,0,0,1,0,0,0,1},{}};
        rides_=PoseBlend::shift(ride_,base,target_-feet);
    }
    // True if this pair needs constants of its own.
    bool pose(const good_render::Camera& base,double clock,const WalkAvatar* seat) noexcept {
        if(!enabled_ || !frame_) return false;
        try {
            if(!blend_) blend_=std::make_shared<PoseBlend>();
            const bool write=blend_->step(*feed_,frame_,base,delta_,clock,seat,&origin_);
            if(kept_ && blend_->active()) {
                held_.resize(PoseBlend::slots);
                kept_->each([&](unsigned slot,const CameraDelta& camera,const WalkAvatar& actor) {
                    if(!blend_->follows(slot)) return;
                    auto& h=held_[slot];
                    h.camera=camera;h.raw=scenery::Point::read(camera.translation);h.feet=scenery::Point::read(actor.position);
                    h.state=PoseBlend::carry(h.camera,actor,base,blend_->target()) ? Held::Carried : Held::Lost;
                });
            }
            return write;
        } catch(const std::bad_alloc&) {
            blend_.reset();held_.clear();
            return false;
        }
    }
    static bool reserve(ID3D11DeviceContext* ctx,Microsoft::WRL::ComPtr<ID3D11Buffer>& gpu,UINT& capacity,UINT bytes,UINT bind) noexcept {
        if(capacity>=bytes) return true;
        Microsoft::WRL::ComPtr<ID3D11Device> device;
        ctx->GetDevice(&device);
        D3D11_BUFFER_DESC d{};
        d.Usage=D3D11_USAGE_DYNAMIC;d.ByteWidth=(bytes+65535u)&~65535u;
        d.BindFlags=bind;d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
        if(!device || FAILED(device->CreateBuffer(&d,nullptr,&buffer))) return false;
        gpu=std::move(buffer);capacity=d.ByteWidth;
        return true;
    }
    bool upload(ID3D11DeviceContext* ctx,bool moved) noexcept {
        // With the setting off a pose between two samples may not stay.
        const bool undo=mixed_ && !(blend_ && blend_->blending());
        if(!enabled_ || (!pending_ && !moved && !undo)) return true;
        const auto& f=*frame_;
        auto& stream=streams_[1-liveStream_];
        const UINT bytes=UINT(f.data.size())+(kept_?kept_->bytes():0);
        if(!ctx || !reserve(ctx,buffer_,capacity_,bytes,D3D11_BIND_CONSTANT_BUFFER) ||
           (streamBytes_ && !reserve(ctx,stream.gpu,stream.capacity,streamBytes_,D3D11_BIND_VERTEX_BUFFER))) return false;
        uint8_t* vertices=nullptr;
        D3D11_MAPPED_SUBRESOURCE target{},geometry{};
        if(streamBytes_) {
            if(FAILED(ctx->Map(stream.gpu.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&geometry))) return false;
            vertices=static_cast<uint8_t*>(geometry.pData);
            if(!f.vertices.empty()) std::memcpy(vertices,f.vertices.data(),f.vertices.size());
            if(kept_) kept_->appendVertices(vertices);
        }
        const bool mapped=SUCCEEDED(ctx->Map(buffer_.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&target));
        if(mapped) {
            std::memcpy(target.pData,f.data.data(),f.data.size());
            if(kept_) kept_->append(target.pData);
            if(moved) blend_->write(target.pData,vertices,feed_->scene);
            ctx->Unmap(buffer_.Get(),0);
        }
        if(streamBytes_) {
            ctx->Unmap(stream.gpu.Get(),0);
            if(mapped) liveStream_=1-liveStream_;
        }
        pending_=!mapped;
        mixed_=mapped && moved && blend_->between();
        return mapped;
    }
public:
    ID3D11Buffer* stream(const AnimationFrame::Slice& slice) const noexcept {
        return enabled_ && slice.vertexBytes && slice.verticesFit(streamBytes_) ? streams_[liveStream_].gpu.Get() : nullptr;
    }
    void bind(ID3D11DeviceContext1* ctx,const AnimationFrame::Slice& slice) const noexcept {
        const UINT offset=slice.first/16;
        const UINT size=AnimationFrame::rounded(slice.bytes)/16;
        ctx->VSSetConstantBuffers1(0,1,buffer_.GetAddressOf(),&offset,&size);
    }
    void select(ID3D11DeviceContext* ctx,const good_render::Camera& base,const WalkAvatar& player,
                uint64_t start,uint64_t now) noexcept {
        travel_={};
        origin_=player;
        if(!now || !feed_ || !ctx || !player.valid || !start || now<start) {
            carried_.reset();kept_.reset();incoming_.reset();enabled_=pending_=false;checked_=observed_=0;return;
        }
        // Expiry closes admission. An already latched pose lasts exactly
        // as long as its scene. Returning to the base pose would rewind it.
        travel_.withheld=feed_->withheld.exchange(0,std::memory_order_relaxed);
        auto candidate=std::atomic_load(&feed_->latest);
        CameraDelta delta;
        const auto checked=std::exchange(checked_,now);
        const auto priorPacket=observed_;
        const auto relative=[&](const std::shared_ptr<const AnimationFrame>& f,CameraDelta& transform,bool shown) {
            const bool late=now>f->time && now-f->time>AnimationFrame::lifetime;
            using Proof=AnimationFrame::Proof;
            auto proof=Proof::Ordinary;
            if(f->registered && f->time>start && (f->time-start>AnimationFrame::lifetime || late) &&
               feed_->joined(*f))
                proof=feed_->origin==start && feed_->live(*f) ? Proof::Live :
                    f->scene==feed_->scene && feed_->origin==start ? Proof::Own : Proof::Linked;
            // Record attempted packets as well as successful ones. Both
            // inboxes are ordered by scene and then draw ordinal. A
            // second look at the same packet cannot earn another poll.
            const uint64_t packet=(uint64_t(f->scene)<<32)|f->ordinal;
            if(!shown)observed_=std::max(observed_,packet);
            return f->relative(base,player,start,now,transform,shown,proof,checked,!shown && packet>priorPacket);
        };
        const auto admissible=[&](const std::shared_ptr<const AnimationFrame>& f,CameraDelta& transform) {
            return f && (!frame_ || f->newerThan(*frame_)) &&
                (f->scene==feed_->scene || f->scene==feed_->scene+1) &&
                (!carried_ || f->newerThan(*carried_)) &&
                relative(f,transform,false);
        };
        const bool usable=admissible(candidate,delta);
        bool inherited=false,rescued=false;
        if(!usable || !feed_->joined(*candidate)) {
            auto complete=std::atomic_load(&feed_->completePlayer);
            CameraDelta alternate{};
            if(complete && complete!=candidate && admissible(complete,alternate)) {
                candidate=std::move(complete);
                delta=alternate;
                rescued=true;
            } else if(!usable) {
                candidate=carried_;
                inherited=true;
                if(!candidate || !relative(candidate,delta,true)) return;
            }
        }
        std::shared_ptr<const PoseContinuity> kept;
        try {
            if(enabled_) {
                kept=PoseContinuity::prepare(*feed_,*candidate,*frame_,delta_,kept_.get());
            } else if(carried_ && (!inherited || incoming_)) {
                CameraDelta shown;
                if(relative(carried_,shown,true)) {
                    PoseContinuity::Handoff handoff{base,player,start,now};
                    kept=PoseContinuity::prepare(*feed_,*candidate,*carried_,shown,incoming_.get(),&handoff);
                }
            }
        } catch(const std::bad_alloc&) {
            // Preserve the last good pair under allocation pressure.
            return;
        }
        const auto vertexBytes=UINT(candidate->vertices.size())+(kept?kept->vertexBytes():0);
        if(vertexBytes>PlayerGeometry::maxBytes) return;
        // Latched here and written once by glide(), when it is known
        // whether this pair shows the pose itself or one on the way to it.
        pending_=true;
        streamBytes_=vertexBytes;
        carried_.reset();incoming_.reset();
        kept_=std::move(kept);
        delta_=delta;
        // Count an adopted pose once, even when several headset
        // frames (or a scene handoff) reuse its constants.
        if(!inherited) {
            travel_.add(candidate->travel);
            travel_.rescued=rescued;
            travel_.bridged=candidate->time-start>AnimationFrame::lifetime;
            travel_.lastChance=now-candidate->time>AnimationFrame::lifetime;
            travel_.compact=candidate->compact;
            travel_.ownSpan=candidate->scene==feed_->scene && candidate->time-start>AnimationFrame::bodySpan;
            travel_.boundaryPose=candidate->capture==AnimationFrame::Capture::Boundary;
            travel_.earlyPose=candidate->capture==AnimationFrame::Capture::Early;
            travel_.livePose=candidate->time-start>(candidate->scene==feed_->scene ?
                AnimationFrame::ownSpan : AnimationFrame::bodySpan);
            travel_.afterRead=travel_.lastChance && checked>candidate->time &&
                checked-candidate->time>AnimationFrame::lifetime && candidate->offeredAt>=checked;
            travel_.clockTie=travel_.afterRead && candidate->offeredAt==checked;
            travel_.recovered=candidate->retried;
            travel_.earlyFence=candidate->earlyFence;
            travel_.continued=kept_ ? kept_->count() : 0;
            travel_.freshOnOlderScene=now-start>AnimationFrame::lifetime;
        }
        frame_=candidate;
        ordinal_=candidate->ordinal;
        enabled_=true;
    }
};
} // namespace vr
