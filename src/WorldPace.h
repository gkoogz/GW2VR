#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace vr {
// When the world thread may start its next pair. The time between the first
// and the last GPU stamp of a pair also holds whatever the game and the
// headset thread drew in between, so that span says how long the pair took,
// not what it cost. Counting the whole span against the world's share of the
// GPU halved its rate again while the game was busy: 25 ms measured, 11 ms
// of its own, one pair every 50 ms. The cheapest run of each stage over the
// same timed pairs is close to the pair's own work.
class WorldPace {
    float own_=1; // the pair's own work as a part of its measured span
public:
    static constexpr float share=.5f; // of the GPU at most, for a steady picture and the game
    static constexpr float least=.4f; // never trust the cheapest runs further than this
    // Mean and cheapest ms per stage of one window of timed pairs.
    template<class Parts>
    void window(const Parts& parts) noexcept {
        float mean=0,quiet=0;
        if(parts.pairs<8)return;
        // ms[] already includes the zeros on pairs that reused a stage.
        // Give its cheapest run the same weight. Missing counts keep the
        // conservative full charge. Easing above the budget stays intact.
        for(unsigned i=0;i<Parts::limit;++i) {
            mean+=parts.ms[i];
            const auto seen=parts.runs[i];
            const float weight=seen && seen<parts.pairs ? float(seen)/float(parts.pairs):1.f;
            quiet+=parts.quiet[i]*weight;
        }
        if(!(mean>0) || !(quiet>0) || !std::isfinite(mean) || !std::isfinite(quiet))return;
        own_=.5f*own_+.5f*std::clamp(quiet/mean,least,1.f);
    }
    // If a complete scene is waiting, let it use spare time at the end
    // of this interval. Charge the same GPU budget. Startup, missing
    // timing samples and any missed display deadlines keep the full gap.
    float readyInterval(float spanMs,float refreshMs,unsigned ease,bool oneRefresh=false) const noexcept {
        const float ordinary=interval(spanMs,refreshMs,ease);
        if(ease || !(spanMs>0) || own_>=1)return ordinary;
        const float floor=oneRefresh ? refreshMs : 1.25f*refreshMs;
        return std::min(ordinary,std::max(floor,spanMs*own_/share));
    }
    // A waking builder is a reason to check the request and GPU again,
    // never permission to draw. The ordinary deadline still wins even
    // when the builder is late. Don't poll the future outside this gap.
    enum class Turn { Idle, Builder, Draw };
    template<class Ready>
    static Turn turn(double now,double first,double due,bool available,bool early,Ready ready) {
        if(!available)return Turn::Idle;
        if(now>=due)return Turn::Draw;
        if(!early || !(now>=first))return Turn::Idle;
        return ready()?Turn::Draw:Turn::Builder;
    }
    void reset() noexcept {own_=1;}
    float own() const noexcept {return own_;}
    // Ordinary spacing from the start of one pair to the next in ms.
    // Aim for every second refresh, later while the headset thread
    // misses refreshes. While it misses, the room is given back: at full
    // easing the whole span counts again, as it did before this class, so
    // the world never takes more of the GPU than it did where the headset
    // is already short.
    float interval(float spanMs,float refreshMs,unsigned ease) const noexcept {
        const float own=own_+(1-own_)*float(std::min(ease,2u))*.5f;
        return std::max(float(2+ease)*refreshMs-1.5f,std::min(spanMs*own/share,100.f));
    }
    // A comparison policy. The world still pays for the calibrated
    // work and each missed-deadline level buys the display another
    // refresh. Avoid counting the game's work twice when both queues
    // ran during the GPU measurement. Never *increase* the normal wait.
    float slotInterval(float spanMs,float refreshMs,unsigned ease) const noexcept {
        const auto level=std::min(ease,2u);
        return std::min(interval(spanMs,refreshMs,level),
                        interval(spanMs,refreshMs,0)+float(level)*refreshMs);
    }
};

// Compare the same instrumentation on every pair. The stage probes are
// intentionally sparse. Recording many more queries on just those pairs
// makes them a biased sample of the time between first and last draw.
class PairService {
    std::array<float,8> samples_{};
    uint64_t generation_{},revision_{};
    unsigned count_{},head_{};
    double last_{};
    float period_{};
public:
    // A late read, revision change or gap never authorizes earlier work.
    float sample(double now,uint64_t generation,uint64_t revision,float period,float ms) noexcept {
        if(!generation || !revision || !std::isfinite(now) || !(now>0) ||
           !(period>=4 && period<=25) || !(ms>=.05f && ms<=500.f)) {
            *this={};return 0;
        }
        if(generation_!=generation || revision_!=revision || std::abs(period-period_)>.05f ||
           now<=last_ || now-last_>500) {
            *this={};
            generation_=generation;revision_=revision;period_=period;last_=now;
            return 0;
        }
        last_=now;
        samples_[head_]=ms;
        head_=(head_+1)%samples_.size();
        if(count_<samples_.size())++count_;
        if(count_<samples_.size())return 0;
        float sum=0;
        for(const auto t:samples_)sum+=t;
        return sum/float(samples_.size());
    }
    // The quiet-stage share estimates GPU service. Wall-clock time and
    // actual service overlap. Reserve time for display recovery once,
    // and never start two pairs on top of each other.
    static float interval(float span,float refresh,unsigned ease,const WorldPace& pace) noexcept {
        const float deadline=(2.f+float(std::min(2u,ease)))*refresh-1.5f;
        return std::max(deadline,std::min(100.f,std::max(span,span*pace.own()/WorldPace::share)));
    }
};

// Only spend an unsampled interval when the game has been supplying
// more scenes than this worker can render. Read frame serials from the
// existing request so neither the game nor the display has to wait.
// Discard one short window on a reset. No rate is inferred from a single
// fast pair or a jump after a stall.
class SourceRate {
    static constexpr double entryShare=.74;
    uint64_t generation_{},source_{};
    double last_{},first_{},changed_{};
    float period_{};
    unsigned pairs_{},posts_{};
    bool plenty_{};
public:
    enum class Window { Standard, HighSupply, Sustained, Display };
    // Keep the measured sustained policy until its initial refresh
    // requirement would exceed the 60 Hz world capture clock. Unknown
    // or unsupported periods cannot open either path in observe().
    static constexpr Window playerWindow(float period) noexcept {
        return period>=10 && entryShare*1000.>60.*period ? Window::Display : Window::Sustained;
    }
    void reset() noexcept {*this={};}
    bool ready(double now,uint64_t gen,float period) const noexcept {
        return plenty_ && gen==generation_ && std::abs(period-period_)<=.05f &&
            now>=last_ && now-last_<=4*period && now-changed_<=4*period;
    }
    bool observe(double now,uint64_t gen,float period,uint64_t source,bool live,
                 Window policy=Window::Standard) noexcept {
        if(!live || !gen || !source || !(now>0 && std::isfinite(now)) || !(period>=10 && period<=17)) {
            reset();
            return false;
        }
        if(gen!=generation_ || source<source_ || source-source_>8 || std::abs(period-period_)>.05f ||
           now<=last_ || now-last_>4*period || (source==source_ && now-changed_>4*period)) {
            reset();
            generation_=gen;period_=period;source_=source;
            changed_=first_=last_=now;
            return false;
        }
        if(source>source_)changed_=now;
        // Clamp credit for bursts. Even if the display missed several
        // serials, one previous interval cannot fund the next window.
        posts_+=unsigned(std::min<uint64_t>(3,source-source_));
        source_=source;last_=now;
        ++pairs_;
        const double elapsed=now-first_;
        if(elapsed>=360) {
            // Begin with at least 1.4 posts per pair and enough source
            // frames to fill 74% of this headset's refreshes. Keep a
            // smaller margin once the extra pairs start arriving.
            // A faster worker reduces posts per pair even when the source
            // stays fast. Compare that feedback policy in the timing host
            // only when supply fills at least three of four refreshes.
            const bool high=policy==Window::HighSupply && posts_*period>=.75*elapsed;
            const double minRatio=high?(plenty_ ? 1.05 : 1.30):(plenty_ ? 1.16 : 1.40);
            const double minDuty=plenty_ ? .66 : entryShare;
            // A producer running at the capture clock can have a smaller
            // posts/pair ratio precisely because a faster shader worked.
            // Test that clock directly. Still demand a post for each pair,
            // the refresh share and the ordinary ready-packet test.
            const bool clock=1000.*posts_>=(plenty_ ? 54. : 58.)*elapsed;
            const bool duty=posts_*period>=minDuty*elapsed;
            if(policy==Window::Display) {
                // A high refresh cannot raise the 60/s scene clock. At
                // low refresh the ordinary two-tick interval may only
                // produce 11 pairs in 360 ms. Keep a full observation
                // window with at least 90% of that many samples, up to 12.
                const unsigned count=std::min(12u,unsigned(.9*360./(2*period-1.5)));
                plenty_=pairs_>=count && posts_>=pairs_ && (duty || clock);
            } else {
                const bool sustained=policy==Window::Sustained && posts_>=pairs_ && clock;
                plenty_=pairs_>=12 && (sustained || posts_>=minRatio*pairs_) && duty;
            }
            posts_=pairs_=0;first_=now;
        }
        return plenty_;
    }
};

// StereoSampleInterval times one pair in four. Keep
// the measured GPU budget for the intervening three, only while the
// display is healthy. Age the sample from the start of the timed draw,
// not the later draw that collected it. A late, lost or disjoint query
// must not extend the previous sample's life.
class FreshPace {
    double pending_{},sample_{};
    unsigned submitted_{},left_{};
    uint64_t generation_{};
    float period_{};
    bool same(uint64_t generation,float period) const noexcept {
        return generation==generation_ && std::abs(period-period_)<=.05f*period;
    }
public:
    void reset() noexcept {pending_=sample_=0;left_=0;}
    bool valid(double now,uint64_t generation,float period) const noexcept {
        return sample_>0 && now>=sample_ && now-sample_<180 && same(generation,period);
    }
    // Once per successful draw. True only on a gap where the ordinary
    // policy would have no early deadline. No additional GPU queries.
    bool carry(double now,uint64_t generation,float period,unsigned submitted,float measured,bool healthy) noexcept {
        const bool issued=submitted!=submitted_;
        submitted_=submitted;
        if(!healthy || !generation || !(period>0) || !(now>0)) {reset();return false;}
        if(!same(generation,period))reset();
        if(pending_ || measured!=0) {
            sample_=measured>0 && std::isfinite(measured) ? pending_ : 0;
            left_=3;
        }
        pending_=issued?now:0;
        if(issued) {generation_=generation;period_=period;}
        if(measured!=0 || !left_ || !valid(now,generation,period))return false;
        --left_;
        return true;
    }
};

// The workload that determines a good view prediction includes queueing,
// the completion fence, and how many refreshes actually use each pair.
// Measure all three on one clock, using the request's original OpenXR
// display time. Never alter the pose or time submitted to the headset.
class WorldLead {
    double last_{};
    float age_{},period_{};
    static float limit(float refresh) noexcept {return std::min(70.f,6*refresh);}
public:
    void observe(double displayMs,double requestMs,float refresh) noexcept {
        if(!(refresh>=4 && refresh<=50 && displayMs>requestMs && requestMs>0))return;
        if(last_==displayMs)return;
        if(displayMs<last_ || displayMs-last_>8*refresh || std::abs(period_-refresh)>.05f*refresh)
            age_=0;
        const float delay=float(displayMs-requestMs);
        // A stalled or held picture cannot tell us when new work will land.
        if(!(delay<=8*refresh))return;
        const float sample=std::clamp(delay,refresh,limit(refresh));
        if(age_>0) age_+=.08f*std::clamp(sample-age_,-1.5f*refresh,1.5f*refresh);
        else age_=sample;
        last_=displayMs;
        period_=refresh;
    }
    float ahead(double displayMs,float refresh,float latency,float interval) const noexcept {
        if(last_ && displayMs>=last_ && displayMs-last_<=8*refresh && std::abs(period_-refresh)<=.05f*refresh)
            return std::clamp(age_,refresh,limit(refresh));
        const float initial=(latency>0?latency:2*refresh)+.5f*std::max(interval,refresh);
        return std::clamp(initial,refresh,limit(refresh));
    }
};
} // namespace vr
