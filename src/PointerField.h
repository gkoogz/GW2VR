#pragma once
#include <algorithm>
#include <cmath>
namespace vr {
// A small, monotone change of coordinates within a single client area.
// The middle moves one-for-one with the mouse. The end zones taper the
// shift to zero: both endpoints remain reachable on every camera pose.
// Both the rendering path and the window queue round to this same pixel.
struct PointerField {
    float x{},y{};
    static float apply(float u,float bias) noexcept {
        if(!bias || !(u>0 && u<1)) return u;
        const float a=std::abs(bias);
        const float b=bias>0?u:1-u;
        const float weight=std::min({1.f,b/(.065f+.53f*a),(1-b)/(.052f+1.29f*a)});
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
        const float left=b-.53f*amount,right=1-b-1.29f*amount;
        const float value=left>0 && right>0 ?
            std::min(limit,std::max({amount,.065f*amount/left,.052f*amount/right})):limit;
        return std::copysign(value,desired-u);
    }
};
} // namespace vr
