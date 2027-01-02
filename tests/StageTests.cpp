// The map, loading pictures and Nexus windows inside the headset. Uses two
// software devices and no headset, game or Nexus.
#include "CurvedScreen.h"
#include "Brand.h"
#include "FlatNotice.h"
#include "MenuCapture.h"
#include "MenuFeed.h"
#include "PanelCapture.h"
#include "VrStage.h"
#include "WorldStereo.h"
#include "FrameLens.h"
#include "imgui.h"
#ifdef GW2VR_TEST_ADDON_WINDOWS
#include "backends/imgui_impl_dx11.h"
#include "MapStudy.h"
#endif
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <atomic>
#include <chrono>
#include <future>
#include <stdexcept>
#include <vector>

namespace vr {
// Hold exactly the strong reference that Reader::update takes under lock.
// The test wrapper reports the thread dropping the original game owner.
// Measuring COM refcounts or the driver's eventual deallocation is ambiguous.
struct MenuFeedOwnerTest {
    static auto pin(MenuFeed& feed) {
        std::lock_guard guard(feed.lock_);
        return feed.shared_;
    }
    static void watch(MenuFeed& feed,std::atomic<DWORD>& dropped) {
        std::lock_guard guard(feed.lock_);
        auto game=feed.shared_;
        feed.shared_=std::shared_ptr<MenuFeed::Shared>(game.get(),
            [game,&dropped](MenuFeed::Shared*) mutable noexcept {
                game.reset();
                dropped.store(GetCurrentThreadId());
            });
    }
};
}

using namespace vr;
using Microsoft::WRL::ComPtr;
namespace {
void expect(bool ok,const char* message) {if(!ok)throw std::runtime_error(message);}

void testWorldStereo() {
    // Upright, rolled onto the side, facing back and moving diagonally.
    // Use different eye frusta to catch accidentally replacing the optics.
    unsigned checks=0;
    for(float scale:{.6f,1.f,1.45f})for(int i=0;i<360;++i) {
        const float yaw=.0174532925f*i, roll=.7f*yaw;
        const float right[]{std::cos(yaw)*std::cos(roll),std::sin(roll),-std::sin(yaw)*std::cos(roll)};
        const float middle[]{.11f*std::sin(roll),.07f*std::sin(yaw),.21f*std::cos(yaw)};
        Eye a,b;
        a.left=-1.15f;b.right=1.05f;
        a.orientation[1]=std::sin(.5f*yaw);a.orientation[3]=std::cos(.5f*yaw);
        b.orientation[2]=std::sin(.5f*roll);b.orientation[3]=std::cos(.5f*roll);
        for(unsigned j=0;j<3;++j) {
            a.position[j]=(middle[j]-.032f*right[j])/scale;
            b.position[j]=(middle[j]+.032f*right[j])/scale;
        }
        const WorldStereo pair(a,b,118),flat(a,b,100);
        const auto& l=pair.eyes[0];
        const auto& r=pair.eyes[1];
        expect(std::abs(scale*pair.offset(0).scene+.03776f)<1e-6f &&
               std::abs(scale*pair.offset(1).scene-.03776f)<1e-6f &&
               std::abs(scale*pair.offset(1).hand-.032f)<1e-6f &&
               std::abs(scale*pair.offset(0).hand+.032f)<1e-6f,
               "The world and hand baselines were coupled");
        expect(!std::memcmp(&flat.eyes[0],&a,sizeof a) && !std::memcmp(&flat.eyes[1],&b,sizeof b) &&
               flat.offset(0).scene==flat.offset(0).hand && flat.offset(1).scene==flat.offset(1).hand,
               "Non-game views changed their physical baseline");
        for(unsigned j=0;j<3;++j) {
            expect(std::abs(.5f*scale*(l.position[j]+r.position[j])-middle[j])<1e-6f,
                   "Widening the eyes moved the head");
            expect(std::abs(scale*(r.position[j]-l.position[j])-.07552f*right[j])<1e-6f,
                   "True VR eye spacing changed during head motion");
        }
        expect(l.left==a.left && r.right==b.right &&
               !std::memcmp(l.orientation,a.orientation,sizeof a.orientation) &&
               !std::memcmp(r.orientation,b.orientation,sizeof b.orientation),
               "Eye spacing changed the angle or optics");
        ++checks;
    }
    // Different wearers, different view origins, and canted optics. The
    // baseline comes from the two positions, never an assumed IPD or width.
    for(float mm:{52.f,58.f,64.f,70.f,76.f})for(unsigned percent=100;percent<=120;++percent) {
        Eye l,r;
        const float half=mm*.0005f;
        l.position[0]=.70f-half*.6f;r.position[0]=.70f+half*.6f;
        l.position[2]=-.4f-half*.8f;r.position[2]=-.4f+half*.8f;
        l.orientation[1]=-.05f;r.orientation[1]=.05f;
        l.orientation[3]=r.orientation[3]=std::sqrt(.9975f);
        const WorldStereo pair(l,r,percent);
        const auto* p=pair.eyes[0].position;
        const auto* q=pair.eyes[1].position;
        expect(std::abs(1000.f*std::hypot(q[0]-p[0],q[2]-p[2])-mm*percent*.01f)<.0003f &&
               pair.eyes[0].orientation[1]==l.orientation[1] && pair.eyes[1].orientation[1]==r.orientation[1],
               "Stereo depth depends on one device");
    }
    expect(WorldStereo::gain(0)==1 && WorldStereo::gain(121)==1 && WorldStereo::gain(~0u)==1,
           "An invalid profile value exaggerated the eye spacing");
    const WorldStereo mono(Eye{},Eye{},118);
    expect(!mono.offset(0).scene && !mono.offset(1).hand,"Invented a missing baseline");
    std::printf("PASS: %u stereo poses at 75.52 mm in the world and 64 mm at the hand.\n",checks);
}

struct Gpu {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    Gpu() {
        expect(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
                                           &device,nullptr,&ctx)),"No software device");
    }
    ComPtr<ID3D11Texture2D> texture(unsigned w,unsigned h,DXGI_FORMAT format,UINT bind,const void* data=nullptr) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Format=format;d.BindFlags=bind;
        const D3D11_SUBRESOURCE_DATA initial{data,w*4,0};
        ComPtr<ID3D11Texture2D> result;
        expect(SUCCEEDED(device->CreateTexture2D(&d,data?&initial:nullptr,&result)),"Test texture");
        return result;
    }
    std::vector<uint32_t> read(ID3D11Texture2D* source) {
        D3D11_TEXTURE2D_DESC d{};source->GetDesc(&d);
        d.Usage=D3D11_USAGE_STAGING;d.BindFlags=d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> copy;
        expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&copy)),"Readback");
        ctx->CopyResource(copy.Get(),source);
        D3D11_MAPPED_SUBRESOURCE m{};
        expect(SUCCEEDED(ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&m)),"Map readback");
        std::vector<uint32_t> out(size_t(d.Width)*d.Height);
        for(UINT y=0;y<d.Height;++y)
            std::memcpy(out.data()+size_t(y)*d.Width,static_cast<const uint8_t*>(m.pData)+size_t(y)*m.RowPitch,d.Width*4);
        ctx->Unmap(copy.Get(),0);
        return out;
    }
};
// One headset eye with an sRGB target, like the real swapchains.
struct Target {
    Gpu& gpu;
    unsigned w,h;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11RenderTargetView> view;
    Target(Gpu& g,unsigned width,unsigned height) : gpu(g),w(width),h(height) {
        texture=gpu.texture(w,h,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
        expect(SUCCEEDED(gpu.device->CreateRenderTargetView(texture.Get(),nullptr,&view)),"Eye view");
    }
    void clear(float r=0,float g=0,float b=0) {
        const float c[]{r,g,b,1};
        gpu.ctx->ClearRenderTargetView(view.Get(),c);
    }
    std::vector<uint32_t> read() {return gpu.read(texture.Get());}
};
unsigned channel(uint32_t v,int c) {return (v>>(8*c))&255;}
int difference(uint32_t a,uint32_t b) {
    int n=0;
    for(int c=0;c<3;++c)n=std::max(n,std::abs(int(channel(a,c))-int(channel(b,c))));
    return n;
}
Eye eye(float yaw,float pitch,float x=0) {
    Eye e;
    const float sy=std::sin(yaw/2),cy=std::cos(yaw/2),sp=std::sin(pitch/2),cp=std::cos(pitch/2);
    const float q[]{cy*sp,sy*cp,-sy*sp,cy*cp};
    std::copy_n(q,4,e.orientation);
    e.position[0]=x;
    e.left=-1.25f;e.right=1.05f;e.up=1.1f;e.down=-1.2f;
    return e;
}

void testLogic() {
    using P=GamePanel;
    VrStage s;
    uint64_t now=1000;
    VrStage::Input in{};
    auto run=[&](unsigned ms) {
        VrStage::View v{};
        for(const auto end=now+ms;now<end;) {now+=11;in.now=now;v=s.step(in);}
        return v;
    };
    // Startup. The game's own picture appears on the pane in the room.
    in.color=true;
    auto v=run(11);
    expect(v.room==1 && v.pane<.2f && s.takesImage(),"Startup did not begin in the room");
    v=run(400);
    expect(v.room==1 && v.pane==1 && s.takesImage(),"Startup picture missing");
    // First live pair. Both fade away and the last picture is kept.
    in.live=in.scene=true;
    v=run(110);
    expect(v.pane>0 && v.pane<1 && v.room<1 && !s.takesImage(),"Arrival cut or reused the live game image");
    v=run(300);
    expect(!v.covered(),"The live world stayed covered");
    // Map. Nothing covers the held scene during the first half of the
    // swoop. The pane is complete once the map is open.
    in.live=false;in.panel=P::WorldMap;in.open=.2f;
    v=run(200);
    expect(!v.covered() && s.takesImage(),"The opening swoop was shown");
    in.open=1;
    v=run(400);
    expect(v.pane==1 && std::abs(v.room-VrStage::mapRoom)<.001f,"Open map did not keep the world behind it");
    in.open=.3f;
    v=run(400);
    expect(!v.covered(),"Closing map stayed in front");
    // The flat world must never reach the pane between map and live pair.
    in.panel=P::Ordinary;in.open=1;
    for(uint64_t ms=0;ms+100<VrStage::patienceMs;ms+=11) {
        v=run(11);
        expect(!v.covered() && !s.takesImage(),"The flat world flashed after the map");
    }
    v=run(VrStage::patienceMs);
    expect(v.pane==1 && s.takesImage(),"A failed return left a still picture without the game");
    in.live=true;v=run(500);
    expect(!v.covered(),"Late return stayed covered");
    // Travel through the map. The scene is retired under the picture.
    in.live=false;in.panel=P::WorldMap;v=run(500);
    in.panel=P::Loading;in.scene=false;v=run(11);
    expect(v.room==1 && v.pane==1 && s.takesImage(),"Loading left an empty view");
    in.panel=P::Ordinary;in.travel=true;v=run(900);
    expect(v.room==1 && v.pane==1 && !s.takesImage(),"Arrival replaced the loading picture");
    // A complete pair is ready but the loading picture is still held.
    in.scene=true;v=run(100);
    expect(v.room==1 && v.pane==1 && !s.takesImage(),"The arriving world leaked");
    in.travel=false;in.live=true;v=run(11);
    expect(v.pane>.8f && v.room>.8f,"Arrival was a hard cut");
    v=run(400);
    expect(!v.covered(),"Arrival never finished");
    // The game stalls while playing: no image at all, the scene remains.
    in.live=in.color=false;v=run(1500);
    expect(!v.covered() && !s.takesImage(),"A stall covered the held scene");
    // A long gap between headset frames is one small step, not a jump.
    in.color=true;in.panel=P::WorldMap;now+=60000;in.now=now;v=s.step(in);
    expect(v.pane<.2f,"A suspended headset jumped");
    // When a mode change has retired the last world on an open map,
    // closing the map must not show a flat city during the next calibration.
    s.reset();in={};in.color=true;in.panel=P::WorldMap;in.incoming=PanelLayers::Map;
    v=run(300);
    expect(v.pane==1 && s.takesImage(),"Did not accept the map after a mode change");
    in.stored=in.incoming;in.incoming={};in.open=.2f;
    v=run(500);
    expect(v.pane==1 && !s.takesImage(),"Town replaced the map on the way out");
    in.panel=P::Ordinary;
    v=run(6000);
    expect(v.pane==1 && !s.takesImage(),"Flat city during a cold return");
    in.scene=in.live=true;
    v=run(300);
    expect(!v.covered() && !s.takesImage(),"Complete pair did not replace map");
    // Observed on a warm map close. GW2's swoop finishes over the
    // cached city, which is retired before the next pair is available.
    // The map used to vanish, fade back to 86%, then vanish again.
    s.reset();in={};in.color=in.scene=true;in.panel=P::WorldMap;
    in.incoming=PanelLayers::Map;v=run(500);
    in.stored=in.incoming;in.incoming={};
    for(unsigned i=0;i<55;++i) {
        in.open=1.f-float(i)/54;
        v=run(11);
        expect(v.pane==1 && !s.takesImage(),"Held scene began a premature map fade");
    }
    expect(v.room==1,"The old scene was visible when the game retired it");
    in.panel=P::Ordinary;in.scene=false;
    v=run(168);
    expect(v.pane==1 && v.room==1 && !s.takesImage(),"Map blinked on loss of the city");
    in.scene=true;
    for(unsigned i=0;i<26;++i) {
        in.live=i!=4 && i!=5;
        const auto before=v.pane;
        v=run(11);
        expect(v.pane<=before && !s.takesImage(),"Map reappeared during the fade into stereo");
    }
    expect(!v.covered(),"Warm return did not finish");
    // Unknown layers on a still-open map must follow the game again
    // after a bounded gap, without affecting the cold return above.
    in={};in.color=true;in.panel=P::WorldMap;in.stored=PanelLayers::Map;
    v=run(710);
    expect(!s.takesImage(),"Accepted the outgoing city while the map flag was stale");
    v=run(260);
    expect(s.takesImage(),"An unsupported map zoom stayed frozen");
    for(bool theater:{false,true}) {
        s.reset();in={};in.color=true;in.theater=theater;in.panel=P::CharacterSelect;
        in.incoming=PanelLayers::Portrait;v=run(310);
        expect(s.takesImage(),"The carousel was not accepted");
        in.stored=in.incoming;in.incoming={};in.panel=theater?P::Ordinary:P::Loading;
        v=run(340);
        expect(v.pane==1 && !s.takesImage(),"A short painting switch went black");
        in.incoming=PanelLayers::Loading;in.panel=P::Loading;v=run(11);
        expect(s.takesImage(),"Delayed a real loading card");
        in.incoming={};v=run(550);
        expect(s.takesImage(),"A change of painting held the old screen forever");
    }
    in={};in.color=true;in.stored=PanelLayers::Map;
    in.live=in.scene=false;
    in.panel=P::Loading;in.incoming=PanelLayers::Loading;
    v=run(300);
    expect(v.pane==1 && s.takesImage(),"Travel painting did not replace map");
    in.panel=P::CharacterSelect;in.incoming=PanelLayers::Portrait;
    v=run(300);
    expect(v.pane==1 && s.takesImage(),"Character select was blocked by held art");
    std::puts("PASS: startup, map, travel, arrival, stall and failed return without a flat screen.");
}

std::vector<uint32_t> chart(unsigned w,unsigned h) {
    // Smooth, asymmetric colours identify every position on the sheet.
    std::vector<uint32_t> p(size_t(w)*h);
    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)
        p[size_t(y)*w+x]=0xff000000u|(40+x*180/w)|((40+y*180/h)<<8)|((60+(x+y)*140/(w+h))<<16);
    return p;
}
// Exercise the same DrawIndexed observer as the game. Each native paint
// leaves a different colour. Read every row back to catch incorrect draw
// boundaries, cross-target copies, missing strips and cross-frame reuse.
void testCapture(Gpu& game,Gpu& other) {
    using L=PanelLayers;
    constexpr unsigned w=320,h=180;
    const auto format=DXGI_FORMAT_B8G8R8A8_UNORM;
    const auto make=[&](unsigned width,unsigned height) {
        return game.texture(width,height,format,D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE);
    };
    const auto surface=make(w,h),final=make(w,h),swatch=make(4,4),art=make(1024,512),
        edge=make(1024,32),icon=make(16,32),offscreen=make(64,64);
    auto* ctx=game.ctx.Get();
    ComPtr<ID3D11Buffer> vb;
    D3D11_BUFFER_DESC d{};
    d.ByteWidth=512;d.BindFlags=D3D11_BIND_VERTEX_BUFFER;
    expect(SUCCEEDED(game.device->CreateBuffer(&d,nullptr,&vb)),"Panel input");
    PanelCapture collector;
    auto start=[&](bool map=false){collector.begin(game.device.Get(),w,h,map);};
    auto draw=[&](const ComPtr<ID3D11Texture2D>& dest,unsigned stride,const ComPtr<ID3D11Texture2D>& source,
                  unsigned fill,unsigned count=6) {
        ComPtr<ID3D11RenderTargetView> out;
        ComPtr<ID3D11ShaderResourceView> in;
        expect(SUCCEEDED(game.device->CreateRenderTargetView(dest.Get(),nullptr,&out)),"Panel output");
        expect(SUCCEEDED(game.device->CreateShaderResourceView(source.Get(),nullptr,&in)),"Panel source");
        ctx->OMSetRenderTargets(1,out.GetAddressOf(),nullptr);
        ctx->PSSetShaderResources(0,1,in.GetAddressOf());
        const UINT offset=0;
        ctx->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
        PanelCapture::observe(other.ctx.Get(),count);
        PanelCapture::observe(ctx,count);
        ComPtr<ID3D11RenderTargetView> bound;
        ctx->OMGetRenderTargets(1,&bound,nullptr);
        expect(bound==out,"The collector changed game state");
        const float colour[]{fill/255.f,0,0,1};
        ctx->ClearRenderTargetView(out.Get(),colour);
    };
    auto check=[&](L layers,std::initializer_list<unsigned> values){
        collector.finish();
        expect(collector.layers()==layers && values.size()==unsigned(layers),"Wrong screen pass");
        if(!values.size()){expect(!collector.pixels(),"Stale panel");return;}
        const auto pixels=game.read(collector.pixels());
        unsigned i=0;
        for(auto value:values) {
            const size_t from=size_t(i++)*w*h;
            expect(channel(pixels.at(from),2)==value && channel(pixels.at(from+w*h-1),2)==value,
                   "Wrong pixels in a panel row");
        }
    };
    for(bool map:{false,true}) {
        start(map);
        draw(surface,56,swatch,1);
        draw(surface,56,art,2);
        draw(surface,56,edge,3);
        draw(surface,56,edge,4);
        draw(surface,map?80:32,icon,5);
        check(L::Loading,{4});
    }
    start(true);
    draw(surface,72,art,7);
    draw(surface,64,art,8);
    draw(offscreen,32,art,9);
    draw(surface,32,icon,10);
    draw(final,32,icon,11);
    draw(final,32,surface,12);
    draw(final,32,icon,13);
    check(L::Map,{8,12});
    for(unsigned cards:{14,10}) {
        start();
        for(unsigned i=1;i<=cards;++i)draw(surface,72,art,i);
        draw(offscreen,56,icon,19,150);
        draw(surface,40,icon,20,48);
        draw(surface,56,icon,21,24);
        draw(final,12,surface,22);
        draw(final,12,art,23);
        draw(final,32,icon,24);
        check(L::Portrait,{2,cards==14?10u:7u,cards,21,23});
    }
    // A new theme starts with a longer run of masks. Don't invert
    // the first two banks when the last theme had a shorter prelude.
    start();
    for(unsigned i=1;i<=12;++i)draw(surface,72,i<8?icon:art,i);
    draw(surface,56,icon,20,48);
    draw(final,12,surface,21);
    draw(final,32,icon,22);
    check(L::Portrait,{8,8,12,20,21});
    start(true);
    draw(surface,72,art,1);draw(surface,32,icon,2);
    check(L::None,{});
    start(true);
    draw(final,32,surface,3);draw(final,32,icon,4);
    check(L::None,{});
    start();
    draw(surface,56,swatch,1);draw(final,56,art,2);draw(final,32,icon,3);
    check(L::None,{});
    collector.reset();
    ctx->ClearState();
    std::puts("PASS: Loading matte, map tiles, markers, three landscape depths and actor passes stay in one frame.");
}
// A narrow green plate sits exactly behind a red one and in front of
// blue. No centre-camera pixel contains any green. A shifted flat image,
// including a depth warp, cannot reveal opposite sides of the hidden plate.
// Exercise a real transfer with a non-trivial UV transform, blending,
// fractional texels and the client's own viewport. The reference is the
// game's same shader with and without the pin. Require exact equality.
namespace scaledMap {
// Exercise actual scaled rows through the headset compositor. A passing
// draw count alone could still mean a flat marker or a marker on a menu.
void measuredPair(Gpu& eyeGpu,unsigned w,unsigned h,const std::vector<uint32_t>& rows) {
    constexpr auto fmt=DXGI_FORMAT_B8G8R8A8_UNORM;
    const auto image=eyeGpu.texture(w,h*2,fmt,D3D11_BIND_SHADER_RESOURCE,rows.data());
    ComPtr<ID3D11ShaderResourceView> view;
    auto* dev=eyeGpu.device.Get();auto* c=eyeGpu.ctx.Get();
    expect(SUCCEEDED(dev->CreateShaderResourceView(image.Get(),nullptr,&view)),"Map test transport");
    PanelImages layers;
    expect(layers.store(dev,c,view.Get(),PanelLayers::Map,w,h),"Map row storage");
    std::vector<uint32_t> top(rows.begin()+size_t(w)*h,rows.end());
    // Place the menu after the captured map. Its position differs from
    // the original shader's UV transform on the paper and pin.
    for(unsigned y=h/2-14;y<h/2+14;++y)
        for(unsigned x=w/2+176;x<w/2+204;++x)top[size_t(y)*w+x]=0xffeeeeeeu;
    auto ready=eyeGpu.texture(w,h,fmt,D3D11_BIND_SHADER_RESOURCE,top.data());
    ScreenImage screen;
    CurvedScreen compositor;
    expect(screen.store(dev,c,ready.Get()) && compositor.init(dev),"Map display");
    CurvedScreen::Sheet sheet;
    sheet.image=screen.view();sheet.width=w;sheet.height=h;
    sheet.panel=PanelSurface::flat(float(w)/h,2.8f,2.f,0);
    constexpr unsigned cw=400,ch=120;
    Target target(eyeGpu,cw,ch);
    for(auto res:{1821u,3036u}){
        double extra[3]{},theory[3]{};
        for(unsigned side=0;side<2;++side){
            const auto& lens=audit::frameLenses[side];
            const auto fx=res/(lens.right-lens.left),fy=res/(lens.up-lens.down);
            // Keep the measured focal length and IPD. Render just the
            // rectangular region around the three marks in both eyes.
            Eye e{};e.position[0]=lens.x;
            e.left=-(e.right=.5f*cw/fx);e.down=-(e.up=.5f*ch/fy);
            for(unsigned lifted=0;lifted<2;++lifted){
                target.clear();sheet.images=lifted?&layers:nullptr;sheet.rightEye=side!=0;
                expect(compositor.sheet(c,target.view.Get(),cw,ch,e,sheet),"Map eye");
                const auto rgb=target.read();
                for(unsigned i=0;i<3;++i){
                    const double u=i==0?(.5-.063-.031)/.947:i==1?(.5-.031)/.947:.5+190./w;
                    const double distance=i?PanelSurface::hand(sheet.panel,PanelLayers::Map,i==2).metres:2.;
                    const double px=cw*.5+fx*((u-.5)*1.4-lens.x/(lifted?distance:2.));
                    double weight=0,sum=0;
                    const auto mid=int(std::round(px));
                    for(int y=ch/2-22;y<ch/2+22;++y)for(int x=mid-16;x<mid+16;++x){
                        const float v=std::max(0.f,float(channel(rgb.at(size_t(y)*cw+x),0))-45.f);
                        weight+=v;sum+=(x+.5)*v;
                    }
                    expect(weight>160,"Missing map dot");
                    const double sign=(side==lifted?-1.:1.);
                    extra[i]+=sign*sum/weight;
                    theory[i]+=sign*px;
                }
            }
        }
        std::printf("Scaled map %u. Tile %.3f, pin %.3f, menu %.3f px above flat, expected %.3f and %.3f.\n",
                    res,extra[0],extra[1],extra[2],theory[1],theory[2]);
        expect(std::abs(extra[0])<.10 && extra[1]>.30 && extra[2]>extra[1]*2 &&
               std::abs(extra[1]-theory[1])<.15 && std::abs(extra[2]-theory[2])<.15,
               "Scaled marker is off its ray or assigned to the wrong plane");
    }
}
unsigned calls{};
void STDMETHODCALLTYPE issue(ID3D11DeviceContext* c,UINT n,UINT first,INT base) {
    ++calls;
    c->DrawIndexed(n,first,base);
}
void test(Gpu& gpu,Gpu* optics=nullptr) {
    using L=PanelLayers;
    auto* dev=gpu.device.Get();auto* c=gpu.ctx.Get();
    c->ClearState();
    const auto fmt=DXGI_FORMAT_B8G8R8A8_UNORM;
    const auto drawFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    constexpr char source[]=R"(
        struct V { float4 pos:SV_Position; float2 uv:TEXCOORD0; };
        V vs(uint id:SV_VertexID){
            float2 corner=float2((id-1)&1,(id-1)>>1);
            V o;o.pos=float4(corner*float2(2,-2)+float2(-1,1),0,1);
            o.uv=.031+corner*.947;return o;
        }
        Texture2D<float4> picture:register(t0);
        SamplerState sampler0:register(s0);
        float4 ps(V i):SV_Target {
            float3 rgb=picture.Sample(sampler0,i.uv).rgb;
            return float4(rgb*.83+.033,.78);
        }
    )";
    auto compile=[&](const char* name,const char* model) {
        ComPtr<ID3DBlob> blob;
        expect(SUCCEEDED(D3DCompile(source,sizeof(source)-1,nullptr,nullptr,nullptr,name,model,0,0,&blob,nullptr)),
               "Map transfer programs");
        return blob;
    };
    const auto vs=compile("vs","vs_5_0"),ps=compile("ps","ps_5_0");
    ComPtr<ID3D11VertexShader> vertex;ComPtr<ID3D11PixelShader> pixel;
    expect(SUCCEEDED(dev->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,&vertex)) &&
           SUCCEEDED(dev->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&pixel)),"Map programs");
    c->VSSetShader(vertex.Get(),nullptr,0);c->PSSetShader(pixel.Get(),nullptr,0);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const uint16_t indices[]={0,0,0,0,1,2,1,3,2};
    D3D11_SUBRESOURCE_DATA init{indices};
    D3D11_BUFFER_DESC bd{};bd.ByteWidth=sizeof(indices);bd.BindFlags=D3D11_BIND_INDEX_BUFFER;
    ComPtr<ID3D11Buffer> index,vb;
    expect(SUCCEEDED(dev->CreateBuffer(&bd,&init,&index)),"Map indices");
    bd.ByteWidth=512;bd.BindFlags=D3D11_BIND_VERTEX_BUFFER;
    expect(SUCCEEDED(dev->CreateBuffer(&bd,nullptr,&vb)),"Map vertices");
    c->IASetIndexBuffer(index.Get(),DXGI_FORMAT_R16_UINT,0);
    D3D11_SAMPLER_DESC sm{};sm.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sm.AddressU=sm.AddressV=sm.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sm.ComparisonFunc=D3D11_COMPARISON_NEVER;sm.MaxLOD=D3D11_FLOAT32_MAX;
    ComPtr<ID3D11SamplerState> sample;
    expect(SUCCEEDED(dev->CreateSamplerState(&sm,&sample)),"Map sampler");
    c->PSSetSamplers(0,1,sample.GetAddressOf());
    D3D11_BLEND_DESC blend{};
    blend.RenderTarget[0]={TRUE,D3D11_BLEND_SRC_ALPHA,D3D11_BLEND_INV_SRC_ALPHA,D3D11_BLEND_OP_ADD,
                            D3D11_BLEND_ONE,D3D11_BLEND_ZERO,D3D11_BLEND_OP_ADD,D3D11_COLOR_WRITE_ENABLE_ALL};
    ComPtr<ID3D11BlendState> fade;
    expect(SUCCEEDED(dev->CreateBlendState(&blend,&fade)),"Map opacity");
    c->OMSetBlendState(fade.Get(),nullptr,~0u);
    const auto input=[&](const auto& tex){
        ComPtr<ID3D11ShaderResourceView> view;
        expect(SUCCEEDED(dev->CreateShaderResourceView(tex.Get(),nullptr,&view)),"Map read view");
        return view;
    };
    const auto output=[&](const auto& tex){
        ComPtr<ID3D11RenderTargetView> view;
        expect(SUCCEEDED(dev->CreateRenderTargetView(tex.Get(),nullptr,&view)),"Map write view");
        return view;
    };
    const auto stamp=input(gpu.texture(32,32,fmt,drawFlags));
    PanelCapture capture;
    struct Extent {unsigned w,h,sw,sh;};
    constexpr Extent sizes[]={{2560,1440,2880,1620},{640,360,720,405},{640,360,320,180},{360,360,405,405},
                              {640,360,1280,720},{853,480,960,540}};
    for(const Extent a:sizes){
        if(bool(optics)!=(a.w==2560))continue;
        const auto w=a.w,h=a.h,sw=a.sw,sh=a.sh;
        auto paper=chart(sw,sh);
        if(optics){
            std::fill(paper.begin(),paper.end(),0xff0e0e0eu);
            for(unsigned y=sh/2-12;y<sh/2+12;++y)
                for(unsigned x=sw/2-193;x<sw/2-169;++x)paper[size_t(y)*sw+x]=0xffeeeeeeu;
        }
        auto ink=paper;
        for(unsigned y=sh/2-12;y<sh/2+12;++y)
            for(unsigned x=sw/2-12;x<sw/2+12;++x)ink[y*sw+x]=0xffdfffffu;
        const auto map=gpu.texture(sw,sh,fmt,drawFlags,paper.data());
        const auto client=gpu.texture(w,h,fmt,drawFlags);
        const auto mapRead=input(map);
        const auto tiles=output(map),dest=output(client);
        const float tint[]{.06f,.08f,.11f,1};
        auto bind=[&](const auto& to,const auto& from,UINT stride){
            c->OMSetRenderTargets(1,to.GetAddressOf(),nullptr);
            c->PSSetShaderResources(0,1,from.GetAddressOf());
            const UINT offset=0;
            c->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
        };
        const D3D11_VIEWPORT viewport{0,0,float(w),float(h),0,1};
        c->RSSetViewports(1,&viewport);
        bind(dest,mapRead,32);
        c->ClearRenderTargetView(dest.Get(),tint);
        c->DrawIndexed(6,3,1);
        const auto reference=gpu.read(client.Get());
        const auto start=[&](){
            capture.begin(dev,w,h,true);
            bind(tiles,stamp,72);PanelCapture::observe(c,6);
            bind(tiles,stamp,64);PanelCapture::observe(c,6);
            bind(tiles,stamp,32);PanelCapture::observe(c,6);
        };
        const PortraitStereo::Call draw{issue,nullptr,3,1};
        start();
        bind(dest,stamp,32);
        c->UpdateSubresource(map.Get(),0,nullptr,ink.data(),sw*4,0);
        c->ClearRenderTargetView(dest.Get(),tint);
        const auto pristine=gpu.read(client.Get());
        bind(dest,mapRead,32);
        calls=0;PanelCapture::observe(c,6,draw);
        ComPtr<ID3D11RenderTargetView> out;
        ComPtr<ID3D11ShaderResourceView> in;
        c->OMGetRenderTargets(1,&out,nullptr);c->PSGetShaderResources(0,1,&in);
        expect(calls==1 && in==mapRead && out==dest && gpu.read(client.Get())==pristine &&
               gpu.read(map.Get())==ink,"Private map changed the game");
        c->DrawIndexed(6,3,1);
        const auto withPin=gpu.read(client.Get());
        expect(withPin!=reference,"Map pin fixture is empty");
        bind(dest,stamp,56);PanelCapture::observe(c,6);
        c->ClearRenderTargetView(dest.Get(),tint);capture.finish();
        expect(capture.layers()==L::Map && capture.pixels(),"Lost scaled map");
        const auto strip=gpu.read(capture.pixels());
        expect(strip.size()==size_t(w)*h*2 && std::equal(reference.begin(),reference.end(),strip.begin()) &&
               std::equal(withPin.begin(),withPin.end(),strip.begin()+reference.size()),"Scaled map, fade or pin mismatch");
        if(optics){
            measuredPair(*optics,w,h,strip);
            capture.reset();c->ClearState();return;
        }
        const auto wrong=[&](const char* message){
            capture.finish();expect(!capture.pixels() && capture.layers()==L::None && calls==0,message);
        };
        calls=0;
        capture.begin(dev,w,h,true);bind(dest,mapRead,32);PanelCapture::observe(c,6,draw);
        bind(dest,stamp,56);PanelCapture::observe(c,6);wrong("Scaled map leaked across frames");
        start();bind(dest,stamp,32);PanelCapture::observe(c,6,draw);wrong("Unrelated source selected");
        start();bind(dest,mapRead,32);PanelCapture::observe(c,6);wrong("Missing transfer invoked");
        start();bind(dest,mapRead,32);
        D3D11_VIEWPORT crop=viewport;crop.Width-=1;
        c->RSSetViewports(1,&crop);PanelCapture::observe(c,6,draw);wrong("Partial viewport accepted");
        c->RSSetViewports(1,&viewport);
        start();bind(dest,mapRead,32);
        const auto extra=output(gpu.texture(w,h,fmt,drawFlags));
        ID3D11RenderTargetView* mrt[]{dest.Get(),extra.Get()};
        c->OMSetRenderTargets(2,mrt,nullptr);
        PanelCapture::observe(c,6,draw);wrong("Multiple outputs replayed");
        ID3D11RenderTargetView* check[2]{};
        c->OMGetRenderTargets(2,check,nullptr);
        expect(check[0]==dest.Get() && check[1]==extra.Get(),"Rejection changed a client target");
        for(auto* v:check)v->Release();
        c->OMSetRenderTargets(0,nullptr,nullptr);
        capture.reset();
    }
    D3D11_TEXTURE2D_DESC scaled{};
    scaled.ArraySize=scaled.SampleDesc.Count=1;scaled.Format=fmt;
    scaled.Width=2880;scaled.Height=1620;
    expect(MapTransfer::fits(2560,1440,scaled),"Rejected live 9/8 painting");
    scaled.Width=512;scaled.Height=512;
    expect(!MapTransfer::fits(2560,1440,scaled) && !MapTransfer::fits(1440,1440,scaled),
           "A compass passed as a scaled world map");
    scaled.Width=7680;scaled.Height=4320;
    expect(MapTransfer::fits(3840,2160,scaled) && !MapTransfer::fits(7680,4320,scaled),"Map memory budget");
    scaled.SampleDesc.Count=2;
    expect(!MapTransfer::fits(3840,2160,scaled),"Multisampled map accepted");
    c->ClearState();
    std::puts("PASS: 5 scaled map transfers, private blended rows byte identical to native draws, unsafe and stale input rejected.");
}
} // namespace scaledMap

namespace portrait {
PortraitStereo::Programs code;
bool available=true;
unsigned copies=0,decals=0;
void STDMETHODCALLTYPE effect(ID3D11DeviceContext* c,UINT,UINT,INT) {
    ComPtr<ID3D11GeometryShader> stage;
    c->GSGetShader(&stage,nullptr,nullptr);
    if(!stage)++decals;
}
bool find(ID3D11VertexShader*,ID3D11PixelShader*,PortraitStereo::Programs& p) {
    p=code;return available;
}
void STDMETHODCALLTYPE issue(ID3D11DeviceContext* c,UINT n,UINT first,INT base) {
    ++copies;c->DrawIndexed(n,first,base);
}
void test(Gpu& gpu) {
    auto* device=gpu.device.Get();auto* c=gpu.ctx.Get();
    c->ClearState();
    constexpr unsigned w=640,h=360;
    const auto format=DXGI_FORMAT_B8G8R8A8_UNORM;
    const auto render=[&](auto f) {return gpu.texture(w,h,f,D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE);};
    auto art=render(format),color=render(format),result=render(format),resolve=render(DXGI_FORMAT_R32_FLOAT);
    auto depth=gpu.texture(w,h,DXGI_FORMAT_D24_UNORM_S8_UINT,D3D11_BIND_DEPTH_STENCIL);
    ComPtr<ID3D11DepthStencilView> z;
    expect(SUCCEEDED(device->CreateDepthStencilView(depth.Get(),nullptr,&z)),"Preview depth buffer");
    const auto view=[&](auto& t){
        ComPtr<ID3D11ShaderResourceView> v;
        expect(SUCCEEDED(device->CreateShaderResourceView(t.Get(),nullptr,&v)),"Art view");
        return v;
    };
    auto painting=view(art),background=view(color);
    std::vector<uint32_t> pre(size_t(w)*h,0x00ffffff);
    for(unsigned y=h/6;y<5*h/6;++y)for(unsigned x=w/3;x<2*w/3;++x)
        pre[y*w+x]=uint32_t(.99*0x00ffffff);
    const auto prepass=gpu.texture(w,h,DXGI_FORMAT_R24G8_TYPELESS,D3D11_BIND_SHADER_RESOURCE,pre.data());
    D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;sv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;sv.Texture2D.MipLevels=1;
    ComPtr<ID3D11ShaderResourceView> distance;
    expect(SUCCEEDED(device->CreateShaderResourceView(prepass.Get(),&sv,&distance)),"Preview D24");
    constexpr char source[]=R"(
        struct Surface {float4 pos:SV_Position;float4 rgb:COLOR0;};
        Surface transform(float4 p:POSITION,float4 rgb:COLOR0) {
            Surface o;o.pos=p;o.rgb=rgb;return o;
        }
        float4 shade(Surface s):SV_Target {return s.rgb * (1.0 + MODEL_ID/512.0);}
        cbuffer Tint:register(b0){float4 tint;};
        Texture2D<float4> sheet:register(t0);
        Texture2D<float> depth:register(t1);
        Texture2D<float4> lit:register(t14);
        float4 response(Surface s):SV_Target {return s.rgb*tint;}
        float4 whole(uint id:SV_VertexID):SV_Position {
            return float4((id==1)?3:-1,(id==2)?-3:1,0,1);
        }
        float distance(float4 p:SV_Position):SV_Target {return sheet.Load(int3(p.xy,0)).r;}
        float4 illuminate(float4 p:SV_Position):SV_Target {
            float3 rgb=sheet.Load(int3(p.xy,0)).rgb;
            float d=depth.Load(int3(p.xy,0));
            // Check that the bound depth moved with the colour at every edge.
            float expected=dot(rgb,float3(.987,.9925,.994));
            return abs(d-expected)>.00005 ? float4(1,1,0,1) : float4(rgb,1);
        }
        float4 costume(Surface s):SV_Target {
            float3 light=lit.Load(int3(s.pos.xy,0)).rgb;
            return any(abs(s.rgb.rgb-light)>.01) ? float4(1,1,0,1) : float4(light,1);
        }
    )";
    const auto compile=[&](const char* entry,const char* profile,unsigned id=0) {
        char value[20]{};
        std::snprintf(value,sizeof value,"%u",id);
        D3D_SHADER_MACRO variant[]={{"MODEL_ID",value},{nullptr,nullptr}};
        ComPtr<ID3DBlob> blob;
        expect(SUCCEEDED(D3DCompile(source,sizeof(source)-1,nullptr,variant,nullptr,entry,profile,0,0,&blob,nullptr)),
               "Preview shader");
        const auto* p=static_cast<const uint8_t*>(blob->GetBufferPointer());
        return std::make_shared<const std::vector<uint8_t>>(p,p+blob->GetBufferSize());
    };
    code={compile("transform","vs_5_0"),compile("shade","ps_5_0")};
    ComPtr<ID3D11VertexShader> vertex;ComPtr<ID3D11PixelShader> pixel;
    expect(SUCCEEDED(device->CreateVertexShader(code.vs->data(),code.vs->size(),nullptr,&vertex)) &&
           SUCCEEDED(device->CreatePixelShader(code.ps->data(),code.ps->size(),nullptr,&pixel)),"Model programs");
    D3D11_INPUT_ELEMENT_DESC layout[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,16,D3D11_INPUT_PER_VERTEX_DATA,0}};
    ComPtr<ID3D11InputLayout> shape;
    expect(SUCCEEDED(device->CreateInputLayout(layout,2,code.vs->data(),code.vs->size(),&shape)),"Model layout");
    struct V {float x,y,z,w,r,g,b,a,u,v;};
    std::vector<V> pts(1);std::vector<uint16_t> ix(3);
    const auto plate=[&](float radius,float d,float r,float g,float b) {
        const float k=.01f/(1.f-d);
        const auto first=uint16_t(pts.size()-1);
        for(float y:{.6f,-.6f})for(float x:{-radius,radius})pts.push_back({k*x,k*y,d*k,k,r,g,b,1,0,0});
        for(int i:{0,1,2,1,3,2})ix.push_back(uint16_t(first+i));
    };
    plate(.065f,.987f,1,0,0);
    plate(.065f,.9925f,0,1,0);
    plate(.28f,.994f,0,0,1);
    const auto buffer=[&](auto& v,UINT bind) {
        D3D11_BUFFER_DESC d{};d.ByteWidth=UINT(v.size()*sizeof(v[0]));d.BindFlags=bind;
        D3D11_SUBRESOURCE_DATA data{v.data()};
        ComPtr<ID3D11Buffer> b;
        expect(SUCCEEDED(device->CreateBuffer(&d,&data,&b)),"Model data");
        return b;
    };
    auto vb=buffer(pts,D3D11_BIND_VERTEX_BUFFER),ib=buffer(ix,D3D11_BIND_INDEX_BUFFER);
    PanelCapture panel;
    // Layout padding changes between rigs and material variants. Make
    // these genuine vertex buffers, not just a spoofed stride in the tap.
    UINT vertexSize=40;
    bool wrongSpan=false,splitOutfit=false,unsupported=false,insertCard=false;
    const auto run=[&](bool hasDepth,PortraitView pose=PortraitView{}) {
        // The sheet compositor below also draws on this test context.
        // Set up the game's preview viewport and draw pipeline each time.
        c->ClearState();
        c->VSSetShader(vertex.Get(),nullptr,0);c->PSSetShader(pixel.Get(),nullptr,0);
        c->IASetInputLayout(shape.Get());c->IASetIndexBuffer(ib.Get(),DXGI_FORMAT_R16_UINT,0);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};c->RSSetViewports(1,&vp);
        copies=decals=0;
        panel.begin(device,w,h,false,pose);
        const auto bind=[&](const auto& dest,UINT stride,auto& tex,bool mesh=false) {
            const UINT start=0;
            ComPtr<ID3D11RenderTargetView> rt;
            expect(SUCCEEDED(device->CreateRenderTargetView(dest.Get(),nullptr,&rt)),"Model RT");
            c->OMSetRenderTargets(1,rt.GetAddressOf(),mesh?z.Get():nullptr);
            c->PSSetShaderResources(0,1,tex.GetAddressOf());
            c->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&start);
            return rt;
        };
        auto rt=bind(color,72,painting);
        const float black[]={0,0,0,1};
        c->ClearRenderTargetView(rt.Get(),black);c->ClearDepthStencilView(z.Get(),D3D11_CLEAR_DEPTH,1,0);
        c->CSSetShaderResources(0,1,painting.GetAddressOf());
        c->CSSetShaderResources(1,1,painting.GetAddressOf());
        const PortraitStereo::Call call{issue,find,3,1};
        for(int i=0;i<12;++i)PanelCapture::observe(c,6,call);
        const unsigned opening=splitOutfit?6:18;
        if(vertexSize!=40) {
            std::vector<uint8_t> padded(vertexSize*pts.size());
            for(size_t i=0;i<pts.size();++i)
                std::memcpy(padded.data()+vertexSize*i,&pts[i],sizeof(V));
            vb=buffer(padded,D3D11_BIND_VERTEX_BUFFER);
            bind(result,vertexSize,painting,true);
            c->OMSetRenderTargets(0,nullptr,z.Get());
            PanelCapture::observe(c,opening,call);
            bind(result,vertexSize,painting,true);
            auto first=call;
            if(wrongSpan)first.first+=3;
            PanelCapture::observe(c,opening,first);
        }
        if(hasDepth) {
            bind(resolve,20,distance);PanelCapture::observe(c,4,call);
        }
        if(insertCard) {
            bind(color,72,painting);
            PanelCapture::observe(c,6,call);
        }
        auto original=bind(color,vertexSize,painting,true);
        PanelCapture::observe(c,opening,call);
        ComPtr<ID3D11RenderTargetView> same;ComPtr<ID3D11DepthStencilView> sameZ;
        ComPtr<ID3D11GeometryShader> gs;ComPtr<ID3D11Buffer> uniform;
        ComPtr<ID3D11ShaderResourceView> prev;ComPtr<ID3D11ComputeShader> cs;
        c->OMGetRenderTargets(1,&same,&sameZ);c->GSGetShader(&gs,nullptr,nullptr);
        c->GSGetConstantBuffers(0,1,&uniform);c->CSGetShaderResources(0,1,&prev);c->CSGetShader(&cs,nullptr,nullptr);
        ComPtr<ID3D11ShaderResourceView> prev1;c->CSGetShaderResources(1,1,&prev1);
        expect(!cs && !gs && !uniform && prev==painting && prev1==painting && same==original && sameZ==z,
               "Preview leaked state");
        const auto untouched=gpu.read(color.Get());
        expect(std::all_of(untouched.begin(),untouched.end(),[](auto p){return p==0xff000000;}),"Wrote the desktop");
        c->DrawIndexed(opening,3,1);
        if(splitOutfit) {
            auto rest=call;rest.first+=opening;
            if(unsupported)c->PSSetShader(nullptr,nullptr,0);
            PanelCapture::observe(c,18-opening,rest);
            if(unsupported)c->PSSetShader(pixel.Get(),nullptr,0);
            c->DrawIndexed(18-opening,rest.first,rest.base);
        }
        // A separate depth resolve then animated paint particles. These
        // are drawn with the painting's camera, not the character lens.
        bind(resolve,20,distance);PanelCapture::observe(c,4,call);
        bind(color,44,painting,true);
        PanelCapture::observe(c,24,{effect,find,0,0});
        bind(result,12,background);
        PanelCapture::observe(c,6,call);c->CopyResource(result.Get(),color.Get());
        bind(result,32,painting);
        PanelCapture::observe(c,6,call);panel.finish();
        c->OMSetRenderTargets(0,nullptr,nullptr);
    };
    available=false;
    run(true);
    expect(panel.layers()==PanelLayers::Portrait && !copies,"Unknown shader damaged portrait");
    available=true;
    run(false);
    expect(panel.layers()==PanelLayers::Portrait && !copies,"A stale prepass produced depth");
    run(true);
    expect(panel.layers()==PanelLayers::StereoPortrait && copies==2,"Missing binocular mesh pair");
    expect(decals==2,"Animated painting used the model camera");
    const auto raw=gpu.read(panel.pixels());
    const auto row=[&](unsigned i){return raw.data()+size_t(h*i+h/2)*w;};
    const auto center=[&](const uint32_t* line,unsigned ch) {
        unsigned total=0,samples=0;
        for(unsigned x=0;x<w;++x)if(channel(line[x],ch)>180){total+=x;++samples;}
        return samples?float(total)/samples+.5f:-1.f;
    };
    expect(center(row(4),1)<0 && std::abs(center(row(4),2)-w*.5f)<.6f,"Hidden plate visible on desktop");
    const float l=center(row(3),2),r=center(row(5),2);
    const float a=center(row(3),1),b=center(row(5),1);
    std::printf("Portrait source px. Red L/R %.2f %.2f, uncovered green L/R %.2f %.2f\n",l,r,a,b);
    // The same plate spans 10 px at 1x and 20 px at the painted layers'
    // 2x. The model alone now uses 1.4x, even before tracking starts.
    constexpr float expectedDisparity=14.f;
    expect(std::abs((l-r)-expectedDisparity)<=1.f && std::abs(l+r-w)<1.f,
           "Preview disparity did not scale to 1.4x about its original centre");
    expect(l>w*.5f+2 && r<w*.5f-2 && a>0 && a<w*.5f-10 && b>w*.5f+10,
           "No occlusion change, wrong eye, or wrong focal plane");
    const auto plane=PanelSurface::flat(float(w)/h,3.f,1.80f,0);
    // Eye coordinates arrive in world units. A 12 cm lean must move both
    // near points to the left without crossing the two physical eyes.
    auto lean=PortraitView::measure(plane,eye(0,0,.044f),eye(0,0,.076f),2);
    run(true,lean);
    const auto angled=gpu.read(panel.pixels());
    const float ll=center(angled.data()+size_t(3*h+h/2)*w,2),rr=center(angled.data()+size_t(5*h+h/2)*w,2);
    const float expectedLean=expectedDisparity*(.12f/.064f);
    expect(rr>0 && ll>rr && std::abs((ll-rr)-(l-r))<1.1f,"Stereo collapsed during a lean");
    expect(std::abs((w-ll-rr)*.5f-expectedLean)<1.f,"Preview lean did not follow model depth");
    // Rolling the eye line rotates disparity. Eye 0 below the other
    // must expose the bottom side, leaving the near object higher.
    auto low=eye(0,0),high=eye(0,0);
    low.position[1]=-.032f;high.position[1]=.032f;
    run(true,PortraitView::measure(plane,low,high,1));
    const auto rolled=gpu.read(panel.pixels());
    auto vertical=[&](unsigned i) {
        float sum=0,n=0;
        for(unsigned j=0;j<h;++j)if(channel(rolled[(i*h+j)*w+w/2],2)>200){sum+=float(j)+.5f;++n;}
        return n?sum/n:-1.f;
    };
    const float vl=vertical(3),vr=vertical(5);
    expect(vl>0 && vl<vr && std::abs((vr-vl)-(l-r))<1.1f,"Head roll did not rotate the baseline");
    std::printf("Portrait lean %.1f/%.1f px. Roll %.1f/%.1f px.\n",ll,rr,vl,vr);
    run(false);
    expect(panel.layers()==PanelLayers::Portrait && !copies,"A missing prepass kept a prior eye");
    run(true);
    expect(panel.layers()==PanelLayers::StereoPortrait && copies==2,"Stereo did not come back");
    auto atlas=gpu.texture(w,h*6,format,D3D11_BIND_SHADER_RESOURCE,raw.data());
    auto bookView=view(atlas);
    PanelImages book;
    expect(book.store(device,c,bookView.Get(),PanelLayers::StereoPortrait,w,h),"Transport stereo portrait");
    CurvedScreen screen;
    expect(screen.init(device),"Compile stereo sheet");
    Target out(gpu,768,512);
    auto full=view(result);
    CurvedScreen::Sheet sheet{};
    sheet.image=full.Get();sheet.images=&book;sheet.width=w;sheet.height=h;
    sheet.panel=PanelSurface::flat(float(w)/h,3.f,1.85f,0);
    // Both views use the *same* centre pose, then the same off-centre
    // pose. The eye choice must survive leaning across the midpoint.
    for(float x:{0.f,-.16f,.18f})for(int i=0;i<2;++i) {
        auto seat=eye(0,0);seat.position[0]=x;
        out.clear();sheet.rightEye=i==1;
        expect(screen.sheet(c,out.view.Get(),out.w,out.h,seat,sheet),"Render model to eye");
        const auto pixels=out.read();int green=0,red=0;
        double sx=0,rx=0;
        for(unsigned y=out.h/2-3;y<out.h/2+3;++y)for(unsigned j=0;j<out.w;++j){
            const auto val=pixels[y*out.w+j];
            if(channel(val,1)>165){++green;sx+=j;}
            if(channel(val,0)>180){++red;rx+=j;}
        }
        expect(green>0 && red>0 && (i?sx/green>rx/red:sx/green<rx/red),"Sheet lost or reversed newly visible surface");
    }
    // Reproduce the actual character-select pipeline. A second mask of
    // the front plate from the unshifted view must never survive in the
    // revealed surface, even if the game rewrites its material constants.
    const auto lightTest=[&](PortraitView viewPose,bool broken,bool warm=false) {
        const auto originalCode=code;
        auto normal=render(format),lit=render(format);
        auto surface=view(normal),linear=view(resolve),light=view(lit);
        auto nativeZ=gpu.texture(w,h,DXGI_FORMAT_R24G8_TYPELESS,
                                 D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE);
        D3D11_DEPTH_STENCIL_VIEW_DESC ds{};
        ds.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;ds.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
        ComPtr<ID3D11DepthStencilView> preZ;
        ComPtr<ID3D11ShaderResourceView> preRead;
        expect(SUCCEEDED(device->CreateDepthStencilView(nativeZ.Get(),&ds,&preZ)) &&
               SUCCEEDED(device->CreateShaderResourceView(nativeZ.Get(),&sv,&preRead)),"Lighting depth input");
        const auto vs=compile("whole","vs_5_0");
        ComPtr<ID3D11VertexShader> whole;
        expect(SUCCEEDED(device->CreateVertexShader(vs->data(),vs->size(),nullptr,&whole)),"Lighting triangle");
        const auto shader=[&](const char* name) {
            code.ps=compile(name,"ps_5_0");
            ComPtr<ID3D11PixelShader> s;
            expect(SUCCEEDED(device->CreatePixelShader(code.ps->data(),code.ps->size(),nullptr,&s)),"Lighting material");
            c->PSSetShader(s.Get(),nullptr,0);
        };
        c->ClearState();
        panel.begin(device,w,h,false,viewPose);
        c->IASetInputLayout(shape.Get());c->IASetIndexBuffer(ib.Get(),DXGI_FORMAT_R16_UINT,0);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};c->RSSetViewports(1,&vp);
        const auto bind=[&](auto& target,UINT stride,auto& tex,ID3D11DepthStencilView* zt=nullptr){
            const UINT start=0;
            ComPtr<ID3D11RenderTargetView> rt;
            expect(SUCCEEDED(device->CreateRenderTargetView(target.Get(),nullptr,&rt)),"Lighting target");
            c->OMSetRenderTargets(1,rt.GetAddressOf(),zt);
            c->PSSetShaderResources(0,1,tex.GetAddressOf());
            c->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&start);
            return rt;
        };
        const auto card=bind(color,72,painting);
        const float black[4]={};
        c->ClearRenderTargetView(card.Get(),black);
        c->ClearDepthStencilView(preZ.Get(),D3D11_CLEAR_DEPTH,1,0);
        c->ClearDepthStencilView(z.Get(),D3D11_CLEAR_DEPTH,1,0);
        const PortraitStereo::Call model{issue,find,3,1},flat{issue,find,3,0};
        for(int k=0;k<12;++k)PanelCapture::observe(c,6,model);
        c->VSSetShader(vertex.Get(),nullptr,0);shader("response");
        auto response=bind(normal,40,painting,preZ.Get());
        c->ClearRenderTargetView(response.Get(),black);
        c->OMSetRenderTargets(0,nullptr,preZ.Get());
        PanelCapture::observe(c,18,model);
        c->OMSetRenderTargets(1,response.GetAddressOf(),preZ.Get());
        std::array<float,4> white{1,1,1,1};
        auto tint=buffer(white,D3D11_BIND_CONSTANT_BUFFER);
        c->PSSetConstantBuffers(0,1,tint.GetAddressOf());
        available=!broken;
        PanelCapture::observe(c,18,model);c->DrawIndexed(18,3,1);
        available=true;
        c->UpdateSubresource(tint.Get(),0,nullptr,black,0,0);
        c->VSSetShader(whole.Get(),nullptr,0);shader("distance");
        bind(resolve,20,preRead);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        PanelCapture::observe(c,4,flat);c->DrawIndexed(4,3,0);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        shader("illuminate");auto lightRT=bind(lit,12,surface);
        c->PSSetShaderResources(1,1,linear.GetAddressOf());
        PanelCapture::observe(c,3,flat);
        ComPtr<ID3D11RenderTargetView> kept;
        ComPtr<ID3D11ShaderResourceView> still;
        c->OMGetRenderTargets(1,&kept,nullptr);c->PSGetShaderResources(0,1,&still);
        expect(kept==lightRT && still==surface,"Offscreen surface replay changed the next game draw");
        c->DrawIndexed(3,3,0);
        c->VSSetShader(vertex.Get(),nullptr,0);shader("costume");
        bind(color,40,painting,z.Get());
        c->PSSetShaderResources(14,1,light.GetAddressOf());
        PanelCapture::observe(c,18,model);
        still.Reset();c->PSGetShaderResources(14,1,&still);
        expect(still==light,"Leaked an eye light into the game");
        c->DrawIndexed(18,3,1);
        bind(result,12,background);
        PanelCapture::observe(c,6,flat);c->CopyResource(result.Get(),color.Get());
        bind(result,32,painting);
        PanelCapture::observe(c,6,flat);panel.finish();
        c->ClearState();code=originalCode;
        if(broken || warm){
            expect(panel.layers()==PanelLayers::Portrait,"Failed lighting left a broken stereo preview");
            return;
        }
        expect(panel.layers()==PanelLayers::StereoPortrait,"Lost stereo while rebuilding light");
        auto data=gpu.read(panel.pixels());
        unsigned errors=0,visible=0,parallax=0;
        for(size_t i=0;i<size_t(w)*h;++i) {
            const auto left=data[3*w*h+i],right=data[5*w*h+i];
            if(left!=right)++parallax;
            for(auto value:{left,right}){
                if(channel(value,0)>190 && channel(value,1)>190)++errors;
                if(channel(value,0)>190 || channel(value,2)>190)++visible;
            }
        }
        std::printf("Character light: %u visible, %u stereo changes, %u mismatches.\n",visible,parallax,errors);
        expect(visible>12000 && parallax>800 && !errors,"A lighting silhouette stayed at the centre camera");
    };
    lightTest({},false,true);
    lightTest({},false);
    lightTest({-.013f,.075f,.013f,.099f},false);
    lightTest({-.013f,-.075f,.013f,-.099f},true);
    lightTest({-.013f,-.075f,.013f,-.099f},false);
    copies=0;
    for(unsigned size:{48u,52u,56u,64u}) {
        vertexSize=size;
        run(true);
        expect(panel.layers()==PanelLayers::StereoPortrait && copies==2,"Unsupported model layout");
        const auto other=gpu.read(panel.pixels());
        // The last standard run used the same neutral view. A different
        // stride must not change either eye or the menu boundary.
        expect(raw==other,"Different stride changed eye placement");
    }
    vertexSize=48;
    wrongSpan=true;
    run(true);
    expect(panel.layers()!=PanelLayers::StereoPortrait && !copies,
           "An unrelated draw with the same triangle count started stereo");
    wrongSpan=false;splitOutfit=true;
    run(true);
    expect(copies==4 && panel.layers()==PanelLayers::StereoPortrait && raw==gpu.read(panel.pixels()),
           "A small leading accessory was left on the painting");
    unsupported=true;
    run(true);
    expect(panel.layers()==PanelLayers::Portrait && copies==2,
           "Missing shader on a later part left a partial outfit in stereo");
    unsupported=false;
    run(true);
    expect(copies==4 && raw==gpu.read(panel.pixels()),"An unsupported outfit stuck across characters");
    insertCard=true;
    run(true);
    expect(panel.layers()!=PanelLayers::StereoPortrait && !copies,
           "A depth pass from the painting was reused on a different model");
    insertCard=splitOutfit=false;
    // Exercise replacement on the real device. Values above 1 saturate
    // on the UNORM target so all variants should still draw the same RGB.
    for(unsigned id=1;id<=260;++id) {
        code.ps=compile("shade","ps_5_0",id);
        pixel.Reset();
        expect(SUCCEEDED(device->CreatePixelShader(code.ps->data(),code.ps->size(),nullptr,&pixel)),
               "Create outfit variant");
        run(true);
        expect(panel.layers()==PanelLayers::StereoPortrait && copies==2,
               "A long sequence of models permanently disabled stereo");
    }
    expect(raw==gpu.read(panel.pixels()),"Replacing preview shader links changed eye placement");
    c->ClearState();panel.reset();
    code={};
    std::puts("PASS: An invisible green plate reappears on opposite sides in the two eyes, even when leaning.");
}
} // namespace portrait

void testLayerDistances() {
    using L=PanelLayers;
    // Absolute measurements independent of the shader's depth formula.
    // Include a very close panel, where the existing comfort limit applies.
    const auto check=[](L layers,std::initializer_list<float> offsets){
        expect(offsets.size()==PanelSurface::passes(layers),"Missing depth layer");
        for(float distance:{.90f,1.45f,2.f,3.2f}) {
            const auto hud=PanelSurface::flat(16.f/9.f,3.f,distance,0);
            unsigned i=0;
            const float limit=std::min(1.f,distance/1.45f);
            for(float metres:offsets) {
                const auto p=PanelSurface::plane(hud,layers,i++);
                expect(std::abs(p.placed(.5f,.5f).z-distance-limit*metres)<.00001f,"Wrong layer distance");
                for(float u:{0.f,.5f,1.f})for(float v:{0.f,.5f,1.f}) {
                    const auto a=hud.placed(u,v),b=p.placed(u,v);
                    expect(b.z>0 && std::hypot(a.x/a.z-b.x/b.z,a.y/a.z-b.y/b.z)<.00001f,
                           "Relief moved a control off its game sightline");
                }
            }
            for(bool menu:{false,true}) {
                const auto hand=PanelSurface::hand(hud,layers,menu);
                const float at=layers==L::Map && !menu ? -.048f:*(offsets.end()-1);
                expect(std::abs(hand.placed(.5f,.5f).z-distance-limit*at)<.00001f,
                       "Pointer ended on a different depth layer");
            }
        }
    };
    check(L::None,{0});
    check(L::Loading,{0,-.142f});
    check(L::Map,{0,-.048f,-.156f});
    for(auto l:{L::Portrait,L::StereoPortrait})check(l,{.29f,.196f,.104f,0,-.184f});
}

void testRelief(Gpu& gpu,unsigned w) {
    using L=PanelLayers;
    const auto desk=PanelSurface::flat(1.6f,2.8f,2.f,-.1f);
    const auto corner=desk.placed(1,0);
    expect(std::abs(corner.x-1.4f)<1.e-5f && std::abs(corner.y-.775f)<1.e-5f &&
           corner.z==2,"Manual flat screen changed its dimensions");
    expect(!validLayers(L::Map,GamePanel::CharacterSelect,2560,1440) &&
           !validLayers(L::Portrait,GamePanel::CharacterSelect,7680,4320) &&
           validLayers(L::Portrait,GamePanel::CharacterSelect,3840,2160) &&
           validLayers(L::StereoPortrait,GamePanel::CharacterSelect,3840,2160) &&
           !validLayers(L::Loading,GamePanel::Loading,0,100),"Invalid transfer size");
    CurvedScreen compositor;
    expect(compositor.init(gpu.device.Get()),"Sheet shader compilation failed");
    constexpr unsigned h=360;
    Target out(gpu,900,600);
    PanelImages book;
    unsigned checked=0;
    float worst=0,largest=0;
    for(auto layers:{L::Portrait,L::Loading,L::Map}) {
        const unsigned count=PanelSurface::passes(layers);
        std::vector<uint32_t> paper(size_t(w)*h,0xff141414u),strip;
        const unsigned x0=w/2-8;
        unsigned row[5]{};
        for(unsigned pass=0;pass<count;++pass) {
            const auto y0=row[pass]=h/2+26*pass-13*(count-1);
            for(unsigned y=y0-6;y<y0+6;++y)for(unsigned x=x0-6;x<x0+6;++x)paper[size_t(y)*w+x]=0xffeeeeeeu;
            // Row 3 has the actor. Row 4 is the same image after grading.
            if(pass+1<count)strip.insert(strip.end(),paper.begin(),paper.end());
            if(layers==L::Portrait && pass==3)strip.insert(strip.end(),paper.begin(),paper.end());
        }
        auto atlas=gpu.texture(w,h*unsigned(layers),DXGI_FORMAT_B8G8R8A8_UNORM,D3D11_BIND_SHADER_RESOURCE,strip.data());
        ComPtr<ID3D11ShaderResourceView> view;
        expect(SUCCEEDED(gpu.device->CreateShaderResourceView(atlas.Get(),nullptr,&view)),"Strip view");
        auto back=gpu.texture(w,h,DXGI_FORMAT_B8G8R8A8_UNORM,D3D11_BIND_SHADER_RESOURCE,paper.data());
        ScreenImage surface;
        expect(surface.store(gpu.device.Get(),gpu.ctx.Get(),back.Get()),"Final picture");
        expect(book.store(gpu.device.Get(),gpu.ctx.Get(),view.Get(),layers,w,h),"Layer store");
        CurvedScreen::Sheet sheet;
        sheet.image=surface.view();sheet.width=w;sheet.height=h;sheet.images=&book;sheet.scale=1.37f;
        for(float curve:{0.f,40.f,100.f})for(float lean:{-.24f,0.f,.24f}) {
            sheet.panel=HudPlacement::fit(float(w)/h,95,49,curve,.2f,.11f,26);
            const auto e=eye(.055f,-.15f,lean/sheet.scale);
            out.clear();
            expect(compositor.sheet(gpu.ctx.Get(),out.view.Get(),out.w,out.h,e,sheet),"Lifted sheet");
            const auto pixels=out.read();
            const auto xy=[&](float u,float v,unsigned layer) {
                const auto plane=PanelSurface::plane(sheet.panel,layers,layer);
                float m[16];expect(plane.matrix(e,sheet.scale,m),"Layer transform");
                const auto p=plane.point(u,v);
                float clip[4];
                for(int i=0;i<4;++i)clip[i]=p.x*m[i]+p.y*m[4+i]+m[8+i]+p.z*m[12+i];
                return std::pair{(clip[0]/clip[3]*.5f+.5f)*out.w,(.5f-clip[1]/clip[3]*.5f)*out.h};
            };
            for(unsigned i=0;i<count;++i) {
                const auto [px,py]=xy(float(x0)/w,float(row[i])/h,i);
                const auto [fx,fy]=xy(float(x0)/w,float(row[i])/h,0);
                const float shift=std::hypot(px-fx,py-fy);
                if(!lean)expect(shift<.001f,"A button moved off its registered UV");
                largest=std::max(largest,shift);
                float xsum=0,ysum=0,sum=0;
                for(int y=int(py)-9;y<=int(py)+9;++y)for(int x=int(px)-9;x<=int(px)+9;++x) {
                    const float weight=std::max(0.f,float(channel(pixels.at(size_t(y)*out.w+x),0))-22);
                    xsum+=(x+.5f)*weight;ysum+=(y+.5f)*weight;sum+=weight;
                }
                expect(sum>500,"Missing layer marker");
                worst=std::max(worst,std::hypot(xsum/sum-px,ysum/sum-py));
                ++checked;
            }
        }
        expect(!book.store(gpu.device.Get(),gpu.ctx.Get(),view.Get(),layers,w-1,h) && !book.view() &&
               book.layers()==L::None,"Bad dimensions reused a stale depth stack");
    }
    std::printf("Relief %u x %u: %u samples. Peak measured error %.3f px across %.3f px of relative motion.\n",w,h,checked,worst,largest);
    expect(checked==90 && worst<.6f && largest>2.f,"Depth mismatch or flat stack");
}

// A parent and a prompt both painted after the last atlas snapshot.
// A prominent prompt can still share the parent depth. Check this
// baseline and independently measure the two hand choices.
void testPanelPopupDepth(Gpu& gpu) {
    using L=PanelLayers;
    constexpr unsigned w=640,h=360;
    constexpr auto fmt=DXGI_FORMAT_B8G8R8A8_UNORM;
    CurvedScreen screen;
    expect(screen.init(gpu.device.Get()),"Popup sheet initialization");
    Target out(gpu,1000,640);
    for(const auto layers:{L::Map,L::Portrait,L::StereoPortrait}) {
        std::vector<uint32_t> atlas(size_t(w)*h*unsigned(layers),0xff141414u);
        std::vector<uint32_t> finalImage(size_t(w)*h,0xff141414u);
        auto paint=[&](unsigned x,unsigned y,unsigned r,unsigned b,uint32_t color) {
            for(;y<b;++y)std::fill_n(finalImage.data()+size_t(y)*w+x,r-x,color);
        };
        if(layers==L::Map) {
            paint(134,174,146,186,0xffeeeeeeu);
            std::copy(finalImage.begin(),finalImage.end(),atlas.begin()+w*h); // label in row 1
        }
        paint(210,110,476,248,0xff282828u);
        paint(274,174,286,186,0xffeeeeeeu); // parent
        paint(330,132,520,230,0xff383838u); // popup overlaps the parent
        paint(414,174,426,186,0xffeeeeeeu); // active button over the parent
        auto strip=gpu.texture(w,h*unsigned(layers),fmt,D3D11_BIND_SHADER_RESOURCE,atlas.data());
        auto top=gpu.texture(w,h,fmt,D3D11_BIND_SHADER_RESOURCE,finalImage.data());
        ComPtr<ID3D11ShaderResourceView> view;
        expect(SUCCEEDED(gpu.device->CreateShaderResourceView(strip.Get(),nullptr,&view)),"Popup strip");
        ScreenImage image;
        PanelImages book;
        expect(image.store(gpu.device.Get(),gpu.ctx.Get(),top.Get()) &&
               book.store(gpu.device.Get(),gpu.ctx.Get(),view.Get(),layers,w,h),"Popup book");
        CurvedScreen::Sheet sheet;
        sheet.image=image.view();sheet.width=w;sheet.height=h;sheet.images=&book;
        sheet.panel=PanelSurface::flat(float(w)/h,2.8f,2.2f,0);
        const float front=layers==L::Map?2.044f:2.016f;
        for(float lean:{-.24f,0.f,.24f}) {
            Eye e{};e.position[0]=lean;
            sheet.rightEye=lean>0;
            out.clear();
            expect(screen.sheet(gpu.ctx.Get(),out.view.Get(),out.w,out.h,e,sheet),"Popup sheet");
            const auto pixels=out.read();
            auto project=[&](unsigned x,float distance) {
                return float(out.w)*(.5f+(float(x)/w-.5f)*(2.8f/4.4f)-.5f*lean/distance);
            };
            auto locate=[&](unsigned x,float distance) {
                const float at=project(x,distance);
                float total=0,sum=0;
                for(int j=int(out.h/2)-10;j<int(out.h/2)+10;++j)
                    for(int i=int(at)-12;i<int(at)+12;++i) {
                        const auto sample=pixels.at(size_t(j)*out.w+i);
                        const float weight=std::max(0.f,float(channel(sample,0))-95.f);
                        total+=weight;sum+=(i+.5f)*weight;
                    }
                expect(total>500 && std::abs(sum/total-at)<.6f,"Incorrect popup or parent plane");
                return sum/total;
            };
            if(layers==L::Map)locate(140,2.152f);
            locate(280,front);
            const float button=locate(420,front);
            const auto direct=PanelSurface::hand(sheet.panel,layers,true);
            const auto usual=PanelSurface::hand(sheet.panel,layers,false);
            expect(std::abs(button-project(420,direct.metres))<.6f,"Front contact missed");
            const float gap=std::abs(button-project(420,usual.metres));
            if(layers==L::Map && lean!=0)
                expect(gap>1.8f,"Map label and control depths were not distinguished");
            else expect(gap<.6f,"Unexpected hand gap");
        }
    }
}

void testUnpaintedSky(Gpu& gpu) {
    // A complete middle coat replaces a sky painted only in the upper
    // half. The finished image is uniform, even at sub-pixel positions
    // along the horizon. Lean through that edge in both directions.
    constexpr unsigned w=640,h=360;
    constexpr auto colour=0xffb381efu;
    auto layers=PanelLayers::Portrait;
    std::vector<uint32_t> stack(w*h*5,colour);
    std::fill(stack.begin()+w*h/2,stack.begin()+w*h,0xff000000u);
    const auto format=DXGI_FORMAT_B8G8R8A8_UNORM;
    const auto atlas=gpu.texture(w,5*h,format,D3D11_BIND_SHADER_RESOURCE,stack.data());
    const auto final=gpu.texture(w,h,format,D3D11_BIND_SHADER_RESOURCE,stack.data()+w*h);
    ComPtr<ID3D11ShaderResourceView> view;
    expect(SUCCEEDED(gpu.device->CreateShaderResourceView(atlas.Get(),nullptr,&view)),"Partial sky");
    PanelImages book;ScreenImage image;
    expect(book.store(gpu.device.Get(),gpu.ctx.Get(),view.Get(),layers,w,h),"Partial sky book");
    expect(image.store(gpu.device.Get(),gpu.ctx.Get(),final.Get()),"Partial sky final");
    CurvedScreen screen;expect(screen.init(gpu.device.Get()),"Partial sky shader");
    Target target(gpu,820,640);
    CurvedScreen::Sheet sheet;
    sheet.panel=HudPlacement::fit(float(w)/h,97,41,40,.12f,.02f,15);
    sheet.image=image.view();sheet.width=w;sheet.height=h;sheet.images=&book;
    int worst=0;
    for(float y:{-.24f,-.12f,-.032f,0.f,.032f,.12f,.24f}) {
        auto e=eye(.05f,-.11f,.03f);
        e.position[1]=y;
        target.clear();
        expect(screen.sheet(gpu.ctx.Get(),target.view.Get(),target.w,target.h,e,sheet),"Missing partial sky");
        const auto pixels=target.read();
        const auto middle=pixels[size_t(target.h/3)*target.w+target.w/2];
        expect(channel(middle,2)>215,"Missing sky");
        for(unsigned j=target.h/3;j<target.h*2/3;++j)for(unsigned i=target.w/3;i<target.w*2/3;++i)
            worst=std::max(worst,difference(middle,pixels[size_t(j)*target.w+i]));
    }
    std::printf("Partial sky, seven heights, peak seam %d / 255.\n",worst);
    expect(worst<4,"A lean opened the unpainted horizon");
}
void testPlacement(Gpu& gpu) {
    constexpr unsigned w=1280,h=720;
    const auto pixels=chart(w,h);
    const auto picture=gpu.texture(w,h,DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_BIND_SHADER_RESOURCE,pixels.data());
    ScreenImage image;
    expect(image.store(gpu.device.Get(),gpu.ctx.Get(),picture.Get()) && image.width()==w && image.height()==h,"No private picture");
    CurvedScreen screen;
    expect(screen.init(gpu.device.Get()) && screen.init(gpu.device.Get()),"Curved screen shaders");
    Target target(gpu,700,640);
    unsigned checked=0;
    int worst=0;
    for(float curve:{0.f,40.f,100.f})for(float size:{70.f,100.f,130.f})for(float x:{-.032f,.032f})
    for(float yaw:{0.f,.6f})for(float scale:{1.f,1.4f}) {
        CurvedScreen::Sheet sheet;
        sheet.image=image.view();sheet.width=w;sheet.height=h;sheet.scale=scale;
        sheet.panel=HudPlacement::fit(float(w)/h,size,HudPlacement::defaultDrop,curve);
        const auto e=eye(yaw,-.3f,x/scale);
        target.clear();
        expect(screen.sheet(gpu.ctx.Get(),target.view.Get(),target.w,target.h,e,sheet),"Sheet not drawn");
        const auto out=target.read();
        float m[16];
        expect(sheet.panel.matrix(e,scale,m),"HUD matrix");
        for(float v=.06f;v<.95f;v+=.11f)for(float u=.06f;u<.95f;u+=.11f) {
            // The HUD's own placement is the reference for every point.
            const auto p=sheet.panel.point(u,v);
            float clip[4];
            for(int i=0;i<4;++i)clip[i]=p.x*m[i]+p.y*m[4+i]+m[8+i]+p.z*m[12+i];
            if(clip[3]<.2f)continue;
            const float px=(clip[0]/clip[3]*.5f+.5f)*target.w,py=(.5f-clip[1]/clip[3]*.5f)*target.h;
            if(px<3 || py<3 || px>target.w-3 || py>target.h-3)continue;
            const auto got=out[size_t(py)*target.w+size_t(px)];
            const auto want=pixels[size_t(v*h)*w+size_t(u*w)];
            worst=std::max(worst,difference(got,want));
            ++checked;
        }
    }
    expect(checked>1500 && worst<=5,"The pane does not sit on the HUD sheet");
    std::printf("PASS: %u points on the HUD's own sheet across size, curve, scale and pose. Largest colour error %d.\n",checked,worst);

    // Opacity, the pointer ring and unused parts of a transparent layer.
    CurvedScreen::Sheet sheet;
    sheet.image=image.view();sheet.width=w;sheet.height=h;
    sheet.panel=HudPlacement::fit(float(w)/h,100,HudPlacement::defaultDrop);
    sheet.cursorX=.5f;sheet.cursorY=.4f;
    const auto e=eye(0,-.25f);
    target.clear();
    expect(screen.sheet(gpu.ctx.Get(),target.view.Get(),target.w,target.h,e,sheet),"Pointer sheet");
    unsigned white=0,dark=0;
    for(auto p:target.read()) {
        white+=channel(p,0)>235 && channel(p,1)>235 && channel(p,2)>235;
        dark+=p==0xff000000u;
    }
    expect(white>12 && dark>1000,"No pointer ring on the pane");
    sheet.cursorX=-1;sheet.opacity=0;
    expect(!screen.sheet(gpu.ctx.Get(),target.view.Get(),target.w,target.h,e,sheet),"An invisible pane was drawn");
    std::puts("PASS: pointer ring, opacity and clipping.");
}
void testRoom(Gpu& gpu) {
    CurvedScreen screen;
    expect(screen.init(gpu.device.Get()),"Room shaders");
    Target target(gpu,320,320);
    const auto luminance=[](const std::vector<uint32_t>& p,unsigned y,unsigned w) {
        double sum=0;
        for(unsigned x=0;x<w;++x)sum+=channel(p[size_t(y)*w+x],1);
        return sum/w;
    };
    target.clear(1,1,1);
    expect(screen.room(gpu.ctx.Get(),target.view.Get(),target.w,target.h,eye(0,0),1,1),"Room not drawn");
    const auto level=target.read();
    for(auto p:level)expect(channel(p,0)<70 && channel(p,1)<70 && channel(p,2)<90 && p>>24==255,"The room is bright or leaks the world");
    expect(luminance(level,150,target.w)>luminance(level,4,target.w)+8,"No level horizon");
    target.clear(1,1,1);
    expect(screen.room(gpu.ctx.Get(),target.view.Get(),target.w,target.h,eye(0,.5f),1,1),"Room did not turn");
    expect(level!=target.read(),"The room is glued to the head");
    target.clear(1,1,1);
    screen.room(gpu.ctx.Get(),target.view.Get(),target.w,target.h,eye(0,0),1,.5f);
    const auto half=target.read();
    // Half of white in linear light is 188 in display values.
    expect(std::abs(int(channel(half[0],1))-188)<8,"Partial room is not blended in linear light");
    expect(!screen.room(gpu.ctx.Get(),target.view.Get(),target.w,target.h,eye(0,0),1,0),"An absent room was drawn");
    std::puts("PASS: head-tracked room, horizon and partial dimming.");
}

struct Gui {
    ComPtr<ID3D11ShaderResourceView> font;
    ImGuiContext* prior=ImGui::GetCurrentContext();
    ImGuiContext* own=nullptr;
    explicit Gui(Gpu& gpu,float w,float h,const char* face=nullptr) {
        IMGUI_CHECKVERSION();
        own=ImGui::CreateContext();
        ImGui::SetCurrentContext(own);
        auto& io=ImGui::GetIO();
        io.IniFilename=nullptr;io.DisplaySize={w,h};io.DeltaTime=1.f/60;
        if(face && std::ifstream(face).good()) io.Fonts->AddFontFromFileTTF(face,17.f);
        unsigned char* data;int fw,fh;
        io.Fonts->GetTexDataAsRGBA32(&data,&fw,&fh);
        const auto atlas=gpu.texture(unsigned(fw),unsigned(fh),DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_BIND_SHADER_RESOURCE,data);
        expect(SUCCEEDED(gpu.device->CreateShaderResourceView(atlas.Get(),nullptr,&font)),"Font");
        io.Fonts->SetTexID(font.Get());
    }
    ~Gui() {ImGui::DestroyContext(own);ImGui::SetCurrentContext(prior);}
    template<class Draw> ImDrawData* frame(Draw draw) {
        ImGui::SetCurrentContext(own);
        ImGui::NewFrame();draw();ImGui::Render();
        return ImGui::GetDrawData();
    }
};
void window(bool& open,const char* text) {
    ImGui::SetNextWindowPos({200,120});ImGui::SetNextWindowSize({360,220});
    ImGui::PushStyleColor(ImGuiCol_WindowBg,ImVec4{.2f,.4f,.6f,.5f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,0.f);
    if(ImGui::Begin("Nexus",&open))ImGui::TextUnformatted(text);
    ImGui::End();
    ImGui::PopStyleVar();ImGui::PopStyleColor();
}
void testMenuOwner(Gpu& game,Gpu& headset) {
    // Both WARP devices use flags 0. A failing implementation is safe to
    // exercise here, without violating SINGLETHREADED on a real game device.
    const DWORD owner=GetCurrentThreadId();
    std::atomic<DWORD> first{0},last{0};
    MenuFeed feed;
    MenuFeed::Reader reader;
    const auto publish=[&](unsigned width) {
        auto* rt=feed.begin(game.device.Get(),width,64);
        if(!rt)return false;
        const float color[]{.25f,.5f,.75f,1.f},bounds[]{0,0,1,1};
        game.ctx->ClearRenderTargetView(rt,color);
        feed.end(game.ctx.Get(),bounds);
        return true;
    };
    const auto read=[&](unsigned width) {
        reader.update(feed,headset.device.Get(),headset.ctx.Get());
        CurvedScreen::Sheet s;
        return reader.sheet(s) && s.image && s.width==width && s.height==64;
    };
    expect(publish(128),"Menu owner setup failed");
    MenuFeedOwnerTest::watch(feed,first);
    std::promise<bool> borrowed;
    std::promise<void> resume;
    auto ready=borrowed.get_future();
    auto go=resume.get_future();
    auto xr=std::async(std::launch::async,[&] {
        // Prolong the snapshot across the resize without a production hook.
        auto old=MenuFeedOwnerTest::pin(feed);
        borrowed.set_value(old && read(128) && GetCurrentThreadId()!=owner);
        const bool ok=go.wait_for(std::chrono::seconds(5))==std::future_status::ready;
        old.reset();
        return ok;
    });
    const bool acquired=ready.get();
    const bool resized=publish(160);
    const bool reused=publish(160);
    const bool blocked=!publish(192);
    resume.set_value();
    const bool completed=xr.get();
    expect(acquired && completed && resized,"Menu resize did not overlap the reader");
    expect(!first.load() || first.load()==owner,"Menu generation released on the headset thread");
    expect(reused && blocked && read(160),"Busy retirement blocked reuse or allowed a second replacement");
    expect(publish(192) && read(192),"Menu did not recover after the reader returned its snapshot");
    expect(first.load()==owner,"Producer never retired the old menu generation");
    MenuFeedOwnerTest::watch(feed,last);
    expect(read(192),"Menu lost before reset");
    feed.reset();
    expect(last.load()==owner && !read(192),"Menu reset did not retire the live generation");
    expect(publish(192) && read(192),"Same-size menu restart failed");
    std::puts("PASS: Menu resize and restart kept game releases on the producer.");
}

// The standalone host and an independently hosted overlay can share a
// swap chain without sharing any ImGui draw lists. Use synthetic producers
// to distinguish source ownership from a failure of the cross-device copy.
#ifdef GW2VR_TEST_ADDON_WINDOWS
#include "ExternalMenuTests.inl"
#endif
void testMenuSources(Gpu& game,Gpu& headset) {
    constexpr unsigned w=960,h=540;
    Gui host(game,float(w),float(h)),other(game,float(w),float(h));
    struct Source {
        MenuCapture paint;
        MenuFeed feed;
        MenuFeed::Reader reader;
        CurvedScreen::Sheet sheet;
    } local,external;
    bool open=true;
    uint64_t now=5000;
    auto show=[&](Source& s,ImDrawData* data) {
        auto* owner=ImGui::GetCurrentContext();
        s.paint.update(game.device.Get(),game.ctx.Get(),data,w,h,s.feed,now+=35);
        s.reader.update(s.feed,headset.device.Get(),headset.ctx.Get());
        expect(owner==ImGui::GetCurrentContext(),"Menu capture changed ImGui owner");
        s.sheet={};return s.reader.sheet(s.sheet);
    };
    other.frame([&]{window(open,"External options");});
    host.frame([]{});
    expect(host.own!=other.own && !show(local,ImGui::GetDrawData()) && !local.paint.updates(),
           "An independent window was present in the standalone frame");
    expect(show(external,other.frame([&]{window(open,"External options");})),
           "Explicit independent source never reached the second device");
    expect(external.sheet.transparent && external.sheet.bounds[0]>.19f &&
           external.sheet.bounds[2]<.61f && external.sheet.bounds[2]>.57f,
           "Independent menu lost its native window bounds");
    expect(show(local,host.frame([&]{window(open,"Player settings");})) &&
           local.sheet.image!=external.sheet.image,"Second source overwrote the first");
    expect(!show(external,other.frame([]{})) && !external.reader.sheet(external.sheet),
           "A closed external menu kept drawing");
    expect(local.reader.sheet(local.sheet),"Closing one producer hid another");
    std::puts("PASS: distinct contexts need distinct sources. Explicit overlay reached the second device.");
}
// Rotate the same window through the three access states. A changed
// badge must reach both eyes and an unchanged one must remain cacheable.
void testBrand(Gpu& game,Gpu& headset) {
    constexpr unsigned w=1280,h=720,size=1000;
    Gui gui(game,float(w),float(h));
    ImGui::GetIO().FontGlobalScale=2;
    MenuFeed feed;
    MenuCapture capture;
    MenuFeed::Reader reader;
    CurvedScreen screen;
    expect(screen.init(headset.device.Get()),"Brand screen");
    Target target(headset,size,size);
    bool open=true;
    pro::View status{};
    const auto draw=[&] {
        ImGui::SetNextWindowPos({436,313});
        ImGui::SetNextWindowSize({540,130});
        brand::begin(open,status);
        ImGui::End();
    };
    gui.frame(draw);
    uint64_t now=1000;
    for(auto access:{pro::Access::Free,pro::Access::ProForever,pro::Access::Existing}) {
        const auto before=capture.updates();
        status.access=access;
        for(int i=0;i<3;++i) {
            now+=30;
            capture.update(game.device.Get(),game.ctx.Get(),gui.frame(draw),w,h,feed,now);
            reader.update(feed,headset.device.Get(),headset.ctx.Get());
        }
        expect(capture.updates()==before+1,"Stale or continually redrawn title bar");
        CurvedScreen::Sheet sheet;
        expect(reader.sheet(sheet),"Missing title bar on second device");
        sheet.panel=HudPlacement::fit(float(w)/h,100,HudPlacement::defaultDrop);
        for(float x:{-.032f,.032f}) {
            target.clear();
            expect(screen.sheet(headset.ctx.Get(),target.view.Get(),size,size,eye(0,-.25f,x),sheet),"Title sheet");
            unsigned cyan=0,gold=0;
            for(auto p:target.read()) {
                const auto r=channel(p,0),g=channel(p,1),b=channel(p,2);
                cyan+=b>180 && g>155 && r+65<b;
                gold+=r>200 && g>140 && b+80<r;
            }
            std::printf("Title, eye %.3f: %u cyan and %u gold pixels.\n",x,cyan,gold);
            expect(cyan>30,"VR mark lost in the headset");
            expect(access==pro::Access::ProForever?gold>30:!gold,"Wrong Pro Forever state in the headset");
        }
    }
}
void testMenus(Gpu& game,Gpu& headset) {
    constexpr unsigned w=1280,h=720;
    Gui gui(game,float(w),float(h));
    MenuFeed feed;
    MenuCapture capture;
    MenuFeed::Reader reader;
    CurvedScreen::Sheet sheet;
    uint64_t now=5000;
    bool open=true;
    const auto update=[&](ImDrawData* data) {
        now+=30;
        capture.update(game.device.Get(),game.ctx.Get(),data,w,h,feed,now);
        reader.update(feed,headset.device.Get(),headset.ctx.Get());
        sheet={};
        return reader.sheet(sheet);
    };
    expect(!update(gui.frame([]{})) && !capture.updates(),"An empty overlay was copied");

    // The state left behind by Nexus must survive for later add-ons.
    const auto back=game.texture(64,64,DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> bound;
    expect(SUCCEEDED(game.device->CreateRenderTargetView(back.Get(),nullptr,&bound)),"Bound target");
    game.ctx->OMSetRenderTargets(1,bound.GetAddressOf(),nullptr);
    const D3D11_VIEWPORT viewport{3,4,50,40,0,1};
    game.ctx->RSSetViewports(1,&viewport);
    game.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP);
    game.ctx->PSSetShaderResources(0,1,gui.font.GetAddressOf());
    gui.frame([&]{window(open,"Options");});
    expect(update(ImGui::GetDrawData()) && capture.updates()==1,"The Nexus window did not reach the headset");
    ComPtr<ID3D11RenderTargetView> after;
    ComPtr<ID3D11ShaderResourceView> resource;
    D3D11_PRIMITIVE_TOPOLOGY topology{};
    D3D11_VIEWPORT restored{};UINT one=1;
    game.ctx->OMGetRenderTargets(1,&after,nullptr);game.ctx->PSGetShaderResources(0,1,&resource);
    game.ctx->IAGetPrimitiveTopology(&topology);game.ctx->RSGetViewports(&one,&restored);
    expect(after==bound && resource==gui.font && topology==D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP &&
           !std::memcmp(&viewport,&restored,sizeof viewport),"The overlay copy disturbed the game's state");

    // Exact colour and coverage, on the headset's own device.
    ComPtr<ID3D11Resource> raw;sheet.image->GetResource(&raw);
    ComPtr<ID3D11Texture2D> mips;expect(SUCCEEDED(raw.As(&mips)),"Menu image");
    const auto flat=headset.texture(w,h,DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_BIND_SHADER_RESOURCE);
    headset.ctx->CopySubresourceRegion(flat.Get(),0,0,0,0,mips.Get(),0,nullptr);
    const auto pixels=headset.read(flat.Get());
    const auto body=pixels[size_t(300)*w+500];
    expect(std::abs(int(body>>24)-128)<=2 && std::abs(int(channel(body,0))-26)<=2 &&
           std::abs(int(channel(body,1))-51)<=2 && std::abs(int(channel(body,2))-77)<=2,"Wrong window colour or coverage");
    expect(!pixels[0] && !pixels[size_t(600)*w+1000],"The empty part of the overlay is not transparent");
    unsigned letters=0;
    for(unsigned y=140;y<170;++y)for(unsigned x=200;x<320;++x)letters+=(pixels[size_t(y)*w+x]>>24)>200;
    expect(letters>20,"No text in the window");
    expect(sheet.transparent && sheet.bounds[0]<=200.f/w && sheet.bounds[0]>190.f/w && sheet.bounds[1]<=120.f/h &&
           sheet.bounds[2]>=560.f/w && sheet.bounds[2]<570.f/w && sheet.bounds[3]>=340.f/h,"Wrong window bounds");

    // Unchanged windows cost no further copies until the slow refresh.
    for(int i=0;i<8;++i)expect(update(gui.frame([&]{window(open,"Options");})),"A still window vanished");
    expect(capture.updates()<=2,"A still window was copied every frame");
    const auto still=capture.updates();
    expect(update(gui.frame([&]{window(open,"Changed");})) && capture.updates()==still+1,"A changed window was not updated");
    feed.pointer(.25f,.5f);
    reader.update(feed,headset.device.Get(),headset.ctx.Get());
    expect(reader.sheet(sheet) && sheet.cursorX==.25f && sheet.cursorY==.5f,"Pointer missing over a window");
    feed.pointer(1.5f,.5f);
    reader.update(feed,headset.device.Get(),headset.ctx.Get());
    expect(reader.sheet(sheet) && sheet.cursorX<0,"Pointer left the window area");
    expect(!update(gui.frame([]{})),"A closed window stayed in the headset");
    expect(update(gui.frame([&]{window(open,"Again");})),"A reopened window is missing");

    // Finally on the sheet, blended over a bright world.
    CurvedScreen screen;
    expect(screen.init(headset.device.Get()),"Screen");
    sheet.panel=HudPlacement::fit(float(w)/h,100,HudPlacement::defaultDrop);
    Target target(headset,600,600);
    target.clear(1,1,1);
    expect(screen.sheet(headset.ctx.Get(),target.view.Get(),600,600,eye(0,-.25f),sheet),"Menu sheet");
    unsigned untouched=0,covered=0;
    for(auto p:target.read()) {untouched+=p==0xffffffffu;covered+=channel(p,0)<200;}
    expect(untouched>600*600/2 && covered>2000,"The window covers the world or is missing");
    feed.reset();
    reader.update(feed,headset.device.Get(),headset.ctx.Get());
    expect(!reader.sheet(sheet),"A reset feed kept its last window");
    std::printf("PASS: supplied menu reaches the headset with exact coverage, %u copies, game state intact.\n",capture.updates());
}
void picture(Gpu& gpu,Gpu& headset,const char* path) {
    // Optional, for a person to look at. Synthetic content only.
    constexpr unsigned w=1600,h=900,size=1100;
    Gui gui(gpu,float(w),float(h));
    bool open=true;
    MenuFeed feed;MenuCapture capture;MenuFeed::Reader reader;
    for(int i=0;i<2;++i)gui.frame([&]{
        window(open,"Nexus");
        ImGui::SetNextWindowPos({620,90});ImGui::SetNextWindowSize({520,560});
        if(ImGui::Begin("GW2 VR",&open)) for(int n=0;n<24;++n)
            ImGui::Text("%2d  The quick brown fox jumps over the lazy dog",n);
        ImGui::End();
    });
    capture.update(gpu.device.Get(),gpu.ctx.Get(),ImGui::GetDrawData(),w,h,feed,1000);
    feed.pointer(.42f,.34f);
    reader.update(feed,headset.device.Get(),headset.ctx.Get());
    const auto pixels=chart(w,h);
    const auto map=headset.texture(w,h,DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_BIND_SHADER_RESOURCE,pixels.data());
    ScreenImage image;image.store(headset.device.Get(),headset.ctx.Get(),map.Get());
    CurvedScreen screen;screen.init(headset.device.Get());
    std::ofstream out(path,std::ios::binary);
    out<<"P6\n"<<size*3<<' '<<size<<"\n255\n";
    std::vector<std::vector<uint32_t>> views;
    for(int i=0;i<3;++i) {
        Target t(headset,size,size);
        t.clear(.12f,.22f,.10f);
        const auto e=eye(0,-.28f);
        CurvedScreen::Sheet s;
        const auto panel=HudPlacement::fit(float(w)/h,100,HudPlacement::defaultDrop);
        if(!i) {reader.sheet(s);s.panel=panel;screen.sheet(headset.ctx.Get(),t.view.Get(),size,size,e,s);}
        else {
            screen.room(headset.ctx.Get(),t.view.Get(),size,size,e,1,i==1?VrStage::mapRoom:1);
            s.image=image.view();s.width=w;s.height=h;s.panel=panel;s.cursorX=.5f;s.cursorY=.5f;
            screen.sheet(headset.ctx.Get(),t.view.Get(),size,size,e,s);
        }
        views.push_back(t.read());
    }
    for(unsigned y=0;y<size;++y)for(const auto& v:views)for(unsigned x=0;x<size;++x) {
        const auto p=v[size_t(y)*size+x];
        const char rgb[]{char(channel(p,0)),char(channel(p,1)),char(channel(p,2))};
        out.write(rgb,3);
    }
}
// The card on the monitor, painted over a finished picture by the real painter.
void testCard(Gpu& gpu,const char* path) {
    constexpr unsigned w=1920,h=1080;
    Gui gui(gpu,float(w),float(h),"C:\\Windows\\Fonts\\segoeui.ttf"); // the font of our own host
    gui.frame([]{});
    const auto before=chart(w,h);
    const auto back=gpu.texture(w,h,DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_BIND_RENDER_TARGET,before.data());
    struct To {Gpu& gpu;ID3D11Texture2D* back;MenuCapture painter;} to{gpu,back.Get(),{}};
    FlatNotice card;
    card.draw(float(w),float(h),[](void* with,const ImDrawData& data) {
        auto& t=*static_cast<To*>(with);
        ComPtr<ID3D11RenderTargetView> view;
        expect(SUCCEEDED(t.gpu.device->CreateRenderTargetView(t.back,nullptr,&view)),"Card target");
        t.painter.onto(t.gpu.device.Get(),t.gpu.ctx.Get(),view.Get(),data,w,h);
    },&to);
    const auto after=gpu.read(back.Get());
    const auto& c=card.card();
    unsigned inside=0,outside=0;
    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)if(after[size_t(y)*w+x]!=before[size_t(y)*w+x])
        ++(c.has(float(x),float(y))?inside:outside);
    if(path) {
        std::ofstream out(path,std::ios::binary);
        out<<"P6\n"<<w<<' '<<h<<"\n255\n";
        for(auto p:after) {const char rgb[]{char(channel(p,0)),char(channel(p,1)),char(channel(p,2))};out.write(rgb,3);}
    }
    std::printf("Card %.0f x %.0f, changed %u inside, %u outside.\n",c.r-c.l,c.b-c.t,inside,outside);
    expect(!outside && inside>.6f*(c.r-c.l)*(c.b-c.t),"The card is missing or changed the rest of the picture");
    const auto red=after[size_t(card.button().t+6)*w+size_t(card.button().l+12)],
               plain=before[size_t(card.button().t+6)*w+size_t(card.button().l+12)];
    expect(channel(red,0)-channel(red,1)>channel(plain,0)-channel(plain,1)+20,"The button is not red");
    std::puts("PASS: The card covers only its own place in the monitor picture.");
}
} // namespace

int main(int argc,char** argv) try {
    if(argc==2 && !std::strcmp(argv[1],"--logic")) {testLogic();return 0;}
    Gpu game,headset;
#ifdef GW2VR_TEST_ADDON_WINDOWS
    if(argc==2 && !std::strcmp(argv[1],"--external-menus")){windowtest::test(game,headset);return 0;}
#endif
    if(argc==2 && !std::strcmp(argv[1],"--scaled-map-eyes")){scaledMap::test(game,&headset);return 0;}
    if(argc==2 && !std::strcmp(argv[1],"--menu-owner")) {testMenuOwner(game,headset);return 0;}
    if(argc==3 && !std::strcmp(argv[1],"--picture")) {picture(game,headset,argv[2]);return 0;}
    if(argc==3 && !std::strcmp(argv[1],"--card")) {testCard(game,argv[2]);return 0;}
    testCard(game,nullptr);
    testLogic();
    testCapture(game,headset);
    scaledMap::test(game);
    testWorldStereo();
    portrait::test(game);
    testLayerDistances();
    for(unsigned w:{640u,480u,360u})testRelief(headset,w);
    testPanelPopupDepth(headset);
    testUnpaintedSky(headset);
    testPlacement(headset);
    testRoom(headset);
    testMenus(game,headset);
    testBrand(game,headset);
    testMenuSources(game,headset);
    testMenuOwner(game,headset);
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
