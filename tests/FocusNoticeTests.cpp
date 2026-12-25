// Lost focus in the headset: detection, timing, placement, both eye images
// and a complete run of the headset thread. Software devices only. No game,
// headset, input or foreground change.
#include "ConeShade.h"
#include "FocusNotice.h"
#include "GreenGuard.h"
#include "FakeXR.h"
#include "Scene.h"
#include "Session.h"
#include "TestDevice.h"
#include "VrStage.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace vr;
using Microsoft::WRL::ComPtr;
namespace {
constexpr float rad=.017453292519943295f;
void expect(bool ok,const char* message) {if(!ok)throw std::runtime_error(message);}

// ---------------------------------------------------------------- logic
void testWatch() {
    FocusWatch w;
    const Foreground ours{true,true,false},other{true,false,false},icon{true,false,true},nobody{};
    expect(!w.step(false,other,100).lost,"Without a game window nothing can be lost");
    expect(!w.step(true,ours,110).lost,"The game itself counted as another app");
    expect(!w.step(true,nobody,200).lost && !w.step(true,nobody,700).lost,"A switch between windows counted as lost");
    expect(!w.step(true,ours,720).lost,"Another window of the game's process counted as lost");
    w.step(true,nobody,1000);
    expect(!w.step(true,nobody,2000).lost && w.step(true,nobody,2001).lost,"A locked desktop never counted as lost");
    expect(!w.step(true,ours,2010).lost && w.step(true,other,2020).lost,"A real switch was missed");
    expect(w.step(true,nobody,2100).lost,"The gap between two other apps returned focus");
    expect(w.step(true,icon,2200).minimised,"A minimised game was not recognised");
    expect(!w.step(true,{true,true,true},2300).minimised,"Minimised without lost focus");
    expect(!w.step(false,other,2310).lost,"A closed game window kept its state");
}
void testTiming() {
    FocusNotice n;
    FocusNotice::Input in{true,true,false,false,1000};
    const auto run=[&](uint64_t ms,uint64_t step=11) {
        float o=n.picture().opacity;
        for(const auto end=in.now+ms;in.now+step<=end;) {in.now+=step;o=n.step(in);}
        return o;
    };
    run(110);
    in.lost=true;
    expect(run(500)==0,"A short look elsewhere showed the notice");
    in.lost=false;run(110);
    in.lost=true;
    expect(run(890)==0,"The notice came before its delay");
    const float started=run(110);
    expect(started>0 && started<.5f,"The notice did not fade in after its delay");
    expect(run(270)==1,"The notice was not complete 1.25 s after the loss");
    in.lost=false;
    expect(run(99)>0 && run(99)==0 && !n.visible(),"The notice did not leave within 0.2 s");
    // Something that needs the player at once, with its own words.
    in.lost=in.quick=true;in.why=pane::Refusal::KeptFocus;
    expect(run(66)>0 && n.picture().why==pane::Refusal::KeptFocus,"An urgent notice waited");
    in.lost=false;in.why={};
    expect(run(11)>0 && n.picture().why==pane::Refusal::KeptFocus,"The wording changed while it left");
    in.quick=false;run(300);
    // One long frame is one ordinary step.
    in.lost=true;run(890);
    in.now+=2000;
    expect(std::abs(n.step(in)-34/FocusNotice::inMs)<.001f,"A stalled headset frame made the notice jump");
    for(int i=0;i<3;++i) {
        n.reset();in={true,true,true,false,9000};
        if(i==0)in.enabled=false;
        if(i==1)in.eligible=false;
        if(i==2)in.lost=false;
        expect(run(4000)==0,"The notice ignored its setting, True VR or the focus");
    }
    n.reset();in={true,true,true,true,20000};
    run(1500);
    expect(n.picture().minimised,"Wrong wording for a minimised game");
    in.lost=in.minimised=false;run(55);
    expect(n.visible() && n.picture().minimised,"The wording changed while it faded away");
}
Eye look(float yaw,float pitch,float roll=0,float x=0) {
    // yaw to the right, pitch up, roll clockwise, all in degrees
    const float y=-yaw*rad/2,p=pitch*rad/2,r=-roll*rad/2;
    const float a[]{std::sin(p)*std::cos(y),std::cos(p)*std::sin(y),-std::sin(p)*std::sin(y),std::cos(p)*std::cos(y)};
    const float c=std::cos(r),s=std::sin(r);
    Eye e;
    e.orientation[0]=a[0]*c+a[1]*s;e.orientation[1]=a[1]*c-a[0]*s;
    e.orientation[2]=a[2]*c+a[3]*s;e.orientation[3]=a[3]*c-a[2]*s;
    e.position[0]=x*std::cos(yaw*rad);e.position[2]=x*std::sin(yaw*rad);
    e.left=-1.25f;e.right=1.25f;e.up=1.1f;e.down=-1.2f;
    return e;
}
void testFollow() {
    uint64_t now=1000;
    FocusNotice n;
    const auto show=[&](const Eye& l,const Eye& r,uint64_t ms) {
        for(const auto end=now+ms;now<end;) {
            now+=11;
            n.step({true,true,true,false,now});
            n.follow(l,r,1,int64_t(now)*1000000,now);
        }
    };
    const auto both=[&](float yaw,float pitch,uint64_t ms,float roll=0) {
        show(look(yaw,pitch,roll,-.032f),look(yaw,pitch,roll,.032f),ms);
    };
    const auto away=[&](float yaw,float pitch) {
        const float c=std::sin(pitch*rad)*std::sin(n.pitch())+
            std::cos(pitch*rad)*std::cos(n.pitch())*std::cos(yaw*rad-n.yaw());
        return std::acos(std::min(1.f,c))/rad;
    };
    both(25,-10,1300);
    expect(n.visible() && away(25,-10)<.05f,"The notice did not start in the centre of view");
    const float yaw=n.yaw(),pitch=n.pitch();
    both(35,-10,1000);
    expect(n.yaw()==yaw && n.pitch()==pitch,"A small head turn moved the notice");
    both(55,-10,300);
    expect(n.yaw()>yaw && away(55,-10)>2,"The notice jumped after a turn");
    both(55,-10,1200);
    expect(away(55,-10)<=2.05f,"The notice did not follow a large turn");
    // Across straight behind, by the short way.
    n.reset();both(170,0,1300);
    float worst=0;
    for(int i=0;i<140;++i) {both(-160,0,11);worst=std::max(worst,away(-175,0));}
    expect(worst<25 && away(-160,0)<=2.05f,"The notice went the long way round");
    n.reset();both(0,0,1300,50);
    const auto& p=n.picture();
    expect(std::abs(p.right[1])<.0001f && p.up[1]>.99f,"The notice tilted with the head");
    n.reset();both(40,85,1300);
    expect(std::abs(n.pitch()/rad-60)<.01f && std::abs(n.yaw()/rad-40)<1,"Looking up lost the heading or the pitch limit");
    // Equal rotations can have opposite signs. Position follows the head.
    n.reset();
    auto l=look(12,5),r=l;
    for(auto& q:r.orientation)q=-q;
    l.position[1]=r.position[1]=.7f;
    show(l,r,1300);
    expect(away(12,5)<.05f && std::abs(p.centre[1]-.7f-1.6f*std::sin(5*rad))<.001f,"Opposite signs or a raised head misplaced it");
    n.follow(l,r,1,FocusNotice::turnNs*7+FocusNotice::turnNs/4,now);
    expect(std::abs(p.phase-1.5707963f)<.001f,"The spinner does not follow the display time");
    // Before every open window, and never larger for it.
    n.reset();
    const auto before=[&](float window,uint64_t ms) {
        for(const auto end=now+ms;now<end;) {
            now+=11;
            FocusNotice::Input in{true,true,true,false,now};
            in.window=window;
            n.step(in);n.follow(look(0,0),look(0,0),1,0,now);
        }
        return -p.centre[2];
    };
    expect(std::abs(before(1.43f,1300)-1.28f)<.001f && std::abs(p.right[0]-1.28f/1.6f)<.001f,"The notice hides behind a window");
    expect(before(0,22)<1.4f && std::abs(before(0,2000)-1.6f)<.01f && before(1.9f,2000)==before(1.9f,11),"The notice jumped back");
}
void testStage() {
    using P=GamePanel;
    uint64_t now=1000;
    VrStage s;
    VrStage::Input in{P::Ordinary,true,1,false,true,true,now};
    const auto run=[&](uint64_t ms) {
        VrStage::View v{};
        for(const auto end=now+ms;now<end;) {now+=11;in.now=now;v=s.step(in);}
        return v;
    };
    run(100);in.live=false;in.background=true;
    expect(!run(3000).covered() && !s.takesImage(),"The flat picture replaced the scene during a short absence");
    expect(run(2600).pane==1,"A lasting gap never showed the game again");
    in.live=true;run(500);in.live=false;in.minimised=true;
    expect(!run(20000).covered(),"A minimised game lost its last scene");
    in.minimised=false;in.color=false;
    expect(!run(20000).covered(),"A silent game lost its last scene");
    // The return gets the ordinary wait from the moment of the return.
    in.background=false;in.color=true;
    expect(!run(1300).covered(),"Returning to the game flashed the flat picture");
    expect(run(600).pane==1,"The ordinary patience was not restored");
    s.reset();in={P::Ordinary,true,1,false,true,true,now};run(100);in.live=false;
    expect(!run(1400).covered() && run(500).pane==1,"The ordinary patience changed");
}

// ------------------------------------------------------------- pictures
struct Gpu {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    Gpu() {expect(vr::test::create(true,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,&device,&ctx),"No software device");}
};
struct Image {
    unsigned w,h;
    std::vector<uint8_t> rgba;
    const uint8_t* at(unsigned x,unsigned y) const {return &rgba[4*(size_t(y)*w+x)];}
};
struct Target {
    Gpu& gpu;
    unsigned w,h;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11RenderTargetView> view;
    Target(Gpu& g,unsigned width,unsigned height) : gpu(g),w(width),h(height) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;d.BindFlags=D3D11_BIND_RENDER_TARGET;
        expect(SUCCEEDED(gpu.device->CreateTexture2D(&d,nullptr,&texture)) &&
               SUCCEEDED(gpu.device->CreateRenderTargetView(texture.Get(),nullptr,&view)),"Eye target");
    }
    void clear(float r,float g,float b,float a=1) {
        const float c[]{r,g,b,a};
        gpu.ctx->ClearRenderTargetView(view.Get(),c);
    }
    Image read() {
        D3D11_TEXTURE2D_DESC d{};texture->GetDesc(&d);
        d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> copy;
        expect(SUCCEEDED(gpu.device->CreateTexture2D(&d,nullptr,&copy)),"Readback");
        gpu.ctx->CopyResource(copy.Get(),texture.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        expect(SUCCEEDED(gpu.ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&m)),"Map readback");
        Image out{w,h,std::vector<uint8_t>(size_t(w)*h*4)};
        for(unsigned y=0;y<h;++y)
            std::memcpy(out.rgba.data()+size_t(y)*w*4,static_cast<uint8_t*>(m.pData)+size_t(y)*m.RowPitch,size_t(w)*4);
        gpu.ctx->Unmap(copy.Get(),0);
        return out;
    }
};
FocusNotice::Picture shown(const Eye& l,const Eye& r,float scale,float opacity=1,float phase=.9f,bool minimised=false) {
    FocusNotice n;
    uint64_t now=1000;
    for(int i=0;i<200;++i) {now+=11;n.step({true,true,true,minimised,now});}
    n.follow(l,r,scale,0,now);
    auto p=n.picture();
    p.opacity=opacity;p.phase=phase;
    return p;
}
// The sign is the only amber thing on black.
struct Mark {double x{},y{},weight{};};
Mark sign(const Image& i) {
    Mark m;
    for(unsigned y=0;y<i.h;++y)for(unsigned x=0;x<i.w;++x) {
        const auto* p=i.at(x,y);
        const double a=std::max(0,int(p[0])-int(p[2])-40);
        m.x+=a*(x+.5);m.y+=a*(y+.5);m.weight+=a;
    }
    if(m.weight) {m.x/=m.weight;m.y/=m.weight;}
    return m;
}
void testEyes() {
    Gpu gpu;
    FocusNoticePainter painter;
    expect(painter.init(gpu.device.Get()),"The notice could not be prepared");
    expect(painter.lettering(),"The letters are missing");
    constexpr unsigned w=1500,h=1380;
    Target target(gpu,w,h);
    const auto draw=[&](const Eye& e,float scale,const FocusNotice::Picture& p) {
        target.clear(0,0,0);
        expect(painter.draw(gpu.ctx.Get(),target.view.Get(),w,h,e,scale,p),"The notice was not drawn");
        return target.read();
    };
    for(float scale:{1.f,2.5f,.4f}) {
        // Seats arrive divided by the world scale, the notice is metric.
        const auto l=look(8,-4,0,-.032f/scale),r=look(8,-4,0,.032f/scale);
        const auto p=shown(l,r,scale);
        const auto a=sign(draw(l,scale,p)),b=sign(draw(r,scale,p));
        const double expected=.064/FocusNotice::distance/(l.right-l.left)*w;
        expect(a.weight>1000 && b.weight>1000,"The sign is missing in one eye");
        std::printf("World scale %.1f: disparity %.2f px, expected %.2f, vertical %.3f px.\n",
                    scale,a.x-b.x,expected,a.y-b.y);
        expect(std::abs(a.x-b.x-expected)<1 && std::abs(a.y-b.y)<.1,"The eyes disagree about the distance");
    }
    const auto l=look(0,0,0,-.032f),r=look(0,0,0,.032f);
    // Moving the arc moves the sign's centre of light. One phase, one place.
    const auto one=shown(l,r,1,1,0),two=shown(l,r,1,1,3.1415927f);
    const auto a=sign(draw(l,1,one)),b=sign(draw(r,1,one)),c=sign(draw(l,1,two)),d=sign(draw(r,1,two));
    expect(c.y-a.y>3 && std::abs((c.y-a.y)-(d.y-b.y))<.05,"The spinner stands still or differs between the eyes");
    // A see-through opening elsewhere stays exactly as it was.
    target.clear(0,0,0,0);
    painter.draw(gpu.ctx.Get(),target.view.Get(),w,h,l,1,one);
    const auto open=target.read();
    unsigned covered=0;
    float edge[4][4];
    for(int i=0;i<4;++i)FocusNoticePainter::corner(l,1,one,i&1?1.f:-1.f,i&2?-1.f:1.f,edge[i]);
    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x) {
        const float cx=2*(x+.5f)/w-1,cy=1-2*(y+.5f)/h;
        const bool inside=cx>edge[0][0]/edge[0][3] && cx<edge[1][0]/edge[1][3] &&
            cy<edge[0][1]/edge[0][3] && cy>edge[2][1]/edge[2][3];
        const auto* p=open.at(x,y);
        if(!inside)expect(!(p[0]|p[1]|p[2]|p[3]),"The notice touched pixels outside itself");
        covered+=p[3]>100;
    }
    expect(covered>1000 && covered<w*h/12,"The notice is missing or much too large");
    auto none=one;none.opacity=0;
    expect(!painter.draw(gpu.ctx.Get(),target.view.Get(),w,h,l,1,none),"An invisible notice was drawn");
    // Gentle: nothing near full white, half way is really half way.
    const auto full=draw(l,1,one);
    auto part=one;part.opacity=.5f;
    const auto half=draw(l,1,part);
    int peak=0,halfPeak=0;
    for(size_t i=0;i<full.rgba.size();++i)if(i%4!=3) {
        peak=std::max(peak,int(full.rgba[i]));halfPeak=std::max(halfPeak,int(half.rgba[i]));
    }
    expect(peak>170 && peak<225 && halfPeak<peak-30,"Too bright, too dark or no fade");
    auto words=one;words.minimised=true;
    const auto other=draw(l,1,words);
    expect(other.rgba!=full.rgba,"Both wordings look the same");
    // A key that leads home has its own second line. Being minimized has not.
    FocusNoticePainter keyed;
    expect(keyed.init(gpu.device.Get(),L"Ctrl+Alt+W") && keyed.lettering(),"The key's letters are missing");
    const auto with=[&](FocusNoticePainter& by,pane::Refusal why,bool minimised) {
        auto at=one;at.why=why;at.minimised=minimised;
        target.clear(0,0,0);
        expect(by.draw(gpu.ctx.Get(),target.view.Get(),w,h,l,1,at),"The notice was not drawn");
        return target.read().rgba;
    };
    using R=pane::Refusal;
    std::vector<std::vector<uint8_t>> seen;
    for(auto* by:{&painter,&keyed})for(auto why:{R::None,R::Another,R::KeptFocus,R::ElevatedFront})seen.push_back(with(*by,why,false));
    expect(seen[0]==full.rgba && with(painter,R::None,true)==other.rgba && with(keyed,R::None,true)==other.rgba,"An ordinary wording changed");
    for(size_t i=0;i<seen.size();++i)for(size_t j=0;j<i;++j)expect(seen[i]!=seen[j],"Two wordings look the same");
    expect(keyed.init(gpu.device.Get()) && with(keyed,R::None,false)==full.rgba,"A lost key kept its wording");
    // Behind the viewer there is nothing to draw, and nothing breaks.
    target.clear(0,0,0);
    painter.draw(gpu.ctx.Get(),target.view.Get(),w,h,look(180,0),1,one);
    expect(!sign(target.read()).weight,"The notice appeared behind the head");
    std::puts("PASS: one distance and one spinner angle in both eyes, soft edges, untouched alpha elsewhere.");
}

// A window in the headset has the keyboard: a quiet line in the middle of
// the HUD, without the sign, which never jumps to the other's place.
void testQuiet() {
    FocusNotice n;
    FocusNotice::Input in{true,true,true,false,1000};
    in.hung=true;
    const auto run=[&](uint64_t ms) {
        float least=1;
        for(const auto end=in.now+ms;in.now<end;) {
            in.now+=11;
            const bool before=n.picture().hung;
            const float was=n.picture().opacity;
            n.step(in);
            expect(before==n.picture().hung || !was,"The notice changed its place while it was visible");
            least=std::min(least,n.picture().opacity);
        }
        return least;
    };
    run(1500);
    expect(n.picture().hung && n.picture().opacity==1,"No quiet line for a window in the headset");
    Gpu gpu;
    FocusNoticePainter painter;
    expect(painter.init(gpu.device.Get(),L"Ctrl+Alt+W") && painter.lettering(),"The letters are missing");
    constexpr unsigned w=1500,h=1380;
    Target target(gpu,w,h);
    for(float drop:{HudPlacement::minDrop,HudPlacement::defaultDrop})for(float away:{0.f,.8f}) {
        const auto hud=HudPlacement::fit(16.f/9,100,drop,HudPlacement::defaultCurve,away);
        n.hang(hud);
        // Where the sheet's own maths puts that spot in this eye.
        const auto l=look(0,-20,0,-.032f);
        float m[16];
        expect(hud.matrix(l,1,m),"No sheet");
        const auto p=hud.point(.5f,.5f*HudPlacement::skillCenter);
        const auto part=[&](int i) {return p.x*m[i]+p.y*m[i+4]+p.z*m[i+12]+m[i+8];}; // as HudPlacement::pointer
        const float cw=part(3),x=part(0)/cw,y=part(1)/cw;
        target.clear(0,0,0);
        expect(painter.draw(gpu.ctx.Get(),target.view.Get(),w,h,l,1,n.picture()),"The quiet line was not drawn");
        const auto seen=target.read();
        double sx=0,sy=0,sum=0;
        int peak=0;
        for(unsigned j=0;j<h;++j)for(unsigned i=0;i<w;++i) {
            const auto* c=seen.at(i,j);
            peak=std::max(peak,int(c[0]));
            const double a=std::max(0,int(c[1])-60);
            sx+=a*(i+.5);sy+=a*(j+.5);sum+=a;
        }
        const double ex=(x+1)*.5*w,ey=(1-y)*.5*h;
        std::printf("Quiet line, HUD at %.0f degrees, %.1f m away: %.0f, %.0f, expected %.0f, %.0f, brightest %d.\n",
                    drop,away,sx/sum,sy/sum,ex,ey,peak);
        expect(sum>1000 && std::abs(sx/sum-ex)<6 && std::abs(sy/sum-ey)<.02*h,"The quiet line is not in the middle of the HUD");
        expect(sign(seen).weight<.02*sum,"The quiet line has a sign");
        expect(peak<225,"The quiet line is too bright");
    }
    // Something that needs him: out here, then in before his eyes.
    in.hung=false;in.why=pane::Refusal::KeptFocus;in.quick=true;
    expect(run(900)==0 && !n.picture().hung && n.picture().opacity==1,"The sign did not follow the quiet line");
    in.lost=false;run(400);
    expect(!n.visible(),"The notice stayed after the return");
    std::puts("PASS: a quiet line in the middle of the HUD, and never two places at once.");
}

// Outside the game's view, which stands still without the keyboard, the
// world gets dark. Not one pixel inside it changes.
void testCone() {
    ConeFade fade;
    uint64_t now=5000;
    const auto run=[&](bool away,uint64_t ms) {
        float last=fade.amount(),step=0;
        for(const auto end=now+ms;now<end;) {now+=11;const float a=fade.step(away,now);step=std::max(step,std::abs(a-last));last=a;}
        return step;
    };
    run(false,200);run(true,390);
    expect(!fade.amount(),"A quick look elsewhere darkened the world");
    expect(run(true,2000)<.02f && fade.amount()==1,"The shade does not come gently");
    expect(run(false,200)<.05f && fade.amount()<1 && fade.amount()>0,"The shade leaves at once");
    run(false,400);
    expect(!fade.amount(),"The shade stayed after the return");

    Gpu gpu;
    ConeShade shade;
    const Lens game{1.24f,.70f};
    constexpr unsigned w=600,h=560;
    const auto depth=[&](float metres) {
        const std::vector<float> d(size_t(300)*280,metres>0?.08f/metres:0.f);
        D3D11_TEXTURE2D_DESC t{};
        t.Width=300;t.Height=280;t.Format=DXGI_FORMAT_R32_FLOAT;t.ArraySize=t.MipLevels=t.SampleDesc.Count=1;
        t.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA from{d.data(),300*4,0};
        ComPtr<ID3D11Texture2D> image;
        ComPtr<ID3D11ShaderResourceView> view;
        expect(SUCCEEDED(gpu.device->CreateTexture2D(&t,&from,&image)) &&
               SUCCEEDED(gpu.device->CreateShaderResourceView(image.Get(),nullptr,&view)),"Test depth");
        return view;
    };
    unsigned inside=0,dark=0;
    float worst=0;
    // The eye sits 5.6 m in front of the game's camera, as in True VR.
    for(float yaw:{0.f,50.f,95.f,180.f})for(float pitch:{0.f,-35.f})for(float metres:{0.f,3.f,30.f}) {
        auto eye=look(yaw,pitch);
        eye.position[2]-=5.6f;
        Target target(gpu,w,h);
        target.clear(.5f,.25f,.75f,.5f);
        const auto before=target.read();
        expect(shade.draw(gpu.device.Get(),gpu.ctx.Get(),target.view.Get(),w,h,eye,game,1,metres>0?depth(metres).Get():nullptr),"The shade was not drawn");
        const auto after=target.read();
        ConeShade::Constants c{};
        expect(ConeShade::prepare(eye,game,1,c),"No constants");
        for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x) {
            const float share=ConeShade::outside(c,(x+.5f)/w,(y+.5f)/h,metres);
            const auto *a=before.at(x,y),*b=after.at(x,y);
            expect(a[3]==b[3],"The shade changed the alpha of the eye");
            if(!share) {++inside;expect(!std::memcmp(a,b,4),"A pixel inside the game's view changed");}
            dark+=share==1;
            for(int i=0;i<3;++i)worst=std::max(worst,std::abs(b[i]-a[i]*(1-ConeShade::darkest*share)));
        }
    }
    std::printf("Shade: %u pixels inside the game's view, untouched; %u fully outside; largest difference to the wanted share %.1f of 255.\n",inside,dark,worst);
    expect(inside>200000 && dark>200000,"The test sees only one side");
    expect(worst<9,"The shade has another strength than wanted");
    // A near thing beside the eye can be inside the game's view although
    // the direction to it is not. The game draws it.
    ConeShade::Constants c{};
    auto aside=look(80,0);aside.position[2]-=5.6f;
    ConeShade::prepare(aside,game,1,c);
    expect(ConeShade::outside(c,.5f,.5f,3)==0 && ConeShade::outside(c,.5f,.5f,60)>.9f,"The distance is not taken into account");
    Target target(gpu,w,h);
    expect(!shade.draw(gpu.device.Get(),gpu.ctx.Get(),target.view.Get(),w,h,look(0,0),game,0,nullptr),"A shade of nothing was drawn");
    std::puts("PASS: dark outside the game's view, soft at its edge, untouched inside, gently in and out.");
}

// While the headset's cameras show, greens keep out of the way of the colour
// key and still read as green. Every other colour stays, to the bit.
void testGreens() {
    Gpu gpu;
    GreenGuard guard;
    constexpr unsigned w=512,h=64;
    // Hue across, lightness and saturation down, then the opening at the left.
    std::vector<uint8_t> px(size_t(w)*h*4);
    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x) {
        const float hue=6.f*x/w,light=.25f+.75f*float(y%16)/15,most=.25f+.25f*float(y/16);
        const float c[]{std::clamp(std::abs(hue-3)-1,0.f,1.f),std::clamp(2-std::abs(hue-2),0.f,1.f),std::clamp(2-std::abs(hue-4),0.f,1.f)};
        auto* p=&px[4*(size_t(y)*w+x)];
        for(int i=0;i<3;++i)p[i]=x<8?0:uint8_t(255*light*(1-most*(1-c[i]))+.5f);
        p[3]=x<8?0:255;
    }
    Target target(gpu,w,h);
    const auto load=[&]{gpu.ctx->UpdateSubresource(target.texture.Get(),0,nullptr,px.data(),w*4,0);};
    load();
    const auto before=target.read();
    expect(!guard.draw(gpu.device.Get(),gpu.ctx.Get(),target.view.Get(),w,h,0) && target.read().rgba==before.rgba,"Strength 0 drew something");
    double last=1.e18;
    for(float strength:{.3f,.6f,1.f}) {
        load();
        expect(guard.draw(gpu.device.Get(),gpu.ctx.Get(),target.view.Get(),w,h,strength),"The greens were not moved");
        const auto after=target.read();
        double leadBefore=0,leadAfter=0;
        float worst=0;
        unsigned greens=0,turned=0;
        for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x) {
            const auto *a=before.at(x,y),*b=after.at(x,y);
            expect(a[3]==b[3],"The alpha of the eye changed");
            const int lead=a[1]-std::max(a[0],a[2]);
            if(lead<=7) {expect(!std::memcmp(a,b,4),"A colour that is not green changed");continue;}
            const float in[]{a[0]/255.f,a[1]/255.f,a[2]/255.f};
            float out[3];
            GreenGuard::move(in,strength,out);
            for(int i=0;i<3;++i)worst=std::max(worst,std::abs(out[i]*255-b[i]));
            if(lead<40)continue;
            ++greens;
            leadBefore+=lead;leadAfter+=std::max(0,b[1]-std::max(b[0],b[2]));
            turned+=b[1]+1<std::max(b[0],b[2]);
        }
        std::printf("Greens at %.0f %%: lead over red and blue %.0f %% of before, %u of %u no longer green, largest difference to the wanted colour %.1f.\n",
                    100*strength,100*leadAfter/leadBefore,turned,greens,worst);
        expect(greens>1000 && worst<=2,"The shader and the wanted colour disagree");
        expect(std::abs(leadAfter/leadBefore-(1-strength))<.12,"The lead of green has another size than wanted");
        expect(leadAfter<last,"More strength does not help more");
        last=leadAfter;
        expect(!turned,"A green turned into another colour");
    }
    // Neighbouring greens stay neighbours: no step at the change from
    // yellowish to bluish.
    float was[3]{};
    for(int i=0;i<=400;++i) {
        const float t=i/400.f,in[]{.55f*(1-t),.75f,.55f*t};
        float out[3];
        GreenGuard::move(in,.6f,out);
        if(i)for(int k=0;k<3;++k)expect(std::abs(out[k]-was[k])<.012f,"A step between two neighbouring greens");
        std::copy_n(out,3,was);
    }
    std::puts("PASS: greens lose their lead while the cameras show, everything else is untouched.");
}

// GPU time of the full-screen passes of one eye at full size.
template<class Draw> void cost(ID3D11Device* device,ID3D11DeviceContext* ctx,const char* what,Draw draw) {
    const auto query=[&](D3D11_QUERY kind) {
        const D3D11_QUERY_DESC d{kind,0};
        ComPtr<ID3D11Query> q;
        expect(SUCCEEDED(device->CreateQuery(&d,&q)),"Clock");
        return q;
    };
    std::vector<double> ms;
    for(int k=0;k<24;++k) {
        const auto rate=query(D3D11_QUERY_TIMESTAMP_DISJOINT),a=query(D3D11_QUERY_TIMESTAMP),b=query(D3D11_QUERY_TIMESTAMP);
        ctx->Begin(rate.Get());ctx->End(a.Get());
        draw();
        ctx->End(b.Get());ctx->End(rate.Get());ctx->Flush();
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT hz{};
        UINT64 from=0,to=0;
        while(ctx->GetData(rate.Get(),&hz,sizeof hz,0)==S_FALSE)Sleep(0);
        while(ctx->GetData(a.Get(),&from,sizeof from,0)==S_FALSE)Sleep(0);
        while(ctx->GetData(b.Get(),&to,sizeof to,0)==S_FALSE)Sleep(0);
        if(k>=8 && !hz.Disjoint)ms.push_back(1000.*double(to-from)/double(hz.Frequency));
    }
    std::sort(ms.begin(),ms.end());
    expect(!ms.empty(),"No time was measured");
    std::printf("%s: %.3f ms for one eye of 3036 x 3036, median of %zu.\n",what,ms[ms.size()/2],ms.size());
}
int costs() {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    if(!vr::test::create(false,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,&device,&ctx) || !vr::test::hardware(device.Get()))return 77;
    constexpr unsigned side=3036;
    D3D11_TEXTURE2D_DESC t{};
    t.Width=t.Height=side;t.ArraySize=t.MipLevels=t.SampleDesc.Count=1;
    ComPtr<ID3D11Texture2D> eye,z;
    ComPtr<ID3D11RenderTargetView> target,far_;
    ComPtr<ID3D11ShaderResourceView> depth;
    t.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;t.BindFlags=D3D11_BIND_RENDER_TARGET;
    bool ok=SUCCEEDED(device->CreateTexture2D(&t,nullptr,&eye)) && SUCCEEDED(device->CreateRenderTargetView(eye.Get(),nullptr,&target));
    t.Format=DXGI_FORMAT_R16_FLOAT;t.BindFlags|=D3D11_BIND_SHADER_RESOURCE;
    ok=ok && SUCCEEDED(device->CreateTexture2D(&t,nullptr,&z)) && SUCCEEDED(device->CreateRenderTargetView(z.Get(),nullptr,&far_)) &&
        SUCCEEDED(device->CreateShaderResourceView(z.Get(),nullptr,&depth));
    expect(ok,"Full size eye");
    const float grey[]{.2f,.35f,.2f,1},metres[]{.08f/20,0,0,0};
    ctx->ClearRenderTargetView(target.Get(),grey);ctx->ClearRenderTargetView(far_.Get(),metres);
    ConeShade shade;
    for(float yaw:{0.f,60.f,150.f}) {
        auto e=look(yaw,0);e.position[2]-=5.6f;
        const auto name="Shade, head turned "+std::to_string(int(yaw))+" degrees";
        cost(device.Get(),ctx.Get(),name.c_str(),[&]{
            expect(shade.draw(device.Get(),ctx.Get(),target.Get(),side,side,e,{1.24f,.70f},1,depth.Get()),"The shade was not drawn");
        });
    }
    ctx->ClearRenderTargetView(target.Get(),grey);
    GreenGuard guard;
    cost(device.Get(),ctx.Get(),"Greens, a wholly green picture",[&]{
        expect(guard.draw(device.Get(),ctx.Get(),target.Get(),side,side,.6f),"The greens were not moved");
    });
    return 0;
}

// For a person to look at. Both eyes over a test world, a bright sky and black.
void picture(const char* path,unsigned size,bool minimised,const wchar_t* key=nullptr,pane::Refusal why={}) {
    Gpu gpu;
    FocusNoticePainter painter;
    expect(painter.init(gpu.device.Get(),key),"The notice could not be prepared");
    Scene scene;scene.init(gpu.device.Get());
    std::vector<Image> images;
    const auto place=[](float x) {
        auto e=look(0,-6,0,x);
        e.position[1]=1.7f;e.position[2]=2.5f;
        e.left=-1.4f;e.right=1.4f;e.up=1.4f;e.down=-1.4f;
        return e;
    };
    for(int eye=0;eye<4;++eye) {
        const auto l=place(-.032f),r=place(.032f);
        const auto& e=eye==1?r:l;
        Target t(gpu,size,size);
        if(eye<2)scene.draw(gpu.ctx.Get(),t.view.Get(),size,size,e);
        else if(eye==2)t.clear(.80f,.90f,1);
        else t.clear(0,0,0);
        auto at=shown(l,r,1,1,2.2f,minimised);
        at.why=why;
        painter.draw(gpu.ctx.Get(),t.view.Get(),size,size,e,1,at);
        images.push_back(t.read());
    }
    std::ofstream out(path,std::ios::binary);
    out<<"P6\n"<<size*4<<' '<<size<<"\n255\n";
    for(unsigned y=0;y<size;++y)for(const auto& i:images)for(unsigned x=0;x<size;++x)
        out.write(reinterpret_cast<const char*>(i.at(x,y)),3);
}

// ---------------------------------------------- the real headset thread
std::atomic<unsigned> amber[2]{};
void count(unsigned eye,const uint8_t* data,unsigned w,unsigned h,unsigned pitch) noexcept {
    unsigned n=0;
    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x) {
        const auto* p=data+size_t(y)*pitch+x*4;
        n+=p[0]>p[2]+60;
    }
    amber[eye&1]=n;
}
void session() {
    Gpu gpu;
    ComPtr<IDXGIDevice> dx;ComPtr<IDXGIAdapter> adapter;DXGI_ADAPTER_DESC about{};
    check(gpu.device.As(&dx),"Software device");check(dx->GetAdapter(&adapter),"Software adapter");
    check(adapter->GetDesc(&about),"Adapter");
    // Stands in for the game window. Never shown, never in front.
    const HWND window=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"",WS_POPUP,0,0,64,64,nullptr,nullptr,nullptr,nullptr);
    expect(window!=nullptr,"No test window");
    D3D11_TEXTURE2D_DESC d{};
    d.Width=640;d.Height=360;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    std::vector<uint32_t> blue(640*360,0xff804020u);
    const D3D11_SUBRESOURCE_DATA initial{blue.data(),640*4,0};
    ComPtr<ID3D11Texture2D> picture;
    check(gpu.device->CreateTexture2D(&d,&initial,&picture),"Game picture");
    fake::reset(about.AdapterLuid);
    fake::observePixels(count);
    Session xr;
    Settings s;s.immersive=true;s.eyePixels=1000; // enough to resolve the thin ring
    xr.selectGeometry(true);
    xr.start(about.AdapterLuid,s);
    bool feeding=true;
    const auto until=[&](auto ready,unsigned ms,const char* why) {
        const auto end=GetTickCount64()+ms;
        while(!ready()) {
            const auto state=xr.status();
            if(state.error)throw std::runtime_error(state.message);
            expect(fake::valid() && GetTickCount64()<end,why);
            if(feeding && xr.capturing()) {xr.bridge.publish(picture.Get(),-1,-1);gpu.ctx->Flush();}
            Sleep(8);
        }
    };
    until([&]{return xr.status().stagePairs>5;},8000,"True VR never showed the game");
    expect(!amber[0] && !amber[1] && !xr.focus().lost,"A notice without a game window");
    xr.gameWindow(window);
    until([&]{return amber[0]>20 && amber[1]>20;},8000,"The notice never reached both eyes");
    expect(xr.focus().lost,"Focus state and notice disagree");
    // The game stops presenting. The notice belongs to the headset thread.
    feeding=false;
    const auto pairs=xr.status().stagePairs;
    const auto stopped=GetTickCount64();
    until([&]{return GetTickCount64()-stopped>1600;},4000,"Clock");
    expect(xr.status().stagePairs>pairs+10 && amber[0]>20 && amber[1]>20,"The notice stopped with the game");
    s.focusNotice=false;xr.configure(s);
    until([&]{return !amber[0] && !amber[1];},4000,"The switch did not remove the notice");
    s.focusNotice=true;xr.configure(s);
    until([&]{return amber[0]>20 && amber[1]>20;},8000,"The switch did not bring the notice back");
    xr.gameWindow(nullptr);
    until([&]{return !amber[0] && !amber[1] && !xr.focus().lost;},4000,"The notice stayed after the return");
    xr.requestStop();xr.join();
    fake::observePixels(nullptr);
    expect(!xr.status().error && fake::valid() && fake::clean(),"The session did not end cleanly");
    DestroyWindow(window);
    std::puts("PASS: notice in both eyes from the headset thread, also while the game is silent, and gone on return.");
}
} // namespace

int main(int argc,char** argv) try {
    if(argc==2 && !std::strcmp(argv[1],"--cost"))return costs();
    if(argc>=3 && !std::strcmp(argv[1],"--picture")) {
        const std::string kind=argc>4?argv[4]:""; // empty, minimized, key, another, kept, admin
        using R=pane::Refusal;
        const auto why=kind=="another"?R::Another:kind=="kept"?R::KeptFocus:kind=="admin"?R::ElevatedFront:R::None;
        const bool plain=kind.empty() || kind[0]=='m';
        picture(argv[2],argc>3?unsigned(std::stoul(argv[3])):1100u,!kind.empty() && plain,plain?nullptr:L"Ctrl+Alt+W",why);
        return 0;
    }
    if(argc==2 && !std::strcmp(argv[1],"--session")) {session();return 0;}
    testWatch();testTiming();testFollow();testStage();
    std::puts("PASS: detection, timing, dead zone, wrap-around, level horizon and patience.");
    testEyes();testQuiet();testCone();testGreens();
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
