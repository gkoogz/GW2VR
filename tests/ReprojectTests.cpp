// Numerical checks for the single-frame reconstruction path, independent of the XR runtime.
#include "Project.h"
#include "Theater.h"
#include "Settings.h"
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>
using namespace vr;

namespace {
constexpr UINT W = 400, H = 320;
void expect(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
void persistence() {
    const auto path = std::filesystem::current_path() / ("vr-projection-" + std::to_string(GetCurrentProcessId()) + ".txt");
    expect(!Settings{}.horizontal,"New players should be able to pan vertically");
    auto locked=Settings{};
    locked.horizontal=true;
    expect(locked.write(path) && Settings::read(path).horizontal,"Explicit level lock was lost");
    { std::ofstream(path) << "1\n2.9 1.8 0.1 1 1 0.7 10\n"; }
    auto s = Settings::read(path);
    expect(s.width == 2.9f && s.stereo && s.wantsDepth() && !s.immersive, "legacy settings");
    { std::ofstream(path) << "2\n2.9 1.8 0.1 1 1 0.7 10\n1 0.85 0.9 1\n"; }
    s=Settings::read(path);
    expect(!s.lockHeading && !s.surround && s.immersive && s.worldScale==.85f,"v2 migration");
    { std::ofstream(path) << "3\n2.9 1.8 0.1 1 1 0.7 10\n1 0.85 0.9 1\n1 1\n"; }
    s=Settings::read(path);
    expect(s.lockHeading && s.desk && s.surround,"0.9.6 settings migration");
    expect(s.horizontal && s.detail==1,"Upgrade should start with level controls and adaptive textures");
    expect(s.effects && s.behind==8 && s.above==5,"New camera/effects defaults");
    expect(!s.cameraOrigin && s.worldCursor,"Keep existing seat and enable independent pointer");
    expect(!s.arrowTurn,"A legacy installation has no confirmed turn bindings");
    s.behind=14.5f;s.above=8.5f;s.effects=false;s.cameraOrigin=2;s.worldCursor=false;s.arrowTurn=true;
    s.desk=s.horizontal=false;
    s.detail=2;
    s.lockHeading=s.surround=true;
    s.immersive = s.demo = true; s.stereo = s.hud = false;
    s.renderScale = .65f; s.worldScale = 1.25f;
    expect(s.write(path), "could not save");
    s = Settings::read(path);
    expect(!s.desk && !s.horizontal && s.detail==2,"Desk and detail preferences failed to round trip");
    expect(!s.effects && s.behind==14.5f && s.above==8.5f,"Boom/effect settings did not round trip");
    expect(s.cameraOrigin==2 && !s.worldCursor && s.arrowTurn,"Geometry camera settings did not round trip");
    s.cameraOrigin=100;s.clamp();
    expect(!s.cameraOrigin,"Invalid camera mode accepted");
    std::filesystem::remove(path);
    expect(s.immersive && !s.demo && s.wantsDepth() && !s.hud && s.worldScale == 1.25f &&
             s.renderScale == .65f && s.lockHeading && s.surround, "immersive persistence");
}
} // namespace

int main() try {
    persistence();
    expect(!Lens::perspective(0,1).valid() && !Lens::perspective(1,-1).valid() &&
           !Lens::perspective(std::numeric_limits<float>::quiet_NaN(),1).valid(), "invalid camera accepted");
    const Lens lens = Lens::perspective(2 * std::atan(.8f),1.25f);
    Eye eye;
    eye.up = .8f; eye.down = -.8f;
    expect(rotationCoverage(eye,lens)==1, "matched lenses");
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
        D3D11_SDK_VERSION,&device,nullptr,&ctx),"WARP");
    Project project;
    project.init(device.Get());
    auto texture = [&](DXGI_FORMAT fmt, UINT bind, const void* data=nullptr) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=W; d.Height=H; d.Format=fmt;
        d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.BindFlags=bind;
        if (!bind) { d.Usage=D3D11_USAGE_STAGING; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ; }
        D3D11_SUBRESOURCE_DATA initial{data,W*4,0};
        ComPtr<ID3D11Texture2D> t;
        check(device->CreateTexture2D(&d,data ? &initial : nullptr,&t),"test texture");
        return t;
    };
    Sample sample;
    sample.info.width = W; sample.info.height = H; sample.info.zFar = 100;
    sample.info.lens = lens;
    std::vector<float> z(W*H);
    std::vector<unsigned> rgb(W*H,0xff404040);
    for (UINT y=0; y<H; ++y) for (UINT x=0; x<W; ++x) {
        z[y*W+x] = y<H/2 ? .02f : .08f;
        if (x==200) rgb[y*W+x] = 0xff0000ff;
    }
    auto input = [&](DXGI_FORMAT fmt, const void* data, ComPtr<ID3D11ShaderResourceView>& view) {
        auto t=texture(fmt,D3D11_BIND_SHADER_RESOURCE,data);
        check(device->CreateShaderResourceView(t.Get(),nullptr,&view),"scene sample");
    };
    input(DXGI_FORMAT_R32_FLOAT,z.data(),sample.depth);
    input(DXGI_FORMAT_R8G8B8A8_UNORM,rgb.data(),sample.world);
    for (UINT y=0;y<H;++y) rgb[y*W+270]=0xff00ff00;
    input(DXGI_FORMAT_R8G8B8A8_UNORM,rgb.data(),sample.color);
    constexpr auto fmt=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    auto target=texture(fmt,D3D11_BIND_RENDER_TARGET), staging=texture(fmt,0);
    ComPtr<ID3D11RenderTargetView> rt;
    check(device->CreateRenderTargetView(target.Get(),nullptr,&rt),"test target");
    auto draw=[&](bool hud,Lens aperture={},bool cursor=false,float scale=1.f,const float* center=nullptr) {
        project.draw(ctx.Get(),rt.Get(),W,H,eye,sample,hud,cursor,false,aperture,scale,center);
        ctx->CopyResource(staging.Get(),target.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        check(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&map),"read projected pixels");
        for (UINT y=0;y<H;++y)
            memcpy(&rgb[y*W],static_cast<unsigned char*>(map.pData)+y*map.RowPitch,W*4);
        ctx->Unmap(staging.Get(),0);
    };
    const auto red=[&](unsigned x,unsigned y){return (rgb[y*W+x]&255)>245;};
    const auto green=[&](unsigned x,unsigned y){return ((rgb[y*W+x]>>8)&255)>245;};
    draw(false);
    expect(red(200,80)&&red(200,240)&&!green(270,80),"neutral camera or HUD off");
    // 200 px focal length. At a 16 cm lean, a 2 m object moves 16 px, an 8 m object 4 px.
    eye.position[0]=.16f;
    draw(true);
    expect(red(184,80)&&red(196,240),"metric lean parallax");
    expect(green(254,80)&&green(254,240)&&!green(270,80),"fixed 2 m HUD plane");
    eye.position[0]=-.16f;
    draw(false);
    expect(red(216,80)&&red(204,240),"opposite lean");
    eye.position[0]=0;
    eye.left=-.8f; eye.right=1.2f;
    draw(false);
    expect(red(160,80),"asymmetric projection center");
    eye.orientation[1]=1; eye.orientation[3]=0;
    draw(true);
    expect(rotationCoverage(eye,lens)==0 && (rgb[160*W+200]&255)<25,"unsupported view should fade");
    // Sweep both the desk and the tracked pose across the yaw seam.
    // Include large translations, lens asymmetry, canted views and a
    // change in world scale. HUD edges are independent from all of them.
    Theater theater;
    Eye pair[2];
    for(unsigned i=0;i<2;++i) {
        auto& e=pair[i];
        e.left=i?-.8f:-1.2f;e.right=i?1.2f:.8f;
        e.position[0]=i?.032f:-.032f;
        e.down=-.8f;e.up=.8f;
    }
    auto strongest=[&](int row,bool green) {
        int xBest=0,score=0;
        for(int x=0;x<int(W);++x) {
            auto c=rgb[row*W+x];
            int d=int(c&255)-int((c>>8)&255);
            if(green) d=-d;
            if(d>score) {score=d;xBest=x;}
        }
        if(score<=60) std::printf("Low contrast on %s at row %d score %d strongest %d yaw %.4f eye %.3f.\n",green?"HUD":"world",row,score,xBest,eye.orientation[1],eye.position[0]);
        expect(score>60,"No projected scene/HUD feature");
        return xBest;
    };
    int nearX[2]{},farX[2]{},hudX[2]{};
    expect(theater.fit(pair[0],pair[1],1.f,1.25f),"Theater fit");
    expect(theater.aperture.tanX>.72f && theater.aperture.tanX<.78f,"Binocular crop");
    for(unsigned i=0;i<2;++i) {
        eye=theater.eyes[i];
        draw(true,theater.aperture);
        nearX[i]=strongest(80,false);farX[i]=strongest(240,false);hudX[i]=strongest(240,true);
        expect((rgb[150*W+4]&255)<25 && (rgb[150*W+200]&255)>32,"Aperture missing");
        expect(hudX[i]==strongest(80,true),"HUD follows the depth field");
        const auto first=rgb;
        sample.info.deskYaw=-2.1f;
        sample.info.camera.front[0]=.99f;
        sample.info.camera.front[2]=-.1f;
        draw(true,theater.aperture);
        expect(first==rgb,"A drag moved the frame");
        sample.info.cursorX=.42f;sample.info.cursorY=.38f;
        draw(true,theater.aperture,true);
        expect(first!=rgb,"No theater cursor");
    }
    // Subtract the optical centre offset between asymmetric views.
    expect(std::abs(nearX[0]-nearX[1]-80-6)<=1 && std::abs(farX[0]-farX[1]-80-2)<=1,
           "Theater lost near/far binocular disparity");
    expect(std::abs(hudX[0]-hudX[1]-80-6)<=1,"Theater HUD depth");
    for(float yaw:{-3.14f,-.24f,0.f,.22f,3.14f}) {
        const float s=std::sin(yaw*.5f),c=std::cos(yaw*.5f);
        const float h[4]={0,s,0,c};
        for(int i=0;i<2;++i) {
            auto& e=pair[i];
            auto p=Theater::rotate(h,{i?.016f:-.016f,0,0});
            e.position[0]=.145f+p.x;e.position[1]=.08f+p.y;e.position[2]=-.04f+p.z;
            e.orientation[1]=i?-s:s;e.orientation[3]=i?-c:c;
        }
        expect(theater.fit(pair[0],pair[1],2,1.25f),"Head rotation failed");
        for(int i=0;i<2;++i) {
            eye=theater.eyes[i];
            draw(true,theater.aperture,false,2,theater.center);
            expect(std::abs(eye.position[0]-2*pair[i].position[0])<.00001f,"Lost physical head position");
            if(std::abs(yaw)>3) {
                expect(!green(200,80) && !red(200,240) &&
                       std::none_of(rgb.begin(),rgb.end(),[](unsigned v){return (v&255)>32 || ((v>>8)&255)>32;}),
                       "Screen followed a 180 degree turn");
                continue;
            }
            // Project a known HUD landmark on the SAME panel at z=-2.
            const float wx=2*theater.aperture.tanX*(270.5f/200-1);
            const float dx=wx-eye.position[0],dz=-2-eye.position[2];
            const float slope=(std::cos(yaw)*dx-std::sin(yaw)*dz)/
                              (-std::sin(yaw)*dx-std::cos(yaw)*dz);
            const float expected=(slope-eye.left)*W/(eye.right-eye.left)-.5f;
            expect(std::abs(strongest(180,true)-expected)<1.2f,"HUD landmark departed the room-space plane");
            const float sx=-eye.position[0];
            const float worldX=(std::cos(yaw)*sx-std::sin(yaw)*dz)/
                               (-std::sin(yaw)*sx-std::cos(yaw)*dz);
            expect(std::abs(strongest(180,false)-((worldX-eye.left)*W/(eye.right-eye.left)-.5f))<6,
                   "Screen contents detached from the panel while leaning");
        }
    }
    pair[0].orientation[1]=.05f;pair[0].orientation[3]=std::sqrt(.9975f);
    pair[1].orientation[1]=-.05f;pair[1].orientation[3]=std::sqrt(.9975f);
    expect(theater.fit(pair[0],pair[1],1.f,16.f/9) &&
           theater.eyes[0].orientation[1]>.045f && theater.eyes[1].orientation[1]<-.045f,
           "Per-eye rotations were flattened");
    expect(!theater.fit(pair[0],pair[1],1.f,0) && !theater.aperture.valid(),"Invalid frame survived");
    std::puts("PASS: stable theater, independent HUD and near/far parallax, asymmetric optics, head and desk turns.");
    std::puts("PASS: near 16 px / far 4 px, HUD 16 px, opposite lean, asymmetric lens, rear fade, settings.");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "Reprojection test failed: %s\n", e.what());
    return 1;
}
