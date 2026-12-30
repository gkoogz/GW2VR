#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace vr {
// One decision, at admission. Never discard a paid packet, postpone the
// game's Present or wait on the display thread. The next worker slot owns
// the next scene in order. Account for already committed slots before
// choosing when to record a further scene.
struct SceneDemand {
    struct Plan {
        unsigned scene{};
        double issued{},interval{},work{};
        bool defer(double now,unsigned recorded,double sourcePeriod) const noexcept {
            if(!scene || recorded<scene || recorded-scene>2 ||
               !(now>=issued && now-issued<interval*2 && interval>0 && interval<=100) ||
               !(work>0 && sourcePeriod>0 && sourcePeriod<interval))return false;
            // Start the next scene immediately alongside this pair. Packing
            // its GPU work against the following deadline can stall *both*
            // queues. Grant extra overlap only when the recent service time
            // (with one source frame of margin) needs that many slots.
            const unsigned ahead=recorded-scene;
            return ahead && work+sourcePeriod<interval*ahead && now-issued<interval;
        }
    };

    // Access to a four-word value shared between one worker and the game.
    // Both sides can miss. Old offers expire even if a worker stops.
    class Link {
        std::atomic_flag busy_=ATOMIC_FLAG_INIT;
        Plan value_{};
    public:
        void publish(Plan next) noexcept {
            if(busy_.test_and_set(std::memory_order_acquire))return;
            value_=next;
            busy_.clear(std::memory_order_release);
        }
        Plan read() noexcept {
            if(busy_.test_and_set(std::memory_order_acquire))return {};
            const auto value=value_;
            busy_.clear(std::memory_order_release);
            return value;
        }
    };

    // Worker-owned. Service begins at the first world draw. Exclude time
    // queued for import, time waiting to join a ready builder, and repeats.
    // A slow scene buys immediate extra lead. Its cost expires naturally
    // after sixteen new samples. No GPU model, refresh or resolution table.
    class Service {
        std::array<double,16> recent_{};
        unsigned count_{},next_{},last_{};
        uint64_t generation_{};
        double issued_{};
    public:
        Plan observe(uint64_t generation,unsigned scene,double start,double due,double work) noexcept {
            const double interval=due-start;
            if(!generation || !scene || !(start>0 && interval>0 && interval<=100 && work>0 && work<=200)) {
                *this={};return {};
            }
            if(generation!=generation_ || scene<last_ || scene-last_>1 ||
               !(start>issued_ && start-issued_<200)) *this={};
            // A held pair is evidence that supply may be short. Offer
            // nothing until the next live scene. Do not train on the hold.
            if(scene==last_)return {};
            generation_=generation;last_=scene;issued_=start;
            recent_[next_]=work;
            next_=(next_+1)%unsigned(recent_.size());
            if(count_<recent_.size())++count_;
            if(count_<8)return {};
            return {scene,start,interval,*std::max_element(recent_.begin(),recent_.end())};
        }
    };
    // Producer-owned. A long game frame must take immediate precedence.
    // Reuse a recent interval only after the new series has warmed up.
    class Source {
        double last_{},period_{};
        unsigned samples_{};
    public:
        void post(double now) noexcept {
            const double dt=now-last_;
            if(!(last_>0 && dt>0 && dt<100)) {
                period_=0;samples_=0;
            } else {
                period_=std::max(dt,.8*period_+.2*dt);
                if(samples_<4)++samples_;
            }
            last_=now;
        }
        double period() const noexcept {return samples_>=4?period_:0.;}
    };
};
} // namespace vr
