#pragma once
#include "Snapshot.h"
#include <wrl/client.h>
#include <d3dcompiler.h>
#include <cstring>

namespace vr {
// Capturing a complete b0 and both input streams is sufficient to run a
// position program with its original inputs. A probe that edits constants
// or runs on WARP has a stricter contract and must not execute loops.
enum class VertexUse { Unsupported, ExactOnly, Calibratable };
inline VertexUse classifyVertex(const void* code,SIZE_T length) {
    if(!code || length<32 || length>256*1024 || std::memcmp(code,"DXBC",4)) return VertexUse::Unsupported;
    Microsoft::WRL::ComPtr<ID3DBlob> blob;
    if(FAILED(D3DDisassemble(code,length,0,nullptr,&blob))) return VertexUse::Unsupported;
    std::string text(static_cast<char*>(blob->GetBufferPointer()),blob->GetBufferSize());
    auto first=text.find("\nvs_");
    if(first==std::string::npos) return VertexUse::Unsupported;
    text.erase(0,first);
    if(text.find("dcl_constantbuffer CB0[")==std::string::npos ||
       text.find("dcl_constantbuffer",text.find("dcl_constantbuffer")+1)!=std::string::npos) return VertexUse::Unsupported;
    for(auto test:{"dcl_resource","dcl_sampler","dcl_uav","dcl_interface","dcl_function","dcl_thread_group",
                   "vertex_id","instance_id","dcl_input_sgv","dcl_input_siv","\ncall"})
        if(text.find(test)!=std::string::npos) return VertexUse::Unsupported;
    return text.find("\nloop")!=std::string::npos ? VertexUse::ExactOnly : VertexUse::Calibratable;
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
        if(!s.vs || s.layout.empty() || s.layout.size()>32) return E_INVALIDARG;
        const auto& code=s.vs->code;
        D3D11_INPUT_ELEMENT_DESC layout[32]{};
        for(size_t i=0;i<s.layout.size();++i) {
            const auto& a=s.layout[i];
            layout[i]={a.semantic.c_str(),a.index,a.format,a.slot,a.offset,
                       a.slot?D3D11_INPUT_PER_INSTANCE_DATA:D3D11_INPUT_PER_VERTEX_DATA,a.step};
        }
        return device->CreateInputLayout(layout,UINT(s.layout.size()),code.data(),code.size(),dst);
    }
};
}
