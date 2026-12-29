#pragma once
#ifndef GW2VR_MOTION_AUDIT
#error "Only in the storage-guarded motion experiment"
#endif
#include <atomic>
#include <chrono>
#include <cstdio>

namespace vr::audit {
// Independent clocks. Report elapsed CPU intervals on their own queue.
// Costs may overlap between capture, build and rendering. A hot import
// can speed up without freeing any display time. Never sum the queues.
struct UpdateCost {
    using Count=std::atomic<unsigned long long>;
    Count captures{},stage{},mapGeo{},mapImage{},copyGeo{},copyImage{},unpack{},calibrate{},history{},decoded{};
    Count builds{},pack{},placements{},surface{},uniformBytes{},ranges{},instances{},geometry{},indices{},group{};
    Count eyePasses{},issue{},eyeDraws{};
    static void ms(Count& dest,double t) noexcept {
        if(t>0 && t<60000)dest.fetch_add(static_cast<unsigned long long>(t*1000+.5),std::memory_order_relaxed);
    }
    template<class ClockPoint>
    static void elapsed(Count& dest,ClockPoint begin,ClockPoint end) noexcept {
        ms(dest,std::chrono::duration<double,std::milli>(end-begin).count());
    }
    static void header(FILE* f) {
        std::fputs(" scanCount stageUs mapGeoUs mapImageUs copyGeoUs copyImageUs unpackUs calibrateUs historyUs decodedUs"
                   " makeCount packUs placementsUs surfaceUs uniformBytes uniformRanges instanceUs geometryUs indexUs groupUs"
                   " eyePasses issueUs eyeDraws",f);
    }
    void record(FILE* f) const {
        std::fprintf(f," %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu"
                       " %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu"
                       " %llu %llu %llu",
                     captures.load(),stage.load(),mapGeo.load(),mapImage.load(),copyGeo.load(),copyImage.load(),
                     unpack.load(),calibrate.load(),history.load(),decoded.load(),
                     builds.load(),pack.load(),placements.load(),surface.load(),uniformBytes.load(),ranges.load(),
                     instances.load(),geometry.load(),indices.load(),group.load(),
                     eyePasses.load(),issue.load(),eyeDraws.load());
    }
};
inline UpdateCost updateCost;
}
