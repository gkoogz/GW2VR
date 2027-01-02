#pragma once
#include "PlayMode.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace vr {
// The recentering client's WM_MOUSEMOVE can report hundreds of pixels
// from cursor hiding alone. Qualify a new grip solely by NET physical
// travel. Slow pans count and a one-count switch wobble does not.
class PitchTravel {
    int x_{},y_{};
    uint16_t stroke_{};
    bool crossed_{};
public:
    bool add(uint16_t stroke,int dx,int dy,int radius) noexcept {
        if(stroke!=stroke_) {*this={};stroke_=stroke;}
        if(!crossed_) {
            const int limit=radius*2+1;
            x_+=std::clamp(dx,-limit,limit);y_+=std::clamp(dy,-limit,limit);
            crossed_=std::abs(x_)>radius || std::abs(y_)>radius;
        }
        return crossed_;
    }
};

// One real relative drag can carry a bounded return step in place of the
// vertical motion the lock discards. Never queue a button, move the system
// cursor, or issue motion on a render tick. Some clients consume RAWINPUT,
// others consume the corresponding client move. The latter must have the
// former as evidence. A repeated centre message cannot move the camera.
class PitchStep {
    struct Offer {uint32_t ms; int16_t y; uint16_t stroke;};
    static_assert(sizeof(Offer)==8 && std::atomic<Offer>::is_always_lock_free);
    std::atomic<Offer> raw_{},client_{};
    std::atomic<uint16_t> stroke_{};
    std::atomic<unsigned> sent_{};
public:
    uint16_t stroke() const noexcept {return stroke_.load();}
    unsigned sent() const noexcept {return sent_.load();}
    bool offered() const noexcept {return raw_.load().y!=0;}
    bool mirrored() const noexcept {return client_.load().y!=0;}
    void revoke() noexcept {raw_.store({});client_.store({});}
    void edge() noexcept {++stroke_;revoke();}
    void publish(uint64_t now,uint16_t stroke,int counts) noexcept {
        raw_.store({uint32_t(now),int16_t(std::clamp(counts,-24,24)),stroke});
    }
    int physical(uint64_t now) noexcept {
        const auto step=raw_.exchange({});
        if(!step.y || step.stroke!=stroke() || uint32_t(now)-step.ms>80)return 0;
        client_.store({uint32_t(now),step.y,step.stroke});
        ++sent_;
        return step.y;
    }
    int client(uint64_t now) noexcept {
        const auto step=client_.exchange({});
        return step.stroke==stroke() && uint32_t(now)-step.ms<=32 ? step.y : 0;
    }
};

// In True Depth without Orbit the player owns the camera. Keep its actual
// pre-event pitch, not a preset, a headset pose, or a frame-to-frame
// difference. A map overlay or transient loss of input suspends observation.
// Lock changes, a different world and an actual VR stop discard the anchor.
class LockedPitch {
public:
    struct World {
        uint32_t map{},shard{},instance{};
        uint8_t mount{};
        bool operator!=(const World& w) const noexcept {
            return map!=w.map || shard!=w.shard || instance!=w.instance || mount!=w.mount;
        }
    };
private:
    World world_{};
    float anchor_{},sample_{},lastError_{},startError_{};
    float response_{},firstRise_{},remaining_{};
    int lastCount_{};
    uint64_t stableSince_{},last_{},waitingSince_{};
    uint16_t stroke_{};
    unsigned sent_{},unanswered_{},ticks_{};
    bool sampled_{},anchored_{},outside_{},returning_{},waiting_{},stopped_{},coasts_{};
    void pauseDrag(PitchStep& pipe) noexcept {
        if(pipe.offered() || pipe.mirrored())pipe.edge();
        waiting_=false;
        sent_=pipe.sent();unanswered_=0;response_=firstRise_=0;
    }
public:
    enum class Event { None, Armed, Restored, Blocked };
    static constexpr bool owns(Mode mode,bool locked) noexcept {
        return locked && depthDrive(mode)==DepthDrive::Mouse;
    }
    bool returning() const noexcept {return returning_;}
    bool anchored() const noexcept {return anchored_;}
    float anchor() const noexcept {return anchor_;}
    void reset(PitchStep& pipe) noexcept {
        *this={};
        pauseDrag(pipe);
    }
    bool scope(PitchStep& pipe,Mode mode,bool locked,World world) noexcept {
        if(!owns(mode,locked)) {
            if(world_.map)reset(pipe);
            return false;
        }
        if(!world.map) {suspend(pipe);return false;}
        if(world!=world_) {
            reset(pipe);world_=world;
        }
        return true;
    }
    void suspend(PitchStep& pipe) noexcept {
        sampled_=false;
        pauseDrag(pipe);
    }
    Event observe(PitchStep& pipe,uint64_t now,float pitch,bool drag,float gain) noexcept {
        if(!std::isfinite(pitch) || std::abs(pitch)>90 || !std::isfinite(gain) ||
           std::abs(gain)<.01f || std::abs(gain)>.6f) {
            suspend(pipe);return Event::None;
        }
        const auto stroke=pipe.stroke();
        const auto dt=now-last_;
        if(!sampled_ || dt>250) {
            suspend(pipe);
            sampled_=true;sample_=pitch;stableSince_=now;
        }
        last_=now;
        if(!drag || stroke!=stroke_) {
            pauseDrag(pipe);
            if(stroke!=stroke_)stopped_=false;
            stroke_=stroke;
        }
        const float error=anchor_-pitch;
        if(!returning_) {
            // Starting to leave the band starts a fresh settling period.
            // Time spent still just inside that boundary does not count.
            const bool outside=anchored_ && std::abs(error)>=6.f;
            if(outside!=outside_ || std::abs(pitch-sample_)>.25f) {
                outside_=outside;sample_=pitch;stableSince_=now;
            }
            if(now-stableSince_<160)return Event::None;
            if(!anchored_) {
                anchor_=pitch;anchored_=true;
                return Event::None;
            }
            if(!outside)return Event::None;
            returning_=true;
            return Event::Armed;
        }
        if(std::abs(error)<=.55f) {
            pauseDrag(pipe);returning_=outside_=stopped_=false;
            sample_=pitch;stableSince_=now;
            return Event::Restored;
        }
        if(!drag || stopped_ || !dt) {
            if(std::abs(pitch-sample_)>.25f) {sample_=pitch;stableSince_=now;}
            return Event::None;
        }
        // Closed loop. Only wait for a response to a count that actually
        // reached a physical stroke. Do not build up a debt while the
        // camera is scripted or the player is holding the mouse still.
        const auto sent=pipe.sent();
        if(sent!=sent_) {
            waiting_=true;waitingSince_=now;sent_=sent;
            startError_=lastError_;
            firstRise_=0;ticks_=0;
            if(response_>0)remaining_-=response_*lastCount_;
        }
        if(!waiting_ && !response_) {
            if(std::abs(pitch-sample_)>.25f) {sample_=pitch;stableSince_=now;}
            if(now-stableSince_<160) {pipe.revoke();return Event::None;}
        }
        if(waiting_) {
            const float progress=std::abs(startError_)-std::abs(error);
            ++ticks_;
            if(progress<-.45f || startError_*error<0) {
                pipe.revoke();stopped_=true;
                return Event::Blocked;
            }
            if(progress>=.025f) {
                // Isolate the first small step and observe TWO frames.
                // With a smoothed orbit the first moves by d, the next by
                // r*d and the full response is d/(1-r). A direct camera
                // simply has r=0. Measure this grip only, in degrees/count.
                if(!response_) {
                    if(!firstRise_) {firstRise_=progress;return Event::None;}
                    const float r=std::clamp(progress/firstRise_-1.f,0.f,.80f);
                    coasts_=r>.15f;
                    const float seen=firstRise_/((1-r)*std::max(1,lastCount_));
                    response_=std::clamp(seen,.02f,1.f);
                    remaining_=std::abs(startError_)-response_*lastCount_;
                }
                unanswered_=0;
            } else {
                if(now-waitingSince_<110 || ticks_<3)return Event::None;
                ++unanswered_;response_=0;
            }
            if(unanswered_>=2) {
                pipe.revoke();stopped_=true;
                return Event::Blocked;
            }
            waiting_=false;
        }
        // Debit the full measured effect on delivery, even if the source
        // has only started to move. Let the tail settle before remeasuring
        // any shortfall. Never bank motion while waiting for another drag.
        // The two-frame estimate is least precise near the end of a
        // smoothed move. Reserve 2.5 frames of observed closing motion
        // (a 0.29 response coasts another 0.71/0.29 frames).
        const float closing=std::max(0.f,std::abs(anchor_-sample_)-std::abs(error));
        const float left=response_ ? std::min(remaining_,std::abs(error)-(coasts_?2.5f*closing:0.f))
                                     : std::abs(error);
        if(response_) {
            if(std::abs(pitch-sample_)>.08f)stableSince_=now;
            sample_=pitch;
        }
        if(response_ && left<=.55f) {
            pipe.revoke();
            if(now-waitingSince_>=160 && now-stableSince_>=120)response_=0;
            return Event::None;
        }
        // Ease in degrees per second. A long frame must not become a
        // large jump. With both input routes in play keep a safety margin
        // near the target. Re-evaluate the measured pitch on every post.
        const float degrees=std::min({2.65f,.075f*float(dt),left*.45f});
        const float step=response_>0 ? response_ : std::abs(gain);
        lastCount_=std::clamp(int(std::lround(degrees/step)),1,response_>0?24:3);
        lastError_=error;
        pipe.publish(now,stroke,(error>0)==(gain>0)?lastCount_:-lastCount_);
        return Event::None;
    }
};
} // namespace vr
