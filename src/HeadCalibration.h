#pragma once
#include <cmath>
#include <cstdint>

namespace vr {
// A gain estimate belongs to the most recent, normally released hold.
// Accept only settled feedback. Small head tremors may still produce counts.
struct HeadCalibration {
    struct Result { float x{},y{}; };
    static constexpr uint64_t settleMs=200;
    int64_t dx{},dy{};
    float yaw{},pitch{};
    unsigned packets{};

    void sent(int x,int y) {
        dx+=x;dy+=y;++packets;
    }
    // Degrees the camera turned in ticks the drive left out as not its own
    // (still running on as the hold began): no answer to our counts.
    void stray(float yawDeg,float pitchDeg) {strayYaw+=yawDeg;strayPitch+=pitchDeg;}
    bool answered() const {return std::abs(yaw-strayYaw)>.18f || std::abs(pitch-strayPitch)>.18f;}
    void measure(uint64_t now,float yawDeg,float pitchDeg,float gainX,float gainY) {
        yaw=yawDeg; pitch=pitchDeg;
        if(!packets || !started || now<since ||
           std::abs(yaw-baseYaw)>1.f || std::abs(pitch-basePitch)>1.f ||
           std::abs(double(dx-baseX)*gainX)>1. || std::abs(double(dy-baseY)*gainY)>1.) {
            baseYaw=yaw; basePitch=pitch;
            baseX=dx; baseY=dy;
            since=now; started=packets!=0;
        }
        measuredX=dx; measuredY=dy; scaleX=gainX; scaleY=gainY;
        last=now;
    }
    Result release(uint64_t now,bool invert) const {
        if(!started || now<last || now-last>125 || last-since<settleMs ||
           std::abs(double(dx-measuredX)*scaleX)>1. ||
           std::abs(double(dy-measuredY)*scaleY)>1.) return {};
        auto gain=[](float degrees,int64_t counts,float minimum) {
            const double g=counts ? degrees/double(counts) : 0.;
            return std::abs(degrees)>=minimum && g>=.02 && g<=.5 ? float(g) : 0.f;
        };
        return {gain(-yaw,measuredX,25.f),gain(invert ? pitch : -pitch,measuredY,12.f)};
    }
private:
    bool started{};
    float strayYaw{},strayPitch{};
    uint64_t since{},last{};
    float baseYaw{},basePitch{},scaleX{},scaleY{};
    int64_t baseX{},baseY{},measuredX{},measuredY{};
};
} // namespace vr
