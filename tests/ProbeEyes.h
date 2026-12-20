#pragma once
#include "CapturedBatch.h"
#ifdef GW2VR_SIM_FASTWALK
#include "CasterLayer.h"
#endif
#include "SurfaceStereo.h"
#include "NativeStereo.h"
#include "EyeMetrics.h"
#include "EyeDepth.h"
#ifdef GW2VR_SIM_MIRROR
#include "SimMirror.h"
#endif
#include "SimRun.h"
#include "LitStereo.h"
#include "SceneAngles.h"
#include "TurnMeter.h"
#if defined(GW2VR_SIM_WALK) && defined(GW2VR_SIM_EYE_PAIRS)
#include "WalkTelemetry.h"
#endif
#include "OrbitCapture.h"
#include "Heading.h"
#include "WalkingPosition.h"
#include "ViewReserve.h"
#include <iomanip>
#include <sstream>
#include <future>
namespace vr {
// Only the simulated XR worker writes this report. Its owner reads after join.
inline std::string probeResults;
#ifdef GW2VR_SIM_FASTWALK
inline std::atomic<ULONGLONG> simViewStamp{};
inline std::atomic<float> simViewAnchor{};
#endif
class ProbeEyes {
#ifdef GW2VR_SIM_FASTWALK
    CasterHistory casters_;
    NeutralLight stableLight_;
    ULONGLONG shadowPairTime_{};
    bool notedLight_{};
    bool casterNoted_{};
#endif
#ifdef GW2VR_SIM_MIRROR
    SimMirror mirror_;
#endif
    SurfaceStereo surface_;
    std::unique_ptr<NativeStereo> live_,spare_;
    struct Prepared {
        std::unique_ptr<NativeStereo> scene;
        std::shared_ptr<CapturedBatch> packet;
        double builderMs{};
    };
    std::future<Prepared> pending_;
    Sample nextFrame_;
    bool nextProjected_{};
    double dispatchMs_{};
    unsigned pairsWhileBuilding_{};
    bool ready_{}, projected_{}, measured_[sim::refreshPose]{};
    LitStereo lit_;
    TurnMeter meter_;
    float range_{};
    good_render::Camera first_{};
#ifdef GW2VR_SIM_WALK
    good_render::Camera lastWalk_{};
    WalkAvatar player_{};
    WalkAnchor anchor_;
    WalkObserver observer_{};
    FrameInfo newest_{};
    WalkingPosition offset_{};
    uint64_t positionStamp_{};
    unsigned followed_{},positionSamples_{},positionPairs_{};
    float peakCorrection_{};
    bool positionLogged_{};
#endif
    SceneAngles angles_;
    unsigned merged_{};
    MatchedFrame::Imports imports_;
    LightReader lightReader_;
    BlockReader blocks_;
    StreamReader streams_;
    double received_{},began_{},previous_{};
    bool composed_{};
#ifdef GW2VR_SIM_EYE_PAIRS
#ifdef GW2VR_SIM_WALK
    WalkTelemetry snapshots_;
#else
    int lastPoseRecorded_=-1;
#endif
#endif
    unsigned sequence_{},lastReported_{};
    ULONGLONG captured_{};
    Sample frame_;
    EyeMetrics result_,control_,raw_,litOnly_,rear_;
    EyeDepthPair depth_;
    bool depthOK_{};
    std::string preparation_;
public:
    void prepare(ID3D11Device* device,ID3D11DeviceContext* ctx,const Sample& source) {
#ifdef GW2VR_SIM_WALK
        newest_=source.info;
#endif
#ifdef GW2VR_SIM_PAN
        // A private copy of a matching world frame is useful even when
        // full recalibration rejects every mesh or takes several seconds.
        const unsigned needed=orbit.requested.load() & ~orbit.colors.load();
        if(needed && ready_ && source.world && source.depth && frame_.world) {
            CameraDelta delta;
            const auto yaw=orbitYaw(frame_.info.camera,source.info.camera);
            const auto sector=yaw>=0 ? unsigned(std::round(yaw/90.f))%4:0;
            Sample saved;
            if((needed&(1u<<sector)) && std::abs(std::remainder(yaw-sector*90.f,360.f))<=15.f &&
               relativeCamera(source.info.camera,frame_.info.camera,delta) &&
               ViewReserve::save(device,ctx,source,saved)) {
                if(!angles_.count()) angles_.start(device,frame_);
                if(angles_.append(device,saved,delta)) {
                    orbit.colors.fetch_or(1u<<sector);
                    probeResults+="\nObserved heading "+std::to_string(yaw)+" | angles "+std::to_string(angles_.count())
                        +" | shift m "+std::to_string(std::hypot(delta.translation[0],delta.translation[1],delta.translation[2]));
                }
            }
        }
#else
        (void)source;
#endif
#ifdef GW2VR_SIM_MIRROR
        mirror_.poll();
#endif
        if(!pending_.valid()) {
            auto packet=takeBatch();
            if(!packet || packet->draws.empty()) {
                if(!ready_) probeResults="No completed calibrated batch available at the start of this view.";
                return;
            }
            received_=monotonicMs();
            nextFrame_={};
            nextProjected_=packet->matched.read(device,ctx,nextFrame_,&imports_);
            if(nextProjected_) {
                lit_.init(device);
                if(packet->sequence==1) {
                    surface_.init(device);
                    surface_.upload(ctx,packet->mesh);
                }
            }
            auto lights=NativeStereo::acquireLights(device,ctx,packet->draws,&lightReader_,&blocks_,&streams_);
            if(live_ && lights.ticket && !lights.vb) {
                probeResults+="\nFailed vertex import for packet "+std::to_string(packet->sequence);
                nextFrame_={};
                importedBatch=packet->sequence;
                return;
            }
            if(live_ && !packet->mergeAngle) {
                if(!spare_) spare_=std::make_unique<NativeStereo>();
                live_->handOffCache(*spare_);
            }
            Microsoft::WRL::ComPtr<ID3D11Device> dev=device;
            const auto id=packet->sequence;
            pending_=std::async(std::launch::async,[dev,packet=std::move(packet),
                    lights=std::move(lights),old=std::move(spare_)]() mutable {
                const double start=monotonicMs();
                auto scene=old ? std::move(old) : std::make_unique<NativeStereo>();
                scene->init(dev.Get(),packet->draws,packet->mesh,std::move(lights));
                return Prepared{std::move(scene),std::move(packet),monotonicMs()-start};
            });
            dispatchMs_=monotonicMs()-received_;
            pairsWhileBuilding_=0;
            if(id>1) importedBatch=id;
        }
        if(pending_.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
        auto built=pending_.get();
#ifdef GW2VR_SIM_FASTWALK
        if(built.packet->sequence==1 || !built.packet->supplementStatus.empty() || !built.packet->supplement.points.empty()) {
            const auto& p=*built.packet;
            const bool ok=casters_.adopt(device,p);
            probeResults+="\n"+p.supplementStatus+"\nCaster layer | sequence "+std::to_string(p.sequence)+
                " | adopted "+std::to_string(ok)+" | layers "+std::to_string(casters_.count())+
                " | age ms "+std::to_string(casters_.newest()?GetTickCount64()-casters_.newest():0)+
                " | vertices "+std::to_string(casters_.vertices())+" | baseline before casters | material neutral";
        }
#endif
        if(built.packet->mergeAngle && live_) {
            const auto& item=*built.packet;
            if(!merged_) first_=frame_.info.camera;
            CameraDelta delta;
            if(!angles_.count()) angles_.start(device,frame_);
            const bool aligned=relativeCamera(item.camera,frame_.info.camera,delta);
            const auto yaw=orbitYaw(frame_.info.camera,item.camera);
            const auto bit=1u<<(yaw<0 ? 0 : unsigned(std::round(yaw/90.f))%4);
            const bool valid=aligned && bit>1 && std::hypot(delta.translation[0],delta.translation[1],delta.translation[2])<=42.f;
            if(valid && bit==4) range_=orbitRange(frame_.info.camera,item.camera);
            const bool mesh=valid && live_->append(std::move(*built.scene),delta,true);
            bool color=false;
#ifdef GW2VR_SIM_PAN
            if(mesh) orbit.meshes.fetch_or(bit);
            color=(orbit.colors.load()&bit)!=0;
            if(valid && !color && nextProjected_ && angles_.append(device,nextFrame_,delta)) {
                color=true;orbit.colors.fetch_or(bit);
            }
            orbit.finished.fetch_or(bit);
#endif
            nextFrame_={};
            merged_=item.sequence;
            probeResults+="\nAngle "+std::to_string(merged_)+" | yaw "+std::to_string(yaw)+" | added geometry "+std::to_string(mesh)+
                " | added light "+std::to_string(color)+" | angles "+std::to_string(angles_.count())+
                " | total draws "+std::to_string(live_->count())+
                " | forward dot "+std::to_string(aligned?delta.rotation[8]:-2.f)+
                " | primary bytes "+std::to_string(live_->primaryBytes())+" | side bytes "+std::to_string(live_->savedBytes());
            return;
        }
#ifdef GW2VR_SIM_WALK
        const auto historyAvatar=observer_.valid ? built.packet->avatar : WalkAvatar{};
        if(live_ && built.packet->sequence>1)
            built.scene->rollAngles(*live_,lastWalk_,captured_,built.packet->camera,built.packet->time,
                                    observer_.valid ? player_ : WalkAvatar{},historyAvatar);
        lastWalk_=built.packet->camera;
        player_=built.packet->avatar;
        if(nextProjected_ && built.packet->sequence==1) {
            angles_.start(device,nextFrame_);
            angles_.clear();
        }
        if(nextProjected_) angles_.update(device,nextFrame_,built.packet->time,true,historyAvatar);
        else angles_.clear();
        if(built.packet->sequence>1) {
            probeResults+="\nTravel "+std::to_string(built.packet->sequence)+
              " | retained views "+std::to_string(built.scene->rollingViews())+
              " | retained draws "+std::to_string(built.scene->rollingDraws())+
              " | retained bytes "+std::to_string(built.scene->rollingBytes())+
              " | color views "+std::to_string(angles_.count());
        }
#else
        if(live_ && (merged_ || live_->mergedCount() || angles_.count()>1)) {
            CameraDelta d;
            const bool aligned=nearStart(first_,built.packet->camera) &&
                relativeCamera(frame_.info.camera,built.packet->camera,d);
            const bool hadMesh=live_->mergedCount()!=0;
            const bool hadLight=angles_.count()!=0;
            auto nextAngles=angles_;
            const bool light=aligned && nextProjected_ && nextAngles.rebase(device,nextFrame_);
            const auto sideBytes=live_->savedBytes();
            const char* reason=!aligned ? "camera drift" : hadLight && !light ? "lighting" : "no saved mesh";
            // Committing either channel retires the old front. Keep both
            // until all originally populated channels are ready to swap.
            const bool mesh=aligned && (!hadLight || light) && hadMesh && built.scene->inheritAngles(*live_,d,&reason);
            if(!aligned || (hadLight && !light) || (hadMesh && !mesh) || (!mesh && !light)) {
                probeResults+="\nFront skipped "+std::to_string(built.packet->sequence)+
                    " | reason "+reason+" | primary bytes "+std::to_string(built.scene->primaryBytes())+
                    " | side bytes "+std::to_string(sideBytes)+" | previous frozen draws "+std::to_string(live_->mergedCount());
                nextFrame_={};
                spare_=std::move(built.scene);
                importedBatch=built.packet->sequence;
                return;
            }
            angles_=std::move(nextAngles);
            probeResults+="\nFront update "+std::to_string(built.packet->sequence)+
                " | geometry retained "+std::to_string(mesh)+" | lighting retained "+std::to_string(light)+
                " | frozen draws "+std::to_string(built.scene->mergedCount())+
                " | primary bytes "+std::to_string(built.scene->primaryBytes())+" | side bytes "+std::to_string(sideBytes);
            merged_=0;
        }
#endif
        spare_=std::move(live_);
        live_=std::move(built.scene);
        auto packet=std::move(built.packet);
        sequence_=packet->sequence;
        captured_=packet->time;
        began_=packet->began;
        frame_=std::move(nextFrame_);
        projected_=nextProjected_;
        std::ostringstream report;
        report<<std::fixed<<std::setprecision(2);
        report<<"Batch "<<sequence_<<" | native draws "<<live_->count()
              <<" | rejected "<<live_->failed()<<" | texture views "<<live_->images()
              <<" | reduced "<<live_->mipViews()<<" | GPU pair "<<projected_
              <<" | instanced "<<live_->instanceCalls()<<" | instances "<<live_->instances()
              <<" | reused "<<live_->hits()
              <<" | stage "<<packet->stagingMs<<" | read "<<packet->readMs
              <<" | prepare "<<dispatchMs_+built.builderMs;
        if(sequence_==1) probeResults+="\nMilliseconds for game staging, CPU readback, XR preparation, then eye command submission.\n"+report.str();
        else probeResults+="\n"+report.str();
        std::ostringstream detail;
        detail<<std::fixed<<std::setprecision(2)<<"\nPreparation | buffers reused "<<live_->bufferHits()
              <<" | created "<<live_->bufferCreates()<<" | bytes reused "<<live_->bufferBytesReused()
              <<" | program hits "<<live_->programHits()<<" | layout hits "<<live_->layoutHits()
              <<" | buffer ms "<<live_->bufferMs()<<" | program ms "<<live_->programMs()
              <<" | image ms "<<live_->imageMs()
              <<" | XR dispatch ms "<<dispatchMs_<<" | build ms "<<built.builderMs
              <<" | adoption ms "<<monotonicMs()-received_<<" | repeat pairs "<<pairsWhileBuilding_
              <<" | light imports "<<live_->lightImports()<<" | light failures "<<live_->lightFailures()
              <<" | shared bytes "<<live_->lightBytes()
              <<" | block imports "<<live_->blockImports()<<" | block bytes "<<live_->blockBytes()
              <<" | block failures "<<live_->blockFailures()<<" | block reuses "<<live_->blockReuses()
              <<" | block ms "<<live_->blockMs()
              <<" | packed draws "<<live_->packedDraws()<<" | packed bytes "<<live_->packedBytes()
              <<" | packed ranges "<<live_->packedRanges();
        preparation_=detail.str();
        if(sequence_==1) {
            probeResults+=preparation_;
            if(const auto& c=packet->draws[0].camera; c && !c->depth.empty()) {
                size_t zero{},bad{},sky{},beyond{},farCount{},clear{};
                float furthest=0;
                for(float d:c->depth) {
                    if(!std::isfinite(d)) ++bad;
                    else {
                        if(d<=0) ++zero;
                        if(d==1) ++clear;
                        if(d>=.998f && d<=1.01f) ++sky;
                        if(d>1.01f) ++beyond;
                        if(d>=.90f) ++farCount;
                        furthest=std::max(furthest,d);
                    }
                }
                probeResults+="\nSource depth | nonpositive "+std::to_string(zero)+" | nonfinite "+std::to_string(bad)
                    +" | far "+std::to_string(farCount)+" | near one "+std::to_string(sky)+" | exact one "+std::to_string(clear)
                    +" | beyond "+std::to_string(beyond)+" | maximum "+std::to_string(furthest);
            }
        }
        ready_=live_->count()>0;
#ifdef GW2VR_SIM_PAN
        if(sequence_==1 && projected_) {angles_.start(device,frame_);angles_.clear();}
#endif
    }
    void draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rt, UINT w,UINT h,
              const Eye& poseEye,unsigned index,int pose) {
        auto eye=poseEye;
#ifdef GW2VR_SIM_WALK
        // Match the avatar to this geometry packet, never an independently
        // sampled live camera. Both eyes share the same observer, including
        // the initial neutral heading. 42..49 are original-camera controls.
        const bool follow=ready_ && ((pose>=26 && pose<=40) || pose>=50);
        if(!index) observer_=follow ? anchor_.measure(lastWalk_,player_) : WalkObserver{};
        const bool anchored=observer_.apply(lastWalk_,eye);
#ifdef GW2VR_SIM_FASTWALK
        if(!index) {
            if(anchored) simViewAnchor=-std::atan2(observer_.forward[0],observer_.forward[2]);
            simViewStamp=anchored ? captured_ : 0;
        }
#endif
        if(!anchored && pose>=26 && ready_) Heading::level(lastWalk_,eye);
        if(pose>=31 && pose<=40 && ready_) {
            if(!index) {
                ++positionPairs_;
                // Camera-only motion can be zoom or collision. Never pass
                // it through as motion of the avatar-relative observer.
                offset_=anchored ? WalkingPosition{} :
                    WalkingPosition::measure(lastWalk_,captured_,newest_,GetTickCount64());
                const float amount=std::hypot(offset_.x,offset_.y,offset_.z);
                if(offset_.valid && amount>.001f) {
                    ++followed_;
                    if(newest_.capturedMs!=positionStamp_) ++positionSamples_;
                    positionStamp_=newest_.capturedMs;
                    peakCorrection_=std::max(peakCorrection_,amount);
                }
            }
            offset_.apply(eye);
        } else if(pose>40 && !positionLogged_) {
            positionLogged_=true;
            probeResults+="\nWalk position | stereo pairs "+std::to_string(positionPairs_)+
                " | adjusted pairs "+std::to_string(followed_)+" | distinct timestamps "+std::to_string(positionSamples_)+
                " | peak offset m "+std::to_string(peakCorrection_);
        }
#else
        const float shift=pose>=73 ? std::min(18.f,range_*.63f) : 0.f;
        if(pose>=42 && ready_) Heading::level(frame_.info.camera,eye);
        moveObserver(eye,shift);
#endif
        if(!ready_ || pose<0 || (pose==5 && !projected_)) {
            const float black[]{0,0,0,1};
            ctx->ClearRenderTargetView(rt,black);
            return;
        }
        if(!index) meter_.begin(ctx,pose,probeResults);
        if(index==1 && pending_.valid()) ++pairsWhileBuilding_;
        // Measure a single control with every pixel texture unbound. The
        // subsequent textured pass completely replaces it before submission.
        if(pose==0 && !measured_[pose]) {
            live_->draw(ctx,rt,w,h,eye,true);
            control_.read(ctx,rt,index);
        }
        if(pose==5) surface_.draw(ctx,rt,w,h,eye,frame_);
        else {
#ifdef GW2VR_SIM_WALK
            const bool reuse=true;
            const bool base=(pose>=42 && pose<=45) || (pose>=50 && pose<=53);
            const bool rawExtra=false;
#else
            const bool reuse=pose<42 || pose>=47;
            const bool base=pose>=52 && pose<=55;
            const bool rawExtra=pose>=69 && pose<=72;
#endif
            const bool overlay=pose>=16 && (!rawExtra || pose==70 || pose==72);
#if defined(GW2VR_SIM_WALK) && defined(GW2VR_SIM_EYE_PAIRS)
            snapshots_.start(ctx,rt,w,h,*live_,pose,index,probeResults);
#endif
            bool useHistory=!base && !rawExtra;
            NeutralLight* stable=nullptr;
#ifdef GW2VR_SIM_FASTWALK
            // Hold expiry and light-source selection fixed across both eyes.
            if(!index) shadowPairTime_=GetTickCount64();
            if(anchored && !base && casters_.usable(lastWalk_,shadowPairTime_)) {
                stable=&stableLight_;
                useHistory=false;
            }
#endif
            live_->draw(ctx,rt,w,h,eye,false,reuse,overlay,useHistory,stable);
#ifdef GW2VR_SIM_FASTWALK
            if(!notedLight_ && live_->submission().neutralBinds) {
                notedLight_=true;
                probeResults+="\nNeutral light | pose "+std::to_string(pose)+" | t14 binds "+
                    std::to_string(live_->submission().neutralBinds);
            }
#endif
#ifdef GW2VR_SIM_FASTWALK
#ifdef GW2VR_SIM_EYE_PAIRS
            snapshots_.beforeCasters(ctx,*live_,index);
#endif
            const auto shadowNow=shadowPairTime_;
            bool rendered=false;
#ifdef GW2VR_SIM_EYE_PAIRS
            if(snapshots_.comparing()) {
                if(anchored && !base)
                    rendered=casters_.draw(ctx,rt,live_->walkingDepth(),w,h,eye,lastWalk_,shadowNow,1);
                snapshots_.afterFirstTier(ctx,*live_,index);
                if(anchored && !base)
                    rendered=casters_.draw(ctx,rt,live_->walkingDepth(),w,h,eye,lastWalk_,shadowNow,2)||rendered;
            } else
#endif
            if(anchored && !base)
                rendered=casters_.draw(ctx,rt,live_->walkingDepth(),w,h,eye,lastWalk_,shadowNow);
            if(rendered && !casterNoted_) {
                casterNoted_=true;
                probeResults+="\nCaster layer | first submission pose "+std::to_string(pose);
            }
#endif
            bool composite=false;
            if(!rawExtra && (pose==9 || pose==10 || pose>=14) && projected_)
                composite=lit_.draw(ctx,rt,w,h,eye,frame_,live_->depthView(),pose>=10,false,pose>=10 && pose!=14,pose>=26 && (pose<39 || pose>=42
#ifdef GW2VR_SIM_WALK
                    || pose>=31
#endif
                    ));
            if((useHistory || stable) && angles_.count()>1 && pose>=sim::refreshPose)
                composite=angles_.draw(ctx,rt,w,h,eye,live_->depthView(),!stable,true,composite) || composite;
            meter_.endEye(ctx,index,live_->submission(),sequence_,began_);
            if(index==0) composed_=composite;
            else composed_=composed_ && composite;
#if defined(GW2VR_SIM_WALK) && defined(GW2VR_SIM_EYE_PAIRS)
#ifdef GW2VR_SIM_FASTWALK
            if(index && snapshots_.comparing() && observer_.valid) {
                const float gameYaw=-std::atan2(lastWalk_.front[0],lastWalk_.front[2]);
                const float viewYaw=simViewAnchor.load()+fake::currentYaw();
                probeResults+="\nPacket tracking | sequence "+std::to_string(sequence_)+
                    " | heading error deg "+std::to_string(std::remainder(viewYaw-gameYaw,6.28318530718f)*57.2957795f);
            }
#endif
            snapshots_.finish(ctx,rt,*live_,index,sequence_,composed_,observer_,began_,captured_,pose,probeResults);
#endif
        }
        const bool refresh=pose>=sim::refreshPose;
#ifdef GW2VR_SIM_EYE_PAIRS
        // Record only the final eye views. The raw material and depth
        // metrics remain independent of the composited presentation.
        const bool record=pose==0 || pose==10 || pose==1 || pose==2 || pose==3 || pose==6 || pose==7 || pose==12 || pose==13 || pose==14 || pose==15;
        const bool firstRecord=record && !measured_[pose];
#endif
        const bool geometry=pose==0 || pose==2 || pose==3 || (pose>=6 && pose<=8) || (pose>=11 && pose<=13);
        if(geometry && !measured_[pose]) {
            Microsoft::WRL::ComPtr<ID3D11Device> device;
            ctx->GetDevice(&device);
            if(index==0) {depth_=EyeDepthPair{};depthOK_=true;}
            depthOK_=depthOK_ && depth_.capture(device.Get(),ctx,live_->depthView(),index,eye);
        }
        if(refresh && sequence_>1 && index==1 && lastReported_!=sequence_) {
            const auto now=monotonicMs();
            std::ostringstream timing;
            timing<<std::fixed<<std::setprecision(2)<<" | lit composite "<<composed_
                  <<" | eye commands "<<now-began_<<" | interval "<<(previous_ ? now-previous_:0.);
            probeResults+=timing.str()+preparation_;
            previous_=now;
        }
        if(refresh ? sequence_>1 && lastReported_!=sequence_ : !measured_[pose]) {
            if(!refresh || sequence_==2 || sequence_==12) result_.read(ctx,rt,index);
            if(index==1) {
                static constexpr const char* labels[]{"Material at center vs textures unbound","Material yaw 15",
                    "Material right lean","Material yaw 90","Material repeat center","Surface with projected scene color",
                    "Material yaw 180","Material yaw 270","Material yaw 360",
                    "Lit native vs raw materials","Hybrid with gaps filled vs lit native",
                    "Material yaw 180 with lateral 15 cm vs rear","Material pitch up 35","Material pitch down 35",
                    "Hybrid pitch up 35 without extension","Hybrid turn 40 pitch up 18"};
#ifdef GW2VR_SIM_MIRROR
                if(!refresh || sequence_==2 || sequence_==12) mirror_.pair(result_,refresh?14:pose);
#endif
                if(refresh) {
                    lastReported_=sequence_;
                } else {
                    probeResults+="\n"+std::string(labels[pose]);
                    measured_[pose]=true;
                }
                if(pose==9 || pose==10) probeResults+=composed_?" | composite applied":" | composite unavailable";
                if(!refresh || sequence_==2 || sequence_==12)
                    probeResults+="\n"+result_.summary(pose==0 ? &control_:pose==9 ? &raw_:pose==10 ? &litOnly_:pose==11 ? &rear_:pose==8 ? &raw_:nullptr);
                if(geometry) probeResults+="\n"+(depthOK_?depth_.describe():std::string("Depth read failed"));
                if(pose==6) rear_=std::move(result_);
                if(pose==0) raw_=std::move(result_);
                if(pose==9) litOnly_=std::move(result_);
                result_={};control_={};
            }
        }
#ifdef GW2VR_SIM_EYE_PAIRS
#ifndef GW2VR_SIM_WALK
        if(pose>=sim::refreshPose+10 && (pose<42 || pose>=52) && (pose<86 || pose>=91) && pose!=lastPoseRecorded_ && projected_ && (composed_ || pose>=69)) {
            EyeMetrics latest;
            latest.read(ctx,rt,index);
            latest.record(pose,index);
            if(index==1) {
                lastPoseRecorded_=pose;
                probeResults+="\nUpdated eye recording | pose "+std::to_string(pose)+" | advance m "+std::to_string(shift)+" | scene "+std::to_string(sequence_)+" | angles "+std::to_string(angles_.count())+
                    " | draws "+std::to_string(live_->submission().draws)+" | extra "+std::to_string(live_->submission().supplemental)+
                    " | merged "+std::to_string(live_->submission().merged);
            }
        }
#endif
        if(firstRecord && projected_) {
            const bool lit=pose==0 ? true : (pose==10 || pose==14 || pose==15) ? composed_ : lit_.draw(ctx,rt,w,h,eye,frame_,live_->depthView(),true,false,true);
            if(firstRecord && lit) {
                EyeMetrics image;
                image.read(ctx,rt,index);
                image.record(pose,index);
            }
        }
#endif
        if(index==1) consumedBatch=merged_?merged_:sequence_;
    }
};
}
