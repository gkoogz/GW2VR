// The ceiling test of SparePicture.h through the add-on's real draw hooks: one
// picture built like the game's, on a software device. The functions behind the
// hooks are replaced by recorders, so nothing of the game is needed.
#include "DrawSurvey.h"
#include "../src/Bridge.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <vector>
using Microsoft::WRL::ComPtr;
namespace {
void expect(bool ok,const char* what) {if(!ok) throw std::runtime_error(what);}
struct Call {
    char kind;UINT n,copies,first;INT base;
    bool operator==(const Call& b) const {return kind==b.kind && n==b.n && copies==b.copies && first==b.first && base==b.base;}
};
std::vector<Call> calls;
void STDMETHODCALLTYPE onDraw(ID3D11DeviceContext*,UINT n,UINT first,INT base) {calls.push_back({'i',n,1,first,base});}
void STDMETHODCALLTYPE onInstanced(ID3D11DeviceContext*,UINT n,UINT copies,UINT first,INT base,UINT) {calls.push_back({'n',n,copies,first,base});}
void STDMETHODCALLTYPE onPlain(ID3D11DeviceContext*,UINT n,UINT start) {calls.push_back({'p',n,1,start,0});}
void STDMETHODCALLTYPE onMany(ID3D11DeviceContext*,UINT n,UINT copies,UINT start,UINT) {calls.push_back({'m',n,copies,start,0});}
constexpr UINT W=320,H=180;
struct Stage {
    ComPtr<ID3D11Device> dev;ComPtr<ID3D11DeviceContext> c;
    ComPtr<ID3D11RenderTargetView> normals,light,linear,small_,back,portrait;
    ComPtr<ID3D11DepthStencilView> depth,cascades,single;
    ComPtr<ID3D11DepthStencilState> test,plain;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11Texture2D> texture(UINT w,UINT h,DXGI_FORMAT f,UINT bind) {
        D3D11_TEXTURE2D_DESC d{w,h,1,1,f,{1,0},D3D11_USAGE_DEFAULT,bind,0,0};
        ComPtr<ID3D11Texture2D> t;
        expect(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&t)),"No texture");
        return t;
    }
    void target(ComPtr<ID3D11RenderTargetView>& v,UINT w,UINT h,DXGI_FORMAT f) {
        expect(SUCCEEDED(dev->CreateRenderTargetView(texture(w,h,f,D3D11_BIND_RENDER_TARGET).Get(),nullptr,&v)),"No target");
    }
    void zbuffer(ComPtr<ID3D11DepthStencilView>& v,UINT w,UINT h) {
        expect(SUCCEEDED(dev->CreateDepthStencilView(texture(w,h,DXGI_FORMAT_D24_UNORM_S8_UINT,D3D11_BIND_DEPTH_STENCIL).Get(),nullptr,&v)),"No depth");
    }
    explicit Stage(bool card=false) {
        expect(SUCCEEDED(D3D11CreateDevice(nullptr,card?D3D_DRIVER_TYPE_HARDWARE:D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&dev,nullptr,&c)),"No software device");
        constexpr auto rgba=DXGI_FORMAT_B8G8R8A8_UNORM;
        target(normals,W,H,rgba);target(light,W,H,rgba);target(linear,W,H,DXGI_FORMAT_R32_FLOAT);
        target(small_,W/4,H/4,rgba);target(back,W,H,rgba);target(portrait,128,128,rgba);
        zbuffer(depth,W,H);zbuffer(cascades,1536,512);zbuffer(single,512,512);
        D3D11_DEPTH_STENCIL_DESC z{};
        z.DepthEnable=TRUE;z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;z.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
        expect(SUCCEEDED(dev->CreateDepthStencilState(&z,&test)),"No state");
        z.DepthEnable=FALSE;
        expect(SUCCEEDED(dev->CreateDepthStencilState(&z,&plain)),"No state");
        D3D11_BLEND_DESC b{};
        b.RenderTarget[0]={TRUE,D3D11_BLEND_SRC_ALPHA,D3D11_BLEND_INV_SRC_ALPHA,D3D11_BLEND_OP_ADD,
            D3D11_BLEND_ONE,D3D11_BLEND_ZERO,D3D11_BLEND_OP_ADD,15};
        expect(SUCCEEDED(dev->CreateBlendState(&b,&blend)),"No blending");
        const D3D11_VIEWPORT v{0,0,float(W),float(H),0,1};
        c->RSSetViewports(1,&v);
        drawsurvey::originalDraw=onDraw;drawsurvey::originalInstanced=onInstanced;
        drawsurvey::originalPlain=onPlain;drawsurvey::originalMany=onMany;
        drawsurvey::renderThread=GetCurrentThreadId();drawsurvey::arming.store(c.Get());
        drawsurvey::width=W;drawsurvey::height=H;
    }
    ~Stage() {drawsurvey::arming.store(nullptr);}
    void set(ID3D11RenderTargetView* rt,ID3D11DepthStencilView* z,bool tests,bool blends=false) {
        c->OMSetRenderTargets(1,&rt,z);
        c->OMSetDepthStencilState(tests?test.Get():plain.Get(),0);
        c->OMSetBlendState(blends?blend.Get():nullptr,nullptr,~0u);
    }
    void moment(unsigned id) {drawsurvey::spare.moment(c.Get(),id);}
};
// The parts in the order of the census: 0 always kept, 1 to 4 the level that spares it.
std::vector<int> parts;
void picture(Stage& s,bool finished=true) {
    calls.clear();parts.clear();
    auto* c=s.c.Get();
    const auto draw=[&](int part,UINT n,UINT first=7,INT base=2) {parts.push_back(part);drawsurvey::draw(c,n,first,base);};
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    // An overlay of another add-on, drawn after our last look at the picture before.
    s.set(s.back.Get(),nullptr,false,true);draw(0,6);draw(0,312);
    s.set(s.back.Get(),nullptr,false);draw(0,6);
    s.set(nullptr,s.single.Get(),true);draw(1,300);
    s.set(s.portrait.Get(),nullptr,false);draw(0,9);
    s.set(nullptr,s.cascades.Get(),true);draw(1,900);
    parts.push_back(1);drawsurvey::instanced(c,60,4,3,1,0);
    s.set(s.normals.Get(),s.depth.Get(),true);draw(2,1200);
    parts.push_back(2);drawsurvey::instanced(c,90,2,5,0,0);
    parts.push_back(2);drawsurvey::plain(c,33,4);
    s.set(s.linear.Get(),nullptr,false);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);draw(0,4);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    s.set(nullptr,s.single.Get(),true);draw(1,240);
    s.set(s.light.Get(),nullptr,false,true);draw(3,36);
    s.set(s.light.Get(),s.depth.Get(),true);draw(3,2400);
    s.moment(0);s.moment(1);
    s.set(s.light.Get(),s.depth.Get(),true,true);
    parts.push_back(3);drawsurvey::many(c,6,40,0,0);
    s.moment(2);
    s.set(s.small_.Get(),nullptr,false);draw(4,6);
    s.set(s.light.Get(),nullptr,false);draw(4,6);
    if(finished) s.moment(3);
    // The interface, among it draws that look exactly like the passes before.
    s.set(s.light.Get(),nullptr,false,true);draw(0,6);draw(0,54);
    if(finished) {
        s.set(s.light.Get(),nullptr,false);draw(0,6);
        s.set(s.light.Get(),s.depth.Get(),true);draw(0,900);
        s.set(nullptr,s.single.Get(),true);draw(0,300);
    }
}
vr::SparePicture::Now good() {
    vr::SparePicture::Now n;
    n.world=n.focus=n.waiting=true;n.ms=GetTickCount64();n.earliest=n.ms+500;
    return n;
}
bool next(Stage& s,const vr::SparePicture::Now& n) {return drawsurvey::spare.begin(s.c.Get(),n,W,H);}
void level(int l) {
    const char* names[]{"spare-1","spare-2","spare-3","spare-4"};
    for(int i=0;i<4;++i) expect(vr::LiveSwitch::set(names[i],i+1==l),"A switch is missing");
}
unsigned pictures{},whole{},ordered{};
void onRead(const vr::PictureClock::Result& r) {
    using C=vr::PictureClock;
    ++pictures;
    whole+=r.came==(1u<<C::Marks)-1 && r.issued>0 && r.frequency>0;
    bool rising=true;
    for(unsigned i=1;i<C::Marks;++i) rising&=r.ticks[i]>=r.ticks[i-1];
    ordered+=rising;
}
void testCopyCensus() {
    namespace cc=vr::copies;
    cc::Summary summary;
    cc::begin();
    cc::add(cc::constants,256);
    summary.include(cc::close(),0,2.);
    expect(summary.take(1,0).empty(),"Copy census must default off");
    expect(vr::LiveSwitch::set("copy-census",true),"Copy census unavailable");
    cc::begin();
    cc::add(cc::geometry,2048);
    cc::current.surface=true;
    cc::add(cc::geometry,8192);
    cc::add(cc::constants,128);
    cc::current.surface=false;
    cc::add(cc::colour,4ull*2560*1440);
    const auto p=cc::close();
    summary.include(p,0,4.);
    summary.include(p,0,6.);
    summary.include(p,1,1.25);
    summary.include(p,2,600.);
    const auto first=summary.take(17,0),second=summary.take(17,1);
    expect(first.find("17. captured x2, surface span 5.000 ms.")!=std::string::npos &&
           first.find("geometry 4/20480/2/16384")!=std::string::npos &&
           first.find("constants 2/256/2/256")!=std::string::npos &&
           first.find("colour 2/29491200/0/0")!=std::string::npos,
           "Per-picture and surface copies did not reconcile");
    expect(second.find("17. full x1, surface span 1.250 ms.")!=std::string::npos &&
           second.find("constants 1/128/1/128")!=std::string::npos,
           "Captured and ordinary frames were combined");
    expect(summary.take(18,0).empty() && !cc::current.active,"Copy totals did not retire");
    expect(vr::LiveSwitch::set("copy-census",false),"Copy census did not disable");
    std::puts("PASS: capture transfer census");
}
void testParts() {
    Stage s;
    drawsurvey::spare.clock().read=onRead;
    using S=vr::SparePicture;
    using Why=S::Why;
    expect(S::level()==0 && !vr::switches::spareHud.on() && vr::GameCap::period()==0,"A switch does not start off");
    expect(!next(s,good()),"Spare although switched off");
    picture(s);
    const auto all=calls;
    for(auto& k:all) expect(k.n>0,"A full picture lost a draw");
    for(int l=1;l<=4;++l) {
        level(l);
        expect(next(s,good()),"Not spare although everything fits");
        picture(s);
        expect(calls.size()==all.size(),"A spare picture swallowed a call");
        for(size_t i=0;i<all.size();++i) {
            auto want=all[i];
            if(parts[i] && parts[i]<=l) want.n=0;
            if(!(calls[i]==want)) {
                std::printf("level %d, draw %zu of part %d: %u indices\n",l,i,parts[i],calls[i].n);
                throw std::runtime_error("Wrong draw spared or changed");
            }
        }
        std::printf("Level %d: %d of %zu draws passed on empty, the interface untouched.\n",l,
            int(std::count_if(calls.begin(),calls.end(),[](const Call& k) {return !k.n;})),calls.size());
    }
    // Every single condition gives the full picture back at once.
    const auto refuse=[&](const char* what,Why why,auto change) {
        auto n=good();change(n);
        expect(S::judge(n,4,30)==why,what);
        expect(next(s,good()),"Did not return to spare");
        expect(!next(s,n),what);
        picture(s);
        expect(calls==all,what);
    };
    refuse("No world",Why::NoWorld,[](auto& n) {n.world=false;});
    refuse("Map or loading",Why::Paused,[](auto& n) {n.paused=true;});
    refuse("Learning",Why::Learning,[](auto& n) {n.learning=true;});
    refuse("Menu",Why::Menu,[](auto& n) {n.menu=true;});
    refuse("Focus",Why::Focus,[](auto& n) {n.focus=false;});
    refuse("Captured",Why::Capture,[](auto& n) {n.armed=true;});
    refuse("Capture due",Why::Due,[](auto& n) {n.waiting=false;n.earliest=n.ms+4;});
    auto early=good();early.waiting=false;
    expect(S::judge(early,4,30)==Why::Spare,"A capture that is far away already costs a full picture");
    // A capture that begins against all expectation ends the sparing within the picture.
    expect(next(s,good()),"Not spare");
    s.set(nullptr,s.single.Get(),true);
    expect(drawsurvey::passed(s.c.Get(),300)==0,"The check itself is void");
    drawsurvey::phase=drawsurvey::Phase::WaitingForDepth;
    expect(drawsurvey::passed(s.c.Get(),300)==300 && !drawsurvey::spare.picture(),"A captured picture was spared");
    drawsurvey::phase=drawsurvey::Phase::Off;
    // Another context (a deferred one, our own device) is never touched.
    expect(next(s,good()),"Not spare");
    ComPtr<ID3D11DeviceContext> other;
    expect(SUCCEEDED(s.dev->CreateDeferredContext(0,&other)),"No second context");
    other->OMSetRenderTargets(0,nullptr,s.single.Get());
    expect(drawsurvey::passed(other.Get(),300)==300,"A foreign context was spared");
    // The end of the world stays away: full pictures follow, for a while.
    expect(next(s,good()),"Not spare");
    picture(s,false);
    for(int i=0;i<120;++i) expect(!next(s,good()),"No full pictures after a lost world");
    expect(next(s,good()),"Never spare again after a lost world");
    level(0);
    expect(!next(s,good()),"Spare although switched off again");
    picture(s);
    expect(calls==all,"Not everything is back after switching off");
    // The software device answers a moment later. Looked for as the game would, at the end of pictures.
    for(int i=0;i<200 && whole<8;++i) {Sleep(2);next(s,good());picture(s);s.c->Flush();}
    expect(whole>=8 && ordered==pictures,"The time stamps do not come back whole and in order");
    std::printf("Read back %u pictures, %u with every mark.\n",pictures,whole);
    drawsurvey::spare.clock().read=nullptr;
    const auto text=drawsurvey::spare.report();
    std::cout<<text<<"\n";
    expect(text.find("worlds lost 1.")!=std::string::npos,"The report is incomplete");
}
void testCover() {
    // The last full world under the interface, the new camera for the poses,
    // the old one for the depth.
    Stage s;
    vr::Bridge bridge;
    good_render::Camera camera{};
    camera.front[2]=camera.up[1]=1;camera.fov=1;camera.aspect=float(W)/H;camera.position[0]=5;
    ComPtr<ID3D11ShaderResourceView> depth;
    expect(SUCCEEDED(s.dev->CreateShaderResourceView(s.texture(W,H,DXGI_FORMAT_R32_FLOAT,D3D11_BIND_SHADER_RESOURCE).Get(),nullptr,&depth)),"No depth view");
    good_render::Moment m{};
    m.moment=good_render::MOMENT_WORLD_FINISHED;m.camera=&camera;m.context=s.c.Get();m.linear_depth=depth.Get();
    m.z_far=1000;m.width=W;m.height=H;
    s.set(s.light.Get(),nullptr,false);
    expect(!bridge.coverWorld(m),"Covered with nothing");
    const float seen[]{.2f,.6f,.4f,1},black[4]{};
    s.c->ClearRenderTargetView(s.light.Get(),seen);
    bridge.onWorld(m);
    s.c->ClearRenderTargetView(s.light.Get(),black);
    auto later=camera;later.position[0]=6;m.camera=&later;
    expect(bridge.coverWorld(m) && bridge.pendingWorld(),"The last world was not used");
    const auto source=bridge.pickSource();
    expect(bridge.liveCamera().position[0]==6 && source.camera.position[0]==5 && source.depth,"Cameras of pose and depth are mixed up");
    ComPtr<ID3D11Resource> r;
    s.light->GetResource(&r);
    const D3D11_TEXTURE2D_DESC d{W,H,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ,0};
    ComPtr<ID3D11Texture2D> copy;
    expect(SUCCEEDED(s.dev->CreateTexture2D(&d,nullptr,&copy)),"No copy");
    s.c->CopyResource(copy.Get(),r.Get());
    D3D11_MAPPED_SUBRESOURCE map{};
    expect(SUCCEEDED(s.c->Map(copy.Get(),0,D3D11_MAP_READ,0,&map)),"No reading");
    const auto* p=static_cast<const uint8_t*>(map.pData)+map.RowPitch*(H/2)+4*(W/2);
    const bool same=std::abs(p[0]-102)<2 && std::abs(p[1]-153)<2 && std::abs(p[2]-51)<2;
    s.c->Unmap(copy.Get(),0);
    expect(same,"The monitor does not show the last full world");
    bridge.onWorld(m);
    expect(bridge.pickSource().camera.position[0]==6,"A full picture kept the old camera of the depth");
}
// The game measures the brightness of the finished world and carries it into the
// next picture. At level 3 it must find a full world there, not an empty one.
void testLight() {
    Stage s;
    const auto pixel=[&] {
        ComPtr<ID3D11Resource> r;s.light->GetResource(&r);
        const D3D11_TEXTURE2D_DESC d{W,H,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ,0};
        ComPtr<ID3D11Texture2D> copy;const HRESULT hr=s.dev->CreateTexture2D(&d,nullptr,&copy);
        if(FAILED(hr)) std::printf("copy %08lX, device %08lX\n",static_cast<unsigned long>(hr),static_cast<unsigned long>(s.dev->GetDeviceRemovedReason()));
        expect(SUCCEEDED(hr),"No copy");
        s.c->CopyResource(copy.Get(),r.Get());
        D3D11_MAPPED_SUBRESOURCE m{};expect(SUCCEEDED(s.c->Map(copy.Get(),0,D3D11_MAP_READ,0,&m)),"No reading");
        const int v=static_cast<const uint8_t*>(m.pData)[m.RowPitch*(H/2)+4*(W/2)+1];
        s.c->Unmap(copy.Get(),0);
        return v;
    };
    const float full[]{.2f,.6f,.4f,1},empty[4]{};
    auto captured=good();captured.armed=true;
    for(int l:{2,3}) {
        level(l);
        expect(!next(s,captured),"A captured picture was spared");
        s.set(s.light.Get(),nullptr,false);
        s.c->ClearRenderTargetView(s.light.Get(),full);
        s.moment(2);s.moment(3);
        expect(next(s,good()),"Not spare");
        s.set(s.light.Get(),nullptr,false);
        s.c->ClearRenderTargetView(s.light.Get(),empty);
        s.moment(2);
        expect(std::abs(pixel()-(l==3?153:0))<2,"The brightness is not measured on the last full world");
        s.moment(3);
    }
    level(0);
    expect(s.dev->GetDeviceRemovedReason()==S_OK,"A new device got the queries of the old one");
}
void testCap() {
    using C=vr::GameCap;
    double at=0;
    expect(C::wait(100,20,at)==0 && at==120,"The first picture waited");
    expect(C::wait(105,20,at)==15 && at==140,"Wrong wait");
    const double again=C::wait(119.5,20,at);
    expect(again==20 && at==160,"A timer that wakes early lost its row");
    expect(C::wait(300,20,at)==0 && at==320,"A late picture was held back");
    expect(C::wait(310,0,at)==0 && at==0,"Waited although switched off");
    double row=0;
    for(double t=0;t<2000;t+=3.7) {
        const double w=C::wait(t,33,row);
        expect(w>=0 && w<=33,"Waited longer than one turn");
        t+=w;
    }
    vr::GameCap cap;
    cap.hold(20);
    const double from=vr::steadyMs();
    for(int i=0;i<25;++i) cap.hold(20);
    const double each=(vr::steadyMs()-from)/25;
    std::printf("Limit of 20 ms: %.2f ms a picture.\n",each);
    expect(each>18.5 && each<27,"The limit does not hold its rate");
}
// What the recognising costs the game's thread, for as many draws as the census counted.
void cost() {
    Stage s(true);
    const auto run=[&](const char* what,bool spare) {
        double sum=0,most=0,ends=0;
        for(int i=0;i<60;++i) {
            const double a=vr::steadyMs();
            next(s,good());
            const double b=vr::steadyMs();
            expect(drawsurvey::spare.picture()==spare,"Wrong kind of picture");
            s.set(nullptr,s.cascades.Get(),true);
            for(int k=0;k<1716;++k) drawsurvey::draw(s.c.Get(),900,0,0);
            s.set(s.normals.Get(),s.depth.Get(),true);
            for(int k=0;k<733;++k) drawsurvey::draw(s.c.Get(),1200,0,0);
            s.c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
            s.set(s.linear.Get(),nullptr,false);drawsurvey::draw(s.c.Get(),4,0,0);
            s.c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            s.set(s.light.Get(),s.depth.Get(),true);
            for(int k=0;k<288;++k) drawsurvey::draw(s.c.Get(),2400,0,0);
            s.moment(2);s.moment(3);
            const double t=vr::steadyMs()-a;
            sum+=t;most=std::max(most,t);ends+=b-a;
            calls.clear();s.c->Flush();Sleep(4);
        }
        std::printf("%s: %.3f ms a picture on the game's thread, most %.3f, of that between two pictures %.3f.\n",what,sum/60,most,ends/60);
    };
    level(0);run("Off",false);
    level(4);run("Spare",true);
    level(0);run("Off again",false);
}
}
int main(int argc,char** argv) try {
    if(argc>1 && !std::strcmp(argv[1],"--cost")) {cost();return 0;}
    testCopyCensus();testParts();testCover();testLight();testCap();
    std::cout<<"PASS: spare pictures\n";
    return 0;
} catch(const std::exception& e) {std::cerr<<"FAIL: "<<e.what()<<"\n";return 1;}
