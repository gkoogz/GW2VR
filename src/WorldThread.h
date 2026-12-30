#pragma once
// The game world on its own thread and device. The headset thread asks for a
// pair at a predicted head pose once per refresh and never waits for one. It
// shows the newest finished pair, moved to the newest pose (see HeadView.h).
// Makes no OpenXR call. Owns the only active lab::Eyes while it runs.
#include "EyeWarp.h"
#include "LabEyes.h"
#include "PairExchange.h"
#include "PairWake.h"
#include "StereoGpuTime.h"
#include "WorldBudget.h"
#include "WorldInbox.h"
#include "WorldStereo.h"
#include "WorldPace.h"
#ifdef GW2VR_TEST_PAIR_TIMELINE
#include "PairTimeline.h"
#include "PairLead.h"
#endif
#ifdef GW2VR_MOTION_AUDIT
#include "PairRoom.h"
#include "RedrawWindow.h"
#endif
#include "host/SystemD3D.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace vr {
// The recentred room a pose was measured in.
struct HeadRoom {
    float origin[3]{},yaw{},scale=1;
    unsigned stereoDepth=WorldStereo::normal;
};
struct WorldRequest {
    uint64_t tick{};      // one per refresh, 0 for none
#if defined(GW2VR_TEST_PAIR_TIMELINE) || defined(GW2VR_MOTION_AUDIT)
    double postedAt{};    // arrival on the CPU clock, independent of XR clock
#endif
    double requestMs{};   // display time of the refresh that posted this request
    float leadMs{};
    bool prepare{};       // a live source exists, keep the scene moving
    bool geometry{};      // True VR is selected
    bool hold{};          // without a live scene, draw the last one again
    FrameInfo info{};
    Settings settings{};
    WorldStereo stereo;   // predicted scene eyes and their offsets
#ifdef GW2VR_MOTION_AUDIT
    audit::RedrawWindow motion;
#endif
    HeadRoom room{};
    float periodMs{};
    StereoFraming optics{};
    EyeSizePair output{};
    EyeLimits limits{};
    DXGI_FORMAT format{};
};
struct WorldPair {
    struct Image {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target;
        HANDLE shared{};
    };
    struct Side {
        Image color,depth,nearest;
        Image solid;  // depth without water and glass, made when it is first needed
        bool clear{}; // this picture has some
    } eye[2];
    EyeSizePair size{};
    DXGI_FORMAT format{};
    uint64_t images{};    // changes whenever the textures do
    // What was drawn. Written before the pair is sent, constant afterwards.
    Eye seats[2];         // poses in the room, with the wider lenses
    HeadRoom room{};
    lab::Eyes::Seat seat{};
    uint64_t serial{},generation{};
    uint64_t visit{};     // sequence numbers start again with each visit
    double requestMs{};
    float leadMs{};
    unsigned sequence{};
    bool held{},heading{};
    double started{};
    double captured{};    // when a live scene was captured, on the clock of started
    StereoPacing::Work::Import packet{}; // measurements of exactly this pair
#ifdef GW2VR_MOTION_AUDIT
    audit::ActorDelta actorDelta{};
#endif
};

class WorldThread {
    friend struct NameCoverTest;
public:
    using Pairs=PairExchange<WorldPair,3>;
#ifdef GW2VR_TEST_PAIR_TIMELINE
    // Called before the display chooses a slot, including while this
    // worker is busy recording a subsequent pair.
    void promoteFinished() noexcept {if(timeline_.enabled())timeline_.publish(pairs);}
#endif
    struct Status {
        bool live{},canHold{},materials=true,boom{};
        uint64_t serial{};  // commands seen by the pair that set these
        uint64_t visit{};
        double at{};
        float gpuMs{},latencyMs{},intervalMs{},charge{};
        unsigned pairs{},reuses{};
        GpuParts parts{};
        StereoGpuTime::Counts queries{};
        int priority{};
    };
    static constexpr float share=WorldPace::share;
    static constexpr float sideways=.035f,updown=.0175f; // spare view around the lens, radians

    explicit WorldThread(ID3D11Device* neighbour,Bridge& bridge):bridge_(bridge) {
        Microsoft::WRL::ComPtr<IDXGIDevice> dx;
        check(neighbour->QueryInterface(IID_PPV_ARGS(&dx)),"Find headset adapter");
        check(dx->GetAdapter(&adapter_),"Read headset adapter");
        thread_=std::thread(&WorldThread::run,this);
    }
    ~WorldThread() {
        inbox_.stop();
        if(thread_.joinable())thread_.join();
    }
    WorldThread(const WorldThread&)=delete;
    WorldThread& operator=(const WorldThread&)=delete;

    void post(WorldRequest request) {
#if defined(GW2VR_TEST_PAIR_TIMELINE) || defined(GW2VR_MOTION_AUDIT)
        request.postedAt=CameraTrack::now();
#endif
        inbox_.post(std::move(request));
    }
    void recenter() {inbox_.recenter();}
    // Pairs drawn before this moment are not live any more.
    uint64_t missingProjection(bool screen,bool lockHeading) {
        return inbox_.missingProjection(screen,lockHeading);
    }
    Status status() const {
        std::lock_guard guard(lock_);
        return status_;
    }
    // The pair is on display, or nothing is. A pair from before the game's
    // images were given back must never look like one of the next visit.
    void show(const WorldPair* pair) {
        std::lock_guard guard(lock_);
        lab::shown=pair && pair->visit==status_.visit?pair->sequence:0;
    }
    // GPU cost of the last measured pair, once.
    float takeGpu() noexcept {return measured_.exchange(0.f);}
    GpuParts takeParts() {
        std::lock_guard guard(lock_);
        return std::exchange(status_.parts,{});
    }
    // What came in with one pair, oldest first. Also for a pair that was
    // overtaken before it could be shown. Ask once per refresh.
    StereoPacing::Work::Import takeImport() {
        std::lock_guard guard(lock_);
        if(imports_.empty())return {};
        const auto first=imports_.front();
        imports_.erase(imports_.begin());
        return first;
    }
    // Leave more of the GPU to the headset thread, in refreshes per pair.
    void display(uint64_t generation,double now,double predicted,float period,bool live,unsigned pressure) noexcept {
        ease_=pressure;
        handoffs_.observe(generation,now,predicted,period,live && !pressure);
    }
    void outstanding(uint64_t frames,bool missing) noexcept {handoffs_.outstanding(frames,missing);}
    // Stop early after a problem. ended() tells when nothing is held any more.
    void fail(const char* why) {
        {
            std::lock_guard guard(lock_);
            if(reason_.empty())reason_=why;
        }
        inbox_.stop();
    }
    bool failed() const {std::lock_guard guard(lock_);return !reason_.empty();}
    std::string reason() const {std::lock_guard guard(lock_);return reason_;}
    bool ended() const noexcept {return ended_;}
    Pairs pairs;
#ifdef GW2VR_TEST_HANDOFF
    inline static std::atomic<unsigned> testDelayMs{},testFailAt{},testSkipped{},testLongestDelayMs{};
#endif
#ifdef GW2VR_TEST_HEAD
    inline static std::atomic<bool> testSkipPairFlush{};
    inline static std::atomic<unsigned> testResubmits{};
#endif
private:
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
#ifdef GW2VR_MOTION_AUDIT
    // Inspect only the front publication, before takeBatch can move its
    // snapshots. Carry a byte count and weak identity out of batchMutex.
    // The world thread still consumes every packet and owns all copies.
    struct StreamLookahead {
        StreamPrebuild slot;
        bool stopping{}; // under batchMutex
        std::thread worker;
        void run(ID3D11Device* device) {
            std::weak_ptr<CapturedBatch> seen;
            for(;;) {
                StreamPrebuild::Request request;
                {
                    std::unique_lock guard(batchMutex);
                    batchChanged.wait(guard,[&] {
                        if(stopping) return true;
                        const auto batch=std::atomic_load(&queuedBatch);
                        if(!batch || (!seen.owner_before(batch) && !batch.owner_before(seen))) return false;
                        seen=batch;
                        // Same ticket selection as NativeStereo::acquireLights.
                        for(const auto* draws:{&batch->draws,&batch->surfaces})
                            for(const auto& draw:*draws) if(draw.streamedVB) {
                                request=StreamPrebuild::Request(draw.streamedVB);
                                return request.bytes!=0;
                            }
                        return false;
                    });
                    if(stopping) return;
                }
                slot.prepare(device,request);
            }
        }
        bool start(ID3D11Device* device) {
            if(device->GetCreationFlags()&D3D11_CREATE_DEVICE_SINGLETHREADED) return false;
            try {
                worker=std::thread([this,device] {
                    try {run(device);} catch(...) {} // best effort, normal import remains available
                });
                return true;
            } catch(...) {return false;}
        }
        ~StreamLookahead() {
            if(!worker.joinable()) return;
            {
                std::lock_guard guard(batchMutex);
                stopping=true;
            }
            batchChanged.notify_all();
            worker.join();
        }
    };
#endif
    Bridge& bridge_;
    Ptr<IDXGIAdapter> adapter_;
    mutable std::mutex lock_;
    WorldInbox<WorldRequest> inbox_{batchMutex,batchChanged};
    Status status_{};
    std::string reason_;
    std::vector<StereoPacing::Work::Import> imports_;
    uint64_t revision_{};
    std::atomic<float> measured_{};
    std::atomic<unsigned> ease_{};
    WorldHandoff handoffs_;
    std::atomic<bool> ended_{};
#ifdef GW2VR_TEST_PAIR_TIMELINE
    audit::PairTimeline timeline_;
    uint64_t leftTicket_{};
#endif
    std::thread thread_;

    void run() noexcept {
        try {
            SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_ABOVE_NORMAL);
            work();
        } catch(const std::exception& e) {
            fail(e.what());
        } catch(...) {
            fail("Unexpected world failure");
        }
        StereoGpuTime::split(nullptr);
        pairs.close();
        ended_=true;
    }
    static void image(ID3D11Device* device,EyeExtent size,DXGI_FORMAT format,WorldPair::Image& out) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=size.width;d.Height=size.height;d.Format=format;
        d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        d.MiscFlags=D3D11_RESOURCE_MISC_SHARED;
        Ptr<IDXGIResource> resource;
        out={};
        check(device->CreateTexture2D(&d,nullptr,&out.texture),"Create world image");
        check(device->CreateRenderTargetView(out.texture.Get(),nullptr,&out.target),"Create world target");
        check(out.texture.As(&resource),"Share world image");
        check(resource->GetSharedHandle(&out.shared),"Get world image handle");
    }
    void images(ID3D11Device* device,WorldPair& pair,const EyeSizePair& size,DXGI_FORMAT format) {
        if(pair.images && pair.size.sameSize(size) && pair.format==format)return;
        pair.images=0;
        for(unsigned i=0;i<2;++i) {
            auto& e=pair.eye[i];
            image(device,size.eye[i],format,e.color);
            image(device,size.eye[i],DXGI_FORMAT_R16_FLOAT,e.depth);
            image(device,EyeWarp::tiles(size.eye[i]),DXGI_FORMAT_R32_FLOAT,e.nearest);
            e.solid={};
        }
        pair.size=size;pair.format=format;
        pair.images=++revision_;
    }
    // One eye with its depth, and with the depth without water for the names.
    void draw(ID3D11Device* device,ID3D11DeviceContext* ctx,lab::Eyes& eyes,EyeWarp& warp,WorldPair& pair,unsigned i,
              const Eye& eye,WorldStereo::Offset offset,const Settings& s) {
        auto& out=pair.eye[i];
        const auto size=pair.size.eye[i];
        out.clear=false;
        if(s.worldLabels)eyes.beforeWater=[&](ID3D11ShaderResourceView* depth) {
            if(!out.solid.texture) {
                image(device,size,DXGI_FORMAT_R16_FLOAT,out.solid);
                pair.images=++revision_;
            }
            out.clear=warp.copy(ctx,depth,size,out.solid.target.Get());
        };
        struct Release {lab::Eyes& e;~Release(){e.beforeWater=nullptr;}} release{eyes};
        eyes.draw(ctx,out.color.target.Get(),size.width,size.height,eye,i,nullptr,offset,
                  nullptr,nullptr,nullptr,s.worldScale);
#ifdef GW2VR_MOTION_AUDIT
        if(audit::motion::captureAlone && audit::motion::emptyEyes.load()>0) {
            constexpr float clear[]{0,0,0,0};
            for(auto* image:{&out.color,&out.depth,&out.nearest})ctx->ClearRenderTargetView(image->target.Get(),clear);
            return;
        }
#endif
        if(!warp.store(ctx,eyes.depth(),size,out.depth.target.Get(),out.nearest.target.Get()))
            throw std::runtime_error("Keep world depth");
    }
    static Eye wider(Eye eye) noexcept {
        const auto open=[](float tangent,float by){return std::tan(std::clamp(std::atan(tangent)+by,-1.45f,1.45f));};
        eye.left=open(eye.left,-sideways);eye.right=open(eye.right,sideways);
        eye.down=open(eye.down,-updown);eye.up=open(eye.up,updown);
        return eye;
    }
    void work() {
        Ptr<ID3D11Device> device;
        Ptr<ID3D11DeviceContext> ctx;
        D3D_FEATURE_LEVEL level{};
        const D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0};
        check(gw2vr::createSystemDevice(adapter_.Get(),D3D_DRIVER_TYPE_UNKNOWN,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                        levels,2,&device,&level,&ctx),"Create world device");
        // Above the game, well below the headset thread.
        Ptr<IDXGIDevice> scheduler;
        INT priority=0;
#ifdef GW2VR_TEST_PAIR_TIMELINE
        if(SUCCEEDED(device.As(&scheduler)) &&
           SUCCEEDED(scheduler->SetGPUThreadPriority(audit::pairLead.requested.load())) &&
           SUCCEEDED(scheduler->GetGPUThreadPriority(&priority)))audit::pairLead.applied=priority;
#else
        if(SUCCEEDED(device.As(&scheduler)) && SUCCEEDED(scheduler->SetGPUThreadPriority(2)))
            scheduler->GetGPUThreadPriority(&priority);
#endif
        EyeWarp warp;
        if(!warp.init(device.Get()))throw std::runtime_error("Prepare world depth");
        Ptr<ID3D11Query> done;
        D3D11_QUERY_DESC event{D3D11_QUERY_EVENT,0};
        check(device->CreateQuery(&event,&done),"Create world query");
        PairWake wake(ctx.Get());
#ifdef GW2VR_TEST_PAIR_TIMELINE
        using Lead=audit::PairLead;
        auto& report=audit::pairLead;
        const unsigned mode=report.mode;
        const bool fenced=mode!=Lead::Ordinary && timeline_.init(device.Get(),ctx.Get());
        if(mode)report.add(fenced?Lead::Init:Lead::Unsupported);
        audit::PairFifo<audit::PairFlight> flights;
        audit::LeadGate lead;
        double earnest=0;
        std::array<std::unique_ptr<PairWake>,Pairs::count> signals;
        if(fenced)for(auto& signal:signals)signal=std::make_unique<PairWake>(ctx.Get());
#endif
        lab::Eyes eyes;
        eyes.displays=false;
        WorldBudget budget;
        StereoGpuTime gpu;
#ifdef GW2VR_TEST_COPY_TIME
        gpu.worldSamples();
#endif
        WorldPace pace;
        FreshPace fresh;
        SourceRate supply;
        bool extended=false;
#ifdef GW2VR_MOTION_AUDIT
        audit::PairRoom timing;
        PairService pairService;
        bool shorter=false;
        bool waitScene=false;
        bool marginPending=false;
        audit::RedrawWindow lastDraw;
        SceneDemand::Service service;
#endif
        struct Finish {
            ID3D11DeviceContext* c;
            ~Finish(){StereoGpuTime::split(nullptr);c->ClearState();c->Flush();}
        } finish{ctx.Get()};
#ifdef GW2VR_MOTION_AUDIT
        StreamLookahead streams;
        if(audit::motion::prebuildStreams && streams.start(device.Get())) eyes.streamPrebuild=&streams.slot;
#endif
        int flying=-1;
        bool resubmitted=false;
        double started=0,submitted=0,due=0,first=0;
        uint64_t used=0;
        float cost=0,latency=0,interval=0;
        unsigned drawn=0;
        while(!inbox_.stopping()) {
            const bool closingScene=lab::discard.load();
            if(closingScene) {
                if(!lab::retired) {
                    std::lock_guard guard(lock_);
                    ++status_.visit;status_.live=status_.canHold=false;
                }
                eyes.retireIfClosed();
            }
            WorldInbox<WorldRequest>::Commands commands;
            const auto& q=inbox_.take(commands);
            const auto serial=commands.serial;
            if(commands.recenter)eyes.recenter();
            if(commands.missing)eyes.missingProjection(commands.screen,commands.lock);
#ifdef GW2VR_MOTION_AUDIT
            if(commands.recenter || commands.missing || !q.geometry || !q.prepare || lab::discard) {
                lastDraw={};waitScene=false;marginPending=false;
            }
#endif
            auto now=CameraTrack::now();
#ifdef GW2VR_TEST_PAIR_TIMELINE
            uint64_t completed=0;
            if(fenced) {
                completed=timeline_.publish(pairs);
                check(timeline_.status(),"World pair timeline");
                while(!flights.empty() && flights.front().ticket<=completed) {
                    const auto& sent=flights.front();
                    // Only the last single-flight interval belongs to PairRoom.
                    // Overlap and end-to-end times use separate counters.
                    if(flights.size()==1)timing.complete(now);
                    lead.observe(sent,now,report);
                    const float took=float(now-sent.started);
                    latency=latency?latency*.8f+took*.2f:took;
                    flights.pop();
                }
                if(!flights.empty() && now-flights.front().submitted>2000)
                    throw std::runtime_error("The graphics card did not signal the world timeline");
                flying=flights.empty()?-1:int(flights.back().slot);
            } else
#endif
            if(flying>=0) {
                BOOL yes{};
                const auto hr=ctx->GetData(done.Get(),&yes,sizeof yes,D3D11_ASYNC_GETDATA_DONOTFLUSH);
                if(FAILED(hr))check(hr,"Finish world pair");
                if(hr==S_OK) {
#ifdef GW2VR_MOTION_AUDIT
                    timing.complete(now);
                    // Before ready(), while the worker still owns this
                    // slot. A timeline run intentionally has no such mark.
                    pairs[unsigned(flying)].actorDelta.completed=now;
#endif
                    const float took=float(now-started);
                    latency=latency?latency*.8f+took*.2f:took;
                    pairs.ready(unsigned(flying));
                    flying=-1;
                } else if(now-submitted>2000) {
#if defined(GW2VR_TEST_DELAY) || defined(GW2VR_TEST_HANDOFF)
                    std::fprintf(stderr,"World pair %u: %.1f ms through submission, %.1f ms waiting for GPU completion, retiring %d.\n",
                                 drawn,submitted-started,now-submitted,int(lab::discard.load()));
#endif
                    throw std::runtime_error("The graphics card did not finish the world");
                } else if(!resubmitted && now-submitted>=100.) {
                    // GetData(DONOTFLUSH) cannot move a buffered event to
                    // the GPU. A parked world may never submit again. Send
                    // the existing commands once, without ending a new query,
                    // releasing the slot or extending the failure deadline.
                    ctx->Flush();
                    resubmitted=true;
#ifdef GW2VR_TEST_HEAD
                    ++testResubmits;
#endif
                }
            }
            const bool wanted=q.tick && (q.prepare || q.hold);
            if(!wanted) {
                std::lock_guard guard(lock_);
                status_.live=false;status_.canHold=eyes.canHold();status_.serial=serial;status_.at=now;
            }
            const bool early=q.prepare && q.geometry && !ease_.load() && lab::ownLoad && !lab::discard;
#ifdef GW2VR_MOTION_AUDIT
            const bool guardSupply=audit::motion::surplus;
            const auto window=guardSupply && audit::motion::displaySupply ?
                SourceRate::Window::Display : guardSupply && audit::motion::sustainedSupply ?
                SourceRate::Window::Sustained : guardSupply && audit::motion::highSupply ?
                SourceRate::Window::HighSupply : SourceRate::Window::Standard;
            bool shifted=false;
#else
            constexpr bool guardSupply=true;
            const auto window=SourceRate::playerWindow(q.periodMs);
#endif
            // Recheck on every wake, including pressure or a zone change
            // between scheduling a pair and the builder finishing it.
            if(!early || lab::failed || commands.recenter || commands.missing) {
                fresh.reset();supply.reset();
            }
            if(extended && (!fresh.valid(now,q.info.generation,q.periodMs) ||
               (guardSupply && (!handoffs_.allowed(q.info.generation) ||
                !supply.ready(now,q.info.generation,q.periodMs))))) {
                extended=false;first=due;
            }
            double builderUntil=due;
            auto turn=WorldPace::turn(now,first,due,wanted && q.tick!=used && flying<0,early,
                [&] {
                    if(eyes.packetReady())return true;
#ifdef GW2VR_MOTION_AUDIT
                    shifted=audit::pairTotals.head && !lab::failed &&
                        timing.eligible(now,q.info.generation,q.periodMs,q.stereo.eyes[0]);
                    return shifted;
#else
                    return false;
#endif
                });
#ifdef GW2VR_TEST_PAIR_TIMELINE
            // Overlap requires proof that the complete left side is done.
            // Never speculate on a repeat or create a queue of future poses.
            if(fenced && (commands.recenter || commands.missing || !early || lab::failed))
                lead.pause(now);
            if(fenced && mode>=Lead::Tail && flights.size()==1 && wanted &&
               used!=q.tick && lead.canStart(mode,flights.front(),completed,
                    q.info.generation,serial,q.periodMs,now,first,earnest,
                    early && !lab::failed && drawn>=40 && gpu.counts().submitted>0 &&
                    eyes.arrivalMaterialsReady() && (audit::motion::fixedPixels || !q.settings.adaptiveWorld) &&
                    now>=q.postedAt && now-q.postedAt<=1.5*q.periodMs) &&
               eyes.packetReady()) {
                turn=WorldPace::Turn::Draw;
            }
#endif
#ifdef GW2VR_MOTION_AUDIT
            if(turn==WorldPace::Turn::Draw && audit::motion::marginMs && early && flying<0 &&
               drawn>=60 && eyes.canHold() && !lab::failed && !closingScene &&
               fresh.valid(now,q.info.generation,q.periodMs) &&
               supply.ready(now,q.info.generation,q.periodMs) && handoffs_.allowed(q.info.generation) &&
               eyes.buildingPacket() && !eyes.packetReady()) {
                if(const auto end=audit::BuildMargin::until(now,started,due,q.postedAt,q.periodMs,
                                                            interval,audit::motion::marginMs)) {
                    if(audit::motion::fitBuild && !eyes.fitsBuild<audit::BuildMargin>(due,end)) {
                        ++audit::motion::fitRefused;
                    } else {
                        if(!marginPending)++audit::motion::marginTried;
                        marginPending=true;builderUntil=end;
                        turn=WorldPace::Turn::Builder;
                    }
                }
            }
            // Measure the value of re-drawing a scene between imports.
            // Keep checking for uploads and service at least one normal
            // request every 75 ms even if a builder or a map transition stalls.
            if(turn==WorldPace::Turn::Draw && early && !lab::failed &&
               drawn>=60 && eyes.canHold() && !eyes.packetReady() &&
               ((audit::motion::onArrival && now-started<75.) ||
                (audit::motion::quietWait && audit::motion::overlap &&
                 lastDraw.mayHold(q.motion,now-started,now-due,q.periodMs,eyes.buildingPacket())))) {
                if(!waitScene)++audit::motion::suppressed;
                waitScene=true;
                turn=WorldPace::Turn::Idle;
            }
#endif
            if(turn==WorldPace::Turn::Draw) {
                const int index=pairs.begin();
#ifdef GW2VR_TEST_PAIR_TIMELINE
                if(fenced && flying>=0 && index<0)report.add(Lead::Blocked);
#endif
                if(index>=0) {
                    used=q.tick;
#ifdef GW2VR_MOTION_AUDIT
                    if(waitScene && !eyes.packetReady())++audit::motion::fallbackRedraws;
                    waitScene=false;
                    if(audit::motion::captureAlone && drawn>=60)audit::motion::emptyEyes+=2;
                    const auto previous=eyes.pictureSequence();
                    audit::issuing={now};
                    audit::preparing={now};
#endif
#ifdef GW2VR_TEST_PAIR_TIMELINE
                    leftTicket_=0;
#endif
                    if(draw(device.Get(),ctx.Get(),eyes,budget,gpu,warp,q,serial,pairs[unsigned(index)],now
#ifdef GW2VR_TEST_PAIR_TIMELINE
                            ,flights.empty() || !report.prepareOnly ? 0 : flights.front().ticket,
                            flights.empty() ? nullptr : signals[flights.front().slot].get()
#endif
                            )) {
#ifdef GW2VR_TEST_HANDOFF
                        if(testFailAt && drawn+1>=testFailAt)throw std::runtime_error("Test failure");
                        if(const unsigned ms=testDelayMs) {
                            std::this_thread::sleep_for(std::chrono::milliseconds(ms));
                            testLongestDelayMs=std::max(testLongestDelayMs.load(),ms);
                        }
#endif
#ifdef GW2VR_MOTION_AUDIT
                        audit::issuing[audit::PairIssue::Finalized]=CameraTrack::now();
                        lastDraw=q.motion;
#endif
#ifdef GW2VR_TEST_PAIR_TIMELINE
                        uint64_t ticket=0;
                        if(fenced) {
                            ticket=timeline_.signal();
                            if(!ticket)throw std::runtime_error("Could not signal the world pair");
                        } else
#endif
                        ctx->End(done.Get());
                        const bool live=!pairs[unsigned(index)].held;
                        const auto& size=pairs[unsigned(index)].size.eye;
                        const bool withinLimit=WorldHandoff::fits(size[0].width,size[0].height) &&
                            WorldHandoff::fits(size[1].width,size[1].height);
#ifdef GW2VR_MOTION_AUDIT
                        auto& notify=
#ifdef GW2VR_TEST_PAIR_TIMELINE
                            fenced?*signals[unsigned(index)]:
#endif
                            wake;
                        if(notify.flush(ctx.Get(),!audit::motion::pollPairs))
                            ++audit::motion::eventPairs;
                        timing.finish(now,q.info.generation,q.periodMs,q.stereo.eyes[0],
                            early && live && !lab::failed,eyes.pictureSequence()!=previous,shifted);
                        if(marginPending) {
                            if(live && eyes.pictureSequence()!=previous)++audit::motion::marginNew;
                            else ++audit::motion::marginOld;
                            marginPending=false;
                        }
                        if(extended && now<due && live && eyes.pictureSequence()!=previous)
                            ++audit::motion::freshStarts;
#else
#ifdef GW2VR_TEST_HEAD
                        if(!testSkipPairFlush.exchange(false))
#endif
                            wake.flush(ctx.Get());
#endif
                        // The first pair in a zone can spend seconds compiling
                        // materials. Keep that cost in the measured latency,
                        // but the completion fence only exists from here on.
                        submitted=CameraTrack::now();
                        resubmitted=false;
#ifdef GW2VR_MOTION_AUDIT
                        audit::issuing[audit::PairIssue::Flushed]=submitted;
                        pairs[unsigned(index)].actorDelta.issued=submitted;
                        auto& delivery=pairs[unsigned(index)].actorDelta.delivery;
                        delivery.request=q.postedAt;
                        delivery.first=first;
                        delivery.due=due;
                        delivery.shortened=shorter && extended;
                        if(live && !lab::failed) {
                            audit::pairTotals.issue.finish(audit::issuing,eyes.pictureSequence()!=previous);
                            audit::pairTotals.prep.finish(audit::preparing,eyes.pictureSequence()!=previous);
                        }
#endif
#ifdef GW2VR_TEST_PAIR_TIMELINE
                        if(fenced) {
                            const bool canLead=live && early && !lab::failed && !lab::discard &&
                                !ease_.load() && eyes.arrivalMaterialsReady() && !pairs[unsigned(index)].held;
                            if(!flights.empty())report.add(Lead::Overlap);
                            if(!flights.push({unsigned(index),leftTicket_,ticket,q.info.generation,serial,
                                              now,submitted,q.periodMs,canLead}) ||
                               !pairs.sent(unsigned(index),ticket))
                                throw std::runtime_error("World pair submission lost ownership");
                        } else
#endif
                        pairs.sent(unsigned(index));
#ifdef GW2VR_TEST_PAIR_TIMELINE
                        report.add(Lead::Sent);
                        report.add(Lead::Submitted,Lead::us(submitted-now));
                        if(lead.cooling(now))report.add(Lead::Backoff);
                        if(started>0 && now-started<500) {
                            report.add(Lead::Intervals);
                            report.add(Lead::Cycle,Lead::us(now-started));
                        }
#endif
                        if(started>0 && now-started<500)interval=interval?interval*.8f+float(now-started)*.2f:float(now-started);
                        started=now;flying=index;++drawn;
                        const float measured=gpu.take();
#ifdef GW2VR_MOTION_AUDIT
                        const auto issuedRevision=budget.revision();
#endif
                        if(measured>0) {
                            cost=cost?cost*.7f+measured*.3f:measured;
                            measured_=measured;
                        }
                        // One and a half refreshes for a pair. The size of
                        // the world follows, as it does without this thread.
                        if(lab::ownLoad)
                            budget.sample(GetTickCount64(),std::min(22.f,1.5f*q.periodMs),measured,gpu.tag(),gpu.pixels());
                        const float refresh=std::clamp(q.periodMs,4.f,25.f);
                        const auto ease=ease_.load();
                        due=started+pace.interval(cost,refresh,ease);
                        first=measured>0 ? started+pace.readyInterval(cost,refresh,ease) : due;
#ifdef GW2VR_MOTION_AUDIT
                        if(ease && audit::motion::slotBudget && live && lab::ownLoad && !lab::discard &&
                           !lab::failed && (!gpu.tag() || gpu.tag()==budget.revision()))
                            first=due=started+pace.slotInterval(cost,refresh,ease);
                        if(const auto mode=audit::motion::serviceMode.load()) {
                            const bool continuous=live && q.prepare && q.geometry && lab::ownLoad &&
                                !lab::discard && !lab::failed && !commands.recenter && !commands.missing &&
                                issuedRevision==budget.revision();
                            const float span=pairService.sample(started,q.info.generation,issuedRevision,q.periodMs,
                                continuous?gpu.lastSpan():0.f);
                            if(span>0) {
                                ++audit::motion::serviceRuns;
                                cost=span;
                                due=started+(mode==2 ? PairService::interval(span,refresh,ease,pace) :
                                    pace.interval(span,refresh,ease));
                                first=measured>0 ? started+pace.readyInterval(span,refresh,ease) : due;
                                if(ease || first>due)first=due;
                            }
                        }
#endif
                        // In the three unsampled gaps, keep the measured budget
                        // only with both spare source frames and a healthy display.
                        // WorldPace still requires a completed packet before due.
                        const bool valid=early && live && !ease && lab::ownLoad && !lab::discard &&
                            !lab::failed && (!gpu.tag() || gpu.tag()==budget.revision());
                        const bool carry=fresh.carry(started,q.info.generation,q.periodMs,
                            gpu.counts().submitted,measured,valid);
                        double potential=carry ? started+pace.readyInterval(cost,refresh,ease) : first;
#ifdef GW2VR_TEST_PAIR_TIMELINE
                        earnest=potential;
#endif
                        const bool plenty=supply.observe(started,q.info.generation,q.periodMs,q.info.sequence,
                            valid && !commands.missing && !commands.recenter && withinLimit,window);
                        const bool spare=plenty && handoffs_.allowed(q.info.generation);
                        extended=carry && spare;
#ifdef GW2VR_MOTION_AUDIT
                        if(plenty)++audit::motion::supplyOpen;
                        if(!guardSupply)extended=carry && bool(audit::motion::freshPace);
                        // The trial changes only the refresh floor for an
                        // already eligible pair. The same display, source,
                        // GPU, packet-ready and single-flight checks apply.
                        shorter=false;
                        if(guardSupply && spare && audit::shorterFloor && (carry || measured>0) &&
                           fresh.valid(started,q.info.generation,q.periodMs)) {
                            const double sooner=started+pace.readyInterval(cost,refresh,ease,true);
                            if(sooner<potential) {
                                potential=sooner;
                                shorter=extended=true;
                            }
                        }
                        if(extended && potential<due)++audit::motion::supplyEarly;
                        timing.begin(started,submitted,potential,due,q.info.generation,q.periodMs,
                            q.stereo.eyes[0],valid);
#endif
                        if(extended)first=potential;
#ifdef GW2VR_MOTION_AUDIT
                        if(audit::motion::onDemand) {
                            // Supply is timed against the earliest permitted
                            // next pair. Issuance, import and the order of
                            // every packet already accepted stay unchanged.
                            const double work=(delivery.published-delivery.began)+(delivery.built-delivery.picked);
                            const bool validClock=live && q.prepare && q.geometry && lab::ownLoad &&
                                !lab::discard && !lab::failed && !commands.recenter && !commands.missing &&
                                delivery.sequence==eyes.pictureSequence() && delivery.began>0 &&
                                delivery.published>delivery.began && delivery.built>delivery.picked;
                            audit::motion::capturePlan.publish(service.observe(q.info.generation,
                                delivery.sequence,started,first,validClock?work:0.));
                        }
#endif
                        std::lock_guard guard(lock_);
                        status_.pairs=drawn;status_.gpuMs=cost;status_.latencyMs=latency;status_.intervalMs=interval;
                        status_.charge=pace.own();
                        status_.queries=gpu.counts();status_.priority=priority;
                        status_.reuses=eyes.lightReuses();status_.boom=eyes.boomContact();
                        status_.materials=eyes.arrivalMaterialsReady();
                        if(gpu.partCount()>=16)pace.window(status_.parts=gpu.takeParts());
                    } else {
                        pairs.drop(unsigned(index));
                        first=due=now+4;
                        extended=false;fresh.reset();supply.reset();
#ifdef GW2VR_MOTION_AUDIT
                        timing.reset();
#endif
                    }
                }
            }
            check(device->GetDeviceRemovedReason(),"World device");
            now=CameraTrack::now();
#ifdef GW2VR_TEST_SCENE_JOB
            // Only after a pair was sealed. Keep the incoming scene and
            // its camera private until the usual adoption at the next draw.
            if(audit::earlyReference.mode && audit::earlyReference.mode!=4 && flying>=0 && early && !lab::failed && drawn>=20 &&
               audit::motion::fixedPixels && !commands.recenter && !commands.missing &&
               eyes.tryReference(device.Get(),ctx.Get(),q.output.eye[0].width,q.output.eye[0].height,q.format))
                continue;
#endif
            if(turn==WorldPace::Turn::Builder && eyes.waitForBuilder(builderUntil-now))continue;
            // Check under the publisher's lock so a scene cannot arrive
            // between looking for it and going to sleep. Upload outside
            // the lock, then poll immediately: the GPU can finish during it.
            std::unique_lock guard(batchMutex);
            if(inbox_.stopping())break;
            if(q.prepare && q.geometry && std::atomic_load(&queuedBatch) && eyes.acceptsEarlyPacket()) {
                guard.unlock();
                eyes.afterProjection(device.Get(),ctx.Get());
                continue;
            }
            auto& waiting=
#ifdef GW2VR_TEST_PAIR_TIMELINE
                fenced && !flights.empty()?*signals[flights.front().slot]:
#endif
                wake;
            if(flying>=0 && waiting.armed()) {
                guard.unlock();
#ifdef GW2VR_MOTION_AUDIT
                if(waiting.wait())++audit::motion::eventWakes;
#else
                waiting.wait();
#endif
                continue;
            }
            // The headset may have posted while this pair was being
            // issued. Both the check and the wait use the posting lock.
            if(inbox_.pendingLocked() || (!closingScene && lab::discard))continue;
            const double nap=inbox_.napMs(flying>=0,closingScene && !lab::retired,
                                          wanted && used!=q.tick,first-now);
            batchChanged.wait_for(guard,std::chrono::duration<double,std::milli>(nap));
        }
    }
    // Records one pair, live or held. False if there is nothing to draw.
    bool draw(ID3D11Device* device,ID3D11DeviceContext* ctx,lab::Eyes& eyes,WorldBudget& budget,StereoGpuTime& gpu,
              EyeWarp& warp,const WorldRequest& q,uint64_t serial,WorldPair& pair,double now
#ifdef GW2VR_TEST_PAIR_TIMELINE
              ,uint64_t priorTicket,PairWake* priorWake
#endif
              ) {
        FrameInfo info=q.info;
        const auto& s=q.settings;
        eyes.quality(PairQuality::from(s.level(),s.smoothEdges));
        bool live=false;
#ifdef GW2VR_TEST_COPY_TIME
        const auto incoming=eyes.pictureSequence();
#endif
        if(q.prepare) {
            live=eyes.prepare(device,ctx,info,bridge_,s.lockHeading,s.cameraOrigin,q.geometry,s.fullZoom) && q.geometry;
            pair.captured=CameraTrack::now()-lab::ageMs;
            eyes.optics(q.optics);
        }
        {
            std::lock_guard guard(lock_);
            status_.live=live;status_.canHold=eyes.canHold();status_.serial=serial;status_.at=now;
            pair.visit=status_.visit;
        }
        if(live) {
            eyes.frameTurn(q.leadMs,q.stereo.eyes);
            if(eyes.orbiting())eyes.locateOrbit(q.stereo.eyes[0],q.stereo.eyes[1]);
        } else if(!q.hold || !eyes.hold(q.stereo.eyes[0],q.stereo.eyes[1]))return false;
#ifdef GW2VR_MOTION_AUDIT
        audit::issuing[audit::PairIssue::Prepared]=CameraTrack::now();
        audit::preparing[audit::Preparation::Finish]=audit::issuing[audit::PairIssue::Prepared];
#endif
        const auto tick=GetTickCount64();
        bool adaptive=s.adaptiveWorld && eyes.canResolveWorld();
#ifdef GW2VR_MOTION_AUDIT
        if(audit::motion::fixedPixels)adaptive=false;
#endif
        budget.configure(q.output,q.limits,adaptive,q.info.generation,tick,s.leastWorld(),budgetShare(s.level()));
        auto size=adaptive?budget.world():q.output;
#ifdef GW2VR_MOTION_AUDIT
        if(audit::motion::halfPixels)for(auto& e:size.eye) {
            e.width=unsigned(std::lround(e.width*.7071067812));
            e.height=unsigned(std::lround(e.height*.7071067812));
        }
        audit::motion::sampledSize=size.eye[0].width;
#endif
        images(device,pair,size,q.format);
        pair.room=q.room;pair.serial=serial;pair.generation=q.info.generation;
        pair.requestMs=q.requestMs;pair.leadMs=q.leadMs;
        pair.held=!live;pair.started=now;pair.heading=false;
#ifdef GW2VR_TEST_PAIR_TIMELINE
        if(live && priorTicket && priorWake)
            audit::LeadGate::afterPrepare(audit::pairLead,[]{return CameraTrack::now();},[&] {
                const auto done=timeline_.publish(pairs);
                check(timeline_.status(),"Prepared-pair timeline");
                return done>=priorTicket;
            },[&] {
                if(inbox_.stopping() || lab::discard || !priorWake->armed())return false;
                if(priorWake->wait())++audit::motion::eventWakes;
                return true;
            });
#endif
        if(live)gpu.start(ctx,q.info.generation,budget.revision(),adaptive?tick:0);
        StereoGpuTime::split(ctx);
        gpu.beginHandoffs(q.info.generation,live && q.prepare && q.geometry &&
            lab::ownLoad && !lab::failed && !lab::discard && q.periodMs>=4 && q.periodMs<=25,ease_,handoffs_,
            WorldHandoff::fits(size.eye[0].width,size.eye[0].height) &&
            WorldHandoff::fits(size.eye[1].width,size.eye[1].height));
#ifdef GW2VR_MOTION_AUDIT
        audit::issuing[audit::PairIssue::Images]=CameraTrack::now();
#endif
        for(unsigned i=0;i<2;++i) {
            unsigned view=i;
#ifdef GW2VR_MOTION_AUDIT
            if(audit::motion::matchedLight)view=0;
#endif
            pair.seats[i]=wider(q.stereo.eyes[view]);
            auto eye=pair.seats[i];
            if(s.lockHeading)pair.heading=eyes.align(eye);
            else if(live)eyes.unlockHeading();
            eyes.lensCover(i,nullptr);
            draw(device,ctx,eyes,warp,pair,i,eye,q.stereo.offset(view),s);
#ifdef GW2VR_TEST_PAIR_TIMELINE
            if(!i && live && timeline_.enabled()) {
                leftTicket_=timeline_.signal();
                if(!leftTicket_)throw std::runtime_error("Could not signal the first world eye");
                audit::pairLead.add(audit::PairLead::PriorLeft);
            }
#endif
#ifdef GW2VR_MOTION_AUDIT
            audit::issuing[audit::PairIssue::Left+i]=CameraTrack::now();
#endif
        }
#ifdef GW2VR_TEST_WORLD_SPLIT
        StereoGpuTime::endSplitSample();
#endif
        StereoGpuTime::split(nullptr);
#ifdef GW2VR_TEST_COPY_TIME
        if(live)gpu.workerKind(audit::motion::captureAlone && audit::motion::emptyEyes.load() ? 3u :
                               eyes.pictureSequence()!=incoming ? 2u : 1u);
#endif
        if(live)gpu.finish(ctx);
        pair.seat=eyes.seat();
        // The map can retire late work without replacing this picture.
        pair.sequence=eyes.pictureSequence();
        pair.packet=eyes.takeImport();
#ifdef GW2VR_MOTION_AUDIT
        const bool actors=live && audit::actorProbe.load(std::memory_order_relaxed);
        pair.actorDelta=actors ? eyes.actorDelta(q.periodMs) : audit::ActorDelta{};
        pair.actorDelta.tick=actors ? q.tick : 0;
        if(actors) pair.actorDelta.began=now;
#endif
        {
            std::lock_guard guard(lock_);
            // Bound the history even if the consumer pauses during a map change.
            if(imports_.size()>=16)imports_.erase(imports_.begin());
            imports_.push_back(pair.packet);
        }
        return true;
    }
};
} // namespace vr
