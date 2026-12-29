#pragma once
#include <algorithm>
#include <cmath>

namespace vr {
// Compare the same confirmed pose sequence against a second playout clock.
// It never predicts an unseen sample. Only recover idle time after the prior
// blend ended, after publication and within the last displayed pair period.
class PoseArrival {
    double start_{}, span_{}, from_{}, goal_{}, last_{}, credit_{};
public:
    double value(double now) const noexcept {
        const float t=span_>0 && now<start_+span_ ?
            std::clamp(float((now-start_)/span_),0.f,1.f) : 1.f;
        return from_+(goal_-from_)*t;
    }
    void snap(double content) noexcept {
        from_=goal_=content;
        span_=start_=credit_=last_=0;
    }
    // The clock and both content stamps are steady milliseconds.
    void adopt(double content,double now,double publication,double reserve) noexcept {
        const auto oldEnd=start_+span_;
        const auto previous=value(now);
        credit_=0;
        if(span_>0 && last_>0 && now>last_ && now-last_<=66. &&
           publication>=content && publication<=now && now-publication<=66. &&
           oldEnd<=now && std::isfinite(publication)) {
            credit_=std::min(33.,now-std::max({last_,publication,oldEnd}));
        }
        start_=now-credit_;
        from_=previous;
        goal_=content;
        const auto remaining=float(content-previous);
        span_=remaining>0 && reserve>0 ? remaining/std::clamp(remaining/float(reserve),.8f,4.f) : 0.;
    }
    void pair(double now) noexcept {last_=now;}
    double credit() const noexcept {return credit_;}
    double start() const noexcept {return start_;}
};
} // namespace vr
