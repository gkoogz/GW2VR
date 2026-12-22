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
    std::atomic<Result> ready_{Result::Unavailable};
    good_render::Camera camera_{};
};
} // namespace vr
