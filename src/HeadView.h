#pragma once
// The headset thread's side of WorldThread.h. Shows the newest finished world
// pair from the present head pose. Everything here runs on the headset thread
// and device, and nothing waits for the other thread or for the GPU.
#include "HudDraw.h"
#include "WorldThread.h"
#include <DirectXMath.h>
#include <array>
#include <future>
#include <vector>

namespace vr {
// Tells whether the thread is worth it and how much room the headset needs.
class HeadPace {
    double windowStart_{},easeStart_{},last_{};
    unsigned shown_{},pairs_{},missed_{},frames_{},calm_{},ease_{};
public:
    static constexpr double judgeMs=10000,easeMs=2000;
    // One displayed refresh. Times in milliseconds. False when the headset
    // hardly shows more pictures than the world delivers. While another
    // program loads the graphics card that proves nothing about the thread,
    // but the headset still gets its room.
    bool shown(double now,double displayAt,float periodMs,bool newPair,bool ownLoad=true) noexcept {
        if(!windowStart_ || now<last_ || now-last_>500) {
            windowStart_=easeStart_=now;shown_=pairs_=missed_=frames_=calm_=0;
        } else if(periodMs>0) {
            const double step=displayAt-lastDisplay_;
            if(step>1.5*periodMs)missed_+=unsigned(std::min(20.,step/periodMs-.5));
        }
        last_=now;lastDisplay_=displayAt;
        ++shown_;++frames_;pairs_+=newPair;
        if(now-easeStart_>=easeMs) {
            const float late=float(missed_)/float(missed_+frames_);
            totalMissed_+=missed_;
            if(late>.03f) {ease_=std::min(ease_+1,2u);calm_=0;}
            else if(late<.005f && ease_ && ++calm_>=5) {--ease_;calm_=0;}
            easeStart_=now;missed_=frames_=0;
        }
        if(!ownLoad) {windowStart_=now;shown_=pairs_=0;}
        if(now-windowStart_<judgeMs)return true;
        const bool good=pairs_<20 || shown_>=1.2*pairs_;
        windowStart_=now;shown_=pairs_=0;
        return good;
    }
    unsigned ease() const noexcept {return ease_;}
    unsigned missed() const noexcept {return totalMissed_+missed_;}
private:
    double lastDisplay_{};
    unsigned totalMissed_{};
};

class HeadView {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct Opened {
        uint64_t images{};
        struct Side {Ptr<ID3D11ShaderResourceView> color,depth,nearest,solid;} eye[2];
    };
    static constexpr unsigned marks=8;
    Ptr<ID3D11Device> device_;
    EyeWarp warp_;
    std::array<Opened,WorldThread::Pairs::count> opened_;
    std::array<Ptr<ID3D11Query>,marks> done_;
    uint64_t marked_{},finished_{}; // frames with a completion query
    bool unmarked_{};               // the last frame got no query
    struct Rest {int slot;uint64_t after;};
    std::vector<Rest> rests_;
    int slot_=-1;
    bool drawn_{};
    std::future<std::unique_ptr<LitStereo>> preparing_;
    std::unique_ptr<LitStereo> pointer_;
    PointerPresentation presentation_{};
    PointerPress press_{};
    // Depth of the picture as this eye sees it now. The names of an eye are
    // drawn right after its picture, so eyes of one size share an image.
    struct Reached {
        Ptr<ID3D11RenderTargetView> target;
        Ptr<ID3D11ShaderResourceView> view;
        unsigned w{},h{};
        ID3D11RenderTargetView* fit(ID3D11Device* device,unsigned width,unsigned height) noexcept {
            if(w==width && h==height)return target.Get(); // null after a failure, names then show as before
            *this={};w=width;h=height;
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w;d.Height=h;d.Format=DXGI_FORMAT_R16_FLOAT;
            d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
            Ptr<ID3D11Texture2D> image;
            if(FAILED(device->CreateTexture2D(&d,nullptr,&image)) ||
               FAILED(device->CreateShaderResourceView(image.Get(),nullptr,&view)) ||
               FAILED(device->CreateRenderTargetView(image.Get(),nullptr,&target)))target.Reset();
            return target.Get();
        }
    } reached_[2];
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
    // Give back every pair whose last use the GPU has finished.
    void poll(ID3D11DeviceContext* ctx,WorldThread& world) {
        while(finished_<marked_) {
            BOOL yes{};
            if(ctx->GetData(done_[(finished_+1)%marks].Get(),&yes,sizeof yes,D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK)break;
            ++finished_;
        }
        for(size_t i=0;i<rests_.size();)
            if(finished_>=rests_[i].after) {
                world.pairs.rested(unsigned(rests_[i].slot));
                rests_.erase(rests_.begin()+i);
            } else ++i;
        if(preparing_.valid() && preparing_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            try {pointer_=preparing_.get();} catch(...) {}
        }
    }
    // The newest finished pair, or the one shown before. Null if none.
#ifdef GW2VR_TEST_HEAD
    inline static std::atomic<unsigned> testSelections{};
#endif
    const WorldPair* newest(WorldThread& world,bool& fresh) {
#ifdef GW2VR_TEST_HEAD
        ++testSelections;
#endif
        int old=-1;
        const int next=world.pairs.take(old);
#ifdef GW2VR_TEST_HANDOFF
        WorldThread::testSkipped=unsigned(world.pairs.counts().skipped);
#endif
        if(old>=0)rests_.push_back({old,unmarked_?marked_+1:marked_});
        fresh=next!=slot_ || old>=0;
        slot_=next;
        if(slot_<0)return nullptr;
        auto& pair=world.pairs[unsigned(slot_)];
        if(!open(pair,opened_[unsigned(slot_)]))throw std::runtime_error("Could not open the world images");
        return &pair;
    }
    // The pose of each eye in the game world, for new poses in the room.
    static bool place(const WorldPair& pair,const Eye (&seats)[2],Eye (&out)[2],WalkObserver& observer,
                      const TrackedView& tracked={},float* displayedDesk=nullptr) noexcept {
        if(displayedDesk)*displayedDesk=pair.seat.desk;
        observer=pair.seat.observer;
        for(unsigned i=0;i<2;++i)out[i]=seats[i];
        if(observer.valid) {
            const auto& source=pair.seat.source;
            const bool orbit=observer.lateOrbit(source,pair.seat.orbit,pair.seats,seats);
            if(observer.apply(source,out[0]) && observer.apply(source,out[1])) {
                // A fresh head pose always wins. Spend only the remaining
                // positional allowance on the mouse turn. If either eye
                // fails, use the original pair and its original pointer.
                if(displayedDesk && !pair.held && !pair.seat.delayed && tracked.valid &&
                   pair.seat.turn.meets(tracked.turn) && (orbit || !pair.seat.orbit.valid)) {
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
                return orbit;
            }
        }
        for(unsigned i=0;i<2;++i)out[i]=follow(pair.seats[i],pair.seat.placed[i],seats[i]);
        return false;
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
              unsigned index,Eye eye,bool orbitMotion) noexcept {
        if(slot_<0)return false;
        const auto& side=opened_[unsigned(slot_)].eye[index];
        auto drawn=pair.seat.placed[index];
        drawn.left=pair.seats[index].left;drawn.right=pair.seats[index].right;
        drawn.down=pair.seats[index].down;drawn.up=pair.seats[index].up;
        const EyeWarp::Picture picture{side.color.Get(),side.depth.Get(),side.nearest.Get(),pair.size.eye[index],drawn,
                                       pair.eye[index].clear?side.solid.Get():nullptr,orbitMotion};
        drawn_=true;reachedBy_=-1;
        auto& depth=reached_[index && (reached_[0].w!=w || reached_[0].h!=h)];
        auto* reached=lab::nameCover?depth.fit(device_.Get(),w,h):nullptr;
        bool shown=warp_.draw(ctx,rt,w,h,eye,picture,reached);
        if(!shown) {
            // Too far to follow. At least keep the direction right.
            std::copy_n(drawn.position,3,eye.position);
            shown=warp_.draw(ctx,rt,w,h,eye,picture,reached);
        }
        if(shown && reached) {reachedBy_=int(index);shownFrom_=eye;shownDepth_=&depth;}
        return shown;
    }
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
        const auto* control=pointer?overlay.control(pointer->info):nullptr;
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
        unmarked_=marked_-finished_>=marks;
        if(!unmarked_)ctx->End(done_[++marked_%marks].Get());
    }
    void submitted(bool projected) noexcept {presentedPick.store(presentation_.take(projected));}
};
} // namespace vr
