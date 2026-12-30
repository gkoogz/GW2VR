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

// The extra lane helps when the game can feed the renderer and it
// would otherwise redraw the same scene. Measure game posts independently
// of headset submissions. Only release the spacing limit. Ownership,
// visibility, map and memory checks still apply to both lanes.
class SceneOpportunity {
    GamePostTiming posts_;
    double last_{};
    unsigned serial_{};
    bool open_{};
    bool phase_{};
public:
    // Recover lost fractions of the capture period only in a steady, fast
    // session. Slow producers still benefit from two lanes at ordinary pace.
    bool canRecover() const noexcept {return open_ && phase_;}
    template<class Head>
    bool observe(double now,bool live,float period,const Head& head,bool wider=false,bool demand=false) noexcept {
        // With deliberate redraw suppression the pair rate reflects the
        // previous admission limit. Don't use that rate to permanently
        // deny the very frame that could raise it. Keep a safety floor.
        if(!live || !head.active || head.failed || head.ease || !head.serial ||
           !(period>=4 && period<=50 && head.shown*period>=950 && head.world>=(demand?16:24)) ||
           !std::isfinite(now)) {
            *this={};
            return false;
        }
        if(now<last_ || now-last_>=100 || (head.serial!=serial_ && head.serial!=serial_+1)) *this={};
        const bool healthy=period>=10 && period<=17 && head.world>=38;
        if(!healthy || now-last_>=50)phase_=false;
        last_=now;
        serial_=head.serial;
        const auto game=posts_.observe(serial_,now);
        if(game.elapsed>0 && (game.elapsed<1500 || game.elapsed>2500)) {
            // A stall can leave only a fraction of the two-second report.
            // Wait for a complete interval before spending more time here.
            open_=phase_=false;
        } else if(game.elapsed>0) {
            const double hz=1000*game.intervals/game.elapsed;
            // Begin after a clean window with enough headroom for the
            // extra recording work. Back off below 30 game frames per
            // second, or when the producer already outruns two lanes.
            const double minimum=wider?(open_?24.:28.):(open_?30.:36.);
            const double ratio=demand?(open_?2.65:2.4):(open_?2.:1.8);
            open_=hz>=minimum && hz<ratio*head.world && !game.gaps100;
            phase_=open_ && healthy && game.longest<50 && hz>=(phase_?54.:58.);
        }
        return open_;
    }
};
} // namespace vr
