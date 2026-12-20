// No client or headset. Exercise the private-device history renderer on WARP.
#include "Surround.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {
using namespace vr;
constexpr UINT W=320,H=180;
constexpr float rad=.01745329252f;
constexpr uint32_t red=0xff0000ff, green=0xff00ff00, blue=0xffff0000,
                   yellow=0xff00ffff, magenta=0xffff00ff;
void expect(bool value,const char* reason) {
    if (!value) throw std::runtime_error(reason);
}
struct Pixel {
    uint8_t r,g,b,a;
    bool dark() const { return r<40 && g<40 && b<40; }
    bool matches(uint32_t rgba) const {
        return ((rgba&255) ? r>100 : r<40) && (((rgba>>8)&255) ? g>100 : g<40) &&
               (((rgba>>16)&255) ? b>100 : b<40);
    }
};
struct Lab {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Texture2D> out,readback;
    ComPtr<ID3D11RenderTargetView> target;
    Surround history;
    uint64_t sequence=1;
    std::vector<Pixel> pixels=std::vector<Pixel>(W*H);

    Lab() {
        check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,
              D3D11_CREATE_DEVICE_SINGLETHREADED,nullptr,0,D3D11_SDK_VERSION,
              &device,nullptr,&ctx),"WARP");
        history.init(device.Get());
        out=texture(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
        readback=texture(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,0);
        check(device->CreateRenderTargetView(out.Get(),nullptr,&target),"Surround RTV");
    }
    ComPtr<ID3D11Texture2D> texture(DXGI_FORMAT fmt,UINT bind,const void* data=nullptr,
                                   UINT width=W,UINT height=H) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=width; d.Height=height; d.Format=fmt;
        d.MipLevels=d.SampleDesc.Count=d.ArraySize=1;
        d.BindFlags=bind;
        if (!bind) { d.Usage=D3D11_USAGE_STAGING; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ; }
        D3D11_SUBRESOURCE_DATA initial{data,width*4,0};
        ComPtr<ID3D11Texture2D> t;
        check(device->CreateTexture2D(&d,data ? &initial:nullptr,&t),"Surround texture");
        return t;
    }
    ComPtr<ID3D11ShaderResourceView> input(DXGI_FORMAT fmt,const void* data) {
        auto t=texture(fmt,D3D11_BIND_SHADER_RESOURCE,data);
        ComPtr<ID3D11ShaderResourceView> view;
        check(device->CreateShaderResourceView(t.Get(),nullptr,&view),"Surround input");
        return view;
    }
    Sample frame(float yaw,uint32_t rgb,bool hole=false) {
        Sample s;
        auto& f=s.info;
        f.width=W; f.height=H; f.zFar=100;
        f.sequence=sequence++;
        f.lens={.90f,.90f*H/W};
        f.camera.up[1]=1;
        f.camera.front[0]=std::sin(yaw*rad);
        f.camera.front[2]=std::cos(yaw*rad);
        f.camera.fov=2*std::atan(f.lens.tanY);
        f.camera.aspect=float(W)/H;
        const std::vector<uint32_t> world(W*H,rgb), hud(W*H,magenta);
        std::vector<float> z(W*H,.1f); // 10 m
        if (hole) for (UINT y=H/3;y<2*H/3;++y)
            for (UINT x=W/3;x<2*W/3;++x) z[y*W+x]=.02f; // 2 m
        s.world=input(DXGI_FORMAT_R8G8B8A8_UNORM,world.data());
        s.color=input(DXGI_FORMAT_R8G8B8A8_UNORM,hud.data());
        s.depth=input(DXGI_FORMAT_R32_FLOAT,z.data());
        return s;
    }
    void overwrite(const Sample& s) {
        // Production frame buffers are reused. A retained SRV alone loses
        // both the old color and the old depth after the next frame arrives.
        auto replacement=frame(0,magenta,true);
        auto copy=[&](ID3D11ShaderResourceView* dst,ID3D11ShaderResourceView* src) {
            ComPtr<ID3D11Resource> a,b;
            dst->GetResource(&a); src->GetResource(&b);
            ctx->CopyResource(a.Get(),b.Get());
        };
        copy(s.world.Get(),replacement.world.Get());
        copy(s.depth.Get(),replacement.depth.Get());
    }
    void remember(const Sample& s,uint64_t time) { history.remember(ctx.Get(),s,time); }
    void checkUnbound() {
        ComPtr<ID3D11RenderTargetView> color;
        ComPtr<ID3D11DepthStencilView> depth;
        ComPtr<ID3D11ShaderResourceView> vertex,pixel0,pixel1;
        ComPtr<ID3D11GeometryShader> gs;
        ComPtr<ID3D11Buffer> indices;
        ctx->OMGetRenderTargets(1,&color,&depth);
        ctx->VSGetShaderResources(0,1,&vertex);
        ctx->PSGetShaderResources(0,1,&pixel0);
        ctx->PSGetShaderResources(1,1,&pixel1);
        ctx->GSGetShader(&gs,nullptr,nullptr);
        ctx->IAGetIndexBuffer(&indices,nullptr,nullptr);
        expect(!color && !depth && !vertex && !pixel0 && !pixel1 && !gs && !indices,
               "Historical shader or resource remained bound");
    }
    Pixel at(UINT x=W/2,UINT y=H/2) const { return pixels[y*W+x]; }
    bool draw(const Sample& current,float relativeYaw,uint64_t time,float eyeZ=0) {
        Eye e;
        e.position[2]=eyeZ;
        // Positive camera yaw turns toward +X in the left-handed world.
        // The OpenXR observer looks along -Z, so its quaternion has opposite yaw.
        e.orientation[1]=-std::sin(.5f*relativeYaw*rad);
        e.orientation[3]=std::cos(.5f*relativeYaw*rad);
        e.down=-float(H)/W;
        e.up=-e.down;
        const float poison[]{1,0,1,1};
        ctx->ClearRenderTargetView(target.Get(),poison);
        const bool submitted=history.draw(ctx.Get(),target.Get(),W,H,e,current,time);
        checkUnbound();
        ctx->CopyResource(readback.Get(),out.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        check(ctx->Map(readback.Get(),0,D3D11_MAP_READ,0,&map),"Read history");
        for (UINT y=0;y<H;++y)
            std::memcpy(&pixels[y*W],static_cast<BYTE*>(map.pData)+y*map.RowPitch,W*4);
        ctx->Unmap(readback.Get(),0);
        return submitted;
    }
};

void headings(Lab& lab) {
    const auto current=lab.frame(30,magenta);
    expect(!lab.draw(current,-30,50) && lab.at().dark(),"Empty cache did not clear");
    const auto first=lab.frame(0,red);
    lab.remember(first,100);
    lab.overwrite(first);
    lab.remember(lab.frame(29,magenta),125);
    expect(lab.history.count()==1,"Oversampled nearby headings");
    lab.remember(lab.frame(90,green),200);
    lab.remember(lab.frame(180,blue),300);
    lab.remember(lab.frame(-90,yellow),400);
    expect(lab.history.count()==4,"Incomplete set of cardinal views");
    struct Case { float direction; uint32_t expected; };
    const Case cases[]={{0,red},{90,green},{180,blue},{-90,yellow}};
    for (auto item : cases) {
        expect(lab.draw(current,item.direction-30,500),"No historical submission");
        auto c=lab.at();
        std::printf("World heading %+.0f deg | center RGB %u %u %u\n",item.direction,
                    unsigned(c.r),unsigned(c.g),unsigned(c.b));
        expect(c.matches(item.expected),"Wrong historical heading, HUD leak or aliased snapshot");
    }
    lab.draw(current,15,500); // world heading 45 degrees, between two 84-degree source views
    expect(lab.at().dark(),"An unseen direction was filled");
    auto heading=lab.frame(2,magenta);
    lab.draw(heading,-2,550);
    expect(lab.at().dark(),"Historical view replaced the live heading");
}

void depthAndAge(Lab& lab) {
    lab.history.reset();
    const auto live=lab.frame(0,magenta);
    lab.remember(lab.frame(90,green,true),1000);
    expect(lab.draw(live,90,1100) && lab.at().dark() && lab.at(240).matches(green),
           "Near occluder was replayed or surrounding scenery vanished");
    const auto full=lab.at(240).g;
    lab.draw(live,90,12000);
    const auto faded=lab.at(240).g;
    expect(faded>30 && faded<full,"History age fade");
    const bool expired=lab.draw(live,90,13100);
    const auto dark=lab.at(240).g;
    std::printf("History green at ages 0.1, 11, 12.1 s | %u %u %u\n",
                unsigned(full),unsigned(faded),unsigned(dark));
    expect(!expired && lab.at(240).dark(),"Expired scenery remained visible");
}

void translation(Lab& lab) {
    lab.history.reset();
    auto source=lab.frame(0,green);
    std::vector<uint32_t> pattern(W*H,green);
    for (UINT y=0;y<H;++y) for (UINT x=152;x<168;++x) pattern[y*W+x]=red;
    source.world=lab.input(DXGI_FORMAT_R8G8B8A8_UNORM,pattern.data());
    lab.remember(source,100);
    auto live=lab.frame(90,magenta);
    auto stripe=[&](float x,float eyeZ) {
        live.info.camera.position[0]=x;
        expect(lab.draw(live,-90,200,eyeZ),"Missing translated scenery");
        double sum=0;
        unsigned count=0;
        for (UINT i=0;i<W;++i) if (lab.at(i).matches(red)) { sum+=i+.5; ++count; }
        expect(count>10 && count<18,"Reprojected stripe width");
        return sum/count;
    };
    // The camera faces +X. Its local XR -Z also points +X in the world.
    // At 10 m depth and 160 px focal length every 0.625 m moves the stripe 10 px.
    const double a=stripe(0,0), b=stripe(1.25f,0), c=stripe(1.25f,-.625f);
    std::printf("Stored stripe x | center %.1f, translated %.1f, translated plus eye %.1f px\n",a,b,c);
    expect(std::abs(a-160)<1 && std::abs(b-140)<1 && std::abs(c-130)<1,"Camera or eye translation");
}

void stationaryEdges(Lab& lab) {
    lab.history.reset();
    auto source=lab.frame(0,green), current=lab.frame(90,magenta);
    std::vector<uint32_t> color(W*H,green);
    std::vector<float> depth(W*H,.1f);
    for(UINT y=0;y<H;++y) for(UINT x=80;x<240;++x) {
        depth[y*W+x]=.0256f;
        if(x>=152 && x<168) color[y*W+x]=red;
    }
    source.world=lab.input(DXGI_FORMAT_R8G8B8A8_UNORM,color.data());
    source.depth=lab.input(DXGI_FORMAT_R32_FLOAT,depth.data());
    lab.remember(source,100);
    expect(lab.draw(current,-90,200),"Missing stationary view");
    for(UINT x=22;x<298;++x)
        expect(!lab.at(x).dark(),"Crack at stationary 2.56 m to 10 m depth boundary");
    auto center=[&](float eyeZ) {
        expect(lab.draw(current,-90,250,eyeZ),"Missing eye");
        double sum=0;
        unsigned n=0;
        for(UINT x=120;x<200;++x) if(lab.at(x).matches(red)) {sum+=x+.5; ++n;}
        expect(n>=12 && n<=16,"Missing marker in recent view");
        return sum/n;
    };
    const double difference=center(.032f)-center(-.032f);
    std::printf("Stationary replay at 2.56 m | disparity %.2f px\n",difference);
    expect(std::abs(difference-4)<.1,"Wrong depth or eye order at a 64 mm baseline");
}

void overlap(Lab& lab) {
    auto nearView=lab.frame(-20,green), farView=lab.frame(20,red), live=lab.frame(90,magenta);
    const std::vector<float> z(W*H,.06f); // 6 m versus 10 m
    nearView.depth=lab.input(DXGI_FORMAT_R32_FLOAT,z.data());
    for (bool reverse : {false,true}) {
        lab.history.reset();
        lab.remember(reverse ? nearView : farView,100);
        lab.remember(reverse ? farView : nearView,200);
        expect(lab.history.count()==2,"Missing overlapping views");
        expect(lab.draw(live,-90,250) && lab.at().matches(green),
               "Far scenery overwrote a nearer stored surface");
    }
}

void budgetAndReplacement(Lab& lab) {
    lab.history.reset();
    for (int i=0;i<9;++i) lab.remember(lab.frame(40.f*i,green),100+i);
    expect(lab.history.count()==8,"Exceeded view count limit");
    lab.history.reset();
    // Only depth is large. Accounting by window size or color alone would
    // incorrectly keep all six frames. The source itself is reused.
    constexpr UINT side=2400; // Five 5.76 MP views fit. Six exceed 32 MP.
    std::vector<float> z(side*side,.1f);
    auto texture=lab.texture(DXGI_FORMAT_R32_FLOAT,D3D11_BIND_SHADER_RESOURCE,z.data(),side,side);
    ComPtr<ID3D11ShaderResourceView> depth;
    check(lab.device->CreateShaderResourceView(texture.Get(),nullptr,&depth),"Large depth source");
    for(int i=0;i<6;++i) {
        auto sample=lab.frame(60.f*i,i ? green : red);
        sample.depth=depth;
        lab.remember(sample,200+i);
    }
    expect(lab.history.count()==5,"32 MP snapshot budget exceeded");
    const auto live=lab.frame(90,magenta);
    lab.draw(live,-90,300);
    expect(lab.at().dark(),"Oldest heading was not evicted");
    auto bad=lab.frame(60,magenta);
    bad.depth=bad.world; // Same dimensions as the window, wrong format.
    lab.remember(bad,1500);
    expect(lab.history.count()==5 && lab.draw(live,-30,1501) && lab.at().matches(green),
           "Invalid replacement displaced valid history");
    lab.history.reset();
}

void asymmetricViews(Lab& lab) {
    lab.history.reset();
    constexpr UINT w=258,h=166;
    constexpr auto fmt=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    auto image=lab.texture(fmt,D3D11_BIND_RENDER_TARGET,nullptr,w,h);
    auto pixel=lab.texture(fmt,0,nullptr,1,1);
    ComPtr<ID3D11RenderTargetView> target;
    check(lab.device->CreateRenderTargetView(image.Get(),nullptr,&target),"Second eye RTV");
    const auto live=lab.frame(90,magenta);
    const auto source=lab.frame(0,green);
    Eye eye;
    eye.orientation[1]=eye.orientation[3]=.70710678f;
    eye.up=float(h)/w;
    eye.down=-eye.up;
    auto secondEye=[&](bool visible) {
        expect(lab.history.draw(lab.ctx.Get(),target.Get(),w,h,eye,live,200)==visible,
               "Unexpected draw result on the second eye");
        lab.checkUnbound();
        D3D11_BOX box{w/2,h/2,0,w/2+1,h/2+1,1};
        lab.ctx->CopySubresourceRegion(pixel.Get(),0,0,0,0,image.Get(),0,&box);
        D3D11_MAPPED_SUBRESOURCE map{};
        check(lab.ctx->Map(pixel.Get(),0,D3D11_MAP_READ,0,&map),"Second eye history");
        const auto color=*static_cast<const Pixel*>(map.pData);
        lab.ctx->Unmap(pixel.Get(),0);
        expect(visible ? color.matches(green) : color.dark(),"Wrong second eye history");
    };
    for(int pass=0;pass<2;++pass) {
        lab.remember(source,100);
        for(int pair=0;pair<3;++pair) {
            expect(lab.draw(live,-90,200) && lab.at().matches(green),"Wrong first eye history");
            secondEye(true);
        }
        lab.history.reset();
        secondEye(false);
    }
}

void invalidate(Lab& lab) {
    lab.history.reset();
    auto bad=lab.frame(0,red);
    bad.info.camera.front[2]=std::numeric_limits<float>::quiet_NaN();
    lab.remember(bad,100);
    bad=lab.frame(0,red); bad.info.camera.up[1]=0;
    lab.remember(bad,110);
    bad=lab.frame(0,red); bad.depth.Reset();
    lab.remember(bad,120);
    bad=lab.frame(0,red); bad.world.Reset();
    lab.remember(bad,130);
    bad=lab.frame(0,red); bad.info.zFar=0;
    lab.remember(bad,140);
    bad=lab.frame(0,red); bad.info.lens={};
    lab.remember(bad,150);
    bad=lab.frame(0,red); bad.info.sequence=0;
    lab.remember(bad,160);
    expect(!lab.history.count(),"Invalid source added to history");

    lab.remember(lab.frame(0,red),200);
    lab.remember(lab.frame(90,green),300);
    expect(lab.history.count()==2,"Could not recover after invalid input");
    auto moved=lab.frame(180,blue);
    moved.info.camera.position[0]=26;
    lab.remember(moved,400);
    expect(lab.history.count()<=1,"Teleport retained old views");
    lab.draw(moved,180,500);
    expect(lab.at().dark(),"Scenery leaked across a teleport");
    lab.history.reset();
    expect(!lab.history.count() && !lab.draw(moved,0,600) && lab.at().dark(),"History reset");
}
} // namespace

int main() try {
    Lab lab;
    headings(lab);
    depthAndAge(lab);
    translation(lab);
    stationaryEdges(lab);
    overlap(lab);
    budgetAndReplacement(lab);
    asymmetricViews(lab);
    invalidate(lab);
    std::puts("PASS: WARP history, depth, age, budget, asymmetric eyes, invalidation and cleanup.");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr,"Surround test failed. %s\n",e.what());
    return 1;
}

