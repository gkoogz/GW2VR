// Synthetic, CPU-authored geometry and images on a private WARP device.
#include "SurfaceStereo.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace {
using namespace vr;
constexpr UINT W=500,H=300;
constexpr float focal=W*.5f;
constexpr uint32_t red=0xff0000ff, green=0xff00ff00, blue=0xffff0000,
                   yellow=0xff00ffff, magenta=0xffff00ff, black=0xff000000;
void expect(bool value,const char* why) {
    if (!value) throw std::runtime_error(why);
}

struct Image {
    unsigned width,height;
    std::vector<uint32_t> data;
    uint32_t at(unsigned x,unsigned y=H/2) const { return data.at(y*width+x); }
    double centroid(uint32_t color) const {
        unsigned n=0;
        double sum=0;
        for (unsigned i=0;i<data.size();++i)
            if (data[i]==color) { ++n; sum+=i%width+.5; }
        expect(n>0,"Missing color patch");
        return sum/n;
    }
};

struct Fixture {
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext> ctx;
    SurfaceStereo renderer;
    Sample sample;
    SurfaceMesh mesh;
    std::vector<uint32_t> rgb=std::vector<uint32_t>(W*H,black);
    std::vector<float> z=std::vector<float>(W*H,1.f);

    Fixture() {
        check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,
              D3D11_CREATE_DEVICE_SINGLETHREADED,nullptr,0,D3D11_SDK_VERSION,
              &gpu,nullptr,&ctx),"Create WARP device");
        renderer.init(gpu.Get());
        sample.info.width=W;
        sample.info.height=H;
        sample.info.zFar=100;
        sample.info.lens={1,H*.5f/focal};
        sample.info.sequence=1;
        // The final frame contains a fake full-screen HUD which must never leak.
        const std::vector<uint32_t> hud(W*H,yellow);
        sample.color=input(DXGI_FORMAT_R8G8B8A8_UNORM,hud.data());
    }

    ComPtr<ID3D11Texture2D> texture(unsigned w,unsigned h,DXGI_FORMAT fmt,UINT bind,const void* data=nullptr) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w; d.Height=h; d.Format=fmt;
        d.ArraySize=d.SampleDesc.Count=d.MipLevels=1;
        d.BindFlags=bind;
        if (!bind) { d.Usage=D3D11_USAGE_STAGING; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ; }
        D3D11_SUBRESOURCE_DATA bytes{data,w*4,0};
        ComPtr<ID3D11Texture2D> result;
        check(gpu->CreateTexture2D(&d,data ? &bytes:nullptr,&result),"Create test texture");
        return result;
    }
    ComPtr<ID3D11ShaderResourceView> input(DXGI_FORMAT format,const void* data) {
        auto t=texture(W,H,format,D3D11_BIND_SHADER_RESOURCE,data);
        ComPtr<ID3D11ShaderResourceView> v;
        check(gpu->CreateShaderResourceView(t.Get(),nullptr,&v),"Create surface source");
        return v;
    }
    void upload() {
        sample.world=input(DXGI_FORMAT_R8G8B8A8_UNORM,rgb.data());
        sample.depth=input(DXGI_FORMAT_R32_FLOAT,z.data());
        renderer.upload(ctx.Get(),mesh);
    }
    // Construct the surface analytically. Its normalized source depth is
    // linear along the camera axis, reciprocal across the projected plane.
    void quad(int l,int t,int r,int b,float leftZ,float rightZ,uint32_t color) {
        auto point=[](int x,int y,float d) {
            return SurfacePoint{(x-W*.5f)*d/focal,(H*.5f-y)*d/focal,d};
        };
        auto a=point(l,t,leftZ), q=point(r,t,rightZ), c=point(l,b,leftZ), d=point(r,b,rightZ);
        mesh.vertices.insert(mesh.vertices.end(),{a,q,c,c,q,d});
        for (int y=t;y<b;++y) for (int x=l;x<r;++x) {
            float s=(x+.5f-l)/(r-l);
            float value=1.f/((1-s)/leftZ+s/rightZ)/sample.info.zFar;
            const unsigned i=y*W+x;
            if (value<z[i]) { z[i]=value; rgb[i]=color; }
        }
    }
    void unbound() const {
        ComPtr<ID3D11RenderTargetView> color;
        ComPtr<ID3D11DepthStencilView> dsv;
        ComPtr<ID3D11ShaderResourceView> a,b;
        ComPtr<ID3D11Buffer> stream;
        ctx->OMGetRenderTargets(1,&color,&dsv);
        ctx->PSGetShaderResources(0,1,&a);
        ctx->PSGetShaderResources(1,1,&b);
        ctx->IAGetVertexBuffers(0,1,&stream,nullptr,nullptr);
        expect(!color && !dsv && !a && !b && !stream,"Surface resources remained bound");
    }
    Image draw(Eye eye,bool mark=false,bool overlay=false,unsigned w=W,unsigned h=H) {
        constexpr auto format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        auto color=texture(w,h,format,D3D11_BIND_RENDER_TARGET);
        auto staging=texture(w,h,format,0);
        ComPtr<ID3D11RenderTargetView> target;
        check(gpu->CreateRenderTargetView(color.Get(),nullptr,&target),"Test RTV");
        const float underlay[]{1,1,0,1};
        ctx->ClearRenderTargetView(target.Get(),underlay);
        renderer.draw(ctx.Get(),target.Get(),w,h,eye,sample,mark,overlay);
        unbound();
        ctx->CopyResource(staging.Get(),color.Get());
        Image out{w,h,std::vector<uint32_t>(w*h)};
        D3D11_MAPPED_SUBRESOURCE m{};
        check(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m),"Read surface target");
        for (unsigned i=0;i<h;++i)
            std::memcpy(&out.data[i*w],static_cast<BYTE*>(m.pData)+i*m.RowPitch,w*4);
        ctx->Unmap(staging.Get(),0);
        return out;
    }
};

Eye view(float x=0) {
    Eye e;
    e.position[0]=x;
    e.down=-.5f*H/focal;
    e.up=-e.down;
    return e;
}

void stereo(Fixture& f) {
    f.quad(180,130,220,170,2,2,red);
    f.quad(310,130,350,170,8,8,green);
    f.upload();
    auto l=f.draw(view(-.032f)),r=f.draw(view(.032f));
    const double nearPx=l.centroid(red)-r.centroid(red);
    const double farPx=l.centroid(green)-r.centroid(green);
    expect(nearPx==8 && farPx==2,"Wrong eye separation");
    expect(l.at(0,0)==black && r.at(0,0)==black,"Standalone clear");
    auto e=view(.032f);
    e.left+=.048f; e.right+=.048f;
    auto asymmetric=f.draw(e);
    expect(asymmetric.centroid(red)==r.centroid(red)-12 &&
           asymmetric.centroid(green)==r.centroid(green)-12,"Asymmetric projection center");
    std::printf("Disparity at 2 m / 8 m = %.0f / %.0f px, asymmetric center shift -12 px\n",nearPx,farPx);
    auto scaled=f.draw(view(),false,true,W/2,H/2);
    expect(scaled.at(100,75)==red && scaled.at(165,75)==green && scaled.at(0,0)==yellow,
           "Resize or overlay failed");
}

void occlusion(Fixture& f) {
    f.mesh.vertices.clear();
    std::fill(f.z.begin(),f.z.end(),1.f);
    f.quad(0,0,W,H,8,8,blue);
    f.quad(230,110,270,190,2,2,green);
    for (int order=0;order<2;++order) {
        f.upload();
        auto left=f.draw(view(-.032f),true);
        expect(left.at(232)==magenta && left.at(273)==green && left.at(180)==blue,
               "Revealed background, depth ordering or projection failed");
        auto right=f.draw(view(.032f),true);
        expect(right.at(268)==magenta && right.at(226)==green,"Right eye visibility");
        expect(f.draw(view(-.034f)).at(234)==green,"Foreground color bled across depth edge");
        std::rotate(f.mesh.vertices.begin(),f.mesh.vertices.begin()+6,f.mesh.vertices.end());
    }
    expect(f.draw(view(-.032f)).at(232)==black,"Unverified background received color");
    auto composed=f.draw(view(-.032f),true,true);
    expect(composed.at(232)==yellow && composed.at(270)==green && composed.at(100)==blue,
           "Overlay did not preserve the underlying frame");

    // Hide the foreground from the source image but keep its surface.
    // A discarded near pixel must not uncover the valid blue geometry behind it.
    std::fill(f.z.begin(),f.z.end(),.08f);
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    f.upload();
    expect(f.draw(view(),true).at(250)==magenta && f.draw(view(),true,true).at(250)==yellow,
           "Occluded surface leaked through rejected foreground");
    std::puts("Both draw orders, exposed samples, validated edges and overlay passed.");
}

void oblique(Fixture& f) {
    f.mesh.vertices.clear();
    std::fill(f.z.begin(),f.z.end(),1.f);
    f.quad(80,35,420,265,2,9,0);
    for (UINT y=0;y<H;++y) for (UINT x=0;x<W;++x)
        f.rgb[y*W+x]=black | (x/2) | ((y/2)<<8);
    f.upload();
    const float yaw=.24f;
    auto e=view(.14f);
    e.position[1]=.04f; e.position[2]=-.06f;
    e.orientation[1]=std::sin(yaw*.5f);
    e.orientation[3]=std::cos(yaw*.5f);
    e.left=-.92f; e.right=1.03f; e.up=.64f; e.down=-.51f;
    const auto image=f.draw(e,true);
    // Independent camera ray / slanted plane intersection in metres.
    // For depth linear in inverse Z across x, the plane is A*z + B*x = 1.
    const double a=(1./2+1./9)*.5,b=focal*(1./9-1./2)/340;
    for (int x : {220,260,300,340,380}) for (int y : {100,150,200}) {
        const double sx=e.left+(e.right-e.left)*(x+.5)/W;
        const double sy=e.up+(e.down-e.up)*(y+.5)/H;
        const double dx=std::cos(yaw)*sx-std::sin(yaw), dz=std::sin(yaw)*sx+std::cos(yaw);
        const double t=(1-a*.06-b*.14)/(a*dz+b*dx);
        const double u=W*.5+focal*(.14+t*dx)/(.06+t*dz);
        const double v=H*.5-focal*(.04+t*sy)/(.06+t*dz);
        const auto rgb=image.at(x,y);
        expect(std::abs(double(rgb&255)-u*.5)<2 &&
               std::abs(double((rgb>>8)&255)-v*.5)<2,"Projective coordinates or sRGB incorrect");
    }
    std::puts("15 slanted-plane samples matched analytic rays under rotation and translation.");
}

void rejectMissingEvidence(Fixture& f) {
    f.mesh.vertices.clear();
    std::fill(f.z.begin(),f.z.end(),1.f);
    f.quad(0,0,W,H,5,5,red);
    // No evidence for sky, invalid depth or an inconsistent surface.
    const float bad[]{1,0,std::numeric_limits<float>::quiet_NaN(),.08f};
    for (unsigned x=0;x<4;++x)
        for (unsigned y=0;y<H;++y) f.z[y*W+120+x*60]=bad[x];
    f.upload();
    const auto debug=f.draw(view(),true);
    for (unsigned x=0;x<4;++x)
        expect(debug.at(120+x*60)==magenta,"Unverified surface accepted");
    expect(debug.at(160)==red,"Known surface rejected");
    Eye rear=view();
    rear.orientation[1]=1;
    rear.orientation[3]=0;
    expect(f.draw(rear,true).at(W/2)==black,"Rear view used forward-facing geometry");
    f.sample.depth.Reset();
    expect(f.draw(view(),true,true).at(W/2)==yellow,"Missing source depth damaged overlay");
    f.upload();
}
} // namespace

int main() try {
    Fixture f;
    stereo(f);
    occlusion(f);
    oblique(f);
    rejectMissingEvidence(f);
    f.renderer.upload(f.ctx.Get(),{});
    expect(f.draw(view()).at(250)==black && f.draw(view(),true,true).at(250)==yellow,
           "Empty mesh retained previous surface");
    expect(f.gpu->GetDeviceRemovedReason()==S_OK,"Lost test device");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr,"Surface stereo test failed. %s\n",e.what());
    return 1;
}

