#pragma once
#include "ViewportScale.h"
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <ostream>

// Shader creation and draw submission are different events. The writer
// extracts a small, format-independent description of D3D11 declarations
// and sample instructions. It never emits shader bytes or assembly. No
// information in these rows alone can authorize replay.
namespace vr::ledger {
struct ProgramTraits {
    enum Flag : unsigned {
        Assembly=1, Reflection=2, Position=4, Depth=8, Discard=16,
        VertexId=32, InstanceId=64, OtherTexture=128, Indirect=256,
        SideEffect=512, Control=1024, Wide=2048, Missing=4096
    };
    using Text=std::string_view;
    unsigned flags{},inputs{},outputs{},constants{},samplers{},resources{},cubes{};
    unsigned samples{},loads{},positionMask{},scales{};
    unsigned bit(Text line,Text prefix) noexcept {
        auto p=line.find(prefix);
        if(p!=Text::npos) {
            unsigned index=0;
            auto n=std::from_chars(line.data()+p+prefix.size(),line.data()+line.size(),index);
            if(n.ec==std::errc{} && index<32) return 1u<<index;
        }
        flags|=Wide;
        return 0;
    }
    void read(const void* data,size_t size,bool pixel) {
        if(!data || size<32 || size>1024*1024 || std::memcmp(data,"DXBC",4)) {flags|=Missing;return;}
        Microsoft::WRL::ComPtr<ID3D11ShaderReflection> info;
        D3D11_SHADER_DESC desc{};
        if(SUCCEEDED(D3DReflect(data,size,IID_PPV_ARGS(&info))) && info && SUCCEEDED(info->GetDesc(&desc))) {
            flags|=Reflection;
            inputs=desc.InputParameters;outputs=desc.OutputParameters;
            for(UINT i=0;i<desc.InputParameters;++i) {
                D3D11_SIGNATURE_PARAMETER_DESC p{};
                if(FAILED(info->GetInputParameterDesc(i,&p))) continue;
                if(pixel && p.SystemValueType==D3D_NAME_POSITION) {
                    positionMask|=p.ReadWriteMask & p.Mask;
                    if(positionMask) flags|=Position;
                }
                if(p.SystemValueType==D3D_NAME_VERTEX_ID) flags|=VertexId;
                if(p.SystemValueType==D3D_NAME_INSTANCE_ID) flags|=InstanceId;
            }
        }
        // Many shipped shaders lack an RDEF chunk. Use validated device
        // inputs and the compiler's decoded declarations in that case too.
        Microsoft::WRL::ComPtr<ID3DBlob> text;
        if(FAILED(D3DDisassemble(data,size,0,nullptr,&text)) || !text) return;
        Text body(static_cast<const char*>(text->GetBufferPointer()),text->GetBufferSize());
        ViewportUse use;
        std::vector<ViewportScale> viewport;
        while(!body.empty()) {
            const auto end=body.find('\n');
            Text line=body.substr(0,end);
            body=end==Text::npos?Text{}:body.substr(end+1);
            const auto first=line.find_first_not_of(" \t\r");
            if(first==Text::npos) continue;
            line.remove_prefix(first);
            auto begins=[&](Text s){return line.substr(0,s.size())==s;};
            if(begins("//")) continue;
            if(!(flags&Assembly)) {
                if(begins(pixel?"ps_":"vs_")) flags|=Assembly;
                continue;
            }
            if(pixel) use.inspect(line,viewport);
            if(begins("dcl_constantbuffer")) constants|=bit(line," CB");
            else if(begins("dcl_sampler")) samplers|=bit(line," s");
            else if(begins("dcl_resource")) {
                unsigned slot=bit(line," t");
                resources|=slot;
                if(begins("dcl_resource_texturecube ")) cubes|=slot;
                else if(!begins("dcl_resource_texture2d ")) flags|=OtherTexture;
            }
            else if(begins("sample") || begins("gather4")) samples|=bit(line," t");
            else if(begins("ld ") || begins("ld_")) loads|=bit(line," t");
            else if(begins("discard")) flags|=Discard;
            else if(begins("dcl_output") && line.find("oDepth")!=Text::npos) flags|=Depth;
            else if(begins("dcl_uav") || begins("dcl_interface") || begins("dcl_function")) flags|=SideEffect;
            else if(begins("loop") || begins("call")) flags|=Control;
            if(line.find("[r")!=Text::npos || line.find(" + r")!=Text::npos) flags|=Indirect;
        }
        if(use.declared() && !(flags&Reflection)) flags|=Position;
        scales=unsigned(viewport.size());
    }
    void write(std::ostream& out,uint64_t hash,bool pixel,unsigned bytes) const {
        out<<"A\t"<<std::hex<<hash<<std::dec<<'\t'<<unsigned(pixel)<<'\t'<<bytes<<'\t'<<flags
           <<'\t'<<inputs<<'\t'<<outputs<<'\t'<<constants<<'\t'<<samplers<<'\t'<<resources
           <<'\t'<<cubes<<'\t'<<samples<<'\t'<<loads<<'\t'<<positionMask<<'\t'<<scales<<'\n';
    }
};
} // namespace vr::ledger
