#pragma once
#include <algorithm>
#include <cmath>

namespace vr {
// PostRender belongs to the desktop game. The first observation of
// each completed stereo window is a boundary on that thread. Its time
// can lag the headset boundary, so measure elapsed time independently.
// No cross-thread reads of mutable state or per-frame logging.
class GamePostTiming {
public:
    struct Report {
        unsigned intervals{},gaps100{},gaps200{};
        double elapsed{},longest{};
    };
private:
    unsigned serial_{};
    double start_{},last_{};
    Report current_{};
public:
    Report observe(unsigned serial,double now) noexcept {
        if(!serial || !std::isfinite(now)) {
            *this={};
            return {};
        }
        Report ready{};
        if(serial_ && now>=last_ && (serial==serial_ || serial==serial_+1)) {
            const auto gap=now-last_;
            ++current_.intervals;
            current_.gaps100+=gap>=100;
            current_.gaps200+=gap>=200;
            current_.longest=std::max(current_.longest,gap);
            last_=now;
            if(serial==serial_)return {};
            if(now>start_) {
                ready=current_;
                ready.elapsed=now-start_;
            }
        }
        // Skip the first partial window, any discontinuity or a missing
        // report. This event starts the next independent interval.
        current_={};start_=last_=now;serial_=serial;
        return ready;
    }
};
} // namespace vr
