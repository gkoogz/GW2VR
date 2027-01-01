#include "WindowCapture.h"
#include "Board.h"
#include "SystemCapture.h"
#include "../PairExchange.h"
#include "../host/SystemD3D.h"
#include <d3d11_4.h>
#include <dwmapi.h>
#include <dxgi1_2.h>
#include <roapi.h>
#include <windows.graphics.capture.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winstring.h>
#include <wrl/client.h>
#include <array>
#include <cmath>
#include <deque>
#include <mutex>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 2
#endif

namespace vr::pane {
namespace feed {
using Microsoft::WRL::ComPtr;

// ---------------------------------------------------------------- pictures

namespace {
struct Tables{
    std::array<float,256> linear{};
    std::array<uint8_t,4097> coded{};
    Tables() {
        for(int i=0;i<256;++i) {
            const float c=i/255.f;
            linear[size_t(i)]=c<=.04045f?c/12.92f:std::pow((c+.055f)/1.055f,2.4f);
        }
        for(int i=0;i<=4096;++i) {
            const float c=i/4096.f,s=c<=.0031308f?12.92f*c:1.055f*std::pow(c,1/2.4f)-.055f;
            coded[size_t(i)]=uint8_t(std::lround(255*s));
        }
    }
};
const Tables& tables() {static const Tables t;return t;}
uint32_t pack(const float (&c)[4]) {       // b, g, r in linear light, alpha
    const auto& t=tables();
    const auto code=[&](float v) {return uint32_t(t.coded[size_t(std::clamp(v,0.f,1.f)*4096+.5f)]);};
    return code(c[0])|code(c[1])<<8|code(c[2])<<16|uint32_t(std::clamp(c[3],0.f,1.f)*255+.5f)<<24;
}
}

Bitmap finish(unsigned width,unsigned height,const uint32_t* from) {
    Bitmap b{width,height,{}};
    if(!width || !height || !from)return {};
    const auto& t=tables();
    std::vector<uint32_t>& out=b.pixels;
    out.reserve(size_t(width)*height*4/3+16);
    for(size_t i=0,n=size_t(width)*height;i<n;++i) {
        const uint32_t p=from[i],a=p>>24;
        if(!a) {out.push_back(0);continue;}
        float c[4];
        c[3]=a/255.f;
        for(unsigned k=0;k<3;++k)c[k]=t.linear[std::min(255u,((p>>8*k&255)*255+a/2)/a)]*c[3];
        out.push_back(pack(c));
    }
    size_t base=0;
    for(unsigned w=width,h=height;w>1 || h>1;) {
        const unsigned nw=std::max(1u,w/2),nh=std::max(1u,h/2);
        for(unsigned y=0;y<nh;++y)for(unsigned x=0;x<nw;++x) {
            float sum[4]{};
            for(unsigned j=0;j<4;++j) {
                const uint32_t p=out[base+size_t(std::min(h-1,2*y+j/2))*w+std::min(w-1,2*x+j%2)];
                for(unsigned k=0;k<3;++k)sum[k]+=.25f*t.linear[p>>8*k&255];
                sum[3]+=.25f*float(p>>24)/255.f;
            }
            out.push_back(pack(sum));
        }
        base+=size_t(w)*h;
        w=nw;h=nh;
    }
    return b;
}
bool upload(ID3D11Device* device,const Bitmap& b,ID3D11ShaderResourceView** view) noexcept {
    if(!device || !view || b.pixels.empty())return false;
    D3D11_SUBRESOURCE_DATA data[16]{};
    UINT levels=0;
    size_t at=0;
    for(unsigned w=b.width,h=b.height;levels<16;w=std::max(1u,w/2),h=std::max(1u,h/2)) {
        if(at+size_t(w)*h>b.pixels.size())return false;
        data[levels++]={b.pixels.data()+at,w*4,0};
        at+=size_t(w)*h;
        if(w==1 && h==1)break;
    }
    D3D11_TEXTURE2D_DESC d{};
    d.Width=b.width;d.Height=b.height;d.MipLevels=levels;d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;d.Usage=D3D11_USAGE_IMMUTABLE;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> texture;
    return SUCCEEDED(device->CreateTexture2D(&d,data,&texture)) &&
           SUCCEEDED(device->CreateShaderResourceView(texture.Get(),nullptr,view));
}

// ------------------------------------------------------------------- order

int Budget::next(const Offer* offers,unsigned count) noexcept {
    int best=-1;
    for(unsigned i=0;i<count;++i) {
        const auto& o=offers[i];
        if(!o.pixels)continue;
        if(best<0 || o.rank<offers[best].rank || (o.rank==offers[best].rank && o.served<offers[best].served))best=int(i);
    }
    // One picture may be larger than all that can be saved. Then it takes
    // everything, and the next refreshes pay for the rest.
    if(best<0 || saved_<std::min(double(offers[best].pixels),most))return -1;
    saved_-=offers[best].pixels;
    return best;
}

// ----------------------------------------------------------------- errands

namespace {
HANDLE wake() noexcept {                   // one for all, it only means "look again"
    static const HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    return event;
}
struct Errands{
    std::mutex lock;
    std::deque<std::function<void()>> all;
};
Errands& errands() {static Errands e;return e;}
bool runErrand() {                         // true: more are waiting
    std::function<void()> job;
    bool more=false;
    {
        auto& e=errands();
        std::lock_guard guard(e.lock);
        if(e.all.empty())return false;
        job=std::move(e.all.front());
        e.all.pop_front();
        more=!e.all.empty();
    }
    try {job();} catch(...) {}
    return more;
}
}
void errand(std::function<void()> job) {
    auto& e=errands();
    {
        std::lock_guard guard(e.lock);
        e.all.push_back(std::move(job));
    }
    SetEvent(wake());
}

// ------------------------------------------------------------- shared state

struct Slot{
    ComPtr<ID3D11Texture2D> image;
    HANDLE shared{};
    unsigned width{},height{};             // of the image
    uint64_t made{};                       // new with every image
    unsigned fullWidth{},fullHeight{};     // what the program shows
    int64_t time{};
    Id id{};
    bool thumb{};
};
struct Stream{                             // one window on its way to the headset
    HWND window{};
    DWORD pid{},tid{};
    PairExchange<Slot,2> pairs;
    std::atomic<Id> id{};
    std::atomic<Refusal> why{};
    std::atomic<bool> live{},browser{};
    bool is(HWND w,DWORD p,DWORD t) const noexcept {return window==w && pid==p && tid==t;}
};
struct Face{HWND window{};DWORD pid{},tid{};std::shared_ptr<const Bitmap> icon;};
using Streams=std::vector<std::shared_ptr<Stream>>;
using Faces=std::vector<Face>;
class Worker;
struct Core{
    struct Set{Wish all[WindowCapture::most]{};unsigned count{};};
    Latest<Set> wishes;
    std::atomic<uint64_t> asked{};
    std::atomic<bool> stop{},dead{},wantList{};
    std::atomic<uint32_t> changed{};       // streams, list or icons
    std::mutex lock;                       // held for a pointer only, never across a call
    List list;
    std::shared_ptr<const Streams> streams;
    std::shared_ptr<const Faces> faces;
    std::mutex recentLock;                 // the headset thread only tries it
    Recent recent;
    const HANDLE ended=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    std::shared_ptr<Desktop> desk;         // tests without a thread
    std::unique_ptr<Worker> worker;
    Core();
    ~Core();
    template<class T,class U> void publish(T Core::*where,U value) {
        T next=std::move(value);
        {
            std::lock_guard guard(lock);
            std::swap(this->*where,next);
        }
        ++changed;
    }
};

// ------------------------------------------------------------------ worker

class Worker{
    struct Work{
        std::shared_ptr<Stream> stream;
        Wish want{};
        State state{};
        std::unique_ptr<Session> session;
        Pace pace;
        ComPtr<ID3D11Query> done[2];
        bool flying[2]{};
        bool any{},missed{},parked{},half{}; // any: a picture was sent for this wish
        unsigned tries{};
        double retry{},opened{},slow{-1},changed{};
        unsigned poolWidth{},poolHeight{},wideNow{},highNow{}; // the queue's images, the content
        unsigned sentWidth{},sentHeight{};
    };
    static constexpr double busy=.8;       // ms, while the graphics card works on something
    Core& core_;
    Desktop& desk_;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<ID3D11Texture2D> scratch_;      // to make pictures smaller
    unsigned scratchWidth_{},scratchHeight_{};
    std::vector<Work> works_;              // windows, then small pictures, each in the order of the wishes
    std::vector<Face> faces_;
    std::deque<Face> faceless_;
    uint64_t seen_{};
    double looked_=-1e9;
    unsigned failures_{};
    bool begun_{};

    static uint64_t bytes(uint64_t width,uint64_t height,bool half,bool open) noexcept {
        const uint64_t full=width*height*4,sent=half?full/4:full;
        // The headset's copy and the two slots stay while the window is parked.
        // Only the queue of Windows goes with the capture.
        return sent*4/3+2*sent+(open?2*full:0);
    }
    uint64_t used(const Work* except=nullptr) const noexcept {
        uint64_t sum=0;
        for(const auto& w:works_)if(!w.want.thumb && &w!=except && (w.session || w.sentWidth))
            sum+=bytes(w.state.width,w.state.height,w.half,bool(w.session));
        return sum;
    }
    void close(Work& w) noexcept {
        w.session.reset();
        w.stream->browser=false;
        w.stream->live=false;
    }
    void takeWishes() {
        const auto asked=core_.asked.load();
        Core::Set set;
        if(asked==seen_ || !core_.wishes.load(set))return;
        seen_=asked;
        std::vector<Work> next;
        std::vector<size_t> grown;         // tiles that became windows and kept their capture
        bool same=true;
        for(const bool thumb:{false,true})for(unsigned i=0;i<set.count;++i) {
            const auto& wish=set.all[i];
            if(!wish.window || wish.thumb!=thumb)continue;
            const auto mine=[&](const Work& w) {return w.stream && w.stream->is(wish.window,wish.pid,wish.tid);};
            if(std::any_of(next.begin(),next.end(),mine))continue; // the window itself serves its tile too
            const auto old=std::find_if(works_.begin(),works_.end(),mine);
            Work w;
            if(old!=works_.end())w=std::move(*old);
            else {
                same=false;
                w.stream=std::make_shared<Stream>();
                w.stream->window=wish.window;w.stream->pid=wish.pid;w.stream->tid=wish.tid;
                w.state=desk_.state(wish.window,wish.pid,wish.tid);
            }
            if(old==works_.end() || w.want.thumb!=wish.thumb || (!thumb && w.want.id!=wish.id)) {
                if(!thumb && w.want.thumb && w.session)grown.push_back(next.size());
                w.any=w.missed=w.parked=w.half=false;
                w.tries=0;w.retry=0;w.slow=-1;w.sentWidth=w.sentHeight=0;
                w.opened=desk_.now();
                w.pace.restart();
                w.stream->why=Refusal::None;
                w.stream->live=false;
                w.stream->browser=false;
                w.stream->id=thumb?0:wish.id;
            }
            w.want=wish;
            next.push_back(std::move(w));
        }
        for(auto& w:works_)if(w.stream) {same=false;close(w);} // nobody wants it any more
        works_=std::move(next);
        // A capture that goes on never passes open(), so it asks for its room
        // here. Without room it closes and tries again like any other window.
        for(const auto i:grown)if(auto& w=works_[i];!room(w)) {
            close(w);
            w.stream->why=Refusal::Memory;
            w.retry=desk_.now()+1000;
        }
        if(!same) {
            auto streams=std::make_shared<Streams>();
            for(const auto& w:works_)streams->push_back(w.stream);
            core_.publish(&Core::streams,std::move(streams));
        }
    }
    void arrivals(double& next) {
        for(auto& w:works_)for(unsigned i=0;i<2;++i)if(w.flying[i]) {
            BOOL yes{};
            const auto hr=ctx_->GetData(w.done[i].Get(),&yes,sizeof yes,D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if(hr==S_FALSE) {next=busy;continue;}
            w.flying[i]=false;
            if(FAILED(hr))w.stream->pairs.drop(i);else w.stream->pairs.ready(i);
        }
    }
    void buildList() {
        const auto windows=desk_.windows();
        std::vector<Entry> entries;
        for(const HWND window:windows) {
            Entry e;
            if(desk_.entry(window,e))entries.push_back(std::move(e));
        }
        {
            std::lock_guard guard(core_.recentLock);
            core_.recent.seed(windows);
            core_.recent.sort(entries);
        }
        Faces kept;
        faceless_.clear();
        for(const auto& e:entries) {
            const auto had=std::find_if(faces_.begin(),faces_.end(),[&](const Face& f) {
                return f.window==e.window && f.pid==e.pid && f.tid==e.tid;
            });
            if(had!=faces_.end())kept.push_back(*had);
            else faceless_.push_back({e.window,e.pid,e.tid,{}});
        }
        faces_=std::move(kept);
        core_.publish(&Core::list,std::make_shared<const std::vector<Entry>>(std::move(entries)));
        core_.publish(&Core::faces,std::make_shared<const Faces>(faces_));
    }
    void face(double& next) {
        if(faceless_.empty())return;
        auto f=std::move(faceless_.front());
        faceless_.pop_front();
        auto icon=desk_.icon(f.window);
        if(!icon.pixels.empty())f.icon=std::make_shared<const Bitmap>(std::move(icon));
        faces_.push_back(std::move(f));    // also without one, so that nobody asks again
        core_.publish(&Core::faces,std::make_shared<const Faces>(faces_));
        next=0;
    }
    void look(double now,double& next) {
        if(works_.empty())return;
        if(now-looked_>=100) {
            looked_=now;
            for(auto& w:works_) {
                const bool alive=w.state.alive,iconic=w.state.iconic;
                const unsigned width=w.state.width,height=w.state.height;
                w.state=desk_.state(w.want.window,w.want.pid,w.want.tid);
                // A minimized window reports the size of its stub on the desktop.
                // Its queue and its pictures keep theirs, and so does the sum.
                if(w.state.iconic && width && height) {w.state.width=width;w.state.height=height;}
                // The list tells the others about both.
                if(alive!=w.state.alive || iconic!=w.state.iconic)core_.wantList=true;
                auto& why=w.stream->why;
                if(!w.state.alive || w.state.guarded) {
                    if(w.session)close(w);
                    why=w.state.alive?Refusal::NoPicture:Refusal::Gone;
                } else {
                    if(why==Refusal::NoPicture || why==Refusal::Gone)why=Refusal::None;
                    if(!w.any && w.session && !w.want.thumb && !w.state.iconic && now-w.opened>3000)why=Refusal::Failed;
                    w.stream->live=w.session && w.any && !w.state.iconic;
                    // A fully covered browser can stop before its first frame.
                    // Only an open capture of a pinned window qualifies.
                    w.stream->browser=w.session && w.state.browser && !w.state.iconic &&
                        !w.want.thumb && w.want.id && w.want.id<menuIds;
                }
            }
        }
        next=std::min(next,std::max(1.,looked_+100-now));
    }
    bool wanted(const Work& w,double now) const noexcept {
        if(w.session || !w.state.alive || w.state.iconic || w.state.guarded || w.tries>=3 || now<w.retry)return false;
        if(w.want.thumb)return w.want.perSecond || (!w.any && !w.missed);
        return !w.parked || w.want.perSecond>2;
    }
    // Room for one more: windows out of view first, then half the size.
    bool room(Work& w) noexcept {
        const auto most=desk_.memory();
        const auto fits=[&](bool half) {return used(&w)+bytes(w.state.width,w.state.height,half,true)<=most;};
        for(auto& other:works_) {
            if(fits(false))break;
            if(&other!=&w && !other.want.thumb && other.session && other.want.perSecond<=2) {
                close(other);
                other.parked=true;
            }
        }
        w.half=!fits(false);
        return !w.half || fits(true);
    }
    bool open(double now,double& next) {   // one at a time, each blocks for 30 ms
        unsigned once=0;
        for(const auto& w:works_)once+=w.session && w.want.thumb && !w.want.perSecond;
        Work* best=nullptr;
        for(auto& w:works_) {
            if(!wanted(w,now) || (w.want.thumb && !w.want.perSecond && once>=2))continue;
            if(!best || (w.want.thumb==best->want.thumb && w.want.rank<best->want.rank))best=&w;
        }
        if(!best)return false;
        auto& w=*best;
        next=0;
        if(!w.want.thumb && !room(w)) {
            w.stream->why=Refusal::Memory;
            w.retry=now+1000;
            return false;
        }
        bool refused=false;
        w.session=w.want.id>=menuIds?desk_.piece(w.want.window,refused):desk_.open(w.want.window,refused);
        if(!w.session) {
            ++w.tries;
            w.retry=now+1000;
            if(w.want.thumb)w.missed=true;
            w.stream->why=Refusal::Failed;
            if(!refused && ++failures_>=3) {captureTrouble.step="three windows in a row";core_.dead=true;}
            return true;
        }
        failures_=0;w.tries=0;
        w.stream->why=Refusal::None;
        w.parked=false;w.slow=-1;
        w.poolWidth=w.wideNow=w.poolHeight=w.highNow=0;
        w.opened=desk_.now();
        w.pace.restart();
        return true;
    }
    static unsigned level(const Work& w,unsigned width,unsigned height) noexcept {
        unsigned n=w.half && !w.want.thumb;
        if(w.want.thumb)while((width>>n)>640 || (height>>n)>400)++n;
        else while(uint64_t(width>>n)*(height>>n)>3840ull*2160)++n;
        return n;
    }
    bool image(Slot& s,unsigned width,unsigned height) noexcept {
        if(s.image && s.width==width && s.height==height)return true;
        static std::atomic<uint64_t> made{};
        s.image.Reset();
        D3D11_TEXTURE2D_DESC d{};
        d.Width=width;d.Height=height;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        d.MiscFlags=D3D11_RESOURCE_MISC_SHARED;
        ComPtr<IDXGIResource> resource;
        if(FAILED(device_->CreateTexture2D(&d,nullptr,&s.image)) || FAILED(s.image.As(&resource)) ||
           FAILED(resource->GetSharedHandle(&s.shared))) {s.image.Reset();return false;}
        s.width=width;s.height=height;s.made=++made;
        return true;
    }
    // Averages in linear light. The sheet is a multiple of 64 wide and high,
    // so that no smaller copy mixes in anything from beyond the picture.
    bool shrink(ID3D11Texture2D* from,const D3D11_BOX& box,unsigned level) noexcept {
        if(!scratch_ || scratchWidth_<box.right || scratchHeight_<box.bottom) {
            scratch_.Reset();
            scratchWidth_=std::max(scratchWidth_,(box.right+63)&~63u);
            scratchHeight_=std::max(scratchHeight_,(box.bottom+63)&~63u);
            D3D11_TEXTURE2D_DESC d{};
            d.Width=scratchWidth_;d.Height=scratchHeight_;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
            d.ArraySize=d.SampleDesc.Count=1;d.MipLevels=7;
            d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
            d.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
            if(FAILED(device_->CreateTexture2D(&d,nullptr,&scratch_)))return false;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC v{};
        v.Format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;v.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
        v.Texture2D.MipLevels=level+1;
        ComPtr<ID3D11ShaderResourceView> view;
        if(FAILED(device_->CreateShaderResourceView(scratch_.Get(),&v,&view)))return false;
        ctx_->CopySubresourceRegion(scratch_.Get(),0,0,0,0,from,0,&box);
        ctx_->GenerateMips(view.Get());
        return true;
    }
    bool send(Work& w,const Frame& f,unsigned index) noexcept {
        D3D11_TEXTURE2D_DESC d{};
        f.image->GetDesc(&d);
        // Growing windows are cut off until the queue has grown too.
        if(f.x>=d.Width || f.y>=d.Height)return false;
        const unsigned width=std::min(f.width,d.Width-f.x),height=std::min(f.height,d.Height-f.y);
        if(width<32 || height<32)return false;
        const unsigned n=std::min(6u,level(w,width,height));
        auto& s=w.stream->pairs[index];
        if(!w.done[index]) {
            const D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
            if(FAILED(device_->CreateQuery(&q,&w.done[index])))return false;
        }
        if(!image(s,width>>n,height>>n))return false;
        D3D11_BOX box{f.x,f.y,0,f.x+width,f.y+height,1};
        if(!n)ctx_->CopySubresourceRegion(s.image.Get(),0,0,0,0,f.image,0,&box);
        else {
            if(!shrink(f.image,box,n))return false;
            box={0,0,0,width>>n,height>>n,1};
            ctx_->CopySubresourceRegion(s.image.Get(),0,0,0,0,scratch_.Get(),n,&box);
        }
        ctx_->End(w.done[index].Get());
        ctx_->Flush();
        s.fullWidth=width;s.fullHeight=height;s.time=f.time;
        s.id=w.want.id;s.thumb=w.want.thumb;
        return true;
    }
    void frame(Work& w,double now,double& next) {
        const bool once=w.want.thumb && !w.want.perSecond;
        if(once && !w.any && now-w.opened>400)w.missed=true;
        if(once && (w.any || w.missed)) {close(w);next=0;return;}
        if(!w.want.thumb) {
            if(w.want.perSecond>2)w.slow=-1;
            else if(w.slow<0)w.slow=now;
            else if(w.any && now-w.slow>=10000) {close(w);w.parked=true;return;} // the last picture stays
        }
        if(w.wideNow && (w.wideNow!=w.poolWidth || w.highNow!=w.poolHeight)) {
            if(now-w.changed>=150) {
                w.session->resize(w.wideNow,w.highNow);
                w.poolWidth=w.wideNow;w.poolHeight=w.highNow;
            } else next=std::min(next,w.changed+150-now);
        }
        const unsigned rate=once?60:w.want.perSecond;
        if(!rate)return;
        if(!w.pace.due(now,rate)) {next=std::min(next,std::max(1.,w.pace.at(rate)-now));return;}
        next=std::min(next,rate>=10?2.:5.);
        // Without a free place the frame stays in the queue of Windows. That
        // keeps the oldest ones, and brings the last change as soon as there
        // is room again. So nothing gets lost, and nothing is copied twice.
        const int index=w.stream->pairs.begin();
        if(index<0)return;
        Frame f;
        if(!w.session->newest(f) || !f.image) {w.stream->pairs.drop(unsigned(index));return;}
        if(!w.poolWidth) {                 // the first one tells the size of the queue
            D3D11_TEXTURE2D_DESC d{};
            f.image->GetDesc(&d);
            w.poolWidth=d.Width;w.poolHeight=d.Height;
            // The images may be larger than the content by the invisible
            // borders of the window. That is no reason to start again.
            if(f.width<=d.Width && f.height<=d.Height) {w.poolWidth=f.width;w.poolHeight=f.height;}
        }
        // On its way to the taskbar a window is tiny. The queue keeps its size.
        if(f.width>=32 && f.height>=32 && (f.width!=w.wideNow || f.height!=w.highNow)) {w.wideNow=f.width;w.highNow=f.height;w.changed=now;}
        const bool sent=send(w,f,unsigned(index));
        w.session->release();
        if(!sent) {w.stream->pairs.drop(unsigned(index));w.pace.wait(now+30);return;}
        w.stream->pairs.sent(unsigned(index));
        w.flying[index]=true;
        next=busy;
        w.pace.sent(now,now-double(f.time)/10000,rate);
        const auto& s=w.stream->pairs[unsigned(index)];
        // Every new size costs the headset new images. Ten a second do while
        // somebody drags the edge.
        if(w.sentWidth && (s.fullWidth!=w.sentWidth || s.fullHeight!=w.sentHeight))w.pace.wait(now+100);
        w.sentWidth=s.fullWidth;w.sentHeight=s.fullHeight;
        w.any=true;
        w.stream->why=Refusal::None;
        w.stream->live=!w.state.iconic;
    }
public:
    Worker(Core& core,Desktop& desk):core_(core),desk_(desk) {}
    ~Worker() {
        for(auto& w:works_)close(w);
        works_.clear();
        if(ctx_) {ctx_->ClearState();ctx_->Flush();}
        if(begun_)desk_.end();
        try {core_.publish(&Core::streams,std::shared_ptr<const Streams>{});} catch(...) {}
    }
    bool begin(LUID adapter) {
        const auto stopped=[](const char* step,HRESULT code) {captureTrouble.step=step;captureTrouble.code=code;return false;};
        HRESULT hr=S_OK;
        using Make=HRESULT(WINAPI*)(REFIID,void**);
        const auto module=gw2vr::systemModule(L"dxgi.dll");
        const auto make=reinterpret_cast<Make>(module?reinterpret_cast<void*>(GetProcAddress(module,"CreateDXGIFactory1")):nullptr);
        ComPtr<IDXGIFactory1> factory;
        if(!make || FAILED(hr=make(IID_PPV_ARGS(&factory))))return stopped("graphics factory",hr);
        ComPtr<IDXGIAdapter1> card;
        for(UINT i=0;;++i) {
            DXGI_ADAPTER_DESC1 d{};
            if((hr=factory->EnumAdapters1(i,card.ReleaseAndGetAddressOf()))!=S_OK)return stopped("the headset's graphics card",hr);
            if(SUCCEEDED(card->GetDesc1(&d)) && d.AdapterLuid.LowPart==adapter.LowPart && d.AdapterLuid.HighPart==adapter.HighPart)break;
        }
        D3D_FEATURE_LEVEL got{};
        const D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0};
        if(FAILED(hr=gw2vr::createSystemDevice(card.Get(),D3D_DRIVER_TYPE_UNKNOWN,D3D11_CREATE_DEVICE_BGRA_SUPPORT,levels,2,
                                            &device_,&got,&ctx_)))return stopped("its own graphics device",hr);
        ComPtr<IDXGIDevice> scheduler;
        if(SUCCEEDED(device_.As(&scheduler)))scheduler->SetGPUThreadPriority(1); // the world has 2, the headset more
        ComPtr<ID3D11Multithread> guard;   // Windows fills the queue from its own threads
        if(SUCCEEDED(ctx_.As(&guard)))guard->SetMultithreadProtected(TRUE);
        begun_=true;
        return desk_.begin(device_.Get());
    }
    bool lost() const noexcept {return !device_ || FAILED(device_->GetDeviceRemovedReason());}
    double step() {
        double next=250;
        const double now=desk_.now();
        arrivals(next);
        takeWishes();
        look(now,next);
        for(auto& w:works_)if(w.session)frame(w,now,next);
        if(core_.wantList.exchange(false))buildList();
        else if(runErrand())next=0;
        face(next);
        open(now,next);
        return next;
    }
};

Core::Core()=default;
Core::~Core() {
    worker.reset();
    if(ended)CloseHandle(ended);
}

namespace {
void run(std::shared_ptr<Core> core,std::shared_ptr<Desktop> desk,LUID adapter) noexcept {
    const bool com=SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED));
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // The ordinary clock of Windows is too coarse for 60 pictures a second.
    HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
    if(!timer)timer=CreateWaitableTimerExW(nullptr,nullptr,0,TIMER_ALL_ACCESS);
    try {
        // A lost graphics device is rebuilt once.
        for(int life=0;!core->stop && !core->dead;++life) {
            Worker worker(*core,*desk);
            if(life>1 || !worker.begin(adapter)) {core->dead=true;break;}
            while(!core->stop && !core->dead && !worker.lost()) {
                const double ms=worker.step();
                if(ms<=0)continue;
                LARGE_INTEGER due;
                due.QuadPart=-int64_t(ms*10000);
                const HANDLE both[]{wake(),timer};
                const bool set=timer && SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE);
                WaitForMultipleObjects(set?2:1,both,FALSE,DWORD(ms)+(set?50:1));
            }
        }
    } catch(...) {core->dead=true;}
    if(timer)CloseHandle(timer);
    desk.reset();
    if(com)CoUninitialize();
    SetEvent(core->ended);
}

// ------------------------------------------------- Windows.Graphics.Capture

namespace C=ABI::Windows::Graphics::Capture;
namespace DX=ABI::Windows::Graphics::DirectX;
using ABI::Windows::Foundation::IClosable;
constexpr auto pixelFormat=DX::DirectXPixelFormat_B8G8R8A8UIntNormalized;
constexpr INT32 buffers=2;

template<class T> void shut(ComPtr<T>& what) noexcept {
    ComPtr<IClosable> c;
    if(what && SUCCEEDED(what.As(&c)))c->Close();
    what.Reset();
}
// Resolved at run time. A missing one switches the feature off and never
// keeps the add-on from loading.
struct Runtime{
    using Factory=HRESULT(WINAPI*)(HSTRING,REFIID,void**);
    using Text=HRESULT(WINAPI*)(PCWSTR,UINT32,HSTRING_HEADER*,HSTRING*);
    using Device=HRESULT(WINAPI*)(IDXGIDevice*,IInspectable**);
    Factory factory{};
    Text text{};
    Device device{};
    Runtime() {
        const auto find=[](const wchar_t* module,const char* name) {
            const auto m=gw2vr::systemModule(module);
            return m?reinterpret_cast<void*>(GetProcAddress(m,name)):nullptr;
        };
        factory=reinterpret_cast<Factory>(find(L"combase.dll","RoGetActivationFactory"));
        text=reinterpret_cast<Text>(find(L"combase.dll","WindowsCreateStringReference"));
        device=reinterpret_cast<Device>(find(L"d3d11.dll","CreateDirect3D11DeviceFromDXGIDevice"));
    }
    template<class T> HRESULT get(const wchar_t* name,ComPtr<T>& out) const noexcept {
        HSTRING_HEADER header;
        HSTRING h{};
        const HRESULT hr=text(name,UINT32(wcslen(name)),&header,&h);
        return FAILED(hr)?hr:factory(h,IID_PPV_ARGS(out.ReleaseAndGetAddressOf()));
    }
};

class Capture final:public Session{
    ComPtr<DX::Direct3D11::IDirect3DDevice> device_;
    ComPtr<C::IGraphicsCaptureItem> item_;
    ComPtr<C::IDirect3D11CaptureFramePool> pool_;
    ComPtr<C::IGraphicsCaptureSession> session_;
    ComPtr<C::IDirect3D11CaptureFrame> frame_;
    ComPtr<ID3D11Texture2D> image_;
public:
    ~Capture() override {
        release();
        shut(session_);
        shut(pool_);
    }
    HRESULT start(IGraphicsCaptureItemInterop* items,C::IDirect3D11CaptureFramePoolStatics2* pools,
                  DX::Direct3D11::IDirect3DDevice* device,HWND window) noexcept {
        ComPtr<C::IGraphicsCaptureItem> item;
        const HRESULT hr=items->CreateForWindow(window,IID_PPV_ARGS(&item));
        return FAILED(hr)?hr:start(item.Get(),pools,device);
    }
    HRESULT start(C::IGraphicsCaptureItem* item,C::IDirect3D11CaptureFramePoolStatics2* pools,
                  DX::Direct3D11::IDirect3DDevice* device) noexcept {
        device_=device;item_=item;
        ABI::Windows::Graphics::SizeInt32 size{};
        HRESULT hr=item_->get_Size(&size);
        if(SUCCEEDED(hr))hr=pools->CreateFreeThreaded(device,pixelFormat,buffers,size,&pool_);
        if(SUCCEEDED(hr))hr=pool_->CreateCaptureSession(item_.Get(),&session_);
        if(FAILED(hr))return hr;
        ComPtr<C::IGraphicsCaptureSession2> two;
        if(SUCCEEDED(session_.As(&two)))two->put_IsCursorCaptureEnabled(FALSE);
        ComPtr<C::IGraphicsCaptureSession3> three; // Windows 11. Without it a yellow line stays on the desktop
        if(SUCCEEDED(session_.As(&three)))three->put_IsBorderRequired(FALSE);
        return session_->StartCapture();
    }
    bool newest(Frame& out) noexcept override {
        bool got=false;
        for(int i=0;i<8;++i) {
            ComPtr<C::IDirect3D11CaptureFrame> next;
            if(FAILED(pool_->TryGetNextFrame(&next)) || !next)break;
            release();
            frame_=std::move(next);
            got=true;
        }
        if(!got)return false;
        ComPtr<DX::Direct3D11::IDirect3DSurface> surface;
        ComPtr<Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess> access;
        ABI::Windows::Graphics::SizeInt32 size{};
        ABI::Windows::Foundation::TimeSpan time{};
        if(FAILED(frame_->get_Surface(&surface)) || FAILED(surface.As(&access)) ||
           FAILED(access->GetInterface(IID_PPV_ARGS(&image_))) || FAILED(frame_->get_ContentSize(&size)) ||
           FAILED(frame_->get_SystemRelativeTime(&time)) || size.Width<1 || size.Height<1) {release();return false;}
        out={image_.Get(),unsigned(size.Width),unsigned(size.Height),time.Duration};
        return true;
    }
    void release() noexcept override {
        image_.Reset();
        shut(frame_);
    }
    bool resize(unsigned width,unsigned height) noexcept override {
        release();
        return SUCCEEDED(pool_->Recreate(device_.Get(),pixelFormat,buffers,{INT32(width),INT32(height)}));
    }
};

// Menus, drop-down lists and dialogs. Windows 10 takes no picture of them, so
// they are cut out of the monitor's. Only for windows that lie in front.
class Piece final:public Session{
    Capture whole_;
    HWND window_{};
    RECT monitor_{};
public:
    HRESULT start(IGraphicsCaptureItemInterop* items,C::IDirect3D11CaptureFramePoolStatics2* pools,
                  DX::Direct3D11::IDirect3DDevice* device,HWND window) noexcept {
        window_=window;
        const HMONITOR monitor=MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST);
        MONITORINFO m{sizeof m};
        if(!GetMonitorInfoW(monitor,&m))return E_FAIL;
        monitor_=m.rcMonitor;
        ComPtr<C::IGraphicsCaptureItem> item;
        const HRESULT hr=items->CreateForMonitor(monitor,IID_PPV_ARGS(&item));
        return FAILED(hr)?hr:whole_.start(item.Get(),pools,device);
    }
    bool newest(Frame& out) noexcept override {
        if(!whole_.newest(out))return false;
        RECT all{},r{};
        if(FAILED(DwmGetWindowAttribute(window_,DWMWA_EXTENDED_FRAME_BOUNDS,&all,sizeof all)) && !GetWindowRect(window_,&all)) {
            release();
            return false;
        }
        if(!IntersectRect(&r,&all,&monitor_)) {release();return false;}
        out.x=unsigned(r.left-monitor_.left);out.y=unsigned(r.top-monitor_.top);
        out.width=unsigned(r.right-r.left);out.height=unsigned(r.bottom-r.top);
        return true;
    }
    void release() noexcept override {whole_.release();}
    bool resize(unsigned,unsigned) noexcept override {return true;}
};

class WindowsDesktop final:public Desktop{
    ComPtr<DX::Direct3D11::IDirect3DDevice> device_;
    ComPtr<IGraphicsCaptureItemInterop> items_;
    ComPtr<C::IDirect3D11CaptureFramePoolStatics2> pools_;
public:
    bool begin(ID3D11Device* device) noexcept override {
        static const HMODULE library=bindSystemCapture(); // before anything asks for a capture object
        static const Runtime runtime;
        (void)library;
        ComPtr<C::IGraphicsCaptureSessionStatics> support;
        ComPtr<IDXGIDevice> dx;
        ComPtr<IInspectable> wrapped;
        boolean yes=FALSE;
        const auto good=[](const char* step,HRESULT code) {
            if(SUCCEEDED(code))return true;
            captureTrouble.step=step;captureTrouble.code=code;
            return false;
        };
        return good("the system's capture library",runtime.device && runtime.factory && runtime.text?S_OK:E_NOINTERFACE) &&
               good("capture items",runtime.get(RuntimeClass_Windows_Graphics_Capture_GraphicsCaptureItem,items_)) &&
               good("capture frames",runtime.get(RuntimeClass_Windows_Graphics_Capture_Direct3D11CaptureFramePool,pools_)) &&
               good("capture sessions",runtime.get(RuntimeClass_Windows_Graphics_Capture_GraphicsCaptureSession,support)) &&
               good("the question whether it is supported",support->IsSupported(&yes)) && good("support",yes?S_OK:E_NOTIMPL) &&
               good("the device's interface",device->QueryInterface(IID_PPV_ARGS(&dx))) &&
               good("the device for captures",runtime.device(dx.Get(),&wrapped)) && good("the device's type",wrapped.As(&device_));
    }
    void end() noexcept override {
        shut(device_);
        items_.Reset();
        pools_.Reset();
    }
    std::vector<HWND> windows() override {return topFirst();}
    bool entry(HWND window,Entry& e) override {
        Facts f;
        return examine(window,f) && listed(f) && describe(f,e);
    }
    Bitmap icon(HWND window) override {
        unsigned width=0,height=0;
        std::vector<uint32_t> pixels;
        return iconOf(window,width,height,pixels)?finish(width,height,pixels.data()):Bitmap{};
    }
    State state(HWND window,DWORD pid,DWORD tid) noexcept override {
        State s;
        DWORD owner=0;
        const DWORD thread=GetWindowThreadProcessId(window,&owner);
        s.alive=thread && owner==pid && thread==tid;
        if(!s.alive)return s;
        s.iconic=IsIconic(window)!=FALSE;
        s.guarded=protectedPicture(window);
        RECT r{};
        if(GetWindowRect(window,&r)) {
            s.width=unsigned(std::max(0L,r.right-r.left));s.height=unsigned(std::max(0L,r.bottom-r.top));
            // On this capture worker only, once per health check. No title,
            // URL or process lookup. Ignore unrelated displays and apps.
            const HWND game=hub.game;
            RECT area{},overlap{};
            if(!s.iconic && !s.guarded && game && game!=window && IsWindowVisible(window) &&
               GetWindowRect(game,&area) && IntersectRect(&overlap,&area,&r)) {
                wchar_t kind[64]{};
                s.browser=GetClassNameW(window,kind,64)>0 && !wcscmp(kind,L"Chrome_WidgetWin_1");
            }
        }
        return s;
    }
    std::unique_ptr<Session> open(HWND window,bool& refused) noexcept override {
        try {
            auto session=std::make_unique<Capture>();
            const HRESULT hr=session->start(items_.Get(),pools_.Get(),device_.Get(),window);
            if(SUCCEEDED(hr))return session;
            refused=hr==E_INVALIDARG || !IsWindow(window);
        } catch(...) {}
        return {};
    }
    std::unique_ptr<Session> piece(HWND window,bool& refused) noexcept override {
        try {
            auto session=std::make_unique<Piece>();
            if(SUCCEEDED(session->start(items_.Get(),pools_.Get(),device_.Get(),window)))return session;
            refused=true;                  // a menu without a picture is no reason to stop everything
        } catch(...) {}
        return {};
    }
};
}

double Desktop::now() noexcept {
    static const double tick=[] {LARGE_INTEGER f;QueryPerformanceFrequency(&f);return 1000./double(f.QuadPart);}();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return double(t.QuadPart)*tick;
}
std::shared_ptr<Desktop> windowsDesktop() {return std::make_shared<WindowsDesktop>();}
} // namespace feed

// ---------------------------------------------------------- headset thread

feed::Core& WindowCapture::core() {
    if(!core_)core_=std::make_shared<feed::Core>();
    return *core_;
}
bool WindowCapture::start(LUID adapter) noexcept {
    if(thread_.joinable() || spent_)return thread_.joinable() && !core_->dead;
    try {return start(adapter,feed::windowsDesktop());} catch(...) {return false;}
}
bool WindowCapture::start(LUID adapter,std::shared_ptr<feed::Desktop> desk,bool threaded) noexcept {
    if(spent_ || !desk)return false;
    try {
        auto& c=core();
        if(thread_.joinable() || c.worker)return !c.dead;
        c.wantList=true;
        if(threaded) {
            thread_=std::thread(feed::run,core_,std::move(desk),adapter);
            return true;
        }
        c.desk=std::move(desk);
        c.worker=std::make_unique<feed::Worker>(c,*c.desk);
        if(!c.worker->begin(adapter))c.dead=true;
        return !c.dead;
    } catch(...) {return false;}
}
double WindowCapture::step() noexcept {
    try {return core_ && core_->worker?core_->worker->step():250;} catch(...) {core_->dead=true;return 250;}
}
void WindowCapture::stop() noexcept {
    if(!core_)return;
    const auto old=std::move(core_);
    core_.reset();
    askedCount_=0;
    if(old->dead)spent_=true;              // not again in this session
    old->stop=true;
    old->worker.reset();
    if(thread_.joinable()) {
        SetEvent(feed::wake());
        if(old->ended && WaitForSingleObject(old->ended,500)==WAIT_OBJECT_0)thread_.join();
        else {
            // It hangs in a call to Windows. Its code has to stay loaded, and
            // it keeps what it needs alive by itself.
            HMODULE self{};
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
                               reinterpret_cast<LPCWSTR>(&feed::run),&self);
            thread_.detach();
            spent_=true;
        }
    }
    {
        std::lock_guard guard(old->lock);  // titles and pictures do not wait for a hanging thread
        old->list.reset();old->faces.reset();
    }
    try {
        // Which window was used last is still true the next time.
        std::unique_lock recent(old->recentLock,std::try_to_lock);
        if(recent)core().recent=std::move(old->recent);
    } catch(...) {}
}
void WindowCapture::refresh() noexcept {
    if(!core_)return;
    core_->wantList=true;
    SetEvent(feed::wake());
}
List WindowCapture::list() const noexcept {
    if(!core_)return {};
    std::lock_guard guard(core_->lock);
    return core_->list;
}
void WindowCapture::front(HWND window) noexcept {
    if(!window || window==front_)return;
    try {
        auto& c=core();
        std::unique_lock guard(c.recentLock,std::try_to_lock);
        if(!guard)return;                  // the list is being sorted. The next refresh asks again
        c.recent.front(window);
        front_=window;
    } catch(...) {}
}
void WindowCapture::wish(const Wish* wishes,unsigned count) noexcept {
    if(!core_)return;
    count=wishes?std::min(count,most):0;
    const auto same=[](const Wish& a,const Wish& b) {
        return a.id==b.id && a.window==b.window && a.pid==b.pid && a.tid==b.tid && a.perSecond==b.perSecond &&
               a.rank==b.rank && a.thumb==b.thumb;
    };
    if(count==askedCount_ && std::equal(asked_,asked_+count,wishes,same))return;
    feed::Core::Set set;
    std::copy_n(wishes,count,set.all);
    set.count=count;
    std::copy_n(wishes,count,asked_);
    askedCount_=count;
    core_->wishes.store(set);
    ++core_->asked;
    SetEvent(feed::wake());
}
void WindowCapture::renew(Id) noexcept {}
void WindowCapture::popups(const Real&,HMONITOR) noexcept {}

struct WindowCapture::Reader::Kept{
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct View{
        Ptr<ID3D11Texture2D> texture;
        Ptr<ID3D11ShaderResourceView> view;
        unsigned width{},height{},fullWidth{},fullHeight{};
        int64_t time{};
        Picture picture() const noexcept {
            Picture p;
            p.view=view.Get();p.width=fullWidth;p.height=fullHeight;p.time=time;
            return p;
        }
    };
    struct Side{Ptr<ID3D11Texture2D> image;uint64_t made{};Ptr<ID3D11Query> done;bool resting{};};
    struct Open{std::shared_ptr<feed::Stream> stream;Side side[2];uint64_t served{};};
    struct Window{Id id{};std::shared_ptr<feed::Stream> stream;View view;bool failed{};};
    struct Thumb{HWND window{};DWORD pid{},tid{};View view;};
    struct Icon{HWND window{};std::shared_ptr<const feed::Bitmap> from;Ptr<ID3D11ShaderResourceView> view;};
    Ptr<ID3D11Device> device;
    std::shared_ptr<feed::Core> core;
    uint32_t changed=~0u;
    std::vector<Open> open;
    std::vector<Window> windows;
    std::vector<Thumb> thumbs;
    std::vector<Icon> icons;
    feed::Budget budget;
    uint64_t turn{};

    const View* little(HWND window) const noexcept {
        for(const auto& t:thumbs)if(t.window==window && t.view.view)return &t.view;
        return nullptr;
    }
    void changes() {
        std::shared_ptr<const feed::Streams> streams;
        std::shared_ptr<const feed::Faces> faces;
        List list;
        changed=core->changed;             // before the look, so that nothing is missed
        {
            std::lock_guard guard(core->lock);
            streams=core->streams;faces=core->faces;list=core->list;
        }
        std::vector<Open> next;
        if(streams)for(const auto& s:*streams) {
            const auto had=std::find_if(open.begin(),open.end(),[&](const Open& o) {return o.stream==s;});
            if(had!=open.end())next.push_back(std::move(*had));
            else {next.emplace_back();next.back().stream=s;}
        }
        open=std::move(next);
        if(list)thumbs.erase(std::remove_if(thumbs.begin(),thumbs.end(),[&](const Thumb& t) {
            return std::none_of(list->begin(),list->end(),[&](const Entry& e) {
                return e.window==t.window && e.pid==t.pid && e.tid==t.tid;
            });
        }),thumbs.end());
        std::vector<Icon> looks;
        if(faces)for(const auto& f:*faces)if(f.icon) {
            const auto had=std::find_if(icons.begin(),icons.end(),[&](const Icon& i) {return i.from==f.icon;});
            looks.push_back(had!=icons.end()?*had:Icon{f.window,f.icon,{}});
        }
        icons=std::move(looks);
    }
    bool show(View& v,ID3D11DeviceContext* ctx,Side& side,const feed::Slot& s) {
        if(!side.image || side.made!=s.made) {
            side.image.Reset();
            if(FAILED(device->OpenSharedResource(s.shared,IID_PPV_ARGS(&side.image))))return false;
            side.made=s.made;
        }
        if(!v.view || v.width!=s.width || v.height!=s.height) {
            View fresh;
            D3D11_TEXTURE2D_DESC d{};
            d.Width=s.width;d.Height=s.height;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
            d.MipLevels=0;d.ArraySize=d.SampleDesc.Count=1;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
            d.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
            if(FAILED(device->CreateTexture2D(&d,nullptr,&fresh.texture)) ||
               FAILED(device->CreateShaderResourceView(fresh.texture.Get(),nullptr,&fresh.view)))return false;
            fresh.width=s.width;fresh.height=s.height;
            v=std::move(fresh);
        }
        if(!side.done) {
            const D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
            if(FAILED(device->CreateQuery(&q,&side.done)))return false;
        }
        ctx->CopySubresourceRegion(v.texture.Get(),0,0,0,0,side.image.Get(),0,nullptr);
        ctx->End(side.done.Get());         // from here on the slot is free, the smaller copies need only ours
        ctx->GenerateMips(v.view.Get());
        v.fullWidth=s.fullWidth;v.fullHeight=s.fullHeight;v.time=s.time;
        return true;
    }
    void take(Open& o,ID3D11DeviceContext* ctx) {
        int old=-1;
        const int i=o.stream->pairs.take(old);
        if(i<0)return;
        const auto& s=o.stream->pairs[unsigned(i)];
        auto& side=o.side[i];
        bool ok=false;
        if(s.thumb) {
            const auto& from=*o.stream;
            auto t=std::find_if(thumbs.begin(),thumbs.end(),[&](const Thumb& x) {return x.window==from.window;});
            if(t==thumbs.end()) {thumbs.emplace_back();t=thumbs.end()-1;}
            if(t->window!=from.window || t->pid!=from.pid || t->tid!=from.tid)*t={from.window,from.pid,from.tid,{}};
            ok=show(t->view,ctx,side,s);
        } else for(auto& w:windows)if(w.id==s.id) {
            ok=show(w.view,ctx,side,s);
            w.failed=!ok;
        }
        o.served=++turn;
        o.stream->pairs.retire();
        if(ok)side.resting=true;
        else o.stream->pairs.rested(unsigned(i));
    }
};
void WindowCapture::Reader::update(WindowCapture& from,ID3D11Device* device,ID3D11DeviceContext* ctx,unsigned ease) noexcept {
    if(!device || !ctx)return;
    try {
        if(!kept_)kept_=std::make_shared<Kept>();
        if(kept_->device.Get()!=device || kept_->core!=from.core_) {
            *kept_={};
            kept_->device=device;kept_->core=from.core_;
        }
        auto& k=*kept_;
        if(!k.core)return;
        if(k.changed!=k.core->changed)k.changes();
        // Only what is wanted right now. The worker may be a step behind.
        const Wish* asked[2*most]{};
        const auto count=std::min<unsigned>(unsigned(k.open.size()),2*most);
        for(unsigned i=0;i<count;++i)for(unsigned n=0;n<from.askedCount_ && !asked[i];++n) {
            const auto& w=from.asked_[n];
            if(k.open[i].stream->is(w.window,w.pid,w.tid))asked[i]=&w;
        }
        for(unsigned n=0;n<from.askedCount_;++n) {
            const auto& wish=from.asked_[n];
            if(wish.thumb || !wish.id)continue;
            auto w=std::find_if(k.windows.begin(),k.windows.end(),[&](const Kept::Window& x) {return x.id==wish.id;});
            if(w==k.windows.end()) {k.windows.emplace_back();w=k.windows.end()-1;w->id=wish.id;}
            for(const auto& o:k.open)if(o.stream->id==wish.id)w->stream=o.stream;
        }
        k.windows.erase(std::remove_if(k.windows.begin(),k.windows.end(),[&](const Kept::Window& w) {
            return !w.view.view && std::none_of(from.asked_,from.asked_+from.askedCount_,[&](const Wish& x) {return x.id==w.id;});
        }),k.windows.end());
        for(auto& o:k.open)for(unsigned i=0;i<2;++i)if(o.side[i].resting &&
            ctx->GetData(o.side[i].done.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_FALSE) {
            o.side[i].resting=false;
            o.stream->pairs.rested(i);
        }
        k.budget.refresh(ease);
        for(unsigned round=0;round<count;++round) {
            feed::Budget::Offer offers[2*most]{};
            for(unsigned i=0;i<count;++i)if(asked[i]) {
                const auto& pairs=k.open[i].stream->pairs;
                // Nobody else touches a finished picture until we take it.
                for(unsigned s=0;s<2;++s)if(pairs.state(s)==PairExchange<feed::Slot,2>::State::Ready)
                    offers[i].pixels=std::max(offers[i].pixels,pairs[s].width*pairs[s].height);
                offers[i].rank=asked[i]->rank;offers[i].served=k.open[i].served;
            }
            const int best=k.budget.next(offers,count);
            if(best<0)break;
            k.take(k.open[unsigned(best)],ctx);
        }
        for(auto& i:k.icons)if(!i.view) {  // one per refresh
            if(!feed::upload(device,*i.from,&i.view))i.from.reset();
            break;
        }
        k.icons.erase(std::remove_if(k.icons.begin(),k.icons.end(),[](const Kept::Icon& i) {return !i.from;}),k.icons.end());
    } catch(...) {}
}
Picture WindowCapture::Reader::window(Id id) const noexcept {
    if(!kept_ || !kept_->core || !id)return {};
    for(const auto& w:kept_->windows)if(w.id==id) {
        Picture p=w.view.picture();
        const bool dead=kept_->core->dead;
        if(!p.view && w.stream)if(const auto* little=kept_->little(w.stream->window))p=little->picture();
        p.stale=dead || !w.view.view || !w.stream || !w.stream->live;
        p.browser=!dead && !w.failed && w.stream && w.stream->id==id && w.stream->browser;
        p.why=dead || w.failed?Refusal::Failed:w.stream?w.stream->why.load():Refusal::None;
        return p;
    }
    return {};
}
Picture WindowCapture::Reader::thumb(HWND window) const noexcept {
    if(!kept_ || !window)return {};
    for(const auto& w:kept_->windows)if(w.stream && w.stream->window==window && w.view.view)return w.view.picture();
    const auto* little=kept_->little(window);
    return little?little->picture():Picture{};
}
Picture WindowCapture::Reader::icon(HWND window) const noexcept {
    if(kept_)for(const auto& i:kept_->icons)if(i.window==window && i.view) {
        Picture p;
        p.view=i.view.Get();p.width=i.from->width;p.height=i.from->height;
        return p;
    }
    return {};
}
Picture WindowCapture::Reader::popup(unsigned) const noexcept {return {};}
void WindowCapture::Reader::forget(Id id) noexcept {
    if(!kept_)return;
    auto& all=kept_->windows;
    for(const auto& w:all)if(w.id==id && w.stream) {
        // Its small picture goes too, it shows the same thing.
        const HWND window=w.stream->window;
        auto& t=kept_->thumbs;
        t.erase(std::remove_if(t.begin(),t.end(),[&](const Kept::Thumb& x) {return x.window==window;}),t.end());
    }
    all.erase(std::remove_if(all.begin(),all.end(),[&](const Kept::Window& w) {return w.id==id;}),all.end());
}
} // namespace vr::pane
