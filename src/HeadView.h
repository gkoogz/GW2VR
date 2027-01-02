#pragma once
// The headset thread's side of WorldThread.h. Shows the newest finished world
// pair from the present head pose. Everything here runs on the headset thread
// and device, and nothing waits for the other thread or for the GPU.
#include "HudDraw.h"
#include "DisplayRetirement.h"
#include "HeadPace.h"
#include "WorldThread.h"
#ifdef GW2VR_TEST_TRUE_DEPTH_PROOF
#include "../tests/CenterProof.h"
#endif
#include <DirectXMath.h>
#include <array>
#include <future>

namespace vr {
class HeadView {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct Opened {
        uint64_t images{};
        struct Side {Ptr<ID3D11ShaderResourceView> color,depth,nearest,solid;} eye[2];
    };
    using Retirement=DisplayRetirement<WorldThread::Pairs::count>;
    Ptr<ID3D11Device> device_;
    EyeWarp warp_;
    std::array<Opened,WorldThread::Pairs::count> opened_;
    std::array<Ptr<ID3D11Query>,Retirement::capacity> done_;
    Retirement uses_;
    int slot_=-1;
    bool drawn_{};
    std::future<std::unique_ptr<LitStereo>> preparing_;
    std::unique_ptr<LitStereo> pointer_;
    PointerPresentation presentation_{};
    PointerPress press_{};
    // Depth of the picture as this eye sees it now. The names of an eye are
    // drawn right after its picture, so eyes of one size share an image.
    using Reached=EyeWarp::Reached;
    Reached reached_[2];
    const Reached* shownDepth_{};
    Eye shownFrom_{};
    int reachedBy_=-1;
    bool open(WorldPair& pair,Opened& out) {
        if(out.images==pair.images)return true;
        out={};
        const auto view=[&](HANDLE handle,Ptr<ID3D11ShaderResourceView>& to) {
            Ptr<ID3D11Texture2D> image;
            return handle && SUCCEEDED(device_->OpenSharedResource(handle,IID_PPV_ARGS(&image))) &&
                SUCCEEDED(device_->CreateShaderResourceView(image.Get(),nullptr,&to));
        };
        for(unsigned i=0;i<2;++i)
            if(!view(pair.eye[i].color.shared,out.eye[i].color) || !view(pair.eye[i].depth.shared,out.eye[i].depth) ||
               !view(pair.eye[i].nearest.shared,out.eye[i].nearest) ||
               (pair.eye[i].solid.shared && !view(pair.eye[i].solid.shared,out.eye[i].solid))) {out={};return false;}
        out.images=pair.images;
        return true;
    }
public:
    bool init(ID3D11Device* device) {
        device_=device;
        reached_[0]=reached_[1]={};reachedBy_=-1;
        if(!warp_.init(device))return false;
        D3D11_QUERY_DESC d{D3D11_QUERY_EVENT,0};
        for(auto& q:done_)if(FAILED(device->CreateQuery(&d,&q)))return false;
        // Compiling the pointer takes a while. Never do it on this thread.
        preparing_=std::async(std::launch::async,[device=Ptr<ID3D11Device>(device)] {
            auto lit=std::make_unique<LitStereo>();
            lit->initPointer(device.Get());
            return lit;
        });
        return true;
    }
    // A future created with launch::async may join in its destructor.
    // Collect a late result on the regular frame loop, never wait here.
    void collectPointer(bool keep) noexcept {
        if(preparing_.valid() && preparing_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            try {
                auto result=preparing_.get();
                if(keep)pointer_=std::move(result);
            } catch(...) {}
        }
    }
    // Only after the worker has exited. No shared slot can be recycled
    // by that device again, even on a failed event query.
    void retire() noexcept {
        opened_={};done_={};uses_={};slot_=-1;drawn_=false;
        reached_[0]=reached_[1]={};shownDepth_=nullptr;reachedBy_=-1;
        warp_={};pointer_.reset();device_.Reset();
        collectPointer(false);
#ifdef GW2VR_TEST_HEAD
        testOpenViews=countOpenViews();
#endif
    }
    // Give back every pair whose last use the GPU has finished.
    void poll(ID3D11DeviceContext* ctx,WorldThread& world) {
        using Result=Retirement::Result;
        const auto result=uses_.poll(GetTickCount64(),[&](unsigned index) {
#ifdef GW2VR_TEST_HEAD
            if(testQueryFailure)return Result::Failed;
#endif
            const auto hr=ctx->GetData(done_[index].Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
            return hr==S_OK?Result::Complete:hr==S_FALSE?Result::Pending:Result::Failed;
        },[&](unsigned index) {
            ctx->End(done_[index].Get());
            ctx->Flush();
        },[&](unsigned slot){world.pairs.rested(slot);});
        if(result==Result::Failed || result==Result::Timeout) {
            world.fail(result==Result::Failed?"The headset image completion query failed":
                                              "The graphics card did not finish the headset images");
            return;
        }
        world.outstanding(uses_.outstanding(),uses_.missing());
        collectPointer(true);
    }
    // The newest finished pair, or the one shown before. Null if none.
#ifdef GW2VR_TEST_HEAD
    inline static std::atomic<unsigned> testSelections{};
    inline static std::atomic<bool> testQueryFailure{};
    inline static std::atomic<unsigned> testOpenViews{};
    unsigned countOpenViews() const noexcept {
        unsigned count=0;
        for(const auto& views:opened_)for(const auto& side:views.eye)
            count+=bool(side.color)+bool(side.depth)+bool(side.nearest)+bool(side.solid);
        return count;
    }
#endif
    const WorldPair* newest(WorldThread& world,bool& fresh) {
#ifdef GW2VR_TEST_HEAD
        ++testSelections;
#endif
        int old=-1;
#ifdef GW2VR_TEST_PAIR_TIMELINE
        world.promoteFinished();
#endif
        const int next=world.pairs.take(old);
#ifdef GW2VR_TEST_HANDOFF
        WorldThread::testSkipped=unsigned(world.pairs.counts().skipped);
#endif
        if(old>=0 && uses_.replaced(unsigned(old)))world.pairs.rested(unsigned(old));
        fresh=next!=slot_ || old>=0;
        slot_=next;
        if(slot_<0)return nullptr;
        auto& pair=world.pairs[unsigned(slot_)];
        if(!open(pair,opened_[unsigned(slot_)]))throw std::runtime_error("Could not open the world images");
#ifdef GW2VR_TEST_HEAD
        testOpenViews=countOpenViews();
#endif
        return &pair;
    }
    // The pose of each eye in the game world, for new poses in the room.
    static bool place(const WorldPair& pair,const Eye (&seats)[2],Eye (&out)[2],WalkObserver& observer,
                      const TrackedView& tracked={},float* displayedDesk=nullptr,OrbitOffset pivot={},
                      const FrameInfo* native=nullptr,EyeWarp::Surround* surround=nullptr,
                      SweepResult* result=nullptr) noexcept {
        if(result)*result={};
        if(surround)*surround={};
        if(displayedDesk)*displayedDesk=pair.seat.desk;
        observer=pair.seat.observer;
        const auto finish=[&](bool orbit) {
            const auto allowed=[&](bool wide) {
                return EyeWarp::withinTravel(out[0],pair.seat.placed[0],wide) &&
                       EyeWarp::withinTravel(out[1],pair.seat.placed[1],wide);
            };
            if(allowed(orbit))return orbit;
            // A large room jump or recenter can cross the warp limit in
            // just one eye. Keep the pair at its rendered centre, with
            // the fresh binocular axis, spacing and rotations. Never mix
            // the old origin in one eye with the new one in the other.
            for(unsigned k=0;k<3;++k) {
                const float middle=.5f*(pair.seat.placed[0].position[k]+pair.seat.placed[1].position[k]);
                const float half=.5f*(out[1].position[k]-out[0].position[k]);
                out[0].position[k]=middle-half;
                out[1].position[k]=middle+half;
            }
            if(!allowed(false))for(unsigned i=0;i<2;++i)
                std::copy_n(pair.seat.placed[i].position,3,out[i].position);
            // No valid world ray joins the current physical location to
            // this emergency origin. Desktop controls remain independent.
            observer={};
            if(displayedDesk)*displayedDesk=pair.seat.desk;
            return false;
        };
        for(unsigned i=0;i<2;++i)out[i]=seats[i];
        if(observer.valid) {
            const auto& source=pair.seat.source;
            if(observer.depthCamera!=DepthDrive::Separate) {
                // Rebase BOTH eyes and the pointing origin together. A new
                // game image can arrive between preparing the surround and
                // drawing it. Only its own camera can move this pair.
                const bool orbit=observer.depthCamera==DepthDrive::Head;
                if(native && native->generation==pair.generation && native->trueDepth &&
                   native->cameraOnly && native->panel==GamePanel::Ordinary && !pair.held) {
                    auto aligned=observer;
                    auto yaw=native->deskYaw;
                    Eye eyes[2]{seats[0],seats[1]};
                    if(aligned.depthPosition(source,native->camera,yaw,observer.depthCamera,native->mousePitch) &&
                       aligned.apply(source,eyes[0]) && aligned.apply(source,eyes[1])) {
                        const bool ordinary=EyeWarp::withinTravel(eyes[0],pair.seat.placed[0],orbit) &&
                                            EyeWarp::withinTravel(eyes[1],pair.seat.placed[1],orbit);
                        // A fresh game image is already at the right
                        // viewpoint. Only the old periphery needs a warp.
                        const bool turning=surround && (!ordinary || orbit) &&
                            pair.nativeTurn.continues(*native,pair.seats,seats,result) &&
                            DepthTurn::surround(pair.seat.placed,eyes,*surround);
                        if(ordinary || turning) {
                            if(ordinary && result)result->extended=false;
                            observer=aligned;
                            if(DepthTurn::read(*native).arm.valid)
                                std::copy_n(native->pivot.feet,3,observer.avatar);
                            std::copy_n(eyes,2,out);
                            if(displayedDesk)*displayedDesk=yaw;
                            return orbit || turning;
                        }
                    }
                }
                // No evidence of a continuous turn across this gap.
                // Leave both eyes at the older coherent location. No
                // synthetic mouse preview or second orbit is applied.
                if(observer.apply(source,out[0]) && observer.apply(source,out[1]))
                    return finish(orbit);
                observer={};
                for(unsigned i=0;i<2;++i)out[i]=follow(pair.seats[i],pair.seat.placed[i],seats[i]);
                return finish(false);
            }
            const bool orbit=observer.lateOrbit(source,pair.seat.orbit,pair.seats,seats,pivot);
            if(observer.apply(source,out[0]) && observer.apply(source,out[1])) {
                // A fresh head pose always wins. Spend only the remaining
                // positional allowance on the mouse turn. If either eye
                // fails, use the original pair and its original pointer.
                if(displayedDesk && !pair.held && !pair.seat.delayed && tracked.valid &&
                   pair.seat.turn.meets(tracked.turn) && pair.seat.turn.covers(seats) &&
                   (orbit || !pair.seat.orbit.valid)) {
                    const float limit=orbit ? 2.94f : 1.44f;
                    float room=limit;
                    for(unsigned i=0;i<2;++i) {
                        const auto* a=pair.seat.placed[i].position;
                        const auto* b=out[i].position;
                        const auto moved=std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
                        room=std::min(room,limit-moved);
                    }
                    auto next=observer;
                    auto yaw=pair.seat.desk;
                    Eye adjusted[2]{seats[0],seats[1]};
                    if(next.presentPan(source,pair.seat.turn,tracked,yaw,room) &&
                       next.apply(source,adjusted[0]) && next.apply(source,adjusted[1])) {
                        observer=next;
                        *displayedDesk=yaw;
                        for(unsigned i=0;i<2;++i)out[i]=adjusted[i];
                    }
                }
                return finish(orbit);
            }
        }
        for(unsigned i=0;i<2;++i)out[i]=follow(pair.seats[i],pair.seat.placed[i],seats[i]);
        return finish(false);
    }
    // The same head movement seen from another frame of reference.
    static Eye follow(const Eye& seat,const Eye& placed,const Eye& now) noexcept {
        using namespace DirectX;
        const auto q=[](const Eye& e){return XMVectorSet(e.orientation[0],e.orientation[1],e.orientation[2],e.orientation[3]);};
        const auto turn=XMQuaternionNormalize(XMQuaternionMultiply(XMQuaternionConjugate(q(seat)),q(placed)));
        const auto step=XMVector3Rotate(XMVectorSet(now.position[0]-seat.position[0],now.position[1]-seat.position[1],
                                                    now.position[2]-seat.position[2],0),turn);
        Eye out=now;
        XMFLOAT4 o;XMFLOAT3 p;
        XMStoreFloat4(&o,XMQuaternionNormalize(XMQuaternionMultiply(q(now),turn)));
        XMStoreFloat3(&p,step);
        const float turned[]{o.x,o.y,o.z,o.w},moved[]{p.x,p.y,p.z};
        std::copy_n(turned,4,out.orientation);
        for(int k=0;k<3;++k)out.position[k]=placed.position[k]+moved[k];
        return out;
    }
    // One eye of the shown pair from its present pose in the game world.
    bool draw(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,unsigned w,unsigned h,const WorldPair& pair,
              unsigned index,Eye eye,bool orbitMotion,const EyeWarp::Center* center=nullptr,
              EyeWarp::Surround surround={}) noexcept {
        if(slot_<0)return false;
        const auto& side=opened_[unsigned(slot_)].eye[index];
        auto drawn=pair.seat.placed[index];
        drawn.left=pair.seats[index].left;drawn.right=pair.seats[index].right;
        drawn.down=pair.seats[index].down;drawn.up=pair.seats[index].up;
        const EyeWarp::Picture picture{side.color.Get(),side.depth.Get(),side.nearest.Get(),pair.size.eye[index],drawn,
                                       pair.eye[index].clear?side.solid.Get():nullptr,orbitMotion,surround};
        drawn_=true;reachedBy_=-1;
        auto& depth=reached_[index && (reached_[0].w!=w || reached_[0].h!=h)];
        auto* reached=lab::nameCover?depth.fit(device_.Get(),w,h):nullptr;
        const bool shown=warp_.draw(ctx,rt,w,h,eye,picture,reached,center);
#ifdef GW2VR_TEST_TRUE_DEPTH_PROOF
        if(shown && center && warp_.usedCenter() && audit::centerProof.take)
            audit::centerProof.examine(index,device_.Get(),ctx,eye,picture,*center);
#endif
        if(shown && reached) {reachedBy_=int(index);shownFrom_=eye;shownDepth_=&depth;}
        return shown;
    }
    bool usedCenter() const noexcept {return warp_.usedCenter();}
    // Depth of the picture draw() has just made for this eye, reversed.
    // Null when it was not asked for.
    ID3D11ShaderResourceView* depth(unsigned index) const noexcept {
        return reachedBy_==int(index) && shownDepth_?shownDepth_->view.Get():nullptr;
    }
    // HUD, names and pointer, exactly as lab::Eyes::draw adds them. True:
    // the HUD was drawn. With late the pointer is left out, and point() has
    // to follow for this eye once everything in between is drawn.
    bool front(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,unsigned w,unsigned h,unsigned index,const WorldPair& pair,
               const Eye& eye,const Eye& desk,const HudDraw& hud,const HudDraw::Pair& overlay,const Sample* pointer,
               WorldStereo::Offset offset,float worldScale,uint64_t now,bool late=false) {
        const auto& source=pair.seat.source;
        const HudDraw::Scene scene{reachedBy_==int(index)?shownDepth_->view.Get():nullptr,shownFrom_,pair.seat.complete[index]};
        const bool displayed=hud.draw(ctx,rt,w,h,desk,eye,source,overlay,offset.scene,&scene);
        if(!late)point(ctx,rt,w,h,index,pair,eye,desk,overlay,pointer,offset.hand,worldScale,now,displayed,false);
        return displayed;
    }
    // late: drawn above the opening for the keyboard as well.
    void point(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,unsigned w,unsigned h,unsigned index,const WorldPair& pair,
               const Eye& eye,const Eye& desk,const HudDraw::Pair& overlay,const Sample* pointer,
               float eyeOffset,float worldScale,uint64_t now,bool displayed,bool late) {
        const auto& source=pair.seat.source;
        if(pair.seat.delayed)pointer=nullptr; // as in lab::Eyes::draw()
        HudPlacement contact;
        const auto* control=pointer?overlay.contact(pointer->info,displayed,contact):nullptr;
        const bool surface=control ? displayed || pointer->info.grid.route==PointerRoute::Panel :
            !pointer || pointer->info.grid.route!=PointerRoute::Panel;
        const bool pointed=surface && pair.seat.observer.valid && pair.seat.lit && pointer && pointer_ && pointer->info.mapped &&
            pointer->info.capturedMs<=now && now-pointer->info.capturedMs<=150 &&
            pointer_->pointer(ctx,rt,w,h,control?desk:eye,source,*pointer,eyeOffset,control,
                              control && overlay.scale>0?overlay.scale:worldScale,overlay.emitter,0,late);
        presentation_.observe(index,pointed && !control?&pointer->info:nullptr,now);
        auto counts=lab::pointerPresses.load();
        if(press_.eye(index,eye,source,pointed?&pointer->info:nullptr,now,counts,control))lab::pointerPresses.store(counts);
    }
    void begin() noexcept {presentation_.begin();}
    // After the last draw of a frame, before it is flushed.
    void mark(ID3D11DeviceContext* ctx) noexcept {
        if(!std::exchange(drawn_,false))return;
        uses_.mark(unsigned(slot_),[&](unsigned index){ctx->End(done_[index].Get());});
    }
    void submitted(bool projected) noexcept {presentedPick.store(presentation_.take(projected));}
};
} // namespace vr
