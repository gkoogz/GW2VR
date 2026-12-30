#pragma once
#ifndef GW2VR_TEST_POSE_STORAGE
#error "Pose storage experiments are confined to the simulator and offline tests"
#endif
#include "PoseStorage.h"
#include <chrono>
#include <cstdio>

namespace vr::audit {
// Modes are chosen at packet reservation, never between rows.
struct PoseStorageTrial {
    using Counter=std::atomic<unsigned long long>;
    enum Mode: unsigned { Ordinary, CopyOnce, Recycle };
    std::atomic<unsigned> mode{};
    Counter packets{},requests{},hits{},plainBytes{},vertexBytes{};
    void arm(bool once=false,bool recycle=false) noexcept {
        mode.store(recycle?Recycle:once?CopyOnce:Ordinary,std::memory_order_relaxed);
    }
    void header(FILE* f) const noexcept {
        std::fputs(" psMode psPackets psRequests psHits psData psVb",f);
    }
    void record(FILE* f) const noexcept {
        std::fprintf(f," %u %llu %llu %llu %llu %llu",mode.load(),packets.load(),requests.load(),hits.load(),
                     plainBytes.load(),vertexBytes.load());
    }
};
inline PoseStorageTrial poseStorage;
} // namespace vr::audit
