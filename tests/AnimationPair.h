#pragma once
#include "PoseBlend.h"
#include <chrono>
#include <d3d11_1.h>
#include <utility>
#include <wrl/client.h>

namespace vr {
// A whole pose sample is latched on the private graphics thread before
// either eye. One DISCARD upload per pair holds all matching vertex
// uniforms, already moved between two poses if there are two. The player
// and everybody else are latched apart. His poses arrive more often and
// earlier, and must neither hold theirs back nor stop them halfway.
// Never mutate the base scene, its lighting reference, or saved views.
class AnimationPair {
    Microsoft::WRL::ComPtr<ID3D11Buffer> buffer_;
    // WRITE_DISCARD invalidates the old contents. Alternate vertex
    // buffers so a failed constant upload leaves both old bindings valid.
    struct Stream {Microsoft::WRL::ComPtr<ID3D11Buffer> gpu;UINT capacity{};};
    std::array<Stream,2> streams_{};
    unsigned liveStream_{},streamBytes_{};
    unsigned capacity_{};
    float ms_{};
    std::shared_ptr<AnimationFeed> feed_;
    using Lane=AnimationFeed::Lane;
    // Pieces of the player that show an older sample.
    struct Held {CameraDelta camera;scenery::Point feet,raw;enum : uint8_t {None,Carried,Lost} state{};};
    struct Side {
        Lane lane;
        std::shared_ptr<const AnimationFrame> frame,carried;
        CameraDelta delta{};
        std::shared_ptr<const PoseContinuity> kept,incoming;
        // Follows the display from one complete scene to the next.
        std::shared_ptr<PoseBlend> blend;
#ifdef GW2VR_MOTION_AUDIT
        std::shared_ptr<PoseBlend> twin;
        audit::Twin mode{};
#endif
        void clearHistory() noexcept {
            blend.reset();
#ifdef GW2VR_MOTION_AUDIT
            twin.reset();
            mode=audit::Twin::Off;
#endif
        }
        std::vector<Held> held;
        uint64_t observed{};
        bool enabled{};
        bool pending{},moved{},mixed{}; // latched but not written, needs its own constants, holds a pose in between
        explicit Side(Lane l) noexcept:lane(l) {}
        void drop() noexcept {
            carried.reset();kept.reset();incoming.reset();enabled=pending=false;observed=0;
        }
        bool blending() const noexcept {return blend && blend->active();}
        // With the setting off a pose between two samples may not stay.
        bool undo() const noexcept {return mixed && !(blend && blend->blending());}
        PoseContinuity::Binding find(unsigned scene,unsigned slot,UINT size=0) const noexcept {
            return enabled ? PoseContinuity::lookup(*frame,delta,kept.get(),scene,slot,size) : PoseContinuity::Binding{};
        }
    };
    Side others_{Lane::Others},player_{Lane::Player};
    // Where the last upload put each row of the scene.
    std::array<AnimationFrame::Slice,AnimationFrame::maxSlots+1> placedRows_{};
    uint64_t checked_{};
    scenery::TravelEvidence travel_{};
    const Side& side(unsigned slot) const noexcept {
        return feed_ && slot<=AnimationFrame::maxSlots && feed_->his(slot) ? player_ : others_;
    }
    const Side& first() const noexcept {return player_.enabled ? player_ : others_;}
    // Everything of his that shows the complete scene itself.
    WalkAvatar origin_{};
    scenery::Point sceneFeet_{};
    CameraDelta ride_{};
    scenery::Point target_{};
    scenery::Rigid view_{};
    bool rides_{},placed_{},refused_{};
    // The moment the last pair showed, to measure how evenly he moves.
    scenery::ShownEvidence shown_{};
    double content_{},pairClock_{};
#ifdef GW2VR_MOTION_AUDIT
    double glideClock_{};
#endif
    void measure(double clock,bool smooth) noexcept {
        shown_={};
        if(!(clock>0) || !feed_) return;
        const auto& p=player_;
        const bool own=p.enabled && (feed_->pieces.empty() || feed_->joined(*p.frame));
        const double newest=own ? p.frame->clock : feed_->clock;
        if(feed_->journal) feed_->journal->shown(own?p.frame->game:feed_->game,clock-newest);
        if(!(newest>0)) return;
        const double content=p.enabled && p.blending() ? p.blend->content() : newest;
        shown_.note(clock-content,clock-newest,smooth);
        if(pairClock_>0 && clock>pairClock_ && clock-pairClock_<250) shown_.step(content-content_,clock-pairClock_);
        content_=content;pairClock_=clock;
    }
public:
    void scene(std::shared_ptr<AnimationFeed> feed) noexcept {
        feed_=std::move(feed);
        for(auto* s:{&others_,&player_}) *s=Side(s->lane);
        placedRows_.fill({});checked_=0;
        origin_={};rides_=placed_=refused_=false;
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
        inherit(others_,old.others_);
        inherit(player_,old.player_);
    }
    const scenery::TravelEvidence& travel() const noexcept {return travel_;}
    bool active() const noexcept {return others_.enabled || player_.enabled;}
    bool selected(unsigned slot) const noexcept {
        return feed_ && slot && slot<=AnimationFrame::maxSlots &&
               feed_->ready.load(std::memory_order_acquire) && feed_->selected[slot];
    }
    bool priority(unsigned slot) const noexcept {
        return feed_ && slot && slot<=AnimationFrame::maxSlots && feed_->priority[slot];
    }
    unsigned group(unsigned slot) const noexcept {return priority(slot)?feed_->cohort[slot]:0;}
    // His sample if there is one.
    unsigned ordinal() const noexcept {return active()?first().frame->ordinal:0;}
    unsigned sceneId() const noexcept {return active()?first().frame->scene:0;}
    uint64_t captured() const noexcept {return active()?first().frame->time:0;}
    const AnimationFrame* sample(unsigned slot) const noexcept {
        const auto& s=side(slot);
        return s.enabled ? s.frame.get() : nullptr;
    }
    PoseContinuity::Binding lookup(unsigned slot,UINT size) const noexcept {
        if(!feed_ || !slot || slot>AnimationFrame::maxSlots) return {};
        const auto& s=side(slot);
        auto found=s.find(feed_->scene,slot,size);
        if(!found || placedRows_[slot].bytes!=found.slice->bytes) return {};
        found.slice=&placedRows_[slot];
        if(!s.blend) return found;
        if(!found.retained) {
            if(const auto* seat=s.blend->camera(slot)) found.camera=seat;
        } else if(slot<s.held.size() && s.held[slot].state) {
            // Out of reach. Show the complete scene's piece at the seat.
            if(s.held[slot].state==Held::Lost) return {};
            found.camera=&s.held[slot].camera;
        }
        return found;
    }
    // Compare only rigid, unmodified uploads from the other lane, at
    // the original camera. Never use the GPU offset as a CPU offset.
    const uint8_t* stationaryRows(unsigned slot,UINT size,const PoseContinuity::Binding& b) const noexcept {
        if(!b || !feed_ || !slot || slot>AnimationFrame::maxSlots || b.retained || !b.camera ||
           side(slot).lane!=Lane::Others || b.slice->vertexBytes) return nullptr;
        if(!PoseBlend::sameCamera(*b.camera)) return nullptr;
        const auto row=others_.find(feed_->scene,slot,size);
        if(!row || row.retained || row.slice->vertexBytes) return nullptr;
        const auto* data=PoseContinuity::bytes(*others_.frame,others_.kept.get(),row,slot);
        if(others_.mixed && (!others_.blend || others_.blend->changes(slot,data,size))) return nullptr;
        return data;
    }
    // For the player's parts without a pose of their own on this pair.
    const CameraDelta* ride() const noexcept {return rides_?&ride_:nullptr;}
    // How far a part of the player ends up from the place they all share.
    // Worked out from what is drawn, so an oversight shows in the log.
    float miss(unsigned slot,const PoseContinuity::Binding& found) const noexcept {
        using scenery::Point;
        if(!placed_) return 0;
        Point feet=sceneFeet_,moved=rides_?Point::read(ride_.translation):Point{};
        if(found) {
            const auto& s=side(slot);
            const bool own=found.retained && slot<s.held.size() && s.held[slot].state==Held::Carried;
            if(!s.blend || (found.retained && !own)) return 0; // its place is unknown here
            feet=own?s.held[slot].feet:s.blend->feet(slot);
            moved=view_.rotate(Point::read(found.camera->translation)-(own?s.held[slot].raw:Point::read(s.delta.translation)));
        } else moved=view_.rotate(moved);
        return std::sqrt((feet+moved-target_).norm2());
    }
    PoseBlend::Report motion() const noexcept {
        auto r=player_.enabled && player_.blend ? player_.blend->report() : PoseBlend::Report{};
        if(others_.enabled && others_.blend) {
            const auto& o=others_.blend->report();
            if(!player_.enabled || !player_.blend) r.span=o.span;
            r.blended+=o.blended;r.seated+=o.seated;r.snapped+=o.snapped;
        }
        r.refused=refused_;r.riding=rides_;r.ms=ms_;
        return r;
    }
    const scenery::ShownEvidence& shown() const noexcept {return shown_;}
    // Always after select(), once per pair. Moves every character between its two
    // newest poses at the headset's rate, and the player's parts with the
    // seat. Without smoothing the newest pose is shown, still at the seat.
    // A clock of zero shows it as it was captured.
    void glide(ID3D11DeviceContext* ctx,const good_render::Camera& base,double clock,const WalkAvatar* seat,bool smooth=true) noexcept {
        place(ctx,base,clock,seat,smooth);
        measure(clock,smooth);
#ifdef GW2VR_MOTION_AUDIT
        glideClock_=clock;
#endif
    }
#ifdef GW2VR_MOTION_AUDIT
    audit::ActorDelta actorDelta(const PoseBlend::ActorSlots& submitted,double period,const PoseBlend::ActorSlots& drawn,
                                 const PoseBlend::ActorSlots& held) const noexcept {
        audit::ActorDelta out{};
        out.bound=unsigned(submitted.count());
        if(!feed_ || !active() || !(glideClock_>0 && period>0 && std::isfinite(period))) return out;
        if(player_.enabled && !player_.pending && player_.blending()) {
            player_.blend->arrival(out,glideClock_,*feed_,submitted,drawn,held,period);
            out.twin.mode=unsigned(player_.mode);
            if(player_.twin && player_.blend->sameInput(*player_.twin)) {
                audit::ActorDelta other{};
                player_.twin->arrival(other,glideClock_,*feed_,submitted,drawn,held,period);
                out.twin={unsigned(player_.mode),1,other.members,other.rendered,other.joined,other.sliding,
                          other.stopped,other.halt,other.mixed,other.playerSplit,other.jointTested,other.jointAccepted,
                          other.pose,other.sample,other.affine,other.failure};
            }
        }
        for(unsigned i=1;i<PoseBlend::slots;++i) if(submitted[i]) {
            const auto& s=side(i);
            if(s.enabled && s.mixed && !s.pending && s.blend && s.frame)
                s.blend->actorDelta(out,i,*s.frame,feed_->scene,placedRows_[i],glideClock_,period);
        }
        return out;
    }
#endif
private:
    void place(ID3D11DeviceContext* ctx,const good_render::Camera& base,double clock,const WalkAvatar* seat,bool smooth) noexcept {
        rides_=placed_=refused_=false;
        const auto began=std::chrono::steady_clock::now();
        for(auto* s:{&others_,&player_}) {
            s->held.clear();
            if(!(clock>0)) s->clearHistory();
            s->moved=clock>0 && pose(*s,base,clock,seat,smooth);
        }
        if(!upload(ctx)) {
            // Nothing was written. All of the player shows the scene.
            for(auto* s:{&others_,&player_}) {s->enabled=false;s->held.clear();s->clearHistory();}
        }
        ms_=std::chrono::duration<float,std::milli>(std::chrono::steady_clock::now()-began).count();
        if(!(clock>0)) return;
        view_=scenery::Rigid::from(base);
        if(!origin_.valid) return;
        auto feet=scenery::Point::read(origin_.position);
        if(player_.enabled) {
            if(!player_.blending()) return;
            target_=player_.blend->target();refused_=player_.blend->refused();
            feet=player_.blend->recorded(feed_->game,feet);
        } else if(seat && seat->valid) target_=scenery::Point::read(seat->position);
        else return;
        if(!scenery::nearPoint(target_,feet,PoseBlend::reach)) {refused_=true;return;}
        placed_=true;sceneFeet_=feet;
        ride_={{1,0,0,0,1,0,0,0,1},{}};
        rides_=PoseBlend::shift(ride_,base,target_-feet);
    }
    void inherit(Side& s,const Side& old) noexcept {
        s.blend=old.blend;
        if(s.blend) s.blend->rebase(*feed_);
#ifdef GW2VR_MOTION_AUDIT
        s.twin=old.twin;
        if(s.twin) s.twin->rebase(*feed_);
#endif
        s.observed=old.observed;
        if(old.enabled && old.frame && old.frame->scene==feed_->scene && feed_->confirmed(*old.frame)) {
            s.carried=old.frame;
#ifdef GW2VR_TEST_LOCAL_BASE
            if(s.lane==Lane::Player) s.carried=feed_->local(s.carried);
#endif
            s.incoming=old.kept;
        } else if(s.lane==Lane::Player && old.enabled && old.frame) {
            // The pose on display was rewritten for the old scene from one
            // drawn two captures ahead. This scene holds it under its own
            // numbers. A pose at least that new counts as shown already,
            // whatever its age, or its own older frame would put him back.
            const auto own=std::atomic_load(&feed_->completePlayer);
            if(own && own->scene==feed_->scene && own->time>=old.frame->time && feed_->confirmed(*own)) s.carried=own;
        }
    }
    // True if this pair needs constants of its own.
    bool pose(Side& s,const good_render::Camera& base,double clock,const WalkAvatar* seat,bool smooth) noexcept {
        if(!s.enabled || !s.frame) return false;
        try {
            if(!s.blend) s.blend=std::make_shared<PoseBlend>(s.lane);
#ifdef GW2VR_MOTION_AUDIT
            s.mode=s.lane==Lane::Player ? audit::twinMode.load(std::memory_order_relaxed) : audit::Twin::Off;
            s.blend->allowProof(s.mode==audit::Twin::Off || s.mode==audit::Twin::Reverse);
#endif
            const bool write=s.blend->step(*feed_,s.frame,base,s.delta,clock,seat,&origin_,smooth);
#ifdef GW2VR_MOTION_AUDIT
            if(s.mode!=audit::Twin::Off)try {
                if(!s.twin)s.twin=std::make_shared<PoseBlend>(s.lane);
                s.twin->allowProof(s.mode==audit::Twin::Compare);
                s.twin->step(*feed_,s.frame,base,s.delta,clock,seat,&origin_,smooth);
            } catch(const std::bad_alloc&) {
                // Diagnostics must not drop a working pose on allocation failure.
                s.twin.reset();
            } else s.twin.reset();
#endif
            if(s.kept && s.blend->active()) {
                s.held.resize(PoseBlend::slots);
                s.kept->each([&](unsigned slot,const CameraDelta& camera,WalkAvatar actor,unsigned game) {
                    if(!s.blend->follows(slot)) return;
                    s.blend->recorded(game,scenery::Point::read(actor.position)).write(actor.position);
                    auto& h=s.held[slot];
                    h.camera=camera;h.raw=scenery::Point::read(camera.translation);h.feet=scenery::Point::read(actor.position);
                    h.state=PoseBlend::carry(h.camera,actor,base,s.blend->target()) ? Held::Carried : Held::Lost;
                });
            }
            return write;
        } catch(const std::bad_alloc&) {
            s.clearHistory();s.held.clear();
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
    // Every row either side shows, each once, whichever packet holds it.
    bool upload(ID3D11DeviceContext* ctx) noexcept {
        if(!active()) return true;
        if(!others_.pending && !player_.pending && !others_.moved && !player_.moved &&
           !others_.undo() && !player_.undo()) return true;
        std::array<PoseContinuity::Binding,AnimationFrame::maxSlots+1> rows;
        UINT bytes=0,vertexBytes=0;
        for(unsigned i=1;i<rows.size();++i) {
            placedRows_[i]={};
            const auto& found=rows[i]=side(i).find(feed_->scene,i);
            if(!found) continue;
            if(vertexBytes+found.slice->vertexBytes>PlayerGeometry::maxBytes) {rows[i]={};continue;}
            placedRows_[i]={bytes,found.slice->bytes,vertexBytes,found.slice->vertexBytes};
            bytes+=AnimationFrame::rounded(found.slice->bytes);vertexBytes+=found.slice->vertexBytes;
        }
        bool mapped=!bytes;
        if(bytes) {
            auto& stream=streams_[1-liveStream_];
            if(!ctx || !reserve(ctx,buffer_,capacity_,bytes,D3D11_BIND_CONSTANT_BUFFER) ||
               (vertexBytes && !reserve(ctx,stream.gpu,stream.capacity,vertexBytes,D3D11_BIND_VERTEX_BUFFER))) return false;
            uint8_t* vertices=nullptr;
            D3D11_MAPPED_SUBRESOURCE target{},geometry{};
            if(vertexBytes) {
                if(FAILED(ctx->Map(stream.gpu.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&geometry))) return false;
                vertices=static_cast<uint8_t*>(geometry.pData);
            }
            mapped=SUCCEEDED(ctx->Map(buffer_.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&target));
            if(mapped) {
                auto* out=static_cast<uint8_t*>(target.pData);
#ifdef GW2VR_MOTION_AUDIT
                const bool twoPass=audit::legacyUpload.load(std::memory_order_relaxed);
#else
                constexpr bool twoPass=false;
#endif
                for(unsigned i=1;i<rows.size();++i) if(rows[i]) {
                    const auto& s=side(i);
                    const auto& to=placedRows_[i];
                    // Re-apply the current interpolation even when only
                    // the other lane moved. Each slot has exactly one owner.
                    if(!twoPass && !rows[i].retained && s.blend &&
                       s.blend->writePlaced(i,*s.frame,feed_->scene,*rows[i].slice,out+to.first,
                                            to.vertexBytes ? vertices+to.vertexOffset : nullptr)) continue;
                    std::memcpy(out+to.first,PoseContinuity::bytes(*s.frame,s.kept.get(),rows[i],i),AnimationFrame::rounded(to.bytes));
                    if(to.vertexBytes) std::memcpy(vertices+to.vertexOffset,PoseContinuity::vertices(*s.frame,s.kept.get(),rows[i]),to.vertexBytes);
                }
#ifdef GW2VR_MOTION_AUDIT
                if(twoPass)for(auto* s:{&others_,&player_}) if(s->enabled && s->blending() && s->blend->between())
                    s->blend->write(target.pData,vertices,feed_->scene,placedRows_);
#endif
                ctx->Unmap(buffer_.Get(),0);
            }
            if(vertexBytes) {
                ctx->Unmap(stream.gpu.Get(),0);
                if(mapped) {liveStream_=1-liveStream_;streamBytes_=vertexBytes;}
            }
        }
        for(auto* s:{&others_,&player_}) {
            s->pending=!mapped;
            s->mixed=mapped && s->enabled && s->blend && s->blend->between();
        }
        return mapped;
    }
public:
    ID3D11Buffer* stream(const AnimationFrame::Slice& slice) const noexcept {
        return active() && slice.vertexBytes && slice.verticesFit(streamBytes_) ? streams_[liveStream_].gpu.Get() : nullptr;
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
            others_.drop();player_.drop();checked_=0;return;
        }
        travel_.withheld=feed_->withheld.exchange(0,std::memory_order_relaxed);
        const Look look{base,player,start,now,std::exchange(checked_,now)};
        select(others_,look);
        select(player_,look);
    }
private:
    struct Look {
        const good_render::Camera& base;
        const WalkAvatar& player;
        uint64_t start,now,checked;
    };
    // His parts went ahead of the whole packet of the same game frame. What
    // the scene before did not know could not go with them, a sword just
    // drawn for one. It would stand at this scene's own older frame beside
    // the hand. The whole packet is the same moment with all of him.
    bool completes(const AnimationFrame& f,const AnimationFrame& shown) const noexcept {
        if(shown.capture!=AnimationFrame::Capture::Early || f.playerOnly() || f.scene!=shown.scene ||
           f.ordinal!=shown.ordinal || f.time!=shown.time || !feed_->ready.load(std::memory_order_acquire)) return false;
        for(unsigned slot=1;slot<=AnimationFrame::maxSlots;++slot) {
            if(!feed_->selected[slot] || !feed_->his(slot)) continue;
            const unsigned id=f.scene==feed_->scene ? slot : f.fromPrevious[slot];
            if(id && id<=AnimationFrame::maxSlots && f.rows[id].bytes && !shown.rows[id].bytes) return true;
        }
        return false;
    }
    void select(Side& s,const Look& at) noexcept {
        const auto start=at.start,now=at.now,checked=at.checked;
        // Expiry closes admission. An already latched pose lasts exactly
        // as long as its scene. Returning to the base pose would rewind it.
        auto candidate=std::atomic_load(&feed_->latest);
        CameraDelta delta;
        const auto priorPacket=s.observed;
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
            if(!shown)s.observed=std::max(s.observed,packet);
            return f->relative(at.base,at.player,start,now,transform,shown,proof,checked,!shown && packet>priorPacket);
        };
        const bool his=s.lane==Lane::Player;
        const auto after=[&](const AnimationFrame& f,const AnimationFrame& shown) {
            return f.newerThan(shown) || (his && completes(f,shown));
        };
        const auto admissible=[&](const std::shared_ptr<const AnimationFrame>& f,CameraDelta& transform) {
            return f && (!s.frame || after(*f,*s.frame)) &&
                (f->scene==feed_->scene || f->scene==feed_->scene+1) &&
                (!s.carried || after(*f,*s.carried)) &&
                relative(f,transform,false);
        };
        const bool usable=admissible(candidate,delta);
        const bool whole=usable && feed_->joined(*candidate);
        bool inherited=false,rescued=false;
        if(his || !usable) {
            auto complete=std::atomic_load(&feed_->completePlayer);
            CameraDelta alternate{};
            // The others only take a packet that was drawn for everybody.
            if(complete && complete!=candidate && (his || !complete->playerOnly()) &&
               (!whole || complete->newerThan(*candidate)) && admissible(complete,alternate)) {
                candidate=std::move(complete);
                delta=alternate;
                rescued=!whole;
            } else if(!usable) {
                candidate=s.carried;
                inherited=true;
                // A new scene can come up before any later pose. Let its
                // own frame be the next step, not a leap ahead and back.
                if(!candidate && !s.enabled && s.blending()) candidate=feed_->base;
#ifdef GW2VR_TEST_LOCAL_BASE
                if(his && candidate)candidate=feed_->local(candidate);
#endif
                if(!candidate || !relative(candidate,delta,true)) return;
            }
        }
        std::shared_ptr<const PoseContinuity> kept;
        try {
            if(s.enabled) {
                kept=PoseContinuity::prepare(*feed_,*candidate,*s.frame,s.delta,s.kept.get(),nullptr,s.lane);
            } else if(s.carried && (!inherited || s.incoming)) {
                CameraDelta shown;
                if(relative(s.carried,shown,true)) {
                    PoseContinuity::Handoff handoff{at.base,at.player,start,now};
                    kept=PoseContinuity::prepare(*feed_,*candidate,*s.carried,shown,s.incoming.get(),&handoff,s.lane);
                }
            }
        } catch(const std::bad_alloc&) {
            // Preserve the last good pair under allocation pressure.
            return;
        }
        // Latched here and written once by glide(), when it is known
        // whether this pair shows the pose itself or one on the way to it.
        s.pending=true;
        s.carried.reset();s.incoming.reset();
        s.kept=std::move(kept);
        s.delta=delta;
        // Count an adopted pose once, even when several headset
        // frames (or a scene handoff) reuse its constants. His counts
        // before theirs.
        if(!inherited) {
            const auto withheld=travel_.withheld,continued=travel_.continued;
            travel_={};
            travel_.add(candidate->travel);
            travel_.withheld=withheld;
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
            travel_.continued=continued+(s.kept ? s.kept->count() : 0);
            travel_.freshOnOlderScene=now-start>AnimationFrame::lifetime;
        }
        s.frame=candidate;
        s.enabled=true;
    }
};
} // namespace vr
