#pragma once
#include "PoseMatch.h"
#include "JointMotion.h"
#include "DrawCamera.h"
#include "PlayerGeometry.h"
#include "PoseJournal.h"
#include "LiveSwitch.h"
#ifdef GW2VR_TEST_POST_COST
#include "PostCost.h"
#endif
#ifdef GW2VR_TEST_POSE_STORAGE
#include "PoseStorageTrial.h"
#endif
#include <atomic>
#ifdef GW2VR_TEST_LOCAL_BASE
#include <bitset>
#endif
#include <memory>
#ifdef GW2VR_MOTION_AUDIT
#include <chrono>
#include "SkinSurvey.h"
#endif

namespace vr {
// A channel belongs to exactly one complete capture. A fresh scene
// never matches poses by mesh name, address, material hash or list order.
// Poses contain copied constants, validated vertex ranges and camera
// data. Source buffers and mapped pointers never cross this channel.
struct AnimationFrame {
    static constexpr unsigned maxSlots=1024, maxRows=384, maxBytes=6u<<20;
    static constexpr uint64_t lifetime=120;
    // Only the mesh reference may be older. No extra age or movement
    // is allowed for the actual pose, camera or particle data.
    static constexpr uint64_t bodySpan=2*lifetime;
    // Without a current readback, a complete group on its original table
    // can use the longer span. A transferred binding keeps the short one.
    static constexpr uint64_t ownSpan=3*lifetime;
    // An independently checked live draw can still update a resident
    // mesh while its immediate successor waits for textures and depth.
    // The time limit below applies only to the table. The pose retains
    // its own 120/160 ms deadline and the original camera/travel limits.
    static constexpr uint64_t liveSpan=1000;
    // How long he waits for a part that only the whole scene can tell
    // from an equal one next to it, see AnimationFeed::splits.
    static constexpr uint64_t splitAfter=96;
    enum class Capture { Base, Update, Boundary, Early };
    enum class Proof { Ordinary, Linked, Own, Live };
    // A single missed presentation can leave an otherwise complete body
    // just past its deadline. Never extend an incomplete pose or re-age it.
    static constexpr uint64_t lastChance=lifetime+40;
    static_assert(bodySpan<255); // Packed frame audit gap.
    struct Slice {
        UINT first{},bytes{},vertexOffset{},vertexBytes{};
        bool verticesFit(size_t size) const noexcept {
            return !vertexBytes || (vertexBytes<=PlayerGeometry::maxPiece && !(vertexBytes%4) &&
                   !(vertexOffset%4) && uint64_t(vertexOffset)+vertexBytes<=size);
        }
        bool valid(size_t size,unsigned expected) const noexcept {
            return bytes && !(first%256) && !(bytes%16) && bytes<=65536 &&
                   bytes==expected && uint64_t(first)+rounded(bytes)<=size;
        }
    };
    static constexpr unsigned rounded(unsigned n) noexcept {return (n+255u)&~255u;}
    std::array<Slice,maxSlots+1> rows{};
    std::vector<uint8_t> data,vertices;
#ifdef GW2VR_TEST_POSE_STORAGE
    unsigned storageMode{};
#endif
    good_render::Camera camera{};
    WalkAvatar player{};
    uint64_t time{},offeredAt{},liveOrigin{};
    double clock{}; // the same instant on the fine clock, to pace motion only
#ifdef GW2VR_MOTION_AUDIT
    double offeredMs{};
    // First cause of missing rows in an incoming scene's own packet.
    // Retain only classifications. No extra mesh or palette bytes.
    enum BaseCause : uint8_t { Unseen, Unlinked, Unselected, NoConstants, NoInput,
                               NotAccepted, ShortInput, Full, Supplied, GroupDropped };
    std::array<uint8_t,maxSlots+1> baseCause{},baseSibling{};
    unsigned recoveredRows{};
#endif
    Capture capture{Capture::Base};
    unsigned scene{},ordinal{},count{},repeated{},matched{};
    unsigned game{}; // the game frame it was drawn in, for PoseJournal
    // The scene whose own frame this is. Two packets can carry that frame,
    // his parts ahead and later the whole scene. Never compare the clocks
    // to find out, the coarse one can be a whole tick off. A pose rewritten
    // for another scene keeps the number of its game frame.
    unsigned instant{};
    bool sameInstant(const AnimationFrame& f) const noexcept {
        return (instant && instant==f.instant) || (game && game==f.game);
    }
    // These hold his parts and a few witnesses. Nobody else may take them
    // for a new pose of the crowd.
    bool playerOnly() const noexcept {
        return compact || capture==Capture::Early || capture==Capture::Boundary;
    }
    scenery::TravelEvidence travel;
    float pivot[3]{};
    bool registered{},conflict{},retried{},earlyFence{},compact{};
    WalkAvatar::View opaque{};
    // A live scene may still be drawing while its direct successor is
    // being prepared. The only cross-scene matches allowed are verified
    // bindings shared by that pair of consecutive captures, including
    // matching topology for verified streamed pieces.
    std::array<uint16_t,maxSlots+1> fromPrevious{};
    bool newerThan(const AnimationFrame& other) const noexcept {
        return time>=other.time && (scene==other.scene ? ordinal>other.ordinal : scene>other.scene);
    }
    bool place(unsigned slot,const void* dataIn,UINT bytes,const void* vertex=nullptr,UINT vertexBytes=0) {
        if(vertexBytes && (!vertex || vertexBytes%4 || vertexBytes>PlayerGeometry::maxPiece ||
           vertices.size()+vertexBytes>PlayerGeometry::maxBytes)) return false;
        if(!slot || slot>maxSlots || !bytes || bytes%16 || bytes>65536 || !dataIn ||
           rows[slot].bytes || count>=maxRows || data.size()+rounded(bytes)>maxBytes) return false;
        const auto pos=UINT(data.size());
#ifdef GW2VR_TEST_POSE_STORAGE
        if(storageMode) {
            const auto* begin=static_cast<const uint8_t*>(dataIn);
            data.insert(data.end(),begin,begin+bytes);
            data.resize(pos+rounded(bytes),0);
        } else
#endif
        {
            data.resize(pos+rounded(bytes),0);
            std::memcpy(data.data()+pos,dataIn,bytes);
        }
        const auto offset=UINT(vertices.size());
        if(vertexBytes) {
            auto begin=static_cast<const uint8_t*>(vertex);
            vertices.insert(vertices.end(),begin,begin+vertexBytes);
        }
        rows[slot]={pos,bytes,offset,vertexBytes};
        ++count;
        return true;
    }
    // Sparse rows can arrive in any order after matching repeated meshes.
    // Reclaim the discarded ranges in upload order so a previous complete
    // pose can still fit, even when its original group filled the budget.
    void repack() noexcept {
        if(!count) {data.clear();vertices.clear();return;}
        std::array<uint16_t,maxRows> slots{};
        unsigned used=0;
        for(unsigned i=1;i<rows.size();++i) if(rows[i].bytes) {
            if(used==slots.size() || !rows[i].valid(data.size(),rows[i].bytes) ||
               !rows[i].verticesFit(vertices.size())) return;
            slots[used++]=uint16_t(i);
        }
        std::sort(slots.begin(),slots.begin()+used,[&](unsigned a,unsigned b){
            return rows[a].first<rows[b].first;
        });
        UINT dst=0,vb=0;
        for(unsigned i=0;i<used;++i) {
            auto& row=rows[slots[i]];
            const auto bytes=rounded(row.bytes);
            if(dst!=row.first) std::memmove(data.data()+dst,data.data()+row.first,bytes);
            row.first=dst;
            dst+=bytes;
            if(row.vertexBytes && vb!=row.vertexOffset)
                std::memmove(vertices.data()+vb,vertices.data()+row.vertexOffset,row.vertexBytes);
            row.vertexOffset=vb;
            vb+=row.vertexBytes;
        }
        data.resize(dst);vertices.resize(vb);
    }
    // The slot may already have been presented while the full scene
    // was still uploading. Rebuild its transform in the new base frame
    // with the same bounds as the original stereo pair.
    static bool locate(const good_render::Camera& source,const WalkAvatar& actor,uint64_t captured,
                       const good_render::Camera& base,const WalkAvatar& feet,uint64_t start,
                       uint64_t now,CameraDelta& toBase,Proof proof=Proof::Ordinary) noexcept {
        const auto span=proof==Proof::Live ? liveSpan : proof==Proof::Own ? ownSpan : proof==Proof::Linked ? bodySpan : lifetime;
        if(!actor.valid || !feet.valid || !start || captured<start || captured>now || captured-start>span ||
           !(std::abs(source.fov-base.fov)<.0001f) || !(std::abs(source.aspect-base.aspect)<.0001f) ||
           !scenery::nearPoint(scenery::Point::read(feet.position),scenery::Point::read(actor.position),
                                1.f+.04f*float(std::min(captured-start,lifetime)))) return false;
        return relativeCamera(source,base,toBase) && toBase.rotation[8]>.7f;
    }
    bool relative(const good_render::Camera& base,const WalkAvatar& feet,uint64_t start,
                  uint64_t now,CameraDelta& toBase,bool alreadyShown=false,Proof proof=Proof::Ordinary,
                  uint64_t checked=0,bool firstObservation=false) const noexcept {
        if(!registered)proof=Proof::Ordinary;
        // The previous poll can be on time yet precede the GPU readback.
        // A fresh arrival only earns the first poll, never a renewed age.
        const bool own=proof==Proof::Own || proof==Proof::Live;
        // The publisher and reader may execute in the same coarse
        // clock tick. Only a newly observed live draw can resolve a tie.
        const bool tie=proof==Proof::Live && firstObservation && offeredAt==checked && checked<=now;
        const bool arrived=own && offeredAt>=time && (offeredAt>checked || tie) && offeredAt<=now;
        const bool oneLate=proof!=Proof::Ordinary && time>start && checked && checked>=start && (checked<now || tie) &&
            (checked<=time || checked-time<=lifetime || arrived) && now>=time && now-time<=lastChance &&
            (own || now-start<=bodySpan);
        // A newly captured actor can have a much younger timestamp than
        // the scene carrying its meshes. In that case require the pose's
        // own verified projection. Bound both intervals separately. Never
        // stretch the allowed source-to-pose travel or admit an old pose.
        return !conflict && count && ordinal && vertices.size()<=PlayerGeometry::maxBytes && !data.empty() && data.size()<=maxBytes && !(data.size()%256) &&
               (alreadyShown || now-start<=lifetime || oneLate || (registered && now-time<=lifetime)) &&
               locate(camera,player,time,base,feet,start,now,toBase,proof);
    }
};
struct AnimationFeed {
#ifdef GW2VR_TEST_POSE_STORAGE
    std::shared_ptr<pose::Storage> storage;
    struct Recycled final : AnimationFrame {
        std::shared_ptr<pose::Storage> pool;
        explicit Recycled(const std::shared_ptr<pose::Storage>& p):pool(p) {}
        ~Recycled(){pool->give(data,vertices);}
    };
#endif
    std::shared_ptr<AnimationFrame> packet() const {
#ifdef GW2VR_TEST_POSE_STORAGE
        const auto mode=audit::poseStorage.mode.load(std::memory_order_relaxed);
        std::shared_ptr<AnimationFrame> f;
        if(mode==audit::PoseStorageTrial::Recycle && storage)f=std::make_shared<Recycled>(storage);
        else f=std::make_shared<AnimationFrame>();
        f->storageMode=mode;
        return f;
#else
        return std::make_shared<AnimationFrame>();
#endif
    }
    void reservePacket(AnimationFrame& f,size_t bytes,size_t vertices) const {
#ifdef GW2VR_TEST_POSE_STORAGE
        auto& t=audit::poseStorage;
        ++t.packets;t.plainBytes+=bytes;t.vertexBytes+=vertices;
        if(storage && f.storageMode==audit::PoseStorageTrial::Recycle) {
            ++t.requests;
            if(storage->take(bytes,vertices,f.data,f.vertices))++t.hits;
        }
#endif
        f.data.reserve(bytes);f.vertices.reserve(vertices);
    }
#ifdef GW2VR_TEST_LOCAL_BASE
    static inline std::atomic<bool> supplyLocal{};
    static inline std::atomic<bool> supplySource{};
#endif
    // Once the capture worker knows which objects were stationary, omit
    // their constants as well. A fast frame may already be in flight.
    std::array<uint8_t,AnimationFrame::maxSlots+1> selected{};
    std::atomic<bool> ready{};
    unsigned scene{};
    std::array<uint16_t,AnimationFrame::maxSlots+1> fromPrevious{},toPrevious{};
    std::weak_ptr<AnimationFeed> prior;
    std::shared_ptr<PoseJournal> journal;
    unsigned game{};
    double clock{}; // first draw of the scene on the fine clock
    // Producer only. Another scene was captured before this one's
    // predecessor reached the headset, so poses must travel two scenes back.
    bool overlapped{};
    unsigned lastOrdinal{};
    std::shared_ptr<const AnimationFrame> latest;
    // The player has an inbox of his own. A newer update containing only
    // bystanders must not evict the newest complete actor before either
    // eye has seen it, and his own packets never replace theirs above.
    std::shared_ptr<const AnimationFrame> completePlayer;
    // The complete scene's own pose, where nothing newer has arrived yet.
    std::shared_ptr<const AnimationFrame> base;
#ifdef GW2VR_TEST_LOCAL_BASE
    // Visible only to this scene after selection. The producer's immutable
    // packet may already have travelled to two earlier scenes.
    std::shared_ptr<const AnimationFrame> localBase;
    std::shared_ptr<const AnimationFrame> local(const std::shared_ptr<const AnimationFrame>& packet) const noexcept {
        return ready.load(std::memory_order_acquire) && localBase && packet==base ? localBase : packet;
    }
#endif
    std::atomic<unsigned> withheld{};
    // The producer builds a new list for every full scene. This is
    // scheduling information, never an independent source of geometry.
    std::array<uint8_t,AnimationFrame::maxSlots+1> priority{},streamed{};
    std::array<uint16_t,AnimationFrame::maxSlots+1> cohort{};
#ifdef GW2VR_MOTION_AUDIT
    std::unique_ptr<std::array<audit::SkinSurvey,AnimationFrame::maxSlots+1>> skinSurveyRows;
    unsigned jointReads{},jointHits{},jointEligible{},jointRejected{};
#endif
    using Certificates=std::array<std::shared_ptr<JointCertificate>,AnimationFrame::maxSlots+1>;
    std::unique_ptr<Certificates> jointKeys;
    // Only the producer writes the slot table. Workers can fill a
    // pending certificate atomically even if the next capture has begun.
    void linkJoint(unsigned i,const AnimationFeed& previous,bool requested) noexcept {
        if(!i || i>AnimationFrame::maxSlots || !toPrevious[i] || streamed[i])return;
        const auto was=toPrevious[i];
        if(was>AnimationFrame::maxSlots || previous.streamed[was])return;
        auto key=previous.jointKeys ? (*previous.jointKeys)[was] : nullptr;
        if(!key && !requested)return;
        try {
            if(!key)key=std::make_shared<JointCertificate>();
            if(!jointKeys)jointKeys=std::make_unique<Certificates>();
            (*jointKeys)[i]=std::move(key);
        } catch(const std::bad_alloc&) {}
    }
    // What moves with the player. Written by PlayerParts before ready.
    std::array<uint8_t,AnimationFrame::maxSlots+1> member{};
    bool sorted{};
    // His parts and everybody else are shown from separate samples. A body
    // never leaves the clothing streamed for it.
    enum class Lane : uint8_t {All,Others,Player};
    bool his(unsigned slot) const noexcept {
        return cohort[slot] || (sorted ? member[slot] : priority[slot]);
    }
    bool owns(Lane lane,unsigned slot) const noexcept {
        return lane==Lane::All || his(slot)==(lane==Lane::Player);
    }
    std::vector<PlayerGeometry::Piece> pieces;
    unsigned vertexBudget{};
    const PlayerGeometry::Piece* piece(unsigned slot) const noexcept {
        if(!slot || slot>AnimationFrame::maxSlots || !streamed[slot]) return nullptr;
        for(const auto& p:pieces) if(p.slot==slot) return &p;
        return nullptr;
    }
    // Scene-local tags refer to the original shader resource views.
    // Private staging images may be copied or deduplicated independently.
    // A matching tag grants no authority to bypass the spatial checks.
    std::array<uint16_t,AnimationFrame::maxSlots+1> sourceImage{};
    void prioritize(std::vector<Snapshot>& draws,const good_render::Camera& camera,
                    const WalkAvatar& avatar,const PlayerGeometry::Inputs& inputs) {
        if(!avatar.valid || !reference.valid()) return;
        const auto texture=[&](const Snapshot& d)->unsigned {
            const auto tag=sourceImage[d.animationSlot];
            return tag<=AnimationFrame::maxSlots && d.material && d.material->textures[0] ? tag : 0;
        };
        std::array<bool,AnimationFrame::maxSlots+1> bodies{},joined{};
        for(const auto& d:draws) {
            unsigned slot=d.animationSlot;
            if(!slot || slot>AnimationFrame::maxSlots || !PlayerGeometry::nearBody(d,reference,camera,avatar)) continue;
            priority[slot]=1;
            if(scenery::skinned(d) && eligible(d,0)) bodies[texture(d)]=true;
        }
        const auto previous=prior.lock();
        for(auto& d:draws) {
            unsigned slot=d.animationSlot;
            if(!slot || slot>AnimationFrame::maxSlots || !streamed[slot]) continue;
            const auto* in=inputs.find(slot);
            const auto image=texture(d);
            PlayerGeometry::Piece part;
            if(!in || !image || !bodies[image] || pieces.size()>=PlayerGeometry::maxPieces ||
               !part.layout(d,*in) || part.vertexBytes>PlayerGeometry::maxBytes-vertexBudget ||
               !part.locate(d.cb.data(),UINT(d.cb.size()),in->vertices,in->available,
                            reference,camera,avatar,part.center)) {
                unlink(slot);continue;
            }
            if(toPrevious[slot]) {
                const auto* old=previous?previous->piece(toPrevious[slot]):nullptr;
                if(!old || !old->same(part)) unlink(slot);
            }
            pieces.push_back(std::move(part));
            d.animatedVertices=pieces.back().vertexBytes;
            priority[slot]=1;
            vertexBudget+=d.animatedVertices;
            cohort[slot]=uint16_t(image);
            joined[image]=true;
        }
        if(!pieces.empty()) for(const auto& d:draws) {
            unsigned slot=d.animationSlot;
            if(slot && slot<=AnimationFrame::maxSlots && priority[slot] && scenery::skinned(d) &&
               eligible(d,0) && joined[texture(d)]) cohort[slot]=sourceImage[slot];
        }
    }
    // Require the whole visible group to come from one sample. When
    // projecting a packet into an older scene only its links can change.
    // The incoming scene may have a different set of attachments.
    void cohere(AnimationFrame& f,bool previous=false) const noexcept {
        if(pieces.empty()) return;
        const bool filtered=ready.load(std::memory_order_acquire);
        std::array<bool,AnimationFrame::maxSlots+1> missing{};
#ifdef GW2VR_MOTION_AUDIT
        std::array<uint8_t,AnimationFrame::maxSlots+1> first{};
#endif
        bool incomplete=false;
        for(unsigned slot=1;slot<cohort.size();++slot) {
            if(!cohort[slot] || (filtered && !selected[slot])) continue;
            const auto id=previous ? unsigned(f.fromPrevious[slot]) : slot;
            if(!id || id>AnimationFrame::maxSlots || !f.rows[id].bytes ||
               (streamed[slot] && !f.rows[id].vertexBytes)) {
#ifdef GW2VR_MOTION_AUDIT
                if(!previous && !missing[cohort[slot]]) first[cohort[slot]]=f.baseCause[slot];
#endif
                missing[cohort[slot]]=true;
                incomplete=true;
            }
        }
        if(!incomplete) return;
        for(unsigned slot=1;slot<cohort.size();++slot) if(missing[cohort[slot]]) {
            if(previous) f.fromPrevious[slot]=0;
            else if(f.rows[slot].bytes) {
#ifdef GW2VR_MOTION_AUDIT
                if(f.capture==AnimationFrame::Capture::Base) {
                    f.baseCause[slot]=AnimationFrame::GroupDropped;
                    f.baseSibling[slot]=first[cohort[slot]];
                }
#endif
                f.rows[slot]={};--f.count;
            }
        }
    }
    // Only the producer touches the roster. Immutable base anchors are
    // also needed when a single visible mob becomes part of a group.
    std::vector<PoseGroup> repeated;
    std::vector<PoseLandmarks> roots;
    uint64_t origin{},began{};
    // The one latest verified early transfer can also serve the
    // incoming scene, but only after its own roster and links agree.
    std::shared_ptr<const AnimationFrame> standby;
    void locate(const std::vector<Snapshot>& draws,uint64_t time,const AnimationFeed* front) {
        if(!time || origin) return;
        unsigned top=0;
        for(const auto& d:draws) if(d.animationSlot && d.animationSlot<=AnimationFrame::maxSlots &&
                                      scenery::skinned(d)) top=std::max(top,unsigned(d.animationSlot));
        roots.resize(top+1);
        for(const auto& d:draws) if(d.animationSlot && d.animationSlot<=top && scenery::skinned(d))
            roots[d.animationSlot]=PoseLandmarks::read(d.cb.data(),d.cb.size());
        origin=time;
        if(!front || !front->origin || time<front->origin) return;
        for(const auto& g:repeated) {
            PoseGroup::associate(g.here,g.before,time-front->origin,
                [&](unsigned k)->const PoseLandmarks& {return root(k);},
                [&](unsigned k)->const PoseLandmarks& {return front->root(k);},
                [&](unsigned here,unsigned there){link(here,there);});
        }
    }
    const PoseLandmarks& root(unsigned slot) const noexcept {
        static const PoseLandmarks empty{};
        return slot<roots.size()?roots[slot]:empty;
    }
    // Rows for a repeated model arrive in arbitrary submission order.
    // Remove all guesses before trying to put them into the base slots.
    void resolve(AnimationFrame& f,bool filtered=false) const noexcept {
        for(const auto& g:repeated) {
            if(g.here.count<2) continue;
            PoseMembers seen;
            std::array<PoseLandmarks,PoseMembers::limit> poses;
            std::array<AnimationFrame::Slice,PoseMembers::limit> rows{};
            for(unsigned j=0;j<g.here.count;++j) {
                const auto slot=g.here.slot[j];
                auto& r=f.rows[slot];
                if(!r.bytes) continue;
                ++f.repeated;
                --f.count;
                if(r.valid(f.data.size(),r.bytes)) {
                    poses[j]=PoseLandmarks::read(f.data.data()+r.first,r.bytes);
                    rows[j]=r;seen.add(j+1);
                }
                r={};
            }
            if(!origin || f.time<origin || seen.count!=g.here.count) continue;
            PoseGroup::associate(g.here,seen,f.time-origin,
                [&](unsigned k)->const PoseLandmarks& {return root(k);},
                [&](unsigned k)->const PoseLandmarks& {return poses[k-1];},
                [&](unsigned slot,unsigned row){
                    // Apply the consumer's selection to the proven identity.
                    if(filtered && !selected[slot]) return;
                    f.rows[slot]=rows[row-1];++f.count;++f.matched;
                });
        }
    }
    void link(unsigned slot,unsigned previous) noexcept {
        if(!slot || !previous || slot>AnimationFrame::maxSlots || previous>AnimationFrame::maxSlots) return;
        fromPrevious[previous]=uint16_t(slot);toPrevious[slot]=uint16_t(previous);
    }
    void unlink(unsigned slot) noexcept {
        if(slot && slot<=AnimationFrame::maxSlots) {
            fromPrevious[toPrevious[slot]]=0;toPrevious[slot]=0;
            if(jointKeys)(*jointKeys)[slot].reset();
        }
    }
    // Equal meshes are told apart by their place in the whole scene. If hair
    // or a weapon of his is among them, it would stay a pose behind the
    // rest of him that goes ahead. The scene shown can be two back.
    bool splits(const AnimationFeed& shown) const noexcept {
        const auto between=prior.lock();
        const bool across=between.get()!=&shown;
        for(const auto& g:repeated) for(unsigned j=0;j<g.before.count;++j) {
            const unsigned was=g.before.slot[j],slot=!across?was:between?between->toPrevious[was]:0;
            if(slot && shown.selected[slot] && shown.his(slot)) return true;
        }
        return across && between && between->prior.lock().get()==&shown && between->splits(shown);
    }
    // Registration proves the projection. For a pose that spans more
    // than one capture interval also require every selected body and
    // streamed piece to resolve through this exact scene's links.
    bool joined(const AnimationFrame& frame) const noexcept {
        if(!ready.load(std::memory_order_acquire) || pieces.empty() ||
           (frame.scene!=scene && frame.scene!=scene+1))return false;
        bool skin=false,stream=false;
        for(unsigned slot=1;slot<cohort.size();++slot) {
            if(!cohort[slot] || !selected[slot])continue;
            const unsigned id=frame.scene==scene?slot:frame.fromPrevious[slot];
            if(!id || id>AnimationFrame::maxSlots)return false;
            const auto& row=frame.rows[id];
            if(!row.valid(frame.data.size(),row.bytes))return false;
            if(streamed[slot]) {
                const auto* pieceInfo=piece(slot);
                if(!pieceInfo || !row.vertexBytes || row.vertexBytes!=pieceInfo->vertexBytes ||
                   !row.verticesFit(frame.vertices.size()))return false;
                stream=true;
            } else skin=true;
        }
        return skin && stream;
    }
    using Capture=AnimationFrame::Capture;
    bool confirmed(const AnimationFrame& f) const noexcept {
        if(f.capture!=Capture::Early)return true;
        if(f.scene!=scene || !origin || f.time<origin || !joined(f))return false;
        const auto front=prior.lock();
        if(!front || front->scene+1!=scene || front->origin!=f.liveOrigin)return false;
        // The pending table can revoke a link when it sees the actual
        // geometry. Never carry those vertices into the new scene.
        for(unsigned j=1;j<f.fromPrevious.size();++j) {
            if(f.fromPrevious[j] && f.fromPrevious[j]!=fromPrevious[j])return false;
            const auto old=toPrevious[j];
            if(f.rows[j].bytes && (!old || f.fromPrevious[old]!=j ||
               !front->his(old)))return false;
        }
        return true;
    }
    bool live(const AnimationFrame& f) const noexcept {
        if(!origin || !f.registered || f.conflict || f.capture==Capture::Base ||
           f.offeredAt<f.time || f.offeredAt-f.time>AnimationFrame::lastChance)return false;
        if(f.scene==scene)return confirmed(f);
        return f.scene==scene+1 && f.liveOrigin==origin && f.capture!=Capture::Boundary;
    }
    void wait(const std::shared_ptr<const AnimationFrame>& frame) noexcept {
        const auto saved=std::atomic_load(&standby);
        if(!saved || frame->newerThan(*saved)) std::atomic_store(&standby,frame);
    }
    // His newest pose that went ahead while this scene and the one before
    // it were both unread. The relay rewrites it for the scene between. This
    // scene needs it too, or it comes up with its own older frame and he
    // steps back. Whose rows they are is known once that scene was read.
    std::shared_ptr<AnimationFrame> crossed;
    void across(const std::shared_ptr<AnimationFrame>& frame,AnimationFeed& front) {
        front.relay(*frame);
        const auto saved=std::atomic_load(&crossed);
        if(!saved || frame->newerThan(*saved)) std::atomic_store(&crossed,frame);
    }
    // Only independently identified parts of his can cross before the
    // roster arrives. The other draws have already served as camera
    // witnesses. No speculative draw survives.
    bool cross(AnimationFrame& frame,const AnimationFeed& front) const noexcept {
        if(front.scene+1!=scene || !frame.registered || !front.joined(frame)) return false;
        for(unsigned slot=1;slot<frame.rows.size();++slot) {
            const unsigned old=toPrevious[slot];
            if(old && frame.fromPrevious[old]==slot &&
               front.selected[old] && front.his(old))continue;
            if(old)frame.fromPrevious[old]=0;
            if(frame.rows[slot].bytes){frame.rows[slot]={};--frame.count;}
        }
        if(!frame.count || !front.joined(frame))return false;
        frame.repack();
        frame.liveOrigin=front.origin;
        return true;
    }
    // Once this scene's roster is known. Takes what waited for it.
    void arrived() noexcept {
        if(const auto late=std::atomic_exchange(&crossed,std::shared_ptr<AnimationFrame>{})) {
            const auto front=prior.lock();
            // The links may have changed since it was drawn.
            late->fromPrevious=fromPrevious;
            // Straight in: the game thread writes the place where poses wait
            // at the same time, and an older pose could replace a newer one there.
            if(front && front->ready.load(std::memory_order_acquire) && cross(*late,*front)) accept(late);
        }
        const auto incoming=std::atomic_exchange(&standby,std::shared_ptr<const AnimationFrame>{});
        if(incoming)accept(incoming);
    }
    void accept(const std::shared_ptr<const AnimationFrame>& frame) noexcept {
        if(!frame || frame->conflict)return;
        const bool current=live(*frame);
        if(!current && (frame->capture==Capture::Early || frame->capture==Capture::Boundary))return;
        const auto span=current ? AnimationFrame::liveSpan :
            frame->scene==scene ? AnimationFrame::ownSpan : AnimationFrame::bodySpan;
        const bool complete=frame->registered && joined(*frame) &&
                            frame->time>=origin && frame->time-origin<=span;
        if(journal && ready.load(std::memory_order_acquire) && !pieces.empty())
            journal->mark(frame->game,complete?PoseJournal::Whole:PoseJournal::Partial);
        // A failed fast-path match cannot evict a normal pose or the
        // newest complete player packet from either inbox.
        const bool his=frame->playerOnly();
        if(his && !complete) {
            // His parts of this scene are not known yet. Look again then.
            if(!ready.load(std::memory_order_acquire) && frame->registered && frame->scene==scene) wait(frame);
            return;
        }
        auto offer=[&](std::shared_ptr<const AnimationFrame>& inbox) {
            auto old=std::atomic_load(&inbox);
            while(!old || frame->newerThan(*old))
                if(std::atomic_compare_exchange_weak(&inbox,&old,frame))break;
        };
        // Keep the entire immutable packet. Never combine parts from
        // two camera ticks to fabricate a complete set of clothing.
        if(complete) offer(completePlayer);
        if(!his) offer(latest);
        if(journal) journal->mark(frame->game,PoseJournal::Offered|(his?PoseJournal::Ahead:0));
    }
    // Producer only. Both an early handoff and a pose-only tick can
    // arrive before full-scene registration. Use the projection in
    // these very constants, never the previous scene's orientation.
    // Repeated instances of one binding share one vote. Opaque meshes
    // may only correct the private pose packet they accompany.
    struct Witness {uintptr_t program{};unsigned binding{};};
    std::array<Witness,AnimationFrame::maxSlots+1> witness{};
    ClipSource reference{};
    scenery::ViewRegistration::Metric metric{};
    std::vector<scenery::ViewRegistration::Vote> views;
    scenery::Rigid measured{}; // what the last packet's draws agreed on
    scenery::Registration registerView(AnimationFrame& f,DrawCamera::Miss* reason=nullptr) {
        using Match=scenery::ViewRegistration;
        using Miss=DrawCamera::Miss;
        if(reason)*reason=Miss::Pose;
        scenery::Registration stats;
        f.registered=f.conflict=false;
        const auto step=scenery::Point::read(f.player.step);
        stats.travel.moving=f.player.moving || step.norm2()>0;
        if(!f.player.valid || !reference.valid() || f.count<4) return stats;
        const auto reported=scenery::Rigid::from(f.camera);
        const auto orbit=OrbitSample::read(f.camera.position,f.camera.front,f.player.position);
        if(!orbit.valid || !(orbit.reach>1) ||
           !scenery::nearPoint(reported.x.cross(reported.y),reported.z,.001f)) return stats;
        views.clear();
        const unsigned limit=std::min(f.count,96u);
        for(unsigned i=1;i<witness.size() && stats.examined<limit && views.size()<64;++i) {
            const auto& w=witness[i];
            const auto& row=f.rows[i];
            if(!w.binding || !w.program || !row.valid(f.data.size(),row.bytes)) continue;
            ++stats.examined;
            scenery::Placement local;
            if(!scenery::Placement::read(f.data.data()+row.first,row.bytes,reference,local)) continue;
            ++stats.matrices;
            Match::project(views,reported,local.model,w.binding,w.program);
        }
        stats.absolute=unsigned(views.size());
        if(reason)*reason=stats.absolute<12?Miss::Matrices:Miss::Consensus;
        scenery::Rigid pose;
        if(Match::consensus(views,true,pose,stats.inliers)) {
            const bool calibrated=metric.adjust(pose,reported,orbit,reference.unitsPerMeter,
                                                stats.travel.moving!=0,stats.inliers);
            measured=pose;
            Match::apply(reported,pose,orbit,true,calibrated,stats,f.camera,step,&f.player.previous,true
#ifdef GW2VR_RIG
                ,f.player.way
#endif
                );
            // The pose is seated by his feet. They are of the same tick as the
            // camera report, the draws are of an earlier one: without this he
            // hops by the rest of his way for that one pose, 0.1 m in a jump.
            if(stats.corrected && stats.behind && switches::feetWithDraws.on()) {
                (scenery::Point::read(f.player.position)+scenery::Point::read(stats.pivot)).write(f.player.position);
                scenery::Point{}.write(stats.pivot); // nothing is left between these feet and the draws
            }
            // End-of-world camera reports can have moved during effects.
            // Accept an earlier report only when this very packet's
            // measured projection corroborates its position AND both axes.
            if(!stats.corrected && f.opaque.valid && calibrated && stats.inliers>=12 &&
               !pose.agrees(reported,.00004f,.004f)) {
                const auto refusal=stats.refusal;
                if(Match::apply(reported,pose,orbit,true,true,stats,f.camera,{},&f.opaque,false)) {
                    stats.travel.rejected=stats.travel.previous=0;
                    stats.travel.opaque=1;
                } else stats.refusal=refusal; // this try knew no step
            }
            f.registered=calibrated && stats.inliers>=12 &&
                (stats.corrected || pose.agrees(reported,.00004f,.004f));
            // A freshly timestamped pose can still be in the wrong camera.
            // Only a calibrated majority across independent bindings can
            // contradict the report. Missing witnesses alone are harmless.
            f.conflict=calibrated && stats.inliers>=12 && !f.registered &&
                       !pose.agrees(reported,.0003f,.012f);
            if(reason && stats.inliers>=12 && !f.registered)
                *reason=!calibrated ? Miss::Scale : (f.conflict?Miss::Conflict:Miss::Different);
        }
        return stats;
    }
#ifdef GW2VR_TEST_LOCAL_BASE
    // A base is packed for the previous scene before the incoming one
    // knows its roster. One linked but previously unselected piece can
    // make cohere() remove a whole, otherwise complete garment. Retry
    // only from this draw's mapped inputs, AFTER registering the camera
    // and reserving all ordinary rows. Never change camera witnesses.
    bool completeSource(AnimationFrame& f,const AnimationFeed& old,const std::vector<Snapshot>& draws,
                        const PlayerGeometry::Inputs& inputs) const {
        using Frame=AnimationFrame;
        if(!f.registered || f.conflict || f.capture!=Capture::Base || f.ordinal!=1 || !origin ||
           f.scene!=scene || f.instant!=scene || f.time!=origin || !f.player.valid || !reference.valid() ||
           old.scene+1!=scene || !old.ready.load(std::memory_order_acquire) || ready.load() || pieces.empty())return false;
        // Only a piece that was selected before can justify another read.
        // Both numbering tables have to agree on its physical binding.
        std::bitset<Frame::maxSlots+1> wanted;
        for(const auto& p:pieces) {
            const auto i=p.slot;
            if(!i || i>=cohort.size() || f.rows[i].bytes || !cohort[i] || cohort[i]>=cohort.size())continue;
            const auto priorSlot=toPrevious[i];
            if(!priorSlot || priorSlot>=old.selected.size() || fromPrevious[priorSlot]!=i ||
               !old.selected[priorSlot] || !old.cohort[priorSlot] || !old.streamed[priorSlot])continue;
            wanted[cohort[i]]=true;
        }
        if(wanted.none())return false;
        std::array<const Snapshot*,Frame::maxSlots+1> records{};
        for(const auto& d:draws) {
            const auto i=d.animationSlot;
            if(!i || i>=cohort.size())continue;
            const auto c=cohort[i];
            if(c>=wanted.size() || !wanted[c])continue;
            if(records[i])wanted[c]=false;
            records[i]=&d;
        }
        std::bitset<Frame::maxSlots+1> omitted,skin;
        for(unsigned i=1;i<cohort.size();++i) {
            const auto c=cohort[i];
            if(c>=wanted.size() || !wanted[c])continue;
            const auto prev=toPrevious[i];
            const auto* d=records[i];
            if(!prev || prev>=old.selected.size() || fromPrevious[prev]!=i || !priority[i] ||
               !d || f.rows[i].bytes || d->cb.empty() || d->cb.size()%16 || d->cb.size()>65536 ||
               bool(streamed[i])!=d->transientGeometry || bool(streamed[i])!=bool(old.streamed[prev])) {
                wanted[c]=false;continue;
            }
            if(!old.selected[prev])omitted[c]=true;
            if(!streamed[i]) {
                if(!eligible(*d,0) || !scenery::skinned(*d) ||
                   !PlayerGeometry::nearBody(*d,reference,f.camera,f.player))wanted[c]=false;
                else skin[c]=true;
                continue;
            }
            const auto* part=piece(i);
            const auto* before=old.piece(prev);
            const auto* in=inputs.find(i);
            if(!in || !part || !before || !before->same(*part) || !part->vertexBytes ||
               part->vertexBytes%4 || part->vertexBytes>PlayerGeometry::maxPiece ||
               d->stride!=part->stride || PlayerGeometry::position(*d)!=part->offset ||
               d->animatedVertices!=part->vertexBytes ||
               !part->matches(d->cb.data(),UINT(d->cb.size()),in->indices,in->indexBytes,
                              in->vertices,in->available,reference,f.camera,f.player))wanted[c]=false;
        }
        wanted&=omitted;
        wanted&=skin;
        if(wanted.none())return false;
        // Preflight every byte. Even an allocation failure leaves the
        // original packet, its row numbers and predecessor links usable.
        size_t bytes=f.data.size(),vertices=f.vertices.size();
        unsigned count=f.count;
        for(unsigned i=1;i<cohort.size();++i)if(cohort[i]<wanted.size() && wanted[cohort[i]]) {
            bytes+=Frame::rounded(UINT(records[i]->cb.size()));
            if(streamed[i])vertices+=records[i]->animatedVertices;
            if(++count>Frame::maxRows || bytes>Frame::maxBytes || vertices>PlayerGeometry::maxBytes)return false;
        }
        f.data.reserve(bytes);f.vertices.reserve(vertices);
        const auto original=f.count;
        const auto cb=f.data.size(),vb=f.vertices.size();
        for(unsigned i=1;i<cohort.size();++i)if(cohort[i]<wanted.size() && wanted[cohort[i]]) {
            const auto& d=*records[i];
            const auto* in=streamed[i]?inputs.find(i):nullptr;
            if(!f.place(i,d.cb.data(),UINT(d.cb.size()),in?in->vertices:nullptr,in?d.animatedVertices:0)) {
                for(unsigned j=1;j<i;++j)if(cohort[j]<wanted.size() && wanted[cohort[j]])f.rows[j]={};
                f.data.resize(cb);f.vertices.resize(vb);f.count=original;
                return false;
            }
        }
        for(unsigned i=1;i<cohort.size();++i)if(cohort[i]<wanted.size() && wanted[cohort[i]]) {
            // Unselected siblings only belong to the new table. They
            // cannot be forwarded to the first or second predecessor.
            const auto prev=toPrevious[i];
            f.fromPrevious[prev]=old.selected[prev]?uint16_t(i):0;
#ifdef GW2VR_MOTION_AUDIT
            f.baseCause[i]=Frame::Supplied;
            f.baseSibling[i]=0;
            ++f.recoveredRows;
#endif
        }
        old.cohere(f,true);
        return true;
    }
#endif
    void publish(std::shared_ptr<AnimationFrame> frame,const DrawCamera::Ticket& view={}
#ifdef GW2VR_TEST_LOCAL_BASE
                 ,const std::vector<Snapshot>* originals=nullptr,const PlayerGeometry::Inputs* raw=nullptr
#endif
                 ) {
        if(!frame || !frame->count) return;
        frame->fromPrevious=fromPrevious;
        const auto submitted=frame->count;
        cohere(*frame);
        if(frame->count!=submitted) frame->repack();
        const auto front=prior.lock();
        if(front && front->scene+1==scene) front->cohere(*frame,true);
        if(!frame->count) return;
        // The metric was copied when this scene began, perhaps before the
        // previous one had learned it.
        if(overlapped && front && !metric.known(reference.unitsPerMeter)) metric=front->metric;
        DrawCamera::Miss why{};
        const auto stats=registerView(*frame,&why);
        if(view && frame->capture!=Capture::Early){
            if(frame->registered && !frame->conflict)view->publish(frame->camera,stats.corrected!=0);
            else view->note(why);
        }
        frame->travel=stats.travel;
        scenery::Point::read(stats.pivot).write(frame->pivot);
#ifdef GW2VR_FRAME_AUDIT
        if(scene<=600 && GetFileAttributesA(GW2VR_AUDIT_DIR "motion-survey")!=INVALID_FILE_ATTRIBUTES) {
            FILE* fp=nullptr;
            if(!fopen_s(&fp,GW2VR_AUDIT_DIR "pose-fit.tsv","a") && fp) {
                std::fprintf(fp,"%u %u %llu %u %u %u %u %u %u %.7g %.7g %.9g %.9g\n",
                    scene,frame->ordinal,frame->time,frame->count,stats.examined,stats.matrices,
                    stats.absolute,stats.inliers,stats.corrected,stats.displacement,stats.degrees,
                    reference.unitsPerMeter,metric.units);
                std::fclose(fp);
            }
        }
#endif
        frame->scene=scene;
        if(frame->ordinal==1) frame->instant=scene;
        if(frame->conflict) {
            if(journal) journal->mark(frame->game,PoseJournal::Refused);
            // The same copies follow for the scene itself and count then.
            const bool early=frame->capture==Capture::Early;
            if(journal && (!early || frame->compact)) journal->dispute(frame->game,measured,stats);
            if(early) return;
            withheld.fetch_add(1,std::memory_order_relaxed);
            return; // Leave both mailboxes and any latched pair intact.
        }
#ifdef GW2VR_TEST_LOCAL_BASE
        if(originals && raw && front && supplySource.load(std::memory_order_relaxed)) {
            try {completeSource(*frame,*front,*originals,*raw);}
            catch(const std::bad_alloc&) {} // Normal packet remains valid.
        }
#endif
        // One immutable timestamp shared by both inboxes. The measured
        // age and motion still use the time of the original game draw.
        frame->offeredAt=GetTickCount64();
#ifdef GW2VR_MOTION_AUDIT
        frame->offeredMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
        if(frame->ordinal==1) base=frame;
        if(frame->capture==Capture::Early) {
            if(overlapped && front && front->scene+1==scene && !front->ready.load(std::memory_order_acquire)) {
                across(frame,*front);
                return;
            }
            if(!front || !cross(*frame,*front))return;
            front->accept(frame);
            wait(frame);
            return;
        }
        if(frame->capture==Capture::Boundary) {
            // The copy was taken on behalf of this exact resident table.
            // It may never travel another generation back.
            accept(frame);return;
        }
        if(frame->capture==Capture::Update && frame->registered && front &&
           front->scene+1==scene && front->joined(*frame))frame->liveOrigin=front->origin;
        if(frame->ordinal>1) accept(frame);
        if(front && front->scene+1==scene) {
            front->accept(frame);
            if(overlapped) front->relay(*frame);
        }
    }
    // The scene on display may be two captures behind the newest pose.
    // Rewrite that pose into the numbering of the scene between them. The
    // reader then sees an ordinary pose of its direct successor, checked
    // against the same links, pieces and camera as any other. While this
    // scene is itself unread the limits of an early pose apply.
    void relay(const AnimationFrame& newer) {
        const auto shown=prior.lock();
        const bool early=newer.capture==Capture::Early;
        if(!shown || shown->scene+1!=scene || (early ? !newer.registered : !origin) ||
           !shown->ready.load(std::memory_order_acquire) || newer.conflict) return;
        auto f=packet();
        f->camera=newer.camera;f->player=newer.player;f->time=newer.time;f->clock=newer.clock;
        f->offeredAt=newer.offeredAt;f->capture=early?Capture::Early:Capture::Update;f->travel=newer.travel;
#ifdef GW2VR_MOTION_AUDIT
        f->offeredMs=newer.offeredMs;
#endif
        f->registered=newer.registered;f->retried=newer.retried;f->earlyFence=newer.earlyFence;
        f->compact=newer.compact;f->opaque=newer.opaque;f->game=newer.game;f->instant=newer.instant;
        // Continue the count of this scene's own poses.
        f->scene=scene;f->ordinal=lastOrdinal+1+newer.ordinal;f->fromPrevious=fromPrevious;
        size_t bytes{},vertices{};
        const auto row=[&](unsigned slot)->const AnimationFrame::Slice* {
            const unsigned here=shown->selected[slot] && (!early || shown->his(slot))?fromPrevious[slot]:0;
            const unsigned there=here?newer.fromPrevious[here]:0;
            if(!there) return nullptr;
            const auto& r=newer.rows[there];
            return r.valid(newer.data.size(),r.bytes) && r.verticesFit(newer.vertices.size()) ? &r : nullptr;
        };
        for(unsigned slot=1;slot<shown->selected.size();++slot) if(const auto* r=row(slot)) {
            bytes+=AnimationFrame::rounded(r->bytes);vertices+=r->vertexBytes;
        }
        if(!bytes) return;
        reservePacket(*f,bytes,vertices);
        for(unsigned slot=1;slot<shown->selected.size();++slot) if(const auto* r=row(slot))
            f->place(fromPrevious[slot],newer.data.data()+r->first,r->bytes,
                     r->vertexBytes?newer.vertices.data()+r->vertexOffset:nullptr,r->vertexBytes);
        if(!f->count) return;
        shown->cohere(*f,true);
        const bool whole=f->registered && shown->joined(*f);
        if(whole) f->liveOrigin=shown->origin;
        else if(early) return;
        if(early) for(auto& slot:f->fromPrevious) if(!f->rows[slot].bytes) slot=0;
        shown->accept(f);
        if(early) wait(f);
    }
    static bool eligible(const Snapshot& s,scenery::MotionPermits::Id stationary) noexcept {
        if(!s.animationSlot || s.animationSlot>AnimationFrame::maxSlots || stationary ||
           s.surfaceOnly || s.instanceStride || s.instanceCount!=1 ||
           s.overlay!=OverlayBlend::None || !s.material || s.material->screenInputs ||
           s.material->refractive || s.cb.empty()) return false;
        if(s.transientGeometry)
            return s.animatedVertices && s.animatedVertices<=PlayerGeometry::maxPiece &&
                   s.vb.size()==s.animatedVertices && !s.streamedVB && !s.reuseMesh;
        if(scenery::skinned(s)) return true;
        scenery::ObjectSpace pair;
        return scenery::rigidDraw(s) && scenery::ObjectSpace::read(s.cb,pair);
    }
    // Deliver the fresh base pose to the previous pair as soon as the
    // primary uniforms have arrived, ahead of shader and texture import.
    void refreshPrior(const std::vector<Snapshot>& draws,const good_render::Camera& camera,
                      const WalkAvatar& avatar,uint64_t time,const PlayerGeometry::Inputs* inputs=nullptr,
                      const DrawCamera::Ticket& view={},double fine=0) {
        const auto front=prior.lock();
#ifdef GW2VR_TEST_POST_COST
        PostCost::Scope poseLocate(PostCost::PoseLocate);
#endif
        locate(draws,time,front.get());
#ifdef GW2VR_TEST_POST_COST
        poseLocate.finish();
        PostCost::Scope posePack(PostCost::PosePack);
#endif
        if(!front || !front->ready.load(std::memory_order_acquire)) return;
        auto f=packet();
        f->time=time;f->clock=fine;f->ordinal=1;f->camera=camera;f->player=avatar;f->game=game;
        size_t bytes{};
        auto wanted=[&](const Snapshot& d) {
            return d.animationSlot && d.animationSlot<=AnimationFrame::maxSlots &&
                   front->selected[toPrevious[d.animationSlot]] && !d.cb.empty();
        };
        for(const auto& d:draws) {
            if(wanted(d)) bytes+=AnimationFrame::rounded(UINT(d.cb.size()));
#ifdef GW2VR_MOTION_AUDIT
            const auto k=d.animationSlot;
            if(k && k<=AnimationFrame::maxSlots) {
                const auto old=toPrevious[k];
                f->baseCause[k]=!old ? AnimationFrame::Unlinked : !front->selected[old] ? AnimationFrame::Unselected :
                    d.cb.empty() ? AnimationFrame::NoConstants : AnimationFrame::Full;
            }
#endif
        }
        reservePacket(*f,std::min<size_t>(bytes,AnimationFrame::maxBytes),vertexBudget);
        for(unsigned pass=0;pass<2;++pass) for(const auto& d:draws) if(wanted(d)) {
            const auto slot=d.animationSlot;
            if((priority[slot] || front->priority[toPrevious[slot]])!=(pass==0)) continue;
            const auto* in=streamed[slot] && inputs ? inputs->find(slot) : nullptr;
#ifdef GW2VR_MOTION_AUDIT
            if(streamed[slot]) f->baseCause[slot]=!in ? AnimationFrame::NoInput :
                !d.animatedVertices ? AnimationFrame::NotAccepted : in->available<d.animatedVertices ?
                AnimationFrame::ShortInput : AnimationFrame::Full;
#endif
            if(streamed[slot] && (!in || !d.animatedVertices || in->available<d.animatedVertices)) continue;
            f->place(slot,d.cb.data(),UINT(d.cb.size()),in?in->vertices:nullptr,d.animatedVertices);
#ifdef GW2VR_MOTION_AUDIT
            if(f->rows[slot].bytes)f->baseCause[slot]=AnimationFrame::Supplied;
#endif
        }
#ifdef GW2VR_TEST_POST_COST
        posePack.finish();
        PostCost::Scope posePublish(PostCost::PosePublish);
#endif
        publish(std::move(f),view
#ifdef GW2VR_TEST_LOCAL_BASE
                ,&draws,inputs
#endif
                );
    }
#ifdef GW2VR_TEST_LOCAL_BASE
    // At refreshPrior the old roster is known, the new one is not. A
    // missing sibling can invalidate even a verified stream. At select we
    // know the actual set. Rebuild only from that very capture, never from
    // an update, never alter links, and never forward the result.
    void completeLocal(const std::vector<Snapshot>& draws) {
        using Frame=AnimationFrame;
        if(!sorted || pieces.empty() || !base || localBase || base->capture!=Frame::Capture::Base ||
           base->scene!=scene || base->instant!=scene || base->ordinal!=1 || !origin || base->time!=origin ||
           !base->registered || base->conflict || !base->player.valid || !reference.valid())return;
        std::array<uint8_t,Frame::maxSlots+1> seen{};
        bool need=false;
        for(unsigned i=1;i<cohort.size();++i) if(selected[i] && cohort[i] && member[i]) {
            const auto id=cohort[i];
            if(id>=seen.size())return;
            seen[id]|=streamed[i]?1:2;
            if(!base->rows[i].bytes) {seen[id]|=4;need=true;}
        }
        if(!need)return;
        // Reject incomplete or over-budget cohorts before allocating a
        // second packet. Only the selected draws can supply new rows.
        std::array<const Snapshot*,Frame::maxRows> extra;
        size_t count=0,constants=base->data.size(),vertices=base->vertices.size();
        const auto wanted=[&](unsigned i) {
            return i && i<cohort.size() && selected[i] && member[i] && cohort[i] && seen[cohort[i]]==7;
        };
        std::bitset<Frame::maxSlots+1> visited;
        for(const auto& d:draws) {
            const auto slot=d.animationSlot;
            if(!wanted(slot))continue;
            if(visited[slot] || !eligible(d,0) || d.cb.empty() || d.cb.size()%16 || d.cb.size()>65536 ||
               (streamed[slot]!=0)!=d.transientGeometry || (!streamed[slot] && !scenery::skinned(d)))return;
            visited[slot]=true;
            const auto n=UINT(d.cb.size());
            UINT vb=0;
            if(streamed[slot]) {
                const auto* part=piece(slot);
                if(!part || d.stride!=part->stride || PlayerGeometry::position(d)!=part->offset ||
                   !part->vertexBytes || part->vertexBytes!=d.vb.size() || part->vertexBytes!=d.animatedVertices)return;
                const auto& indices=d.triangles();
                if(indices.empty() || indices.size()>PlayerGeometry::maxIndices)return;
                const size_t size=part->indices.size()/indices.size();
                if((size!=2 && size!=4) || size*indices.size()!=part->indices.size())return;
                for(size_t j=0;j<indices.size();++j) {
                    uint32_t index=0;
                    std::memcpy(&index,part->indices.data()+size*j,size);
                    if(index!=indices[j])return;
                }
                vb=part->vertexBytes;
                scenery::Point center{};
                if(!part->locate(d.cb.data(),n,d.vb.data(),vb,reference,base->camera,base->player,center) ||
                   !scenery::nearPoint(center,part->center,1.f))return;
            }
            const auto& old=base->rows[slot];
            if(old.bytes) {
                if(!old.valid(base->data.size(),n) || old.vertexBytes!=vb || !old.verticesFit(base->vertices.size()) ||
                   std::memcmp(base->data.data()+old.first,d.cb.data(),n) ||
                   (vb && std::memcmp(base->vertices.data()+old.vertexOffset,d.vb.data(),vb)))return;
                continue;
            }
            constants+=Frame::rounded(n);
            vertices+=vb;
            if(base->count+count>=Frame::maxRows || constants>Frame::maxBytes ||
               vertices>PlayerGeometry::maxBytes || vb>PlayerGeometry::maxPiece || vb%4)return;
            extra[count++]=&d;
        }
        if(!count)return;
        for(unsigned i=1;i<cohort.size();++i)if(wanted(i) && !visited[i])return;
        // Neighboring cohorts can share this lane. Keep their packet,
        // instant and links unchanged. Reserve once before assignment.
        auto fixed=std::make_shared<Frame>();
        fixed->data.reserve(constants);
        fixed->vertices.reserve(vertices);
        *fixed=*base;
        for(size_t i=0;i<count;++i) {
            const auto& d=*extra[i];
            const auto vb=streamed[d.animationSlot] ? d.animatedVertices : 0u;
            if(!fixed->place(d.animationSlot,d.cb.data(),UINT(d.cb.size()),vb?d.vb.data():nullptr,vb))return;
        }
        localBase=std::move(fixed);
    }
#endif
    void select(const std::vector<Snapshot>& draws,const SurfaceMesh& mesh,
                const scenery::MotionPermits& stable) noexcept {
        for(const auto& part:mesh.parts) if(part.draw<draws.size()) {
            const auto& d=draws[part.draw];
            if(eligible(d,stable.tag(part.draw))) selected[d.animationSlot]=1;
        }
#ifdef GW2VR_MOTION_AUDIT
        if(audit::skinSurvey.load(std::memory_order_relaxed))try {
            skinSurveyRows=std::make_unique<std::array<audit::SkinSurvey,AnimationFrame::maxSlots+1>>();
            for(const auto& d:draws)if(d.animationSlot && d.animationSlot<skinSurveyRows->size() &&
                selected[d.animationSlot] && his(d.animationSlot) && scenery::skinned(d))
                (*skinSurveyRows)[d.animationSlot]=audit::SkinSurvey::collect(d);
        } catch(const std::bad_alloc&) {skinSurveyRows.reset();}
        if(jointKeys)for(const auto& d:draws) {
            const unsigned k=d.animationSlot;
            if(!k || k>=jointKeys->size() || !selected[k] || !his(k) || !toPrevious[k])continue;
            const auto& key=(*jointKeys)[k];
            if(!key)continue;
            ++jointEligible;
            if(useJointDemand()) {
                if(key->known()) {
                    if(key->bones())++jointHits;
                    else ++jointRejected;
                } else {
                    // Optional diagnostic coverage on sessions with no
                    // natural rejections. Never force a pose decision.
                    auto left=audit::jointSamples.load(std::memory_order_relaxed);
                    if(left && !key->needed() && audit::jointSamples.compare_exchange_strong(
                            left,left-1,std::memory_order_relaxed))key->request();
                    jointReads+=key->needed();
                }
                continue;
            }
            if(key->known()) {++jointHits;continue;}
            if(d.vb.empty() || d.reuseMesh || d.streamedVB)continue;
            ++jointReads;
            const auto survey=audit::SkinSurvey::collect(d);
            if(audit::checkPalette.load(std::memory_order_relaxed))
                key->publish(survey.addressed(d),survey.mask);
            else key->publish(survey.firstOnly(d));
        }
#endif
#ifdef GW2VR_TEST_LOCAL_BASE
        if(supplyLocal.load(std::memory_order_relaxed)) try {completeLocal(draws);}
        catch(const std::bad_alloc&) {} // The producer's packet is intact.
#endif
        ready.store(true,std::memory_order_release);
        arrived();
    }
};
} // namespace vr
