#pragma once
#include <d3d11_1.h>
#include <iterator>

namespace vr {
// GW2 keeps graphics work alive across the UI boundary, including
// the next minimap. Swapping the entire immediate-context state here
// loses that pass on some devices. Change only the compute bindings
// used by the end-of-pass kernels. All writable views are private.
struct ComputeBindings {
    ID3D11DeviceContext1* c;
    ID3D11ComputeShader* program{};
    ID3D11ClassInstance* instances[D3D11_SHADER_MAX_INTERFACES]{};
    UINT count{D3D11_SHADER_MAX_INTERFACES};
    ID3D11SamplerState* sampler{};
    ID3D11ShaderResourceView* inputs[11]{};
    ID3D11UnorderedAccessView* outputs[3]{};
    ID3D11Buffer* buffers[2]{};
    UINT start[2]{},size[2]{};
    ID3D11Predicate* predicate{};
    BOOL value{};

    explicit ComputeBindings(ID3D11DeviceContext1* ctx) noexcept : c(ctx) {
        c->CSGetShader(&program,instances,&count);
        if(!program)count=0;
        c->CSGetSamplers(0,1,&sampler);
        c->CSGetShaderResources(0,UINT(std::size(inputs)),inputs);
        c->CSGetUnorderedAccessViews(0,UINT(std::size(outputs)),outputs);
        c->CSGetConstantBuffers1(0,UINT(std::size(buffers)),buffers,start,size);
        c->GetPredication(&predicate,&value);
        if(predicate)c->SetPredication(nullptr,FALSE);
    }
    ComputeBindings(const ComputeBindings&)=delete;
    ComputeBindings& operator=(const ComputeBindings&)=delete;
    ~ComputeBindings() {
        // Remove the private inputs before restoring any writable views.
        c->CSSetShaderResources(0,UINT(std::size(inputs)),inputs);
        c->CSSetUnorderedAccessViews(0,UINT(std::size(outputs)),outputs,nullptr);
        c->CSSetShader(program,count?instances:nullptr,count);
        c->CSSetSamplers(0,1,&sampler);
        c->CSSetConstantBuffers1(0,UINT(std::size(buffers)),buffers,start,size);
        if(predicate){c->SetPredication(predicate,value);predicate->Release();}
        if(program)program->Release();
        if(sampler)sampler->Release();
        for(UINT i=0;i<count;++i)if(instances[i])instances[i]->Release();
        for(auto* p:inputs)if(p)p->Release();
        for(auto* p:outputs)if(p)p->Release();
        for(auto* p:buffers)if(p)p->Release();
    }
};
} // namespace vr
