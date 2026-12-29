#pragma once
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include "BlockDelta.h"

namespace vr {
// A controlled producer knows *all* writes. The game draw observer does
// not have this contract. Never synthesize a serial from a COM address.
struct SourceRevision {
    uint64_t epoch{},resource{},write{};
    explicit operator bool() const noexcept {return epoch && resource && write;}
};
struct BlockTexture;
struct ResidentKey {
    SourceRevision source;
    UINT level{},width{},height{},tails{};
    DXGI_FORMAT format{};
    bool matches(const ResidentKey& rhs) const noexcept {
        return source.epoch==rhs.source.epoch && source.resource==rhs.source.resource &&
            source.write==rhs.source.write && level==rhs.level && width==rhs.width &&
            height==rhs.height && tails==rhs.tails && format==rhs.format;
    }
};
struct ResidentBinding {
    ResidentKey key;
    std::shared_ptr<BlockTexture> pin;
};
struct ResidentBindings {
    // Ticket-local coordinates, never used as a resource identity.
    std::unordered_map<UINT,ResidentBinding> slots;
};
// One immutable snapshot per acknowledged generation. The test uses a
// single owner for writes. A dispatched packet keeps independent leases,
// so filtering a packet or replacing this table cannot orphan a hit.
struct ResidentFeed {
    uint64_t epoch{},sequence{};
    size_t bytes{};
    std::unordered_map<uint64_t,ResidentBinding> known;
    std::shared_ptr<BlockTexture> find(const ResidentKey& key) const {
        if(!key.source || key.source.epoch!=epoch)return {};
        auto it=known.find(key.source.resource);
        return it!=known.end() && it->second.key.matches(key)?it->second.pin:nullptr;
    }
    // A second view of one resource can always miss. Reusing the first
    // view with another format, resolution or mip selection is forbidden.
    bool offer(const SourceRevision& source,UINT level,const TransientImage& image) const {
        if(!source || source.epoch!=epoch)return false;
        const ResidentKey key{source,level,image.w,image.h,image.tailCount,image.format};
        auto& table=image.blocks->bindings;
        if(!table)table=std::make_shared<ResidentBindings>();
        auto lease=find(key);
        if(!table->slots.emplace(BlockMarks::origin(image),ResidentBinding{key,lease}).second)
            throw std::logic_error("Duplicate block address");
        return bool(lease);
    }
    template<class Views>
    bool acknowledge(uint64_t session,uint64_t number,const Views& views,size_t cap) {
        if(!session || session!=epoch || number<=sequence || views.failures)return false;
        ResidentFeed next;
        next.epoch=session;
        next.sequence=number;
        for(const auto& record:views.tiles) {
            if(!record.image || !record.texture || !record.image->blocks)return false;
            const auto& bindings=record.image->blocks->bindings;
            if(!bindings)continue;
            auto it=bindings->slots.find(BlockMarks::origin(*record.image));
            if(it==bindings->slots.end())continue;
            const auto key=it->second.key;
            if(key.source.epoch!=epoch || (it->second.pin && it->second.pin!=record.texture))return false;
            const size_t size=record.texture->size;
            if(size>cap-next.bytes)continue;
            if(next.known.emplace(key.source.resource,ResidentBinding{key,record.texture}).second)
                next.bytes+=size;
        }
        *this=std::move(next);
        return true;
    }
};
} // namespace vr
