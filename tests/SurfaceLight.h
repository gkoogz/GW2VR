#pragma once
#ifdef GW2VR_MOTION_AUDIT
#include <atomic>
#endif

namespace vr::surface_light {
// In this family the leading pass still decides the coverage of every
// pixel. Its second draw gets the same depth, params, viewport and mask.
// Clear rays either completed or discarded. The only deliberate deferral
// requires carry, which in turn requires positive native depth.
constexpr unsigned set = 1u | 4u | 16u | 256u | 512u | 1024u | 8192u;
constexpr unsigned clear = 2u | 8u | 128u;
static_assert(set==10005 && clear==138); // DENSE_LIGHT, cbuffer Params
constexpr bool fits(unsigned flags,bool opaque) noexcept {
    return (flags & (set|clear|4096u)) == (set | (opaque?4096u:0u));
}

#ifdef GW2VR_MOTION_AUDIT
inline std::atomic<bool> enabled{};
inline std::atomic<unsigned> hits[2]{},ordinary[2]{};
inline void arm(bool active) noexcept {
    enabled=false;
    for(auto& v:hits)v=0;
    for(auto& v:ordinary)v=0;
    enabled=active;
}
inline bool available() noexcept {return enabled.load(std::memory_order_relaxed);}
inline void count(bool opaque,bool chosen) noexcept {
    (chosen?hits:ordinary)[opaque].fetch_add(1,std::memory_order_relaxed);
}
#elif defined(GW2VR_TEST_SPARSE_LIGHT) || defined(GW2VR_TEST_DENSE_LIGHT)
inline bool enabled{};
inline bool available() noexcept {return enabled;}
inline unsigned hits[2]{},ordinary[2]{};
inline void count(bool opaque,bool chosen) noexcept {++(chosen?hits:ordinary)[opaque];}
#else
inline constexpr bool available() noexcept {return false;}
inline void count(bool,bool) noexcept {}
#endif
}
