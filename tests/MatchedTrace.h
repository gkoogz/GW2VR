#pragma once
#include "View.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <cstdio>
#include <string>

namespace vr::audit {
// An optional native-pixel trace uses the same number of samples as the
// whole-view grid. Its four quadrants are independent windows, with their
// centres specified in ten-thousandths of the eye dimensions. Only bounded
// integers enter the diagnostic shaders.
struct TraceWindows {
    std::array<char,160> centres{};
    bool active() const noexcept {return centres[0]!=0;}
    bool set(const unsigned (&xy)[8]) noexcept {
        for(auto v:xy) if(v>10000) return false;
        const auto n=std::snprintf(centres.data(),centres.size(),
            "float2(%u,%u),float2(%u,%u),float2(%u,%u),float2(%u,%u)",
            xy[0],xy[1],xy[2],xy[3],xy[4],xy[5],xy[6],xy[7]);
        return n>0 && size_t(n)<centres.size();
    }
    bool load(const std::string& path,bool right=false) {
        centres.fill(0);
        const auto file=path+(right?"trace-windows-right.txt":"trace-windows.txt");
        if(GetFileAttributesA(file.c_str())==INVALID_FILE_ATTRIBUTES)
            return GetLastError()==ERROR_FILE_NOT_FOUND;
        unsigned v[8]{};
        FILE* src=nullptr;
        if(fopen_s(&src,file.c_str(),"r") || !src) return false;
        const auto count=fscanf_s(src,"%u%u%u%u%u%u%u%u",&v[0],&v[1],&v[2],&v[3],&v[4],&v[5],&v[6],&v[7]);
        std::fclose(src);
        return count==8 && set(v);
    }
    D3D_SHADER_MACRO define() const noexcept {
        return {active()?"TRACE_CENTRES":"ORDINARY_TRACE",active()?centres.data():"1"};
    }
};
// Optional evidence on the simulator's private device. A pair of green
// samples at equal screen coordinates would often be metres apart in
// Fixed Mode. Project the actual hits of the unmodified eye into the
// source game image. Keep occlusions visible to the analysis, never
// silently equate them to flicker. No data returns to the renderer.
class MatchedTrace {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11ComputeShader> shader_;
    Ptr<ID3D11Buffer> camera_;
    Ptr<ID3D11UnorderedAccessView> samples_[2];
    struct Params {
        float q[4],offset[4],fov[4],lens[2],decode,side;
    };
    bool create(ID3D11Device* dev,UINT side,const TraceWindows& windows) noexcept {
        constexpr char source[]=
#include "TraceWindows.hlsli"
R"(
cbuffer View:register(b0) {
    float4 q;
    float3 origin;float zFar;
    float4 fov;
    float2 lens;float decode,side;
};
Texture2D<float4> world:register(t0);
Texture2D<float> desktopDepth:register(t1);
Texture2D<float> eyeDepth:register(t2);
RWTexture2D<uint> observed:register(u0);
RWTexture2D<uint> surfaces:register(u1);
float encode(float x) {
    if(decode<=0) return x;
    return x<=.0031308?12.92*x:1.055*pow(saturate(x),1./2.4)-.055;
}
// Axial distance, nearest source texel, relative depth mismatch.
bool lookup(int2 p,float2 target,float2 image,out float metres,out float2 texel,out float gap,out float axial) {
    texel=-1;gap=1;metres=0;axial=0;
    float d=eyeDepth[p];
    if(!(d>0 && d<=1)) return false;
    metres=.08/d;
    float2 st=(float2(p)+.5)/target;
    float3 local=float3(lerp(fov.x,fov.y,st.x),lerp(fov.w,fov.z,st.y),-1);
    float3 ray=local+2*cross(q.xyz,cross(q.xyz,local)+q.w*local);
    float3 hit=origin+ray*metres;
    if(!(-hit.z>.01 && -hit.z<zFar)) return false;
    axial=-hit.z;
    texel=(.5+float2(.5,-.5)*hit.xy/(-hit.z*lens))*image;
    if(any(texel<1) || any(texel>=image-1)) return false;
    float z=desktopDepth[int2(texel)];
    if(!(z>0 && z<.998)) return false;
    gap=abs(z*zFar+hit.z)/max(-hit.z,1.5);
    return true;
}
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID) {
    uint w,h,sw,sh;
    world.GetDimensions(sw,sh);
    eyeDepth.GetDimensions(w,h);
    float2 target=float2(w,h),image=float2(sw,sh);
    float2 stepSize=target/side;
    int2 p=int2((id.xy+.5)*stepSize);
#ifdef TRACE_CENTRES
    p=windowPixel(id.xy,int(side),int2(target));
#endif
    float depth,gap,range;
    float2 texel;
    bool valid=lookup(p,target,image,depth,texel,gap,range);
    uint centre=0;
    [branch] if(valid) {
        float g=encode(world[int2(texel)].g);
        int2 base=int2(floor(texel-.5));
        float4 samples=float4(world[base].g,world[base+int2(1,0)].g,
                              world[base+int2(0,1)].g,world[base+1].g);
        float lo=encode(min(min(samples.x,samples.y),min(samples.z,samples.w)));
        float hi=encode(max(max(samples.x,samples.y),max(samples.z,samples.w)));
        uint3 pack=uint3(round(saturate(float3(g,lo,hi))*255));
        centre=pack.x|(pack.y<<8)|(pack.z<<16);
    }
    uint count=0;
    float total=0;
#ifdef TRACE_CENTRES
    // Nearest lookup can itself sparkle under motion. For native-size
    // windows use the spare (formerly duplicate) channel for a second
    // control at the exact subpixel position, interpolated in display
    // space. Tag four-way support independently. If even one sample
    // belongs to a different surface, only the nearest control survives.
    uint mean=0;
    if(valid && gap<=.01) {
        count=1;
        mean=centre&255;
        int2 tl=int2(floor(texel-.5));
        float4 depths=float4(desktopDepth[tl],desktopDepth[tl+int2(1,0)],
                             desktopDepth[tl+int2(0,1)],desktopDepth[tl+1]);
        if(all(depths>0 && depths<.998 && abs(depths*zFar-range)<=max(.015,.01*range))) {
            float2 uv=frac(texel-.5);
            float top=lerp(encode(world[tl].g),encode(world[tl+int2(1,0)].g),uv.x);
            float bottom=lerp(encode(world[tl+int2(0,1)].g),encode(world[tl+1].g),uv.x);
            count=4;
            mean=uint(round(saturate(lerp(top,bottom,uv.y))*255));
        }
    }
#else
    // Exactly the 16 eye locations used by PassTrace, projected separately.
    // A partial footprint is counted and never accepted as a full one.
    [loop] for(int j=0;j<16;++j) {
        int2 at=int2((id.xy+(float2(j%4,j/4)+.5)*.25)*stepSize);
        float v,off,axial;float2 xy;
        if(lookup(at,target,image,v,xy,off,axial) && off<=.01) {
            total+=world[int2(xy)].g;
            ++count;
        }
    }
    uint mean=uint(round(saturate(encode(total/max(1u,count)))*255));
#endif
    observed[id.xy]=centre|(mean<<24);
    float d=eyeDepth[p];
    float4 around=float4(eyeDepth[p+int2(1,0)],eyeDepth[p-int2(1,0)],
                         eyeDepth[p+int2(0,1)],eyeDepth[p-int2(0,1)]);
    // A two-sided excursion in either direction is a very thin feature.
    bool4 front=around<d*.985,back=around>d*1.015;
    uint signs=(any(front)?32u:0u)|(any(back)?64u:0u)|
        ((any(front.xz && front.yw) || any(back.xz && back.yw))?128u:0u);
    uint error=valid?uint(min(254,ceil(gap*2000))):255u;
    surfaces[id.xy]=f32tof16(min(depth,65504.))|(error<<16)|((count|signs)<<24);
}
)";
        Ptr<ID3DBlob> code;
        D3D_SHADER_MACRO defs[]{windows.define(),{nullptr,nullptr}};
        if(FAILED(D3DCompile(source,sizeof(source)-1,nullptr,defs,nullptr,
                             "main","cs_5_0",0,0,&code,nullptr))) return false;
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=sizeof(Params);b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if(FAILED(dev->CreateBuffer(&b,nullptr,&camera_))) return false;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=side;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R32_UINT;d.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        for(auto& out:samples_) {
            Ptr<ID3D11Texture2D> tex;
            if(FAILED(dev->CreateTexture2D(&d,nullptr,&tex)) ||
               FAILED(dev->CreateUnorderedAccessView(tex.Get(),nullptr,&out))) return false;
        }
        return SUCCEEDED(dev->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&shader_));
    }
public:
    ID3D11UnorderedAccessView* light() const {return samples_[0].Get();}
    ID3D11UnorderedAccessView* hits() const {return samples_[1].Get();}
    bool run(ID3D11DeviceContext* ctx,UINT side,ID3D11ShaderResourceView* world,
             ID3D11ShaderResourceView* original,ID3D11ShaderResourceView* depth,
             const Eye& eye,Lens lens,float farZ,const TraceWindows& windows={}) noexcept {
        if(!world || !original || !depth || !lens.valid() || !(farZ>0) || !side || side%8) return false;
        Ptr<ID3D11Device> dev;ctx->GetDevice(&dev);
        if(!shader_ && !create(dev.Get(),side,windows)) return false;
        D3D11_SHADER_RESOURCE_VIEW_DESC d{};world->GetDesc(&d);
        bool linear=d.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || d.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        auto q=eye.orientation;auto o=eye.position;
        Params cb{{q[0],q[1],q[2],q[3]},{o[0],o[1],o[2],farZ},
                  {eye.left,eye.right,eye.down,eye.up},{lens.tanX,lens.tanY},float(linear),float(side)};
        ctx->UpdateSubresource(camera_.Get(),0,nullptr,&cb,0,0);
        // The native DSV is still bound on some paths. Preserve all outputs
        // and every input slot this dispatch touches, including constants.
        Ptr<ID3D11DepthStencilView> z;
        Ptr<ID3D11Buffer> c;
        Ptr<ID3D11ComputeShader> cs;
        ID3D11RenderTargetView* rt[8]{};
        ID3D11ShaderResourceView* old[3]{},*in[]={world,original,depth};
        ID3D11UnorderedAccessView* prev[2]{},*out[]={light(),hits()};
        ctx->OMGetRenderTargets(8,rt,&z);
        ctx->CSGetShader(&cs,nullptr,nullptr);
        ctx->CSGetConstantBuffers(0,1,&c);
        ctx->CSGetShaderResources(0,3,old);
        ctx->CSGetUnorderedAccessViews(0,2,prev);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CSSetShader(shader_.Get(),nullptr,0);
        ctx->CSSetConstantBuffers(0,1,camera_.GetAddressOf());
        ctx->CSSetUnorderedAccessViews(0,2,out,nullptr);
        ctx->CSSetShaderResources(0,3,in);
        ctx->Dispatch(side/8,side/8,1);
        ctx->CSSetShaderResources(0,3,old);
        ctx->CSSetUnorderedAccessViews(0,2,prev,nullptr);
        ctx->CSSetConstantBuffers(0,1,c.GetAddressOf());
        ctx->CSSetShader(cs.Get(),nullptr,0);
        UINT size=8;while(size && !rt[size-1]) --size;
        ctx->OMSetRenderTargets(size,rt,z.Get());
        for(auto* v:rt) if(v) v->Release();
        for(auto* v:old) if(v) v->Release();
        for(auto* v:prev) if(v) v->Release();
        return true;
    }
};
} // namespace vr::audit
