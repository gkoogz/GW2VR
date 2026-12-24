#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

namespace vr {
// Smooths the staircases on the edges of a finished eye picture, as the
// game's own "SMAA low" does on the monitor. Three passes: find the steps
// in brightness, follow each edge line to both of its ends, then mix every
// pixel beside a line with its neighbour across it by the share of the
// pixel the true line cuts off. Only pixels beside an edge are written, so
// flat areas and textures stay exactly as they were drawn. Run it after the
// display curve and before the interface, whose letters must stay sharp.
class EdgeSmooth {
public:
    // Brightness step (of the encoded picture, 0 to 1) that counts as an
    // edge, and how far a line is followed to each side, in pixels.
    static constexpr float threshold=.15f;
    static constexpr unsigned reach=8;
    struct Count {unsigned long long pictures{},failed{};};
    const Count& count() const noexcept {return count_;}
    // Smooths the picture in place. False leaves it untouched.
    bool apply(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* picture) noexcept {
        if(!ctx || !picture) return false;
        Ptr<ID3D11Resource> resource;
        Ptr<ID3D11Texture2D> target;
        picture->GetResource(&resource);
        D3D11_RENDER_TARGET_VIEW_DESC view{};
        picture->GetDesc(&view);
        D3D11_TEXTURE2D_DESC desc{};
        if(!resource || FAILED(resource.As(&target))) return fail();
        target->GetDesc(&desc);
        UINT slice=0,mip=0;
        if(view.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2D) mip=view.Texture2D.MipSlice;
        else if(view.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2DARRAY) {
            mip=view.Texture2DArray.MipSlice;slice=view.Texture2DArray.FirstArraySlice;
        } else return fail();
        if(desc.SampleDesc.Count!=1 || mip || !colour(view.Format)) return fail();
        Ptr<ID3D11Device> device;
        ctx->GetDevice(&device);
        if(!prepare(device.Get(),desc.Width,desc.Height,view.Format)) return fail();
        const UINT w=desc.Width,h=desc.Height;
        ID3D11RenderTargetView* none[2]{};
        ID3D11ShaderResourceView* empty[3]{};
        ctx->OMSetRenderTargets(2,none,nullptr);
        ctx->PSSetShaderResources(0,3,empty);
        ctx->CopySubresourceRegion(copy_.Get(),0,0,0,0,target.Get(),D3D11CalcSubresource(0,slice,desc.MipLevels),nullptr);
        const D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
        const float zero[4]{};
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs_.Get(),nullptr,0);
        ctx->HSSetShader(nullptr,nullptr,0);
        ctx->DSSetShader(nullptr,nullptr,0);
        ctx->GSSetShader(nullptr,nullptr,0);
        ctx->RSSetState(raster_.Get());
        ctx->RSSetViewports(1,&vp);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        ctx->OMSetDepthStencilState(noDepth_.Get(),0);
        auto pass=[&](ID3D11PixelShader* ps,ID3D11RenderTargetView* to,ID3D11ShaderResourceView* a,
                      ID3D11ShaderResourceView* b,ID3D11ShaderResourceView* c) {
            ID3D11ShaderResourceView* in[3]{a,b,c};
            ctx->OMSetRenderTargets(1,&to,nullptr);
            ctx->PSSetShaderResources(0,3,in);
            ctx->PSSetShader(ps,nullptr,0);
            ctx->Draw(3,0);
            ctx->OMSetRenderTargets(1,none,nullptr);
            ctx->PSSetShaderResources(0,3,empty);
        };
        ctx->ClearRenderTargetView(edgeTarget_.Get(),zero);
        ctx->ClearRenderTargetView(shareTarget_.Get(),zero);
        pass(find_.Get(),edgeTarget_.Get(),copyView_.Get(),nullptr,nullptr);
        pass(follow_.Get(),shareTarget_.Get(),nullptr,edgeView_.Get(),nullptr);
        pass(mix_.Get(),picture,copyView_.Get(),nullptr,shareView_.Get());
        ++count_.pictures;
        return true;
    }
private:
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    static bool colour(DXGI_FORMAT f) noexcept {
        return f==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
               f==DXGI_FORMAT_R16G16B16A16_FLOAT;
    }
    bool fail() noexcept {++count_.failed;return false;}
    void releaseSize() noexcept {
        copy_.Reset();copyView_.Reset();edgeTarget_.Reset();edgeView_.Reset();shareTarget_.Reset();shareView_.Reset();
        w_=h_=0;
    }
    void release() noexcept {
        releaseSize();
        device_.Reset();vs_.Reset();find_.Reset();follow_.Reset();mix_.Reset();raster_.Reset();noDepth_.Reset();
    }
    static Ptr<ID3DBlob> compile(const char* entry,const char* profile) noexcept {
        // The steps of an edge are found in the encoded picture, because
        // that is what the eye sees. The mixing is done in linear light:
        // an sRGB view reads and writes linear values.
        static const char code[]=R"hlsl(
Texture2D<float4> picture:register(t0);
Texture2D<float2> edges:register(t1);
Texture2D<float4> shares:register(t2);
static const float threshold=THRESHOLD;
static const int reach=REACH;
float4 corner(uint i:SV_VertexID):SV_Position {
    float2 u=float2((i<<1)&2,i&2);
    return float4(u.x*2-1,1-u.y*2,0,1);
}
float seen(int2 p) {
    return dot(sqrt(saturate(picture.Load(int3(p,0)).rgb)),float3(.2126,.7152,.0722));
}
// x: a step to the pixel on the left. y: a step to the pixel above.
// A step counts only if it is at least half of the strongest step around
// it, so the grain of a texture beside a real edge is left alone.
float2 find(float4 at:SV_Position):SV_Target {
    int2 p=int2(at.xy);
    float here=seen(p),left=seen(p-int2(1,0)),above=seen(p-int2(0,1));
    float2 step_=abs(here-float2(left,above));
    float2 edge=step(threshold,step_);
    // Nothing lies beyond the picture to mix with.
    if(p.x==0) edge.x=0;
    if(p.y==0) edge.y=0;
    if(edge.x+edge.y==0) discard;
    float right=abs(here-seen(p+int2(1,0))),below=abs(here-seen(p+int2(0,1)));
    float further=abs(left-seen(p-int2(2,0))),higher=abs(above-seen(p-int2(0,2)));
    float most=max(max(max(step_.x,step_.y),max(right,below)),max(further,higher));
    edge*=step(most,2*step_);
    if(edge.x+edge.y==0) discard;
    return edge;
}
bool2 edge(int2 p) {return edges.Load(int3(p,0))>.5;}
// The end of a run at pixel q: +1 if the line steps to the far row there,
// -1 if it steps to this row, 0 if it does neither. A step is one pixel
// high. An edge that goes on across the run is a real corner, of a window
// or a crate, and stays as sharp as it was drawn.
float turn(int2 q,int2 across,bool level,bool here,bool there) {
    bool2 a=edge(q+across),b=edge(q-2*across);
    if(here && (level?a.x:a.y)) here=false;
    if(there && (level?b.x:b.y)) there=false;
    return float(there)-float(here);
}
// One straight run of an edge line, seen from the pixel p below it (or
// right of it). Walk along the line to both ends. Where a run ends in a
// step to the next row, the true line crosses the pixel row there and
// meets the middle of the run. Returns the share of this pixel on the far
// side of the true line: positive, the pixel across the line takes some
// of this one; negative, this one takes some of that.
float cut(int2 p,int2 along,int2 across,bool level) {
    int before=0,after=0;
    float first=0,last=0;
    [loop] for(int i=0;i<=reach;++i) {
        bool2 a=edge(p-along*i),b=edge(p-along*i-across);
        bool here=level?a.x:a.y,there=level?b.x:b.y;
        before=i;
        if(here || there) {first=turn(p-along*i,across,level,here,there);break;}
        bool2 next=edge(p-along*(i+1));
        if(!(level?next.y:next.x)) break;
    }
    [loop] for(int j=1;j<=reach+1;++j) {
        bool2 a=edge(p+along*j),b=edge(p+along*j-across);
        bool here=level?a.x:a.y,there=level?b.x:b.y;
        after=j-1;
        if(here || there) {last=turn(p+along*j,across,level,here,there);break;}
        if(!(level?a.y:a.x)) break;
    }
    float half_=.5*(before+after+1),place=before+.5;
    return place<half_ ? first*.5*(1-place/half_) : last*.5*(place/half_-1);
}
// xy: for the line above this pixel, the share this pixel takes from the
// one above, and the share that one takes from this. zw: the same for the
// line on the left.
float4 follow(float4 at:SV_Position):SV_Target {
    int2 p=int2(at.xy);
    bool2 e=edge(p);
    if(!any(e)) discard;
    float4 share=0;
    [branch] if(e.y) {
        float c=cut(p,int2(1,0),int2(0,1),true);
        share.xy=float2(max(-c,0),max(c,0));
    }
    [branch] if(e.x) {
        float c=cut(p,int2(0,1),int2(1,0),false);
        share.zw=float2(max(-c,0),max(c,0));
    }
    if(dot(share,1)==0) discard;
    return share;
}
float4 mix(float4 at:SV_Position):SV_Target {
    int3 p=int3(at.xy,0);
    float4 own=shares.Load(p);
    float4 take=float4(own.x,shares.Load(p+int3(0,1,0)).y,own.z,shares.Load(p+int3(1,0,0)).w);
    if(dot(take,1)<.002) discard;
    // One line through a pixel. Take the stronger direction.
    bool upright=max(take.x,take.y)>=max(take.z,take.w);
    float4 c=picture.Load(p);
    float3 a=picture.Load(p+(upright?int3(0,-1,0):int3(-1,0,0))).rgb;
    float3 b=picture.Load(p+(upright?int3(0,1,0):int3(1,0,0))).rgb;
    float2 k=upright?take.xy:take.zw;
    return float4(c.rgb*(1-k.x-k.y)+a*k.x+b*k.y,c.a);
}
)hlsl";
        static const char limit[]={char('0'+reach),0};
        const D3D_SHADER_MACRO macros[]={{"THRESHOLD","0.15"},{"REACH",limit},{nullptr,nullptr}};
        static_assert(threshold==.15f && reach<10,"Keep the shader's numbers equal to the constants above");
        Ptr<ID3DBlob> blob,errors;
        if(FAILED(D3DCompile(code,sizeof(code)-1,"EdgeSmooth",macros,nullptr,entry,profile,
                             D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&blob,&errors))) return {};
        return blob;
    }
    bool prepare(ID3D11Device* device,UINT w,UINT h,DXGI_FORMAT format) noexcept {
        if(!device || !w || !h) return false;
        if(device_.Get()!=device) {
            release();
            if(broken_==device) return false;
            const auto v=compile("corner","vs_5_0"),a=compile("find","ps_5_0"),b=compile("follow","ps_5_0"),
                       c=compile("mix","ps_5_0");
            D3D11_RASTERIZER_DESC raster{};
            raster.FillMode=D3D11_FILL_SOLID;
            raster.CullMode=D3D11_CULL_NONE;
            raster.DepthClipEnable=TRUE;
            D3D11_DEPTH_STENCIL_DESC depth{};
            depth.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
            depth.DepthFunc=D3D11_COMPARISON_ALWAYS;
            if(!v || !a || !b || !c ||
               FAILED(device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs_)) ||
               FAILED(device->CreatePixelShader(a->GetBufferPointer(),a->GetBufferSize(),nullptr,&find_)) ||
               FAILED(device->CreatePixelShader(b->GetBufferPointer(),b->GetBufferSize(),nullptr,&follow_)) ||
               FAILED(device->CreatePixelShader(c->GetBufferPointer(),c->GetBufferSize(),nullptr,&mix_)) ||
               FAILED(device->CreateRasterizerState(&raster,&raster_)) ||
               FAILED(device->CreateDepthStencilState(&depth,&noDepth_))) {
                release();
                broken_=device;
                return false;
            }
            device_=device;
        }
        if(w==w_ && h==h_ && format==format_) return true;
        releaseSize();
        auto make=[&](DXGI_FORMAT f,UINT bind,Ptr<ID3D11Texture2D>& texture,Ptr<ID3D11ShaderResourceView>& read,
                      Ptr<ID3D11RenderTargetView>* write) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=1;d.Format=f;d.SampleDesc.Count=1;d.BindFlags=bind;
            return SUCCEEDED(device->CreateTexture2D(&d,nullptr,&texture)) &&
                   SUCCEEDED(device->CreateShaderResourceView(texture.Get(),nullptr,&read)) &&
                   (!write || SUCCEEDED(device->CreateRenderTargetView(texture.Get(),nullptr,&*write)));
        };
        Ptr<ID3D11Texture2D> edges,shares;
        const UINT both=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        if(!make(format,D3D11_BIND_SHADER_RESOURCE,copy_,copyView_,nullptr) ||
           !make(DXGI_FORMAT_R8G8_UNORM,both,edges,edgeView_,&edgeTarget_) ||
           !make(DXGI_FORMAT_R8G8B8A8_UNORM,both,shares,shareView_,&shareTarget_)) {
            releaseSize();
            return false;
        }
        w_=w;h_=h;format_=format;
        return true;
    }
    Ptr<ID3D11Device> device_;
    ID3D11Device* broken_{};
    Ptr<ID3D11VertexShader> vs_;
    Ptr<ID3D11PixelShader> find_,follow_,mix_;
    Ptr<ID3D11RasterizerState> raster_;
    Ptr<ID3D11DepthStencilState> noDepth_;
    Ptr<ID3D11Texture2D> copy_;
    Ptr<ID3D11ShaderResourceView> copyView_,edgeView_,shareView_;
    Ptr<ID3D11RenderTargetView> edgeTarget_,shareTarget_;
    UINT w_{},h_{};
    DXGI_FORMAT format_{DXGI_FORMAT_UNKNOWN};
    Count count_;
};
} // namespace vr
