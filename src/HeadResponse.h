#pragma once

#include <cmath>
#include <cstdint>

namespace vr {
// Some control configurations turn the avatar during free look. Compare
// motion from the same short interval. A continuous stream of small yaw
// corrections must not keep an old camera displacement alive indefinitely.
class FreeLookCheck {
    struct Anchor { uint64_t time{}; float camera{},body{}; };
    Anchor recent_{},next_{},slow_{},proof_{};
    float previous_{};
    uint64_t lastCommand_{};
    bool watching_{};
    static constexpr uint64_t period=125;
    static bool matches(float camera,float body) noexcept {
        return std::abs(camera)>=6.f && std::abs(body)>=8.f && camera*body>0.f;
    }
public:
    float bodyDegrees{};
    bool independent{},ambiguous{};
    void begin(float bodyRadians) noexcept {
        *this={};
        previous_=bodyRadians;
    }
    void sentYaw(uint64_t now,float cameraDegrees) noexcept {
        if(!watching_ || now<lastCommand_ || now-lastCommand_>250)
            recent_=next_=slow_=proof_={now,cameraDegrees,bodyDegrees};
        watching_=true;
        lastCommand_=now;
    }
    bool coupled(uint64_t now,float cameraDegrees,float bodyRadians) noexcept {
        bodyDegrees+=std::remainder(bodyRadians-previous_,6.28318530718f)*57.2957795f;
        previous_=bodyRadians;
        ambiguous=false;
        if(!watching_ || now<lastCommand_ || now-lastCommand_>250) {
            watching_=false;
            return false;
        }
        const Anchor sample{now,cameraDegrees,bodyDegrees};
        // Keep overlapping windows so a turn across an interval boundary
        // is still measured. Do not count separate game and camera turns.
        if(now-next_.time>=period) {
            recent_=next_;
            next_=sample;
        }
        const float yaw=cameraDegrees-recent_.camera,body=bodyDegrees-recent_.body;
        if(now-recent_.time<=2*period && matches(yaw,body)) {
            ambiguous=std::abs(yaw-body)>4.f;
            return true;
        }
        // A slow linked turn may not reach eight degrees within the
        // window. Keep that baseline ONLY while the two angles agree.
        const float slowYaw=cameraDegrees-slow_.camera,slowBody=bodyDegrees-slow_.body;
        if(std::abs(slowYaw-slowBody)>3.f) slow_=sample;
        else if(matches(slowYaw,slowBody)) return true;
        // Evidence for a single recheck after a coincident turn. Count
        // actual yaw travelled without body movement, never a key request.
        if(std::abs(bodyDegrees-proof_.body)>1.f) proof_=sample;
        else if(std::abs(cameraDegrees-proof_.camera)>=15.f) independent=true;
        return false;
    }
};

// Stop-only guard for one physical free-look hold. This neither requests
// movement nor estimates input gain. A moving axis cannot clear its peer.
class HeadResponse {
public:
    static constexpr double limitDeg=12., responseDeg=.4;
    static constexpr uint64_t graceMs=120;

    void reset() noexcept { *this=HeadResponse{}; }

    // Call each active frame, even at rest, before deciding whether to send.
    // Angles are measured, unwrapped camera travel in degrees since reset.
    const char* check(uint64_t nowMs,double yaw,double pitch) noexcept {
        if (failure_) return failure_;
        if (nowMs<lastMs_ || !std::isfinite(yaw) || !std::isfinite(pitch))
            failure_="Camera feedback interrupted.";
        else if (x_.stalled(nowMs,yaw))
            failure_="No measured yaw response.";
        else if (y_.stalled(nowMs,pitch))
            failure_="No measured pitch response.";
        lastMs_=nowMs;
        return failure_;
    }

    // Record only successful sends, using actual counts times sensitivity.
    void sent(uint64_t nowMs,double yawDeg,double pitchDeg) noexcept {
        if (failure_) return;
        if (nowMs<lastMs_ || !std::isfinite(yawDeg) || !std::isfinite(pitchDeg)) {
            failure_="Camera input interrupted.";
            return;
        }
        lastMs_=nowMs;
        x_.add(nowMs,yawDeg);
        y_.add(nowMs,pitchDeg);
    }

private:
    struct Axis {
        double gross{},low{},high{};
        uint64_t crossed{};
        void add(uint64_t nowMs,double deg) noexcept {
            if (gross>=limitDeg) return; // Further sends cannot extend grace.
            gross+=std::abs(deg);
            if (gross>=limitDeg) crossed=nowMs;
        }
        bool stalled(uint64_t nowMs,double measured) noexcept {
            // Ignore movement before the first send. Require a real excursion,
            // rather than integrating tiny feedback jitter as camera travel.
            if (measured<low) low=measured;
            if (measured>high) high=measured;
            if (!gross || high-low>=responseDeg) {
                low=high=measured;
                gross=0.;
            }
            return gross>=limitDeg && nowMs-crossed>=graceMs;
        }
    };
    Axis x_{},y_{};
    uint64_t lastMs_{};
    const char* failure_{};
};
} // namespace vr
