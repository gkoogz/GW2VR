#pragma once
#include "AnimationFrame.h"
#include <algorithm>
#include <vector>

namespace vr {
// Geometry with changing topology must be replaced with its own two
// shader buffers. Never merge rows from two source frames or append a
// second copy of a particle to the world.
struct ParticleFrame {
    static constexpr UINT maxRows=192,maxBytes=2u<<20,maxIndices=6144;
    static constexpr UINT maxConstant=2048;
    static constexpr UINT constantBytes=maxRows*maxConstant*2;
    struct Row {
        uint64_t group{};
        UINT part{},vertex{},index{},count{},vs{},ps{},expected{};
    };
    std::vector<Row> rows;
    std::vector<uint8_t> geometry,constants;
    uint64_t time{},ordinal{};
    unsigned scene{};
    good_render::Camera camera{};
    DrawCamera::Ticket view;
    WalkAvatar player{};
    static UINT align(UINT bytes) noexcept {return (bytes+255u)&~255u;}
    static bool valid(const uint8_t* bytes,UINT n,UINT vertices) noexcept {
        if(!bytes || !n || n%3 || n>maxIndices || !vertices) return false;
        for(unsigned i=0;i<n;++i) {
            uint16_t v{};
            std::memcpy(&v,bytes+2*i,2);
            if(v>=vertices) return false;
        }
        return true;
    }
    bool locate(const good_render::Camera& base,const WalkAvatar& feet,uint64_t start,uint64_t now,
                CameraDelta& out) const noexcept {
        // Sample only at pair selection. The particle readback can
        // complete before the corresponding pose is registered.
        auto source=camera;
        if(view)view->apply(source);
        return ordinal && !rows.empty() && rows.size()<=maxRows &&
               !geometry.empty() && geometry.size()<=maxBytes && !constants.empty() &&
               constants.size()<=constantBytes && !(constants.size()%256) &&
               time<=now && now-time<=100 && AnimationFrame::locate(source,player,time,base,feet,start,now,out);
    }
    void sort() {
        std::sort(rows.begin(),rows.end(),[](const Row& a,const Row& b){
            return a.group==b.group ? a.part<b.part:a.group<b.group;
        });
    }
    // The emitter may have changed vertex and index counts. The number
    // of draws and the order of every material in the group must agree.
    const Row* match(uint64_t group,unsigned count) const noexcept {
        if(!count || count>rows.size()) return nullptr;
        const auto p=std::lower_bound(rows.begin(),rows.end(),group,[](const Row& a,uint64_t b){return a.group<b;});
        if(size_t(rows.end()-p)<count || (p+count!=rows.end() && p[count].group==group)) return nullptr;
        for(unsigned i=0;i<count;++i) if(p[i].group!=group || p[i].part!=i || p[i].expected!=count) return nullptr;
        return &*p;
    }
};
struct ParticleFeed {
    std::shared_ptr<const ParticleFrame> latest;
    void publish(const std::shared_ptr<const ParticleFrame>& next) noexcept {
        const auto last=std::atomic_load(&latest);
        if(next && (!last || (next->ordinal>last->ordinal && next->time>=last->time)))
            std::atomic_store(&latest,next);
    }
};
// Immutable once the full scene has been sealed. A token is carried only
// across consecutive captures with all active game resources still held
// and equal. No game COM object crosses into the headset renderer.
struct ParticleGroup {
    std::shared_ptr<ParticleFeed> feed;
    uint64_t token{};
    unsigned scene{},count{},slot{};
    UINT stride{},vsBytes{},psBytes{};
    bool invalid{};
};
} // namespace vr
