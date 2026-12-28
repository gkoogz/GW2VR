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
    bool apply(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* picture,
               ID3D11ShaderResourceView* eyeDepth=nullptr) noexcept {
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
        // Only same-resolution, same-device geometry can guide coverage.
        // A colour-only caller retains the ordinary line filter.
        if(eyeDepth && (!findThin_ || !mixThin_ || !matches(eyeDepth,w,h))) eyeDepth=nullptr;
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
        // The same plain state the passes before and after this one use.
        ctx->RSSetState(nullptr);
        ctx->RSSetViewports(1,&vp);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        ctx->OMSetDepthStencilState(nullptr,0);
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
        pass(eyeDepth?findThin_.Get():find_.Get(),edgeTarget_.Get(),copyView_.Get(),eyeDepth,nullptr);
        pass(follow_.Get(),shareTarget_.Get(),nullptr,edgeView_.Get(),nullptr);
        pass(eyeDepth?mixThin_.Get():mix_.Get(),picture,copyView_.Get(),eyeDepth?edgeView_.Get():nullptr,shareView_.Get());
        ++count_.pictures;
        return true;
    }
private:
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    bool matches(ID3D11ShaderResourceView* view,UINT w,UINT h) const noexcept {
        D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
        view->GetDesc(&desc);
        if(desc.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || desc.Texture2D.MostDetailedMip ||
           desc.Format!=DXGI_FORMAT_R32_FLOAT) return false;
        Ptr<ID3D11Device> owner;
        view->GetDevice(&owner);
        if(owner.Get()!=device_.Get()) return false;
        Ptr<ID3D11Resource> resource;
        Ptr<ID3D11Texture2D> texture;
        view->GetResource(&resource);
        if(!resource || FAILED(resource.As(&texture))) return false;
        D3D11_TEXTURE2D_DESC d{};
        texture->GetDesc(&d);
        return d.Width==w && d.Height==h;
    }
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
        device_.Reset();vs_.Reset();find_.Reset();follow_.Reset();mix_.Reset();
        findThin_.Reset();mixThin_.Reset();
    }
    static Ptr<ID3DBlob> compile(const char* entry,const char* profile) noexcept {
        // The steps of an edge are found in the encoded picture, because
        // that is what the eye sees. The mixing is done in linear light:
        // an sRGB view reads and writes linear values.
        static const char code[]=R"hlsl(
Texture2D<float4> picture:register(t0);
// Only the first pass reads eye depth. Later passes reuse this slot
// for the edge map. No shader reads both views at once.
Texture2D<float> eyeZ:register(t1);
Texture2D<float4> edges:register(t1);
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
// Keep the contrast threshold and the half-maximum test as smooth
// confidence ramps. An edge just crossing either threshold can otherwise
// change the weights an entire search radius away.
float2 stepsAt(float4 at) {
    int2 p=int2(at.xy);
    float here=seen(p),left=seen(p-int2(1,0)),above=seen(p-int2(0,1));
    float2 step_=abs(here-float2(left,above));
    float2 edge=smoothstep(threshold*.60,threshold*1.40,step_);
    // Nothing lies beyond the picture to mix with.
    if(p.x==0) edge.x=0;
    if(p.y==0) edge.y=0;
    if(edge.x+edge.y==0) return 0;
    float right=abs(here-seen(p+int2(1,0))),below=abs(here-seen(p+int2(0,1)));
    float further=abs(left-seen(p-int2(2,0))),higher=abs(above-seen(p-int2(0,2)));
    float most=max(max(max(step_.x,step_.y),max(right,below)),max(further,higher));
    edge*=smoothstep(.33*most,.67*most,step_);
    return edge;
}
float4 find(float4 at:SV_Position):SV_Target {
    float2 edge=stepsAt(at);
    if(edge.x+edge.y==0) discard;
    return float4(edge,0,0);
}
// A cutout thinner than one pixel is not a staircase. It steps in depth
// then immediately steps back. A bilinear texture filter cannot smooth a
// binary discard. Measure that event on the actual eye geometry, never on
// the desktop.
float4 findThin(float4 at:SV_Position):SV_Target {
    int3 p=int3(at.xy,0);
    float d=eyeZ.Load(p);
    float2 a=float2(eyeZ.Load(p-int3(1,0,0)),eyeZ.Load(p-int3(0,1,0)));
    float2 b=float2(eyeZ.Load(p+int3(1,0,0)),eyeZ.Load(p+int3(0,1,0)));
    float2 da=d-a,db=d-b;
    float2 small=min(abs(da),abs(db)),large=max(abs(da),abs(db));
    // Leave slopes, single depth edges, sky and distant silhouettes alone.
    float2 thin=(da*db>0 && d>0 && a>0 && b>0) ?
        smoothstep(.003*d,.014*d,small)*(1-smoothstep(.25*d,.6*d,large)) : 0;
    float2 stair=stepsAt(at);
    if(dot(stair+thin,1)==0) discard;
    return float4(stair,thin);
}
float2 edge(int2 p) {return edges.Load(int3(p,0)).xy;}
// Integrate the probability that a neighbouring edge is still part of
// this run. One weak pixel should not flip eight other pixels at once.
// A clear step recovers the exact length and direction of the hard run.
float2 extent(int2 p,int2 along,int2 across,bool level,bool right) {
    float progress=0,turn=0,survival=1;
    int2 advance=right?along:-along;
    int2 q=right?p+along:p;
    [loop] for(int i=0;i<=reach;++i,q+=advance) {
        float2 a=edge(q),b=edge(q-across);
        float here=level?a.x:a.y,there=level?b.x:b.y;
        [branch] if(here+there>0) {
            float2 u=edge(q+across),v=edge(q-2*across);
            turn+=survival*(there*(1-(level?v.x:v.y))-here*(1-(level?u.x:u.y)));
            survival*=(1-here)*(1-there);
        }
        if(i==reach || survival<.002) break;
        float2 h=right?a:edge(q-along);
        survival*=level?h.y:h.x;
        if(survival<.002) break;
        progress+=survival;
    }
    return float2(progress,turn);
}
float cut(int2 p,int2 along,int2 across,bool level) {
    float2 left=extent(p,along,across,level,false);
    float2 right=extent(p,along,across,level,true);
    return .5*dot(float2(left.y,right.y),max(0,float2(right.x-left.x,left.x-right.x)))/(1+left.x+right.x);
}
float4 follow(float4 at:SV_Position):SV_Target {
    int2 p=int2(at.xy);
    float2 e=edge(p);
    if(!any(e)) discard;
    float4 share=0;
    [branch] if(e.y) {
        float c=e.y*cut(p,int2(1,0),int2(0,1),true);
        share.xy=float2(max(-c,0),max(c,0));
    }
    [branch] if(e.x) {
        float c=e.x*cut(p,int2(0,1),int2(1,0),false);
        share.zw=float2(max(-c,0),max(c,0));
    }
    if(dot(share,1)==0) discard;
    return share;
}
float4 lineWeights(int3 p) {
    float4 own=shares.Load(p);
    return float4(own.x,shares.Load(p+int3(0,1,0)).y,own.z,shares.Load(p+int3(1,0,0)).w);
}
float4 lineColour(int3 p,float4 take) {
    if(dot(take,1)<.002) discard;
    // Split the vote at a crossing. A tie must not switch between
    // a dark row and a bright column.
    float2 strength=max(take.xz,take.yw);
    strength/=max(1.e-6,strength.x+strength.y);
    take*=strength.xxyy;
    float4 c=picture.Load(p);
    float3 a=picture.Load(p-int3(0,1,0)).rgb,b=picture.Load(p+int3(0,1,0)).rgb;
    float3 l=picture.Load(p-int3(1,0,0)).rgb,r=picture.Load(p+int3(1,0,0)).rgb;
    // A soft corner already partway between its two neighbours can
    // reverse which side claims the line as it moves. When the colour
    // fits that segment, assign both sides continuously from its position.
    // If it is a third colour keep the measured directional weights.
    float3 gap=b-a,wide=r-l;
    float2 aim=saturate(float2(dot(c.rgb-a,gap),dot(c.rgb-l,wide))/max(1.e-6,float2(dot(gap,gap),dot(wide,wide))));
    float3 vertical=lerp(a,b,aim.x)-c.rgb;
    float3 horizontal=lerp(l,r,aim.y)-c.rgb;
    float2 error=float2(dot(vertical,vertical),dot(horizontal,horizontal));
    float2 safe=saturate(1-error/(.00005+.12*float2(dot(gap,gap),dot(wide,wide))));
    float3 base=a*take.x+b*take.y+l*take.z+r*take.w;
    float2 vote=take.xz+take.yw;
    float2 rel=safe*(take.xz-vote*aim);
    return float4(c.rgb*(1-dot(take,1))+base+gap*rel.x+wide*rel.y,c.a);
}
float4 mix(float4 at:SV_Position):SV_Target {
    int3 p=int3(at.xy,0);
    return lineColour(p,lineWeights(p));
}
float2 thinAt(int3 p) {
    return edges.Load(p).zw;
}
// One of the four 2x2 footprints containing the sample. b and c
// face a across x and y, d lies diagonally opposite. A lone thin
// line keeps the 1/8 transfer on either side. When lines alternate
// at every pixel the pixel phase cannot be resolved. Share one
// mean across the row, column or cell they actually cover. All four
// corners agree on the coefficients, so light never appears or
// disappears when the pattern slides across a cell boundary.
float3 cellShare(float2 a,float2 b,float2 c,float2 d) {
    float2 here=max(a,float2(b.x,c.y)),there=max(d,float2(c.x,b.y));
    float2 repeat=min(min(a,b),min(c,d));
    float2 span=min(here,there);
    float both=min(span.x,span.y);
    float2 side=here+repeat*(1-span.yx);
    return float3(lerp(side,1,both),both)*.0625;
}
float4 mixThin(float4 at:SV_Position):SV_Target {
    int3 p=int3(at.xy,0),x=int3(1,0,0),y=int3(0,1,0);
    float2 c=thinAt(p);
    float2 l=thinAt(p-x),r=thinAt(p+x),u=thinAt(p-y),v=thinAt(p+y);
    float4 own=max(float4(l.x,r.x,u.y,v.y),c.xxyy);
    [branch] if(dot(own,1)<.002) return lineColour(p,lineWeights(p));
    float3 lu=cellShare(c,l,u,thinAt(p-x-y)),ru=cellShare(c,r,u,thinAt(p+x-y));
    float3 lv=cellShare(c,l,v,thinAt(p-x+y)),rv=cellShare(c,r,v,thinAt(p+x+y));
    float4 transfer=float4(lu.x+lv.x,ru.x+rv.x,lu.y+ru.y,lv.y+rv.y);
    float4 corner=float4(lu.z,ru.z,lv.z,rv.z);
    float4 here=picture.Load(p);
    float3 sum=picture.Load(p-x).rgb*transfer.x+picture.Load(p+x).rgb*transfer.y+
               picture.Load(p-y).rgb*transfer.z+picture.Load(p+y).rgb*transfer.w;
    if(dot(corner,1)>0)
        sum+=picture.Load(p-x-y).rgb*corner.x+picture.Load(p+x-y).rgb*corner.y+
             picture.Load(p-x+y).rgb*corner.z+picture.Load(p+x+y).rgb*corner.w;
    // Thinness is gradual too. The first nonzero depth vote must not
    // erase a fully covered staircase on this pixel or its neighbour.
    float4 result=float4(here.rgb*(1-dot(transfer+corner,1))+sum,here.a);
    float cover=max(max(own.x,own.y),max(own.z,own.w));
    [branch] if(cover<1) {
        float4 take=lineWeights(p);
        [branch] if(dot(take,1)>.002)
            result.rgb+=(1-cover)*(lineColour(p,take).rgb-here.rgb);
    }
    return result;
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
            if(!v || !a || !b || !c ||
               FAILED(device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs_)) ||
               FAILED(device->CreatePixelShader(a->GetBufferPointer(),a->GetBufferSize(),nullptr,&find_)) ||
               FAILED(device->CreatePixelShader(b->GetBufferPointer(),b->GetBufferSize(),nullptr,&follow_)) ||
               FAILED(device->CreatePixelShader(c->GetBufferPointer(),c->GetBufferSize(),nullptr,&mix_))) {
                release();
                broken_=device;
                return false;
            }
            auto fine=compile("findThin","ps_5_0"),resolve=compile("mixThin","ps_5_0");
            if(fine && resolve) {
                device->CreatePixelShader(fine->GetBufferPointer(),fine->GetBufferSize(),nullptr,&findThin_);
                device->CreatePixelShader(resolve->GetBufferPointer(),resolve->GetBufferSize(),nullptr,&mixThin_);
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
           !make(DXGI_FORMAT_R8G8B8A8_UNORM,both,edges,edgeView_,&edgeTarget_) ||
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
    Ptr<ID3D11PixelShader> find_,follow_,mix_,findThin_,mixThin_;
    Ptr<ID3D11Texture2D> copy_;
    Ptr<ID3D11ShaderResourceView> copyView_,edgeView_,shareView_;
    Ptr<ID3D11RenderTargetView> edgeTarget_,shareTarget_;
    UINT w_{},h_{};
    DXGI_FORMAT format_{DXGI_FORMAT_UNKNOWN};
    Count count_;
};
} // namespace vr
