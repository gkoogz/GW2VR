#include "Blit.h"

#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace vr {
namespace {

struct Constants {
    float offset, focus, zFar, srgb;
    float cursorX, cursorY, width, height;
};
static_assert(sizeof(Constants) == 32);

constexpr char shader[] = R"hlsl(
cbuffer Params : register(b0) {
    float offset, focus, zFar, srgb;
    float2 cursor, size;
};
Texture2D<float4> color : register(t0);
Texture2D<float> depth : register(t1);
Texture2D<float4> world : register(t2);
SamplerState imageSampler : register(s0);
SamplerState depthSampler : register(s1);

float4 vs(uint id : SV_VertexID) : SV_Position {
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}

float shift(float2 uv) {
    float z = depth.SampleLevel(depthSampler, uv, 0) * zFar;
    return z > 0 ? clamp(focus / z - 1, -1, 1) : 0;
}

float3 stereo(float2 uv, float3 flat) {
    // Inverse lookup from the desired eye into the center view. On a depth
    // discontinuity the two estimates may oscillate. Use the farther surface
    // to approximate the missing background and avoid widening the silhouette.
    float2 stepUV = float2(offset, 0);
    float a = shift(uv);
    float b = shift(uv + stepUV * a);
    float d = abs(a - b) < 0.08 ? b : max(a, b);

    // Recover foreground that projects onto a background pixel. Accept a
    // candidate only when it actually projects back to this pixel.
    float front = shift(uv + stepUV);
    if (front > d && abs(shift(uv + stepUV * front) - front) < 0.08)
        d = front;

    // Only displace the pre-HUD image. The final frame contributes at its
    // original coordinates, so a shifted source can never duplicate a label.
    float3 base = world.SampleLevel(imageSampler, uv, 0).rgb;
    float3 diff = abs(base - flat);
    float hud = smoothstep(1.0 / 255, 7.0 / 255, max(max(diff.r, diff.g), diff.b));
    float3 moved = world.SampleLevel(imageSampler, uv + stepUV * d, 0).rgb;
    return lerp(moved, flat, hud);
}

float3 toLinear(float3 c) {
    return lerp(c / 12.92, pow((c + 0.055) / 1.055, 2.4), step(0.04045, c));
}

float4 ps(float4 pos : SV_Position) : SV_Target {
    float2 uv = pos.xy / size;
    float3 rgb = color.SampleLevel(imageSampler, uv, 0).rgb;
    [branch] if (offset != 0)
        rgb = stereo(uv, rgb);

    // The hardware cursor isn't necessarily part of a swap-chain image.
    // A small outlined ring leaves the actual pointer hotspot visible.
    if (all(cursor >= 0) && all(cursor <= 1)) {
        float r = clamp(size.y / 160, 5, 14);
        float edge = abs(length(pos.xy - cursor * size) - r);
        rgb *= saturate(edge - 2);
        rgb = lerp(rgb, float3(1,1,1), saturate(1.5 - edge));
    }
    if (srgb != 0)
        rgb = toLinear(rgb);
    return float4(rgb, 1);
}
)hlsl";

Microsoft::WRL::ComPtr<ID3DBlob> compile(const char* entry, const char* profile) {
    Microsoft::WRL::ComPtr<ID3DBlob> code, errors;
    HRESULT hr = D3DCompile(shader, sizeof(shader) - 1, "GW2VR", nullptr, nullptr,
                            entry, profile, D3DCOMPILE_ENABLE_STRICTNESS |
                            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
    if (FAILED(hr)) {
        std::string message = "GW2VR shader compilation failed";
        if (errors)
            message += std::string("\n") + static_cast<const char*>(errors->GetBufferPointer());
        throw std::runtime_error(message);
    }
    return code;
}

} // namespace

void Blit::init(ID3D11Device* device) {
    if (!device)
        throw std::runtime_error("Missing XR graphics device");
    auto vs = compile("vs", "vs_4_0");
    auto ps = compile("ps", "ps_4_0");
    if (FAILED(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(),
                                          nullptr, vertex_.ReleaseAndGetAddressOf())) ||
        FAILED(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(),
                                         nullptr, pixel_.ReleaseAndGetAddressOf())))
        throw std::runtime_error("Could not create XR display shaders");

    D3D11_BUFFER_DESC cb{};
    cb.ByteWidth = sizeof(Constants);
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(device->CreateBuffer(&cb, nullptr, constants_.ReleaseAndGetAddressOf())))
        throw std::runtime_error("Could not create XR display parameters");

    D3D11_SAMPLER_DESC sampler{};
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampler.MaxAnisotropy = 1;
    sampler.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    if (FAILED(device->CreateSamplerState(&sampler, linear_.ReleaseAndGetAddressOf())))
        throw std::runtime_error("Could not create XR image sampler");
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    if (FAILED(device->CreateSamplerState(&sampler, point_.ReleaseAndGetAddressOf())))
        throw std::runtime_error("Could not create XR depth sampler");
}

void Blit::draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target,
                unsigned width, unsigned height, ID3D11ShaderResourceView* color,
                ID3D11ShaderResourceView* depth, ID3D11ShaderResourceView* world,
                const BlitParams& p) {
    if (!ctx || !target || !color || !width || !height || !point_)
        throw std::runtime_error("Missing XR display resources");

    // Limit total disparity across both eyes to 1.5% of the panel width.
    float offset = 0;
    if (depth && world && (p.eye == -1 || p.eye == 1) && p.focus > 0 && p.zFar > 0 &&
        std::isfinite(p.focus) && std::isfinite(p.zFar) && std::isfinite(p.strength))
        offset = p.eye * 0.0075f * std::clamp(p.strength, 0.0f, 1.0f);
    const Constants c{offset, p.focus, p.zFar, p.outputSrgb ? 1.0f : 0.0f,
                      p.cursorX, p.cursorY, float(width), float(height)};
    ctx->UpdateSubresource(constants_.Get(), 0, nullptr, &c, 0, 0);
    const D3D11_VIEWPORT viewport{0, 0, c.width, c.height, 0, 1};
    ctx->RSSetViewports(1, &viewport);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vertex_.Get(), nullptr, 0);
    ctx->PSSetShader(pixel_.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, constants_.GetAddressOf());
    ID3D11SamplerState* samplers[]{linear_.Get(), point_.Get()};
    ctx->PSSetSamplers(0, 2, samplers);
    ID3D11ShaderResourceView* inputs[]{color, depth, world};
    ctx->PSSetShaderResources(0, 3, inputs);
    ctx->OMSetRenderTargets(1, &target, nullptr);
    ctx->Draw(3, 0);

    // Release references before returning the shared textures and XR image.
    ID3D11ShaderResourceView* empty[3]{};
    ctx->PSSetShaderResources(0, 3, empty);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
}

} // namespace vr
