#pragma once
#include "../src/Observer.h"
#include "ViewHistory.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace vr::scenery {
// At most three saved directions compete with the departing scene. This
// planner only proposes a reservation order. Callers still validate each
// view, enforce the same resource budgets and present newest first.
class AngleOrder {
    struct Entry {
        size_t id{};
        float x{},y{},z{},age{};
        ViewHistory::Fringe edges{};
        bool tried{},selected{};
        float separation(const Entry& a) const noexcept {
            return std::clamp(1.f-x*a.x-y*a.y-z*a.z,0.f,2.f);
        }
    };
    std::array<Entry,4> entries_{};
    size_t count_{};
    float dx_{},dy_{};
    unsigned admitted_{};
public:
    explicit AngleOrder(const CameraDelta& step) noexcept {
        // Saved forward in today's coordinates. Its opposite lateral
        // component is the leading edge of the latest actual camera turn.
        const auto& r=step.rotation;
        const float d=std::hypot(r[6],r[7]);
        if(d>.015f && r[8]>.5f) {dx_=-r[6]/d;dy_=-r[7]/d;}
    }
    void add(size_t id,const CameraDelta& pose,unsigned ageMs,ViewHistory::Fringe edges={}) noexcept {
        if(count_==entries_.size()) return;
        const auto& r=pose.rotation;
        entries_[count_++]={id,r[6],r[7],r[8],std::clamp(ageMs*.00025f,0.f,1.f),edges};
    }
    // Prefer opposite ends of the observed arc. When there is only room
    // for one, prefer the end in the direction of travel. Each next view
    // fills the largest remaining gap between admitted directions. The
    // primary is not a permanent anchor: a turn can cross it in one tick.
    template<class Admit> void reserve(Admit&& admit) noexcept {
        ViewHistory::Fringe covered;
        for(size_t pass=0;pass<count_;++pass) {
            float best=-10.f;
            Entry* choice=nullptr;
            for(size_t i=0;i<count_;++i) {
                auto& e=entries_[i];
                if(e.tried) continue;
                float gap=admitted_?2.f:0.f;
                for(size_t j=0;j<count_;++j) {
                    const auto& other=entries_[j];
                    if(!admitted_ && !other.tried) gap=std::max(gap,e.separation(other));
                    if(other.selected) gap=std::min(gap,e.separation(other));
                }
                const float lead=e.x*dx_+e.y*dy_;
                // Prefer a currently exposed lens edge to a small gain in
                // spacing. The same witness cannot earn that priority twice.
                const float edge=float((e.edges&~covered).count())/float(e.edges.size());
                // Once the two sides are protected, prefer the nearer
                // source for small remaining gaps. It can still supply
                // the narrow layer as soon as the camera moves again.
                const float nearby=admitted_>=2 ? .1f : -.05f;
                const float score=gap+edge+(admitted_?.06f:.28f)*lead+nearby*e.z-.04f*e.age;
                if(score>best) {choice=&e;best=score;}
            }
            if(!choice) return;
            choice->tried=true;
            choice->selected=admit(choice->id);
            if(choice->selected) covered|=choice->edges;
            admitted_+=choice->selected;
        }
    }
};
}
