#pragma once
#include "SurfaceDepth.h"
#include "CaptureStorage.h"
// Bounded readback on the private test device only, before any HUD.
#include "FakeXR.h"
#include "View.h"
#include "ShorelineAudit.h"
#include "MotionAudit.h"
#ifdef GW2VR_FRAME_AUDIT
#include "StabilityTrace.h"
#include "AvatarTrace.h"
#include "LightTape.h"
#include "PassTrace.h"
#ifdef GW2VR_NAME_PROBE
#include "NameVisibilityProbe.h"
#endif
#endif
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace vr::lab {
inline std::atomic<bool> auditTurnGap{},auditTheater{};
class EyeAudit {
    struct Pose {float yaw,pitch;unsigned wait;};
    static constexpr Pose poses[]={
        {0,0,3000},{0,-.40f,2200},{0,-.40f,1800},
        {-.52f,-.27f,1550},{-1.22f,-.24f,2000},{-1.22f,-.24f,1800},
        {0,-.30f,2400},{.75f,-.22f,1800},{1.48f,-.20f,2500},
        {0,-.28f,2500},{0,.29f,1800},{0,-.50f,2000},{0,0,2600},
        {1.04719755f,-.22f,2000},{2.0943951f,-.22f,2000},{3.14159265f,-.22f,2000},
        {-2.0943951f,-.22f,2000},{-1.04719755f,-.22f,2000},{0,-.22f,2000},{0,0,1800},
        {0,0,8700}};
    unsigned n{};
    bool shoreline{};
    const bool checking=GetFileAttributesA(GW2VR_AUDIT_DIR "motion-check")!=INVALID_FILE_ATTRIBUTES;
    const bool gentle=checking && GetFileAttributesA(GW2VR_AUDIT_DIR "gentle")!=INVALID_FILE_ATTRIBUTES;
#ifdef GW2VR_FRAME_AUDIT
    const bool linkCheck=checking && GetFileAttributesA(GW2VR_AUDIT_DIR "stages")!=INVALID_FILE_ATTRIBUTES &&
                         GetFileAttributesA(GW2VR_AUDIT_DIR "compare-links")!=INVALID_FILE_ATTRIBUTES;
    const bool steady=checking && GetFileAttributesA(GW2VR_AUDIT_DIR "steady-images")!=INVALID_FILE_ATTRIBUTES;
    audit::StabilityTrace trace_;
    const bool surfaces_=steady && GetFileAttributesA(GW2VR_AUDIT_DIR "surface-trace")!=INVALID_FILE_ATTRIBUTES;
    audit::SurfaceTrace surfaces;
    audit::AvatarTrace torso;
    mutable audit::PassTrace passes_;
    bool passTrace_{},compareHits_{},traceOnly_{},micro_{},uncached_{},cached_{},noAnimation_{};
    struct Ground {unsigned pair,seq,draws,runs,read,candidates,staged,submitted,ready,refused,lane;};
    std::vector<Ground> ground_;
    struct LightStep {unsigned pair,eye,seq,action;};
    std::vector<LightStep> lightSteps_;
    struct LightUse {
        unsigned pair,seq,enabled,sun,nearMap,address,lamps,extra,patterns,height;
        float center,scale;
    };
    std::vector<LightUse> applied_;
    struct Drawn {unsigned pair,eye,seq,ready,reserved,submitted,instances,merged,ordinary;};
    std::vector<Drawn> drawn_;
public:
    bool uncached() const noexcept {return running && uncached_;}
    bool cached() const noexcept {return running && cached_;}
    bool noAnimation() const noexcept {return running && noAnimation_;}
    void lightStep(unsigned index,unsigned seq,unsigned action) {
        if(running && incident_ && lightSteps_.size()<lightSteps_.capacity())
            lightSteps_.push_back({unsigned(pairs.size()),index,seq,action});
    }
    template<class S> void measuredNormals(const S& stats,unsigned index,unsigned seq,bool ready) {
        if(running && drawn_.size()<drawn_.capacity())
            drawn_.push_back({unsigned(pairs.size()),index,seq,unsigned(ready),stats.reserved,stats.submitted,
                             stats.drawnInstances,stats.mergedInst,stats.ordinary});
    }
private:
    unsigned probeTime_{};
    bool closeups{};
#endif
    const bool skyline=checking && GetFileAttributesA(GW2VR_AUDIT_DIR "skyline")!=INVALID_FILE_ATTRIBUTES;
    const bool shoreSweep=skyline && GetFileAttributesA(GW2VR_AUDIT_DIR "shore-sweep")!=INVALID_FILE_ATTRIBUTES;
    bool surveyStop{},handTest{},circles{};
    const bool canopy=skyline && GetFileAttributesA(GW2VR_AUDIT_DIR "canopy")!=INVALID_FILE_ATTRIBUTES;
    // A separate bounded take compares every measured desktop depth
    // point with both reprojected eyes. Exclude the startup pose and
    // exchange the detailed shader snapshots for the two depth images.
    const bool visibility=checking && GetFileAttributesA(GW2VR_AUDIT_DIR "visibility")!=INVALID_FILE_ATTRIBUTES;
    // Reproduce the same path with depth witnesses or with two sets
    // of full material inputs. Mirroring yaw tests the other lens edge.
    const bool revolution=(visibility || skyline) &&
        GetFileAttributesA(GW2VR_AUDIT_DIR "revolution")!=INVALID_FILE_ATTRIBUTES;
    const bool reverseYaw=revolution && GetFileAttributesA(GW2VR_AUDIT_DIR "reverse-yaw")!=INVALID_FILE_ATTRIBUTES;
    const bool materials=skyline && !revolution &&
        GetFileAttributesA(GW2VR_AUDIT_DIR "materials")!=INVALID_FILE_ATTRIBUTES;
    audit::MotionCheck::StagePair stages_{};
    // Leave the normal render and motion trace untouched. A synchronous
    // stage readback can starve the pose feed in a timing control.
    const bool timingOnly=checking && GetFileAttributesA(GW2VR_AUDIT_DIR "timing-only")!=INVALID_FILE_ATTRIBUTES;
    static_assert(audit::Shoreline::count<=std::size(poses));
    ULONGLONG since{},last{};
    std::chrono::steady_clock::time_point poseStart{};
    bool record{};
    // One take per armed process. Never overwrite a take after a reset.
    static constexpr unsigned sweep[]={0,1,2,8,10,12,14,15,16,17,18,19};
    const bool series=GetFileAttributesA(GW2VR_AUDIT_DIR "series")!=INVALID_FILE_ATTRIBUTES;
    unsigned take{},stepIndex{};
    ULONGLONG pollAt{};
    bool running{},stationary{},burst{},track{},compact{},fixedHead{},river{},arc{},aim{},sway{},replay{};
    ULONGLONG nextAimCheck{};
    struct Frusta {
        Eye eye[2];
        float h{},v{};
        float position[3]{},avatar[3]{},up[3]{};
    } frusta_;
    // Keep the old observer from the very same pair as a control.
    // Only the test runtime records coordinates.
    struct OrbitControl {
        float native[3]{},arm[3]{};
        bool applied{};
    } orbit_;
    struct Pair {
        double now;
        ULONGLONG stamp;
        unsigned sequence;
        float headYaw,headPitch,desk,capturedYaw,capturedPitch,sourceYaw,sourcePitch;
        float x,y,z,right,up,forward,cursorX,cursorY;
        int sceneAge,sourceAge;
        float close,distant,angle,centre;
        bool early;
        Frusta frusta;
        OrbitControl orbit;
    };
    std::vector<Pair> pairs;
    void writePairs() {
        if(pairs.empty()) return;
        FILE* fp=nullptr;
#ifdef GW2VR_FRAME_AUDIT
        if(!ground_.empty() && !append(&fp,"ground.tsv") && fp) {
            std::fprintf(fp,"pair seq draws runs read candidates staged submitted ready refused lane\n");
            for(auto g:ground_) std::fprintf(fp,"%u %u %u %u %u %u %u %u %u %u %u\n",
                g.pair,g.seq,g.draws,g.runs,g.read,g.candidates,g.staged,g.submitted,g.ready,g.refused,g.lane);
            std::fclose(fp);
        }
        ground_.clear();
        if(!applied_.empty() && !append(&fp,"illumination.tsv") && fp) {
            std::fprintf(fp,"pair seq active shadow near address lights other masks height center scale\n");
            for(const auto& a:applied_) std::fprintf(fp,"%u %u %u %u %u %u %u %u %u %u %.9g %.9g\n",
                a.pair,a.seq,a.enabled,a.sun,a.nearMap,a.address,a.lamps,a.extra,a.patterns,a.height,a.center,a.scale);
            std::fclose(fp);
        }
        applied_.clear();
        if(!lightSteps_.empty() && !append(&fp,"light-steps.tsv") && fp) {
            std::fprintf(fp,"pair eye seq action\n");
            for(auto z:lightSteps_) std::fprintf(fp,"%u %u %u %u\n",z.pair,z.eye,z.seq,z.action);
            std::fclose(fp);
        }
        lightSteps_.clear();
        if(!drawn_.empty() && !append(&fp,"normals.tsv") && fp) {
            std::fprintf(fp,"pair eye seq ready reserved submitted instances merged ordinary\n");
            for(auto z:drawn_) std::fprintf(fp,"%u %u %u %u %u %u %u %u %u\n",
                z.pair,z.eye,z.seq,z.ready,z.reserved,z.submitted,z.instances,z.merged,z.ordinary);
            std::fclose(fp);
        }
        drawn_.clear();
#endif
        if(!append(&fp,"pairs.tsv") && fp) {
            std::fprintf(fp,"ms tick seq yaw pitch desk cy cp sy sp x y z dx dy dz px py sceneAge sourceAge close far\n");
            for(const auto& p:pairs) std::fprintf(fp,
                "%.3f %llu %u %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.5f %.5f %.5f %.5f %.5f %.5f %.6f %.6f %d %d %.4f %.4f\n",
                p.now-pairs.front().now,p.stamp,p.sequence,p.headYaw,p.headPitch,p.desk,p.capturedYaw,p.capturedPitch,
                p.sourceYaw,p.sourcePitch,p.x,p.y,p.z,p.right,p.up,p.forward,p.cursorX,p.cursorY,p.sceneAge,
                p.sourceAge,p.close,p.distant);
            std::fclose(fp);
        }
        if(checking && std::any_of(pairs.begin(),pairs.end(),[](const Pair& p){return p.orbit.applied;}) &&
           !append(&fp,"orbit.tsv") && fp) {
            std::fprintf(fp,"tick seq applied nativeX nativeY nativeZ reach rise side\n");
            for(const auto& p:pairs) {
                std::fprintf(fp,"%llu %u %d",p.stamp,p.sequence,int(p.orbit.applied));
                for(float x:p.orbit.native) std::fprintf(fp," %.9g",x);
                for(float x:p.orbit.arm) std::fprintf(fp," %.9g",x);
                std::fprintf(fp,"\n");
            }
            std::fclose(fp);
        }
        // Record the camera that generated the packet, not the newer
        // desktop frame carrying the pointer. This removes a timing guess
        // when testing alternate game settings on the same camera path.
        if(checking && !append(&fp,"frusta.tsv") && fp) {
            std::fprintf(fp,"tick seq h v camX camY camZ avatarX avatarY avatarZ"
                             " lX lY lZ lW lx ly lz ll lr ld lu rX rY rZ rW rx ry rz rl rr rd ru cUpX cUpY cUpZ\n");
            for(const auto& p:pairs) {
                const auto& f=p.frusta;
                std::fprintf(fp,"%llu %u %.9g %.9g",p.stamp,p.sequence,f.h,f.v);
                for(float x:f.position) std::fprintf(fp," %.9g",x);
                for(float x:f.avatar) std::fprintf(fp," %.9g",x);
                for(const auto& eye:f.eye) {
                    for(float x:eye.orientation) std::fprintf(fp," %.9g",x);
                    for(float x:eye.position) std::fprintf(fp," %.9g",x);
                    std::fprintf(fp," %.9g %.9g %.9g %.9g",eye.left,eye.right,eye.down,eye.up);
                }
                for(float x:f.up) std::fprintf(fp," %.9g",x);
                std::fputc('\n',fp);
            }
            std::fclose(fp);
        }
        if(checking && !append(&fp,"overlap.tsv") && fp) {
            std::fprintf(fp,"ms tick seq angle centre early\n");
            for(const auto& p:pairs) std::fprintf(fp,"%.3f %llu %u %.7f %.5f %u\n",
                p.now-pairs.front().now,p.stamp,p.sequence,p.angle,p.centre,unsigned(p.early));
            std::fclose(fp);
        }
        pairs.clear();
    }
    static fake::Head motion(float t) {
        // Same scripted XR pose for every run. Changes of direction,
        // ordinary scanning, fast turns and a return to level at rest.
        const auto ramp=[&](float from,float duration){
            return .5f-.5f*std::cos(3.14159265f*std::clamp((t-from)/duration,0.f,1.f));
        };
        const float yaw=.87f*ramp(1.2f,1.1f)-1.74f*ramp(2.5f,2.1f)+.87f*ramp(4.9f,.9f)
            +1.35f*ramp(6.6f,.62f)-2.7f*ramp(7.9f,1.24f)+1.35f*ramp(9.8f,.62f)
            +6.2831853f*std::clamp((t-11.4f)/5.f,0.f,1.f)
            -.85f*ramp(17.5f,.24f)+.85f*ramp(18.7f,.24f);
        const float pitch=-.26f*ramp(1.2f,.7f)+.42f*ramp(2.8f,1.5f)-.16f*ramp(5.f,.8f)
            +.19f*ramp(6.6f,.65f)-.44f*ramp(8.1f,1.f)+.25f*ramp(9.8f,.65f);
        return {std::remainder(yaw,6.2831853f),pitch};
    }
    unsigned originMode=3;
    std::string directory=GW2VR_AUDIT_DIR;
    int append(FILE** fp,const char* name) const {
        return fopen_s(fp,(directory+name).c_str(),"a");
    }
    bool ready(ULONGLONG now) {
        if(checking && !series) {fake::finishAudit();return false;}
        if(!series || running) return true;
        if(now<pollAt) return false;
        if(take>=999) {fake::finishAudit();return false;}
        pollAt=now+250;
        char path[640];
        std::snprintf(path,sizeof path,GW2VR_AUDIT_DIR "series/%02u/",take+1);
        directory=path;
        if(GetFileAttributesA((directory+"ready").c_str())==INVALID_FILE_ATTRIBUTES) {
            fake::finishAudit();
            return false;
        }
        if(GetFileAttributesA((directory+"started").c_str())!=INVALID_FILE_ATTRIBUTES) {
            ++take;
            pollAt=0;
            return false;
        }
        FILE* fp=nullptr;
        if(fopen_s(&fp,(directory+"started").c_str(),"wx") || !fp) {
            fake::finishAudit();
            return false;
        }
        std::fclose(fp);
        ++take;
        running=true;
        since=now;
        poseStart=std::chrono::steady_clock::now();
        stepIndex=0;
        // An isolated stereo pair lets an observer compare the same selected
        // ally without changing the camera or using the coincident control.
        stationary=GetFileAttributesA((directory+"still").c_str())!=INVALID_FILE_ATTRIBUTES;
        burst=GetFileAttributesA((directory+"burst").c_str())!=INVALID_FILE_ATTRIBUTES;
        originMode=GetFileAttributesA((directory+"exact").c_str())!=INVALID_FILE_ATTRIBUTES ? 2u :
                   GetFileAttributesA((directory+"steady").c_str())!=INVALID_FILE_ATTRIBUTES ? 1u :
                   GetFileAttributesA((directory+"fixed").c_str())!=INVALID_FILE_ATTRIBUTES ? 0u : 3u;
        track=GetFileAttributesA((directory+"track").c_str())!=INVALID_FILE_ATTRIBUTES;
        fixedHead=GetFileAttributesA((directory+"rest").c_str())!=INVALID_FILE_ATTRIBUTES;
        compact=GetFileAttributesA((directory+"compact").c_str())!=INVALID_FILE_ATTRIBUTES;
        river=GetFileAttributesA((directory+"river").c_str())!=INVALID_FILE_ATTRIBUTES;
        arc=GetFileAttributesA((directory+"arc").c_str())!=INVALID_FILE_ATTRIBUTES;
        sway=GetFileAttributesA((directory+"sway").c_str())!=INVALID_FILE_ATTRIBUTES;
        aim=sway || GetFileAttributesA((directory+"aim").c_str())!=INVALID_FILE_ATTRIBUTES;
        replay=GetFileAttributesA((directory+"replay").c_str())!=INVALID_FILE_ATTRIBUTES;
        shoreline=GetFileAttributesA((directory+"shoreline").c_str())!=INVALID_FILE_ATTRIBUTES;
        if(shoreline) {
            arc=compact=true;
            stationary=track=fixedHead=aim=river=sway=replay=false;
        }
        nextAimCheck=now+1000;
        burst=burst || arc;
        stationary=stationary || aim || track || fixedHead || (river && !burst);
        pairs.clear();pairs.reserve(3200);
        n=stationary ? 12 : sweep[0];
        if(checking) {
            // A fixed number of poses independent of the source refresh rate.
            n=0;compact=true;stationary=arc=shoreline=false;
#ifdef GW2VR_FRAME_AUDIT
            surveyStop=landscape_ && GetFileAttributesA((directory+"vista").c_str())!=INVALID_FILE_ATTRIBUTES;
            passTrace_=landscape_ && GetFileAttributesA((directory+"pass-trace").c_str())!=INVALID_FILE_ATTRIBUTES;
            compareHits_=passTrace_ && GetFileAttributesA((directory+"compare-hits").c_str())!=INVALID_FILE_ATTRIBUTES;
            traceOnly_=passTrace_ && GetFileAttributesA((directory+"trace-only").c_str())!=INVALID_FILE_ATTRIBUTES;
            if(passTrace_) {
                passes_.configure(directory);
                if(passes_.ground()) ground_.reserve(2048);
            }
            circles=GetFileAttributesA((directory+"circles").c_str())!=INVALID_FILE_ATTRIBUTES;
            handTest=GetFileAttributesA((directory+"hand").c_str())!=INVALID_FILE_ATTRIBUTES;
            closeups=handTest && GetFileAttributesA((directory+"torso").c_str())!=INVALID_FILE_ATTRIBUTES;
            lightTest_=landscape_ && !surveyStop && !channels_ &&
                       GetFileAttributesA((directory+"light-history").c_str())!=INVALID_FILE_ATTRIBUTES;
            incident_=lightTest_ && GetFileAttributesA((directory+"incident-inputs").c_str())!=INVALID_FILE_ATTRIBUTES;
            separation_=incident_ && GetFileAttributesA((directory+"separation-inputs").c_str())!=INVALID_FILE_ATTRIBUTES;
            applied_.clear();
            if(incident_) applied_.reserve(2048);
            drawn_.clear();
            if(incident_) drawn_.reserve(4096);
            lightSteps_.clear();
            if(incident_) lightSteps_.reserve(4096);
            auto flag=[&](const char* name){return incident_ && GetFileAttributesA((directory+name).c_str())!=INVALID_FILE_ATTRIBUTES;};
            micro_=flag("micro-head");
            uncached_=flag("shade-every");
            cached_=flag("shade-scene");
            noAnimation_=flag("without-pose-updates");
            probeTime_=0;
            if(incident_) {
                for(const auto* name:{"light-rest","surface-guide","half-estimates","ordinary-normals","layered-normals","true-light","fixed-join","half-shadow","steady-shadows","ripple-mips","colour-mips","late-mips",
                                     "eye-bloom","unmix-edges","own-edges"})
                    LiveSwitch::set(name,GetFileAttributesA((directory+"without-"+name).c_str())==INVALID_FILE_ATTRIBUTES);
            }
#endif
            // A pose marker selects one detailed sample while replaying
            // exactly the original sweep. Resolve it once, before motion.
            unsigned probe=0;
            if(skyline && !visibility) {
                for(unsigned i=1;i<audit::MotionCheck::snapshots;++i)
                    if(GetFileAttributesA((directory+"probe-"+std::to_string(i)).c_str())!=INVALID_FILE_ATTRIBUTES) {
                        probe=i;break;
                    }
            }
            stages_=audit::MotionCheck::stages(revolution,
                GetFileAttributesA((directory+"side-stage").c_str())!=INVALID_FILE_ATTRIBUTES,probe);
#ifdef GW2VR_FRAME_AUDIT
            if(incident_ && skyline && !fixedHead && !handTest && probe && probe<audit::MotionCheck::snapshots-1) {
                using Check=audit::MotionCheck;
                for(unsigned t=Check::times[probe-1]+100;Check::canProbe(probe,t);t+=25)
                    if(GetFileAttributesA((directory+"sample-"+std::to_string(t)).c_str())!=INVALID_FILE_ATTRIBUTES) {
                        probeTime_=t;
                        break;
                    }
            }
#endif
            audit::motionCheck.observerOnly=!revolution &&
                GetFileAttributesA((directory+"physical").c_str())==INVALID_FILE_ATTRIBUTES;
            fake::setHead({});
            return true;
        }
        fake::setHead(shoreline?audit::Shoreline::pose(0):
            aim?fake::Head{.20f,-.06f}:river?fake::Head{-1.23f,-.12f}:fake::Head{});
        return true;
    }
    struct Exposure {
        ComPtr<ID3D11Texture2D> staging;
        D3D11_TEXTURE2D_DESC d{};
        std::string path;
        bool bytes,bgr,curve;
        bool tagged() const noexcept {return d.Format==DXGI_FORMAT_R32G8X24_TYPELESS;}
        size_t size() const noexcept {return size_t(d.Width)*d.Height*(curve?16:tagged()?8:4);}
        bool save(ID3D11DeviceContext* ctx) const {
            if(!vr::audit::storage::reserve(size()+4096)) return false;
            const size_t pitch=size_t(d.Width)*(curve?16:4);
            std::vector<unsigned char> buffer(pitch*d.Height);
            D3D11_MAPPED_SUBRESOURCE m{};
            if(FAILED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m))) return false;
            for(unsigned y=0;y<d.Height;++y) {
                auto* out=buffer.data()+size_t(y)*pitch;
                const auto* row=static_cast<const unsigned char*>(m.pData)+size_t(y)*m.RowPitch;
                // Keep the .f32 audit contract for the private D32/S8
                // reference. No stencil labels enter saved depth images.
                if(tagged()) for(unsigned x=0;x<d.Width;++x) std::memcpy(out+4*x,row+8*x,4);
                else std::memcpy(out,row,pitch);
            }
            ctx->Unmap(staging.Get(),0);
            FILE* fp=nullptr;
            if(fopen_s(&fp,path.c_str(),"wb") || !fp) return false;
            bool ok=true;
            if(bytes) {
                ok=std::fprintf(fp,"P6\n%u %u\n255\n",d.Width,d.Height)>0;
                for(size_t i=0;i<buffer.size()/4;++i) {
                    const auto p=buffer.data()+4*i;
                    const unsigned char rgb[]={p[bgr?2:0],p[1],p[bgr?0:2]};
                    std::memcpy(buffer.data()+i*3,rgb,3);
                }
            }
            const size_t pixels=size_t(d.Width)*d.Height;
            ok=ok && std::fwrite(buffer.data(),bytes?3:curve?16:4,pixels,fp)==pixels;
            return !std::fclose(fp) && ok;
        }
    };
#ifdef GW2VR_FRAME_AUDIT
    // Developer-only. Freeze a bounded set of inputs at draw time, then
    // drain the staging resources after the final pose and timing sample.
    // No mapped texture crosses threads or holds a game-owned resource.
    mutable std::vector<Exposure> pendingImages_;
    mutable size_t pendingBytes_{};
    mutable bool imageError_{};
    const bool allStages_=GetFileAttributesA(GW2VR_AUDIT_DIR "stages")!=INVALID_FILE_ATTRIBUTES;
    // A matched level/tilted pair for terrain and refraction. Save draw
    // ownership and the two depth decisions before and after transmission
    // at native resolution. The other ten poses keep the small motion trace.
    const bool landscape_=allStages_ && skyline && !visibility && !linkCheck &&
        GetFileAttributesA(GW2VR_AUDIT_DIR "landscape")!=INVALID_FILE_ATTRIBUTES;
    const bool fieldsOnly_=allStages_ && canopy && !linkCheck && !visibility &&
                           GetFileAttributesA(GW2VR_AUDIT_DIR "compare-fields")!=INVALID_FILE_ATTRIBUTES;
    const bool inputs_=fieldsOnly_ || (allStages_ && canopy && !linkCheck && !visibility &&
                       GetFileAttributesA(GW2VR_AUDIT_DIR "compare-input")!=INVALID_FILE_ATTRIBUTES);
    // Exchange two intermediate previews for the four-channel light
    // and normal observations without increasing the staging budget.
    const bool channels_=checking && skyline && !visibility && allStages_ &&
                         GetFileAttributesA(GW2VR_AUDIT_DIR "light-channels")!=INVALID_FILE_ATTRIBUTES;
    bool lightTest_{},incident_{},separation_{};
    audit::LightTape lightTape_[2];
    audit::LightInputs inputsTape_[2];
    bool saveImages(ID3D11DeviceContext* ctx) noexcept {
        for(auto& tape:inputsTape_) {
            try {if(!tape.save(ctx)) imageError_=true;} catch(...) {imageError_=true;}
            tape={};
        }
        for(auto& tape:lightTape_) {
            try {if(!tape.save(ctx)) imageError_=true;} catch(...) {imageError_=true;}
            tape={};
        }
        for(auto& shot:pendingImages_) {
            try {if(!shot.save(ctx)) imageError_=true;} catch(...) {imageError_=true;}
            shot.staging.Reset();
        }
        pendingImages_.clear();pendingBytes_=0;
        return !imageError_;
    }
#endif
    void write(ID3D11DeviceContext* ctx,ID3D11View* view,unsigned index,const char* name) const noexcept {
        if(timingOnly || !view) return;
#ifdef GW2VR_FRAME_AUDIT
        if(traceOnly_) return;
        if(closeups && n!=0 && n!=11) return;
        if(surveyStop && (std::strcmp(name,"world") && std::strcmp(name,"depth") &&
           std::strcmp(name,"native-depth") && std::strcmp(name,"final"))) return;
        if(landscape_ && (!samplePasses() || (index && std::strcmp(name,"final")))) return;
        // A separation study needs the two colours straddling the late
        // draws, both measured depths, and the result before grading.
        // Keep the two-pose limit and the original staging guard.
        if(landscape_ && !separation_ && (!std::strcmp(name,"coverage") || !std::strcmp(name,"accepted") ||
           !std::strcmp(name,"fx") || !std::strcmp(name,"composed") || !std::strcmp(name,"graded") ||
           (!lightTest_ && !std::strcmp(name,"clean")) || !std::strcmp(name,"after") || !std::strcmp(name,"before"))) return;
        if(lightTest_ && (!std::strncmp(name,"mirror",6) || (!separation_ && !std::strcmp(name,"effect-depth")) ||
                          !std::strcmp(name,"refracted"))) return;
        if(linkCheck && std::strncmp(name,"links-",6) && std::strcmp(name,"world") &&
           (std::strcmp(name,"final") || !samplePasses())) return;
        if(checking && !allStages_ && std::strcmp(name,"final") && std::strcmp(name,"world")) return;
#endif
        try {
            ComPtr<ID3D11Resource> resource;
            ComPtr<ID3D11Device> device;
            ComPtr<ID3D11Texture2D> texture;
            view->GetResource(&resource);
            if(!resource || FAILED(resource.As(&texture))) return;
            texture->GetDevice(&device);
            D3D11_TEXTURE2D_DESC d{};
            texture->GetDesc(&d);
            const auto f=d.Format;
            const bool bgr=f==87 || f==90 || f==91;
            const bool packed=!std::strcmp(name,"light-bgra") || !std::strcmp(name,"normal-bgra");
            if(packed && !bgr) return;
            const bool bytes=bgr || f==27 || f==28 || f==29;
            const bool depth=f==39 || f==40 || f==41 || f==DXGI_FORMAT_R32G8X24_TYPELESS;
            const bool sky=f==DXGI_FORMAT_R32_UINT && !std::strcmp(name,"sky-atlas");
            const bool curve=f==DXGI_FORMAT_R32G32B32A32_FLOAT && d.Height==1 &&
                (d.Width==7 || (d.Width==1 && !std::strcmp(name,"display-spread")));
            if(d.SampleDesc.Count!=1 || d.ArraySize!=1 || d.MipLevels!=1 || (!bytes && !depth && !curve && !sky)) return;
            d.Usage=D3D11_USAGE_STAGING;
            d.BindFlags=d.MiscFlags=0;
            d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            char path[640];
            std::snprintf(path,sizeof path,"%s%02u-%u-%s.%s",directory.c_str(),n,index,name,packed?"bgra":bytes?"ppm":sky?"u32":"f32");
            Exposure shot{nullptr,d,path,bytes && !packed,bgr,curve};
#ifdef GW2VR_FRAME_AUDIT
            if(checking && (pendingImages_.size()>=80 || pendingBytes_+shot.size()>(size_t(1280)<<20))) {
                imageError_=true;return;
            }
#endif
            if(FAILED(device->CreateTexture2D(&d,nullptr,&shot.staging))) {
#ifdef GW2VR_FRAME_AUDIT
                imageError_=true;
#endif
                return;
            }
            ctx->CopyResource(shot.staging.Get(),texture.Get());
#ifdef GW2VR_FRAME_AUDIT
            if(checking) {
                pendingBytes_+=shot.size();
                pendingImages_.push_back(std::move(shot));
                return;
            }
#endif
            shot.save(ctx);
        } catch(...) {
#ifdef GW2VR_FRAME_AUDIT
            imageError_=true;
#endif
        }
    }
public:
#ifdef GW2VR_NAME_PROBE
    audit::NameVisibilityProbe names;
    unsigned labelRun() const {return running?take:0;}
    unsigned labelPicture() const {return unsigned(pairs.size());}
#endif
    // Separate test instance. Exercise the actual Live Depth render,
    // including HUD and mouse, only when explicitly requested in a lab run.
    void theater(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,unsigned index,
                 const FrameInfo& f,const Eye& eye,Lens aperture) {
        static constexpr fake::Head movement[]={{},{1.55f,.28f},{-1.75f,-.27f,.25f,-.16f,.12f},
            {3.1f,0.f},{.35f,.54f},{-.93f,-.52f},{-.5f,.25f,.11f,-.3f,.17f},{}};
        if(!auditTheater || n>=std::size(movement)) return;
        if(!index) {
            const auto now=GetTickCount64();
            if(!since) {
                directory=GW2VR_AUDIT_DIR "theater/";
                since=now;
                fake::setHead(movement[0]);
            }
            record=now>=since+1750;
        }
        if(!record) return;
        write(ctx,rt,index,"final");
        FILE* fp=nullptr;
        if(!append(&fp,"eyes.tsv") && fp) {
            std::fprintf(fp,"%u %u %llu %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f\n",
                n,index,GetTickCount64(),fake::currentYaw(),fake::currentPitch(),aperture.tanX,aperture.tanY,
                eye.position[0],eye.position[1],eye.position[2],eye.orientation[0],eye.orientation[1],
                eye.orientation[2],eye.orientation[3],f.cursorX,f.cursorY,
                f.camera.front[0],f.camera.front[1],f.camera.front[2],eye.left,eye.right);
            std::fclose(fp);
        }
        if(index) {
            record=false;
            since=GetTickCount64();
            if(++n<std::size(movement)) fake::setHead(movement[n]);
            else {
                fake::setHead({});
                auditTheater=false;
                const char* receipt=vr::audit::storage::stopped()?"incomplete-storage":"complete";
                if(!append(&fp,receipt) && fp) std::fclose(fp);
                fake::finishAudit();
            }
        }
    }
    void orbit(const float* position,float reach,float rise,float side,bool applied) noexcept {
        orbit_={{position[0],position[1],position[2]},{reach,rise,side},applied};
    }
#ifdef GW2VR_FRAME_AUDIT
    void observeLight(ID3D11DeviceContext* ctx,const LitStereo& lit,const Sample& frame,
                      UINT w,UINT h,const ShineInput& shine,bool glass) noexcept {
        if(running && incident_ && applied_.size()<applied_.capacity() &&
           (applied_.empty() || applied_.back().seq!=frame.info.sequence)) {
            LightUse u{unsigned(pairs.size()),unsigned(frame.info.sequence),unsigned(lit.usesTrueLight())};
            u.center=shine.center[3];
            if(const auto& t=shine.lamps) {
                u.sun=shine.shadow?t->shadowHeight:0;
                u.nearMap=t->nearColumns;
                u.address=unsigned(t->worldAddress);
                u.lamps=unsigned(t->lamps.size());
                u.extra=t->otherLamps;
                u.scale=t->sun[0][0];
                if(shine.patterns) {
                    u.height=t->patternHeight;
                    for(const auto& p:t->projections) u.patterns+=p.tile[2]>0;
                }
            }
            applied_.push_back(u);
        }
        if(!lightTest_ || !record || timingOnly || !samplePasses()) return;
        try {
            const auto stem=directory+(n<10?"0":"")+std::to_string(n)+"-0-";
            if(!lightTape_[n?1:0].capture(ctx,lit.lightObservations(),frame.info,w,h,stem+"lights.bin")) imageError_=true;
            if(incident_ && !lit.saveInputs(ctx,frame,shine,glass,inputsTape_[n?1:0],stem+"incident.bin")) imageError_=true;
            if(incident_) write(ctx,shine.normals,0,"normal-bgra");
        } catch(...) {imageError_=true;}
    }
    template<class S> void groundInputs(ID3D11DeviceContext* ctx,const Sample& f,const S& s) {
        if(!running || !passTrace_ || !passes_.ground() || ground_.size()>=2048) return;
        unsigned refused=0;
        for(unsigned count:s.markRefused) refused+=count;
        const unsigned pair=unsigned(pairs.size());
        ground_.push_back({pair,s.id,s.markDraws,s.markRuns,s.marksRead,s.surfaceCandidates,
                           s.surfaceStaged,s.surfaceSubmitted,s.nativeReady,refused,s.captureLane});
        if(pair && pairs.back().now-pairs.front().now>=1200)
            passes_.inputs(ctx,pair,s.id,f,directory);
    }
    bool tracingEye(unsigned index) const noexcept {
        return passTrace_ && running && (index==0 || (index==1 && passes_.stereo()));
    }
    void inspectPasses(ID3D11DeviceContext* ctx,const Sample& frame,UINT seq,const Eye& eye,
                       ID3D11ShaderResourceView* eyeZ,unsigned index) {
        if(!passTrace_ || !running) return;
        const auto i=unsigned(pairs.size());
        passes_.begin(i,seq,i ? pairs.back().now-pairs.front().now : 0.,index);
        passes_.sample(ctx,frame.auditSource?frame.auditSource.Get():frame.world.Get(),i,
                       audit::PassTrace::Desktop,directory);
        passes_.sample(ctx,frame.world.Get(),i,audit::PassTrace::Separated,directory);
        if(compareHits_ && frame.auditSource)
            passes_.compare(ctx,i,frame.auditSource.Get(),frame.depth.Get(),eyeZ,eye,frame.info.lens,
                            frame.info.zFar,directory,frame.separated?frame.world.Get():nullptr);
    }
    void inspectWindow(ID3D11DeviceContext* ctx,ID3D11View* view,audit::PassTrace::Stage stage) {
        if(passTrace_ && passes_.windows() && running && view)
            passes_.sample(ctx,view,unsigned(pairs.size()),stage,directory);
    }
    bool inspectPlayer() const {return running && closeups;}
    void character(ID3D11DeviceContext* ctx,ID3D11View* target,const good_render::Camera& cam,
                   const float* feet,const Eye* eye,audit::AvatarTrace::Stage layer,unsigned seq,
                   Lens lens={}) noexcept {
        if(running && closeups)
            torso.sample(ctx,target,cam,feet,eye,lens,layer,unsigned(pairs.size()),seq,directory);
    }
    void surface(ID3D11DeviceContext* ctx,ID3D11ShaderResourceView* before,ID3D11ShaderResourceView* painted,
                 float farZ,UINT w,UINT h,unsigned index,unsigned sequence,const Eye& view) noexcept {
        float axis[4]{};
        if(surfaces_ && running && LitStereo::depthAxis(view,w,h,axis))
            surfaces.sample(ctx,before,painted,farZ,w,h,unsigned(pairs.size()),index,sequence,directory,axis);
    }
#endif
    void lens(unsigned index,const Eye& eye,float h,float v) noexcept {
        if(!checking || index>=2) return;
        frusta_.eye[index]=eye;
        frusta_.h=h;frusta_.v=v;
    }
    template<class Observer,class Overlap>
    void observe(unsigned seq,ULONGLONG time,float desk,const Observer& o,const good_render::Camera& c,
                 const FrameInfo* source,const Overlap& overlap,bool early) {
        if(!running || !o.valid || pairs.size()>=10000) return;
        const auto t=GetTickCount64();
        const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
        const auto yaw=[](const auto& cam){return -std::atan2(cam.front[0],cam.front[2]);};
        const auto pitch=[](const auto& cam){return std::asin(std::clamp(cam.front[1],-1.f,1.f));};
        const auto& p=o.pos;
        const auto& s=source?source->camera:c;
        for(unsigned k=0;k<3;++k) {
            frusta_.position[k]=c.position[k];
            frusta_.up[k]=c.up[k];
            frusta_.avatar[k]=o.avatar[k];
        }
        pairs.push_back({ms,t,seq,fake::currentYaw(),fake::currentPitch(),desk,yaw(c),pitch(c),yaw(s),pitch(s),
            p[0],p[1],p[2],p[0]-s.position[0],p[1]-s.position[1],p[2]-s.position[2],
            source?source->cursorX:-1.f,source?source->cursorY:-1.f,int(t-time),
            source?int(t-source->capturedMs):-1,overlap.close,overlap.distant,overlap.angle,overlap.centre,early,frusta_,orbit_});
        orbit_={};
    }
    unsigned cameraMode(unsigned fallback) const {return originMode<=2 ? originMode : fallback;}
#ifdef GW2VR_FRAME_AUDIT
    void history(unsigned sequence,const NativeStereo& scene,bool active) const {
        if(!record || !checking || !(revolution || landscape_)) return;
        FILE* fp=nullptr;
        if(append(&fp,"history.tsv") || !fp) return;
        const auto slot=[&](unsigned index,uint64_t time,bool shown,const good_render::Camera& c,size_t bytes,
                            unsigned rigid,unsigned instanced,unsigned skipped) {
            std::fprintf(fp,"%u %u %u %u %u %llu %u %.7g %.7g %.7g %zu %u %u %u\n",n,sequence,unsigned(active),
                unsigned(scene.rollingBudgetDrops()),index,time,unsigned(shown),c.front[0],c.front[1],c.front[2],
                bytes,rigid,instanced,skipped);
        };
        slot(0,0,active,{},scene.primaryBytes(),unsigned(scene.count()-scene.rollingDraws()),0,0);
        scene.historySlots(slot);
        std::fclose(fp);
    }
    bool traceLate(LateTrace& trace,LateTrace::Pass pass=LateTrace::Pass::Eye) const {
        if(!checking || !record || visibility || n!=(skyline?stages_.trace:11u) ||
           GetFileAttributesA((directory+"late-trace").c_str())==INVALID_FILE_ATTRIBUTES) return false;
        if(pass==LateTrace::Pass::Control &&
           GetFileAttributesA((directory+"depth-control").c_str())==INVALID_FILE_ATTRIBUTES) return false;
        trace.arm(directory,n,pass);
        return true;
    }
#endif
    template<class Observer>
    void pointer(unsigned index,const FrameInfo* f,const Observer& o,const good_render::Camera& c) const {
#ifdef GW2VR_FRAME_AUDIT
        if(handTest && running && !index) {
            FILE* cursor=nullptr;
            if(!append(&cursor,"tip.tsv") && cursor) {
                std::fprintf(cursor,"%u %llu %d",unsigned(pairs.size()),GetTickCount64(),int(f!=nullptr));
                if(f) {
                    auto& t=f->cursorContact;
                    std::fprintf(cursor," %llu %.8g %.8g %.8g %.8g %.8g %.8g %.8g",f->capturedMs,
                        f->cursorX,f->cursorY,t.x,t.y,t.z,f->lens.tanX,f->lens.tanY);
                    for(int k=0;k<3;++k)
                        std::fprintf(cursor," %.9g %.9g %.9g %.9g",f->camera.position[k],f->camera.front[k],
                                     f->camera.up[k],o.pos[k]);
                }
                std::fputc('\n',cursor);std::fclose(cursor);
            }
        }
#endif
        if(!record || index || (checking && !visibility)) return;
        FILE* out=nullptr;
        if(!append(&out,"origin.tsv") && out) {
            std::fprintf(out,"%u %u %.6f %.6f %.6f %.6f %.6f %.6f %.8f %.8f\n",
                         n,originMode,o.pos[0]-c.position[0],o.pos[1]-c.position[1],o.pos[2]-c.position[2],
                         o.pos[0]-o.avatar[0],o.pos[1]-o.avatar[1],o.pos[2]-o.avatar[2],
                         f?f->cursorX:-1.f,f?f->cursorY:-1.f);
            std::fclose(out);
        }
    }
    void contact(ID3D11DeviceContext* ctx,unsigned index,const Sample* src) const {
        if(!record || shoreline || index || !src || !src->depth || (!arc && !stationary)) return;
        const auto& f=src->info;
        ComPtr<ID3D11Resource> input;
        ComPtr<ID3D11Texture2D> tex,pixel;
        ComPtr<ID3D11Device> device;
        src->depth->GetResource(&input);
        if(!input || FAILED(input.As(&tex))) return;
        D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);
        const UINT u=UINT(f.cursorX*d.Width),v=UINT(f.cursorY*d.Height);
        if(u>=d.Width || v>=d.Height || d.Format!=DXGI_FORMAT_R32_FLOAT) return;
        d.Width=d.Height=d.MipLevels=d.ArraySize=1;
        d.BindFlags=d.MiscFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ctx->GetDevice(&device);
        if(FAILED(device->CreateTexture2D(&d,nullptr,&pixel))) return;
        const D3D11_BOX box{u,v,0,u+1,v+1,1};
        ctx->CopySubresourceRegion(pixel.Get(),0,0,0,0,tex.Get(),0,&box);
        D3D11_MAPPED_SUBRESOURCE m{};
        if(FAILED(ctx->Map(pixel.Get(),0,D3D11_MAP_READ,0,&m))) return;
        const auto z=*static_cast<const float*>(m.pData);
        ctx->Unmap(pixel.Get(),0);
        FILE* out=nullptr;
        if(!append(&out,"contact.tsv") && out) {
            const auto& a=f.camera;
            std::fprintf(out,"%u %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n",
                n,f.cursorX,f.cursorY,z,f.zFar,f.lens.tanX,f.lens.tanY,
                a.position[0],a.position[1],a.position[2],a.front[0],a.front[1],a.front[2],a.up[0],a.up[1],a.up[2]);
            std::fclose(out);
        }
    }
    fake::Head arcSample() const {
        if(shoreline) return audit::Shoreline::pose(stepIndex);
        static constexpr float yaw[]{0,.013f,.066f,.125f,.066f,.013f,0,-.04f};
        static constexpr float pitch[]{0,-.012f,-.034f,-.057f,-.034f,-.012f,0,.021f};
        return {(river?-1.23f:0.f)+yaw[stepIndex],(river?-.12f:0.f)+pitch[stepIndex]};
    }
    void begin(bool valid,unsigned index,Eye& eye,const good_render::Camera& cam,bool fresh=true) {
#ifdef GW2VR_FRAME_AUDIT
        // A panel run only observes the menus and transition, with a
        // stationary world. It must not begin a second scripted sweep.
        static const bool panels=GetFileAttributesA(GW2VR_AUDIT_DIR "panel-eyes")!=INVALID_FILE_ATTRIBUTES;
        if(panels) {record=false;return;}
#endif
        if(!index) {
            record=false;
            const auto now=GetTickCount64();
            if(!valid || !ready(now) || n>=std::size(poses)) return;
            if(checking) {
                using Check=audit::MotionCheck;
                if(n>=Check::snapshots) {fake::finishAudit();return;}
                const auto at=unsigned(std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now()-poseStart).count());
                audit::motionCheck.ms=std::min(at,Check::duration);
                auto head=fixedHead?fake::Head{}:circles?Check::circles(at):
                          handTest?Check::gentle(at*3/5):shoreSweep?Check::shoreSweep(at):
                          canopy?Check::canopy(at):gentle?Check::gentle(at):revolution?Check::revolution(at):
                          materials?Check::materials(at):
                          skyline?Check::skyline(at):Check::head(at,audit::motionCheck.observerOnly);
#ifdef GW2VR_FRAME_AUDIT
                if(micro_) head=Check::micro(at);
#endif
                if(reverseYaw) head.yaw=-head.yaw;
                fake::setHead(head);
                // A reference draw runs once per adopted source. Wait for that
                // draw when saving the lighting inputs, so offline playback
                // receives the same neutral image and depth as the eye pass.
#ifdef GW2VR_FRAME_AUDIT
                const bool referencePair=skyline && !visibility && allStages_ && samplePasses();
#else
                constexpr bool referencePair=false;
#endif
                // A stationary zoom test leaves time to switch focus and
                // return within the same bounded process and camera.
                auto due=(fixedHead || handTest)?Check::times[n]*5/3:Check::times[n];
#ifdef GW2VR_FRAME_AUDIT
                if(probeTime_ && n==stages_.trace) due=probeTime_;
#endif
                record=at>=due && (!referencePair || fresh);
                return;
            }
            if(!since) since=now;
            // Match the recorded pair to the neutral render generated once
            // on adoption. No extra render is requested for the audit.
            record=fresh && now-since>=(burst && stepIndex ? 100u : poses[n].wait);
            auto request=poses[n];
            if(river) {request.yaw=-1.23f;request.pitch=-.12f;}
            if(arc) {
                const auto h=arcSample();
                request.yaw=h.yaw;request.pitch=h.pitch;
                record=fresh && now-since>=(stepIndex?550u:2500u);
            }
            // Hold a simulated head turn for a genuine foreground click.
            // No test input is generated here. Time out even if the
            // operator never indicates a successful pick.
            if(aim) {
                request.yaw=.20f;request.pitch=-.06f;
                if(sway) {
                    // Keep the game orbit alive through a real mouse press.
                    // Feed headset poses only, never generate mouse input.
                    const float t=std::chrono::duration<float>(std::chrono::steady_clock::now()-poseStart).count();
                    request.yaw+=.032f*std::sin(4.4f*t);
                    request.pitch+=.011f*std::cos(4.4f*t);
                    fake::setHead({request.yaw,request.pitch});
                }
                record=fresh && (now-since>90000u || (now>=nextAimCheck &&
                    GetFileAttributesA((directory+"release").c_str())!=INVALID_FILE_ATTRIBUTES));
                if(now>=nextAimCheck && !record && fresh) nextAimCheck=now+250;
            }
            if(track || fixedHead) {
                const float t=std::chrono::duration<float>(std::chrono::steady_clock::now()-poseStart).count();
                record=fresh && t>=21.f;
                const auto h=track?motion(t):fake::Head{};
                request.yaw=h.yaw;request.pitch=h.pitch;
                fake::setHead(h);
            }
            // Continuous revolution after the step response trials. No
            // readback during the turn. The controller still receives XR
            // samples through the same interfaces as the production build.
            if(n==20) {
                const auto u=std::clamp((float(now-since)-600.f)/7200.f,0.f,1.f);
                request.yaw=6.28318530718f*u;
                static bool interrupted=false;
                if(!interrupted && u>.30f) {
                    interrupted=true;
                    auditTurnGap=true;
                }
                request.pitch=-.14f*(1-std::cos(request.yaw));
                fake::setHead({std::remainder(request.yaw,6.28318530718f),request.pitch});
            }
            if(now-last>=(n==20?25u:100u)) {
                last=now;
                FILE* fp=nullptr;
                if(!append(&fp,"motion.tsv") && fp) {
                    std::fprintf(fp,"%llu %u %.5f %.5f %.5f %.5f %.5f %.5f\n",now,n,request.yaw,request.pitch,
                        -std::atan2(cam.front[0],cam.front[2]),std::asin(cam.front[1]),eye.orientation[1],eye.orientation[0]);
                    std::fclose(fp);
                }
            }
        }
        // Render one matched-view control at the source lens and origin.
        if(record && !n && !burst && !checking) {
            eye={};
            eye.up=std::tan(cam.fov*.5f);eye.down=-eye.up;
            eye.right=cam.aspect*eye.up;eye.left=-eye.right;
        }
    }
#ifdef GW2VR_FRAME_AUDIT
    void observeLight(ID3D11DeviceContext* ctx,const NativeStereo& objects,const Sample& source) const {
        const auto& frame=source.info;
        if(!record || !channels_ || !samplePasses()) return;
        write(ctx,objects.primaryLight(),0,"light-bgra");
        write(ctx,objects.normals(),0,"normal-bgra");
        FILE* values=nullptr;
        if(!append(&values,"field.tsv") && values) {
            const auto& f=objects.field();
            std::fprintf(values,"%u %llu %d %d %d",unsigned(n),frame.sequence,objects.normals()?1:0,
                         f.fits(frame.lens.tanX,frame.lens.tanY)?1:0,source.observerLight?1:0);
            for(auto& r:{f.right,f.up,f.forward,f.light,f.color,f.ambient[0],f.ambient[1],f.ambient[2]})
                for(float v:r) std::fprintf(values," %.9g",v);
            std::fputc('\n',values);
            std::fclose(values);
        }
    }
#endif
    void owners(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* target,NativeStereo& objects,
                UINT w,UINT h,const Eye& eye,bool history,NeutralLight* neutral) const {
        if(!record) return;
#ifdef GW2VR_FRAME_AUDIT
        if(surveyStop) return;
        if(landscape_) {
            if(!samplePasses()) return;
        } else
#endif
        if((compact && (!checking || n!=11)) ||
           GetFileAttributesA((directory+"owners").c_str())==INVALID_FILE_ATTRIBUTES) return;
        EyeOwners owner;
        if(!owner.open(ctx,directory,n)) return;
        struct Guard { NativeStereo& s; ~Guard(){s.ownership=nullptr;} } guard{objects};
        objects.ownership=&owner;
        objects.draw(ctx,target,w,h,eye,false,true,false,history,neutral);
        write(ctx,target,0,"owners");
        write(ctx,objects.depthView(),0,"owners-depth");
    }
#if defined(GW2VR_BOUNDED_STUDY) || defined(GW2VR_FRAME_AUDIT)
    bool samplePasses() const {
#ifdef GW2VR_FRAME_AUDIT
        // Six native stereo pairs plus the matching desktop colour and
        // depth and the left pre-transmission depth fit the staging cap.
        if(traceOnly_) return false;
        if(surveyStop) return n==0 || n==3 || n==4 || n==7 || n==9 || n==11;
        if(landscape_) return n==0 || n==(stages_.trace==11 ? 4 : stages_.trace);
#endif
        if(!skyline) return n==0 || n==5 || n==11;
        return stages_.has(n);
    }
#endif
#ifdef GW2VR_FRAME_AUDIT
    bool checkLinks() const {return linkCheck && !timingOnly && record && samplePasses();}
    // In a disposable target probe where an early scene reader samples
    // the reflected image, including any ripple or flipped axis. Response
    // to a constant pair separates UV errors from a change in reflectivity.
    // No replacement touches the scene, either submitted eye or the game.
    bool probeReaders() const {
        return landscape_ && !surveyStop && record && samplePasses() &&
               GetFileAttributesA(GW2VR_AUDIT_DIR "mirror-test")!=INVALID_FILE_ATTRIBUTES;
    }
    // Isolate reflection response using the same private mesh and shader.
    void mirrorProbe(ID3D11DeviceContext* ctx,NativeStereo& objects,const Eye& eye,
                     const NativeStereo::Refraction& inputs,bool control=false) const {
        if(!probeReaders() || !inputs.reflection || !inputs.depth) return;
        ComPtr<ID3D11Device> device;ctx->GetDevice(&device);
        D3D11_TEXTURE2D_DESC d{};
        d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Width=d.Height=960;d.Format=DXGI_FORMAT_D32_FLOAT;
        d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        ComPtr<ID3D11Texture2D> surface,target;
        ComPtr<ID3D11DepthStencilView> depth;
        ComPtr<ID3D11RenderTargetView> image;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&surface)) ||
           FAILED(device->CreateDepthStencilView(surface.Get(),nullptr,&depth))) return;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.BindFlags=D3D11_BIND_RENDER_TARGET;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&target)) ||
           FAILED(device->CreateRenderTargetView(target.Get(),nullptr,&image))) return;
        const auto probe=[&](ID3D11ShaderResourceView* v,const char* key) {
            const float dark[4]{};
            ctx->ClearDepthStencilView(depth.Get(),D3D11_CLEAR_DEPTH,0,0);
            ctx->ClearRenderTargetView(image.Get(),dark);
            auto read=inputs;
            read.reflection=v;
            objects.draw(ctx,image.Get(),960,960,eye,false,true,false,false,nullptr,
                         false,{},nullptr,&read,nullptr,depth.Get());
            write(ctx,image.Get(),0,key);
        };
        probe(inputs.reflection,control?"raw-base":"read-base");
        d.Width=d.Height=256;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        std::vector<uint32_t> data(256*256);
        for(unsigned k=0;k<(control?2u:3u);++k) {
            for(unsigned i=0;i<data.size();++i)
                data[i]=k==0?0xff000000u:k==1?0xffffffffu:(0xff800000u|i);
            const D3D11_SUBRESOURCE_DATA source{data.data(),256*4,0};
            ComPtr<ID3D11Texture2D> sample;
            ComPtr<ID3D11ShaderResourceView> view;
            if(FAILED(device->CreateTexture2D(&d,&source,&sample)) ||
               FAILED(device->CreateShaderResourceView(sample.Get(),nullptr,&view))) return;
            probe(view.Get(),control?(k?"raw-bright":"raw-dark"):(k==0?"read-dark":k==1?"read-bright":"read-uv"));
        }
    }
    // Both passes share the same captured scene, eye pose and animation.
    // At the first hold, omit the restored input paths in the whole pipeline.
    // At each hold also save the opposite native Z from this exact frame.
    // Field comparisons leave the normal scene and both eyes intact.
    // Only the additional depth control omits generated vertex maps.
    bool fieldsOnly() const {return fieldsOnly_;}
    bool omitRestored() const {return inputs_ && !fieldsOnly_ && running && n<=stages_.first;}
    bool checkInputs() const {return inputs_ && !timingOnly && record && samplePasses();}
    void inputStats(unsigned index,bool opposite,const NativeStereo& scene) const {
        if(!checkInputs()) return;
        const auto& s=scene.submission();
        FILE* f=nullptr;
        if(!append(&f,"input-coverage.tsv") && f) {
            std::fprintf(f,"%u %u %u %u %u %u %u %u %u",n,index,unsigned(opposite),
                         unsigned(scene.omitRestored),s.draws,s.placed,s.mapped,s.omitted,s.split);
            if(fieldsOnly_) std::fprintf(f," %u %u",s.generated,s.sharedFields);
            std::fputc('\n',f);
            std::fclose(f);
        }
    }
    void inputDepth(ID3D11DeviceContext* ctx,NativeStereo& scene) const {
        write(ctx,scene.depthView(),0,"alternate-depth");
        inputStats(0,true,scene);
    }
    void compareLinks(ID3D11DeviceContext* ctx,ID3D11View* rt,unsigned index,
                      const char* name,unsigned tested=0) const {
        if(!checkLinks()) return;
        write(ctx,rt,index,name);
        if(tested) {
            FILE* f=nullptr;
            if(!fopen_s(&f,(directory+"links.tsv").c_str(),"a") && f) {
                std::fprintf(f,"%u %u %s %u\n",n,index,name,tested);
                std::fclose(f);
            }
        }
    }
#endif
    void step(ID3D11DeviceContext* ctx,ID3D11View* rt,unsigned index,const char* name) const {
#if defined(GW2VR_BOUNDED_STUDY) || defined(GW2VR_FRAME_AUDIT)
        // At full Frame resolution both reference pairs occupy the last
        // 94 MiB of the staging budget. Reserve the atlas for visibility
        // or non-skyline trials, which do not collect those references.
        // A 360 visibility take trades the 24 MiB sky atlas for one
        // 23.5 MiB pre-recovery depth field after the paused turn.
        const bool edges=visibility && revolution;
#ifdef GW2VR_FRAME_AUDIT
        if(incident_ && running && record && !index && samplePasses() &&
           (!std::strcmp(name,"eye-directions") || !std::strcmp(name,"reference-directions"))) {
            write(ctx,rt,index,name);
            return;
        }
        if(tracingEye(index)) {
            static constexpr const char* keys[]{"native","recovered","refracted","fx","composed","graded"};
            for(UINT i=0;i<std::size(keys);++i) if(!std::strcmp(name,keys[i]))
                passes_.sample(ctx,rt,unsigned(pairs.size()),audit::PassTrace::Stage(audit::PassTrace::Opaque+i),directory);
        }
        if(landscape_ && surfaces_ && record && !index && samplePasses() &&
           (!std::strcmp(name,"mirror-source") || !std::strcmp(name,"mirror-depth") ||
            !std::strcmp(name,"mirror"))) {
            write(ctx,rt,index,name);
            return;
        }
        if(record && checking && !skyline && !visibility && samplePasses() &&
           GetFileAttributesA(GW2VR_AUDIT_DIR "motion-control")!=INVALID_FILE_ATTRIBUTES) {
            if(n && (!std::strcmp(name,"unmapped") || !std::strcmp(name,"recovered") ||
               !std::strcmp(name,"native") || !std::strcmp(name,"native-depth")))
                write(ctx,rt,index,name);
            return;
        }
        // Keep the final pair and the matched desktop input in the
        // bounded queue. Omit intermediate exposures on an ownership run.
        if(record && checking && !index && !skyline && !visibility && samplePasses() &&
           GetFileAttributesA((directory+"owners").c_str())!=INVALID_FILE_ATTRIBUTES &&
           std::strcmp(name,"native") && std::strcmp(name,"native-depth")) return;
#endif
        if(record && checking && !edges && (!skyline || visibility) && !index && n==11 && !std::strcmp(name,"sky-atlas")) {
            write(ctx,rt,index,name);
            return;
        }
        if(visibility) {
            if(record && n && !std::strcmp(name,"visible-depth")) write(ctx,rt,index,name);
            if(record && edges && !index && n==8 &&
                !std::strcmp(name,"native-depth")) write(ctx,rt,index,name);
            return;
        }
        // Keep both eyes at full resolution. On skyline runs reserve the
        // bounded staging queue for the two raised views and their actual
        // source-lens depth witnesses. The first pair is a baseline only.
        if(checking && record && !index && samplePasses() &&
           ((skyline && (!std::strcmp(name,"coverage") || !std::strcmp(name,"accepted") ||
                         !std::strcmp(name,"reference") || !std::strcmp(name,"reference-depth"))) ||
            !std::strcmp(name,"native") || !std::strcmp(name,"native-depth") ||
            !std::strcmp(name,"recovered") || !std::strcmp(name,"refracted") ||
            !std::strcmp(name,"refracted-depth") || !std::strcmp(name,"fx") ||
            !std::strcmp(name,"composed") || !std::strcmp(name,"graded")))
            write(ctx,rt,index,name);
#endif
        if(shoreline) {
            if(record && audit::Shoreline::save(n,index,name)) write(ctx,rt,index,name);
            return;
        }
        if(arc && !replay && record) {
            if(!std::strcmp(name,"graded") || (!index && (!std::strcmp(name,"native-depth") ||
               (!compact && (!std::strcmp(name,"native") || !std::strcmp(name,"fx") ||
                !std::strcmp(name,"recovered") || !std::strcmp(name,"refracted") ||
                !std::strcmp(name,"refracted-depth") || !std::strcmp(name,"composed"))))))
                write(ctx,rt,index,name);
            return;
        }
        if(!std::strcmp(name,"visible-depth") || !std::strcmp(name,"sky-atlas")) return;
        if(!compact && record && ((!index && (n<3 || n==5 || n==8 || n==10 || n==12 || n==14 || n==15)) ||
            (index && (n==10 || n==12 || n==8) && (!std::strcmp(name,"fx") ||
             !std::strcmp(name,"graded") || !std::strcmp(name,"composed"))))) write(ctx,rt,index,name);
    }
    template<class Stats> void finish(ID3D11DeviceContext* ctx,ID3D11View* rt,unsigned index,
                           const Eye& eye,unsigned sequence,const Sample& frame,const Stats& s) {
#ifdef GW2VR_FRAME_AUDIT
        if(steady && running && pairs.size()>=index)
            trace_.sample(ctx,rt,unsigned(pairs.size())-index,index,sequence,directory);
#endif
        if(!record) return;
#ifdef GW2VR_FRAME_AUDIT
        // Exchange two intermediate stereo pairs for exact-pose alternate
        // depth controls. Stay inside the original simulator staging cap.
        if(!inputs_ || (n!=1 && n!=8))
#endif
        write(ctx,rt,index,"final");
#if defined(GW2VR_BOUNDED_STUDY) || defined(GW2VR_FRAME_AUDIT)
        if(!index && !visibility && skyline && n==0 && !samplePasses())
            write(ctx,frame.auditSource?frame.auditSource.Get():frame.world.Get(),0,"world");
        if(!index && checking && (visibility || samplePasses())) {
            if(visibility || skyline) {
                FILE* cam=nullptr;
                const auto& c=frame.info.camera;
                if(!append(&cam,"camera.tsv") && cam) {
                    std::fprintf(cam,"%u %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %llu\n",
                        n,c.position[1],c.front[0],c.front[1],c.front[2],c.up[0],c.up[1],c.up[2],
                        c.position[0],c.position[2],frame.info.capturedMs);
                    std::fclose(cam);
                }
                FILE* projection=nullptr;
                if(!append(&projection,"coverage.tsv") && projection) {
                    std::fprintf(projection,"%u %u %u %u %u %.9g %.9g %.9g\n",n,s.surfaceCandidates,s.surfaceStaged,
                        s.surfaceReady,s.surfaceSubmitted,s.projection.slope,s.projection.offset,SurfaceDepth::end);
                    std::fclose(projection);
                }
                if(!visibility) {
                    write(ctx,frame.displayCurve.Get(),0,"display");
                    if(frame.displayBloom)write(ctx,frame.displayBloom.Get(),0,"display-spread");
                    write(ctx,frame.effectDepth.Get(),0,"effect-depth");
                }
            }
            write(ctx,frame.depth.Get(),0,"depth");
            if(!visibility) {
                write(ctx,frame.auditSource?frame.auditSource.Get():frame.world.Get(),0,"world");
                write(ctx,frame.opaqueColor.Get(),0,"before");
#ifdef GW2VR_FRAME_AUDIT
                if(!channels_)
#endif
                {
                    if(frame.auditSource) write(ctx,frame.world.Get(),0,"clean");
                    write(ctx,frame.surfaceColor.Get(),0,"after");
                }
            }
        }
#endif
        if(!index && (!compact || arc)) {
            if(shoreline && audit::Shoreline::full(n)) {
                write(ctx,frame.world.Get(),0,frame.separated?"clean":"world");
                write(ctx,frame.depth.Get(),0,"depth");
                write(ctx,frame.displayCurve.Get(),0,"display");
                if(frame.displayBloom)write(ctx,frame.displayBloom.Get(),0,"display-spread");
            }
            if(!arc || replay) {
            write(ctx,frame.auditSource?frame.auditSource.Get():frame.world.Get(),0,"world");
            if(frame.auditSource && (n<3 || n==5 || n==8 || n==10 || n==12 || n==14 || n==15))
                write(ctx,frame.world.Get(),0,"clean");
            if(n<3 || n==8 || n==10 || n==12 || n==14 || n==15) {
                write(ctx,frame.opaqueColor.Get(),0,"before");
                write(ctx,frame.surfaceColor.Get(),0,"after");
            }
            }
            FILE* extra=nullptr;
            if(!append(&extra,"camera.tsv") && extra) {
                const auto& c=frame.info.camera;
                std::fprintf(extra,"%u %f %f %f %f %f %f %f %.9g %.9g %llu\n",n,c.position[1],c.front[0],c.front[1],c.front[2],
                             c.up[0],c.up[1],c.up[2],c.position[0],c.position[2],frame.info.capturedMs);
                std::fclose(extra);
            }
            if(!append(&extra,"coverage.tsv") && extra) {
                std::fprintf(extra,"%u %u %u %u %u %.9g %.9g %.9g\n",n,s.surfaceCandidates,s.surfaceStaged,
                    s.surfaceReady,s.surfaceSubmitted,s.projection.slope,s.projection.offset,SurfaceDepth::end);
                std::fclose(extra);
            }
            if(!append(&extra,"draws.tsv") && extra) {
                std::fprintf(extra,"%u %u %u %u %u %u %u %u %u %u %u %u %u %u\n",
                    n,sequence,s.eligible,s.unknown,s.inputs,s.fitted,s.prepared,s.failed,
                    s.stateFallback,s.materialFallback,s.linkFallback,s.nativeReady,s.effectsRendered,s.fxLoaded?1u:0u);
                std::fclose(extra);
            }
            if(!append(&extra,"native.tsv") && extra) {
                std::fprintf(extra,"%u %u %.7g %.7g %.7g %u %llu %llu\n",n,sequence,s.projection.clip.unitsPerMeter,
                    s.projection.clip.lens.tanX,s.projection.clip.lens.tanY,s.effectsRendered,s.adoptedAt,frame.info.capturedMs);
                std::fclose(extra);
            }
            if((!arc || replay) && (n<3 || n==5 || n==8 || n==10 || n==12 || n==14 || n==15)) {
                write(ctx,frame.displayCurve.Get(),0,"display");
                if(frame.displayBloom)write(ctx,frame.displayBloom.Get(),0,"display-spread");
                write(ctx,frame.depth.Get(),0,"depth");
                write(ctx,frame.effectColor.Get(),0,"particles");
                write(ctx,frame.effectDepth.Get(),0,"particle-depth");
            }
        }
        FILE* fp=nullptr;
        if(!append(&fp,"eyes.tsv") && fp) {
            std::fprintf(fp,"%u %u %u %u %u %.8g %.8g %.8g %.8g %.8g %.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g %u %u %u %u %u %d %d %u %u %u\n",
                n,index,sequence,frame.info.width,frame.info.height,frame.info.zFar,frame.info.lens.tanX,frame.info.lens.tanY,
                frame.effectSlope,frame.effectOffset,eye.orientation[0],eye.orientation[1],eye.orientation[2],eye.orientation[3],
                eye.position[0],eye.position[1],eye.position[2],eye.left,eye.right,eye.down,eye.up,
                s.fxStart,s.fxSeen,s.fxDraws,s.fxLoaded?1u:0u,s.effectsRendered,s.fxPixels[index],index?s.right:s.left,
                s.prepared,s.failed,s.dome?1u:0u);
            std::fclose(fp);
        }
        if(index==1) {
            since=GetTickCount64();
            if(series) {
                const auto count=checking?audit::MotionCheck::snapshots:shoreline?audit::Shoreline::count:burst?8u:std::size(sweep);
                if(stationary || ++stepIndex==count) {
                    if(checking) audit::motionCheck.observerOnly=false;
                    writePairs();
                    fake::finishAudit();
                    running=false;
                    record=false;
                    fake::setHead({});
                    FILE* done=nullptr;
                    const char* receipt="complete";
#ifdef GW2VR_FRAME_AUDIT
                    if(checking && !saveImages(ctx)) receipt="incomplete-images";
                    if(steady && !trace_.finish(ctx)) receipt="incomplete-trace";
                    if(surfaces_ && !surfaces.finish(ctx)) receipt="incomplete-surface";
                    if(closeups && !torso.finish(ctx)) receipt="incomplete-character";
                    if(passTrace_ && !passes_.finish(ctx)) receipt="incomplete-passes";
#endif
                    if(vr::audit::storage::stopped()) receipt="incomplete-storage";
                    if(!append(&done,receipt) && done) std::fclose(done);
                    return;
                }
                if(checking) {n=stepIndex;return;}
                n=shoreline?stepIndex:sweep[stepIndex];
                if(arc) {fake::setHead(arcSample());return;}
                if(burst) {if(!river) fake::setHead({});return;}
            } else ++n;
            if(n<std::size(poses)) fake::setHead({poses[n].yaw,poses[n].pitch});
            else {fake::setHead({});fake::finishAudit();}
        }
    }
};
}
