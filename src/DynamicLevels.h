#pragma once
#include "LensBands.h"
#include "LevelCull.h"
#include "LiveSwitch.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace vr {
// What each choice of "Dynamic resolution" gives up for speed. One table for
// the eye pass, the grey note in the menu, the tests and the measuring tool,
// so the note can never promise something else than the pass does.
//
// Every level has its own smallest world, its own share of the graphics card
// that the two eyes may take before the world shrinks, and its own saving in
// what the add-on redraws. Each gives up more than the one before.
struct DynamicLevel {
    unsigned least;   // Smallest world, percent of the chosen eye size. WorldBudget has its own floor below.
    float share;      // Of one refresh of the headset: the world shrinks when a pair of eyes takes more.
    float rim;        // Shaded circle around the lens axis, 1 reaches the farthest edge. 0: the whole square.
    float leastKept;     // Kept scenery below this part of the eye picture is not redrawn (LevelCull.h). 0: all of it.
    bool smoothEdges; // Whether edge smoothing may still run.
    const char* name; // In the dropdown.
    const char* note; // Grey, under the dropdown: what this level gives up, in a player's words.

    static constexpr unsigned count=4;
    static constexpr float plainShare=.74f;
    static const DynamicLevel& of(unsigned level) noexcept {
        static constexpr DynamicLevel table[count]{
            {100,plainShare,0,0,true,"No dynamic resolution",
             "Nothing is given up. In a heavy place the game and the world update more slowly instead."},
            // Light and Medium draw the whole eye: nobody has looked for a
            // black corner through the lenses yet, and Medium is what a fresh
            // install starts with (log of 24 December). Only Strong keeps its
            // circle, and its note says so.
            {80,plainShare,0,.004f,true,"Light, down to 80%",
             "A little softer when the graphics card falls behind. Tiny objects at the sides are left out."},
            {60,.62f,0,.008f,true,"Medium, down to 60%",
             "Softer, and sooner: the game gets more of the card. Small objects at the sides are left out."},
            {1,.50f,.9f,.016f,false,"Strong, as low as needed",
             "Crops the world to a circle, skips small scenery and turns off edge smoothing."}};
        return table[level<count?level:0];
    }
    const char* description(bool widerSource) const noexcept {
        if(widerSource && rim>0)
            return "Keeps corners for head turns, skips small scenery and turns off edge smoothing.";
        return note;
    }
    // Part of the square eye picture that the circle keeps, for an eye that
    // looks straight through the middle of its picture.
    float kept() const noexcept {
        if(rim<=0 || rim>=1.41421356f) return 1;
        if(rim<=1) return .78539816f*rim*rim;
        return std::sqrt(rim*rim-1)+rim*rim*(.78539816f-std::acos(1/rim));
    }
};
// Taken from the settings that selected this pair's world resolution.
// The next menu change can only affect the next pair, even on the worker.
struct PairQuality {
    float smallest{};
    bool smooth{};
    static PairQuality from(const DynamicLevel& level,bool smoothEdges) noexcept {
        return {keptLimit(level.leastKept),smoothEdges && level.smoothEdges};
    }
};
// For a test rig: each saving of the levels can be taken away while the game
// runs, to read its worth in the same minute. All start on.
// "level-small" is in LevelCull.h.
namespace switches {
inline LiveSwitch levelRim{"level-rim"};     // off: every level shades the whole eye picture
inline LiveSwitch levelShare{"level-share"}; // off: every level waits for 74 % of a refresh, as Light does
inline LiveSwitch coverPack{"cover-pack"};   // off: a cover goes to the card as 64 rows, as before
}
inline float budgetShare(const DynamicLevel& level) noexcept {
    return switches::levelShare.on() ? level.share : DynamicLevel::plainShare;
}

// The part of one eye picture that a level still shades: a circle around
// the lens axis, cut to the cover the headset reported, if it reported one.
// Equal inputs give equal rectangles, which the eye pass compares before it
// uploads anything.
class LevelRim {
public:
    struct Span {float l,r;}; // of one of 64 rows of the picture, 0 to 1; empty when l equals r
private:
    LensBands bands_;
    std::array<Span,LensBands::count> spans_{};
    // The eye pass draws 64 rectangles of two triangles each, and the card
    // shades the pixels along the line between the two triangles twice.
    // 64 rows as wide as the eye have 64 such lines: about 5 % more work,
    // more than the far corners save. So one large rectangle takes the
    // middle, and only what is left around it goes into rows and slivers.
    void pack() noexcept {
        constexpr unsigned n=LensBands::count;
        unsigned a=0,b=0;
        float left=0,right=0,best=0;
        for(unsigned i=0;i<n;++i) {
            float l=0,r=1;
            for(unsigned j=i;j<n && spans_[j].l<spans_[j].r;++j) {
                l=std::max(l,spans_[j].l);r=std::min(r,spans_[j].r);
                if(r<=l) break;
                if(float(j+1-i)*(r-l)>best) {best=float(j+1-i)*(r-l);a=i;b=j+1;left=l;right=r;}
            }
        }
        unsigned outside=0,used=0;
        for(unsigned i=0;i<n;++i) outside+=(i<a || i>=b) && spans_[i].l<spans_[i].r;
        const unsigned core=b-a;
        unsigned group=1;
        while(core>=4 && 1+outside+2*((core+group-1)/group)>n) ++group;
        float sum=0;
        const auto put=[&](float l,unsigned top,float r,unsigned bottom) {
            if(!(r>l) || used>=n) return;
            bands_.rows[used++]={l,float(top)/n,r,float(bottom)/n};
            sum+=(r-l)*float(bottom-top)/n;
        };
        bands_.rows.fill({});
        if(core<4 || !switches::coverPack.on()) {
            for(unsigned i=0;i<n;++i) put(spans_[i].l,i,spans_[i].r,i+1);
        } else {
            put(left,a,right,b);
            for(unsigned i=0;i<n;++i) if(i<a || i>=b) put(spans_[i].l,i,spans_[i].r,i+1);
            // A sliver spans a few rows and is as wide as the widest of them.
            for(unsigned i=a;i<b;i+=group) {
                const unsigned end=std::min(b,i+group);
                float l=1,r=0;
                for(unsigned j=i;j<end;++j) {l=std::min(l,spans_[j].l);r=std::max(r,spans_[j].r);}
                put(l,i,left,end);
                put(right,i,r,end);
            }
        }
        bands_.fraction=bands_.measured=sum;
    }
public:
    // The circle row by row, before it is packed into rectangles.
    const std::array<Span,LensBands::count>& spans() const noexcept {return spans_;}
    // Tangents of the eye's field of view, left and down negative.
    const LensBands* select(const DynamicLevel& level,float left,float right,float down,float up,
                            const LensBands* visible) noexcept {
        if(level.rim<=0 || !switches::levelRim.on() || !(right>left && up>down) ||
           !std::isfinite(right-left) || !std::isfinite(up-down)) {
            // No circle: the headset's own cover, in fewer rectangles.
            if(!visible || !switches::coverPack.on()) return visible;
            for(unsigned i=0;i<LensBands::count;++i) spans_[i]={visible->rows[i].l,visible->rows[i].r};
            pack();
            return bands_.active() ? &bands_ : visible;
        }
        const float reach=level.rim*std::max({std::abs(left),std::abs(right),std::abs(down),std::abs(up)});
        float sum=0;
        for(unsigned i=0;i<LensBands::count;++i) {
            auto& row=spans_[i];
            row={0,0};
            // The row's line nearest to the axis decides its width, so a
            // row never loses a pixel that lies inside the circle.
            const float top=up-float(i)/LensBands::count*(up-down),bottom=up-float(i+1)/LensBands::count*(up-down);
            const float inner=top>=0 && bottom<=0 ? 0 : std::min(std::abs(top),std::abs(bottom));
            if(inner<reach) {
                const float half=std::sqrt(reach*reach-inner*inner);
                row.l=std::clamp((-half-left)/(right-left),0.f,1.f);
                row.r=std::clamp((half-left)/(right-left),0.f,1.f);
                if(visible) {
                    // The headset's cover is given row by row as well.
                    row.l=std::max(row.l,visible->rows[i].l);
                    row.r=std::min(row.r,visible->rows[i].r);
                }
                if(row.l>=row.r) row.l=row.r=0;
            }
            sum+=row.r-row.l;
        }
        // A circle that cuts almost nothing is not worth a second route.
        if(sum/LensBands::count>=.98f) return visible;
        pack();
        return bands_.active() ? &bands_ : visible;
    }
};
} // namespace vr
