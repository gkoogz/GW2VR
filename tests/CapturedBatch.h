#pragma once
#include "Snapshot.h"
#include "BetweenFrames.h"
#include "MatchedFrame.h"
#include "GroundMarks.h"
#include <chrono>
#include "SurfaceMesh.h"
#include "good_render.h"
#include "WalkAnchor.h"
#include "SceneryCatalog.h"
#include "AnimationFrame.h"
#include "ScenePipeline.h"
#include "SceneSlots.h"
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <utility>
namespace vr {
#if defined(GW2VR_LAB)
namespace lab { inline std::atomic<bool> shadowScenery{false}, wideCapture{false}; }
#endif
inline double monotonicMs() {
    return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct ShadowSurface {
    std::vector<SurfacePoint> points;
    std::vector<uint32_t> indices;
    size_t baselineCorners{};
};
class MaterialSources;
struct CapturedBatch {
    unsigned sequence{};
    std::shared_ptr<MaterialSources> registeredPrograms;
    unsigned eligible{},unknown{},staged{};
    unsigned effectsTested{},effectsStaged{};
    // Where the see-through draws of the scene left the way to the eyes: other
    // target, comparison or stencil, blend, raster state; then how many had a
    // state that can be drawn again, and of those a pixel program that can.
    std::array<unsigned,6> effectsPath{};
    bool mergeAngle{},expandedShadow{};
    ULONGLONG time{};
    good_render::Camera camera{};
    WalkAvatar avatar{};
    scenery::Evidence evidence{};
    scenery::Fringe fringe;
    std::shared_ptr<AnimationFeed> animation;
    std::vector<Snapshot> draws;
    std::vector<Snapshot> surfaces;
    std::vector<BetweenFrame> between;
    unsigned surfaceCandidates{},surfaceStaged{};
    std::array<unsigned,SurfaceRefusal::Reasons> surfaceRefused{};
    void splitSurfaceInputs() {
        if(!surfaceStaged) return;
        surfaces.reserve(surfaceStaged);
        auto kept=draws.begin();
        for(auto it=draws.begin();it!=draws.end();++it) {
            if(it->surfaceOnly) surfaces.push_back(std::move(*it));
            else {
                if(kept!=it) *kept=std::move(*it);
                ++kept;
            }
        }
        draws.erase(kept,draws.end());
    }
    std::vector<Snapshot> shadows; // simulator only, transient during calibration
    SurfaceMesh mesh;
    ShadowSurface supplement;
    good_render::Camera supplementCamera{};
    ULONGLONG supplementTime{};
    std::string supplementStatus;
    MatchedFrame matched,fx;
    GroundMarks marks;
    unsigned fxSeen{},fxDraws{},fxAdd{},fxSolid{},fxStart{};
    bool fxSingle{};
    HRESULT fxResult{};
    unsigned fxReadOnly{},fxBlendable{},fxEligible{};
    double began{}, readMs{}, stagingMs{};
    double sealedAt{},readAt{},publishedAt{};
    unsigned lane{}; // which set of shared surfaces carries this scene
    double gpuDoneAt{}; // zero when the driver offers no completion signal
};
// An atomic single-consumer handoff. No game objects are in this packet.
inline std::shared_ptr<CapturedBatch> queuedBatch;
// A scene and the end of the display wait can wake the same consumer.
// Keep publication and the condition-variable predicate under one lock.
// No resource destruction, copying, rendering, or runtime call under it.
inline std::mutex batchMutex;
inline std::condition_variable batchChanged;
// Only with overlapping captures. A finished scene waits here until the
// reader has taken the one before it, so none is lost or overtaken.
inline std::shared_ptr<CapturedBatch> followingBatch; // under batchMutex
inline void publishBatch(std::shared_ptr<CapturedBatch> packet,bool inOrder=false) {
    std::shared_ptr<CapturedBatch> previous;
    {
        std::lock_guard lock(batchMutex);
        if(inOrder && (followingBatch || std::atomic_load(&queuedBatch)))
            previous=std::exchange(followingBatch,std::move(packet));
        else previous=std::atomic_exchange(&queuedBatch,std::move(packet));
    }
    scenePipeline.published();
    if(previous) scenePipeline.replaced();
    batchChanged.notify_all();
}
// importedBatch permits one more capture after every shared surface
// has been copied. consumedBatch is still the end of the complete eye pair.
// The producer must wait for the newer sequence to be imported before it
// may replace that packet, even if the previous one is still displayed.
inline std::atomic<unsigned> consumedBatch{},importedBatch{};
inline bool canRecapture(unsigned id) {
    return id && (consumedBatch.load()==id || importedBatch.load()==id);
}
// With two captures the acknowledgement can already belong to a newer scene.
inline bool wasTaken(unsigned id) {
    return id && (consumedBatch.load()>=id || importedBatch.load()>=id);
}
inline std::shared_ptr<CapturedBatch> takeBatch() {
    std::lock_guard lock(batchMutex);
    return std::atomic_exchange(&queuedBatch,std::exchange(followingBatch,{}));
}
inline void clearBatches() {while(takeBatch()) {}}
}
