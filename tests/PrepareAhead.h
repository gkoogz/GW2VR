#pragma once
#ifndef GW2VR_MOTION_AUDIT
#error "Only for the guarded motion host"
#endif
#include <atomic>
#include <chrono>
#include <future>
#include <optional>
#include <utility>

namespace vr::audit {
struct PacketPrep {
    using Count=std::atomic<unsigned long long>;
    Count started{},completed{},aborted{},earlyUs{},hiddenUs{};
};
inline PacketPrep packetPrep;

// One asynchronous job. The worker may prepare private pages immediately,
// but only the world thread can release the actual build after import. An
// uncommitted permit goes out of scope on every rejection and exception.
// Keep its future here for a non-blocking drain (or a final shutdown join).
template<class Pages,class Build,class Result>
class PrepareAhead {
    using Clock=std::chrono::steady_clock;
    struct Commit { Build build; Clock::time_point at; };
    std::future<Result> work_;
public:
    using Permit=std::optional<std::promise<Commit>>;
    bool idle() const {
        return !work_.valid() || work_.wait_for(std::chrono::seconds(0))==std::future_status::ready;
    }
    bool drain() {
        if(!idle())return false;
        work_={};
        return true;
    }
    template<class Prepare>
    void start(Permit& permit,Prepare prepare) noexcept {
        try {
            if(permit || !drain())return;
            auto approval=permit.emplace().get_future();
            work_=std::async(std::launch::async,[prepare=std::move(prepare),approval=std::move(approval)]() mutable {
                std::optional<Pages> pages;
                const auto from=Clock::now();
                try { prepare(pages.emplace()); }
                catch(...) { pages.reset(); } // normal creation when the prefix failed
                const auto done=Clock::now();
                // A broken promise means no scene was authorized. No callback
                // or scene is visible to the outside until commit() below.
                auto job=[&] {
                    try { return approval.get(); }
                    catch(...) { ++packetPrep.aborted; throw; }
                }();
                const auto us=[](auto span) {
                    return std::chrono::duration_cast<std::chrono::microseconds>(span).count();
                };
                const auto elapsed=us(done-from);
                packetPrep.earlyUs+=elapsed;
                if(job.at>from)packetPrep.hiddenUs+=us((job.at<done?job.at:done)-from);
                ++packetPrep.completed;
                return job.build(pages?&*pages:nullptr,double(elapsed)*.001);
            });
            ++packetPrep.started;
        } catch(...) {permit.reset();} // allocation or worker unavailable, use original route
    }
    std::future<Result> commit(Permit& permit,Build build) {
        permit->set_value(Commit{std::move(build),Clock::now()});
        return std::move(work_);
    }
};
} // namespace vr::audit
