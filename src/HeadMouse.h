#pragma once

#include "HeadSample.h"
#include <cmath>
#include <cstdint>

namespace vr {
// Pure, single-consumer mapping from successive recentered headset angles
// to relative mouse counts. The caller supplies time on the stamp clock.
// No camera feedback, velocity extrapolation or scheduling is involved.
class HeadMouse {
public:
    struct Motion {
        int dx{}, dy{};
        const char* failure{};
    };
    static constexpr int maxCounts=64;
    static constexpr double maxDeltaDeg=20.;
    static constexpr uint64_t maxAgeMs=85, maxGapMs=125;

    // Enabling or resuming always takes a new neutral sample first.
    void reset() noexcept { *this=HeadMouse{}; }
    void pause() noexcept { stop("Head input paused"); }
    bool paused() const noexcept { return failure_!=nullptr; }

    // Positive sensitivities in degrees per mouse count. OpenXR yaw and
    // pitch are positive left and up. Mouse X/Y are positive right/down.
    Motion update(const HeadPoseSample& h, uint64_t nowMs, double degPerCountX,
                  double degPerCountY, bool invertY=false) noexcept {
        if (paused()) return {0,0,failure_};
        if (!calibrated(degPerCountX) || !calibrated(degPerCountY))
            return stop("Invalid mouse sensitivity");
        if (!valid(h)) return stop("Head tracking unavailable");
        if (nowMs<h.stamp || nowMs-h.stamp>maxAgeMs)
            return stop("Head sample expired");
        if (primed_) {
            if (h.epoch!=previous_.epoch) return stop("Head tracking recentered");
            if (nowMs<lastRead_ || nowMs-lastRead_>maxGapMs || h.stamp<previous_.stamp ||
                h.stamp-previous_.stamp>maxGapMs || h.sequence<previous_.sequence)
                return stop("Head sampling interrupted");
            if (h.sequence==previous_.sequence &&
                (h.stamp!=previous_.stamp || h.yaw!=previous_.yaw || h.pitch!=previous_.pitch))
                return stop("Head sample changed without a new sequence");
        }
        lastRead_=nowMs;
        if (!primed_ || degPerCountX!=xScale_ || degPerCountY!=yScale_ || invertY!=invert_) {
            xScale_=degPerCountX;
            yScale_=degPerCountY;
            invert_=invertY;
            xFraction_=yFraction_=0.;
            previous_=h;
            primed_=true;
            return {};
        }
        if (h.sequence==previous_.sequence) return {};

        const double yaw=std::remainder(double(h.yaw)-previous_.yaw,2.*pi)*degrees;
        const double pitch=(double(h.pitch)-previous_.pitch)*degrees;
        if (std::hypot(yaw,pitch)>maxDeltaDeg) return stop("Head rotation jumped");
        previous_=h;
        return {counts(-yaw,xScale_,xFraction_),
                counts(invert_ ? pitch : -pitch,yScale_,yFraction_),nullptr};
    }

private:
    static constexpr double pi=3.14159265358979323846, degrees=180./pi;
    HeadPoseSample previous_{};
    uint64_t lastRead_{};
    double xScale_{}, yScale_{}, xFraction_{}, yFraction_{};
    bool primed_{}, invert_{};
    const char* failure_{};

    static bool calibrated(double sensitivity) noexcept {
        return sensitivity>0. && std::isfinite(sensitivity);
    }
    static bool valid(const HeadPoseSample& h) noexcept {
        if (!h.valid || !h.sequence || !(std::abs(h.yaw)<=pi+1.e-6) || !(std::abs(h.pitch)<pi/2))
            return false;
        double norm=0.;
        for (float q:h.orientation) norm+=double(q)*q;
        return std::abs(norm-1.)<.005;
    }
    static int counts(double angle,double scale,double& fraction) noexcept {
        // A half-count remainder must never move a stationary axis.
        if (!angle) return 0;
        const double exact=angle/scale+fraction;
        // Bound before integer conversion. Discard clipped movement so
        // stopping the head never sends delayed compensation.
        if (std::abs(exact)>=maxCounts) {
            fraction=0.;
            return exact>0. ? maxCounts : -maxCounts;
        }
        const int rounded=int(std::round(exact));
        fraction=exact-rounded;
        return rounded;
    }
    Motion stop(const char* why) noexcept {
        reset();
        failure_=why;
        return {0,0,why};
    }
};
} // namespace vr
