#pragma once
#include "good_render.h"
#include <atomic>
#include <memory>

namespace vr {
// One instance per WORLD_FINISHED, shared only by that interval's
// producers. The reported camera can be a game tick ahead or behind
// the matrices in the draws. Neither a time stamp nor a scene number
// identifies a frame (several frames can share either).
class DrawCamera {
public:
    using Ticket=std::shared_ptr<DrawCamera>;
    enum class Result : unsigned char { Unavailable, Aligned, Corrected };
    // Aggregate evidence only. A rejected attempt is never a camera and
    // must not prevent the independent producer from publishing one.
    enum class Miss : unsigned char {
        Scene=1, Pose=2, Matrices=4, Consensus=8, Scale=16, Different=32, Conflict=64
    };
    void note(Miss why) noexcept {
        misses_.fetch_or(static_cast<unsigned char>(why),std::memory_order_relaxed);
    }
    unsigned misses() const noexcept {return misses_.load(std::memory_order_relaxed);}
    bool published() const noexcept {return ready_.load(std::memory_order_acquire)!=Result::Unavailable;}
    // One HUD reader. Reasons can overlap when two producers decline
    // the same frame. A late success only counts at slot reuse, never
    // retroactively changes the pose or keeps a ticket alive.
    struct Coverage {
        unsigned absent{},quiet{},scene{},invalid{},sparse{},split{},scale{},different{},conflict{};
        unsigned checked{},late{};
        bool missed(const Ticket& view) noexcept {
            if(!view){++absent;return false;}
            const auto bits=view->misses();
            const auto has=[bits](Miss m){return (bits&static_cast<unsigned>(m))!=0;};
            quiet+=!bits;scene+=has(Miss::Scene);invalid+=has(Miss::Pose);
            sparse+=has(Miss::Matrices);split+=has(Miss::Consensus);
            scale+=has(Miss::Scale);different+=has(Miss::Different);conflict+=has(Miss::Conflict);
            return true;
        }
        void recycle(const Ticket& view,bool& pending) noexcept {
            if(pending && view){++checked;late+=view->published();}
            pending=false;
        }
    };
    static Ticket begin() noexcept {
        try {return std::make_shared<DrawCamera>();}
        catch(...) {return {};}
    }
    // Pose registration and full-scene registration can finish on
    // different threads. Only an accepted registration may publish.
    // Readers never wait, and the first accepted value is immutable.
    void publish(const good_render::Camera& camera,bool corrected) noexcept {
        if(claimed_.test_and_set(std::memory_order_relaxed))return;
        camera_=camera;
        ready_.store(corrected?Result::Corrected:Result::Aligned,std::memory_order_release);
    }
    Result apply(good_render::Camera& target) const noexcept {
        const auto state=ready_.load(std::memory_order_acquire);
        if(state!=Result::Unavailable)target=camera_;
        return state;
    }
private:
    std::atomic_flag claimed_=ATOMIC_FLAG_INIT;
    std::atomic<unsigned char> misses_{0};
    std::atomic<Result> ready_{Result::Unavailable};
    good_render::Camera camera_{};
};
} // namespace vr
