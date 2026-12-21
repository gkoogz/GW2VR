#pragma once
#include <algorithm>
namespace vr::scenery {
// Only aggregate counts and maximum corrections leave the capture worker.
// All positional evidence and short-lived object IDs stay in memory.
struct PlayerEvidence {
    unsigned pairs{},nearby{},fresh{},joined{},parts{},streamed{},animated{},retained{};
    unsigned changed{},reversed{},mixed{},unequal{},oldest{};
    struct Repair {
        unsigned moved{},tagged{};
    } repair[2]{};
    void add(const PlayerEvidence& e) noexcept {
        pairs+=e.pairs;nearby+=e.nearby;fresh+=e.fresh;joined+=e.joined;
        parts+=e.parts;streamed+=e.streamed;animated+=e.animated;retained+=e.retained;
        changed+=e.changed;reversed+=e.reversed;mixed+=e.mixed;unequal+=e.unequal;
        oldest=std::max(oldest,e.oldest);
        for(unsigned i=0;i<2;++i) {
            repair[i].moved+=e.repair[i].moved;
            repair[i].tagged+=e.repair[i].tagged;
        }
    }
};
struct TravelEvidence {
    unsigned moving{},measured{},aligned{},translated{},rejected{},freshOnOlderScene{},continued{};
    void add(const TravelEvidence& e) noexcept {
        moving+=e.moving;measured+=e.measured;aligned+=e.aligned;
        translated+=e.translated;rejected+=e.rejected;
        freshOnOlderScene+=e.freshOnOlderScene;continued+=e.continued;
    }
};
struct Registration {
    unsigned examined{},matrices{},absolute{},relative{},inliers{},corrected{};
    float displacement{},degrees{};
    TravelEvidence travel;
};
struct Evidence {
    Registration fit;
    TravelEvidence poses;
    PlayerEvidence actor;
    unsigned candidates{},confirmed{},retired{},missing{},held{},early{},supported{};
    unsigned stationary{},absent{},replayed{};
    unsigned blockViews{},sharper{},fallback{},pressured{};
    void add(const Evidence& e) noexcept {
        fit.travel.add(e.fit.travel);poses.add(e.poses);actor.add(e.actor);
        blockViews+=e.blockViews;sharper+=e.sharper;
        fallback+=e.fallback;pressured+=e.pressured;
        fit.examined+=e.fit.examined;fit.matrices+=e.fit.matrices;
        fit.absolute+=e.fit.absolute;fit.relative+=e.fit.relative;
        fit.inliers+=e.fit.inliers;fit.corrected+=e.fit.corrected;
        fit.displacement=std::max(fit.displacement,e.fit.displacement);
        fit.degrees=std::max(fit.degrees,e.fit.degrees);
        supported+=e.fit.inliers!=0;
        candidates+=e.candidates;confirmed+=e.confirmed;retired+=e.retired;
        missing+=e.missing;held+=e.held;early+=e.early;
        stationary+=e.stationary;absent+=e.absent;replayed+=e.replayed;
    }
};
}
