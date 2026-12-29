#pragma once
#if !defined(GW2VR_MOTION_AUDIT) || !defined(GW2VR_CAPTURE_ROOT)
#error "Only in the storage-guarded motion host"
#endif
#include "MotionPose.h"
#include "CameraObservation.h"
#include "MotionLayers.h"
#include "MotionCoverage.h"
#include "CaptureStorage.h"
#include <cstdio>
#include <cstdint>

namespace vr::audit::motion {
// Only the XR worker writes. Start a second, explicitly claimed session
// only after the preceding worker has joined. Never read a display image.
inline double first{},seconds{};
inline unsigned take{},hertz=90;
inline bool depthTest{};
inline FILE* stream{};
inline bool timedOut() noexcept {
    return seconds>=duration || (cameraTest && cameraObservation.failed());
}
inline void close() noexcept {
    cameraObservation.close();
    if(stream) {std::fclose(stream);stream=nullptr;}
}
inline bool begin() noexcept {
    close();
    first=seconds=0;
    if(!storage::reserve(6*1024*1024)) return false;
    char path[MAX_PATH]{};
    if(sprintf_s(path,GW2VR_AUDIT_DIR "pace-%02u.tsv",++take)<0 ||
       fopen_s(&stream,path,"wx") || !stream) return false;
    Layers::requested=0;
    const auto marker=[&](const char* what) {
        return sprintf_s(path,GW2VR_AUDIT_DIR "%s-%02u",what,take)>0 && GetFileAttributesA(path)!=INVALID_FILE_ATTRIBUTES;
    };
    if(marker("camera")) {
        // Numeric only. The eye placement being measured runs on the
        // threaded True VR path. Reject conflicting motion experiments.
        if(GetFileAttributesA(GW2VR_AUDIT_DIR "worker")==INVALID_FILE_ATTRIBUTES ||
           GetFileAttributesA(GW2VR_AUDIT_DIR "depth")!=INVALID_FILE_ATTRIBUTES ||
           marker("sight") || marker("depth") || marker("pan") || marker("fast") ||
           !cameraObservation.open(take)) {close();return false;}
    }
    reference=marker("reference") && marker("sight")?0:-1;
    wide=marker("wide");
    swivel=marker("swivel");
    deskTrial.start(marker("pan"),marker("plain"));
    spaced=marker("spaced");
    pollPairs=marker("poll");
    eventPairs=0;eventWakes=0;
    fast=marker("fast");
    hertz=marker("eighty")?80:90;
    depthTest=marker("depth") && storage::reserve(Layers::budget);
    std::fprintf(stream,"s submit predict projected stage geometry thread scene source pair pairAge "
                        "sceneAge fresh gpu warp wait begin prepare eyes flush acquire end ease failed w h turnDeg moveMM outside interior lead dwell pose joints reversals mixed "
                        "draw fence gpuDone pickup decode queue upload build adopt programs buffers images blocks calls creates eligible reused saved waiting joining adjacent panTarget panNative panShown requestedHz "
                        "tiles recycled failedTiles tileBytes eventPairs eventWakes\n");
    return true;
}
template<class W>
inline void record(double submitted,const W& work,bool projected,bool staged,bool geometry,bool threaded,
                   unsigned scene,uint64_t source,uint64_t pair,double age,bool fresh,float warp,unsigned ease,
                   bool failed,unsigned w,unsigned h,double turn,double move,unsigned outside,unsigned interior,float lead,double dwell) noexcept {
    if(!stream) return;
    if(depthTest && seconds>=6.) {
        depthTest=false;Layers::requested=take;
        if(storage::reserve(1024*1024))Coverage::request=take;
    }
    if(!first && projected && (!geometry || scene)) {
        first=work.prediction;
        deskTrial.startClock();
    }
    std::fprintf(stream,"%.5f %.4f %.4f %d %d %d %d %u %llu %llu %.3f %u %d %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %u %d %u %u %.4f %.4f %u %u %.4f %.4f "
                 "%llu %u %u %u %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %u %u %u %u %u %.4f %.4f %u %.7f %.7f %.7f %u %u %u %u %u %u %u\n",
                 first?seconds:-1.,submitted,work.prediction,int(projected),int(staged),int(geometry),int(threaded),
                 scene,(unsigned long long)source,(unsigned long long)pair,age,work.age,int(fresh),
                 work.gpu,warp,work.wait,work.begin,work.prepare,work.eyes,work.flush,work.acquire,
                 work.submit,ease,int(failed),w,h,turn,move,outside,interior,lead,dwell,
                 (unsigned long long)work.packet.evidence.actor.presented,work.packet.evidence.actor.parts,
                 work.packet.evidence.actor.reversed,work.packet.evidence.actor.mixed,work.packet.draw,
                 work.packet.fence,work.packet.gpu,work.packet.pickup,work.packet.decode,work.packet.queue,
                 work.packet.upload,work.packet.build,work.packet.adopt,
                 costs.programs.load(),costs.buffers.load(),costs.images.load(),costs.blocks.load(),
                 costs.draws.load(),costs.creates.load(),Coverage::eligible.load(),Coverage::reused.load(),Coverage::saved.load(),
                 costs.waiting.load(),costs.joining.load(),unsigned(overlap.load()),deskTrial.wanted,deskTrial.drawn,deskTrial.shown,hertz,
                 costs.tiles.load(),costs.recycled.load(),costs.failedTiles.load(),costs.tileBytes.load(),
                 eventPairs.load(),eventWakes.load());
}
} // namespace vr::audit::motion
