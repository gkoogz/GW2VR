#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace vr {
// The hook stamps a packet after GW2 selected the view for that packet.
// A full update can pass between those events. Estimate only the missing
// interval, keeping XR prediction time on its own clock. No pose from
// this history is ever used as the user's orientation or desk heading.
struct SceneClock {
    struct Sample {
        uint64_t at{};
        float yaw{},pitch{};
    };
    // Up to 320 ms of game updates even at 300 fps.
    std::array<Sample,96> ring{};
    unsigned next{},matches{};
    uint64_t receipt{},confirmed{};
    double estimate{};

    void record(uint64_t now,double yaw,double pitch) noexcept {
        ring[next]={now,float(yaw),float(pitch)};
        next=(next+1)%unsigned(ring.size());
    }
    double offset(uint64_t now,Sample packet) noexcept {
        if(confirmed && (now<confirmed || now-confirmed>450)) {
            matches=0;
            estimate=0;
            confirmed=0;
        }
        if(packet.at>receipt && packet.at<=now && now-packet.at<=250 &&
           std::isfinite(packet.yaw) && std::isfinite(packet.pitch)) {
            receipt=packet.at;
            uint64_t mark=0;
            // Only an unambiguous moving-camera sample can teach delay.
            // A stopped camera or a turn back over the same heading should
            // not turn the longest possible wait into a new measurement.
            for(const auto& s:ring) {
                if(!s.at || s.at>now || s.at+75<receipt || s.at>receipt+16) continue;
                constexpr double tolerance=.00040; // 0.023 degrees
                if(!(std::abs(s.pitch-packet.pitch)<tolerance &&
                     std::abs(std::remainder(double(s.yaw)-packet.yaw,6.28318530718))<tolerance)) continue;
                if(mark && mark!=s.at) {mark=0;break;}
                mark=s.at;
            }
            if(mark) {
                const double lag=mark>=receipt ? 0. : .001*double(receipt-mark);
                // Coarse millisecond clocks can jump by an entire display
                // interval. Require repeated agreement before using the fit.
                estimate+= (lag-estimate)/std::min(8u,matches+1);
                matches=std::min(matches+1,8u);
                confirmed=now;
            }
        }
        if(matches<3) return 0;
        const double fade=std::min(1.,double(450-(now-confirmed))/200.);
        return fade*std::min(estimate,.045)*std::min(1.,.25*(matches-2));
    }
};
} // namespace vr
