#pragma once
#include "AnimationFrame.h"

namespace vr {
// Pose samples are sparse. A later sample can refresh a hand without
// refreshing its sleeve. Keep the last verified constants for an omitted
// slot with their own camera, for the life of this full scene only.
// This table cannot add a draw. At a handoff only rows originating
// in the incoming scene can return to their original, verified slots.
class PoseContinuity {
    using Slice=AnimationFrame::Slice;
    struct Row {
        Slice slice;
        CameraDelta camera;
        uint64_t time;
        unsigned scene,ordinal,slot,originSlot;
        good_render::Camera sourceCamera;
        WalkAvatar actor;
        unsigned game{};
    };
    std::array<uint16_t,AnimationFrame::maxSlots+1> index_{},incoming_{};
    std::vector<Row> rows_;
    std::vector<uint8_t> data_,vertices_;
    UINT offset_{},vertexOffset_{};

    const Row* held(unsigned slot,bool handoff=false) const noexcept {
        const unsigned i=handoff ? incoming_[slot] : index_[slot];
        return i ? &rows_[i-1] : nullptr;
    }
    const uint8_t* contents(const Row& row) const noexcept {
        return data_.data()+(row.slice.first-offset_);
    }
    // The exact incoming slot can differ when the producer has already
    // started the next full scene. Slot zero always means no match.
    static const Slice& source(const AnimationFrame& frame,unsigned base,unsigned slot) noexcept {
        if(frame.scene!=base) slot=frame.fromPrevious[slot];
        return frame.rows[slot<=AnimationFrame::maxSlots ? slot : 0];
    }
    // A group can fit the first upload and then lose just its last
    // piece when the next packet is almost full. Either carry every
    // selected member from a single instant or use the whole base pose.
    void completeGroups(const AnimationFeed& feed,size_t& payload,size_t& vertices) {
        if(std::none_of(rows_.begin(),rows_.end(),[&](const Row& r){return feed.cohort[r.slot]!=0;})) return;
        std::array<uint16_t,AnimationFrame::maxSlots+1> first{};
        bool incomplete=false;
        for(unsigned slot=1;slot<feed.cohort.size();++slot) {
            const auto group=feed.cohort[slot];
            if(!group || !feed.selected[slot]) continue;
            auto& sample=first[group];
            const auto id=index_[slot];
            if(!id || (feed.streamed[slot] && !rows_[id-1].slice.vertexBytes)) sample=UINT16_MAX;
            else if(!sample) sample=id;
            else if(sample!=UINT16_MAX) {
                const auto& a=rows_[sample-1];
                const auto& b=rows_[id-1];
                if(a.scene!=b.scene || a.ordinal!=b.ordinal || a.time!=b.time) sample=UINT16_MAX;
            }
            incomplete|=sample==UINT16_MAX;
        }
        if(!incomplete) return;
        rows_.erase(std::remove_if(rows_.begin(),rows_.end(),[&](const Row& r) {
            return first[feed.cohort[r.slot]]==UINT16_MAX;
        }),rows_.end());
        index_.fill(0);incoming_.fill(0);
        payload=vertices=0;
        for(auto& row:rows_) {
            row.slice.first=offset_+UINT(payload);
            row.slice.vertexOffset=vertexOffset_+UINT(vertices);
            payload+=AnimationFrame::rounded(row.slice.bytes);
            vertices+=row.slice.vertexBytes;
            index_[row.slot]=uint16_t(&row-rows_.data()+1);
            if(row.scene==feed.scene+1 && row.ordinal>1)
                incoming_[row.originSlot]=index_[row.slot];
        }
    }
public:
    struct Handoff {
        const good_render::Camera& base;
        const WalkAvatar& player;
        uint64_t start,now;
    };
    struct Binding {
        const Slice* slice{};
        const CameraDelta* camera{};
        uint64_t time{};
        unsigned scene{},ordinal{};
        bool retained{};
        explicit operator bool() const noexcept {return slice!=nullptr;}
    };
    // Without a size it returns whatever there is for that slot.
    static Binding lookup(const AnimationFrame& frame,const CameraDelta& camera,
                          const PoseContinuity* kept,unsigned base,unsigned slot,UINT bytes=0) noexcept {
        if(!slot || slot>AnimationFrame::maxSlots) return {};
        const auto& s=source(frame,base,slot);
        if(s.bytes) {
            if(!s.valid(frame.data.size(),bytes?bytes:s.bytes) || !s.verticesFit(frame.vertices.size())) return {};
            return {&s,&camera,frame.time,frame.scene,frame.ordinal,false};
        }
        if(kept) {
            const auto* row=kept->held(slot);
            if(row && (!bytes || row->slice.bytes==bytes))
                return {&row->slice,&row->camera,row->time,row->scene,row->ordinal,true};
        }
        return {};
    }
    // The bytes behind a binding of lookup().
    static const uint8_t* bytes(const AnimationFrame& frame,const PoseContinuity* kept,const Binding& b,unsigned slot) noexcept {
        return b.retained ? kept->contents(*kept->held(slot)) : frame.data.data()+b.slice->first;
    }
    static const uint8_t* vertices(const AnimationFrame& frame,const PoseContinuity* kept,const Binding& b) noexcept {
        return b.retained ? kept->vertices_.data()+(b.slice->vertexOffset-kept->vertexOffset_) :
                            frame.vertices.data()+b.slice->vertexOffset;
    }
    // Copy only the holes. The incoming packet stays immutable. They join
    // the same DISCARD upload, within the packet's 6 MiB ceiling.
    // Never read back a GPU buffer or retain the previous packet chain.
    static std::shared_ptr<const PoseContinuity> prepare(const AnimationFeed& feed,
            const AnimationFrame& next,const AnimationFrame& old,const CameraDelta& camera,
            const PoseContinuity* previous,const Handoff* handoff=nullptr,
            AnimationFeed::Lane lane=AnimationFeed::Lane::All) {
        // When the incoming frame itself was latched on the previous
        // base, its own omitted rows still need the new camera.
        if(!feed.ready.load(std::memory_order_acquire) ||
           (!next.newerThan(old) && !(handoff && &next==&old)) ||
           next.time<old.time || next.data.size()>=AnimationFrame::maxBytes ||
           (old.scene!=feed.scene && old.scene!=feed.scene+1) ||
           (next.scene!=feed.scene && next.scene!=feed.scene+1)) return {};
        std::shared_ptr<PoseContinuity> out;
        size_t payload=0,vertices=0;
        // Let a verified player group retain its pose before a large
        // unrelated gap consumes the remaining room.
        for(unsigned pass=feed.pieces.empty()?1:0;pass<2;++pass)
        for(unsigned slot=1;slot<=AnimationFrame::maxSlots;++slot) {
            if(!feed.selected[slot] || bool(feed.cohort[slot])!=(pass==0) || !feed.owns(lane,slot) ||
               source(next,feed.scene,slot).bytes) continue;
            const auto& before=source(old,feed.scene,slot);
            Row row;
            if(before.bytes) {
                if(!before.valid(old.data.size(),before.bytes) || !before.verticesFit(old.vertices.size())) continue;
                const unsigned origin=old.scene==feed.scene ? slot : old.fromPrevious[slot];
                if(!origin || origin>AnimationFrame::maxSlots) continue;
                row={before,camera,old.time,old.scene,old.ordinal,slot,origin,old.camera,old.player,old.game};
            } else {
                const auto* carried=previous?previous->held(slot,handoff!=nullptr):nullptr;
                if(!carried) continue;
                row=*carried;
                if(handoff) {
                    if(row.scene!=feed.scene || row.originSlot!=slot || old.fromPrevious[row.slot]!=slot ||
                       !AnimationFrame::locate(row.sourceCamera,row.actor,row.time,handoff->base,
                            handoff->player,handoff->start,handoff->now,row.camera)) continue;
                    row.slot=slot;
                }
            }
            // A live body can refresh beyond two capture intervals. An
            // omitted piece must never inherit that additional lifetime.
            if(row.time>next.time || next.time-row.time>AnimationFrame::bodySpan)continue;
            const auto bytes=AnimationFrame::rounded(row.slice.bytes);
            const auto position=next.data.size()+payload;
            const auto vertexPosition=next.vertices.size()+vertices;
            if(position+bytes>AnimationFrame::maxBytes ||
               vertexPosition+row.slice.vertexBytes>PlayerGeometry::maxBytes) continue;
            if(!out) {
                out=std::make_shared<PoseContinuity>();
                out->offset_=UINT(next.data.size());
                out->vertexOffset_=UINT(next.vertices.size());
            }
            row.slice.first=UINT(position);
            row.slice.vertexOffset=UINT(vertexPosition);
            vertices+=row.slice.vertexBytes;
            out->rows_.push_back(row);
            out->index_[slot]=uint16_t(out->rows_.size());
            if(row.scene==feed.scene+1 && row.ordinal>1)
                out->incoming_[row.originSlot]=out->index_[slot];
            payload+=bytes;
        }
        // A crowd can lose many bindings together. Reserve once so a
        // burst does not repeatedly copy an increasing buffer.
        if(out) {
            if(!feed.pieces.empty()) out->completeGroups(feed,payload,vertices);
            if(out->rows_.empty()) return {};
            out->data_.reserve(payload);
            out->vertices_.reserve(vertices);
            for(const auto& row:out->rows_) {
                const auto& before=source(old,feed.scene,row.slot);
                const auto* src=before.bytes ? old.data.data()+before.first :
                    previous->contents(*previous->held(row.slot,handoff!=nullptr));
                out->data_.insert(out->data_.end(),src,src+AnimationFrame::rounded(row.slice.bytes));
                if(row.slice.vertexBytes) {
                    const auto* geometry=before.bytes ? old.vertices.data()+before.vertexOffset :
                        previous->vertices_.data()+(previous->held(row.slot,handoff!=nullptr)->slice.vertexOffset-
                                                    previous->vertexOffset_);
                    out->vertices_.insert(out->vertices_.end(),geometry,geometry+row.slice.vertexBytes);
                }
            }
        }
        return out;
    }
    unsigned count() const noexcept {return unsigned(rows_.size());}
    UINT bytes() const noexcept {return UINT(data_.size());}
    template<class Visit> void each(Visit&& visit) const {
        for(const auto& row:rows_) visit(row.slot,row.camera,row.actor,row.game);
    }
};
} // namespace vr
