// Pictures of windows for the headset: which windows, how often, and that
// nothing gets lost. Only windows that this program makes itself are ever
// looked at. The manual-only --video fixture takes focus for a local
// movie and test cover. The normal test takes neither focus nor the mouse.
//   (nothing)   everything that needs no spectator, about 15 s
//   --fakes     the same without the real window at the end
//   --gates     G7 and G8: covers the whole screen for some seconds
//   --window    the window of another program, started by the test itself
#include "panes/PaneText.h"
#include "panes/BrowserCover.h"
#include "panes/Board.h"
#include <d3d11.h>
#include <dwmapi.h>
#include <dxgi1_5.h>
#include <tlhelp32.h>
#include <wrl/client.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <mutex>

using namespace vr::pane;
using Microsoft::WRL::ComPtr;
namespace {
void require(bool ok,const char* why) {
    if(!ok) {std::fprintf(stderr,"FAILED: %s\n",why);std::fflush(stderr);std::exit(1);}
}
double ms() noexcept {
    LARGE_INTEGER f,t;
    QueryPerformanceFrequency(&f);QueryPerformanceCounter(&t);
    return 1000.*double(t.QuadPart)/double(f.QuadPart);
}
struct Card{
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    LUID id{};
    bool hardware{};
    explicit Card(bool wantHardware) {
        hardware=wantHardware && SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                                             nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&ctx));
        if(!hardware)require(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                                         nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&ctx)),"No graphics device");
        ComPtr<IDXGIDevice> dx;ComPtr<IDXGIAdapter> adapter;DXGI_ADAPTER_DESC d{};
        require(SUCCEEDED(device.As(&dx)) && SUCCEEDED(dx->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&d)),"Adapter");
        id=d.AdapterLuid;
    }
};
struct Shot{unsigned width{},height{};std::vector<uint32_t> p;
            uint32_t at(unsigned x,unsigned y) const {return p[size_t(y)*width+x]&0xffffff;}};
Shot read(const Card& c,const Picture& picture,unsigned level=0) {
    Shot s;
    if(!picture.view)return s;
    ComPtr<ID3D11Resource> r;ComPtr<ID3D11Texture2D> t,copy;D3D11_TEXTURE2D_DESC d{};
    picture.view->GetResource(&r);
    require(SUCCEEDED(r.As(&t)),"Picture is a texture");
    t->GetDesc(&d);
    level=std::min(level,d.MipLevels-1);
    d.Width=std::max(1u,d.Width>>level);d.Height=std::max(1u,d.Height>>level);
    d.MipLevels=1;d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    require(SUCCEEDED(c.device->CreateTexture2D(&d,nullptr,&copy)),"Staging picture");
    c.ctx->CopySubresourceRegion(copy.Get(),0,0,0,0,t.Get(),level,nullptr);
    D3D11_MAPPED_SUBRESOURCE m{};
    require(SUCCEEDED(c.ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&m)),"Read picture");
    s.width=d.Width;s.height=d.Height;s.p.resize(size_t(d.Width)*d.Height);
    for(unsigned y=0;y<d.Height;++y)std::memcpy(&s.p[size_t(y)*d.Width],static_cast<char*>(m.pData)+size_t(y)*m.RowPitch,d.Width*4);
    c.ctx->Unmap(copy.Get(),0);
    return s;
}
bool filled(const Shot& s,uint32_t colour,int within=2) {
    if(s.p.empty())return false;
    for(const auto p:s.p)for(int k=0;k<24;k+=8)if(std::abs(int(p>>k&255)-int(colour>>k&255))>within)return false;
    return true;
}

// ------------------------------------------------- a desktop made of numbers

HWND handle(int n) {return reinterpret_cast<HWND>(INT_PTR(0x7f000000+16*n));}
struct FakeWindow{
    unsigned width=96,height=64;uint32_t colour=0x204060;
    bool repeats=true;                     // Windows 10 draws still windows again and again
    bool alive=true,iconic{},guarded{},refused{},broken{},browser{};
    int opened{},open{},resized{};
    double openedAt{};
};
struct FakeDesktop;
struct FakeSession;
struct FakeDesktop:feed::Desktop{
    std::recursive_mutex lock;
    std::map<HWND,FakeWindow> all;
    std::vector<FakeSession*> sessions;
    std::vector<HWND> order;               // of the starts
    std::map<uint64_t,ComPtr<ID3D11Texture2D>> images;
    ComPtr<ID3D11Device> device;
    std::atomic<double> clock{1000};
    bool realTime{};
    uint64_t budget=400ull<<20;
    std::atomic<bool> hang{},hanging{};
    int icons{};
    double now() noexcept override {return realTime?Desktop::now():clock.load();}
    uint64_t memory() noexcept override {return budget;}
    bool begin(ID3D11Device* d) noexcept override {device=d;return true;}
    void end() noexcept override {std::lock_guard g(lock);images.clear();device.Reset();}
    std::vector<HWND> windows() override {std::lock_guard g(lock);std::vector<HWND> v;for(auto& w:all)v.push_back(w.first);return v;}
    bool entry(HWND h,Entry& e) override {
        std::lock_guard g(lock);
        const auto& w=all[h];
        e.window=h;e.title=L"Window";e.iconic=w.iconic;e.aspect=float(w.width)/float(w.height);
        return w.alive;
    }
    feed::Bitmap icon(HWND) override {++icons;const uint32_t red=0xffff0000;return feed::finish(1,1,&red);}
    feed::State state(HWND h,DWORD,DWORD) noexcept override {
        std::lock_guard g(lock);
        const auto& w=all[h];
        // A minimized window is 160 x 28 for Windows, PROBES.md section 1.
        return {w.alive,w.iconic,w.guarded,w.iconic?160u:w.width,w.iconic?28u:w.height,w.browser};
    }
    std::unique_ptr<feed::Session> open(HWND,bool&) noexcept override;
    void compose();                        // one refresh of the monitor
    ID3D11Texture2D* image(unsigned tw,unsigned th,unsigned w,unsigned h,uint32_t colour);
};
struct FakeSession:feed::Session{          // as measured on Windows 10, PROBES.md section 1
    FakeDesktop& desk;HWND window;
    struct Item{feed::Frame frame;};
    std::deque<feed::Frame> queue;         // two at most, the oldest stay
    unsigned poolWidth,poolHeight,nextWidth,nextHeight;
    bool dirty=true;
    FakeSession(FakeDesktop& d,HWND h,const FakeWindow& w):desk(d),window(h),
        poolWidth(w.width+14),poolHeight(w.height+7),nextWidth(poolWidth),nextHeight(poolHeight) {desk.sessions.push_back(this);}
    ~FakeSession() override {
        std::lock_guard g(desk.lock);
        --desk.all[window].open;
        desk.sessions.erase(std::find(desk.sessions.begin(),desk.sessions.end(),this));
    }
    bool newest(feed::Frame& f) noexcept override {
        while(desk.hang) {desk.hanging=true;Sleep(5);}
        std::lock_guard g(desk.lock);
        if(queue.empty())return false;
        f=queue.back();
        queue.clear();
        return true;
    }
    void release() noexcept override {}
    bool resize(unsigned w,unsigned h) noexcept override {
        std::lock_guard g(desk.lock);
        queue.clear();
        nextWidth=w;nextHeight=h;dirty=true;++desk.all[window].resized;
        return true;
    }
    void compose() {
        const auto& w=desk.all[window];
        if(w.iconic || !w.alive || !(dirty || w.repeats) || queue.size()>=2)return;
        queue.push_back({desk.image(poolWidth,poolHeight,w.width,w.height,w.colour),w.width,w.height,int64_t(desk.now()*10000)});
        dirty=poolWidth!=nextWidth || poolHeight!=nextHeight; // the first one after Recreate still has the old size
        poolWidth=nextWidth;poolHeight=nextHeight;
    }
};
std::unique_ptr<feed::Session> FakeDesktop::open(HWND h,bool& refused) noexcept {
    std::lock_guard g(lock);
    auto& w=all[h];
    order.push_back(h);
    ++w.opened;
    if(w.refused || w.broken) {refused=w.refused;return {};}
    ++w.open;w.openedAt=now();
    return std::make_unique<FakeSession>(*this,h,w);
}
void FakeDesktop::compose() {std::lock_guard g(lock);if(device)for(auto* s:sessions)s->compose();}
ID3D11Texture2D* FakeDesktop::image(unsigned tw,unsigned th,unsigned w,unsigned h,uint32_t colour) {
    const bool big=w*h>500'000;            // only counted, never looked at
    const uint64_t key=big?uint64_t(tw)<<32|th:uint64_t(colour&0xffffff)<<40|uint64_t(tw&1023)<<30|uint64_t(th&1023)<<20|uint64_t(w&1023)<<10|(h&1023);
    auto& t=images[key];
    if(!t) {
        // Whatever lies beyond the content must never be seen.
        std::vector<uint32_t> p(size_t(tw)*th,0xffff00ff);
        for(unsigned y=0;y<std::min(h,th);++y)for(unsigned x=0;x<std::min(w,tw);++x)p[size_t(y)*tw+x]=0xff000000|colour;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=tw;d.Height=th;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        const D3D11_SUBRESOURCE_DATA data{p.data(),tw*4,0};
        require(SUCCEEDED(device->CreateTexture2D(&d,&data,&t)),"Frame of the test");
    }
    return t.Get();
}
void change(FakeDesktop& d,HWND h,uint32_t colour) {
    std::lock_guard g(d.lock);
    d.all[h].colour=colour;
    for(auto* s:d.sessions)if(s->window==h)s->dirty=true;
}
void size(FakeDesktop& d,HWND h,unsigned w,unsigned height) {
    std::lock_guard g(d.lock);
    d.all[h].width=w;d.all[h].height=height;
    for(auto* s:d.sessions)if(s->window==h)s->dirty=true;
}
// Worker, monitor at 60 Hz and headset at 80 Hz on one clock that only the
// test moves.
struct Rig{
    Card card;
    std::shared_ptr<FakeDesktop> desk=std::make_shared<FakeDesktop>();
    WindowCapture capture;
    WindowCapture::Reader reader;
    std::vector<Wish> wishes;
    double composed=1000;
    explicit Rig(bool hardware=false):card(hardware) {}
    void start() {require(capture.start(card.id,desk,false),"Worker without a thread");}
    void settle() {
        for(const double from=ms();ms()-from<5000;Sleep(0))if(capture.step()>=1)return;
        require(false,"The worker never rests");
    }
    void pass(double time) {               // without the headset
        const double end=desk->clock+time;
        while(desk->clock<end-1e-6) {
            desk->clock=std::min(end,desk->clock+2.5);
            if(desk->clock-composed>=1000/60.) {composed+=1000/60.;desk->compose();}
            settle();
        }
    }
    void refresh(unsigned ease=0) {
        capture.wish(wishes.data(),unsigned(wishes.size()));
        pass(12.5);
        reader.update(capture,card.device.Get(),card.ctx.Get(),ease);
        // The headset's own work is finished before its next refresh.
        const D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
        ComPtr<ID3D11Query> done;
        require(SUCCEEDED(card.device->CreateQuery(&q,&done)),"Query");
        card.ctx->End(done.Get());
        while(card.ctx->GetData(done.Get(),nullptr,0,0)==S_FALSE)Sleep(0);
    }
    bool shows(Id id,uint32_t colour) {return filled(read(card,reader.window(id)),colour);}
    int until(Id id,uint32_t colour,int limit) { // refreshes, or -1
        for(int i=1;i<=limit;++i) {refresh();if(shows(id,colour))return i;}
        return -1;
    }
};
Wish wish(int n,uint8_t perSecond,uint8_t rank=2) {Wish w;w.id=Id(n);w.window=handle(n);w.perSecond=perSecond;w.rank=rank;return w;}
Wish tile(int n,uint8_t perSecond=0,uint8_t rank=2) {auto w=wish(n,perSecond,rank);w.id=0;w.thumb=true;return w;}

// ------------------------------------------------------------------- tests

void rules() {
    Facts good;
    good.window=handle(1);good.visible=good.titled=good.unowned=true;
    require(listed(good),"An ordinary window belongs in the list");
    auto f=good;f.iconic=true;require(listed(f),"Minimized windows stay in the list");
    f=good;f.visible=false;require(!listed(f),"Hidden");
    f=good;f.titled=false;require(!listed(f),"Without a title");
    f=good;f.cloaked=true;require(!listed(f),"Cloaked, or on another virtual desktop");
    f=good;f.ours=true;require(!listed(f),"The game and everything of its process");
    f=good;f.shell=true;require(!listed(f),"Part of the shell");
    f=good;f.steamvr=true;require(!listed(f),"A mirror of the headset");
    f=good;f.unowned=false;require(!listed(f),"Windows gives no picture of a window with an owner");
    f.ex=WS_EX_APPWINDOW;require(listed(f),"Owned, but wants to be listed");
    f=good;f.ex=WS_EX_TOOLWINDOW;require(!listed(f),"Tool window");
    f.ex|=WS_EX_APPWINDOW;require(listed(f),"Tool window that wants to be listed");
    f=good;f.ex=WS_EX_NOACTIVATE;require(!listed(f),"Never active, and Windows gives no picture of it");
    require(!listed({}),"Nothing");
}
HWND hidden(HWND owner=nullptr,DWORD ex=0) {
    const HWND h=CreateWindowExW(ex,L"STATIC",L"",WS_POPUP,0,0,50,50,owner,nullptr,nullptr,nullptr);
    require(h!=nullptr,"Hidden window of the test");
    return h;
}
void owners() {
    // A program with an open dialog: the window stays the one to pick, the
    // dialog is not offered. Windows' own Alt+Tab does it the other way round.
    const HWND main=hidden(),dialog=hidden(main),deeper=hidden(dialog);
    require(unowned(main) && !unowned(dialog) && !unowned(deeper),"Who has an owner");
    Facts f;
    f.window=main;f.visible=f.titled=true;f.unowned=unowned(main);
    require(listed(f),"A window with an open dialog can still be picked");
    f.window=dialog;f.unowned=unowned(dialog);
    require(!listed(f),"Its dialog cannot");
    for(const HWND h:{deeper,dialog,main})DestroyWindow(h);
}
void recent() {
    const HWND top=hidden(nullptr,WS_EX_TOPMOST),a=hidden(),b=hidden(),c=hidden(),dialog=hidden(b);
    const auto entry=[](HWND h) {Entry e;e.window=h;e.tid=GetWindowThreadProcessId(h,&e.pid);return e;};
    const auto sorted=[&](const Recent& r,std::vector<Entry> e) {
        r.sort(e);
        std::vector<HWND> v;
        for(const auto& x:e)v.push_back(x.window);
        return v;
    };
    const std::vector<Entry> all{entry(c),entry(b),entry(top),entry(a)};
    using Order=std::vector<HWND>;
    Recent r;
    r.seed({top,a,b,c});
    require(sorted(r,all)==Order{a,top,b,c},"Always on top seeds behind the first ordinary window");
    r.front(c);
    require(sorted(r,all)==Order{c,a,top,b},"The window in front comes first");
    r.front(dialog);
    require(sorted(r,all)==Order{b,c,a,top},"A dialog counts for its window");
    r.seed({top,a,b,c});
    require(sorted(r,all)==Order{b,c,a,top},"Seeding again changes nothing");
    auto reused=all;
    reused[1].pid+=4;                      // b's handle, now of another program
    require(sorted(r,reused)==Order{c,a,top,b},"A handle that was used again is a new window");
    Recent early;                          // before the first list
    early.front(b);
    early.seed({top,a,b,c});
    require(sorted(early,all)==Order{b,a,top,c},"What was in front before the first list stays first");
    for(const HWND h:{dialog,top,a,b,c})DestroyWindow(h);
}
void rates() {
    struct Row{unsigned width,height;int windows;double first,rest,within;};
    for(const Row row:{Row{1280,800,1,60,0,3},Row{1280,800,3,60,30,3},Row{1280,800,6,60,30,3},
                       Row{2560,1440,1,60,0,3},Row{2560,1440,3,60,24,4},Row{2560,1440,6,60,10,3}}) {
        Rig rig(true);
        rig.desk->budget=~0ull;
        for(int n=1;n<=row.windows;++n) {
            auto& w=rig.desk->all[handle(n)];
            w.width=row.width;w.height=row.height;
            rig.wishes.push_back(wish(n,n==1?60:30,n==1?uint8_t(1):uint8_t(2)));
        }
        rig.start();
        for(int i=0;i<40;++i)rig.refresh();
        std::map<int,std::pair<int64_t,int>> seen;
        constexpr int refreshes=80;
        for(int i=0;i<refreshes;++i) {
            rig.refresh();
            for(int n=1;n<=row.windows;++n) {
                const auto t=rig.reader.window(Id(n)).time;
                if(t!=seen[n].first) {seen[n].first=t;++seen[n].second;}
            }
        }
        const double seconds=refreshes/80.;
        std::printf("  %u x %u, %d windows:",row.width,row.height,row.windows);
        bool ok=true;
        for(int n=1;n<=row.windows;++n) {
            const double rate=seen[n].second/seconds,wanted=n==1?row.first:row.rest;
            std::printf(" %.0f",rate);
            ok=ok && std::abs(rate-wanted)<=row.within;
        }
        std::puts(" per second");
        require(ok,"The rates of the table in 8.5");
    }
    // Half the pixels while the headset misses refreshes, never more than
    // was saved, and one that is larger than everything still comes.
    feed::Budget b;
    const feed::Budget::Offer big{3840*2400,0,0},light{1000,2,0};
    int taken=0;
    for(int i=0;i<100;++i) {b.refresh(1);taken+=b.next(&big,1)>=0;}
    require(taken>=25 && taken<=28,"Half of the budget, also for pictures above it");
    const feed::Budget::Offer both[]{light,big};
    feed::Budget c;
    c.refresh(0);
    require(c.next(both,2)==-1,"A small one does not overtake the used window");
    c.refresh(0);
    require(c.next(both,2)==1 && c.next(both,1)==-1,"The used window first, then nothing is left");
}
void nothingLost() {
    for(const bool full:{false,true})for(const uint8_t rate:{uint8_t(60),uint8_t(30)}) {
        Rig rig;
        auto& w=rig.desk->all[handle(1)];
        w.repeats=false;                   // worse than Windows 10: a still window sends nothing
        rig.wishes={wish(1,rate)};
        rig.start();
        require(rig.until(1,0x204060,12)>0,"First picture");
        for(int i=0;i<8;++i)rig.refresh();
        // The headset takes nothing, both places fill up.
        for(const uint32_t c:{0x101010u,0x303030u}) {change(*rig.desk,handle(1),c);rig.pass(60);}
        // Then the queue of Windows as well.
        if(full)for(const uint32_t c:{0x505050u,0x707070u}) {change(*rig.desk,handle(1),c);rig.pass(60);}
        change(*rig.desk,handle(1),0xc08020);
        rig.pass(500);
        const int came=rig.until(1,0xc08020,12);
        std::printf("  Last change, %d per second, queue %s: after %d refreshes\n",rate,full?"full":"with room",came);
        require(came>0 && came<=3,"One change while both places are busy arrives within three refreshes");
    }
}
void sizes() {
    Rig rig;
    const HWND h=handle(1);
    rig.desk->all[h].colour=0x3060c0;
    rig.wishes={wish(1,60,0)};
    rig.start();
    require(rig.until(1,0x3060c0,12)>0,"First picture, without the empty border");
    auto p=rig.reader.window(1);
    require(p.width==96 && p.height==64 && !p.stale && p.why==Refusal::None && p.time>0,"Size of the content");
    require(rig.desk->all[h].resized==0,"The invisible borders are no reason to start again");
    for(unsigned level=0;level<7;++level)require(filled(read(rig.card,p,level),0x3060c0),"Nothing foreign in the smaller copies");
    const auto grow=[&](unsigned w,unsigned height) {
        size(*rig.desk,h,w,height);
        for(int i=0;i<40;++i) {
            rig.refresh();
            const auto now=rig.reader.window(1);
            require(now.width<=std::max(w,p.width) && filled(read(rig.card,now),0x3060c0),"No garbage while the size changes");
        }
        p=rig.reader.window(1);
        require(p.width==w && p.height==height,"The new size, also after a first frame of the old one");
    };
    grow(200,150);
    grow(120,220);
    grow(333,77);
    // An edge that is dragged: at most ten new sizes a second.
    int changes=0;
    unsigned last=0;
    const int before=rig.desk->all[h].resized;
    for(int i=0;i<80;++i) {
        size(*rig.desk,h,unsigned(330-i),77);
        rig.refresh();
        const auto w=rig.reader.window(1).width;
        changes+=w!=last;last=w;
    }
    require(changes<=12 && changes>=5 && rig.desk->all[h].resized-before<=1,"A dragged edge stays cheap");
    // On its way to the taskbar a window becomes tiny.
    size(*rig.desk,h,160,28);
    for(int i=0;i<40;++i)rig.refresh();
    require(rig.reader.window(1).height==77,"No picture of a window that is hardly there");
}
void pauses() {
    Rig rig;
    const HWND h=handle(1);
    rig.wishes={wish(1,30)};
    rig.start();
    require(rig.until(1,0x204060,12)>0,"First picture");
    require(!rig.reader.window(1).browser,"An ordinary window asked to stay visible");
    rig.desk->all[h].browser=true;
    for(int i=0;i<12;++i)rig.refresh();
    require(rig.reader.window(1).browser,"A pinned, unfocused browser needs to stay visible");
    // Out of view: two a second, closed after ten seconds, last picture kept.
    rig.wishes={wish(1,2)};
    int count=0;
    int64_t last=0;
    for(int i=0;i<400;++i) {rig.refresh();const auto t=rig.reader.window(1).time;count+=t!=last;last=t;}
    std::printf("  Out of view: %d pictures in 5 s\n",count);
    require(count>=8 && count<=22,"About two a second out of view");
    for(int i=0;i<500;++i)rig.refresh();
    require(rig.desk->all[h].open==0 && rig.reader.window(1).view && rig.reader.window(1).stale,"Closed after ten seconds, picture kept");
    require(!rig.reader.window(1).browser,"Parking did not remove the request");
    change(*rig.desk,h,0x80a010);
    rig.wishes={wish(1,30)};
    require(rig.until(1,0x80a010,8)>0 && !rig.reader.window(1).stale && rig.desk->all[h].opened==2,"Back in view it starts again");
    // After a pause the queue holds the oldest frames.
    rig.wishes={wish(1,0)};
    rig.refresh();
    rig.pass(200);
    change(*rig.desk,h,0x1080f0);
    rig.pass(300);
    rig.wishes={wish(1,30)};
    const int came=rig.until(1,0x1080f0,8);
    require(came>0 && came<=4,"After a pause the present picture comes at once");
    // Minimized, protected, closed.
    rig.desk->all[h].iconic=true;
    for(int i=0;i<20;++i)rig.refresh();
    auto p=rig.reader.window(1);
    require(!p.browser,"Minimized window kept the browser hint");
    require(p.view && p.stale && p.why==Refusal::None && rig.capture.list()->front().iconic,"Minimized: last picture, and the list says so");
    rig.desk->all[h].iconic=false;
    for(int i=0;i<20;++i)rig.refresh();
    require(!rig.reader.window(1).stale && rig.desk->all[h].opened==2,"Restored with the same capture");
    rig.desk->all[h].guarded=true;
    for(int i=0;i<20;++i)rig.refresh();
    require(!rig.reader.window(1).browser,"A protected window kept the browser hint");
    require(rig.reader.window(1).why==Refusal::NoPicture && rig.desk->all[h].open==0,"No capture of a window that forbids it");
    rig.desk->all[h].alive=false;
    for(int i=0;i<20;++i)rig.refresh();
    p=rig.reader.window(1);
    require(p.why==Refusal::Gone && p.view && p.stale && rig.capture.list()->empty(),"Closed: last picture until it is forgotten");
    rig.wishes.clear();
    rig.reader.forget(1);
    rig.refresh();
    require(!rig.reader.window(1).view,"Forgotten");
}
void tiles() {
    Rig rig;
    for(int n=1;n<=6;++n) {auto& w=rig.desk->all[handle(n)];w.width=900;w.height=500;w.colour=0x102030u*unsigned(n);}
    rig.desk->all[handle(5)].iconic=true;
    rig.wishes={tile(1,10,0),tile(2,0,1),tile(3,0,1),tile(4,0,3),tile(5,0,2),tile(6,0,4)};
    rig.start();
    size_t most=0;
    for(int i=0;i<40;++i) {rig.refresh();most=std::max(most,rig.desk->sessions.size());}
    require(most<=3,"Two at a time, and the chosen one");
    const std::vector<HWND> order{handle(1),handle(2),handle(3),handle(4),handle(6)};
    require(rig.desk->order==order,"Nearest first, each once, none of a minimized window");
    require(rig.desk->sessions.size()==1,"Only the chosen one goes on");
    for(int n:{1,2,3,4,6}) {
        const auto p=rig.reader.thumb(handle(n));
        const auto s=read(rig.card,p);
        require(filled(s,0x102030u*unsigned(n),3) && s.width==450 && s.height==250 && p.width==900,"Small picture");
        require(rig.reader.icon(handle(n)).view!=nullptr,"Icon");
    }
    require(rig.desk->icons==6 && rig.capture.list()->size()==6,"Every icon is asked for once");
    require(!rig.reader.thumb(handle(5)).view,"Nothing of the minimized one");
    // The chosen tile becomes a window.
    rig.wishes={wish(1,60,1)};
    rig.wishes[0].id=77;
    rig.refresh();
    require(rig.reader.window(77).view!=nullptr,"The small picture fills in at once");
    for(int i=0;i<4;++i)rig.refresh();
    const auto p=rig.reader.window(77);
    require(!p.stale && read(rig.card,p).width==900 && rig.desk->all[handle(1)].opened==1,"The capture of the tile went on");
}
void failures() {
    {
        Rig rig;
        for(int n=1;n<=5;++n)rig.desk->all[handle(n)].refused=n!=5;
        for(int n=1;n<=5;++n)rig.wishes.push_back(wish(n,30));
        rig.start();
        for(int i=0;i<300;++i)rig.refresh();
        require(rig.reader.window(1).why==Refusal::Failed && rig.shows(5,0x204060),"A refusal touches one window only");
        require(rig.desk->all[handle(1)].opened==3,"And is not tried for ever");
    }
    {
        Rig rig;
        for(int n=1;n<=4;++n) {rig.desk->all[handle(n)].broken=true;rig.wishes.push_back(wish(n,30));}
        rig.start();
        for(int i=0;i<20;++i)rig.refresh();
        require(rig.desk->order.size()>=3 && rig.reader.window(4).why==Refusal::Failed,"Three failures in a row end it");
        require(!rig.capture.start(rig.card.id,rig.desk,false),"Dead");
        rig.capture.stop();
        require(!rig.capture.start(rig.card.id,rig.desk,false),"For the whole session");
    }
    {
        // 2560 x 1440 needs 75 MB, so five fit into 400.
        Rig rig(true);
        for(int n=1;n<=6;++n) {auto& w=rig.desk->all[handle(n)];w.width=2560;w.height=1440;rig.wishes.push_back(wish(n,30));}
        rig.start();
        for(int i=0;i<40;++i)rig.refresh();
        require(rig.reader.window(5).view && rig.reader.window(6).why==Refusal::Memory && !rig.reader.window(6).view,"No room for the sixth");
        rig.desk->budget=440ull<<20;       // room for one of half the size
        for(int i=0;i<100;++i)rig.refresh();
        auto p=rig.reader.window(6);
        require(p.view && p.why==Refusal::None && p.width==2560 && read(rig.card,p).width==1280,"Half the size, and it says the true one");
        rig.desk->budget=400ull<<20;
        rig.wishes.pop_back();
        rig.wishes[0].perSecond=rig.wishes[1].perSecond=2;
        rig.refresh();
        rig.wishes.push_back(wish(6,30));
        for(int i=0;i<40;++i)rig.refresh();
        p=rig.reader.window(6);
        require(p.view && !p.stale && read(rig.card,p).width==2560,"A window out of view makes room");
        require(rig.reader.window(1).stale && rig.reader.window(1).view && !rig.reader.window(3).stale,"And keeps its last picture");
    }
}
// 900 x 500 is 1.8 MB: 9.6 MB as an open window, 5.1 MB at half the size,
// 6 MB while it is parked with its last picture.
void big(Rig& rig,int count) {
    for(int n=1;n<=count;++n) {auto& w=rig.desk->all[handle(n)];w.width=900;w.height=500;w.colour=0x102030u*unsigned(n);}
}
void grown() {
    // The chosen tile keeps its capture when it becomes a window. It asks for
    // its room all the same.
    for(const bool half:{true,false}) {
        Rig rig;
        big(rig,2);
        rig.desk->budget=9'600'000+(half?5'200'000:1'000'000);
        rig.wishes={wish(2,30),tile(1,10,0)};
        rig.start();
        for(int i=0;i<40;++i)rig.refresh();
        require(rig.shows(2,0x204060) && rig.reader.thumb(handle(1)).view && rig.desk->all[handle(1)].open==1,"A window, and the chosen tile goes on");
        rig.wishes={wish(2,30),wish(1,60,1)};
        rig.wishes[1].id=77;
        for(int i=0;i<10;++i)rig.refresh();
        auto p=rig.reader.window(77);
        if(half) {
            require(p.why==Refusal::None && !p.stale && p.width==900 && read(rig.card,p).width==450 && rig.desk->all[handle(1)].opened==1,
                    "A tile that becomes a window gets half the size when that is all the room");
            continue;
        }
        require(p.why==Refusal::Memory && rig.desk->all[handle(1)].open==0 && !rig.reader.window(2).stale,"Or none, and its capture ends");
        rig.desk->budget=20'000'000;
        for(int i=0;i<100;++i)rig.refresh();
        p=rig.reader.window(77);
        require(p.why==Refusal::None && !p.stale && read(rig.card,p).width==900,"It comes back as soon as there is room");
    }
}
void sums() {
    {
        // A parked window keeps its last picture and both slots.
        Rig rig;
        big(rig,3);
        rig.desk->budget=22'000'000;
        rig.wishes={wish(1,30),wish(2,30)};
        rig.start();
        for(int i=0;i<40;++i)rig.refresh();
        require(rig.shows(1,0x102030) && rig.shows(2,0x204060),"Two fit");
        rig.wishes[0].perSecond=2;
        rig.refresh();
        rig.wishes.push_back(wish(3,30));
        for(int i=0;i<40;++i)rig.refresh();
        const auto p=rig.reader.window(3);
        require(rig.reader.window(1).stale && rig.reader.window(1).view && rig.desk->all[handle(1)].open==0,"The one out of view is parked");
        require(p.view && !p.stale && p.width==900 && read(rig.card,p).width==450,"What a parked window still holds counts: 6 + 9.6 + 9.6 MB are too much");
    }
    {
        // A minimized window in view keeps everything at its old size.
        Rig rig;
        big(rig,2);
        rig.desk->budget=19'000'000;
        rig.wishes={wish(1,30)};
        rig.start();
        for(int i=0;i<40;++i)rig.refresh();
        rig.desk->all[handle(1)].iconic=true;
        for(int i=0;i<20;++i)rig.refresh();
        require(rig.desk->all[handle(1)].open==1 && rig.reader.window(1).stale,"Minimized, its capture stays");
        rig.wishes.push_back(wish(2,30));
        for(int i=0;i<40;++i)rig.refresh();
        const auto p=rig.reader.window(2);
        require(p.view && !p.stale && p.width==900 && read(rig.card,p).width==450,"A minimized window counts with the size it had, not with 160 x 28");
    }
}
void threads() {
    // Two devices, real time, everything changes all the time.
    Card card(false);
    for(int round=0;round<6;++round) {
        auto desk=std::make_shared<FakeDesktop>();
        desk->realTime=true;
        for(int n=1;n<=6;++n)desk->all[handle(n)].colour=0x102030u*unsigned(n);
        WindowCapture capture;
        WindowCapture::Reader reader;
        capture.front(handle(2));
        require(capture.start(card.id,desk),"Start");
        unsigned shown=0;
        std::srand(unsigned(round));
        const double end=ms()+400+100*round;
        for(int frame=0;ms()<end;++frame) {
            const int n=1+std::rand()%6;
            if(frame%3==0)size(*desk,handle(n),40u+unsigned(std::rand()%200),40u+unsigned(std::rand()%200));
            desk->compose();
            Wish w[7];
            unsigned count=0;
            for(int k=1;k<=6;++k)if((frame/20+k)%4)w[count++]=k%3?wish(k,60,uint8_t(k%2)):tile(k);
            capture.wish(w,count);
            reader.update(capture,card.device.Get(),card.ctx.Get(),0);
            card.ctx->Flush();
            for(int k=1;k<=6;++k) {
                const auto p=reader.window(Id(k));
                if(!p.view || p.width<32)continue;
                ++shown;
                if(frame%10==0)require(filled(read(card,p),0x102030u*unsigned(k),3),"Every picture is whole and of the right window");
            }
            Sleep(3);
        }
        const double from=ms();
        capture.stop();
        require(ms()-from<600 && shown>50 && !capture.list(),"Stopped in the middle of the work");
        reader.update(capture,card.device.Get(),card.ctx.Get(),0);
        require(!reader.window(1).view && !reader.thumb(handle(3)).view,"Nothing private stays after the end");
        require(desk->sessions.empty(),"No capture stays open");
        if(!round)require(capture.start(card.id,desk),"It may start again");
    }
    // A call to Windows that does not come back.
    auto desk=std::make_shared<FakeDesktop>();
    desk->realTime=true;
    desk->all[handle(1)];
    WindowCapture capture;
    require(capture.start(card.id,desk),"Start");
    const auto w=wish(1,60);
    capture.wish(&w,1);
    for(int i=0;i<300 && desk->sessions.empty();++i)Sleep(5);
    desk->hang=true;
    for(int i=0;i<300 && !desk->hanging;++i)Sleep(5);
    require(desk->hanging,"The worker hangs");
    const double from=ms();
    capture.stop();
    const double took=ms()-from;
    std::printf("  Stop with a hanging call: %.0f ms\n",took);
    require(took<600,"At most 600 ms");
    require(!capture.start(card.id,desk),"Not again in this session");
    desk->hang=false;                      // the thread ends by itself
    for(int i=0;i<400 && desk.use_count()>1;++i)Sleep(5);
    require(desk.use_count()==1 && desk->sessions.empty(),"And cleans up when the call returns");
}
void text() {
    struct Row{const char* name;const wchar_t* text;bool colour;};
    const Row rows[]{{"Latin",L"Agjpqy \u00c5\u00c9\u011e notes.txt",false},{"Chinese",L"\u7a97\u53e3\u6d4b\u8bd5 \u6587\u6863",false},
                     {"Arabic",L"\u0646\u0627\u0641\u0630\u0629 \u0627\u0644\u0627\u062e\u062a\u0628\u0627\u0631",false},
                     {"Thai",L"\u0e2b\u0e19\u0e49\u0e32\u0e15\u0e48\u0e32\u0e07\u0e17\u0e35\u0e48\u0e1b\u0e39\u0e48",false},
                     {"Emoji",L"\U0001F600 \U0001F680 ok",true}};
    for(const float pixels:{16.f,48.f,96.f})for(const auto& row:rows) {
        feed::Bitmap b;
        require(feed::letters(row.text,pixels,3000,b),row.name);
        unsigned ink=0,edge=0,coloured=0;
        for(unsigned y=0;y<b.height;++y)for(unsigned x=0;x<b.width;++x) {
            const auto p=b.pixels[size_t(y)*b.width+x];
            if(!(p>>24))continue;
            ++ink;
            edge+=!x || !y || x+1==b.width || y+1==b.height;
            const int r=p>>16&255,g=p>>8&255,bl=p&255;
            coloured+=std::max({r,g,bl})-std::min({r,g,bl})>40;
        }
        require(ink>unsigned(pixels*pixels/4) && !edge,"Letters lie whole inside their picture");
        require((coloured>ink/20)==row.colour,"Smileys in colour, letters white");
        require(b.height>=unsigned(2*pixels) && b.height<=unsigned(2.6f*pixels),"Height of one line");
    }
    feed::Bitmap b,two;
    require(feed::letters(L"A very long title that will not fit into so little room",32,300,b) && b.width<=300,"Cut with dots");
    require(feed::letters(L"One\nTwo",32,300,two) && two.height>=b.height+40,"Two lines");
    require(!feed::letters(L"",32,300,b) && !feed::letters(L" \n",32,300,b),"Nothing to draw");
    require(feed::letters(std::wstring(5000,L'W')+L"\u0007\u202e",32,300,b),"Whatever a title contains");
    // White is premultiplied in linear light: half covered is 188, not 128.
    const uint32_t half=0x80808080,opaque=0xff3060c0;
    require((feed::finish(1,1,&half).pixels[0]&255)==188 && feed::finish(1,1,&opaque).pixels[0]==opaque,"Linear light");

    // Through the worker, as in the headset.
    Rig rig;
    rig.start();
    PaneText words;
    const auto get=[&](uint32_t key) {return words.get(rig.card.device.Get(),key);};
    words.ask(1,L"First",32,400);words.ask(2,L"Second, longer",32,400);
    require(!get(1).view,"Empty until ready");
    for(int i=0;i<4;++i)rig.refresh();
    const auto first=get(1),second=get(2);
    require(first.view && second.view && second.width>first.width && first.height==second.height,"Both are there");
    words.ask(1,L"First",32,400);
    for(int i=0;i<4;++i)rig.refresh();
    require(get(1).view==first.view,"The same text is not drawn again");
    words.ask(1,L"First, changed",32,400);
    rig.refresh();
    require(get(1).view==first.view,"The old picture stays, at most two a second");
    Sleep(520);
    get(1);
    for(int i=0;i<4;++i)rig.refresh();
    require(get(1).view && get(1).width>first.width,"Then the new one");
    words.clear();
    require(!get(1).view && !get(2).view,"Cleared");
}

// ------------------------------------------------------------- real windows

constexpr wchar_t className[]=L"GW2VRPaneCaptureTest";
constexpr UINT setColour=WM_APP+1,setSize=WM_APP+2,setIconic=WM_APP+3,setAffinity=WM_APP+4,setMoving=WM_APP+5;
constexpr uint32_t blue=0x2050a0,green=0x20a050; // 0xRRGGBB
LRESULT CALLBACK windowProc(HWND h,UINT m,WPARAM w,LPARAM l) {
    static uint32_t colour=blue;
    switch(m) {
    case WM_PAINT: {
        PAINTSTRUCT p;
        const HDC dc=BeginPaint(h,&p);
        RECT all;GetClientRect(h,&all);
        const auto fill=[&](RECT r,uint32_t c) {const HBRUSH b=CreateSolidBrush(RGB(c>>16,c>>8&255,c&255));FillRect(dc,&r,b);DeleteObject(b);};
        fill(all,colour);
        fill({40,30,41,31},0xff00ff);      // one pixel to find the place again
        EndPaint(h,&p);
        return 0;}
    case WM_ERASEBKGND:return 1;
    case WM_TIMER:colour^=0x010101;InvalidateRect(h,nullptr,FALSE);return 0;
    case setColour:colour=uint32_t(w);InvalidateRect(h,nullptr,FALSE);return 0;
    case setSize:SetWindowPos(h,nullptr,0,0,int(w),int(l),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);return 0;
    case setIconic:
        ShowWindow(h,w?SW_SHOWMINNOACTIVE:SW_SHOWNOACTIVATE);
        SetWindowPos(h,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
        return 0;
    case setAffinity:SetWindowDisplayAffinity(h,DWORD(w));return 0;
    case setMoving:if(w)SetTimer(h,1,UINT(w),nullptr);else KillTimer(h,1);return 0;
    case WM_DESTROY:PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(h,m,w,l);
}
int windowMain(bool maximized) {           // the other program
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // Red, with the left half open.
    std::vector<uint32_t> face(32*32);
    for(int i=0;i<32*32;++i)face[size_t(i)]=i%32<16?0u:0xffff0000u;
    const std::vector<uint8_t> none(32*4);
    ICONINFO info{TRUE,0,0,CreateBitmap(32,32,1,1,none.data()),CreateBitmap(32,32,1,32,face.data())};
    WNDCLASSW c{};
    c.lpfnWndProc=windowProc;c.hInstance=GetModuleHandleW(nullptr);c.lpszClassName=className;c.hIcon=CreateIconIndirect(&info);
    RegisterClassW(&c);
    const HWND h=CreateWindowExW(0,className,L"GW2VR test window",WS_OVERLAPPEDWINDOW|(maximized?WS_MAXIMIZE:0),
                                 60,60,maximized?CW_USEDEFAULT:820,560,nullptr,nullptr,c.hInstance,nullptr);
    if(!h)return 1;
    SetWindowPos(h,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    ShowWindow(h,maximized?SW_SHOWNA:SW_SHOWNOACTIVATE);
    SetWindowPos(h,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    MSG m;
    while(GetMessageW(&m,nullptr,0,0)>0) {TranslateMessage(&m);DispatchMessageW(&m);}
    return 0;
}
struct Program{                            // ends with this test, whatever happens
    HANDLE job{};
    PROCESS_INFORMATION process{};
    HWND window{};
    explicit Program(const wchar_t* kind) {
        wchar_t self[MAX_PATH],line[MAX_PATH+40];
        GetModuleFileNameW(nullptr,self,MAX_PATH);
        swprintf_s(line,L"\"%s\" %s",self,kind);
        job=CreateJobObjectW(nullptr,nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
        limit.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limit,sizeof limit);
        STARTUPINFOW start{sizeof start};
        require(CreateProcessW(self,line,nullptr,nullptr,FALSE,CREATE_SUSPENDED|CREATE_NO_WINDOW,nullptr,nullptr,&start,&process)!=FALSE,
                "Start the other program");
        AssignProcessToJobObject(job,process.hProcess);
        ResumeThread(process.hThread);
        for(int i=0;i<400 && !window;++i) {
            Sleep(10);
            for(HWND h=nullptr;(h=FindWindowExW(nullptr,h,className,nullptr))!=nullptr;) {
                DWORD pid=0;
                GetWindowThreadProcessId(h,&pid);
                if(pid==process.dwProcessId && IsWindowVisible(h))window=h;
            }
        }
    }
    Program(const Program&)=delete;
    ~Program() {CloseHandle(job);CloseHandle(process.hThread);CloseHandle(process.hProcess);}
    void tell(UINT m,WPARAM w=0,LPARAM l=0) const {PostMessageW(window,m,w,l);}
};
// Windows itself, but it knows no window except those of the test.
struct OnlyMine:feed::Desktop{
    std::shared_ptr<feed::Desktop> real=feed::windowsDesktop();
    std::vector<HWND> mine;
    bool begin(ID3D11Device* d) noexcept override {return real->begin(d);}
    void end() noexcept override {real->end();}
    std::vector<HWND> windows() override {return mine;}
    bool entry(HWND h,Entry& e) override {return real->entry(h,e);}
    feed::Bitmap icon(HWND h) override {return real->icon(h);}
    feed::State state(HWND h,DWORD p,DWORD t) noexcept override {return real->state(h,p,t);}
    std::unique_ptr<feed::Session> open(HWND h,bool& r) noexcept override {return real->open(h,r);}
};
Wish wish(HWND h,Id id,uint8_t perSecond=60) {
    Wish w;
    w.id=id;w.window=h;w.perSecond=perSecond;w.rank=uint8_t(id);
    w.tid=GetWindowThreadProcessId(h,&w.pid);
    return w;
}
POINT marker(const Shot& s) {
    for(unsigned y=0;y<s.height;++y)for(unsigned x=0;x<s.width;++x)if(s.at(x,y)==0xff00ff)return {LONG(x),LONG(y)};
    return {-1,-1};
}
POINT markerOnScreen(HWND h,const RECT& from) {POINT p{40,30};ClientToScreen(h,&p);return {p.x-from.left,p.y-from.top};}
RECT extended(HWND h) {RECT r{};DwmGetWindowAttribute(h,DWMWA_EXTENDED_FRAME_BOUNDS,&r,sizeof r);return r;}
bool real() {
    Card card(true);
    if(!card.hardware)return false;
    const HWND before=GetForegroundWindow();
    Program other(L"--window");
    if(!other.window)return false;
    auto desk=std::make_shared<OnlyMine>();
    desk->mine={other.window};
    WindowCapture capture;
    WindowCapture::Reader reader;
    require(capture.start(card.id,desk),"Start");
    const auto w=wish(other.window,1);
    capture.wish(&w,1);
    const auto until=[&](double limit,auto&& what) { // ms, or -1
        const double from=ms();
        while(ms()-from<limit) {
            reader.update(capture,card.device.Get(),card.ctx.Get(),0);
            card.ctx->Flush();
            if(what())return ms()-from;
            Sleep(4);
        }
        return -1.;
    };
    const auto alike=[](uint32_t a,uint32_t b) {
        for(int k=0;k<24;k+=8)if(std::abs(int(a>>k&255)-int(b>>k&255))>2)return false;
        return true;
    };
    const auto middle=[&](uint32_t colour) {
        const auto s=read(card,reader.window(1));
        return !s.p.empty() && alike(s.at(s.width/2,s.height/2),colour);
    };
    const double first=until(3000,[&] {return reader.window(1).view!=nullptr;});
    if(first<0 && reader.window(1).why==Refusal::Failed) {std::puts("  Windows gives no pictures here, skipped");return false;}
    std::printf("  First picture of a real window after %.0f ms, with thread, device and list\n",first);
    require(first>=0 && until(500,[&] {return middle(blue);})>=0,"A covered window at the bottom of the desktop");
    auto p=reader.window(1);
    RECT edge=extended(other.window);
    require(p.width==unsigned(edge.right-edge.left) && p.height==unsigned(edge.bottom-edge.top),"Cropped to what is visible");
    const auto at=marker(read(card,p)),screen=markerOnScreen(other.window,edge);
    require(at.x==screen.x && at.y==screen.y,"Picture and desktop agree to the pixel");
    require(until(1000,[&] {return capture.list() && !capture.list()->empty() && reader.icon(other.window).view;})>=0,"List and icon");
    const auto entry=capture.list()->front();
    require(entry.window==other.window && entry.title==L"GW2VR test window" && !entry.iconic && !entry.elevated && !entry.guarded &&
            std::abs(entry.aspect-float(p.width)/float(p.height))<.01f && entry.logicalWidth>300,"What the list says");
    const auto icon=read(card,reader.icon(other.window));
    require(icon.width==32 && !icon.p[5*32+4] && icon.p[5*32+24]==0xffff0000,"Its icon, with the open half");
    other.tell(setColour,green);
    const double change=until(1000,[&] {return middle(green);});
    other.tell(setSize,1000,700);
    const double grown=until(2000,[&] {p=reader.window(1);edge=extended(other.window);
        return edge.right-edge.left>900 && p.width==unsigned(edge.right-edge.left) && p.height==unsigned(edge.bottom-edge.top);});
    std::printf("  A change after %.0f ms, a new size after %.0f ms\n",change,grown);
    require(change>=0 && grown>=0 && until(500,[&] {return middle(green);})>=0,"Changes arrive");
    other.tell(setIconic,1);
    require(until(2000,[&] {return reader.window(1).stale && capture.list()->front().iconic;})>=0 && reader.window(1).view,"Minimized");
    other.tell(setColour,blue);
    other.tell(setIconic,0);
    require(until(2000,[&] {return !reader.window(1).stale && middle(blue);})>=0,"Restored");
    other.tell(setAffinity,WDA_MONITOR);
    require(until(2000,[&] {return reader.window(1).why==Refusal::NoPicture;})>=0,"Protected");
    other.tell(setAffinity,WDA_NONE);
    require(until(2000,[&] {return reader.window(1).why==Refusal::None && !reader.window(1).stale;})>=0,"And free again");
    // The tile of the same window.
    auto asTile=w;
    asTile.id=0;asTile.thumb=true;asTile.perSecond=0;
    capture.wish(&asTile,1);
    reader.forget(1);
    require(until(2000,[&] {return reader.thumb(other.window).view!=nullptr;})>=0,"Small picture");
    const auto tiny=read(card,reader.thumb(other.window));
    require(tiny.width<=640 && tiny.width>300 && alike(tiny.at(tiny.width/2,tiny.height/2),blue),"Of the right size and colour");
    capture.wish(&w,1);
    require(until(2000,[&] {return !reader.window(1).stale;})>=0,"A window again");
    PostMessageW(other.window,WM_CLOSE,0,0);
    require(until(2000,[&] {return reader.window(1).why==Refusal::Gone && capture.list()->empty();})>=0,"Closed");
    const double from=ms();
    capture.stop();
    std::printf("  Stop after %.0f ms\n",ms()-from);
    require(ms()-from<600,"Stop");
    require(GetForegroundWindow()!=other.window,"The test window never came to the front");
    if(before!=GetForegroundWindow())std::puts("  (somebody else changed the front window meanwhile)");
    return true;
}

// ------------------------------------------------------------------- gates

bool gameRuns() {
    const HANDLE all=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    PROCESSENTRY32W e{sizeof e};
    bool yes=false;
    if(Process32FirstW(all,&e))do yes=yes || !_wcsicmp(e.szExeFile,L"Gw2-64.exe");while(Process32NextW(all,&e));
    CloseHandle(all);
    return yes;
}
double idle() {LASTINPUTINFO i{sizeof i};GetLastInputInfo(&i);return (GetTickCount()-i.dwTime)/1000.;}
struct Cover{                              // like the game: whole screen, flip model, no WS_POPUP
    HWND window{};
    ComPtr<IDXGISwapChain1> chain;
    ComPtr<ID3D11RenderTargetView> target;
    const Card& card;
    int frames{};
    bool tearing{};
    explicit Cover(const Card& c):card(c) {
        WNDCLASSW k{};
        k.lpfnWndProc=DefWindowProcW;k.hInstance=GetModuleHandleW(nullptr);k.lpszClassName=L"GW2VRPaneCaptureCover";
        RegisterClassW(&k);
        const int w=GetSystemMetrics(SM_CXSCREEN),h=GetSystemMetrics(SM_CYSCREEN);
        // Swap chain first, then the final style. The other way round failed
        // here with DXGI_ERROR_INVALID_CALL.
        window=CreateWindowExW(0,k.lpszClassName,L"",WS_POPUP,0,0,w,h,nullptr,nullptr,k.hInstance,nullptr);
        ComPtr<IDXGIDevice> dx;ComPtr<IDXGIAdapter> adapter;ComPtr<IDXGIFactory2> factory;
        card.device.As(&dx);dx->GetAdapter(&adapter);adapter->GetParent(IID_PPV_ARGS(&factory));
        DXGI_SWAP_CHAIN_DESC1 d{};
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.SampleDesc.Count=1;d.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;d.BufferCount=3;
        d.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
        BOOL can=FALSE;
        ComPtr<IDXGIFactory5> five;
        tearing=SUCCEEDED(factory.As(&five)) && SUCCEEDED(five->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,&can,sizeof can)) && can;
        d.Flags=tearing?UINT(DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING):0;
        const HRESULT hr=factory->CreateSwapChainForHwnd(card.device.Get(),window,&d,nullptr,nullptr,&chain);
        SetWindowLongPtrW(window,GWL_STYLE,WS_CLIPSIBLINGS);
        SetWindowPos(window,HWND_TOPMOST,0,0,w,h,SWP_NOACTIVATE|SWP_SHOWWINDOW|SWP_FRAMECHANGED);
        RECT now{};
        GetClientRect(window,&now);
        std::printf("  Cover: %08lx, style %08lx, client %ld x %ld, tearing %s\n",hr,GetWindowLongW(window,GWL_STYLE),now.right,now.bottom,tearing?"yes":"no");
        require(SUCCEEDED(hr),"Cover");
    }
    ~Cover() {chain.Reset();DestroyWindow(window);}
    void present(bool sync) {
        MSG m;
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE))DispatchMessageW(&m);
        ComPtr<ID3D11Texture2D> back;ComPtr<ID3D11RenderTargetView> rt;
        chain->GetBuffer(0,IID_PPV_ARGS(&back));
        card.device->CreateRenderTargetView(back.Get(),nullptr,&rt);
        const float c[]{.1f,.1f+.02f*float(++frames&1),.12f,1};
        card.ctx->ClearRenderTargetView(rt.Get(),c);
        chain->Present(sync?1:0,!sync && tearing?DXGI_PRESENT_ALLOW_TEARING:0);
    }
};
int gates() {
    if(gameRuns()) {std::puts("Guild Wars 2 is running. Not now.");return 77;}
    for(int i=0;idle()<20;++i) {if(i>=240) {std::puts("Somebody is using the PC. Not now.");return 77;}Sleep(1000);}
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Card card(true),headset(true);
    if(!card.hardware)return 77;
    Program a(L"--window"),b(L"--window"),c(L"--window"),big(L"--maximized");
    if(!a.window || !b.window || !c.window || !big.window)return 77;

    std::puts("G8, maximized window:");
    {
        auto desk=feed::windowsDesktop();
        require(desk->begin(headset.device.Get()),"Capture");
        bool refused=false;
        auto s=desk->open(big.window,refused);
        require(s!=nullptr,"Capture of the maximized window");
        feed::Frame f;
        for(int i=0;i<200 && !s->newest(f);++i)Sleep(5);
        require(f.image!=nullptr,"Frame");
        D3D11_TEXTURE2D_DESC d{};
        f.image->GetDesc(&d);
        RECT r;GetWindowRect(big.window,&r);
        const RECT e=extended(big.window);
        std::printf("  %u dpi. Window %ld,%ld to %ld,%ld. Extended bounds %ld,%ld to %ld,%ld. Texture %u x %u. Content %u x %u\n",
                    GetDpiForWindow(big.window),r.left,r.top,r.right,r.bottom,e.left,e.top,e.right,e.bottom,d.Width,d.Height,f.width,f.height);
        ComPtr<ID3D11ShaderResourceView> view;
        ComPtr<ID3D11Texture2D> copy;
        d.MiscFlags=0;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.Usage=D3D11_USAGE_DEFAULT;d.CPUAccessFlags=0;
        require(SUCCEEDED(headset.device->CreateTexture2D(&d,nullptr,&copy)),"Copy");
        headset.ctx->CopyResource(copy.Get(),f.image);
        require(SUCCEEDED(headset.device->CreateShaderResourceView(copy.Get(),nullptr,&view)),"View");
        Picture p;p.view=view.Get();
        const auto at=marker(read(headset,p)),screen=markerOnScreen(big.window,e);
        std::printf("  Marker in the picture %ld,%ld. From the extended bounds %ld,%ld. %s\n",at.x,at.y,screen.x,screen.y,
                    at.x==screen.x && at.y==screen.y?"SAME":"DIFFERENT");
        s.reset();desk->end();
    }
    std::puts("G7, behind a whole-screen flip-model window without WS_POPUP:");
    auto desk=std::make_shared<OnlyMine>();
    desk->mine={a.window,b.window,c.window};
    Cover cover(card);
    WindowCapture capture;
    WindowCapture::Reader reader;
    std::map<Id,std::pair<int64_t,int>> seen;
    const auto play=[&](double time,bool sync,const char* what,unsigned windows) {
        seen.clear();
        std::vector<double> gaps;
        const double from=ms();
        double last=from;
        while(ms()-from<time) {
            cover.present(sync);
            const double now=ms();
            gaps.push_back(now-last);last=now;
            reader.update(capture,headset.device.Get(),headset.ctx.Get(),0);
            headset.ctx->Flush();
            for(Id i=1;i<=windows;++i) {const auto t=reader.window(i).time;if(t!=seen[i].first) {seen[i].first=t;++seen[i].second;}}
        }
        std::sort(gaps.begin(),gaps.end());
        std::printf("  %-34s cover %.0f per second, slowest of 100 %.1f ms, longest %.1f ms. Pictures per second:",what,
                    1000*double(gaps.size())/(last-from),gaps[gaps.size()*99/100],gaps.back());
        for(Id i=1;i<=windows;++i)std::printf(" %.0f",1000*seen[i].second/(last-from));
        std::puts("");
    };
    for(const auto* p:{&a,&b,&c})p->tell(setMoving,10);
    play(500,true,"(warming up)",0);
    play(3000,true,"No capture, waiting for the screen,",0);
    play(3000,false,"No capture, as fast as it can,",0);
    require(capture.start(headset.id,desk),"Start");
    const Wish w[]{wish(a.window,1),wish(b.window,2),wish(c.window,3)};
    capture.wish(w,1);
    play(700,true,"(starting)",1);
    play(3000,true,"One window, waiting,",1);
    play(3000,false,"One window, fast,",1);
    capture.wish(w,3);
    play(700,true,"(starting)",3);
    play(3000,true,"Three windows, waiting,",3);
    play(3000,false,"Three windows, fast,",3);
    for(const auto* p:{&a,&b,&c})p->tell(setMoving,0);
    play(300,true,"Three still windows,",3);
    std::vector<double> delays;
    for(int i=0;i<20;++i) {
        const uint32_t colour=i&1?blue:green;
        a.tell(setColour,colour);
        const double from=ms();
        while(ms()-from<1000) {
            cover.present(true);
            reader.update(capture,headset.device.Get(),headset.ctx.Get(),0);
            const auto s=read(headset,reader.window(1));
            if(!s.p.empty() && std::abs(int(s.at(s.width/2,s.height/2)>>8&255)-int(colour>>8&255))<3)break;
        }
        delays.push_back(ms()-from);
    }
    std::sort(delays.begin(),delays.end());
    std::printf("  One change of a still window: median %.0f ms, longest %.0f ms, %d of 20 came\n",delays[10],delays.back(),
                int(std::count_if(delays.begin(),delays.end(),[](double d) {return d<1000;})));
    capture.stop();
    {
        auto raw=feed::windowsDesktop();
        require(raw->begin(headset.device.Get()),"Capture");
        bool refused=false;
        auto s=raw->open(a.window,refused);
        require(s!=nullptr,"Capture");
        const RECT e=extended(a.window);
        std::printf("  Queue made anew, still window: next frame after (its age at that moment)");
        for(int i=0;i<10;++i) {
            for(double from=ms();ms()-from<120;)cover.present(true);
            s->resize(unsigned(e.right-e.left),unsigned(e.bottom-e.top));
            feed::Frame f;
            const double from=ms();
            while(!s->newest(f) && ms()-from<1000) {cover.present(false);Sleep(1);}
            std::printf(" %.0f (%.0f)",ms()-from,f.image?from-double(f.time)/10000:-1.);
            s->release();
        }
        std::puts(" ms");
        s.reset();raw->end();
    }
    return 0;
}
#include "PanePlayback.h"
} // namespace

int main(int argc,char** argv) {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    const std::string kind=argc>1?argv[1]:"";
    if(kind=="--window" || kind=="--maximized")return windowMain(kind=="--maximized");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if(kind=="--gates")return gates();
    if(kind=="--video")return playback::run();
    const double from=ms();
    const auto passed=[&](const char* what) {std::printf("PASS: %s (%.0f s)\n",what,(ms()-from)/1000);};
    rules();owners();recent();passed("which windows, in which order.");
    rates();passed("rates and budget.");
    nothingLost();sizes();pauses();passed("nothing lost, sizes, pauses.");
    tiles();failures();grown();sums();passed("small pictures, failures, memory.");
    threads();passed("threads, start and stop.");
    text();passed("text.");
    // --fakes: nothing of the real desktop, for a PC that somebody is using.
    if(kind=="--fakes")std::puts("SKIPPED: real window, not asked for.");
    else if(real())passed("a real window of our own.");
    else std::puts("SKIPPED: real window, no desktop or graphics card.");
    return 0;
}
