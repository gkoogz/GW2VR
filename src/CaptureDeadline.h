#pragma once
#include <algorithm>
#include <cmath>

namespace vr {
// Preserve the requested average when the producer can only start on
// game frames. Capture permission is still decided by Control and the
// lane owner. This clock never creates or queues a capture request.
class CaptureDeadline {
    double deadline_{},last_{};
public:
    static constexpr double period=1000./60.;
    void clear() noexcept {*this={};}
    bool due(double now) const noexcept {
        return deadline_>0 && now>=deadline_ && std::isfinite(now);
    }
    bool active(double now) const noexcept {return deadline_>0 && now>=last_ && now-last_<4*period;}
    void started(double now) noexcept {
        if(!(now>0 && std::isfinite(now))) {clear();return;}
        // Recover only the fraction of the previous interval lost to
        // game-frame quantization. Never build a backlog. After a cut,
        // a manual request or a long stall, start with a full interval.
        const double late=now-deadline_;
        const double credit=last_>0 && now>last_ && late>=0 && late<period
            ? std::min(.45*period,late) : 0.;
        last_=now;deadline_=now+period-credit;
    }
};
} // namespace vr
