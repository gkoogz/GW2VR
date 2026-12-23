#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace vr {
// The source camera's axial depth on the original aim point. A signed
// value distinguishes a ray at infinity from an ordinary, unpinned pick.
// Only the original target's own pixel is allowed to carry this depth.
struct PointerContact {
    float x{},y{},z{};
    float at(int px,int py,int width,int height) const noexcept {
        return z && x>=0 && y>=0 && x<1 && y<1 &&
               int(x*width)==px && int(y*height)==py ? z : 0;
    }
};

// The hand and its two projected axes. The cursor reaches its limit
// at the edge of the physical client, which can be in the middle of
// the game image after a turn. The axes are source clip increments
// per unit of normalized hand travel, divided by the contact's w.
enum class PointerRoute : unsigned char { FromOverlay,World,Panel };
struct PointerGrid {
    float x{-1},y{-1};
    float across[3]{2,0,0},down[3]{0,-2,0};
    int width{},height{};
    unsigned presses{};
    uint64_t epoch{};
    float inverseMetres{};
    bool orbit{};
    PointerRoute route{};
    uint64_t travel{}; // relative-device movement sequence, never a coordinate
    uint64_t steering{}; // right grip sequence and held bit
    explicit operator bool() const noexcept {
        return x>=0 && x<1 && y>=0 && y<1 && width>0 && height>0;
    }
};

// A small, monotone change of coordinates within a single client area.
// The middle moves one-for-one with the mouse. The end zones taper the
// shift to zero: both endpoints remain reachable on every camera pose.
// Both the rendering path and the window queue round to this same pixel.
struct PointerField {
    float x{},y{};
    float sourceX{},sourceY{};
    // Limit the maximum gain at the expanding edge to less than 3.
    // A gentler taper on the compressed side keeps off-centre targets
    // reachable while retaining a positive slope at both endpoints.
    static constexpr float expand=.006f,expandRate=.60f;
    static constexpr float compress=.004f,compressRate=1.01f;
    static constexpr float maxShift=.50f;
    static float apply(float u,float bias) noexcept {
        if(!bias || !(u>0 && u<1)) return u;
        const float a=std::abs(bias);
        const float b=bias>0?u:1-u;
        const float weight=std::min({1.f,b/(expand+expandRate*a),(1-b)/(compress+compressRate*a)});
        return u+bias*weight;
    }
    static int pixel(int p,int size,float bias) noexcept {
        if(p<=0 || p>=size-1 || !bias || !std::isfinite(bias)) return p;
        return std::clamp(int(apply((float(p)+.5f)/size,bias)*size),0,size-1);
    }
    static float shift(float u,float desired,float limit) noexcept {
        // The three linear regions in apply() can be inverted directly.
        if(!(u>0 && u<1 && std::isfinite(desired))) return 0;
        const float amount=std::abs(desired-u), b=desired>u?u:1-u;
        const float left=b-expandRate*amount,right=1-b-compressRate*amount;
        const float value=left>0 && right>0 ?
            std::min(limit,std::max({amount,expand*amount/left,compress*amount/right})):limit;
        return std::copysign(value,desired-u);
    }
    // A tapered edge can need a large coefficient for a small correction.
    // Carry the displacement visible at the previous mouse sample, never
    // the latent gain. Keep the original taper when moving nearer an edge.
    // Used by both the input queue and renderer, including before readback.
    static float transfer(float bias,float from,float to) noexcept {
        if(!bias || from==to || !(from>0 && from<1)) return bias;
        const float delta=apply(from,bias)-from;
        if(std::abs(apply(to,bias)-to)<=std::abs(delta)+1e-7f) return bias;
        return shift(to,to+delta,std::abs(bias));
    }
    PointerField at(float u,float v) const noexcept {
        return {transfer(x,sourceX,u),transfer(y,sourceY,v),u,v};
    }
};
} // namespace vr
