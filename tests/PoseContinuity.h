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
    };
    std::array<uint16_t,AnimationFrame::maxSlots+1> index_{},incoming_{};
    std::vector<Row> rows_;
    std::vector<uint8_t> data_;
    UINT offset_{};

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
    static Binding lookup(const AnimationFrame& frame,const CameraDelta& camera,
                          const PoseContinuity* kept,unsigned base,unsigned slot,UINT bytes) noexcept {
        if(!slot || slot>AnimationFrame::maxSlots) return {};
        const auto& s=source(frame,base,slot);
        if(s.bytes) {
            if(!s.valid(frame.data.size(),bytes)) return {};
            return {&s,&camera,frame.time,frame.scene,frame.ordinal,false};
        }
        if(kept) {
            const auto* row=kept->held(slot);
            if(row && row->slice.bytes==bytes)
                return {&row->slice,&row->camera,row->time,row->scene,row->ordinal,true};
        }
        return {};
    }
    // Copy only the holes. The incoming packet stays immutable. Append
    // these rows to the same DISCARD upload, within its 6 MiB ceiling.
    // Never read back a GPU buffer or retain the previous packet chain.
    static std::shared_ptr<const PoseContinuity> prepare(const AnimationFeed& feed,
            const AnimationFrame& next,const AnimationFrame& old,const CameraDelta& camera,
            const PoseContinuity* previous,const Handoff* handoff=nullptr) {
        // When the incoming frame itself was latched on the previous
        // base, its own omitted rows still need the new camera.
        if(!feed.ready.load(std::memory_order_acquire) ||
           (!next.newerThan(old) && !(handoff && &next==&old)) ||
           next.time<old.time || next.data.size()>=AnimationFrame::maxBytes ||
           (old.scene!=feed.scene && old.scene!=feed.scene+1) ||
           (next.scene!=feed.scene && next.scene!=feed.scene+1)) return {};
        std::shared_ptr<PoseContinuity> out;
        size_t payload=0;
        for(unsigned slot=1;slot<=AnimationFrame::maxSlots;++slot) {
            if(!feed.selected[slot] || source(next,feed.scene,slot).bytes) continue;
            const auto& before=source(old,feed.scene,slot);
            Row row;
            if(before.bytes) {
                if(!before.valid(old.data.size(),before.bytes)) continue;
                const unsigned origin=old.scene==feed.scene ? slot : old.fromPrevious[slot];
                if(!origin || origin>AnimationFrame::maxSlots) continue;
                row={before,camera,old.time,old.scene,old.ordinal,slot,origin,old.camera,old.player};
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
            const auto bytes=AnimationFrame::rounded(row.slice.bytes);
            const auto position=next.data.size()+payload;
            if(position+bytes>AnimationFrame::maxBytes) continue;
            if(!out) {
                out=std::make_shared<PoseContinuity>();
                out->offset_=UINT(next.data.size());
            }
            row.slice.first=UINT(position);
            out->rows_.push_back(row);
            out->index_[slot]=uint16_t(out->rows_.size());
            if(row.scene==feed.scene+1 && row.ordinal>1)
                out->incoming_[row.originSlot]=out->index_[slot];
            payload+=bytes;
        }
        // A crowd can lose many bindings together. Reserve once so a
        // burst does not repeatedly copy an increasing buffer.
        if(out) {
            out->data_.reserve(payload);
            for(const auto& row:out->rows_) {
                const auto& before=source(old,feed.scene,row.slot);
                const auto* src=before.bytes ? old.data.data()+before.first :
                    previous->contents(*previous->held(row.slot,handoff!=nullptr));
                out->data_.insert(out->data_.end(),src,src+AnimationFrame::rounded(row.slice.bytes));
            }
        }
        return out;
    }
    unsigned count() const noexcept {return unsigned(rows_.size());}
    UINT bytes() const noexcept {return UINT(data_.size());}
    void append(void* mapped) const noexcept {
        std::memcpy(static_cast<uint8_t*>(mapped)+offset_,data_.data(),data_.size());
    }
};
} // namespace vr
