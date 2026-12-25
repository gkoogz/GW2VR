#pragma once
#include <algorithm>
#include <atomic>

namespace vr {
// The long stalls of the headset thread are the graphics driver building a
// program it has never drawn. Measured on the RX 7900 XT with eight programs
// new to the driver (scratch program of 24 December, notes/run/perf-tools/
// firstuse.cpp): creating them 0.3 ms each, the Flush after their first draw
// 25 ms for every new pairing of a vertex with a geometry stage, 8 to 10 ms
// for a new vertex stage without one, 0.2 ms for a new pixel stage, 0.35 ms
// when the driver's own cache on disk knows the pairing from an earlier run.
// Waiting after creation, a deferred context and a second device do not pay
// it ahead. In the owner's session of 24 December every Flush over 25 ms
// (11 windows, up to 88 ms) lay in a window with newly learned shaders.
//
// This counts those pairings as the eye renderer makes them and keeps the
// Flush of pairs that drew one apart from all others, so the log of a real
// session shows the price per program.
struct FirstUse {
    // Vertex and geometry pairings made for the eye device so far.
    static inline std::atomic<unsigned> made{};
    static void count() noexcept {made.fetch_add(1,std::memory_order_relaxed);}
    // Headset thread, once per pair: how many were made since the last pair.
    unsigned take() noexcept {
        const unsigned now=made.load(std::memory_order_relaxed),fresh=now-seen_;
        seen_=now;
        return fresh;
    }
    // One reporting window.
    struct Window {
        unsigned pairs{},programs{};   // pairs that drew a new program
        float sum{},peak{},other{};    // their Flush in ms, and the peak of all other pairs
        void add(unsigned fresh,float flushMs) noexcept {
            if(!fresh) {other=(std::max)(other,flushMs);return;}
            ++pairs;programs+=fresh;sum+=flushMs;peak=(std::max)(peak,flushMs);
        }
        float mean() const noexcept {return pairs?sum/float(pairs):0.f;}
    };
private:
    // Programs made before this session began are not this session's.
    unsigned seen_{made.load(std::memory_order_relaxed)};
};
} // namespace vr
