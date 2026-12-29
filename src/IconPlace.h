#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>

struct HWND__;
namespace vr {
struct IconRect {
    float x{},y{},w{},h{};
    explicit operator bool() const {return w>0 && h>0;}
    float right() const {return x+w;}
    float bottom() const {return y+h;}
};
struct IconInput {
    float width{},height{}; // game window
    float scale=1;          // GW2 interface size times monitor scaling
    bool other{};           // another add-on host shows its bar
    IconRect bar{};         // where that bar is, if known
    unsigned place{},slots=11;
    float x{},y{};          // custom place in pixels at scale 1
};
// Measured at 2560 x 1440 with interface size Large (scale 1.11): the bar of
// the other host stands at 0,33 and is 38 pixels square. That is the free
// line under the game's own menu icons. The icon row itself changes with
// the account and with game updates, so it is only used on request.
inline IconRect placeIcon(const IconInput& in) {
    const float scale=std::isfinite(in.scale) ? std::clamp(in.scale,.5f,4.f) : 1.f;
    float side=std::round(34.2f*scale);
    IconRect r{0,std::floor(30.f*scale),side,side};
    if(in.place==1) {
        side=std::round(30.f*scale);
        r={std::round(in.slots*30.f*scale),0,side,side};
    } else if(in.place==2) {
        r.x=std::round(in.x*scale);
        r.y=std::round(in.y*scale);
    } else if(in.other) {
        const auto bar=in.bar ? in.bar : r;
        side=std::max(12.f,std::min(bar.w,bar.h));
        r={bar.right(),bar.y,side,side};
        // At the right edge there is only room on the other side.
        if(r.right()>in.width) r.x=bar.x-side;
    }
    r.x=std::clamp(r.x,0.f,std::max(0.f,in.width-r.w));
    r.y=std::clamp(r.y,0.f,std::max(0.f,in.height-r.h));
    return r;
}
// Position and size of one window from an ImGui ini file.
IconRect iniWindow(const std::string& ini,const char* name);

// Finds the bar of another add-on host in this game process. Its files are
// only read. When it shares our ImGui, the caller already knows the place.
class BarFinder {
    uint64_t next_{};
    std::filesystem::file_time_type stamp_{};
    bool present_{};
    IconRect bar_{};
public:
    void update(uint64_t now,const std::filesystem::path& addons);
    bool present() const {return present_;}
    const IconRect& bar() const {return bar_;}
};
// The window's DPI describes the monitor. Only GW2's own DPI option
// determines whether the quick-access bar follows that scaling.
class GameDpi {
    uint64_t next_{};
    std::filesystem::file_time_type stamp_{};
    bool follows_{};
public:
    void observe(const std::string& xml) noexcept;
    float scale(unsigned dpi) const noexcept {return follows_ && dpi>96 ? float(dpi)/96.f : 1.f;}
    float sample(HWND__* window,uint64_t now) noexcept;
};
} // namespace vr
