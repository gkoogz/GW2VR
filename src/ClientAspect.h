#pragma once
#include <cstdint>
#include <algorithm>

namespace vr {
// The dimensions GW2 uses for layout also determine which draws it submits.
// Request a real client area. No rescaling or special cases in HUD picking.
struct ClientAspect {
    static constexpr const char* labels[]={"Match game","16:9","16:10","3:2","4:3","5:4","1:1"};
    static constexpr unsigned count=sizeof(labels)/sizeof(*labels);
    static constexpr unsigned square=count-1;
    static constexpr unsigned valid(unsigned n) noexcept { return n<count ? n : 0; }
    struct Box {
        int x{},y{},width{},height{};
        constexpr bool full(int w,int h) const noexcept {return width==w && height==h;}
    };
    static constexpr Box fit(unsigned choice,int w,int h) noexcept {
        if(w<=0 || h<=0) return {};
        if(!valid(choice)) return {0,0,w,h};
        constexpr int ratios[][2]={{1,1},{16,9},{16,10},{3,2},{4,3},{5,4},{1,1}};
        static_assert(sizeof(ratios)/sizeof(*ratios)==count);
        const auto [a,b]=ratios[choice];
        // Round to the nearest pixel instead of losing rows on displays
        // that aren't an exact multiple of the denominator.
        const auto targetWidth=(int64_t(h)*a+b/2)/b;
        const auto targetHeight=(int64_t(w)*b+a/2)/a;
        if(targetWidth==w || targetHeight==h)return {0,0,w,h};
        const int x=int(std::min<int64_t>(w,targetWidth));
        const int y=int(std::min<int64_t>(h,targetHeight));
        return {(w-x)/2,(h-y)/2,x,y};
    }
    // A perfectly square game target can be treated as an offscreen
    // image. In a live zone both world and interface callbacks went silent.
    // Add one column on each side, or omit two rows on a narrow display.
    // Keep the centre, vertical resolution and pixel aspect where possible.
    static constexpr Box native(unsigned choice,int w,int h) noexcept {
        if(choice!=square || w<=2 || h<=2)return fit(choice,w,h);
        const int y=std::min(w-2,h);
        const int x=y+2;
        return {(w-x)/2,(h-y)/2,x,y};
    }
    enum class State : unsigned { Original, Waiting, Applied, NeedsWindow, Refused };
};
} // namespace vr
