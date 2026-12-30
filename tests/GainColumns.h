#pragma once
#include <d3d11.h>
#ifdef GW2VR_MOTION_AUDIT
#include <atomic>
#endif

namespace vr::columns {
// One 256-thread group covers 32 complete or partial lighting cells.
// Small reference images do not provide enough groups to pay for the
// dispatch. Keep the previous pixel draw outside the measured range.
inline constexpr bool prefer(UINT width,UINT height) noexcept {
    return width>=1024 && height>=1024 && width<=4096 && height<=4096;
}

// Prepared and consumed immediately by the private eye context. Borrow
// the very same input views as the neutral pixel draw, including the
// normals at t49, projected lamp sampling at s0 and shadow sampler s11.
// Every slot touched by this dispatch is unbound before the next pass.
struct Dispatch {
    ID3D11ComputeShader* program{};
    UINT width{},height{};
    ID3D11UnorderedAccessView* outputs[3]{};
    ID3D11Buffer* params{};
    ID3D11Buffer* light{};
    ID3D11ShaderResourceView* source[3]{};
    ID3D11ShaderResourceView* material{};
    ID3D11ShaderResourceView* field[8]{};
    ID3D11SamplerState* pattern{};
    ID3D11SamplerState* compare{};

    bool valid() const noexcept {
        return program && width && height && outputs[0] && outputs[1] && outputs[2] &&
               params && source[0] && source[1] && source[2] && material;
    }
    void issue(ID3D11DeviceContext* context) const {
        // Replace the pixel draw's output bindings before using its
        // attachments as UAVs. Leave the same empty OM for the next pass.
        context->OMSetRenderTargets(0,nullptr,nullptr);
        context->CSSetConstantBuffers(0,1,&params);
        context->CSSetConstantBuffers(6,1,&light);
        context->CSSetShaderResources(0,3,source);
        context->CSSetShaderResources(10,1,&material);
        context->CSSetShaderResources(42,8,field);
        context->CSSetSamplers(0,1,&pattern);
        context->CSSetSamplers(11,1,&compare);
        context->CSSetUnorderedAccessViews(0,3,outputs,nullptr);
        context->CSSetShader(program,nullptr,0);
        context->Dispatch((width+31)/32,height,1);
        ID3D11UnorderedAccessView* closed[3]{};
        ID3D11ShaderResourceView* clear[8]{};
        ID3D11Buffer* empty=nullptr;
        ID3D11SamplerState* blank=nullptr;
        context->CSSetUnorderedAccessViews(0,3,closed,nullptr);
        context->CSSetShaderResources(0,3,clear);
        context->CSSetShaderResources(10,1,clear);
        context->CSSetShaderResources(42,8,clear);
        context->CSSetSamplers(0,1,&blank);
        context->CSSetSamplers(11,1,&blank);
        context->CSSetConstantBuffers(0,1,&empty);
        context->CSSetConstantBuffers(6,1,&empty);
        context->CSSetShader(nullptr,nullptr,0);
    }
};

#ifdef GW2VR_MOTION_AUDIT
inline std::atomic<bool> enabled{};
inline std::atomic<unsigned> requested{},issued{};
inline void arm(bool active) noexcept {
    enabled=false;
    requested=0;
    issued=0;
    enabled=active;
}
inline bool selected() noexcept {return enabled.load(std::memory_order_relaxed);}
#endif
} // namespace vr::columns
