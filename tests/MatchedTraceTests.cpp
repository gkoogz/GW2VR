#include "MatchedTrace.h"
#include "TestDevice.h"
#include <cstdio>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;
void require(bool ok,const char* problem) {
    if(!ok) throw std::runtime_error(problem);
}
constexpr UINT n=256,side=32;
struct Fixture {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    vr::audit::MatchedTrace probe;
    explicit Fixture(bool warp) {
        require(vr::test::create(warp,nullptr,0,&device,&ctx),"device");
    }
    ComPtr<ID3D11ShaderResourceView> texture(DXGI_FORMAT fmt,const void* pixels) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=n;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=fmt;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{pixels,n*4,0};
        ComPtr<ID3D11Texture2D> pic;
        ComPtr<ID3D11ShaderResourceView> view;
        require(SUCCEEDED(device->CreateTexture2D(&d,&data,&pic)) &&
                SUCCEEDED(device->CreateShaderResourceView(pic.Get(),nullptr,&view)),"texture");
        return view;
    }
    UINT read(ID3D11UnorderedAccessView* view,UINT x,UINT y) {
        ComPtr<ID3D11Resource> from;view->GetResource(&from);
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=side;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R32_UINT;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> row;
        require(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&row)),"staging");
        ctx->CopyResource(row.Get(),from.Get());
        D3D11_MAPPED_SUBRESOURCE data{};
        require(SUCCEEDED(ctx->Map(row.Get(),0,D3D11_MAP_READ,0,&data)),"read");
        auto* bytes=static_cast<const uint8_t*>(data.pData);
        UINT result=reinterpret_cast<const UINT*>(bytes+data.RowPitch*y)[x];
        ctx->Unmap(row.Get(),0);
        return result;
    }
    void check() {
        std::vector<float> camera(n*n,.1f),eye(n*n,.008f);
        std::vector<UINT> pixels(n*n);
        for(UINT i=0;i<n*n;++i) pixels[i]=(i%n)<<8;
        // One occluder in the desktop, one thin ridge and one clear ray in the eye.
        camera[132*n+76]=.05f;
        eye[132*n+100]=.02f;
        eye[132*n+116]=0;
        auto a=texture(DXGI_FORMAT_R8G8B8A8_UNORM,pixels.data());
        auto b=texture(DXGI_FORMAT_R32_FLOAT,camera.data());
        auto c=texture(DXGI_FORMAT_R32_FLOAT,eye.data());
        vr::Eye pose;pose.position[0]=.625f;
        vr::Lens lens{1,1};
        ctx->CSSetShaderResources(2,1,a.GetAddressOf());
        require(probe.run(ctx.Get(),side,a.Get(),b.Get(),c.Get(),pose,lens,100),"trace");
        ComPtr<ID3D11ShaderResourceView> restored;
        ctx->CSGetShaderResources(2,1,&restored);
        require(restored.Get()==a.Get(),"binding changed");
        auto at=[&](UINT x) {return read(probe.hits(),x,16);};
        auto obs=[&](UINT x) {return read(probe.light(),x,16);};
        require((obs(16)&255)==140 && (obs(16)>>24)==140,"misregistration");
        const auto plain=at(16);
        // f32tof16 can truncate .08f/.008f to the half just below 10.
        const UINT metres=plain&65535;
        require((metres==0x4900 || metres==0x48ff) && (plain>>24)==16,"axial distance or support");
        require(((at(8)>>16)&255)==254,"occluder passed");
        require((at(12)>>31)==1,"thin edge missed");
        require((at(14)&65535)==0 && ((at(14)>>16)&255)==255,"clear eye matched");
        require(((at(31)>>16)&255)==255,"outside source matched");
        pose.position[0]=0;
        a=texture(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,pixels.data());
        require(probe.run(ctx.Get(),side,a.Get(),b.Get(),c.Get(),pose,lens,100),"linear trace");
        require((obs(16)&255)==132,"sRGB or pose refresh");
        vr::audit::TraceWindows windows;
        require(!windows.set({10001,0,0,0,0,0,0,0}),"Invalid window accepted");
        require(windows.set({2500,2500,7500,2500,2500,7500,7500,7500}),"Window setup");
        probe={};
        require(probe.run(ctx.Get(),side,a.Get(),b.Get(),c.Get(),pose,lens,100,windows),"Window trace");
        require((obs(8)&255)==64 && (obs(24)&255)==192,"Native windows shifted");
        require((obs(9)&255)==65 && (at(8)>>24)==4,"Non-contiguous window or incorrect support");
        // A quarter pixel of parallax. The nearest tap stays on 64.
        // The filtered control in the last channel should be 96.
        for(UINT y=0;y<n;++y) {
            pixels[y*n+65]=192<<8;
            camera[y*n+69]=.05f;
        }
        a=texture(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,pixels.data());
        b=texture(DXGI_FORMAT_R32_FLOAT,camera.data());
        pose.position[0]=.25f*10/128;
        require(probe.run(ctx.Get(),side,a.Get(),b.Get(),c.Get(),pose,lens,100,windows),"Partial trace");
        require((obs(8)&255)==64 && (obs(8)>>24)==96,"Blended control in display space");
        require((at(12)>>24)==1 && (obs(12)&255)==68 && (obs(12)>>24)==68,
                "One occluded neighbour contaminated the reference");
        require((at(13)>>24)==0,"Occluded centre still counted");
    }
};
}
int main(int argc,char**) {
    try {Fixture(argc==1).check();return 0;}
    catch(const std::exception& ex) {std::fprintf(stderr,"%s\n",ex.what());return 1;}
}
