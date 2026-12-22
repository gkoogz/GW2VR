#pragma once
#include "AnimationFrame.h"
#include "SceneEvidence.h"

namespace vr {
// Count commands actually submitted, after the pose upload and any
// fallback. A nearby character can also qualify. Keep the counters for
// each verified material group separate until both eyes have finished.
struct PlayerSubmission {
    struct Group {
        uint64_t time{};
        unsigned id{},pieces{},streams{},animated{},held{};
        bool split{};
        bool same(const Group& g) const noexcept {
            return id==g.id && time==g.time && pieces==g.pieces && streams==g.streams &&
                   animated==g.animated && held==g.held && split==g.split;
        }
    };
    std::array<Group,PlayerGeometry::maxPieces> groups{};
    unsigned count{},nearby{},fresh{};
    void note(unsigned group,bool streamed,uint64_t time,bool held) noexcept {
        ++nearby;
        fresh+=time && !held;
        if(!group) return;
        unsigned i=0;
        while(i<count && groups[i].id!=group) ++i;
        if(i==groups.size()) return;
        auto& g=groups[i];
        if(i==count) {++count;g.id=group;g.time=time;}
        g.split|=time!=g.time;
        ++g.pieces;
        g.streams+=streamed;
        g.animated+=time!=0;
        g.held+=held;
    }
};

class PlayerPresentation {
    PlayerSubmission left_{};
    uint64_t leftTime_{},last_{};
public:
    void submit(unsigned index,const PlayerSubmission& eye,uint64_t base,uint64_t now,
                scenery::PlayerEvidence& out) noexcept {
        if(!index) {left_=eye;leftTime_=now;return;}
        if(index!=1 || !base || !now || leftTime_!=now) return;
        leftTime_=0;
        ++out.pairs;
        out.presented=0;
        out.nearby+=eye.nearby;
        out.fresh+=eye.fresh;
        bool mismatch=left_.count!=eye.count || left_.nearby!=eye.nearby || left_.fresh!=eye.fresh;
        bool joined=false,mixed=false;
        uint64_t newest{};
        for(unsigned i=0;i<eye.count;++i) {
            const auto& g=eye.groups[i];
            mismatch|=!g.same(left_.groups[i]);
            if(!g.streams || g.pieces==g.streams) continue;
            joined=true;
            mixed|=g.split;
            out.parts+=g.pieces;
            out.streamed+=g.streams;
            out.animated+=g.animated;
            out.retained+=g.held;
            const uint64_t when=g.time?g.time:base;
            if(when<=now) {
                newest=std::max(newest,when);
                out.oldest=std::max(out.oldest,UINT(std::min<uint64_t>(UINT_MAX,now-when)));
            }
        }
        out.joined+=joined;
        out.mixed+=mixed;
        out.unequal+=mismatch;
        if(!mixed && !mismatch && newest) {
            out.presented=newest;
            out.changed+=newest!=last_;
            out.reversed+=newest<last_;
            last_=newest;
        }
    }
};
} // namespace vr
