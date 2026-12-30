#pragma once
#include "Snapshot.h"
#include <wrl/client.h>
#include <d3dcompiler.h>
#include <cstring>
#include <charconv>
#include <string_view>

namespace vr {
// Capturing a complete b0 and both input streams is sufficient to run a
// position program with its original inputs. A probe that edits constants
// or runs on WARP has a stricter contract and must not execute loops.
enum class VertexUse { Unsupported, ExactOnly, Calibratable };
// DXBC declarations survive stripped reflection metadata. Permit exactly
// one read-only float Texture2D and at most one ordinary sampler. This
// covers SampleLevel and Load. Reject arrays, UAVs and indirect tables.
inline bool positionRead(std::string_view text,VertexRead& read) noexcept {
    const auto slot=[](std::string_view l,std::string_view prefix,UINT& value) {
        auto i=l.find(prefix);
        if(i==l.npos || value) return false;
        UINT v=0;
        auto end=l.data()+l.size();
        auto r=std::from_chars(l.data()+i+prefix.size(),end,v);
        if(r.ec!=std::errc{} || v>=16 || (r.ptr!=end && *r.ptr!=',' && *r.ptr!=' ' && *r.ptr!='\r')) return false;
        value=v+1;
        return true;
    };
    VertexRead found;
    while(!text.empty()) {
        const auto newline=text.find('\n');
        auto line=text.substr(0,newline);
        if(line.find("dcl_resource")!=line.npos &&
           (line.find("dcl_resource_texture2d ")==line.npos ||
            line.find("(float,float,float,float)")==line.npos || !slot(line," t",found.resource))) return false;
        if(line.find("dcl_sampler")!=line.npos &&
           (line.find("mode_default")==line.npos || !slot(line," s",found.sampler))) return false;
        if(newline==text.npos) break;
        text.remove_prefix(newline+1);
    }
    if(!found.valid()) return false;
    read=found;
    return true;
}
inline VertexUse classifyVertex(const void* code,SIZE_T length,VertexRead* read=nullptr,
                                ProjectionRows* projection=nullptr,JointAddress* joints=nullptr) {
    if(projection) *projection={};
    if(joints) *joints={};
    if(read) *read={};
    if(!code || length<32 || length>256*1024 || std::memcmp(code,"DXBC",4)) return VertexUse::Unsupported;
    Microsoft::WRL::ComPtr<ID3DBlob> blob;
    if(FAILED(D3DDisassemble(code,length,(projection||joints)?D3D_DISASM_PRINT_HEX_LITERALS:0,nullptr,&blob))) return VertexUse::Unsupported;
    std::string text(static_cast<char*>(blob->GetBufferPointer()),blob->GetBufferSize());
    auto first=text.find("\nvs_");
    if(first==std::string::npos) return VertexUse::Unsupported;
    text.erase(0,first);
    if((text.find("dcl_constantbuffer CB0[")==std::string::npos &&
        text.find("dcl_constantbuffer cb0[")==std::string::npos) ||
       text.find("dcl_constantbuffer",text.find("dcl_constantbuffer")+1)!=std::string::npos) return VertexUse::Unsupported;
    for(auto test:{"dcl_uav","dcl_interface","dcl_function","dcl_thread_group",
                   "vertex_id","instance_id","dcl_input_sgv","dcl_input_siv","\ncall"})
        if(text.find(test)!=std::string::npos) return VertexUse::Unsupported;
    if(text.find("dcl_resource")!=std::string::npos || text.find("dcl_sampler")!=std::string::npos) {
        if(!read || text.find("\nloop")!=std::string::npos || !positionRead(text,*read)) return VertexUse::Unsupported;
    }
    if(text.find("\nloop")!=std::string::npos) return VertexUse::ExactOnly;
    // Reuse the classification disassembly. No inspection at draw time.
    if(projection) *projection=ProjectionRows::parse(text);
    if(joints && text.find("cb0[r")!=std::string::npos && text.find("ishl ")!=std::string::npos) {
        JointAddress::Issue issue{};
        *joints=JointAddress::inspect(code,length,text,issue);
    }
    return VertexUse::Calibratable;
}
// One vertex input contract for material replay and source-depth replay.
struct VertexInput {
    std::vector<Attribute> fields;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> gpu;
    bool matches(const std::vector<Attribute>& other) const {
        if(fields.size()!=other.size()) return false;
        for(size_t i=0;i<fields.size();++i) {
            const auto& a=fields[i];
            const auto& b=other[i];
            if(a.semantic!=b.semantic || a.index!=b.index || a.format!=b.format ||
               a.offset!=b.offset || a.slot!=b.slot || a.step!=b.step) return false;
        }
        return true;
    }
    static HRESULT create(ID3D11Device* device,const Snapshot& s,ID3D11InputLayout** dst) {
        return s.vs?create(device,s.layout,s.vs->code,dst):E_INVALIDARG;
    }
    static HRESULT create(ID3D11Device* device,const std::vector<Attribute>& fields,
                          const std::vector<uint8_t>& code,ID3D11InputLayout** dst) {
        if(fields.empty() || fields.size()>32) return E_INVALIDARG;
        D3D11_INPUT_ELEMENT_DESC layout[32]{};
        for(size_t i=0;i<fields.size();++i) {
            const auto& a=fields[i];
            layout[i]={a.semantic.c_str(),a.index,a.format,a.slot,a.offset,
                       a.step?D3D11_INPUT_PER_INSTANCE_DATA:D3D11_INPUT_PER_VERTEX_DATA,a.step};
        }
        return device->CreateInputLayout(layout,UINT(fields.size()),code.data(),code.size(),dst);
    }
};
}
