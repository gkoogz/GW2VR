#pragma once
#include <algorithm>
#include <atomic>

namespace vr {
// Counts what happens to each captured scene between two log lines. Written
// by the game thread and the capture worker, read by the once-per-window log.
class ScenePipeline {
    std::atomic<unsigned> armed_{},sealed_{},published_{},replaced_{},exact_{},samples_{},flight_{},peak_{};
public:
    struct Report {
        unsigned armed{},sealed{},published{},replaced{},exact{},peak{};
        float flight{};
    };
    void armed() noexcept {++armed_;}
    void sealed() noexcept {++sealed_;}
    void published() noexcept {++published_;}
    void replaced() noexcept {++replaced_;}
    void exact() noexcept {++exact_;}   // picked up on the GPU's own signal
    // Once per game frame. Scenes between their first draw and publication.
    void sample(unsigned inFlight) noexcept {
        ++samples_;flight_+=inFlight;
        auto old=peak_.load();
        while(old<inFlight && !peak_.compare_exchange_weak(old,inFlight)) {}
    }
    Report take() noexcept {
        Report r;
        r.armed=armed_.exchange(0);r.sealed=sealed_.exchange(0);
        r.published=published_.exchange(0);r.replaced=replaced_.exchange(0);
        r.exact=exact_.exchange(0);r.peak=peak_.exchange(0);
        const auto total=flight_.exchange(0),n=samples_.exchange(0);
        r.flight=n?float(total)/n:0.f;
        return r;
    }
};
inline ScenePipeline scenePipeline;
} // namespace vr
