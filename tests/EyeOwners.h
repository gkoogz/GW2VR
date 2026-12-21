#pragma once
#ifdef GW2VR_EYE_AUDIT
#include <d3dcompiler.h>
#include <cstdio>
#include <sstream>
#include <unordered_set>
#include "Material.h"

namespace vr::lab {
// On explicit request only, label a second private opaque pass by draw
// number. No game pixels, camera, input bindings or game targets changed.
// An alpha test in the original shader can discard pixels this pass keeps.
// Compare against the measured depth before attributing cut-out edges.
struct EyeOwners {
    FILE* file{};
    Microsoft::WRL::ComPtr<ID3D11Buffer> index;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> paint;
    unsigned ordinal{},pose{};
    std::unordered_set<const PixelProgram*> programs;
    ~EyeOwners(){ if(file) std::fclose(file); }
    bool open(ID3D11DeviceContext* ctx,const std::string& path,unsigned n) {
        using Microsoft::WRL::ComPtr;
        ComPtr<ID3D11Device> device;
        ctx->GetDevice(&device);
        const char shader[]=R"(cbuffer Identifier:register(b7){uint tag;};
            float4 main():SV_Target {return float4(tag&255,(tag>>8)&255,127,255)/255.0;})";
        ComPtr<ID3DBlob> code;
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth=16;desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        pose=n;
        return SUCCEEDED(D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&code,nullptr)) &&
            SUCCEEDED(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&paint)) &&
            SUCCEEDED(device->CreateBuffer(&desc,nullptr,&index)) &&
            !fopen_s(&file,(path+"owners.tsv").c_str(),"a") && file;
    }
    template<class Call>
    void bind(ID3D11DeviceContext* ctx,const Call& draw,bool merged) {
        const UINT id[4]={++ordinal,0,0,0};
        ctx->UpdateSubresource(index.Get(),0,nullptr,id,0,0);
        ctx->PSSetConstantBuffers(7,1,index.GetAddressOf());
        ctx->PSSetShader(paint.Get(),nullptr,0);
#ifdef GW2VR_FRAME_AUDIT
        std::fprintf(file,"# source %u %u %u %u\n",pose,ordinal,draw.sample,draw.primaryOrdinal);
        std::fprintf(file,"# policy %u %u %u %llu %llu %u %u %u %u %u %u\n",
            pose,ordinal,unsigned(draw.retainable),draw.token,draw.stationary,
            unsigned(draw.fixedCoverage),unsigned(draw.skinned),draw.screenInputs,draw.animationSlot,
            unsigned(draw.vertexMap.texture!=nullptr),draw.streamedBytes);
#endif
        auto p=draw.origin.get();
        if(!p) return;
        if(p->original) p=p->original.get();
        auto signature=programs.insert(p);
        const auto label=p->serial;
        std::fprintf(file,"%u %u %u %u %u %u %u %u",pose,ordinal,label,p->needsDiffuse,draw.count,draw.stride,draw.instanceCount,merged);
        for(int slot=0;slot<16;++slot) if(draw.textures[slot]) {
            Microsoft::WRL::ComPtr<ID3D11Resource> r;
            Microsoft::WRL::ComPtr<ID3D11Texture2D> image;
            draw.textures[slot]->GetResource(&r);
            if(SUCCEEDED(r.As(&image))) {
                D3D11_TEXTURE2D_DESC d{};image->GetDesc(&d);
                std::fprintf(file," %d:%ux%u/%u",slot,d.Width,d.Height,UINT(d.Format));
            }
        }
        std::fprintf(file,"\n");
        if(!signature.second) return;
        auto& shader=p->needsDiffuse?p->diffuseSource:p->code;
        Microsoft::WRL::ComPtr<ID3DBlob> info;
        if(FAILED(D3DDisassemble(shader.data(),shader.size(),0,nullptr,&info))) return;
        std::istringstream lines(std::string(static_cast<char*>(info->GetBufferPointer()),info->GetBufferSize()));
        for(std::string line;std::getline(lines,line);)
            if(line.rfind("dcl_resource",0)==0 || line.rfind("dcl_constantbuffer",0)==0 ||
               line.rfind("dcl_sampler",0)==0 || line.rfind("dcl_input_ps_siv",0)==0 ||
               line.rfind("dcl_output",0)==0)
                std::fprintf(file,"# %u %u %s\n",pose,label,line.c_str());
    }
};
}
#endif
