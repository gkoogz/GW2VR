#pragma once
// Test rig only, a ceiling test and no product: how much does the graphics card
// gain if the pictures of the game that do not become a world for the eyes are
// not drawn? Every draw call of such a spare picture is still passed on, with 0
// indices where its part is spared. So the order, the state and every hook
// behind ours stay as they are.
//     flag spare-1 1   shadow maps
//     flag spare-2 1   and the first pass of the solid world
//     flag spare-3 1   and light, colour, water, effects. The game then measures
//                      how bright the world is, and carries that value into the
//                      next picture. So it is given the last full world for it.
//     flag spare-4 1   and the finishing passes (exposure, glow, colour, edges)
//     flag spare-hud 1 the headset's interface is taken from full pictures only
//     flag cap-45 1, flag cap-30 1   our own limit on the game's pictures
// All start off. The highest level that is on counts.
// A picture is FULL unless every condition holds, asked anew for each one.
#include "../src/LiveSwitch.h"
#include "PictureClock.h"
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

namespace vr {
namespace switches {
inline LiveSwitch spare1{"spare-1"},spare2{"spare-2"},spare3{"spare-3"},spare4{"spare-4"};
inline LiveSwitch spareHud{"spare-hud"},cap45{"cap-45"},cap30{"cap-30"};
inline const bool spareStartsOff=[]{
    for(auto* name:{"spare-1","spare-2","spare-3","spare-4","spare-hud","cap-45","cap-30"}) LiveSwitch::set(name,false);
    return true;
}();
}
inline double steadyMs() noexcept {
    static const double scale=[]{LARGE_INTEGER f;QueryPerformanceFrequency(&f);return 1000./double(f.QuadPart);}();
    LARGE_INTEGER t;QueryPerformanceCounter(&t);
    return double(t.QuadPart)*scale;
}

class SparePicture {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    PictureClock clock_;
    Ptr<ID3D11Device> device_;
public:
    PictureClock& clock() noexcept {return clock_;}
    enum class Part {Keep,Shadow,Solid,Light,Finish};
    enum class Why {Spare,Off,NoWorld,Paused,Learning,Menu,Focus,Capture,Due,Lost,Count};
    static constexpr const char* reasons[size_t(Why::Count)]{"spare","switched off","no current world","map or loading",
        "learning","menu","no focus","captured","capture due","world was lost"};
    struct Now {
        bool world{};    // VR runs and shows a current world while the player walks
        bool paused{};   // map, loading, a change of world, parked or failed capture
        bool learning{}; // calibration, learning scan, first captures, wished restart
        bool menu{};     // our own menu
        bool focus{};
        bool armed{};    // this very picture is captured
        bool waiting{};  // the last capture is still on its way, none can start
        uint64_t ms{},earliest{}; // when the next capture may start
    };
    static int level() noexcept {
        return switches::spare4.on()?4:switches::spare3.on()?3:switches::spare2.on()?2:switches::spare1.on()?1:0;
    }
    static Why judge(const Now& n,int level,double period) noexcept {
        if(level<=0) return Why::Off;
        if(!n.world) return Why::NoWorld;
        if(n.paused) return Why::Paused;
        if(n.learning) return Why::Learning;
        if(n.menu) return Why::Menu;
        if(!n.focus) return Why::Focus;
        if(n.armed) return Why::Capture;
        if(!n.waiting && double(n.ms)+period>=double(n.earliest)) return Why::Due;
        return Why::Spare;
    }
private:
    struct Dimensions {UINT w{},h{};DXGI_FORMAT format{};};
    static Dimensions dimensions(ID3D11View* view) noexcept {
        Dimensions out;
        if(!view) return out;
        Ptr<ID3D11Resource> r;view->GetResource(&r);
        Ptr<ID3D11Texture2D> t;
        if(!r || FAILED(r.As(&t))) return out;
        D3D11_TEXTURE2D_DESC d{};t->GetDesc(&d);
        return {d.Width,d.Height,d.Format};
    }
    int level_{};
    bool spare_{},count_{},open_{},depth_{},surface_{},done_{};
    UINT width_{},height_{};
    unsigned lostWait_{},full_{};
    double last_{},period_{30};
    struct Totals {
        std::array<unsigned,size_t(Why::Count)> why{};
        std::array<uint64_t,5> skipped{};
        unsigned pictures{},lost{},counted{},fewest{~0u},most{},moments[4]{},spareMoments[4]{};
        double held{};unsigned holds{};
    } sum_;
    unsigned shadows_{};
    Ptr<ID3D11Texture2D> lit_; // the last full world before its finishing passes
    bool litKnown_{};
    unsigned relit_{};
    void light(ID3D11DeviceContext* c) noexcept {
        if(level_!=3) {litKnown_=false;return;}
        Ptr<ID3D11RenderTargetView> rt;c->OMGetRenderTargets(1,&rt,nullptr);
        if(!rt) return;
        Ptr<ID3D11Resource> r;rt->GetResource(&r);
        Ptr<ID3D11Texture2D> t;
        if(FAILED(r.As(&t))) return;
        D3D11_TEXTURE2D_DESC d{},had{};t->GetDesc(&d);
        if(d.Width!=width_ || d.Height!=height_ || d.SampleDesc.Count!=1 || d.ArraySize!=1 || d.MipLevels!=1) return;
        if(lit_) lit_->GetDesc(&had);
        const bool fits=lit_ && had.Width==d.Width && had.Height==d.Height && had.Format==d.Format;
        if(spare_) {
            if(fits && litKnown_) {c->CopyResource(t.Get(),lit_.Get());++relit_;}
            return;
        }
        if(!fits) {
            Ptr<ID3D11Device> device;c->GetDevice(&device);
            d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.CPUAccessFlags=d.MiscFlags=0;
            lit_.Reset();litKnown_=false;
            if(FAILED(device->CreateTexture2D(&d,nullptr,&lit_))) return;
        }
        c->CopyResource(lit_.Get(),t.Get());litKnown_=true;
    }
    // Only what is recognised for certain is spared. Our own menu and other
    // overlays draw before the first shadow map and after the finished world.
    Part part(ID3D11DeviceContext* c,UINT n,UINT copies) noexcept {
        Ptr<ID3D11RenderTargetView> rt;Ptr<ID3D11DepthStencilView> z;
        c->OMGetRenderTargets(1,&rt,&z);
        const auto scene=[&](const Dimensions& d) {return d.w==width_ && d.h==height_;};
        const auto tests=[&] {
            Ptr<ID3D11DepthStencilState> s;UINT ref{};c->OMGetDepthStencilState(&s,&ref);
            if(!s) return true;
            D3D11_DEPTH_STENCIL_DESC d{};s->GetDesc(&d);
            return d.DepthEnable!=FALSE;
        };
        if(!rt) {
            if(!z) return Part::Keep;
            const auto d=dimensions(z.Get());
            if(scene(d)) return !surface_ && tests() ? Part::Solid:Part::Keep;
            // Shadow maps: one square, or several beside each other.
            return d.h>=512 && d.w%d.h==0 && !surface_ ? Part::Shadow:Part::Keep;
        }
        const auto d=dimensions(rt.Get());
        if(surface_) {
            if(z && !scene(dimensions(z.Get()))) return Part::Keep;
            if(copies || (n!=3 && n!=4 && n!=6)) return Part::Keep;
            Ptr<ID3D11BlendState> b;FLOAT factor[4];UINT mask{};c->OMGetBlendState(&b,factor,&mask);
            if(b) {
                D3D11_BLEND_DESC s{};b->GetDesc(&s);
                if(s.RenderTarget[0].BlendEnable) return Part::Keep; // the interface blends, these passes do not
            }
            return Part::Finish;
        }
        if(!scene(d)) return Part::Keep;
        if(depth_) return Part::Light;
        return z && scene(dimensions(z.Get())) && tests() ? Part::Solid:Part::Keep;
    }
public:
    // After the interface of the last picture, before the first draw of the next.
    // Returns whether the next one is spare.
    bool begin(ID3D11DeviceContext* c,const Now& now,UINT width,UINT height) noexcept {
        const double t=steadyMs();
        if(last_>0 && t-last_<200) period_+=.1*(std::clamp(t-last_,5.,60.)-period_);
        last_=t;
        if(c) {
            // Queries and the kept world belong to one device. A game that
            // made itself a new one gets new ones.
            Ptr<ID3D11Device> device;c->GetDevice(&device);
            if(device_!=device) {
                const auto read=clock_.read;
                clock_={};clock_.read=read;
                lit_.Reset();litKnown_=false;device_=device;
            }
            clock_.close(c);clock_.collect(c);
        }
        // The end of the world was never reported in a spare picture although no
        // map or loading screen explains it: something we depend on needs the
        // spared draws. Full pictures for a while, and it is counted.
        if(spare_ && open_ && !done_ && now.world && !now.paused) {++sum_.lost;lostWait_=120;}
        const int level=c && width && height ? SparePicture::level():0;
        auto why=judge(now,level,period_);
        if(why==Why::Spare && lostWait_) {--lostWait_;why=Why::Lost;}
        ++sum_.pictures;++sum_.why[size_t(why)];
        if(count_ && open_ && done_) {++sum_.counted;sum_.fewest=std::min(sum_.fewest,shadows_);sum_.most=std::max(sum_.most,shadows_);}
        level_=level;spare_=why==Why::Spare;
        open_=depth_=surface_=done_=false;shadows_=0;
        width_=width;height_=height;
        // Does the game draw all of its shadow maps in every picture? Count
        // them in every eighth full one.
        count_=!spare_ && level>0 && ++full_%8==0;
        // Off or paused, a picture that becomes a world is still one, or "full"
        // would be the mean of both with sparing off and of one kind with it on.
        if(c) clock_.open(c,spare_?1+level:now.armed?0:1);
        return spare_;
    }
    bool picture() const noexcept {return spare_;}
    // Nothing is spared from here to the next begin().
    void full() noexcept {spare_=false;}
    // For every draw of the game's picture, on its own thread. True: pass it on empty.
    bool skips(ID3D11DeviceContext* c,UINT n,UINT copies,bool linearDepth) noexcept {
        if(done_ || (!spare_ && !clock_.running() && !count_)) return false;
        if(linearDepth) {open_=depth_=true;clock_.stamp(c,PictureClock::Depth);return false;}
        if(!spare_ && !count_) {
            if(clock_.running() && !clock_.has(PictureClock::Start)) { // only the first shadow map is of interest
                Ptr<ID3D11RenderTargetView> rt;Ptr<ID3D11DepthStencilView> z;
                c->OMGetRenderTargets(1,&rt,&z);
                if(!rt && z) {open_=true;clock_.stamp(c,PictureClock::Start);}
            }
            return false;
        }
        const auto p=part(c,n,copies);
        if(p==Part::Keep) return false;
        if(p==Part::Shadow) {open_=true;clock_.stamp(c,PictureClock::Start);++shadows_;}
        else open_=true;
        if(!spare_ || int(p)>level_) return false;
        ++sum_.skipped[size_t(p)];
        return true;
    }
    // Good Render's moments: 0 opaque, 1 decals, 2 surface end, 3 world finished.
    void moment(ID3D11DeviceContext* c,unsigned id) noexcept {
        if(id>3) return;
        ++(spare_?sum_.spareMoments:sum_.moments)[id];
        if(id==2) {surface_=true;if(c) {clock_.stamp(c,PictureClock::Surface);light(c);}}
        if(id==3) {done_=true;if(c) clock_.stamp(c,PictureClock::World);}
    }
    void held(double ms) noexcept {if(ms>0) {sum_.held+=ms;++sum_.holds;}}
    std::string report(const std::string& queries={}) {
        char line[900];
        std::string out;
        int n=std::snprintf(line,sizeof line,"Spare pictures. Level %d, %u pictures:",level(),sum_.pictures);
        for(size_t i=0;i<sum_.why.size();++i) if(sum_.why[i]) n+=std::snprintf(line+n,sizeof line-size_t(n)," %s %u,",reasons[i],sum_.why[i]);
        n+=std::snprintf(line+n,sizeof line-size_t(n)," worlds lost %u. Draws spared: shadow %llu, solid %llu, light %llu, finish %llu. "
            "Worlds put back %u. Moments in full / spare pictures %u %u %u %u / %u %u %u %u. Shadow draws in a full picture %u to %u over %u. Held back %u times, mean %.1f ms.",
            sum_.lost,sum_.skipped[1],sum_.skipped[2],sum_.skipped[3],sum_.skipped[4],relit_,
            sum_.moments[0],sum_.moments[1],sum_.moments[2],sum_.moments[3],
            sum_.spareMoments[0],sum_.spareMoments[1],sum_.spareMoments[2],sum_.spareMoments[3],
            sum_.counted?sum_.fewest:0,sum_.most,sum_.counted,sum_.holds,sum_.holds?sum_.held/sum_.holds:0.);
        out=line;
        out+=clock_.report();
        if(!queries.empty()) out+=" "+queries;
        sum_={};relit_=0;
        return out;
    }
};

// Holds the game's finished picture back until its turn. Never for longer than
// one turn, and a late picture starts a new row instead of catching up.
class GameCap {
    double next_{};
    HANDLE timer_{};
public:
    ~GameCap() {if(timer_) CloseHandle(timer_);}
    static double period() noexcept {return switches::cap30.on()?1000./30:switches::cap45.on()?1000./45:0;}
    // How long to wait at this moment, and the turn after it.
    static double wait(double now,double period,double& next) noexcept {
        // One and a half: a timer that woke a little early is still in its row.
        if(!(period>0) || !(next>0) || now>=next || next-now>1.5*period) {next=period>0?now+period:0;return 0;}
        const double ms=std::min(next-now,period);
        next+=period;
        return ms;
    }
    double hold(double period) noexcept {
        const double from=steadyMs(),ms=wait(from,period,next_);
        if(!(ms>0)) return 0;
        if(!timer_) timer_=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
        LARGE_INTEGER due;due.QuadPart=-LONGLONG(ms*10000);
        if(timer_ && SetWaitableTimer(timer_,&due,0,nullptr,nullptr,FALSE)) WaitForSingleObject(timer_,DWORD(ms)+2);
        else Sleep(DWORD(ms));
        return steadyMs()-from;
    }
};
} // namespace vr
