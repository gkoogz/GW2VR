#pragma once
#include "FirstUse.h"
#include "DriverCalls.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include "SceneEvidence.h"

namespace vr {
#ifdef GW2VR_TEST_DELAY
// WARP test executable only. No per-pair logging in the add-on.
namespace test {
inline void (*observePlayerTiming)(unsigned,double,bool,const scenery::PlayerEvidence&) noexcept{};
}
#endif
// Observe successful stereo submissions only. Wall time is independent
// of the OpenXR prediction clock. A wide gap is not proof that the
// compositor dropped an image. Never retain a pose or a pointer sample.
class StereoPacing {
public:
    // Wall durations include driver scheduling and any waits in the
    // respective calls. A delayed GPU query belongs to an earlier pair.
    struct Work {
        double prediction{};
        float prepare{},eyes{},submit{},gpu{},launch{};
        // Parts of the same frame. flush and acquire lie inside eyes.
        // held is time given to a scene that was about to arrive.
        float wait{},begin{},flush{},acquire{},held{};
        unsigned newPrograms{}; // made for the eye device since the last pair
        DriverCalls::Count calls{}; // asked of the driver since the last pair
        unsigned age{};
        struct Import {
            float fence{},decode{},queue{},upload{};
            scenery::Evidence evidence{};
            // fence = gpu + pickup when the driver signals completion.
            float draw{},gpu{},pickup{},adopt{};
            // The builder's own time inside adopt, on its own thread.
            float build{};
            // Take over what describes a displayed pair instead of the
            // scene that came in: poses, the player and the work per eye.
            void display(const Import& pair) noexcept {
                evidence.motion=pair.evidence.motion;
                evidence.poses=pair.evidence.poses;
                evidence.actor=pair.evidence.actor;
                for(unsigned i=0;i<2;++i)evidence.inputs.eye[i]=pair.evidence.inputs.eye[i];
            }
        } packet;
    };
    struct Report {
        unsigned intervals{},fresh{},slow{},slowFresh{},shortened{};
        float period{},maxPeriod{},elapsedMs{},p95{},peak{},reachStep{},heightStep{};
        unsigned periodChanges{};
        unsigned reuses{};
        unsigned launched{},poseIntervals{},poseChanges{},held100{},held200{};
        float maxLaunch{},maxHold{},gapInHold{};
        unsigned repeatsInHold{};
        unsigned serial{},predictionGaps{},workOver{},workOverFresh{},imports{},gpuSamples{},gpuOver{};
        float maxPrepare{},maxEyes{},maxSubmit{},maxGpu{},averageGpu{};
        float averageAge{},maxAge{},maxSceneGap{};
        // Wall time of each step of a frame, over the same intervals.
        struct Step { float mean{},peak{}; } wait{},begin{},prepare{},eyes{},flush{},acquire{},submit{};
        // The time from pair to pair by its place after a new world: the first
        // pair that shows it, the second, the third, all later ones, and once
        // more the last one before the next world. An interval ends when the
        // runtime has taken the pair. Where it lets us go only when the card is
        // done with the pair before, a dear pair shows in the place after it.
        enum Place:unsigned {First,Second,Third,Later,Before,places};
        struct Beat {float mean{},slow{};unsigned count{};} beat[places]{}; // slow: nine in ten are shorter
        unsigned heldPairs{};
        float maxHeld{};
        FirstUse::Window firstUse{};
        DriverCalls::Count calls{}; // sum over the intervals
        Work::Import averageImport{},maxImport{};
        unsigned timedImports{},adoptions{};
        scenery::Evidence evidence{};
    };
private:
    static constexpr unsigned buckets=201;
    std::array<unsigned,buckets> spread_{};
    std::array<std::array<uint16_t,buckets>,Report::places> beats_{}; // half a millisecond each
    unsigned place_{Report::places}; // of the last pair, unknown until a world comes up
    float lastInterval_{};
    void beat(unsigned place,float ms) noexcept {
        auto& b=sample_.beat[place];
        b.mean+=ms;++b.count;++beats_[place][std::min(buckets-1,unsigned(2*ms))];
    }
    Report sample_{};
    double start_{},last_{},prediction_{},lastFresh_{};
    uint64_t pose_{};
    double poseStart_{},widestGap_{};
    unsigned repeats_{};
    unsigned serial_{};
    uint64_t generation_{};
    unsigned scene_{},reuses_{};
    float back_{},height_{},previousPeriod_{};
    bool fixed_{};
public:
    void cut() noexcept {scene_=0;}
    bool pair(Report& out,double ms,float period,uint64_t generation,unsigned scene,
              float back,float height,bool shortened,unsigned reuses,const Work& work) noexcept {
        if(!scene || !generation || !std::isfinite(ms) || !(period>0 && period<=100)) {
            cut();
            return false;
        }
        const bool fixed=back>0 && std::isfinite(back) && std::isfinite(height);
        const bool contiguous=scene_ && generation_==generation && scene>=scene_ &&
            ms>last_ && ms-last_<=1000;
        if(!contiguous) {
            start_=lastFresh_=ms;
            sample_={};
            sample_.period=sample_.maxPeriod=period;
            spread_={};
            reuses_=reuses;
            beats_={};place_=Report::places;
        } else {
            const float interval=float(ms-last_);
            const bool fresh=scene!=scene_;
            // SteamVR can change the predicted interval on consecutive
            // calls. Resetting on each change loses the difficult windows
            // and with them the camera and scenery measurements. Compare
            // work against this pair's own period and report the range.
            sample_.period=std::min(sample_.period,period);
            sample_.maxPeriod=std::max(sample_.maxPeriod,period);
            sample_.periodChanges+=std::abs(period-previousPeriod_)>=.1f;
            const bool slow=interval>2*period;
            ++spread_[std::min(buckets-1,unsigned(std::ceil(interval)))];
            ++sample_.intervals;
            if(fresh) {
                if(place_<Report::places && lastInterval_>0) beat(Report::Before,lastInterval_);
                place_=Report::First;
            } else if(place_<Report::Later) ++place_;
            if(place_<Report::places) beat(place_,interval);
            lastInterval_=interval;
            sample_.fresh+=fresh;
            sample_.slow+=slow;
            sample_.slowFresh+=slow && fresh;
            sample_.shortened+=shortened;
            if(work.prediction>0 && prediction_>0 && work.prediction-prediction_>std::max(period,previousPeriod_)*1.5)
                ++sample_.predictionGaps;
            const bool over=work.prepare+work.eyes+work.held+work.launch+work.submit>period;
            if(work.launch>0) {
                ++sample_.launched;
                sample_.maxLaunch=std::max(sample_.maxLaunch,work.launch);
            }
            sample_.workOver+=over;
            sample_.workOverFresh+=over && fresh;
            sample_.maxPrepare=std::max(sample_.maxPrepare,work.prepare);
            sample_.maxEyes=std::max(sample_.maxEyes,work.eyes);
            sample_.maxSubmit=std::max(sample_.maxSubmit,work.submit);
            const auto step=[](Report::Step& s,float ms) {s.mean+=ms;s.peak=std::max(s.peak,ms);};
            step(sample_.wait,work.wait);step(sample_.begin,work.begin);
            step(sample_.prepare,work.prepare);step(sample_.eyes,work.eyes);
            step(sample_.flush,work.flush);step(sample_.acquire,work.acquire);
            step(sample_.submit,work.submit);
            sample_.firstUse.add(work.newPrograms,work.flush);
            sample_.calls+=work.calls;
            sample_.heldPairs+=work.held>0;
            sample_.maxHeld=std::max(sample_.maxHeld,work.held);
            if(work.gpu>0 && std::isfinite(work.gpu)) {
                ++sample_.gpuSamples;
                sample_.gpuOver+=work.gpu>period;
                sample_.averageGpu+=work.gpu;
                sample_.maxGpu=std::max(sample_.maxGpu,work.gpu);
            }
            sample_.averageAge+=float(work.age);
            sample_.maxAge=std::max(sample_.maxAge,float(work.age));
            sample_.maxSceneGap=std::max(sample_.maxSceneGap,float(ms-lastFresh_));
            if(fresh) lastFresh_=ms;
            sample_.evidence.add(work.packet.evidence);
#ifdef GW2VR_TEST_DELAY
            if(test::observePlayerTiming)
                test::observePlayerTiming(serial_,ms-start_,fresh,work.packet.evidence.actor);
#endif
            if(work.packet.upload>0) {
                ++sample_.imports;
                auto& avg=sample_.averageImport;
                auto& high=sample_.maxImport;
                auto duration=[](float ms,float& sum,float& peak){
                    sum+=ms;
                    peak=std::max(peak,ms);
                };
                duration(work.packet.fence,avg.fence,high.fence);
                duration(work.packet.decode,avg.decode,high.decode);
                duration(work.packet.queue,avg.queue,high.queue);
                duration(work.packet.upload,avg.upload,high.upload);
                duration(work.packet.draw,avg.draw,high.draw);
                if(work.packet.gpu>0) {
                    ++sample_.timedImports;
                    duration(work.packet.gpu,avg.gpu,high.gpu);
                    duration(work.packet.pickup,avg.pickup,high.pickup);
                }
            }
            if(work.packet.adopt>0) {
                ++sample_.adoptions;
                sample_.averageImport.adopt+=work.packet.adopt;
                sample_.maxImport.adopt=std::max(sample_.maxImport.adopt,work.packet.adopt);
                sample_.averageImport.build+=work.packet.build;
                sample_.maxImport.build=std::max(sample_.maxImport.build,work.packet.build);
            }
            sample_.peak=std::max(sample_.peak,interval);
            if(fixed && fixed_) {
                sample_.reachStep=std::max(sample_.reachStep,std::abs(back-back_));
                sample_.heightStep=std::max(sample_.heightStep,std::abs(height-height_));
            }
        }
        // Measure unchanged player samples on the submission clock. The age
        // of the input measures latency, which can be high even at a steady
        // cadence. Do not join missing, invalid or reversed observations.
        const auto pose=work.packet.evidence.actor.presented;
        if(contiguous && pose && pose_ && pose>=pose_) {
            const auto hold=ms-poseStart_,was=last_-poseStart_;
            ++sample_.poseIntervals;
            sample_.poseChanges+=pose!=pose_;
            sample_.held100+=was<100 && hold>=100;
            sample_.held200+=was<200 && hold>=200;
            // The same 400 ms hold can be a single missed presentation
            // or many successful presents showing an unchanged actor.
            // Keep evidence for this exact hold, across reporting windows.
            widestGap_=std::max(widestGap_,ms-last_);
            repeats_+=pose==pose_;
            if(float(hold)>sample_.maxHold) {
                sample_.maxHold=float(hold);
                sample_.gapInHold=float(widestGap_);
                sample_.repeatsInHold=repeats_;
            }
        }
        if(!contiguous || !pose || pose!=pose_) {
            poseStart_=ms;widestGap_=0;repeats_=0;
        }
        pose_=pose;
        scene_=scene;generation_=generation;last_=ms;prediction_=work.prediction;
        fixed_=fixed;back_=back;height_=height;previousPeriod_=period;
        if(ms-start_<5000) return false;
        unsigned n=0;
        for(unsigned i=0;i<buckets;++i) {
            n+=spread_[i];
            if(n*20>=19*sample_.intervals) {sample_.p95=float(i);break;}
        }
        for(unsigned p=0;p<Report::places;++p) if(auto& b=sample_.beat[p];b.count) {
            unsigned below=0,i=0;
            while(i<buckets-1 && 10*(below+=beats_[p][i])<9*b.count) ++i;
            b.mean/=float(b.count);b.slow=.5f*float(i+1);
        }
        sample_.reuses=reuses>=reuses_?reuses-reuses_:0;
        sample_.averageAge/=sample_.intervals;
        for(auto* s:{&sample_.wait,&sample_.begin,&sample_.prepare,&sample_.eyes,&sample_.flush,&sample_.acquire,&sample_.submit})
            s->mean/=sample_.intervals;
        if(sample_.gpuSamples) sample_.averageGpu/=sample_.gpuSamples;
        if(sample_.imports) {
            auto& avg=sample_.averageImport;
            avg.fence/=sample_.imports;avg.decode/=sample_.imports;
            avg.queue/=sample_.imports;avg.upload/=sample_.imports;
            avg.draw/=sample_.imports;
        }
        if(sample_.timedImports) {
            sample_.averageImport.gpu/=sample_.timedImports;
            sample_.averageImport.pickup/=sample_.timedImports;
        }
        if(sample_.adoptions) {
            sample_.averageImport.adopt/=sample_.adoptions;
            sample_.averageImport.build/=sample_.adoptions;
        }
        sample_.elapsedMs=float(ms-start_);
        sample_.serial=++serial_;
        out=sample_;
        start_=ms;reuses_=reuses;
        spread_={};beats_={};sample_={};sample_.period=sample_.maxPeriod=period;
        return true;
    }
};
} // namespace vr
