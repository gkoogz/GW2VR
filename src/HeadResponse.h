#pragma once

#include <cmath>
#include <cstdint>

namespace vr {
// Some control configurations turn the avatar during free look. Compare
// motion from the same short interval. A continuous stream of small yaw
// corrections must not keep an old camera displacement alive indefinitely.
class FreeLookCheck {
public:
    struct Motion {
        uint64_t ms{};
        float camera{},body{},hand{};
        // A right drag is supposed to turn both the avatar and the camera.
        // Only subtract the signed component requested by the hand, and
        // only where both measurements actually went that way. A stationary
        // button, a left drag or a turn in the other direction earns nothing.
        bool linked() const noexcept {
            if(camera*body<=0.f) return false;
            const float shared=body*hand>0.f ? std::abs(hand) : 0.f;
            return std::abs(camera)-shared>=6.f && std::abs(body)-shared>=8.f;
        }
    } warning;
private:
    struct Anchor {
        uint64_t time{};
        float camera{},body{};
        double hand{};
        Motion since(const Anchor& a) const noexcept {
            return {time-a.time,camera-a.camera,body-a.body,float(hand-a.hand)};
        }
    };
    Anchor recent_{},next_{},slow_{},proof_{};
    float previous_{};
    uint64_t lastCommand_{};
    bool watching_{},shortWindow_{};
    static constexpr uint64_t period=125;
public:
    bool shortWindow() const noexcept {return shortWindow_;}
    float bodyDegrees{};
    bool independent{},ambiguous{};
    void begin(float bodyRadians) noexcept {
        *this={};
        previous_=bodyRadians;
    }
    void sentYaw(uint64_t now,float cameraDegrees,double hand=0) noexcept {
        if(!watching_ || now<lastCommand_ || now-lastCommand_>250)
            recent_=next_=slow_=proof_={now,cameraDegrees,bodyDegrees,hand};
        watching_=true;
        lastCommand_=now;
    }
    bool coupled(uint64_t now,float cameraDegrees,float bodyRadians,double hand=0) noexcept {
        bodyDegrees+=std::remainder(bodyRadians-previous_,6.28318530718f)*57.2957795f;
        previous_=bodyRadians;
        ambiguous=shortWindow_=false;
        if(!watching_ || now<lastCommand_ || now-lastCommand_>250) {
            watching_=false;
            return false;
        }
        const Anchor sample{now,cameraDegrees,bodyDegrees,hand};
        // Keep overlapping windows so a turn across an interval boundary
        // is still measured. Do not count separate game and camera turns.
        if(now-next_.time>=period) {
            recent_=next_;
            next_=sample;
        }
        const auto quick=sample.since(recent_);
        if(quick.ms<=2*period && quick.linked()) {
            warning=quick;
            shortWindow_=true;
            ambiguous=std::abs(quick.camera-quick.body)>4.f;
            return true;
        }
        // A slow linked turn may not reach eight degrees within the
        // window. Keep that baseline ONLY while the two angles agree.
        const auto slow=sample.since(slow_);
        if(std::abs(slow.camera-slow.body)>3.f) slow_=sample;
        else if(slow.linked()) {warning=slow;return true;}
        // Evidence for a single recheck after a coincident turn. Count
        // actual yaw travelled without body movement, never a key request.
        if(std::abs(bodyDegrees-proof_.body)>1.f || std::abs(hand-proof_.hand)>1.) proof_=sample;
        else if(std::abs(cameraDegrees-proof_.camera)>=15.f) independent=true;
        return false;
    }
};

// A changing body heading can agree briefly with a head turn by chance.
// In particular a mount turns in steps, even with the camera looking away.
// Stop on every warning. A single short comparison under those conditions
// warrants one normal reacquisition, not an immediate permanent lockout.
// A clock can end the quiet period but can NEVER renew the retry.
class FreeLookRecovery {
    enum class State { Normal, Verifying, Stopped } state_{};
    uint64_t quietUntil_{};
public:
    bool stopped() const noexcept {return state_==State::Stopped;}
    bool verifying() const noexcept {return state_==State::Verifying;}
    bool quiet(uint64_t now) const noexcept {return now<quietUntil_;}
    uint64_t until() const noexcept {return quietUntil_;}
    void nativeProof() noexcept {
        // A real left drag gets one opportunity when the player releases.
        state_=State::Verifying;
    }
    void measured(const FreeLookCheck& check) noexcept {
        if(verifying() && check.independent) state_=State::Normal;
    }
    bool pause(uint64_t now,const FreeLookCheck& check,bool mounted) noexcept {
        if(state_==State::Normal &&
           (check.independent || check.ambiguous || (mounted && check.shortWindow()))) {
            state_=State::Verifying;
            quietUntil_=now+200;
            return true;
        }
        state_=State::Stopped;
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
