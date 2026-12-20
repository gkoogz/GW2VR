#pragma once
// Synthetic fixtures ONLY. Never link this experiment into a game DLL.
// One-shot geometry diagnostic. Reissue a bounded indexed triangle list with
// the current vertex state, before its dynamic resources can be overwritten.
// Only our two small floating-point targets receive any output. We never
// bind the game's pixel shader, render targets, depth buffer or output UAVs.
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>
#include <cstdint>

namespace vr {
class IndexedProbe {
    using Context = ID3D11DeviceContext;
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    static constexpr unsigned w = 512, h = 288, limit = 20;
    Ptr<ID3DDeviceContextState> isolated;
    bool single{};
    Ptr<ID3D11GeometryShader> shift[2];
    Ptr<ID3D11PixelShader> pixels;
    Ptr<ID3D11RasterizerState> raster;
    Ptr<ID3D11RenderTargetView> target[2];
    Ptr<ID3D11Texture2D> output[2], staging[2];
    Ptr<ID3D11Query> fence;
    unsigned screenWidth{}, screenHeight{}, order{};
    unsigned draws{}, triangleLists{}, fullSize{}, boundDepth{}, simple{}, attempted{}, replays{};
    unsigned done{}, pairs{}, changedPairs{}, nonempty{}, smallB0{}, largeB0{}, wait{}, errors{};
    uint64_t different{}, covered{}, firstPixels{};
    bool pending{}, dual{}, frameUsed{};
    const char* state = "inactive";
    double minClipW = 1.e30, maxClipW = 0, bestDelta = 0;
public:
    bool ready() const { return isolated && errors == 0; }
    unsigned completed() const { return done; }
    unsigned shifted() const { return changedPairs; }
    double displacement() const { return bestDelta; }

    bool init(ID3D11Device* dev, unsigned width, unsigned height) {
        screenWidth = width; screenHeight = height;
        state = "private pipeline unavailable";
        if (!dev || dev->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0) return false;
        single = (dev->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED) != 0;
        state = "query unavailable";
        const D3D11_QUERY_DESC query{D3D11_QUERY_EVENT,0};
        if (FAILED(dev->CreateQuery(&query,&fence))) return false;
        state = "rasterizer unavailable";
        D3D11_RASTERIZER_DESC rs{};
        rs.CullMode = D3D11_CULL_NONE;
        rs.FillMode = D3D11_FILL_SOLID;
        rs.DepthClipEnable = TRUE;
        if (FAILED(dev->CreateRasterizerState(&rs,&raster))) return false;
        constexpr char src[] = R"(
struct P { float4 p : SV_Position; };
[maxvertexcount(3)] void project(triangle P tri[3], inout TriangleStream<P> stream) {
    [unroll] for (int i=0; i<3; ++i) {
        P o = tri[i];
        o.p.x += SHIFT;
        stream.Append(o);
    }
}
float positionW(float4 p : SV_Position) : SV_Target { return p.w; }
)";
        for (unsigned i=0; i<2; ++i) {
            state = "target allocation failed";
            D3D11_TEXTURE2D_DESC d{};
            d.Width = w; d.Height = h;
            d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
            d.Format = DXGI_FORMAT_R32_FLOAT;
            d.BindFlags = D3D11_BIND_RENDER_TARGET;
            if (FAILED(dev->CreateTexture2D(&d,nullptr,&output[i])) ||
                FAILED(dev->CreateRenderTargetView(output[i].Get(),nullptr,&target[i]))) return false;
            d.BindFlags = 0;
            d.Usage = D3D11_USAGE_STAGING;
            d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(dev->CreateTexture2D(&d,nullptr,&staging[i]))) return false;
            state = "shader creation failed";
            const D3D_SHADER_MACRO defs[] = {{"SHIFT", i ? "-0.0625" : "0.0625"},{nullptr,nullptr}};
            Ptr<ID3DBlob> gs, ps;
            if (FAILED(D3DCompile(src,sizeof(src)-1,nullptr,defs,nullptr,"project","gs_5_0",0,0,&gs,nullptr)) ||
                FAILED(dev->CreateGeometryShader(gs->GetBufferPointer(),gs->GetBufferSize(),nullptr,&shift[i]))) return false;
            if (!i && (FAILED(D3DCompile(src,sizeof(src)-1,nullptr,defs,nullptr,"positionW","ps_5_0",0,0,&ps,nullptr)) ||
                FAILED(dev->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&pixels)))) return false;
        }
        state = "context state unavailable";
        Ptr<ID3D11Device1> device;
        auto level=dev->GetFeatureLevel();
        if (FAILED(dev->QueryInterface(IID_PPV_ARGS(&device))) ||
            FAILED(device->CreateDeviceContextState(single ? D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED : 0,
                &level,1,D3D11_SDK_VERSION,__uuidof(ID3D11Device),nullptr,&isolated))) return false;
        state = "ready";
        return true;
    }

    // 'accept' checks a shader's observed creation signature. Unknown signatures
    // may only use the unmodified, one-view path with rasterizer-generated SV_Position.
    template<class Check>
    void inspect(Context* c, UINT count, UINT first, INT base, Check accept) noexcept {
        if (!ready() || pending || frameUsed || attempted >= limit || ++draws > 80000 ||
            count < 3 || count > 90000 || count%3 || c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return;
        D3D11_PRIMITIVE_TOPOLOGY topology{};
        c->IAGetPrimitiveTopology(&topology);
        if (topology != D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST) return;
        ++triangleLists;
        D3D11_VIEWPORT vp{};
        UINT n = 1;
        c->RSGetViewports(&n,&vp);
        if (n!=1 || vp.Width!=float(screenWidth) || vp.Height!=float(screenHeight) ||
            vp.TopLeftX!=0 || vp.TopLeftY!=0) return;
        ++fullSize;
        Ptr<ID3D11RenderTargetView> rt;
        Ptr<ID3D11DepthStencilView> depth;
        c->OMGetRenderTargets(1,&rt,&depth);
        if (!rt || !depth) return;
        ++boundDepth;
        Ptr<ID3D11VertexShader> vs;
        Ptr<ID3D11GeometryShader> gs;
        Ptr<ID3D11HullShader> hs;
        Ptr<ID3D11DomainShader> ds;
        UINT classes = 0;
        c->VSGetShader(&vs,nullptr,&classes);
        c->GSGetShader(&gs,nullptr,nullptr);
        c->HSGetShader(&hs,nullptr,nullptr);
        c->DSGetShader(&ds,nullptr,nullptr);
        if (classes || !vs || gs || hs || ds) return;
        Ptr<ID3D11Buffer> vb, ib, b0;
        Ptr<ID3D11InputLayout> layout;
        UINT stride{}, vbOff{}, ibOff{};
        DXGI_FORMAT indexFmt{};
        c->IAGetInputLayout(&layout);
        c->IAGetVertexBuffers(0,1,&vb,&stride,&vbOff);
        c->IAGetIndexBuffer(&ib,&indexFmt,&ibOff);
        c->VSGetConstantBuffers(0,1,&b0);
        if (!layout || !vb || !ib || !b0 || !stride || (indexFmt!=DXGI_FORMAT_R16_UINT && indexFmt!=DXGI_FORMAT_R32_UINT)) return;
        D3D11_BUFFER_DESC b{},idx{};
        b0->GetDesc(&b);
        ib->GetDesc(&idx);
        if (uint64_t(ibOff)+(uint64_t(first)+count)*(indexFmt==DXGI_FORMAT_R16_UINT?2:4)>idx.ByteWidth) return;
        if (b.ByteWidth==208) ++smallB0;
        if (b.ByteWidth==16464) ++largeB0;
        ++simple;
        if (order++ < (attempted*17u)%173u) return;
        dual = accept(vs.Get());
        // Reserve capacity for reflected shaders, even if they arrive later.
        if (!dual && attempted>=6) return;
        if (!dual && count<300) return;
        ++attempted;
        frameUsed = true;
        Ptr<ID3D11DeviceContext1> dc;
        if (FAILED(c->QueryInterface(IID_PPV_ARGS(&dc)))) { ++errors; return; }
        // Match all active IA streams, constants (including ranged D3D11.1
        // bindings), sampled vertex resources and samplers. Release getter refs.
        ID3D11Buffer* streams[32]{};
        UINT strides[32]{}, offsets[32]{};
        c->IAGetVertexBuffers(0,32,streams,strides,offsets);
        ID3D11Buffer* cb[14]{};
        UINT starts[14]{}, lengths[14]{};
        dc->VSGetConstantBuffers1(0,14,cb,starts,lengths);
        ID3D11ShaderResourceView* views[128]{};
        ID3D11SamplerState* samplers[16]{};
        c->VSGetShaderResources(0,128,views);
        c->VSGetSamplers(0,16,samplers);
        // Single-threaded devices reject deferred contexts. Switch to a
        // clean context state for the mod on this same render thread.
        Ptr<ID3DDeviceContextState> game;
        dc->SwapDeviceContextState(isolated.Get(),&game);
        if (game) {
            dc->IASetInputLayout(layout.Get());
            dc->IASetIndexBuffer(ib.Get(),indexFmt,ibOff);
            dc->IASetPrimitiveTopology(topology);
            dc->VSSetShader(vs.Get(),nullptr,0);
            dc->IASetVertexBuffers(0,32,streams,strides,offsets);
            dc->VSSetConstantBuffers1(0,14,cb,starts,lengths);
            dc->VSSetShaderResources(0,128,views);
            dc->VSSetSamplers(0,16,samplers);
        }
        for(auto* v:streams) if(v) v->Release();
        for(auto* v:cb) if(v) v->Release();
        for(auto* v:views) if(v) v->Release();
        for(auto* v:samplers) if(v) v->Release();
        if (!game) { ++errors; return; }
        dc->PSSetShader(pixels.Get(),nullptr,0);
        dc->RSSetState(raster.Get());
        const D3D11_VIEWPORT priv{0,0,float(w),float(h),0,1};
        dc->RSSetViewports(1,&priv);
        const float clear[4]{};
        for (unsigned i=0; i<(dual?2u:1u); ++i) {
            dc->ClearRenderTargetView(target[i].Get(),clear);
            dc->OMSetRenderTargets(1,target[i].GetAddressOf(),nullptr);
            dc->GSSetShader(dual?shift[i].Get():nullptr,nullptr,0);
            dc->DrawIndexed(count,first,base);
            dc->OMSetRenderTargets(0,nullptr,nullptr);
            dc->CopyResource(staging[i].Get(),output[i].Get());
        }
        dc->ClearState(); // drop private references while our state is active
        dc->SwapDeviceContextState(game.Get(),nullptr);
        c->End(fence.Get());
        ++replays;
        pending = true;
        wait = 0;
    }

    void poll(Context* c) noexcept {
        order = 0;
        frameUsed = false;
        if (!pending || !c || errors) return;
        if (++wait>120) { ++errors; return; }
        const HRESULT hr = c->GetData(fence.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if(hr==S_FALSE) return;
        if(hr!=S_OK) { ++errors; return; }
        D3D11_MAPPED_SUBRESOURCE m[2]{};
        const unsigned n = dual?2u:1u;
        for(unsigned i=0;i<n;++i) {
            const HRESULT map=c->Map(staging[i].Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m[i]);
            if(FAILED(map)) {
                if(i) c->Unmap(staging[0].Get(),0);
                if(map!=DXGI_ERROR_WAS_STILL_DRAWING) ++errors;
                return;
            }
        }
        unsigned hits[2]{}, delta{};
        double sum[2]{};
        for(unsigned y=0;y<h;++y) {
            const float* row[2]{};
            for(unsigned i=0;i<n;++i)
                row[i]=reinterpret_cast<const float*>(static_cast<const BYTE*>(m[i].pData)+y*m[i].RowPitch);
            for(unsigned x=0;x<w;++x) {
                bool hit[2]{};
                for(unsigned i=0;i<n;++i) {
                    const float rw=row[i][x];
                    hit[i]=std::isfinite(rw) && rw>0;
                    if(hit[i]) {
                        ++hits[i]; sum[i]+=x+.5;
                        minClipW=std::min(minClipW,double(rw));
                        maxClipW=std::max(maxClipW,double(rw));
                    }
                }
                if(dual && hit[0]!=hit[1]) ++delta;
            }
        }
        for(unsigned i=0;i<n;++i) c->Unmap(staging[i].Get(),0);
        if (hits[0]) ++nonempty;
        if (!done) firstPixels=hits[0];
        if (dual && hits[0] && hits[1]) {
            ++pairs;
            if(delta) ++changedPairs;
            different+=delta;
            bestDelta=std::max(bestDelta,std::abs(sum[0]/hits[0]-sum[1]/hits[1]));
        }
        covered+=hits[0];
        ++done; pending=false;
    }

    std::string report() const {
        std::ostringstream s;
        s << "D3D11 indexed replay | " << state << " | single-threaded " << single << " | errors " << errors
          << "\nInspected " << std::min(80000u,draws) << " | triangle lists " << triangleLists
          << " | full viewport " << fullSize << " | color and depth " << boundDepth
          << " | simple " << simple << " | b0 208B " << smallB0 << " | b0 16464B " << largeB0
          << "\nIssued " << replays << " | read " << done << " | nonempty " << nonempty
          << " | first target pixels " << firstPixels << " | total first-view pixels " << covered;
        if(nonempty) s << " | PS SV_Position.w range " << minClipW << " to " << maxClipW;
        s << "\nNonempty pairs " << pairs << " | different silhouettes " << changedPairs
          << " | XOR pixels " << different << " | max centroid separation " << bestDelta << " px"
          << "\nPrivate 512x288 R32F. Opposing clip-x offsets +/-0.0625, uncalibrated. No color or depth test.";
        return s.str();
    }
};
} // namespace vr
