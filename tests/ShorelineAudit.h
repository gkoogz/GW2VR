#pragma once
#include "FakeXR.h"
#include <cmath>
#include <string_view>

namespace vr::audit {
// A closed loop in room space. Keep replayable opaque inputs at the
// starting pose and both extremes without exporting every attachment.
struct Shoreline {
    static constexpr unsigned count=17;
    static fake::Head pose(unsigned i) noexcept {
        const float t=6.28318530718f*float(i%(count-1))/(count-1);
        return {.195f*std::sin(t),-.195f+.044f*std::sin(2*t),
            .28f*std::sin(t),.034f*(std::cos(t)-1.f),.042f*std::sin(2*t)};
    }
    static bool full(unsigned i) noexcept {return i==0 || i==4 || i==12;}
    static bool save(unsigned i,unsigned eye,std::string_view pass) noexcept {
        if(i>=count || eye) return false;
        if(pass=="native-depth" || pass=="recovered" || pass=="refracted-depth") return true;
        return full(i) && (pass=="native" || pass=="reference" ||
                            pass=="reference-depth" || pass=="refracted");
    }
};
}
