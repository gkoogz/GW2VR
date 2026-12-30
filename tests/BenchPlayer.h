#pragma once
// Shared, small, append-free trace for comparing commits. This header is
// injected only into isolated build copies. It never enters the product.
#if !defined(GW2VR_BENCH_PLAYER) || !defined(GW2VR_CAPTURE_ROOT) || !defined(GW2VR_AUDIT_DIR)
#error "Requires a guarded benchmark copy of the player"
#endif
#include "CaptureStorage.h"
#include "TimingRig.h"
#include "MotionPose.h"
#include "AuditName.h"
#include <cstdio>
#include <memory>
#include <new>

namespace vr::audit::motion {
inline double first{},seconds{},turn{},shift{};
inline unsigned take{},hertz=90,deferredRefreshes{},testStalls{};
inline bool fenceClock{};
inline TimingRig rig;
inline FILE* trace{};
inline std::unique_ptr<char[]> buffer;
inline bool timedOut() noexcept {return seconds>=duration;}
inline void close() noexcept {
    if(trace)std::fclose(trace);
    trace=nullptr;
    buffer.reset();
}
inline bool begin() noexcept {
    close();
    first=seconds=turn=shift=0;
    deferredRefreshes=testStalls=0;
    if(++take>6 || !storage::reserve(TimingRig::paceBytes))return false;
    const auto marker=[](const char* key) {
        const auto path=AuditName::control(GW2VR_AUDIT_DIR,key,take);
        return path && GetFileAttributesA(path.path())!=INVALID_FILE_ATTRIBUTES;
    };
    if(!rig.select(marker))return false;
    hertz=rig.hz;
    glance=marker("glance");
    fenceClock=marker("fenceclock");
    const auto path=AuditName::table(GW2VR_AUDIT_DIR,"pace",take);
    if(!path || fopen_s(&trace,path.path(),"wx") || !trace)return false;
    buffer.reset(new(std::nothrow) char[TimingRig::paceBytes]());
    if(!buffer || std::setvbuf(trace,buffer.get(),_IOFBF,TimingRig::paceBytes)) {close();return false;}
    std::fputs("s submit predict projected stage geometry thread scene source pair pairAge sceneAge fresh "
               "gpu warp wait begin prepare eyes flush acquire end ease failed w h turnDeg moveMM "
               "lead dwell hz profile glance focused deferred\n",trace);
    return true;
}
template<class Pair,class Eyes>
inline void observe(const Pair& pair,const Eyes& view) noexcept {
    turn=shift=0;
    for(unsigned i=0;i<2;++i) {
        const auto& a=pair.seat.placed[i];
        const auto& b=view[i];
        float dot=0,d=0;
        for(int n=0;n<4;++n)dot+=a.orientation[n]*b.orientation[n];
        for(int n=0;n<3;++n) {float m=a.position[n]-b.position[n];d+=m*m;}
        turn=std::max(turn,114.591559*std::acos(std::min(1.f,std::abs(dot))));
        shift=std::max(shift,1000.*std::sqrt(d));
    }
}
template<class W>
inline void record(double submitted,const W& work,bool projected,bool staged,bool geometry,bool threaded,
                   unsigned scene,uint64_t source,uint64_t pair,double age,bool fresh,float warp,unsigned ease,
                   bool failed,unsigned w,unsigned h,float lead,double dwell,bool ownLoad) noexcept {
    if(!trace)return;
    if(!first && projected && (!geometry || scene))first=work.prediction;
    std::fprintf(trace,"%.5f %.4f %.4f %d %d %d %d %u %llu %llu %.3f %u %d "
                       "%.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %u %d %u %u %.4f %.4f "
                       "%.4f %.4f %u %u %d %d %u\n",
                 first?seconds:-1.,submitted,work.prediction,int(projected),int(staged),int(geometry),int(threaded),
                 scene,(unsigned long long)source,(unsigned long long)pair,age,unsigned(work.age),int(fresh),
                 work.gpu,warp,work.wait,work.begin,work.prepare,work.eyes,work.flush,work.acquire,work.submit,
                 ease,int(failed),w,h,turn,shift,lead,dwell,hertz,rig.id,int(glance),int(ownLoad),deferredRefreshes);
}
} // namespace vr::audit::motion
