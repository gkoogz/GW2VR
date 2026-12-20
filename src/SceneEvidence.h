#pragma once
#include <algorithm>
namespace vr::scenery {
// Only aggregate counts and maximum corrections leave the capture worker.
// All positional evidence and short-lived object IDs stay in memory.
struct Registration {
    unsigned examined{},matrices{},absolute{},relative{},inliers{},corrected{};
    float displacement{},degrees{};
};
struct Evidence {
    Registration fit;
    unsigned candidates{},confirmed{},retired{},missing{},held{},early{},supported{};
    unsigned stationary{},absent{},replayed{};
    void add(const Evidence& e) noexcept {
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
