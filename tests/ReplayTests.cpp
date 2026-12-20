// Offline experiment. Every resource and draw belongs to this test's WARP device.
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;
using Buffer = ComPtr<ID3D11Buffer>;
constexpr unsigned W=1000, H=500;
constexpr float focal=W/2.f;

void expect(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}
struct View {
    float rightX, rightZ;  // orthonormal horizontal basis, forward = (rightZ, -rightX)
    float offset, shift;   // metres along right, then optical center in tangent units
};
struct Marker {
    float x, y, z, id;
    float halfX, halfZ, halfHeight, unused;
};
constexpr Marker world[] = {
    {-.5f, .32f,-2, 1,  .08f,0,.08f,0},
    {   2,-1.28f,-8,2,  .32f,0,.32f,0},
    {  -4,0,0,      3,  0,-.16f,.16f,0},
    {   4,0,0,      4,  0, .16f,.16f,0},
    {   0,0,4,      5, -.16f,0,.16f,0}
};
// All five markers stay well away from frustum edges in the tested directions.
bool selected(View v, Marker m) {
    float d=m.x*v.rightZ-m.z*v.rightX;
    float x=m.x*v.rightX+m.z*v.rightZ-v.offset;
    return d>0 && std::abs(x-d*v.shift)<d && std::abs(m.y)<.5f*d;
}

constexpr char shader[] = R"(
cbuffer Camera : register(b0) { float2 right; float offset, shift; };
cbuffer Object : register(b1) { float4 center, extent; };
struct V { float4 clip : SV_Position; nointerpolation float id : TEXCOORD0; };
V vs(uint vertex : SV_VertexID) {
    float3 p = center.xyz;
    p.xz += (vertex & 1 ? 1 : -1)*extent.xy;
    p.y  += (vertex & 2 ? -1 : 1)*extent.z;
    float z = dot(p.xz,float2(right.y,-right.x));
    V o;
    o.clip = float4(dot(p.xz,right)-offset-shift*z, 2*p.y, 1.01*z-.101, z);
    o.id = center.w;
    return o;
}
float2 ps(V i) : SV_Target { return float2(i.id, i.clip.z); }
)";
ComPtr<ID3DBlob> compile(const char* entry, const char* target) {
    ComPtr<ID3DBlob> code, error;
    if (FAILED(D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,entry,target,
                          D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&error)))
        throw std::runtime_error(error ? static_cast<const char*>(error->GetBufferPointer()) : "Shader compile");
    return code;
}

struct Hit { double x=0,y=0,z=0; unsigned count=0; };
using Image = std::array<Hit,6>;
struct Draw { Buffer alias, snapshot; };

struct Lab {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Texture2D> target, staging;
    ComPtr<ID3D11RenderTargetView> rt;
    Buffer camera, object, privateEye;
    std::vector<Draw> recorded;

    Buffer constants(unsigned size) {
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=size;
        d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        Buffer b;
        expect(SUCCEEDED(device->CreateBuffer(&d,nullptr,&b)),"Create constants");
        return b;
    }

    Lab() {
        expect(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
            D3D11_SDK_VERSION,&device,nullptr,&ctx)),"Create WARP device");
        D3D11_TEXTURE2D_DESC d{};
        d.Width=W; d.Height=H;
        d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R32G32_FLOAT;
        d.BindFlags=D3D11_BIND_RENDER_TARGET;
        expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&target)),"Create target");
        expect(SUCCEEDED(device->CreateRenderTargetView(target.Get(),nullptr,&rt)),"Create RTV");
        d.BindFlags=0;
        d.Usage=D3D11_USAGE_STAGING;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&staging)),"Create readback");

        ComPtr<ID3D11VertexShader> vs;
        ComPtr<ID3D11PixelShader> ps;
        auto v=compile("vs","vs_4_0"), p=compile("ps","ps_4_0");
        expect(SUCCEEDED(device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),
            nullptr,&vs)),"Create VS");
        expect(SUCCEEDED(device->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),
            nullptr,&ps)),"Create PS");
        ctx->VSSetShader(vs.Get(),nullptr,0);
        ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        D3D11_VIEWPORT viewport{0,0,float(W),float(H),0,1};
        ctx->RSSetViewports(1,&viewport);
        camera=constants(sizeof(View));
        privateEye=constants(sizeof(View));
        object=constants(sizeof(Marker));
        bind(camera,object);
    }

    void bind(const Buffer& view, const Buffer& model) {
        ID3D11Buffer* pair[]{view.Get(),model.Get()};
        ctx->VSSetConstantBuffers(0,2,pair);
    }

    Image render(View view, bool replay, bool snapshot=true) {
        const float clear[4]{};
        ctx->ClearRenderTargetView(rt.Get(),clear);
        ctx->OMSetRenderTargets(1,rt.GetAddressOf(),nullptr);
        if (replay) {
            // Substitute the private camera only for these draws. The source
            // camera and source object constants are never overwritten here.
            ctx->UpdateSubresource(privateEye.Get(),0,nullptr,&view,0,0);
            for (auto& draw : recorded) {
                bind(privateEye,snapshot ? draw.snapshot : draw.alias);
                ctx->Draw(4,0);
            }
            bind(camera,object);
        } else {
            recorded.clear();
            ctx->UpdateSubresource(camera.Get(),0,nullptr,&view,0,0);
            for (const auto& m : world) if (selected(view,m)) {
                ctx->UpdateSubresource(object.Get(),0,nullptr,&m,0,0);
                Draw draw{object,constants(sizeof(Marker))};
                ctx->CopyResource(draw.snapshot.Get(),object.Get());
                recorded.push_back(draw);
                ctx->Draw(4,0);
            }
        }
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CopyResource(staging.Get(),target.Get());
        D3D11_MAPPED_SUBRESOURCE data{};
        expect(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&data)),"Read rasterized markers");
        Image image{};
        for (unsigned y=0;y<H;++y) {
            auto row=reinterpret_cast<const float*>(static_cast<const char*>(data.pData)+y*data.RowPitch);
            for (unsigned x=0;x<W;++x) {
                if (row[x*2]==0) continue;
                auto& hit=image.at(static_cast<unsigned>(row[x*2]));
                hit.x+=x+.5; hit.y+=y+.5;
                hit.z+=.101/(1.01-row[x*2+1]); // Invert the shader's perspective depth.
                ++hit.count;
            }
        }
        ctx->Unmap(staging.Get(),0);
        for (auto& h : image) if (h.count) { h.x/=h.count; h.y/=h.count; h.z/=h.count; }
        return image;
    }
};

void recover(const Image& image, View v, unsigned id) {
    const auto& h=image[id];
    expect(h.count==1600,"Expected a full 40 x 40 marker");
    double lateral=v.offset+h.z*((h.x-W*.5)/focal+v.shift);
    const auto& m=world[id-1];
    expect(std::abs(v.rightX*lateral+v.rightZ*h.z-m.x)<1e-4 &&
           std::abs((H*.5-h.y)*h.z/focal-m.y)<1e-4 &&
           std::abs(v.rightZ*lateral-v.rightX*h.z-m.z)<1e-4,"Unprojected world point drift");
}

void run() {
    Lab lab;
    const View center{1,0,0,0}, left{1,0,-.032f,0}, right{1,0,.032f,0}, offAxis{1,0,.032f,.024f};
    auto source=lab.render(center,false);
    expect(lab.recorded.size()==2,"Source visibility");
    auto broken=lab.render(center,true,false);
    expect(!broken[1].count && broken[2].count==1600,"Aliased constants failed to collapse");
    auto frozen=lab.render(center,true);
    auto l=lab.render(left,true),r=lab.render(right,true),a=lab.render(offAxis,true);
    for (unsigned id : {1u,2u}) {
        recover(source,center,id); recover(frozen,center,id);
        recover(l,left,id); recover(r,right,id); recover(a,offAxis,id);
        double disparity=l[id].x-r[id].x, shift=a[id].x-r[id].x;
        expect(std::abs(disparity-.064*focal/l[id].z)<.01,"Eye separation or sign");
        expect(std::abs(shift+12)<.01,"Asymmetric lens");
        std::printf("Depth %.1f m, L %.2f px, R %.2f px, disparity %.2f px, lens shift %+.2f px\n",
                    l[id].z,l[id].x,r[id].x,disparity,shift);
    }
    std::puts("Visible IDs with reused constants: 1/2 by handle, 2/2 by GPU snapshot.");
    const View turns[]={{0,-1,0,0},{0,1,0,0},{-1,0,0,0}};
    for (unsigned i=0;i<3;++i) {
        if (i) lab.render(center,false);
        auto old=lab.render(turns[i],true);
        for (auto& h : old) expect(!h.count,"Original draws leaked into turned view");
        auto fresh=lab.render(turns[i],false);
        expect(lab.recorded.size()==1,"Turn visibility");
        recover(fresh,turns[i],i+3);
        std::printf("Yaw %+d degrees, replay 0 pixels, fresh %u pixels (ID %u).\n",
                    i==0 ? -90 : i==1 ? 90 : 180, fresh[i+3].count,i+3);
    }
}
} // namespace

int main() try {
    run();
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr,"Replay test failed. %s\n",e.what());
    return 1;
}

