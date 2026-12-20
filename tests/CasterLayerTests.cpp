#include "CasterLayer.h"
#include <cstdio>
#include <stdexcept>
using namespace vr;
using Microsoft::WRL::ComPtr;
void test(bool yes){if(!yes)throw std::runtime_error("private shadow layer");}
int main() try {
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext> c;
    test(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&c)));
    D3D11_TEXTURE2D_DESC t{};t.Width=t.Height=128;t.MipLevels=t.ArraySize=t.SampleDesc.Count=1;
    t.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;t.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> tex,z,st;
    ComPtr<ID3D11RenderTargetView> rt;
    ComPtr<ID3D11DepthStencilView> depth;
    test(SUCCEEDED(d->CreateTexture2D(&t,nullptr,&tex)) && SUCCEEDED(d->CreateRenderTargetView(tex.Get(),nullptr,&rt)));
    t.Format=DXGI_FORMAT_D32_FLOAT;t.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    test(SUCCEEDED(d->CreateTexture2D(&t,nullptr,&z)) && SUCCEEDED(d->CreateDepthStencilView(z.Get(),nullptr,&depth)));
    t.Format=DXGI_FORMAT_R32_TYPELESS;t.BindFlags=0;t.Usage=D3D11_USAGE_STAGING;t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    test(SUCCEEDED(d->CreateTexture2D(&t,nullptr,&st)));
    good_render::Camera cam{};cam.front[2]=cam.up[1]=1;
    ShadowSurface s;s.points={{-1,-1,-4},{0,1,-4},{1,-1,-4}};s.indices={0,1,2};
    CasterLayer layer;test(layer.build(d.Get(),s,cam,1));
    auto render=[&](Eye eye,float clear,unsigned tier=0){
        c->ClearDepthStencilView(depth.Get(),D3D11_CLEAR_DEPTH,clear,0);
        test(layer.draw(c.Get(),rt.Get(),depth.Get(),128,128,eye,cam,2,tier));
        c->CopyResource(st.Get(),z.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        test(SUCCEEDED(c->Map(st.Get(),0,D3D11_MAP_READ,0,&m)));
        const float val=reinterpret_cast<const float*>(static_cast<const unsigned char*>(m.pData)+64*m.RowPitch)[64];
        c->Unmap(st.Get(),0);return val;
    };
    Eye e;test(render(e,0)==0);
    e.orientation[1]=1;e.orientation[3]=0;
    test(std::abs(render(e,0)-.01976f)<.00001f);
    test(render(e,.025f)==.025f);
    cam.position[2]=1;
    test(std::abs(render(e,0)-.015808f)<.00001f);
    cam.position[2]=60;test(!layer.draw(c.Get(),rt.Get(),depth.Get(),128,128,e,cam,4));
    cam.position[2]=0;test(!layer.draw(c.Get(),rt.Get(),depth.Get(),128,128,e,cam,240002));
    s.points.insert(s.points.end(),{{-1,-1,-2},{0,1,-2},{1,-1,-2}});
    s.indices={0,1,2,3,4,5};
    s.baselineCorners=4;
    test(!layer.build(d.Get(),s,cam,1));
    s.baselineCorners=3;
    test(layer.build(d.Get(),s,cam,1));
    test(std::abs(render(e,0,1)-.01976f)<.00001f);
    test(std::abs(render(e,0,2)-.03952f)<.00001f);
    test(render(e,0)==render(e,render(e,0,1),2));
    std::puts("PASS: isolated rear-only surface, forward view clear, nearer scene protected, motion, expiry.");
    return 0;
} catch(const std::exception& ex){std::puts(ex.what());return 1;}
