#pragma once
#include "good_render.h"
#include "CaptureProjection.h"
#include "MumbleUi.h"
#include <cstdint>
#include <cstring>

namespace vr::lab {
// Keep only the world identifiers from Good Render's per-frame MumbleLink
// copy. The map can be opening or closing even when m.camera is absent.
struct MapIdentity {
    uint32_t map{},shard{},instance{},pid{};
    bool mapOpen{};
    uint8_t mount{};
    bool gameInput{},focusPending{},inCombat{};

    static MapIdentity read(const good_render::Moment& m) noexcept {
        if(!m.mumble_link) return {};
        // Win64 Nexus Mumble::Data::Context begins at byte 1108. Good Render
        // supplies the full 5460-byte record even though ContextLength is 48.
        const auto* context=reinterpret_cast<const unsigned char*>(m.mumble_link)+1108;
        MapIdentity id;
        uint32_t ui{};
        std::memcpy(&id.map,context+28,sizeof(id.map));
        std::memcpy(&id.shard,context+36,sizeof(id.shard));
        std::memcpy(&id.instance,context+40,sizeof(id.instance));
        std::memcpy(&ui,context+48,sizeof(ui));
        std::memcpy(&id.pid,context+80,sizeof(id.pid));
        std::memcpy(&id.mount,context+84,sizeof(id.mount));
        id.mapOpen=(ui&MumbleUi::mapOpen)!=0;
        id.gameInput=!MumbleUi::blocked(ui);
        id.inCombat=(ui&MumbleUi::inCombat)!=0;
        id.focusPending=!(ui&(MumbleUi::mapOpen|MumbleUi::focused|MumbleUi::textEntry));
        return id;
    }
    bool valid() const noexcept {return map!=0 && pid==GetCurrentProcessId();}
    // A stalled post can lose Nexus gameplay for a frame even while Good
    // Render still has the same world. Only resume on a new full callback.
    enum class Feed { Live, Pause, Wait, Resume, Retire };
    Feed feed(bool established,bool paused,bool ready,bool gameplay,
              uint64_t now,uint64_t last,bool calibrating=false) const noexcept {
        const bool fresh=gameplay && last && now>=last;
        if(paused) return ready && fresh && now-last<150 ? Feed::Resume : Feed::Wait;
        if(fresh && now-last<=1000) return Feed::Live;
        // Calibration may outlast the Nexus gameplay heartbeat. Only
        // drain an existing packet after a verified world callback.
        const bool drain=calibrating && !mapOpen && last && now>=last;
        return (established || drain) && valid() ? Feed::Pause : Feed::Retire;
    }
    bool same(const MapIdentity& other) const noexcept {
        return valid() && pid==other.pid && map==other.map &&
               shard==other.shard && instance==other.instance;
    }
};

// IsGameplay is a second signal, independent of the full game render.
// Allow a brief disagreement only while every post has a newly completed
// camera, depth and the verified same instance. This is display-only.
struct WorldContinuity {
    static constexpr uint64_t limitMs=180;
    uint64_t since{};
    bool holding{};
    bool update(bool gameplay,bool complete,uint64_t now,uint64_t stamp) noexcept {
        if(gameplay || !complete || !stamp || now<stamp || now-stamp>=150) {
            *this={};
            return false;
        }
        if(!since) since=now;
        return holding=now>=since && now-since<limitMs;
    }
};

// Start or rebuild only on a run of complete world callbacks for the same
// client and instance. Time spent on a loading screen cannot count towards
// the wait. A LastWorld timestamp by itself can belong to the departing map.
struct WorldArrival {
    MapIdentity candidate{};
    CaptureProjection initial{};
    uint64_t first{},steady{},last{};
    unsigned lensSteps{};
    static constexpr uint64_t settleMs=350, maxGapMs=150;
    bool ready(const MapIdentity& id,uint64_t stamp,uint64_t now,bool complete,uint64_t delay=settleMs,
               const CaptureProjection& view={}) noexcept {
        if(!complete || !id.valid() || id.mapOpen || !stamp || stamp>now || now-stamp>=maxGapMs) {
            *this={};
            return false;
        }
        // GW2 can set the new map ID before the arrival lens settles. Fit
        // against the first sample of the interval so slow drift also resets
        // the wait. Panning or walking never restarts this timer.
        // Backoff applies to the cost of retrying, not to lens stability.
        // Keep a bounded first attempt even on maps with animated camera values.
        // This never authorizes stale fits, whose checks remain per draw.
        const bool newWorld=!candidate.same(id) || stamp<last || stamp-last>=maxGapMs;
        if(newWorld) first=stamp;
        if(newWorld || !view.matches(initial)) {
            if(newWorld || view.width!=initial.width || view.height!=initial.height) lensSteps=0;
            else if(lensSteps<2 && !CaptureProjection::sameLens(view.lens,initial.lens)) ++lensSteps;
            steady=stamp;
            initial=view;
        }
        candidate=id;
        last=stamp;
        const auto elapsed=last-first;
        // GW2 eases the FOV in discrete steps on arrival. The pause before
        // the final step can exceed a normal settle interval. A fit started
        // in that pause costs a full calibration and fails on refresh #2.
        // Extend the quiet period only for an animated lens. Keep the same
        // hard limit, and validate every fit against the incoming projection.
        const auto quiet=lensSteps>=2 ? 2*settleMs : settleMs;
        return elapsed>=delay && (last-steady>=quiet || elapsed-delay>=1500);
    }
};
} // namespace vr::lab
