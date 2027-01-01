// Windows of the desktop in the real Session, in all three ways a pair is
// drawn: the map or a held scene, the world on the headset thread, and the
// world on its own thread. The headset and the windows are synthetic. No real
// window is looked at, no hook is set, no key is registered, and the mouse
// is never touched.
#include "Session.h"
#include "PanelSurface.h"
#include "ReferenceFrame.h"
#include "TestDevice.h"
#include "FakeXR.h"
#include "LabEyes.h"
#include "panes/PaneRoom.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <stdexcept>

using namespace vr;
using namespace vr::pane;
namespace {
void expect(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}
void step(const char* what) {
    static const auto began=GetTickCount64();
    std::printf("%6.1f s  %s\n",double(GetTickCount64()-began)*.001,what);
    std::fflush(stdout);
}

// ------------------------------------------------- a desktop made of numbers

HWND handle(int n) {return reinterpret_cast<HWND>(INT_PTR(0x7f000000+16*n));}
struct FakeDesktop:feed::Desktop{
    struct Shown final:feed::Session{
        FakeDesktop& desk;int n;uint32_t last{};double at{};
        Shown(FakeDesktop& d,int i):desk(d),n(i) {}
        bool newest(feed::Frame& f) noexcept override {
            const uint32_t colour=desk.colour[n];
            const double now=desk.now();
            if(colour==last && now-at<15)return false;
            last=colour;at=now;
            f={desk.image(colour),320,200,int64_t(now*10000)};
            return f.image!=nullptr;
        }
        void release() noexcept override {}
        bool resize(unsigned,unsigned) noexcept override {return true;}
    };
    static constexpr int most=3;
    std::atomic<uint32_t> colour[most]{0x20a0e0,0xc040c0,0x5060d0};
    std::atomic<bool> gone{};              // the first one was closed
    std::atomic<unsigned> slow{};          // ms that Windows takes for the list
    std::map<uint32_t,ComPtr<ID3D11Texture2D>> images;
    ComPtr<ID3D11Device> device;
    bool begin(ID3D11Device* d) noexcept override {device=d;return true;}
    void end() noexcept override {images.clear();device.Reset();}
    std::vector<HWND> windows() override {
        std::vector<HWND> all;
        if(const unsigned ms=slow)Sleep(ms);
        for(int i=gone?1:0;i<most;++i)all.push_back(handle(i));
        return all;
    }
    bool entry(HWND h,Entry& e) override {
        e.window=h;e.pid=e.tid=1;e.title=L"Window";e.aspect=1.6f;e.logicalWidth=1280;
        return true;
    }
    feed::Bitmap icon(HWND) override {return {};}
    feed::State state(HWND h,DWORD,DWORD) noexcept override {return {!(gone && h==handle(0)),false,false,320,200};}
    std::unique_ptr<feed::Session> open(HWND h,bool&) noexcept override {
        for(int i=0;i<most;++i)if(h==handle(i))return std::make_unique<Shown>(*this,i);
        return {};
    }
    ID3D11Texture2D* image(uint32_t c) noexcept {
        auto& t=images[c];
        if(!t && device) {
            const std::vector<uint32_t> p(320*200,0xff000000|c);
            D3D11_TEXTURE2D_DESC d{};
            d.Width=320;d.Height=200;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
            const D3D11_SUBRESOURCE_DATA data{p.data(),320*4,0};
            device->CreateTexture2D(&d,&data,&t);
        }
        return t.Get();
    }
};
std::shared_ptr<FakeDesktop> desktop;
std::atomic<unsigned> asked{};             // somebody wanted the desktop
std::shared_ptr<feed::Desktop> synthetic() {++asked;return desktop;}

// ------------------------------------------------------------- the pictures

struct Shot{unsigned w{},h{},serial{};int token{};std::vector<uint8_t> eye[2];
            const uint8_t* at(int e,int x,int y) const {return &eye[e][4*(size_t(y)*w+x)];}};
std::mutex shotLock;
Shot last;
std::atomic<bool> both{};                  // the notice and the cards in one eye
std::atomic<bool> watchBoth{};
bool near3(const uint8_t* p,uint32_t c,int within=14) {
    return std::abs(p[0]-int(c>>16&255))<=within && std::abs(p[1]-int(c>>8&255))<=within && std::abs(p[2]-int(c&255))<=within;
}
bool amber(const uint8_t* p) {return p[0]>p[2]+60;}
// The sign and its spinner fill 18 to 22 pixels here, by the spinner's angle.
// Without the notice there are none.
constexpr unsigned amberLeast=8;
void look(unsigned eye,const uint8_t* p,unsigned w,unsigned h,unsigned pitch) noexcept {
    std::vector<uint8_t> copy(size_t(w)*h*4);
    for(unsigned y=0;y<h;++y)std::memcpy(&copy[size_t(y)*w*4],p+size_t(y)*pitch,size_t(w)*4);
    if(watchBoth) {
        unsigned a=0,b=0;
        for(size_t i=0;i<copy.size();i+=4) {
            a+=amber(&copy[i]);
            for(const auto& c:desktop->colour)b+=near3(&copy[i],c);
        }
        if(a>amberLeast && b>20)both=true;
    }
    std::lock_guard guard(shotLock);
    last.w=w;last.h=h;last.token=fake::currentToken();
    last.eye[eye&1]=std::move(copy);
    if(eye)++last.serial;
}
Shot shot() {std::lock_guard guard(shotLock);return last;}

struct Spot{unsigned count{};float x{},y{},left{1e9f},right{-1},top{1e9f},low{-1};
            float midX() const {return .5f*(left+right);}float midY() const {return .5f*(top+low);}};
Spot find(const Shot& s,int eye,uint32_t colour) {
    Spot f;
    for(unsigned y=0;y<s.h;++y)for(unsigned x=0;x<s.w;++x)if(near3(s.at(eye,x,y),colour)) {
        ++f.count;f.x+=x;f.y+=y;
        f.left=std::min(f.left,float(x));f.right=std::max(f.right,float(x));
        f.top=std::min(f.top,float(y));f.low=std::max(f.low,float(y));
    }
    if(f.count) {f.x/=f.count;f.y/=f.count;}
    return f;
}
uint32_t darker(uint32_t c,float by) {
    uint32_t out=0;
    for(int i=0;i<24;i+=8)out|=uint32_t(std::lround(float(c>>i&255)*by))<<i;
    return out;
}
// Both eyes side by side, for a person to look at after a failure.
void save(const Shot& s,const char* path) {
    if(FILE* f=nullptr;!fopen_s(&f,path,"wb") && f) {
        std::fprintf(f,"P6\n%u %u\n255\n",2*s.w,s.h);
        for(unsigned y=0;y<s.h;++y)for(int e=0;e<2;++e)for(unsigned x=0;x<s.w;++x)std::fwrite(s.at(e,x,y),1,3,f);
        std::fclose(f);
    }
}
// Where a point of the seat lies in the picture of one eye of FakeXR, with
// the head at rest or only nodding.
void project(const Shot& s,int eye,Point p,float nod,float& x,float& y) {
    const float left=std::tan(eye?-.74f:-.89f),right=std::tan(eye?.89f:.74f),up=std::tan(.80f),down=std::tan(-.76f);
    p.x-=eye?.032f:-.032f;
    const float c=std::cos(nod),n=std::sin(nod),ry=p.y*c-p.z*n,rz=p.z*c+p.y*n;
    x=(p.x/rz-left)/(right-left)*s.w-.5f;
    y=(up-ry/rz)/(up-down)*s.h-.5f;
}

// ------------------------------------------------------------ the game side

std::atomic<bool> freeHand{},holding{};
std::atomic<float> handYaw{},handPitch{};
std::atomic<Id> heldId{};
std::atomic<unsigned> hands{},parks{};
bool hand(Hand& h) noexcept {
    ++hands;
    h={};
    if(!freeHand)return true;
    h.zone=Zone::Free;h.serial=1;
    h.startYaw=handYaw;h.startPitch=handPitch;
    // The direction is given as travel, so that it can change at any time.
    constexpr double per=Limits::perPixel*HudPlacement::rad;
    h.startYaw=0;h.startPitch=0;
    h.y=-double(handPitch)/per;
    h.x=0;
    if(holding) {h.held=heldId;h.part=Part::Bar;}
    return true;
}
bool park() noexcept {++parks;return true;}

std::vector<uint8_t> compile(const char* text,const char* profile) {
    ComPtr<ID3DBlob> code,errors;
    expect(SUCCEEDED(D3DCompile(text,std::strlen(text),nullptr,nullptr,nullptr,"main",profile,D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&errors)),
           "The scene of the test did not compile");
    const auto* p=static_cast<const uint8_t*>(code->GetBufferPointer());
    return {p,p+code->GetBufferSize()};
}
// One dark blue wall two metres ahead. wide: it goes on far beyond the view
// of the game's camera, as a world does that was drawn before.
std::atomic<bool> wide{};
std::shared_ptr<CapturedBatch> wall(Lens lens,unsigned sequence) {
    auto packet=std::make_shared<CapturedBatch>();
    packet->sequence=sequence;
    packet->camera={};
    packet->camera.front[2]=1;packet->camera.up[1]=1;packet->camera.position[1]=1.65f;
    packet->camera.fov=2*std::atan(lens.tanY);packet->camera.aspect=lens.tanX/lens.tanY;
    packet->avatar={{0.f,0.f,.85f},true};
    auto& s=packet->draws.emplace_back();
    s.vs=std::make_shared<Program>();
    s.vs->code=compile("cbuffer C:register(b0){row_major float4x4 m;}struct V{float4 p:SV_Position;float2 uv:TEXCOORD0;};"
        "V main(float3 p:POSITION,float2 uv:TEXCOORD0){V v;v.p=mul(float4(p,1),m);v.uv=uv;return v;}","vs_5_0");
    const auto src=ClipSource::perspective(lens,1,.1f,100.f);
    const float matrix[16]{1/lens.tanX,0,0,0, 0,1/lens.tanY,0,0, 0,0,src.zScale,1, 0,0,src.zBias,0};
    const auto bytes=[](const void* p,size_t n) {const auto* b=static_cast<const uint8_t*>(p);return std::vector<uint8_t>(b,b+n);};
    s.cb=bytes(matrix,sizeof matrix);
    s.layout={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0},{"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,12}};
    const float x=wide?14.f:1.4f;
    const float v[][5]{{-x,.8f,2,0,0},{x,.8f,2,1,0},{-x,-.8f,2,0,1},{x,-.8f,2,1,1}};
    s.stride=sizeof v[0];s.vb=bytes(v,sizeof v);s.indices={0,1,2,2,1,3};
    packet->mesh.parts.push_back({0,src});
    auto& m=*(s.material=std::make_shared<Material>());
    m.program=std::make_shared<PixelProgram>();
    m.program->code=compile("Texture2D<float4> t:register(t0);SamplerState s:register(s0);"
        "float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target{return t.Sample(s,uv);}","ps_5_0");
    m.program->textures=m.program->samplers=1;
    auto& image=*(m.textures[0]=std::make_shared<TransientImage>());
    image.format=DXGI_FORMAT_R8G8B8A8_UNORM;image.w=16;image.h=1;image.pitch=64;
    for(int x=0;x<16;++x)image.pixels.insert(image.pixels.end(),{20,uint8_t(x%2?60:30),70,255});
    auto& a=m.samplers[0];
    a.AddressU=a.AddressV=a.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;a.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
    a.ComparisonFunc=D3D11_COMPARISON_NEVER;a.MaxAnisotropy=1;a.MaxLOD=D3D11_FLOAT32_MAX;
    packet->time=GetTickCount64();
    return packet;
}

enum class Way{Stage,Direct,Thread,Depth};
constexpr const char* names[]{"map and waiting","world on the headset thread","world on its own thread"};
struct Rig{
    ID3D11Device* device;ID3D11DeviceContext* ctx;
    LUID id{};
    Way way;
    ReferenceFrame frame;
    ComPtr<ID3D11Texture2D> picture,painting;
    ViewMotion sheetMotion{};
    float pointerX=-1,pointerY=-1;
    void paint(PanelLayers stack) {
        D3D11_TEXTURE2D_DESC d{};picture->GetDesc(&d);
        d.Height*=unsigned(stack);
        d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        const std::vector<uint32_t> blue(size_t(d.Width)*d.Height,0xff102040u);
        const D3D11_SUBRESOURCE_DATA data{blue.data(),d.Width*4,0};
        check(device->CreateTexture2D(&d,&data,painting.ReleaseAndGetAddressOf()),"Test painting");
        sheetMotion.layers=stack;
        sheetMotion.panelAtlas=painting.Get();
    }
    Settings s;
    Session xr;
    bool playing=true;                     // the game delivers frames
    Rig(ID3D11Device* d,ID3D11DeviceContext* c,Way w,bool panes,bool threadedTheater=false,bool alpha=true):device(d),ctx(c),way(w) {
        id=adapterId(d);
        fake::reset(id);
        fake::offerAlpha(alpha);
        fake::observePixels(look);
        fake::refreshEvery(12);
        fake::setHead({});
        desktop=std::make_shared<FakeDesktop>();
        asked=0;hands=parks=0;freeHand=holding=false;both=false;
        PaneRoom::testDesktop=&synthetic;
        PaneRoom::testFailure=false;
        hub.hand.open(&hand);hub.park.open(&park);
        s.staticSource=s.immersive=true;
        s.hud=s.cursor=s.gameHud=s.worldLabels=s.surround=false;s.worldCursor=true;
        s.keyboardAuto=false;
        s.panes=panes;
        s.keys[size_t(KeyAction::Windows)]={}; // or it would be registered with Windows
        s.headThread=way==Way::Thread;
        if(way==Way::Depth) {
            s.mode=unsigned(vr::Mode::Depth);
            s.headThread=threadedTheater;
            if(threadedTheater)fake::display(fake::Display::Visible);
            s.hud=s.cursor=true;
            xr.selectGeometry(false);
            xr.start(id,s);
            until([&]{return xr.capturing();},"The theater did not start");
            return;
        }
        if(way==Way::Stage) {
            D3D11_TEXTURE2D_DESC t{};
            t.Width=640;t.Height=360;t.ArraySize=t.MipLevels=t.SampleDesc.Count=1;
            t.Format=DXGI_FORMAT_R8G8B8A8_UNORM;t.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
            const std::vector<uint32_t> blue(640*360,0xff402010u);
            const D3D11_SUBRESOURCE_DATA data{blue.data(),640*4,0};
            check(device->CreateTexture2D(&t,&data,&picture),"Game picture");
            xr.selectGeometry(true);
            xr.start(id,s);
            until([&]{return xr.status().stagePairs>5;},"True VR never showed the game");
            pause(500);
            return;
        }
        frame.init(device,ctx);
        lab::mapThrough=consumedBatch=importedBatch=0;lab::mapPauseTime=0;
        lab::failed=0;lab::shown=0;
        lab::panorama=lab::liveFront=lab::followPosition=lab::shadowScenery=false;
        lab::show=lab::continuous=lab::rememberTurns=lab::followAvatar=true;
        lab::staleAfterMs=600000;
        lab::retired=lab::discard=false;
        xr.start(id,s);
        xr.selectGeometry(true);
        until([&]{return xr.capturing();},"The session did not start");
        until([&]{return frame.submit(ctx,xr.bridge);},"The world was not received");
        for(unsigned i=1;i<=2;++i) {
            publishBatch(wall(frame.sample().info.lens,i));
            until([&]{return consumedBatch==i && lab::shown==i && xr.status().projected;},"The scene was not shown");
        }
        expect(xr.status().head.active==s.headThread,"The wrong renderer runs");
        pause(700);                        // the opening room fades away
    }
    ~Rig() {
        xr.requestStop();xr.join();
        fake::observePixels(nullptr);
        hub.hand.shut(500);hub.park.shut(500);
        PaneRoom::testDesktop=nullptr;
    }
    void play() {
        if(playing) {
            hub.lease.game=GetTickCount64();
            if(way==Way::Stage && xr.capturing()) {
                xr.bridge.publish(picture.Get(),pointerX,pointerY,DeskDrag::Disabled,false,{},sheetMotion,
                    panelFor(sheetMotion.layers,GamePanel::Ordinary));
                ctx->Flush();
            }
        }
        Sleep(4);
    }
    template<class Ready> void until(Ready ready,const char* why,unsigned ms=20000) {
        const auto end=GetTickCount64()+ms;
        while(!ready()) {
            const auto now=xr.status();
            if(now.error)throw std::runtime_error(now.message);
            expect(!lab::failed,"The scene of the test could not be prepared");
            if(GetTickCount64()>=end)
                std::printf("          windows on %d, failed %d %s, awake %d, message %s\n",now.panes.on,now.panes.failed,
                            now.panes.reason?now.panes.reason:"",hub.awake.load(),now.message.c_str());
            expect(fake::valid() && GetTickCount64()<end,why);
            play();
        }
    }
    void pause(unsigned ms) {
        const auto end=GetTickCount64()+ms;
        until([&]{return GetTickCount64()>=end;},"Clock",ms+20000);
    }
    Shot settled(int pairs=4) {
        const auto from=shot().serial;
        until([&]{return shot().serial>=from+pairs;},"The headset stopped");
        return shot();
    }
    pane::Scene scene() {pane::Scene sc;hub.scene.load(sc);return sc;}
    const Item* window(const pane::Scene& sc) {
        for(unsigned i=0;i<sc.count;++i)if(sc.items[i].whole==Part::Content)return &sc.items[i];
        return nullptr;
    }
    void cards() {
        until([&]{return hub.awake.load();},"The windows never got ready");
        hub.panelAsked=true;
        until([&]{return hub.panel.load();},"The key opened nothing");
        const auto end=GetTickCount64()+8000;
        until([&]{
            const auto s=shot();
            if(GetTickCount64()>end) {
                save(s,"cards.ppm");
                const auto sc=scene();
                const auto p=xr.status().panes;
                std::printf("on %d, failed %d %s, awake %d, pinned %d, panel %d, %u items, %u asked, eye pixels %u %u\n",p.on,p.failed,
                            p.reason?p.reason:"",hub.awake.load(),hub.pinned.load(),hub.panel.load(),sc.count,asked.load(),
                            find(s,0,desktop->colour[0]).count,find(s,1,desktop->colour[0]).count);
                expect(false,"The cards never reached both eyes");
            }
            return s.w && find(s,0,desktop->colour[0]).count>60 && find(s,1,desktop->colour[0]).count>60;
        },"The cards never reached both eyes");
        expect(hub.pinned && hub.live && hub.awake,"The board does not know the open row");
    }
    void send(Event e) {e.time=GetTickCount64();expect(hub.play.events.push(e),"Full");}
    void openFirst() {
        cards();
        Event e;e.kind=Event::Kind::Choose;send(e);
        until([&]{return !hub.panel && xr.status().panes.open==1;},"Choosing opened nothing");
        pause(400);                        // the row fades away
        until([&]{return find(shot(),0,desktop->colour[0]).count>400;},"The window never became a picture");
        settled();
    }
};

// -------------------------------------------------------------------- tests

void quiet() {
    expect(!deskThread && !hub.enabled && !hub.awake && !hub.live && !hub.roomEye && !hub.panel && !hub.under && !hub.homeChord && !hub.game,
           "Something of the windows is still there");
    expect(InputThread::altTab()==AltTab::Off && !hub.keysPrimed && !hub.homeKey,"The keyboard is still in use");
}
// Nothing starts without the setting. With it and nothing open, every pixel
// is the same.
void off(ID3D11Device* device,ID3D11DeviceContext* ctx,Way way,bool plainOnly=false) {
    std::vector<uint8_t> plain[2];
    for(const bool on:{false,true}) {
        if(on && plainOnly)break;
        Rig r(device,ctx,way,on);
        if(on)r.until([&]{return r.xr.status().panes.on && hub.awake;},"The windows never got ready");
        fake::setHead({.12f,-.1f});
        r.pause(300);
        const auto s=r.settled();
        if(!on) {
            expect(!asked && !hands && !parks,"Something looked for windows or the mouse without the setting");
            quiet();
            // Even the key and a stray wish do nothing.
            hub.panelAsked=true;
            r.pause(200);
            expect(!asked && !r.xr.status().panes.on,"A key woke the feature");
            hub.panelAsked=false;
            for(int e=0;e<2;++e)plain[e]=s.eye[e];
            uint64_t sum[2]{14695981039346656037ull,14695981039346656037ull};
            for(int e=0;e<2;++e)for(const auto b:plain[e])sum[e]=(sum[e]^b)*1099511628211ull;
            std::printf("          %s: %016llx %016llx\n",names[int(way)],sum[0],sum[1]);
        } else {
            expect(!asked && !hub.live,"The desktop was looked at before anything was opened");
            expect(plain[0]==s.eye[0] && plain[1]==s.eye[1],"An empty room changed the picture");
        }
    }
    quiet();
}

void checkPlace(const Shot& s,const Pane& pane,uint32_t colour,float nod,const char* why) {
    for(int e=0;e<2;++e) {
        const auto f=find(s,e,colour);
        float l=0,r=0,t=0,b=0,x,y;
        project(s,e,pane.point(0,.5f),nod,l,y);project(s,e,pane.point(1,.5f),nod,r,y);
        project(s,e,pane.point(.5f,0),nod,x,t);project(s,e,pane.point(.5f,1),nod,x,b);
        if(!(f.count>200 && std::abs(f.left-l)<5 && std::abs(f.right-r)<5 && std::abs(f.top-t)<6 && std::abs(f.low-b)<6)) {
            std::printf("eye %d: seen %.1f..%.1f, %.1f..%.1f, expected %.1f..%.1f, %.1f..%.1f, %u pixels\n",
                        e,f.left,f.right,f.top,f.low,l,r,t,b,f.count);
            expect(false,why);
        }
    }
}
// Reddish and new since the picture before, around one direction.
void checkRing(const Shot& with,const Shot& without,Point at,float nod,const char* why) {
    for(int e=0;e<2;++e) {
        float x,y;
        project(with,e,at,nod,x,y);
        float sx=0,sy=0,n=0;
        const int reach=int(with.h*.055f);
        for(int j=int(y)-reach;j<=int(y)+reach;++j)for(int i=int(x)-reach;i<=int(x)+reach;++i) {
            if(i<0 || j<0 || i>=int(with.w) || j>=int(with.h))continue;
            const auto *a=with.at(e,i,j),*b=without.at(e,i,j);
            const int more=a[0]-b[0];
            if(more>40 && a[0]>a[1]+50 && a[0]>a[2]+50) {sx+=i;sy+=j;++n;}
        }
        if(!(n>6 && std::abs(sx/n-x)<4 && std::abs(sy/n-y)<6)) {
            std::printf("eye %d: %.0f red pixels around %.1f %.1f, expected %.1f %.1f\n",e,n,n?sx/n:0,n?sy/n:0,x,y);
            expect(false,why);
        }
    }
}
unsigned opening(const Shot& s,int eye) {
    unsigned n=0;
    for(unsigned y=0;y<s.h;++y)for(unsigned x=0;x<s.w;++x)n+=s.at(eye,x,y)[3]<20;
    return n;
}

// The row, a window, the red pointer and the keyboard opening.
void places(ID3D11Device* device,ID3D11DeviceContext* ctx,Way way) {
    Rig r(device,ctx,way,true);
    r.cards();
    r.pause(500);
    {
        const auto sc=r.scene();
        const auto s=r.settled();
        const Item* first=nullptr;
        for(unsigned i=0;i<sc.count;++i)if(sc.items[i].id==1 && sc.items[i].whole==Part::Tile)first=&sc.items[i];
        expect(first && sc.panel && sc.pinned && sc.items[sc.count-1].whole==Part::Panel,"The row is not in the scene");
        checkPlace(s,first->place,desktop->colour[0],0,"The first card is not where the pointer finds it");
        const uint32_t second=darker(desktop->colour[1],look::dimmed);
        if(!(find(s,0,second).count>60 && find(s,1,second).count>60)) {save(s,"second.ppm");expect(false,"The second card is missing");}
    }
    Event e;e.kind=Event::Kind::Close;
    r.send(e);r.send(e);                   // the second one has nothing to close
    r.until([&]{return !hub.panel && !hub.live;},"The row did not close");
    r.pause(300);
    const auto empty=r.settled();
    expect(find(empty,0,desktop->colour[0]).count<5,"The row stayed");
    r.openFirst();
    auto sc=r.scene();
    const auto* w=r.window(sc);
    expect(w!=nullptr,"No window in the scene");
    auto s=r.settled();
    checkPlace(s,w->place,desktop->colour[0],0,"The window is not at its place in both eyes");
    // Beside the game's rectangle the pointer is red.
    handYaw=0;handPitch=.52f;freeHand=true;
    r.pause(400);
    const auto red=r.settled();
    sc=r.scene();
    float u,v;
    const Sight up{{},0,handPitch};
    expect(sc.ringSeen && std::abs(sc.ringPitch-handPitch)<.002f && !onSheet(sc,up,u,v),"The ring is somewhere else");
    checkRing(red,s,along(up,HudPlacement::distance),0,"The red ring is not at one place in both eyes");
    // On the window it lies on the window.
    handPitch=w->place.pitch();
    r.pause(400);
    {
        const auto on=r.settled();
        for(int eye=0;eye<2;++eye) {
            const auto f=find(on,eye,desktop->colour[0]),before=find(s,eye,desktop->colour[0]);
            expect(f.count<before.count-10 && f.count>before.count/2,"No pointer on the window");
        }
        expect(hit(r.scene(),{{},0,handPitch}).part==Part::Content,"The pointer does not hit the window");
    }
    // Down over the opening for the keyboard: the ring, and then the window
    // itself, stay whole.
    constexpr float nod=-.45f;
    r.s.keyboard=true;r.xr.configure(r.s);
    freeHand=false;
    fake::setHead({0,nod});
    r.pause(400);
    const auto hole=r.settled();
    if(!opening(hole,0))std::puts("          the fake headset shows no opening");
    expect(opening(hole,0)>200 && opening(hole,1)>200,"No opening for the keyboard");
    handPitch=-std::atan2(.42f,.42f);freeHand=true;
    r.pause(400);
    {
        const auto over=r.settled();
        for(int eye=0;eye<2;++eye) {
            unsigned solid=0;
            for(unsigned y=0;y<over.h;++y)for(unsigned x=0;x<over.w;++x)
                solid+=hole.at(eye,x,y)[3]<20 && over.at(eye,x,y)[3]>200;
            expect(solid>6,"The pointer sinks into the opening");
        }
    }
    // Take the bar and pull the window down.
    sc=r.scene();w=r.window(sc);
    const auto bar=w->place.point(.5f,1+Controls::down/w->place.height());
    float yaw,pitch;
    direction(bar,yaw,pitch);
    handPitch=pitch;
    r.pause(200);
    e={};e.kind=Event::Kind::Press;e.hit=hit(r.scene(),{{},0,pitch});e.yaw=0;e.pitch=pitch;
    expect(e.hit.part==Part::Bar,"The bar cannot be reached");
    heldId=e.hit.id;holding=true;r.send(e);
    r.pause(100);
    handPitch=-54*HudPlacement::rad;
    r.pause(600);
    e.kind=Event::Kind::Release;e.pitch=handPitch;holding=false;r.send(e);
    freeHand=false;
    r.pause(500);
    {
        const auto over=r.settled();
        sc=r.scene();w=r.window(sc);
        expect(w->place.pitch()<-.6f,"The window did not follow the bar");
        for(int eye=0;eye<2;++eye) {
            unsigned solid=0,broken=0;
            for(unsigned y=0;y<over.h;++y)for(unsigned x=0;x<over.w;++x) {
                const bool window=near3(over.at(eye,x,y),desktop->colour[0]);
                if(window && hole.at(eye,x,y)[3]<20)++solid;
                if(window && over.at(eye,x,y)[3]<250)++broken;
            }
            if(!(solid>100 && !broken)) {
                std::printf("eye %d: %u pixels of the window over the opening, %u broken\n",eye,solid,broken);
                save(over,"opening.ppm");save(hole,"hole.ppm");
                expect(false,"The opening cuts the window");
            }
        }
    }
    // The program ends.
    desktop->gone=true;
    r.until([&]{return !r.xr.status().panes.open;},"A closed program kept its window");
    r.settled();
    expect(r.xr.status().panes.opened==1 && !r.xr.status().panes.failed,"The counts are wrong");
}

// Real session and hand-off between all three game pictures. Exercise
// window hit testing without ever opening or reading a Windows desktop.
void paintings(ID3D11Device* device,ID3D11DeviceContext* ctx) {
    Rig r(device,ctx,Way::Stage,true);
    r.s.hudLift=.1f;
    r.xr.configure(r.s);
    r.pointerX=.43f;r.pointerY=.41f;
    const auto painted=[&](PanelLayers layers) {
        r.paint(layers);
        const auto hud=PanelSurface::hand(r.s.hudPlacement(640.f/360),layers,false);
        const auto target=hud.placed(r.pointerX,r.pointerY);
        r.until([&] {
            const auto s=r.scene();
            const auto p=s.sheet.point(r.pointerX,r.pointerY);
            return s.pointer && s.gold.valid && std::abs(s.gold.u-r.pointerX)<.0001f &&
                std::abs(s.gold.v-r.pointerY)<.0001f &&
                std::hypot(p.x-target.x,p.y-target.y,p.z-target.z)<.0002f;
        },"The game screen and the window hit test disagree");
        const auto eyes=r.settled(5);
        expect(r.xr.status().stage && eyes.w,"The panel went back to a quad");
        for(int e=0;e<2;++e) {
            float x,y;
            project(eyes,e,r.scene().sheet.point(r.pointerX,r.pointerY),0,x,y);
            unsigned warm=0;
            for(int j=int(y)-12;j<=int(y)+12;++j)for(int i=int(x)-12;i<=int(x)+12;++i)
                if(i>=0 && j>=0 && i<int(eyes.w) && j<int(eyes.h)) {
                    const auto* px=eyes.at(e,i,j);
                    warm+=px[0]>px[2]+30 && px[0]>px[1]+8;
                }
            expect(warm>=3,"The game screen did not get the gold tip in both eyes");
        }
    };
    for(auto l:{PanelLayers::Portrait,PanelLayers::StereoPortrait,PanelLayers::Loading,PanelLayers::Map})painted(l);
    r.openFirst();
    const auto s=r.scene();
    const auto* w=r.window(s);
    expect(w!=nullptr,"No window in front of the map");
    Sight ray;
    direction(w->place.point(.5f,.5f),ray.yaw,ray.pitch);
    expect(onSheet(s,ray,r.pointerX,r.pointerY),"The window is outside the map");
    for(auto l:{PanelLayers::Map,PanelLayers::Loading,PanelLayers::Portrait,PanelLayers::StereoPortrait}) {
        r.paint(l);
        r.settled(6);
        r.until([&] {
            const auto sc=r.scene();
            return sc.pointer && sc.gold.valid && std::abs(sc.gold.u-r.pointerX)<.0001f && hub.under &&
                hit(sc,sc.gold.sight).part==Part::Content;
        },"A game screen trapped the laser behind the window");
    }
    std::puts("PASS: The gold ray is on the map, loading screen and character select, and reaches a window over each.");
}
// An add-on window lies behind a window, in the picture and for a click.
void menus(ID3D11Device* device,ID3D11DeviceContext* ctx,Way way) {
    Rig r(device,ctx,way,true);
    constexpr uint32_t colour=0xd0d020;
    r.openFirst();
    const auto sc=r.scene();
    const auto* w=r.window(sc);
    // Around the middle of the window, a quarter as large.
    const auto p=w->place.point(.5f,.5f);
    Sight to;
    direction(p,to.yaw,to.pitch);
    float u=0,v=0;
    expect(onSheet(sc,to,u,v),"The window is beside the game's rectangle");
    // As wide as before behind the window, and far enough to the side to show.
    float side=0,ignored=0;
    Sight rim;
    direction(w->place.point(1.f,.5f),rim.yaw,rim.pitch);
    expect(onSheet(sc,rim,side,ignored),"The window's edge is beside the game's rectangle");
    const Box box{u-.05f,v-.05f,side+.08f,v+.05f};
    r.until([&]{
        auto* rt=r.xr.menus.begin(device,640,360);
        if(!rt)return false;
        const float clear[]{0,0,0,0},c[]{0xd0/255.f,0xd0/255.f,0x20/255.f,1};
        ctx->ClearRenderTargetView(rt,clear);
        ComPtr<ID3D11DeviceContext1> one;
        check(ctx->QueryInterface(IID_PPV_ARGS(&one)),"D3D 11.1");
        const D3D11_RECT area{LONG(box.u0*640),LONG(box.v0*360),LONG(box.u1*640),LONG(box.v1*360)};
        one->ClearView(rt,c,&area,1);
        const float bounds[]{box.u0,box.v0,box.u1,box.v1};
        r.xr.menus.end(ctx,bounds);
        ctx->Flush();
        return true;
    },"The add-on image is busy");
    const auto until=GetTickCount64()+1200;
    r.until([&]{
        Menus m;m.count=1;m.boxes[0]=box;m.time=GetTickCount64();
        hub.menus.store(m);
        return GetTickCount64()>=until;
    },"Clock");
    const auto s=r.settled(1);
    const auto now=r.scene();
    const auto h=hit(now,to);
    expect(!h.menu && h.part==Part::Content,"A click goes through the window to an add-on window behind it");
    // Beside the window the add-on window has its click.
    const auto open=now.sheet.point(side+.05f,v);
    Sight free;
    direction(open,free.yaw,free.pitch);
    expect(hit(now,free).menu && !hit(now,free),"An add-on window beside the window gets no click");
    Sight edge;
    direction(w->place.point(.05f,.5f),edge.yaw,edge.pitch);
    const auto beside=hit(now,edge);
    expect(!beside.menu && beside.part==Part::Content,"The rest of the window is not reachable");
    for(int e=0;e<2;++e) {
        const auto f=find(s,e,colour);
        float x,y;
        project(s,e,p,0,x,y);
        expect(near3(s.at(e,unsigned(x+.5f),unsigned(y+.5f)),desktop->colour[0]),"The add-on window covers the window");
        project(s,e,w->place.point(1.f,.5f),0,x,y);
        expect(f.count>40 && f.left>x-3,"The add-on window beside the window is missing, or in front of it");
        expect(find(s,e,desktop->colour[0]).count>200,"The window is gone");
    }
    hub.menuOpen=true;
    r.xr.menus.pointer(u,v);
    r.until([&]{
        const auto a=r.scene();
        return a.pointer && a.gold.valid && std::abs(a.gold.u-u)<.0001f && std::abs(a.gold.v-v)<.0001f &&
               hit(a,a.gold.sight).part==Part::Content && hub.under;
    },"The settings pointer never reached the Windows pane");
    const auto over=r.settled();
    for(int e=0;e<2;++e){
        const auto plain=find(s,e,desktop->colour[0]),aimed=find(over,e,desktop->colour[0]);
        expect(aimed.count<plain.count-8 && aimed.count>plain.count/2,"No pointer on the pane in front of Settings");
    }
    r.xr.menus.pointer(side+.05f,v);
    r.until([&]{
        Menus m;m.count=1;m.boxes[0]=box;m.time=GetTickCount64();
        hub.menus.store(m);
        const auto a=r.scene();
        return a.pointer && a.gold.valid && !hub.under && hit(a,a.gold.sight).menu;
    },"The same hand did not return to the exposed settings panel");
    // Settings must keep the same laser when desktop windows are switched
    // off. Compare both eyes to the actual legacy marker and to no marker.
    r.s.panes=false;
    r.xr.configure(r.s);
    r.until([&]{return !hub.enabled && !deskThread;},"Window input did not stop");
    r.xr.menus.pointer(-1,-1);
    const auto empty=r.settled(6);
    r.xr.menus.pointer(u,v);
    const auto laser=r.settled(6);
    r.s.worldCursor=false;
    r.xr.configure(r.s);
    const auto legacy=r.settled(6);
    for(int e=0;e<2;++e) {
        float x,y;
        project(empty,e,sc.sheet.point(u,v),0,x,y);
        int marked=0,white=0,duplicate=0;
        for(unsigned iy=0;iy<empty.h;++iy)for(unsigned ix=0;ix<empty.w;++ix) {
            if(std::abs(float(ix)-x)>20 || std::abs(float(iy)-y)>20 ||
               !near3(empty.at(e,ix,iy),colour)) continue;
            const auto* gold=laser.at(e,ix,iy);
            if(!near3(gold,colour))++marked;
            if(near3(legacy.at(e,ix,iy),0xffffff,28)) {
                ++white;
                if(near3(gold,0xffffff,28))++duplicate;
            }
        }
        if(marked<4 || white<4 || duplicate*3>=white)
            std::printf("Menu pointer eye %d, moved %d white %d duplicate %d at %.1f %.1f\n",e,marked,white,duplicate,x,y);
        expect(marked>=4 && white>=4 && duplicate*3<white,"Settings lost the laser or retained the white cursor with desktop windows off");
    }
    r.xr.menus.pointer(-1,-1);
    hub.menuOpen=false;
}

// Run an ordinary game packet, optional separated names and an add-on sheet
// through both D3D devices and the actual Depth session. The flat version
// carries a blue sentinel where the stereo version has no blue at all.
enum class RoomTest { Skip, Local, Windows, Opaque, Pointer };
void theater(ID3D11Device* device,ID3D11DeviceContext* ctx,bool orbit=false,bool threaded=false,RoomTest room=RoomTest::Skip) {
    Rig r(device,ctx,Way::Depth,room==RoomTest::Windows || room==RoomTest::Pointer,threaded,
          room!=RoomTest::Opaque && !(room==RoomTest::Pointer && threaded));
    constexpr unsigned width=640,height=360;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=width;desc.Height=height;desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
    desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    const auto texture=[&](DXGI_FORMAT format,const void* pixels){
        desc.Format=format;
        D3D11_SUBRESOURCE_DATA init{pixels,width*4,0};
        ComPtr<ID3D11Texture2D> t;
        check(device->CreateTexture2D(&desc,&init,&t),"Theater source");
        return t;
    };
    std::vector<unsigned> art(width*height,0xff181818u);
    const auto fill=[&](unsigned x,unsigned y,unsigned w,unsigned h,unsigned pixel){
        for(unsigned j=0;j<h;++j)std::fill_n(art.data()+(y+j)*width+x,w,pixel);
    };
    const auto world=texture(DXGI_FORMAT_R8G8B8A8_UNORM,art.data());
    fill(240,110,160,40,0xffff0000u);
    const auto desktopImage=texture(DXGI_FORMAT_R8G8B8A8_UNORM,art.data());
    std::fill(art.begin(),art.end(),0u);
    fill(240,120,58,20,0xff00ff00u);
    fill(342,120,58,20,0xffff00ffu);
    fill(260,278,120,26,0xff0000ffu);
    const auto separated=texture(DXGI_FORMAT_R8G8B8A8_UNORM,art.data());
    const auto depth=texture(DXGI_FORMAT_R32_FLOAT,std::vector<float>(width*height,.5f).data());
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11ShaderResourceView> linear;
    check(device->CreateRenderTargetView(world.Get(),nullptr,&target),"Theater world target");
    check(device->CreateShaderResourceView(depth.Get(),nullptr,&linear),"Theater depth view");
    good_render::Camera c{};
    c.fov=1.2f;c.aspect=float(width)/height;c.front[2]=c.up[1]=1;
    good_render::Moment m{};
    m.moment=good_render::MOMENT_WORLD_FINISHED;m.context=ctx;m.camera=&c;
    m.linear_depth=linear.Get();m.width=width;m.height=height;m.z_far=32;
    unsigned sequence=0;
    float mouseX=-1,mouseY=-1;
    bool modal=false;
    const auto submit=[&](bool split){
        ctx->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
        r.xr.bridge.onWorld(m);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ViewMotion motion{};
        if(split){
            auto hud=std::make_shared<HudFrame>();
            hud->width=width;hud->height=height;hud->time=GetTickCount64();
            hud->generation=r.xr.bridge.generation();hud->sequence=++sequence;
            hud->lens=r.xr.bridge.liveLens();hud->camera=c;
            hud->skills=SkillArea::fallback(width,height);
            hud->labels={{237,117,301,143,1.25f},{339,117,403,143,12.f}};
            hud->modal=modal;
            hud->coverage.resize((width/4)*(height/4));
            for(unsigned y=117;y<143;++y)for(unsigned x=237;x<403;++x)
                hud->coverage[(y/4)*(width/4)+x/4]=0x80;
            for(unsigned y=278;y<304;++y)for(unsigned x=260;x<380;++x)
                hud->coverage[(y/4)*(width/4)+x/4]=31;
            motion.hud={separated.Get(),hud};
        }
        r.xr.bridge.publish(desktopImage.Get(),mouseX,mouseY,DeskDrag::Disabled,false,{},motion);
        ctx->Flush();
    };
    const auto scene=[&](bool split,bool bar) {
        Shot seen;
        uint64_t next=0;
        r.until([&] {
            const auto now=GetTickCount64();
            if(now>=next){submit(split);next=now+24;}
            seen=shot();
            if(!r.xr.status().projected || !seen.w)return false;
            for(int i=0;i<2;++i){
                if((find(seen,i,0xff0000).count>20)!=bar ||
                   (find(seen,i,0x0000ff).count>20)==split ||
                   (find(seen,i,0x00ff00).count>20)!=split ||
                   (find(seen,i,0xff00ff).count>20)!=split)return false;
            }
            return true;
        },split?(bar?"No separate names and skills in the theater":"Hiding the HUD lost the names"):
                "Missing or double desktop fallback");
        return seen;
    };
    const auto shown=scene(true,true);
    if(room==RoomTest::Pointer) {
        r.openFirst();
        const auto first=r.scene();
        const auto* pane=r.window(first);
        expect(pane,"No window over the theater");
        const auto id=pane->id;
        Sight windowRay;
        direction(pane->place.point(.5f,.5f),windowRay.yaw,windowRay.pitch);
        expect(onSheet(first,windowRay,mouseX,mouseY),"No sheet behind the window");
        const auto frame=[&](bool split=true) {
            const auto after=shot().serial+5;
            r.until([&]{submit(split);return shot().serial>=after;},"No theater pairs during click");
            return r.scene();
        };
        for(bool orbitOn:{false,true}) {
            r.s.mode=unsigned(orbitOn?vr::Mode::DepthOrbit:vr::Mode::Depth);
            r.xr.configure(r.s);
            for(bool settings:{false,true}) {
                // The menu capture supplies no pixel when the hand is on
                // exposed game underneath a window rather than on Settings.
                hub.menuOpen=settings;
                r.xr.menus.pointer(-1,-1);
                const auto at=frame();
                const auto h=hit(at,at.gold.sight,false);
                expect(at.gold.valid && h.id==id && h.part==Part::Content,"Missed visible desktop surface");
                expect(at.pointer && underGold(at) && hub.under,"Settings outside the pointer disabled the visible window");
                for(int i=0;i<2;++i)
                    expect(find(shot(),i,desktop->colour[0]).count>400,"Missing desktop image under the pointer");
                expect(frame(false).pointer,"Dropping a HUD packet disabled the desktop hand");
            }
            r.s.worldCursor=false;r.xr.configure(r.s);
            const auto off=frame();
            expect(!off.pointer && !underGold(off) && !hub.under,"A hidden ray still owned a window");
            r.s.worldCursor=true;r.xr.configure(r.s);
            const auto back=frame();
            expect(back.pointer && underGold(back) && hub.under,"Restoring the ray did not restore window interaction");
            hub.menuOpen=false;
        }
        // Exercise the actual handoff through the headset queue. An
        // invalid handle can be refused without touching a desktop app.
        r.s.paneInput=false;r.xr.configure(r.s);
        const auto attempt=[&]() {
            const auto sc=frame();
            Event e;e.hit=hit(sc,sc.gold.sight,false);
            expect(e.hit.part==Part::Content && e.hit.id==id,"No synthetic target");
            e.yaw=sc.gold.sight.yaw;e.pitch=sc.gold.sight.pitch;
            e.kind=Event::Kind::Press;r.send(e);
            e.kind=Event::Kind::Release;r.send(e);
            frame();
        };
        attempt();
        expect(hub.contentPresses==1 && !hub.useRequests,"View-only window requested desktop access");
        r.s.paneInput=true;r.xr.configure(r.s);
        attempt();
        r.until([&]{submit(true);return hub.useRefused==1;},"Closed synthetic target was never reached");
        expect(hub.contentPresses==2 && hub.useRequests==1 && !hub.useAccepted,"Unexpected desktop click");
        return;
    }
    if(room!=RoomTest::Skip) {
        const auto frames=[&](bool split=true) {
            const auto mark=shot().serial;
            r.until([&]{submit(split);return shot().serial>=mark+5;},"Room view lost a pair");
            return shot();
        };
        const auto inspect=[&](const Shot& pic,bool open){
            expect(fake::lastFrame().alphaBlend==open,"OpenXR blend mode does not match the room button");
            for(int i=0;i<2;++i) {
                expect(pic.at(i,0,0)[3]==(open?0:255),"Eye surround has the wrong alpha");
                expect(pic.at(i,pic.w/2,pic.h/2)[3]==255,"Game centre became transparent");
            }
        };
        if(room==RoomTest::Opaque) {
            inspect(frames(),false);
            expect(!hub.roomEye && !r.scene().eye.valid() && !r.xr.status().passthrough,"Dead room button on opaque runtime");
            return;
        }
        r.until([&]{submit(true);return hub.roomEye && r.scene().eye.valid();},"No eye below the game");
        inspect(frames(),false);
        const auto click=[&](bool releaseInside){
            const auto sc=r.scene();
            const auto h=hit(sc,{{},sc.eye.yaw,sc.eye.pitch()});
            expect(h.part==Part::RoomEye,"Unreachable eye button");
            r.send({Event::Kind::Press,h});
            r.send({Event::Kind::Release,releaseInside?h:Hit{}});
        };
        click(false);inspect(frames(),false);
        click(true);const auto on=frames();inspect(on,true);
        for(int i=0;i<2;++i)for(unsigned c:{0xff0000u,0x00ff00u,0xff00ffu})
            expect(find(on,i,c).count==find(shown,i,c).count,"Room view damaged skills or labels");
        inspect(frames(false),true);
        r.s.depthLayout.curve=65;r.s.depthLayout.bulge=35;r.s.depthLayout.lift=.25f;
        r.s.mode=unsigned(vr::Mode::DepthOrbit);
        r.xr.configure(r.s);inspect(frames(),true);
        click(true);inspect(frames(),false);
        click(true);inspect(frames(),true);
        r.s.worldCursor=false;r.xr.configure(r.s);
        inspect(frames(),false);
        expect(!hub.roomEye,"No ray but camera control remains active");
        r.s.worldCursor=true;r.xr.configure(r.s);
        inspect(frames(),false);
        if(room==RoomTest::Local)expect(!hub.enabled && !hub.awake && !hub.live && !deskThread && !asked,
             "Room view started an Alt+Tab helper or requested desktop capture");
        return;
    }
    if(orbit){
        expect(!r.xr.status().orbitPicture.generation,"Depth issued a steering receipt");
        headSample.enable(true);
        using Mode=vr::Mode;
        const auto orient=[&](Mode mode,fake::Head pose,bool allowed) {
            r.s.mode=unsigned(mode);
            r.xr.configure(r.s);
            const int token=fake::setHead(pose);
            const auto mark=shot().serial;
            Shot seen;
            r.until([&]{
                submit(true);
                seen=shot();
                const auto status=r.xr.status();
                const auto h=headSample.read();
                const auto& pair=status.orbitPicture;
                return status.projected && status.stereo && !status.stage && status.worldReady &&
                       !status.headingActive && token==seen.token && seen.serial>=mark+5 &&
                       h.valid && std::abs(h.yaw-pose.yaw)<.002f && std::abs(h.pitch-pose.pitch)<.002f &&
                       (allowed?pair.current(GetTickCount64(),r.xr.bridge.generation()):!pair.generation);
            },allowed?"Fresh theater never granted the orbit camera":"Expected the camera to yield");
            return seen;
        };
        const fake::Head lean{.115f,-.025f,.008f,0,-.004f};
        const auto ordinary=orient(Mode::Depth,lean,false);
        const auto turning=orient(Mode::DepthOrbit,lean,true);
        for(int eye=0;eye<2;++eye) {
            expect(ordinary.eye[eye]==turning.eye[eye],"Changing the camera controller moved pixels in the fixed theater");
            const auto oldBar=find(shown,eye,0xff0000),bar=find(turning,eye,0xff0000);
            expect(oldBar.count>20 && bar.count>20 && std::abs(bar.x-oldBar.x)>5,"Head motion carried the theater along");
        }
        if(threaded) {
            fake::display(fake::Display::Focused);
            orient(Mode::DepthOrbit,lean,true);
        }
        fake::display(fake::Display::Visible);
        orient(Mode::DepthOrbit,{},false);
        const auto hiddenAt=fake::emptyFrames();
        fake::display(fake::Display::Hidden);
        r.until([&]{
            return fake::emptyFrames()>hiddenAt && !headSample.read().valid &&
                   !r.xr.status().orbitPicture.generation;
        },"Hidden headset retained an active theater");
        fake::display(fake::Display::Visible);
        orient(Mode::DepthOrbit,{},true);
        fake::display(fake::Display::Focused);
        orient(Mode::DepthOrbit,{},true);
        const auto pair=r.xr.status().orbitPicture;
        r.until([&]{return GetTickCount64()>pair.captured+300;},"Clock stalled");
        expect(!r.xr.status().orbitPicture.current(GetTickCount64(),r.xr.bridge.generation()),
               "Repeating the theater image renewed its capture time");
        orient(Mode::DepthOrbit,{},true);
        // The neutral angle follows the submitted surface. A lowered and
        // translated theater need not have its center on the horizon.
        const auto layout=r.s.depthLayout;
        r.s.depthLayout.down=20;r.s.depthLayout.lift=.20f;r.s.depthLayout.forward=.25f;
        orient(Mode::DepthOrbit,lean,true);
        const float angle=20*HudPlacement::rad;
        const float center=std::atan2(.20f-2*std::sin(angle),.25f+2*std::cos(angle));
        expect(std::abs(r.xr.status().orbitPicture.centerPitch-center)<.001f,
               "Controller missed the lowered screen center");
        r.s.depthLayout=layout;
        orient(Mode::Depth,{},false);
        headSample.enable(false);
        std::printf("Live Depth/Depth Orbit, head thread setting %u. Identical stereo eyes per mode, fresh source, dashboard, stalled camera, recovery and disarm passed.\n",unsigned(threaded));
        return;
    }
    const auto disparity=[](const Shot& pair,uint32_t colour){return find(pair,0,colour).x-find(pair,1,colour).x;};
    const float closeName=disparity(shown,0x00ff00),farName=disparity(shown,0xff00ff),bar=disparity(shown,0xff0000);
    std::printf("Theater disparity near %.2f, HUD %.2f, far %.2f pixels\n",closeName,bar,farName);
    expect(closeName>bar+1 && bar>farName+1,"Both depths collapsed onto the theater screen");
    // Compare the SAME two labels, without closing the theater, changing
    // the lens or moving the simulated head. Subtracting the two shifts
    // cancels the eye projection offsets. The skill bar must stay physical.
    const auto liveDepth=[&](float size,unsigned percent) {
        r.s.worldScale=size;
        r.s.depthLayout.stereoDepth=percent;
        r.xr.configure(r.s);
        const auto mark=shot().serial;
        r.until([&]{submit(true);return shot().serial>=mark+6;},"No live Depth Mode update");
        const auto pair=scene(true,true);
        const float gap=disparity(pair,0x00ff00)-disparity(pair,0xff00ff);
        const float hudShift=disparity(pair,0xff0000)-bar;
        std::printf("Live theater %.2fx %u%%, near-far %.2f pixels, HUD drift %.2f pixels\n",
                    size,percent,gap,hudShift);
        expect(std::abs(hudShift)<.51f,"Changing scene stereo moved the theater HUD");
        expect(std::abs(gap-(closeName-farName)*percent/(100.f*size))<1.1f,
               "Theater labels did not follow live stereo depth and world size");
        return gap;
    };
    const auto stronger=liveDepth(1,120);
    expect(stronger>closeName-farName+.5f,"Stereo depth did not increase in a running theater");
    liveDepth(2,120);
    liveDepth(1.2f,120);
    liveDepth(1,100);
    // Keep the same physical pixel as a modal opens and closes. The gold
    // ring must move in depth, not stay on the menu or adopt a label's z.
    // The game image is 16 m away. The magenta sample is at 12 m, within
    // half a pixel at this viewing distance and a good independent anchor.
    const auto ringAt=[&](float u,float v,bool split,uint32_t anchor) {
        mouseX=u;mouseY=v;
        const auto serial=shot().serial;
        r.until([&]{submit(split);return shot().serial>=serial+6;},"Theater cursor missed a transfer");
        const auto image=shot();
        float delta=0;
        for(int i=0;i<2;++i) {
            const auto ref=find(shown,i,anchor);
            float sum=0,total=0;
            for(int y=int(ref.y)-10;y<=int(ref.y)+10;++y)
                for(int x=int(ref.x)-13;x<=int(ref.x)+13;++x) {
                    if(unsigned(x)>=image.w || unsigned(y)>=image.h)continue;
                    const auto* p=image.at(i,x,y);
                    if(p[0]>120 && p[1]>60 && p[1]>p[2]+20) {sum+=x;++total;}
                }
            expect(total>=6,"Gold ring missing from a theater eye");
            delta+=(i?-1:1)*sum/total;
        }
        return delta;
    };
    const auto worldRing=ringAt(371.f/width,130.f/height,true,0xff00ff);
    modal=true;
    const auto dialogRing=ringAt(mouseX,mouseY,true,0xff00ff);
    modal=false;
    const auto restoredRing=ringAt(mouseX,mouseY,true,0xff00ff);
    const auto desktopRing=ringAt(mouseX,mouseY,false,0xff00ff);
    const auto skillRing=ringAt(.5f,291.f/height,true,0xff0000);
    std::printf("Depth ring world/dialog/world/desktop/skill %.2f %.2f %.2f %.2f %.2f px\n",
                worldRing,dialogRing,restoredRing,desktopRing,skillRing);
    expect(std::abs(worldRing-farName)<1.5f && std::abs(dialogRing-bar)<1.5f &&
           std::abs(restoredRing-worldRing)<1.f && std::abs(desktopRing-bar)<1.5f &&
           std::abs(skillRing-bar)<1.5f,"Depth ray failed a HUD or scene transition");
    mouseX=mouseY=-1;
    auto* menu=r.xr.menus.begin(device,width,height);
    expect(menu!=nullptr,"Theater menu not available");
    const float clear[4]{},aqua[]{0,1,1,1},bounds[]{.4f,.45f,.6f,.55f};
    ctx->ClearRenderTargetView(menu,clear);
    ComPtr<ID3D11DeviceContext1> one;
    check(ctx->QueryInterface(IID_PPV_ARGS(&one)),"Theater D3D 11.1");
    const D3D11_RECT area{256,162,384,198};
    one->ClearView(menu,aqua,&area,1);
    r.xr.menus.end(ctx,bounds);
    ctx->Flush();
    r.s.hud=false;r.s.depthLayout.curve=45;r.xr.configure(r.s);
    const auto hidden=scene(true,false);
    r.xr.menus.pointer(.5f,.5f);
    const auto markerAt=shot().serial;
    r.until([&]{submit(true);return shot().serial>=markerAt+5;},"The theater stopped updating");
    const auto marked=scene(true,false);
    for(int i=0;i<2;++i){
        const auto plain=find(hidden,i,0x00ffff),aimed=find(marked,i,0x00ffff);
        expect(plain.count>30 && aimed.count>plain.count/2 && aimed.count+4<plain.count,
               "The theater menu or its pointer vanished with the HUD");
    }
    r.xr.menus.pointer(-1,-1);
    r.s.hud=true;r.xr.configure(r.s);
    scene(false,false);
    scene(true,true);
}

// Lost focus: the notice, never together with the cards.
void notice(ID3D11Device* device,ID3D11DeviceContext* ctx) {
    const HWND window=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"",WS_POPUP,0,0,64,64,nullptr,nullptr,nullptr,nullptr);
    expect(window!=nullptr,"No test window");
    {
        Rig r(device,ctx,Way::Stage,true);
        const auto seen=[&] {
            const auto s=shot();
            unsigned n=0;
            for(size_t i=0;i<s.eye[1].size();i+=4)n+=amber(&s.eye[1][i]);
            return n>amberLeast;
        };
        r.cards();
        r.pause(300);
        watchBoth=true;
        r.xr.gameWindow(window);           // some other program has the foreground
        r.until([&]{return !hub.panel;},"The row stayed without focus");
        const auto end=GetTickCount64()+6000;
        r.until([&]{
            if(GetTickCount64()>end) {
                save(shot(),"notice.ppm");
                std::printf("lost %d, panel %d\n",r.xr.focus().lost,hub.panel.load());
                expect(false,"No notice");
            }
            return seen();
        },"No notice");
        hub.panelAsked=true;
        r.pause(600);
        const bool row=hub.panel;
        const auto cards=find(shot(),0,desktop->colour[0]).count;
        const bool notice=seen();
        if(row || cards>=5 || !notice)std::printf("row %d, card pixels %u, notice %d, lost %d\n",row,unsigned(cards),notice,r.xr.focus().lost);
        expect(!row && cards<5 && notice,"The row opened over the notice");
        r.xr.gameWindow(nullptr);
        r.until([&]{return !r.xr.focus().lost;},"Focus never came back");
        hub.panelAsked=true;
        r.until([&]{return hub.panel.load() || !seen();},"Nothing happened after the return");
        r.pause(400);
        watchBoth=false;
        expect(!both,"The notice and the row were on display together");
    }
    DestroyWindow(window);
}

// Another program of the desktop has the focus while a window hangs before him:
// the notice lies behind that window, and is seen where he looks past it.
void behind(ID3D11Device* device,ID3D11DeviceContext* ctx,Way way) {
    const HWND window=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"",WS_POPUP,0,0,64,64,nullptr,nullptr,nullptr,nullptr);
    expect(window!=nullptr,"No test window");
    {
        wide=true;
        Rig r(device,ctx,way,true);
        wide=false;
        r.s.paneAltTab=r.s.paneInput=false;
        r.xr.configure(r.s);
        r.openFirst();
        const auto place=r.window(r.scene())->place;
        fake::setHead({});r.pause(500);
        const auto before=r.settled();
        r.xr.gameWindow(window);
        r.pause(3000);
        const auto after=shot();
        fake::setHead({1.15f});r.pause(3000);
        const auto aside=shot();
        save(after,"behind-ahead.ppm");save(aside,"behind-aside.ppm");
        for(int e=0;e<2;++e) {
            const auto was=find(before,e,desktop->colour[0]).count,now=find(after,e,desktop->colour[0]).count;
            float left,right,top,low,x;
            project(after,e,place.point(0,.5f),0,left,x);project(after,e,place.point(1,.5f),0,right,x);
            project(after,e,place.point(.5f,0),0,x,top);project(after,e,place.point(.5f,1),0,x,low);
            unsigned over=0,past=0;
            for(int y=0;y<int(after.h);++y)for(int px=0;px<int(after.w);++px)
                over+=px>left+2 && px<right-2 && y>top+2 && y<low-2 && amber(after.at(e,px,y)) && !amber(before.at(e,px,y));
            for(size_t i=0;i<aside.eye[e].size();i+=4)past+=amber(&aside.eye[e][i]);
            std::printf("          %s, eye %d: window %u then %u pixels, sign on the window %u, sign beside it when he looks past it %u\n",
                        names[int(way)],e,unsigned(was),unsigned(now),over,past);
            expect(now+20>was && !over,"The notice lies over an open window");
            expect(past>amberLeast,"The notice is not seen beside the window");
        }
        expect(r.xr.focus().lost,"The focus was not lost, the test is void");
        r.xr.gameWindow(nullptr);
    }
    DestroyWindow(window);
}

// A window in the headset has the keyboard. The game's camera stands still:
// what lies outside its view gets dark, what lies inside stays as it is, and
// a quiet line on the HUD, behind the window, says how to go back.
void typing(ID3D11Device* device,ID3D11DeviceContext* ctx,Way way) {
    const HWND window=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"",WS_POPUP,0,0,64,64,nullptr,nullptr,nullptr,nullptr);
    expect(window!=nullptr,"No test window");
    {
        wide=true;
        Rig r(device,ctx,way,true);
        wide=false;
        // The focus of this test is made up. No hook may act on it.
        r.s.paneAltTab=r.s.paneInput=false;
        r.xr.configure(r.s);
        r.openFirst();
        const auto sc=r.scene();
        const auto* w=r.window(sc);
        const Id user=w->id;
        const auto place=w->place;
        const auto use=[&](unsigned ms) {
            const auto end=GetTickCount64()+ms;
            r.until([&]{
                hub.focus.store(Focus{vr::pane::Mode::Using,user,Refusal::None,1,1,1});
                return GetTickCount64()>=end;
            },"Clock",ms+20000);
        };
        // Ahead, and to the side past the edge of the game's view.
        const float turns[]{0,1.15f};
        Shot before[2],after[2];
        for(int i=0;i<2;++i) {fake::setHead({turns[i]});r.pause(500);before[i]=r.settled();}
        r.xr.gameWindow(window);               // the program behind the window is in front
        use(3500);
        for(int i=1;i>=0;--i) {
            fake::setHead({turns[i]});
            use(500);
            after[i]=shot();
        }
        std::printf("          lost %d, message %s\n",r.xr.focus().lost,r.xr.status().message.c_str());
        save(after[0],"typing-ahead.ppm");save(after[1],"typing-aside.ppm");save(before[1],"typing-aside-before.ppm");
        for(int e=0;e<2;++e) {
            const auto was=find(before[0],e,desktop->colour[0]).count,now=find(after[0],e,desktop->colour[0]).count;
            float cx,cy,left,right,top,low,x;
            const auto spot=r.scene().sheet.point(.5f,.5f*HudPlacement::skillCenter);
            project(after[0],e,spot,0,cx,cy);
            project(after[0],e,place.point(0,.5f),0,left,x);project(after[0],e,place.point(1,.5f),0,right,x);
            project(after[0],e,place.point(.5f,0),0,x,top);project(after[0],e,place.point(.5f,1),0,x,low);
            unsigned sign=0,letters=0,over=0,same=0,world=0;
            for(int y=0;y<int(after[0].h);++y)for(int px=0;px<int(after[0].w);++px) {
                const auto *a=before[0].at(e,px,y),*b=after[0].at(e,px,y);
                const bool inside=px>left+2 && px<right-2 && y>top+2 && y<low-2;
                sign+=amber(b) && !amber(a);
                const bool lighter=std::abs(b[0]-a[0])>25 || std::abs(b[1]-a[1])>25; // letters or their dark cushion
                if(lighter && std::abs(px-cx)<.16f*after[0].w && std::abs(y-cy)<.05f*after[0].h)++(inside?over:letters);
                if(y>cy+.10f*after[0].h || y<cy-.10f*after[0].h) if(!inside && a[2]>40) {++world;same+=!std::memcmp(a,b,3);}
            }
            // With the head turned right the wall runs away to the right, out
            // of the game's view at its far end and still inside at the near one.
            double lit[2]{},kept[2]{};
            size_t n=0;
            for(int y=0;y<int(after[1].h);++y)for(int px=0;px<int(after[1].w);++px) {
                const auto *a=before[1].at(e,px,y),*b=after[1].at(e,px,y);
                if(a[0]+a[1]+a[2]<60)continue;
                const bool far_=px<int(.50f*after[1].w),near_=px>int(.85f*after[1].w);
                if(far_) {++n;lit[0]+=a[0]+a[1]+a[2];lit[1]+=b[0]+b[1]+b[2];}
                if(near_) {kept[0]+=a[0]+a[1]+a[2];kept[1]+=b[0]+b[1]+b[2];}
            }
            expect(kept[0]>0 && std::abs(kept[1]/kept[0]-1)<.01,"The near end of the wall changed, inside the game's view");
            std::printf("          %s, eye %d: window %u then %u pixels, sign %u, letters %u beside and %u on the window, "
                        "world ahead unchanged %u of %u, world aside %zu pixels at %.2f of before\n",
                        names[int(way)],e,was,now,sign,letters,over,same,world,n,n?lit[1]/lit[0]:0);
            expect(now+20>was,"Something lies over the window in use");
            expect(letters>20,"No quiet line");
            expect(!sign,"The sign for a lost focus came while the player uses a window here");
            expect(!over,"The quiet line lies over the window");
            if(way!=Way::Stage && world>200)expect(same>.95f*world,"The world ahead changed, inside the game's view");
            // A map or a loading picture has no view to be outside of.
            if(way==Way::Stage)expect(!n || lit[1]>.98*lit[0],"The flat picture got dark");
            else expect(n>200 && lit[1]<.45*lit[0] && lit[1]>.22*lit[0],"The world outside the game's view did not get dark");
        }
        // Back in the game: everything as before.
        hub.focus.store(Focus{});
        r.xr.gameWindow(nullptr);
        r.pause(1500);
        fake::setHead({turns[1]});r.pause(500);
        const auto back=r.settled();
        for(int e=0;e<2;++e) {
            unsigned changed=0;
            for(size_t i=0;i<back.eye[e].size();++i)changed+=std::abs(back.eye[e][i]-before[1].eye[e][i])>6;
            expect(changed<back.eye[e].size()/200,"The shade or the line stayed after the return");
        }
    }
    DestroyWindow(window);
}

// The game hangs, and an error inside.
void trouble(ID3D11Device* device,ID3D11DeviceContext* ctx,Way way) {
    Rig r(device,ctx,way,true);
    r.openFirst();
    r.playing=false;
    r.pause(2300);
    desktop->colour[0]=0x30c070;
    r.until([&]{const auto s=shot();return find(s,0,0x30c070).count>400 && find(s,1,0x30c070).count>400;},
            "The window stands still while the game does");
    r.playing=true;
    const auto before=r.xr.status();
    expect(before.panes.on && !before.panes.failed,"The feature gave up");
    PaneRoom::testFailure=true;
    r.until([&]{return r.xr.status().panes.failed;},"The error was not reported");
    PaneRoom::testFailure=false;
    const auto parked=parks.load(),handed=hands.load();
    r.pause(400);
    const auto after=r.xr.status();
    quiet();
    expect(after.presented>before.presented+10 && !after.error && after.panes.reason && !after.panes.on,"The error reached VR");
    expect(parks==parked && hands==handed && find(shot(),0,0x30c070).count<5,"The feature went on after its error");
    hub.panelAsked=true;
    r.pause(200);
    expect(!hub.panel && !r.xr.status().panes.on,"It came back within the session");
    hub.panelAsked=false;
}

// Alt+Tab let go at once, before the first list of the session has come. From
// then on nobody holds the row, and the input thread closes such a row after
// 300 ms. The choice still counts.
void quick(ID3D11Device* device,ID3D11DeviceContext* ctx) {
    Rig r(device,ctx,Way::Stage,true);
    r.until([&]{return hub.awake.load();},"The windows never got ready");
    desktop->slow=700;
    Event e;e.kind=Event::Kind::Open;r.send(e);
    e.kind=Event::Kind::Tap;r.send(e);
    r.until([&]{return hub.panel.load();},"Alt+Tab opened nothing");
    const auto from=GetTickCount64();
    r.until([&]{return !hub.panel;},"The row never closed");
    const auto took=GetTickCount64()-from;
    r.pause(100);
    std::printf("          the row was held for %llu ms, %u open\n",took,r.xr.status().panes.open);
    expect(r.xr.status().panes.open==1,"A quick Alt+Tab before the first list was thrown away");
}

// The end of VR in every state, and the switch.
void stops(ID3D11Device* device,ID3D11DeviceContext* ctx) {
    for(int state=0;state<4;++state) {
        Rig r(device,ctx,Way::Stage,true);
        if(state==1)r.cards();
        if(state>=2) {
            r.openFirst();
            handYaw=0;handPitch=.3f;freeHand=true;
            r.pause(100);
        }
        expect(deskThread!=0,"The helper threads never ran");
        if(state==3) {
            r.s.panes=false;r.xr.configure(r.s);
            r.until([&]{return !hub.enabled && !deskThread;},"The switch left something running");
            const auto parked=parks.load();
            r.pause(300);
            quiet();
            expect(parks==parked && !r.xr.status().panes.on && find(shot(),0,desktop->colour[0]).count<5,"The switch left something behind");
            r.s.panes=true;r.xr.configure(r.s);
            r.until([&]{return hub.awake.load();},"The switch does not work twice");
            r.cards();
        }
        const auto from=GetTickCount64();
        r.xr.requestStop();r.xr.join();
        const auto took=GetTickCount64()-from;
        const auto parked=parks.load(),handed=hands.load();
        quiet();
        expect(!r.xr.status().error && fake::valid() && fake::clean(),"The session did not end cleanly");
        expect(took<1600,"The end took too long");
        Sleep(60);
        expect(parks==parked && hands==handed,"The mouse was still used after the end");
        std::printf("          state %d ended in %llu ms\n",state,took);
    }
}
} // namespace

int main(int argc,char** argv) try {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    expect(vr::test::create(true,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,&device,&ctx),"No software device");
    // One part only: sums, places, menus, depth, typing, behind, notice, trouble, quick or stops. "plain"
    // prints the sums without the setting, to compare with another build.
    const std::string only=argc>1?argv[1]:"";
    const auto wanted=[&](const char* part) {return only.empty() || only==part;};
    for(const auto way:{Way::Stage,Way::Direct,Way::Thread}) {
        if(only=="plain")off(device.Get(),ctx.Get(),way,true);
        if(wanted("sums")) {step("Without the setting, and with nothing open");off(device.Get(),ctx.Get(),way);}
        if(wanted("places")) {step(names[int(way)]);places(device.Get(),ctx.Get(),way);}
    }
    for(const auto way:{Way::Direct,Way::Thread})if(wanted("menus")) {step("Add-on windows");menus(device.Get(),ctx.Get(),way);}
    if(wanted("paintings")) {step("Gold ray over game screens");paintings(device.Get(),ctx.Get());}
    if(wanted("depth")) {step("Depth theater and separated labels");theater(device.Get(),ctx.Get());}
    if(only=="depth-orbit")for(bool thread:{false,true})theater(device.Get(),ctx.Get(),true,thread);
    if(only=="depth-panes")for(bool thread:{false,true}) {
        step(thread?"Depth window, opaque":"Depth window, alpha");
        theater(device.Get(),ctx.Get(),false,thread,RoomTest::Pointer);
        quiet();
    }
    if(only=="room")for(auto trial:{RoomTest::Local,RoomTest::Windows,RoomTest::Opaque}) {
        step(trial==RoomTest::Local?"Room, windows off":trial==RoomTest::Windows?"Room with windows":"No alpha support");
        theater(device.Get(),ctx.Get(),false,false,trial);
        quiet();
    }
    for(const auto way:{Way::Stage,Way::Direct,Way::Thread})if(wanted("typing")) {step("A window has the keyboard");typing(device.Get(),ctx.Get(),way);}
    for(const auto way:{Way::Stage,Way::Direct,Way::Thread})if(wanted("behind")) {step("Another program before an open window");behind(device.Get(),ctx.Get(),way);}
    if(wanted("notice")) {step("Lost focus");notice(device.Get(),ctx.Get());}
    for(const auto way:{Way::Stage,Way::Thread})if(wanted("trouble")) {step("A game that hangs, and an error");trouble(device.Get(),ctx.Get(),way);}
    if(wanted("quick")) {step("A quick Alt+Tab before the first list");quick(device.Get(),ctx.Get());}
    if(wanted("stops")) {step("The end");stops(device.Get(),ctx.Get());}
    step("PASS: same place in both eyes on every way, nothing without the setting, clean ends.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    std::fflush(stdout);std::fflush(stderr);
    TerminateProcess(GetCurrentProcess(),1); // threads of the failed part may still run
    return 1;
}
