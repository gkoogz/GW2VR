#pragma once
#ifdef GW2VR_TEST_DRAW_BINDINGS
#include "DrawBindings.h"
#endif
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <algorithm>
#include <sstream>
#include <string>
#include <cstdint>

namespace vr {
// Diagnostic only. Observe descriptors for one short frame interval. No
// submission, buffer reads, surfaces, saved coordinates or persistent pointers.
class DrawCensus {
    using Context = ID3D11DeviceContext;
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    unsigned width{},height{},draws{},full{},colorDepth{},simple{},linked{},b0{},gated{};
    unsigned subranges{},frames{},inFrame{};
    uint64_t indices{};
    bool single{};
    std::array<unsigned,4097> sizes{};
public:
    bool init(ID3D11Device* dev,UINT w,UINT h) {
        if(!dev || !w || !h) return false;
        single=(dev->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED)!=0;
        width=w; height=h;
        // A new capture reuses this probe, including after a stopped session.
        // Keep accumulated statistics but open a fresh one-frame interval.
        restart();
        return true;
    }
    void poll(Context*) noexcept { ++frames; }
    void restart() noexcept { frames=inFrame=0; }
    template<class Check>
    void inspect(Context* c,UINT n,UINT,INT,Check accept,bool* strip=nullptr,bool details=true) noexcept {
        if(!frames || frames>1 || inFrame>=20000) return;
        ++draws; ++inFrame;
        D3D11_PRIMITIVE_TOPOLOGY topology{};
        c->IAGetPrimitiveTopology(&topology);
        if(strip) *strip=topology==D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
        if(n<3 || (!(strip && *strip) && (topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST || n%3))) return;
        D3D11_VIEWPORT vp{};
        UINT count=1;
        c->RSGetViewports(&count,&vp);
        if(count!=1 || vp.Width!=float(width) || vp.Height!=float(height) ||
           vp.TopLeftX!=0 || vp.TopLeftY!=0) return;
        ++full;
        Ptr<ID3D11RenderTargetView> rt;
        Ptr<ID3D11DepthStencilView> z;
        c->OMGetRenderTargets(1,&rt,&z);
        if(!rt || !z) return;
        ++colorDepth;
        Ptr<ID3D11VertexShader> vs;
        Ptr<ID3D11GeometryShader> gs;
        Ptr<ID3D11HullShader> hs;
        Ptr<ID3D11DomainShader> ds;
        c->VSGetShader(&vs,nullptr,nullptr);
        c->GSGetShader(&gs,nullptr,nullptr);
        c->HSGetShader(&hs,nullptr,nullptr);
        c->DSGetShader(&ds,nullptr,nullptr);
        if (!vs || gs || hs || ds) return;
        ++simple;
        indices+=n;
#ifdef GW2VR_TEST_DRAW_BINDINGS
        const bool ok=drawBindings.observe(c,vs.Get(),rt,z,accept);
#else
        const bool ok = accept(vs.Get());
#endif
        if(ok) ++linked;
        if(!details) return;
        Ptr<ID3D11Buffer> buf;
        c->VSGetConstantBuffers(0,1,&buf);
        if(!buf) return;
        ++b0;
        if(ok) ++gated;
        D3D11_BUFFER_DESC desc{};
        buf->GetDesc(&desc);
        ++sizes[std::min(4096u,desc.ByteWidth/16u)];
        Ptr<ID3D11Buffer> extra[3];
        for(UINT j=1;j<4;++j) c->VSGetConstantBuffers(j,1,&extra[j-1]);
        if(extra[0]||extra[1]||extra[2]) ++subranges;
    }
    unsigned selected() const { return gated; }
    std::string report() const {
        std::ostringstream out;
        out << "Descriptor-only DrawIndexed, accumulated sampled color intervals"
            << " | single-threaded device " << single
            << "\nObserved " << draws << " | full viewport triangle lists " << full
            << " | color and depth bound " << colorDepth << " | VS without GS/HS/DS " << simple
            << " | indices " << indices << " | linked position r0 " << linked
            << "\nVS b0 bound " << b0 << " | plus any b1..3 " << subranges
            << " | b0 and linked r0 " << gated
            << " | 208B " << sizes[13] << " | 16464B " << sizes[1029];
        auto hist=sizes;
        out << "\nMost frequent VS b0 sizes (allocation bytes, observations)";
        for(int i=0;i<10;++i) {
            auto it=std::max_element(hist.begin(),hist.end());
            if(!*it) break;
            out << " | " << (it-hist.begin())*16;
            if(it==hist.end()-1) out << '+';
            out << " " << *it;
            *it=0;
        }
        return out.str();
    }
};
} // namespace vr
