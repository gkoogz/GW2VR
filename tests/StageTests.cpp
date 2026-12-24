// The map, loading pictures and Nexus windows inside the headset. Uses two
// software devices and no headset, game or Nexus.
#include "CurvedScreen.h"
#include "FlatNotice.h"
#include "MenuCapture.h"
#include "MenuFeed.h"
#include "VrStage.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <vector>

using namespace vr;
using Microsoft::WRL::ComPtr;
namespace {
void expect(bool ok,const char* message) {if(!ok)throw std::runtime_error(message);}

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
    std::puts("PASS: startup, map, travel, arrival, stall and failed return without a flat screen.");
}

std::vector<uint32_t> chart(unsigned w,unsigned h) {
    // Smooth, asymmetric colours identify every position on the sheet.
    std::vector<uint32_t> p(size_t(w)*h);
    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)
        p[size_t(y)*w+x]=0xff000000u|(40+x*180/w)|((40+y*180/h)<<8)|((60+(x+y)*140/(w+h))<<16);
    return p;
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
    explicit Gui(Gpu& gpu,float w,float h,const char* face=nullptr) {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        auto& io=ImGui::GetIO();
        io.IniFilename=nullptr;io.DisplaySize={w,h};io.DeltaTime=1.f/60;
        if(face && std::ifstream(face).good()) io.Fonts->AddFontFromFileTTF(face,17.f);
        unsigned char* data;int fw,fh;
        io.Fonts->GetTexDataAsRGBA32(&data,&fw,&fh);
        const auto atlas=gpu.texture(unsigned(fw),unsigned(fh),DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_BIND_SHADER_RESOURCE,data);
        expect(SUCCEEDED(gpu.device->CreateShaderResourceView(atlas.Get(),nullptr,&font)),"Font");
        io.Fonts->SetTexID(font.Get());
    }
    ~Gui() {ImGui::DestroyContext();}
    template<class Draw> ImDrawData* frame(Draw draw) {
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
    std::printf("PASS: Nexus window crosses to the headset with exact coverage, %u copies, game state intact.\n",capture.updates());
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
    if(argc==3 && !std::strcmp(argv[1],"--picture")) {picture(game,headset,argv[2]);return 0;}
    if(argc==3 && !std::strcmp(argv[1],"--card")) {testCard(game,argv[2]);return 0;}
    testCard(game,nullptr);
    testLogic();
    testPlacement(headset);
    testRoom(headset);
    testMenus(game,headset);
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
