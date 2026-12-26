#pragma once
// Desk rig only. The renderer already knows all these sizes. No GPU commands,
// resource lookups, waits, allocations or atomics in the per-copy path.
#include <cstdint>
#ifdef GW2VR_RIG
#include "LiveSwitch.h"
#include <array>
#include <cstdio>
#include <string>
#endif

namespace vr::copies {
enum Family : unsigned { constants,geometry,streams,materials,colour,depth,lighting,particles,Count };
#ifdef GW2VR_RIG
inline LiveSwitch enabled{"copy-census",false};
struct Load {
    uint64_t calls{},bytes{},surfaceCalls{},surfaceBytes{};
    void merge(const Load& b) noexcept {
        calls+=b.calls;bytes+=b.bytes;surfaceCalls+=b.surfaceCalls;surfaceBytes+=b.surfaceBytes;
    }
};
using Bins=std::array<Load,Count>;
struct Picture {
    Bins bins{};
    bool active{},surface{};
};
inline thread_local Picture current;
inline void begin() noexcept {
    current={};
    current.active=enabled.on();
}
inline Picture close() noexcept {
    const auto result=current;
    current={};
    return result;
}
inline void add(Family family,uint64_t bytes) noexcept {
    if(!current.active) return;
    auto& v=current.bins[family];
    v.bytes+=bytes;++v.calls;
    if(current.surface) {v.surfaceBytes+=bytes;++v.surfaceCalls;}
}

// Only include pictures with valid D3D timestamps at both boundaries. This
// is nominal source payload, independent of staging padding or driver traffic.
class Summary {
    struct Group {
        unsigned frames{};
        double ms{};
        Bins bins{};
    };
    std::array<Group,2> groups_{};
public:
    void include(const Picture& p,int kind,double surfaceMs) noexcept {
        if(!p.active || (kind!=0 && kind!=1) || !(surfaceMs>=0)) return;
        auto& g=groups_[kind];
        ++g.frames;g.ms+=surfaceMs;
        for(unsigned i=0;i<Count;++i) g.bins[i].merge(p.bins[i]);
    }
    std::string take(unsigned serial,unsigned kind) {
        if(kind>=groups_.size())return {};
        auto& g=groups_[kind];
        if(!g.frames) return {};
        static const char* names[Count]={"constants","geometry","streams","materials","colour","depth","lighting","particles"};
        char part[144];
        std::snprintf(part,sizeof part,"Capture copies %u. %s x%u, surface span %.3f ms.",
                      serial,kind?"full":"captured",g.frames,g.ms/g.frames);
        std::string text=part;
        for(unsigned i=0;i<Count;++i) {
            const auto& v=g.bins[i];
            if(!v.calls) continue;
            std::snprintf(part,sizeof part," %s %llu/%llu/%llu/%llu",names[i],v.calls,v.bytes,v.surfaceCalls,v.surfaceBytes);
            text+=part;
        }
        g={};
        return text;
    }
};
#else
inline constexpr void add(Family,uint64_t) noexcept {}
#endif
}
