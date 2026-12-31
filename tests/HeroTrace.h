#pragma once
// Developer target only. Describe one frame's D3D11 graph without looking at
// buffer or pixel contents. Every interface acquired in a draw is released
// before the callback returns. Numeric identity is local to one frame.
#include <array>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <d3d11.h>
#include <wrl/client.h>

namespace vr::hero {
using U=uint32_t;
template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
struct Frame {
    static constexpr U version=1, maxRuns=8192, maxDraws=32768, maxTextures=1024;
    enum Flag : U {Map=1,BadOrder=2,Overflow=4,Slow=8,Incomplete=16,MultiContext=32,
                   Aliased=64,ExtraInputs=128,Interrupted=256};
    struct Surface {
        U id,width,height,format,samples,bind,mips,layers;
        bool operator==(const Surface& b) const noexcept {
            return id==b.id && width==b.width && height==b.height && format==b.format &&
                   samples==b.samples && bind==b.bind && mips==b.mips && layers==b.layers;
        }
    };
    struct Input {U slot,id,view,sub;};
    struct Key {
        U phase,kind,rt,depth,rtView,zView,sub,zSub,vs,ps,stride,depthState,blend,alpha;
        int x,y,w,h,l,t,r,b;
        Input source[4];
    };
    struct Run {
        Key key;
        U first,last,total,maximum;
    };
    struct Header {
        U magic,schema,index,time,flags,moments,draws,surfaces,runs,elapsed;
        U color[6],z[6];
    } h{};
    static_assert(sizeof(Header)==22*4 && sizeof(Surface)==8*4 && sizeof(Run)==42*4);
    static constexpr U magic=0x31485247; // GRH1, little endian
    static constexpr U ceiling=sizeof(Header)+maxTextures*sizeof(Surface)+maxRuns*sizeof(Run);
    Surface surfaces[maxTextures]{};
    Run runs[maxRuns]{};
private:
    // No raw addresses in the output. Do not pin game resources or store
    // COM handles here. An id match is only binding evidence, never proof.
    struct Entry {uintptr_t key;U index;};
    std::array<Entry,8192> ids_{};
    U serial_{},phase_{};
    template<class T> U id(T* object) noexcept {
        if(!object)return 0;
        const auto p=reinterpret_cast<uintptr_t>(object);
        U i=U((p>>4)^(p>>14))&8191;
        for(U k=0;k<128;++k,i=(i+1)&8191) {
            auto& e=ids_[i];
            if(e.key==p)return e.index;
            if(!e.key){e={p,++serial_};return e.index;}
        }
        h.flags|=Overflow;
        return 0;
    }
    static constexpr U unknown=~0u;
    static U sub(const D3D11_RENDER_TARGET_VIEW_DESC& d) noexcept {
        if(d.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2D)return d.Texture2D.MipSlice;
        if(d.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2DMS)return 0;
        return unknown;
    }
    static U sub(const D3D11_DEPTH_STENCIL_VIEW_DESC& d) noexcept {
        if(d.ViewDimension==D3D11_DSV_DIMENSION_TEXTURE2D)return d.Texture2D.MipSlice;
        if(d.ViewDimension==D3D11_DSV_DIMENSION_TEXTURE2DMS)return 0;
        return unknown;
    }
    static U sub(const D3D11_SHADER_RESOURCE_VIEW_DESC& d) noexcept {
        if(d.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D && d.Texture2D.MipLevels==1)
            return d.Texture2D.MostDetailedMip;
        if(d.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2DMS)return 0;
        return unknown;
    }
    // Only potential render surfaces. PS bindings for unrelated UI
    // artwork, individual icons and glyph atlases are not inventory.
    U surface(ID3D11View* view,bool source=false) noexcept {
        if(!view)return 0;
        Ptr<ID3D11Resource> r;view->GetResource(&r);
        Ptr<ID3D11Texture2D> t;
        if(!r || FAILED(r.As(&t)))return 0;
        D3D11_TEXTURE2D_DESC d{};t->GetDesc(&d);
        if(source && !(d.BindFlags&(D3D11_BIND_RENDER_TARGET|D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_UNORDERED_ACCESS)))
            return 0;
        const auto key=id(r.Get());
        Surface item{key,d.Width,d.Height,U(d.Format),d.SampleDesc.Count,d.BindFlags,d.MipLevels,d.ArraySize};
        for(U i=0;i<h.surfaces;++i)if(surfaces[i].id==key){
            if(!(item==surfaces[i]))h.flags|=Aliased;
            return key;
        }
        if(h.surfaces==maxTextures){h.flags|=Overflow;return 0;}
        surfaces[h.surfaces++]=item;
        return key;
    }
    static int coord(float v) noexcept {
        return std::isfinite(v)&&std::abs(v)<=65536.f?int(std::round(v)):-65537;
    }
    void targets(ID3D11DeviceContext* c,Key& k) noexcept {
        Ptr<ID3D11RenderTargetView> rt;Ptr<ID3D11DepthStencilView> z;
        c->OMGetRenderTargets(1,&rt,&z);
        if(rt){
            D3D11_RENDER_TARGET_VIEW_DESC d{};rt->GetDesc(&d);
            k.rt=surface(rt.Get());k.rtView=U(d.Format);k.sub=sub(d);
        }
        if(z){
            D3D11_DEPTH_STENCIL_VIEW_DESC d{};z->GetDesc(&d);
            k.depth=surface(z.Get());k.zView=U(d.Format);k.zSub=sub(d);
        }
    }
public:
    void reset(U index,U relativeMs) noexcept {
        h={};h.magic=magic;h.schema=version;h.index=index;h.time=relativeMs;
        serial_=phase_=0;
        ids_.fill({});
    }
    void boundary(ID3D11DeviceContext* c,U stage,bool map) noexcept {
        if(map)h.flags|=Map;
        if(stage>5 || !c){h.flags|=BadOrder;return;}
        if(h.flags&(Map|BadOrder|Overflow|MultiContext))return;
        if(stage>=3 && stage+1<=phase_)h.flags|=BadOrder;
        if(stage<3 && phase_>=4)h.flags|=BadOrder;
        phase_=stage+1;
        h.moments|=1u<<stage;
        Key k{};targets(c,k);h.color[stage]=k.rt;h.z[stage]=k.depth;
    }
    void finish(U ms) noexcept {
        h.elapsed=ms;
        if((h.moments&56)!=56 || !h.color[5] || !h.draws)h.flags|=Incomplete;
        if(ms>250)h.flags|=Slow;
        ids_.fill({});
    }
    void draw(ID3D11DeviceContext* c,U kind,U count) noexcept {
        if(!c || !count || phase_==6 || (h.flags&~U(ExtraInputs)))return;
        if(h.draws==maxDraws){h.flags|=Overflow;return;}
        ++h.draws;
        Key k{};k.phase=phase_;k.kind=kind;
        targets(c,k);
        D3D11_VIEWPORT vp{};UINT n=1;c->RSGetViewports(&n,&vp);
        if(n==1){k.x=coord(vp.TopLeftX);k.y=coord(vp.TopLeftY);k.w=coord(vp.Width);k.h=coord(vp.Height);}
        Ptr<ID3D11RasterizerState> rs;c->RSGetState(&rs);
        if(rs){
            D3D11_RASTERIZER_DESC d{};rs->GetDesc(&d);
            if(d.ScissorEnable){
                RECT box{};UINT size=1;c->RSGetScissorRects(&size,&box);
                if(size==1){k.l=box.left;k.t=box.top;k.r=box.right;k.b=box.bottom;}
            }
        }
        Ptr<ID3D11Buffer> vb;UINT offset{};c->IAGetVertexBuffers(0,1,&vb,&k.stride,&offset);
        Ptr<ID3D11VertexShader> vs;Ptr<ID3D11PixelShader> ps;
        c->VSGetShader(&vs,nullptr,nullptr);c->PSGetShader(&ps,nullptr,nullptr);
        k.vs=id(vs.Get());k.ps=id(ps.Get());
        if(k.depth){
            Ptr<ID3D11DepthStencilState> z;UINT ref{};c->OMGetDepthStencilState(&z,&ref);
            D3D11_DEPTH_STENCIL_DESC d{};
            if(z)z->GetDesc(&d);
            k.depthState=z?U(d.DepthEnable!=FALSE)|(U(d.DepthWriteMask)<<1)|(U(d.DepthFunc)<<2):
                3u|(U(D3D11_COMPARISON_LESS)<<2);
        }
        Ptr<ID3D11BlendState> bs;c->OMGetBlendState(&bs,nullptr,nullptr);
        if(bs){
            D3D11_BLEND_DESC d{};bs->GetDesc(&d);
            const auto& b=d.RenderTarget[0];
            k.blend=U(b.BlendEnable!=FALSE)|(U(b.SrcBlend)<<1)|(U(b.DestBlend)<<6)|
                    (U(b.BlendOp)<<11)|(U(b.RenderTargetWriteMask)<<16);
            k.alpha=U(b.SrcBlendAlpha)|(U(b.DestBlendAlpha)<<5)|(U(b.BlendOpAlpha)<<10);
        }else k.blend=15u<<16;
        if(ps && (phase_>=4 || count<=6 || !k.depth)){
            ID3D11ShaderResourceView* inputs[16]{};
            c->PSGetShaderResources(0,16,inputs);
            U at=0;
            for(U i=0;i<16;++i)if(inputs[i]){
                Ptr<ID3D11ShaderResourceView> view;view.Attach(inputs[i]);
                if(const auto key=surface(view.Get(),true)){
                    if(at==4){h.flags|=ExtraInputs;k.alpha|=0x80000000u;continue;}
                    D3D11_SHADER_RESOURCE_VIEW_DESC d{};view->GetDesc(&d);
                    k.source[at++]={i,key,U(d.Format),sub(d)};
                }
            }
        }
        if(h.runs){
            auto& last=runs[h.runs-1];
            if(!std::memcmp(&last.key,&k,sizeof(k))){
                last.last=h.draws;last.total+=count;last.maximum=(std::max)(last.maximum,count);
                return;
            }
        }
        if(h.runs==maxRuns){h.flags|=Overflow;return;}
        runs[h.runs++]={k,h.draws,h.draws,count,count};
    }
};
} // namespace vr::hero
