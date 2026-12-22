#pragma once
#include "Snapshot.h"
#include "Observer.h"
#include "DrawCamera.h"
#include "good_render.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace vr {
// A transparent pass born and lost between two complete mesh captures.
// Only original inputs leave the producer. Never blend an old screen image
// onto the new receiver or teach the scenery history about these draws.
struct BetweenFrame {
    CameraDelta toCurrent{};
    uint64_t captured{};
    std::vector<Snapshot> draws;
    // A transient can be admitted before the next scene has been
    // registered. Retain its own source pose until BOTH ends are known.
    good_render::Camera source{};
    DrawCamera::Ticket registration;
    bool align(const good_render::Camera& destination) noexcept {
        auto camera=source;
        if(registration)registration->apply(camera);
        if(!relativeCamera(camera,destination,toCurrent))return false;
        const auto& t=toCurrent.translation;
        // Reject a discontinuity even if it appeared only after registration.
        return t[0]*t[0]+t[1]*t[1]+t[2]*t[2]<=12.f*12.f;
    }
    static constexpr unsigned maxIntervals=6,maxDraws=32,maxElements=65536;
    static constexpr unsigned geometryBytes=4u<<20,textureBytes=3u<<20;
    static constexpr uint64_t maxAge=125;
    static bool fresh(uint64_t then,uint64_t now) noexcept {
        return then && now>=then && now-then<=maxAge;
    }
    struct Pose {
        CameraDelta toCurrent{};
        uint64_t captured{};
        bool visible(uint64_t firstPair,uint64_t pairTime) const noexcept {
            return firstPair && pairTime>=firstPair && pairTime-firstPair<24 &&
                   fresh(captured,pairTime);
        }
    };
};

// Process-local identities are used only for rejecting duplicates. Never
// dereference, serialize, or hold the game objects after an interval.
class BetweenFrames {
public:
    struct Key {
        uintptr_t vs{},ps{},texture{};
        unsigned blend{};
        bool operator==(const Key& b) const noexcept {
            return vs==b.vs && ps==b.ps && texture==b.texture && blend==b.blend;
        }
        bool valid() const noexcept {return vs && ps;}
        unsigned hash() const noexcept {
            uint64_t n=vs*0x9E3779B185EBCA87ULL ^ ps*0xc2b2ae3d27d4eb4fULL ^
                texture*0x165667B19E3779F9ULL ^ blend;
            return unsigned(n^(n>>32));
        }
    };
private:
    // One fixed table per bounding scene. An overflow rejects the entire
    // interval. A missed key must never be interpreted as proven absence.
    struct Set {
        std::array<Key,2048> keys{};
        bool overflow{};
        void clear() noexcept {keys={};overflow=false;}
        bool find(const Key& key,bool insert=false) noexcept {
            if(!key.valid()) return false;
            const unsigned start=key.hash();
            for(unsigned i=0;i<64;++i) {
                auto& slot=keys[(start+i)&(keys.size()-1)];
                if(!slot.valid()) {
                    if(insert) slot=key;
                    return false;
                }
                if(slot==key) return true;
            }
            if(insert) overflow=true;
            return true;
        }
    };
    Set sets_[2]{};
    unsigned cursor_{};
    bool started_{};
    uint64_t previous_{};
    struct Source {
        good_render::Camera camera{};
        float farZ{};
        uint64_t captured{};
        uintptr_t target{};
        bool complete{};
        DrawCamera::Ticket registration;
    };
    std::array<Source,BetweenFrame::maxIntervals> frames_{};
    unsigned used_{};
    unsigned active_{},completed_{};
    unsigned width_{},height_{};
    bool compatible(const Source& src,const good_render::Moment& m) const noexcept {
        return m.camera && m.width==width_ && m.height==height_ &&
               std::abs(m.camera->fov-src.camera.fov)<.0001f &&
               std::abs(m.camera->aspect-src.camera.aspect)<.0001f &&
               std::isfinite(src.farZ) && src.farZ>.1f &&
               std::abs(m.z_far-src.farZ)<.001f*src.farZ;
    }
public:
    void clear() noexcept {
        sets_[0].clear();sets_[1].clear();
        started_=false;previous_=0;active_=completed_=used_=0;frames_={};
    }
    void full(const Key& k) noexcept {sets_[cursor_].find(k,true);}
    void begin(const good_render::Moment& m,uint64_t now) noexcept {
        active_=completed_=0;
        if(!started_ || used_==frames_.size() || m.map || !m.camera ||
           m.width!=width_ || m.height!=height_ || !BetweenFrame::fresh(previous_,now)) return;
        frames_[used_]={*m.camera,m.z_far,now};
        active_=++used_;
    }
    bool active() const noexcept {return active_!=0;}
    unsigned current() const noexcept {return active_;}
    // A given source frame can contain many draws for the same emitter.
    // Preserve their exact order. Keep only a single observation in a gap.
    bool eligible(const Key& key,uintptr_t rt) noexcept {
        if(!active_ || !rt || !key.valid() || sets_[cursor_^1].find(key)) return false;
        auto& src=frames_[active_-1];
        if(!src.target) src.target=rt;
        return src.target==rt;
    }
    void end(uintptr_t rt) noexcept {
        if(active_) {
            auto& f=frames_[active_-1];
            f.complete=rt && f.target==rt;
            if(f.complete)completed_=active_;
            if(!f.target) --used_; // an idle interval costs no evidence slot
        }
        active_=0;
    }
    void finish(const DrawCamera::Ticket& view) noexcept {
        if(completed_ && completed_<=used_)frames_[completed_-1].registration=view;
        completed_=0;
    }
    bool accept(const Key& k,unsigned index,const good_render::Moment& m,uint64_t now,
                BetweenFrame& dst) noexcept {
        if(!started_ || !index || index>used_ || m.map || sets_[cursor_].overflow ||
           sets_[cursor_].find(k)) return false;
        const auto& src=frames_[index-1];
        if(!src.complete || !BetweenFrame::fresh(src.captured,now) || !compatible(src,m))return false;
        dst.source=src.camera;dst.registration=src.registration;
        if(!dst.align(*m.camera))return false;
        dst.captured=src.captured;
        return true;
    }
    void advance(const good_render::Moment& m,uint64_t now) noexcept {
        started_=!sets_[cursor_].overflow && m.camera && !m.map && m.width && m.height;
        cursor_^=1;
        sets_[cursor_].clear();
        active_=completed_=used_=0;frames_={};
        width_=m.width;height_=m.height;previous_=now;
    }
};
} // namespace vr
