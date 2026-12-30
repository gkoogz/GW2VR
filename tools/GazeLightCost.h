#pragma once
// Offline only. Simulated eye directions, never an OpenXR input.
#ifndef GW2VR_TEST_SPARSE_LIGHT
#error "Private LightingCost tool"
#endif
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

namespace gaze_cost {
using Microsoft::WRL::ComPtr;
struct Comparison {
    // "ceiling" drops both fine filters outside a sharp disc. Deliberately
    // unsuitable for display. "inner" attempts fewer taps on smooth surfaces.
    enum class Path { Off,Ceiling,Inner,Bound };
    static Path path() {
        const char* name=std::getenv("GW2VR_COST_GAZE");
        if(!name)return Path::Off;
        if(!std::strcmp(name,"ceiling"))return Path::Ceiling;
        if(!std::strcmp(name,"inner"))return Path::Inner;
        if(!std::strcmp(name,"bound"))return Path::Bound;
        throw std::runtime_error("GW2VR_COST_GAZE must be ceiling, inner or bound");
    }
    Path mode=path();
    struct Aim {float x{},y{},z{},cosine{};};
    Aim aim{};
    ComPtr<ID3D11Buffer> guide;
    bool active() const {return mode!=Path::Off;}
    static void once(std::string& s,const char* a,const char* b) {
        const auto i=s.find(a);
        if(i==std::string::npos || s.find(a,i+1)!=std::string::npos)
            throw std::runtime_error(std::string("Missing or repeated gaze shader site: ")+a);
        s.replace(i,std::strlen(a),b);
    }
    std::string source() const {
        std::string s=vr::LitStereo::sparseShaderSource();
        if(s.find("register(b13)")!=std::string::npos)throw std::runtime_error("Gaze buffer occupied");
        s="cbuffer Synthetic : register(b13) { float4 aim; }\n"+s;
        if(mode==Path::Bound) {
            // Impossible best case for a rate reduction. Geometry still
            // runs. Outside the protected cone no lighting is computed
            // or reconstructed. Do not present this as a renderer.
            once(s,"float4 lightEye(float4 p) {",R"(float4 lightEye(float4 p) {
    float2 uvAim=p.xy/targetSize;
    float3 toward=float3(lerp(tangents.x,tangents.y,uvAim.x),lerp(tangents.w,tangents.z,uvAim.y),-1);
    [branch] if(dot(normalize(toward),aim.xyz)+.00001<aim.w) discard;
)");
            return s;
        }
        // Keep the subject centred on an angular ray, even for asymmetric eyes.
        once(s,"float4 samples=0;",R"(
    float agreement=dot(normalize(local),aim.xyz);
    bool outside=agreement<aim.w;
    float4 samples=0;)");
        if(mode==Path::Ceiling) {
            once(s,"if(r.detail>0) known.rgb","if(r.detail>0 && !outside) known.rgb");
            once(s,"if(r.detail>0) rgb=","if(r.detail>0 && !outside) rgb=");
        } else {
            // The colour and depth of every near tap must still agree.
            once(s,"float3 fineTexture(int2 at,float d,Receiver r) {",
                 "float3 fineTexture(int2 at,float d,Receiver r,bool innerOnly) {");
            once(s,"float total=.3;","float total=.3; bool ok=true;");
            once(s,"float4 off=abs(nativeDepth.GatherRed(skyLinear,uv)-d*(1+change));",R"(
            float4 off=abs(nativeDepth.GatherRed(skyLinear,uv)-d*(1+change));
            ok = ok && all(off<d*(.012+.25*abs(change)+slack));)");
            once(s,"total+=w;\n        }\n    }\n    mean/=total;",R"(total+=w;
        }
        [branch] if(i==0 && fewer && innerOnly && ok) break;
    }
    mean/=total;)");
            once(s,"float missing=0;\n    [branch] if(matched || rim)",R"(
    bool wholeFootprint=true;
    float missing=0;
    [branch] if(matched || rim))");
            once(s,"bool local=independent && !measuredSheet;","wholeFootprint=false; bool local=independent && !measuredSheet;");
            once(s,"known.rgb*fineTexture(at,d,r)","known.rgb*fineTexture(at,d,r,false)");
            once(s,"saturate(rgb*fineTexture(at,d,r))",R"(saturate(rgb*fineTexture(at,d,r,
                   outside && wholeFootprint && matched && !rim && coarse<=0 && margin>=.035 && r.tangentRisk<=0)))");
        }
        return s;
    }
    void prepare(ID3D11Device* device,vr::LitStereo& light,bool opaque) {
        const auto text=source();
        const auto make=[&](bool leading) {
            D3D_SHADER_MACRO macros[3]{};
            unsigned n=0;
            if(opaque)macros[n++]={"BEFORE_REFRACTION","1"};
            if(leading)macros[n++]={"LIGHT_FIRST","1"};
            ComPtr<ID3DBlob> code,error;
            if(FAILED(vr::cache::exact(text.data(),text.size(),"GazeLight",macros,nullptr,"ps","ps_5_0",
                         D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error)))
                throw std::runtime_error(error?static_cast<const char*>(error->GetBufferPointer()):"Gaze shader");
            ComPtr<ID3D11PixelShader> program;
            if(FAILED(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&program)))
                throw std::runtime_error("Gaze shader creation");
            return program;
        };
        const auto whole=make(false),first=make(true);
        light.costPrograms(opaque,whole.Get(),first.Get());
        D3D11_BUFFER_DESC d{};d.ByteWidth=sizeof(Aim);d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if(FAILED(device->CreateBuffer(&d,nullptr,guide.ReleaseAndGetAddressOf())))
            throw std::runtime_error("Gaze trial data");
    }
    void bind(ID3D11DeviceContext* ctx,unsigned step) {
        // Interior, edge, quick crossing, and an invalid sample that must
        // restore full shading. Both arms see the exact same inputs.
        constexpr float degrees[][2]={{0,0},{17,12},{17,12},{17,12},{-28,0},{-28,0},{0,-19},{2,1}};
        constexpr float rad=.01745329252f;
        const float yaw=degrees[step%8][0]*rad,pitch=degrees[step%8][1]*rad;
        const auto r=std::getenv("GW2VR_COST_DISC");
        const float radius=r?std::stof(r):25.f;
        if(!(radius>=1 && radius<89))throw std::runtime_error("Use radius in degrees [1,89)");
        aim={std::sin(yaw)*std::cos(pitch),std::sin(pitch),-std::cos(yaw)*std::cos(pitch),
             step%8==7?-2.f:std::cos(radius*rad)};
        ctx->UpdateSubresource(guide.Get(),0,nullptr,&aim,0,0);
        ctx->PSSetConstantBuffers(13,1,guide.GetAddressOf());
    }
    void check(const vr::Eye& eye,unsigned w,unsigned h,const std::vector<uint32_t>& a,
               const std::vector<uint32_t>& b) const {
        if(a.size()!=b.size() || a.size()!=size_t(w)*h)throw std::runtime_error("Gaze extent changed");
        unsigned protectedPixels=0,protectedChanges=0,otherChanges=0,worst=0,alpha=0,large=0;
        double error=0;
        for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x) {
            const float u=eye.left+(eye.right-eye.left)*(x+.5f)/w;
            const float v=eye.up+(eye.down-eye.up)*(y+.5f)/h;
            const bool full=(u*aim.x+v*aim.y-aim.z)/std::sqrt(u*u+v*v+1)>=aim.cosine;
            protectedPixels+=full;
            const auto i=size_t(y)*w+x;
            if(a[i]==b[i])continue;
            if(full)++protectedChanges;else ++otherChanges;
            if((a[i]^b[i])>>24)++alpha;
            unsigned diff=0;
            for(unsigned k:{0u,8u,16u})diff=std::max(diff,unsigned(std::abs(int((a[i]>>k)&255)-int((b[i]>>k)&255))));
            worst=std::max(worst,diff);error+=diff;
            large+=diff>4;
        }
        std::fprintf(stderr,"synthetic gaze protected=%u wrong=%u other=%u alpha=%u peak=%u over4=%u mean=%.6f\n",
                protectedPixels,protectedChanges,otherChanges,alpha,worst,large,error/a.size());
        if(!protectedPixels || protectedChanges || alpha)throw std::runtime_error("Changed protected pixel or alpha");
    }
};
} // namespace gaze_cost
