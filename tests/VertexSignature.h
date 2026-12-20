#pragma once

#include <d3d11.h>
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstddef>
#include <cstring>

namespace vr {
namespace vertex_detail {
// Stripping reflection metadata removes the creator and instruction counts.
// Shader stage, shader model and output signature remain in DXBC.
inline bool positionOutput(const void* data, std::size_t size,
                           Microsoft::WRL::ComPtr<ID3D11ShaderReflection>& shader,
                           D3D11_SHADER_DESC& desc) noexcept {
    if (!data || size < 32 || std::memcmp(data, "DXBC", 4) != 0) return false;
    if (FAILED(D3DReflect(data, size, IID_PPV_ARGS(&shader))) || !shader) return false;

    if (FAILED(shader->GetDesc(&desc)) ||
        D3D11_SHVER_GET_TYPE(desc.Version) != D3D11_SHVER_VERTEX_SHADER) return false;
    const auto major = D3D11_SHVER_GET_MAJOR(desc.Version);
    const auto minor = D3D11_SHVER_GET_MINOR(desc.Version);
    if (!((major == 4 && minor <= 1) || (major == 5 && minor == 0))) return false;

    bool position = false;
    for (UINT i = 0; i < desc.OutputParameters; ++i) {
        D3D11_SIGNATURE_PARAMETER_DESC p{};
        if (FAILED(shader->GetOutputParameterDesc(i, &p)) || !p.SemanticName || p.Stream != 0) return false;
        // Permit ordinary interpolants in other registers. Disallow all
        // additional system values, including clip and cull distances.
        if (p.Register != 0 && p.SystemValueType == D3D_NAME_UNDEFINED) continue;
        if (position || p.Register != 0 || p.SystemValueType != D3D_NAME_POSITION ||
            _stricmp(p.SemanticName, "SV_Position") != 0 || p.SemanticIndex != 0 ||
            p.ComponentType != D3D_REGISTER_COMPONENT_FLOAT32 || p.MinPrecision != D3D_MIN_PRECISION_DEFAULT ||
            p.Mask != 0x0f || (p.ReadWriteMask & p.Mask)) return false;
        position = true;
    }
    return position;
}
} // namespace vertex_detail

// Checks output linkage only. Does not inspect resource use or side effects.
inline bool hasPositionFirst(const void* data, std::size_t size) noexcept {
    Microsoft::WRL::ComPtr<ID3D11ShaderReflection> shader;
    D3D11_SHADER_DESC desc{};
    return vertex_detail::positionOutput(data, size, shader, desc);
}

// Diagnostic filter for valid D3D11 creation bytecode. A match describes the
// shader interface only. It cannot establish what coordinate space was used.
inline bool acceptsSimpleVS(const void* data, std::size_t size) noexcept {
    Microsoft::WRL::ComPtr<ID3D11ShaderReflection> shader;
    D3D11_SHADER_DESC desc{};
    if (!vertex_detail::positionOutput(data, size, shader, desc) ||
        !desc.Creator || !desc.InstructionCount) return false;

    // Reject special features, dynamic linkage and all non-constant resources,
    // including every UAV flavor. A stripped signature cannot verify bindings.
    if (shader->GetRequiresFlags() || shader->GetNumInterfaceSlots() ||
        desc.cBarrierInstructions || desc.cInterlockedInstructions || desc.cTextureStoreInstructions ||
        desc.BoundResources > 4 || desc.ConstantBuffers != desc.BoundResources) return false;
    unsigned slots = 0;
    for (UINT i = 0; i < desc.BoundResources; ++i) {
        D3D11_SHADER_INPUT_BIND_DESC bind{};
        if (FAILED(shader->GetResourceBindingDesc(i, &bind)) || bind.Type != D3D_SIT_CBUFFER ||
            bind.BindCount != 1 || bind.BindPoint >= 4 || (slots & (1u << bind.BindPoint))) return false;
        slots |= 1u << bind.BindPoint;
    }
    return true;
}
} // namespace vr
