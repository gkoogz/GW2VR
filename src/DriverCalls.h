#pragma once
#include <atomic>
#include <cstdio>

namespace vr {
// What the eye renderer asks of the graphics driver for one pair of eyes,
// over every pass that replays the game's draws (both eyes, the pose pass,
// mirror depth, glass, late effects), not only the two main passes that
// "Eye draws" reports.
//
// Why by kind: in a crowd at 3036 px the headset thread spent 7 to 8 ms per
// pair recording and flushing about 1200 draws per eye while the card had
// time to spare (FIELD, 24 December 19:05). The price the driver charges per
// draw depends on what changed before it. Measured on the RX 7900 XT with a
// scratch program (notes/run/perf-tools/drawcost.cpp, 1200 small draws per
// eye, record + Flush, microseconds per draw, two runs):
//   a draw with nothing changed                      0.08 to 0.10
//   + another program (pixel stage alone, vertex and
//     geometry stage, or all three: the same price)  0.46 to 0.61
//   + 4 textures / 16 textures                       0.15 to 0.21 / 0.60
//   + four pixel constant ranges                     0.12 to 0.19
//   + one vertex constant range                      0.06 to 0.09
//   + the eye matrix (UpdateSubresource)             0.11 to 0.14
//   all of them with 16 textures                     1.2
// A program change every fourth draw costs a quarter (0.12). One buffer of
// matrices bound by offset is no cheaper than the upload (0.06 to 0.11), and
// Map with discard per draw costs 7 to 9. So a pair is paid first in draws
// that change the program and in texture slots; these counts say how many a
// real scene has, and what an order by program could save.
//
// The calls counted as "other state", priced the same way on 24 December
// (drawcost.cpp ... other; microseconds per draw, quiet run / busy run):
//   another vertex buffer 0.06 / 0.12, index buffer 0.03 / 0.08, input
//   layout 0.00, two samplers 0.05 / 0.10, all four together 0.19 / 0.32
//   depth state 0.10 / 0.16, raster state 0.05 / 0.08
//   BLEND state 0.64 / 0.94: dearer than another program, so it has a count
//   of its own; on top of everything above the four add 0.41, all seven 0.64.
struct DriverCalls {
    struct Count {
        // programs: draws before which any stage's program changed.
        // textures, constants, other: calls. slots: textures bound by them.
        // blends: changes of the blend state (not part of other).
        unsigned passes{},draws{},programs{},textures{},slots{},constants{},uploads{},other{},blends{};
        Count& operator+=(const Count& c) noexcept {
            passes+=c.passes;draws+=c.draws;programs+=c.programs;textures+=c.textures;
            slots+=c.slots;constants+=c.constants;uploads+=c.uploads;other+=c.other;blends+=c.blends;
            return *this;
        }
        Count operator-(const Count& c) const noexcept {
            return {passes-c.passes,draws-c.draws,programs-c.programs,textures-c.textures,
                    slots-c.slots,constants-c.constants,uploads-c.uploads,other-c.other,blends-c.blends};
        }
        // The price list above, in milliseconds.
        float estimateMs() const noexcept {
            return (.08f*draws+.47f*programs+.0375f*slots+.09f*constants+.11f*uploads+.05f*other+.64f*blends)*.001f;
        }
    };
    // The eye renderer, once at the end of each pass that drew something.
    static void add(const Count& c) noexcept {
        if(!c.draws) return;
        auto& t=total();
        const auto put=[](std::atomic<unsigned>& a,unsigned n) {a.fetch_add(n,std::memory_order_relaxed);};
        put(t.passes,1);put(t.draws,c.draws);put(t.programs,c.programs);put(t.textures,c.textures);
        put(t.slots,c.slots);put(t.constants,c.constants);put(t.uploads,c.uploads);put(t.other,c.other);put(t.blends,c.blends);
    }
    // Headset thread, once per pair: everything since the last pair.
    Count take() noexcept {
        const Count now=read(),fresh=now-seen_;
        seen_=now;
        return fresh;
    }
    // One reporting window. Returns the length written.
    static int text(char* line,size_t size,unsigned serial,const Count& sum,unsigned pairs) noexcept {
        const float n=pairs?float(pairs):1.f;
        return std::snprintf(line,size,"Driver calls %u. Per pair over all passes: passes %.1f, draws %.0f, of them with a program change %.0f, texture sets %.0f (%.0f slots), constant sets %.0f, matrix uploads %.0f, other state %.0f, blend changes %.0f. By the price list about %.2f ms.",
            serial,sum.passes/n,sum.draws/n,sum.programs/n,sum.textures/n,sum.slots/n,sum.constants/n,sum.uploads/n,sum.other/n,sum.blends/n,
            sum.estimateMs()/n);
    }
private:
    struct Total {std::atomic<unsigned> passes{},draws{},programs{},textures{},slots{},constants{},uploads{},other{},blends{};};
    static Total& total() noexcept {static Total t;return t;}
    static Count read() noexcept {
        auto& t=total();
        const auto get=[](const std::atomic<unsigned>& a) {return a.load(std::memory_order_relaxed);};
        return {get(t.passes),get(t.draws),get(t.programs),get(t.textures),get(t.slots),get(t.constants),get(t.uploads),get(t.other),get(t.blends)};
    }
    // Calls made before this session began are not this session's.
    Count seen_{read()};
};
} // namespace vr
