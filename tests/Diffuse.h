#pragma once
#include <d3d11.h>
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace vr {
namespace diffuse_detail {
struct UV {
    UINT reg=~0u;
    unsigned a{},b{1};
    bool cutout{};
};

// Accept direct register reads only. A sample from a temporary may involve
// arbitrary arithmetic, so do not infer a register from preceding instructions.
inline UV coordinates(const std::vector<uint8_t>& code) {
    UV uv;
    Microsoft::WRL::ComPtr<ID3DBlob> text;
    if(code.size()<32 || code.size()>256*1024 || std::memcmp(code.data(),"DXBC",4) ||
       FAILED(D3DDisassemble(code.data(),code.size(),0,nullptr,&text)) || !text) return uv;
    std::istringstream lines(std::string(static_cast<const char*>(text->GetBufferPointer()),text->GetBufferSize()));
    for(std::string line;std::getline(lines,line);) {
        const auto op=line.find_first_not_of(" \t");
        if(op==std::string::npos) continue;
        if(!line.compare(op,8,"discard_")) uv.cutout=true;
        if(uv.reg!=~0u || line.compare(op,6,"sample")) continue;
        // Extended opcode names can contain commas. Locate t0 first, then
        // walk back one operand, e.g. "... r0.xyzw, v3.xyxx, t0.xyzw, s0".
        const auto tex=line.find(", t0");
        if(tex==std::string::npos || tex+4>=line.size() ||
           (line[tex+4]!='.' && line[tex+4]!=',')) continue;
        auto i=line.rfind(", v",tex);
        if(i==std::string::npos) continue;
        i+=3;
        if(i>=tex || line[i]<'0' || line[i]>'9') continue;
        UINT reg=0;
        while(i<tex && line[i]>='0' && line[i]<='9' && reg<32)
            reg=reg*10+UINT(line[i++]-'0');
        if(reg>=32) continue;
        unsigned x=0,y=1;
        if(i<tex) {
            if(line[i]!='.' || i+3>tex || i+5<tex) continue;
            constexpr char lanes[]="xyzw";
            const auto a=std::strchr(lanes,line[i+1]), b=std::strchr(lanes,line[i+2]);
            if(!a || !b || a==b) continue;
            x=unsigned(a-lanes); y=unsigned(b-lanes);
        }
        uv.reg=reg; uv.a=x; uv.b=y;
    }
    return uv;
}

inline const char* semantic(const char* name) {
    for(auto s:{"TEXCOORD","COLOR","NORMAL","TANGENT","BINORMAL","POSITION","BLENDINDICES","BLENDWEIGHT"})
        if(!_stricmp(name,s)) return s;
    return nullptr;
}
} // namespace diffuse_detail

// Diagnostic fallback for a verified diffuse t0 and sampler s0. The caller
// caches per program pair. No game resources or shader objects are retained.
inline std::vector<uint8_t> diffuseShader(const std::vector<uint8_t>& vertexCode,
                                          const std::vector<uint8_t>& pixelCode={}) try {
    using Microsoft::WRL::ComPtr;
    ComPtr<ID3D11ShaderReflection> vs;
    D3D11_SHADER_DESC desc{};
    if(vertexCode.size()<32 || vertexCode.size()>256*1024 || std::memcmp(vertexCode.data(),"DXBC",4) ||
       FAILED(D3DReflect(vertexCode.data(),vertexCode.size(),IID_PPV_ARGS(&vs))) || !vs ||
       FAILED(vs->GetDesc(&desc)) || D3D11_SHVER_GET_TYPE(desc.Version)!=D3D11_SHVER_VERTEX_SHADER ||
       !desc.OutputParameters || desc.OutputParameters>128) return {};
    const auto uv=diffuse_detail::coordinates(pixelCode);
    std::string src="struct InVertex {\n",direct,fallback;
    std::array<BYTE,32> used{};
    bool position=false;
    for(UINT i=0;i<desc.OutputParameters;++i) {
        D3D11_SIGNATURE_PARAMETER_DESC p{};
        if(FAILED(vs->GetOutputParameterDesc(i,&p)) || !p.SemanticName || p.SemanticIndex>=32 ||
           p.Register>=used.size() || p.Stream || p.MinPrecision!=D3D_MIN_PRECISION_DEFAULT ||
           !p.Mask || p.Mask>15 || (used[p.Register]&p.Mask)) return {};
        used[p.Register]|=p.Mask;
        const bool fp=p.ComponentType==D3D_REGISTER_COMPONENT_FLOAT32;
        const char* type=fp?"float":p.ComponentType==D3D_REGISTER_COMPONENT_SINT32?"nointerpolation int":
                         p.ComponentType==D3D_REGISTER_COMPONENT_UINT32?"nointerpolation uint":nullptr;
        if(!type) return {};
        unsigned start=0,width=0,mask=p.Mask;
        while(!(mask&1)) { mask>>=1; ++start; }
        while(mask&1) { mask>>=1; ++width; }
        if(mask) return {};
        std::string name,field="a"+std::to_string(i);
        if(p.SystemValueType==D3D_NAME_POSITION) {
            if(position || !fp || p.Mask!=15 || p.SemanticIndex || _stricmp(p.SemanticName,"SV_Position")) return {};
            name="SV_Position"; position=true;
        } else {
            auto token=diffuse_detail::semantic(p.SemanticName);
            if(!token || p.SystemValueType!=D3D_NAME_UNDEFINED) return {};
            name=token+std::to_string(p.SemanticIndex);
            if(fp && width>=2) {
                if(name=="TEXCOORD0" && !(p.ReadWriteMask&(3u<<start))) fallback=field+".xy";
                if(p.Register==uv.reg && uv.a>=start && uv.b>=start &&
                   uv.a<start+width && uv.b<start+width &&
                   !(p.ReadWriteMask&((1u<<uv.a)|(1u<<uv.b))))
                    direct=field+"."+"xyzw"[uv.a-start]+"xyzw"[uv.b-start];
            }
        }
        src+=type+std::to_string(width)+" "+field+" : "+name+";\n";
    }
    if(!position || (direct.empty() && fallback.empty())) return {};
    src+=R"(
        };
        Texture2D<float4> diffuse : register(t0);
        SamplerState surfaceSampler : register(s0);
        float4 main(InVertex v) : SV_Target0 {
            float4 c=diffuse.Sample(surfaceSampler,v.)";
    src+=(direct.empty()?fallback:direct)+");\n";
    // Approximate only explicit cutout shaders. Opaque materials often
    // store gloss in alpha and must remain opaque.
    if(uv.cutout) src+="clip(c.a-0.35);\n";
    // Some programs keep dye channels in the first texture instead of a
    // colour. Those read as pure red (or magenta and yellow) blocks. An
    // authored albedo is rarely that saturated, so fade it to its grey.
    src+=R"(
            const float high=max(c.r,max(c.g,c.b)),low=min(c.r,min(c.g,c.b));
            const float coded=smoothstep(.55,.85,(high-low)/max(high,.05))*smoothstep(.12,.3,high);
            c.rgb=lerp(c.rgb,(.35*high+.15).xxx,coded);
            return float4(saturate(c.rgb*0.90+0.025),1.0); })";
    ComPtr<ID3DBlob> code;
    if(FAILED(D3DCompile(src.data(),src.size(),nullptr,nullptr,nullptr,"main","ps_5_0",
        D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,nullptr)) || !code) return {};
    // Reject compiler repacking. The eye GS forwards the VS signature intact.
    ComPtr<ID3D11ShaderReflection> ps;
    D3D11_SHADER_DESC out{};
    if(FAILED(D3DReflect(code->GetBufferPointer(),code->GetBufferSize(),IID_PPV_ARGS(&ps))) ||
       !ps || FAILED(ps->GetDesc(&out)) || out.InputParameters!=desc.OutputParameters) return {};
    for(UINT i=0;i<out.InputParameters;++i) {
        D3D11_SIGNATURE_PARAMETER_DESC a{},b{};
        if(FAILED(vs->GetOutputParameterDesc(i,&a)) || FAILED(ps->GetInputParameterDesc(i,&b)) ||
           !a.SemanticName || !b.SemanticName || _stricmp(a.SemanticName,b.SemanticName) ||
           a.SemanticIndex!=b.SemanticIndex || a.Register!=b.Register || a.Mask!=b.Mask ||
           a.ComponentType!=b.ComponentType || a.SystemValueType!=b.SystemValueType) return {};
    }
    const auto data=static_cast<const uint8_t*>(code->GetBufferPointer());
    return std::vector<uint8_t>(data,data+code->GetBufferSize());
} catch(...) { return {}; }
} // namespace vr
