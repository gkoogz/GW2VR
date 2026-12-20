// Standalone D3D11 WARP regression. Both stages are synthetic and all
// resources are private. No game shaders, callbacks or XR runtime are used.
#include <d3d11.h>
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace {
using Microsoft::WRL::ComPtr;
constexpr UINT width = 128, height = 96;
constexpr int shift = 8;

void expect(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

ComPtr<ID3DBlob> compile(const std::string& source, const char* profile) {
    ComPtr<ID3DBlob> code, error;
    const HRESULT hr = D3DCompile(source.data(), source.size(), nullptr, nullptr, nullptr, "main", profile,
                                  D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &error);
    if (FAILED(hr)) throw std::runtime_error(error ? static_cast<const char*>(error->GetBufferPointer())
                                                  : "Shader compilation failed");
    return code;
}

ComPtr<ID3DBlob> vertex(UINT count) {
    std::string fields, values;
    for (UINT i = 0; i < count; ++i) {
        const auto n = std::to_string(i);
        fields += "float4 a" + n + ":TEXCOORD" + n + ";\n";
        values += "v.a" + n + " = float4(1,2,3,4) + " + n + ";\n";
    }
    // Unequal clip W catches shifts that incorrectly operate in clip units.
    return compile("struct V {" + fields + R"(
        float4 p:SV_Position; };
        V main(uint i:SV_VertexID) {
            V v;
            float2 xy = i == 0 ? float2(-.5,-.5) : (i == 1 ? float2(0,.5) : float2(.5,-.5));
            v.p = float4(xy,.5,1) * float(i+1);
    )" + values + "return v;}", "vs_5_0");
}

// Support exactly the layouts generated here. Check both sides of the
// linkage, including the filler semantics, against the reflected registers.
UINT positionRegister(ID3DBlob* code, bool input) {
    ComPtr<ID3D11ShaderReflection> reflection;
    expect(SUCCEEDED(D3DReflect(code->GetBufferPointer(), code->GetBufferSize(), IID_PPV_ARGS(&reflection))),
           "Could not reflect shader");
    D3D11_SHADER_DESC desc{};
    expect(SUCCEEDED(reflection->GetDesc(&desc)), "Missing descriptor");
    const UINT count = input ? desc.InputParameters : desc.OutputParameters;
    expect(count && count <= 11, "Unexpected signature size");
    for (UINT i = 0; i < count; ++i) {
        D3D11_SIGNATURE_PARAMETER_DESC p{};
        const auto hr = input ? reflection->GetInputParameterDesc(i, &p)
                              : reflection->GetOutputParameterDesc(i, &p);
        expect(SUCCEEDED(hr) && p.Register == i && p.Mask == 15 &&
               p.ComponentType == D3D_REGISTER_COMPONENT_FLOAT32, "Unexpected register or component type");
        if (p.SystemValueType == D3D_NAME_POSITION) {
            expect(i+1 == count && p.SemanticIndex == 0, "Position must be last in this fixture");
            return p.Register;
        }
        expect(p.SystemValueType == D3D_NAME_UNDEFINED && p.SemanticIndex == i &&
               _stricmp(p.SemanticName, "TEXCOORD") == 0, "Unexpected interpolant");
    }
    throw std::runtime_error("No position in reflected signature");
}

ComPtr<ID3DBlob> geometry(UINT reflectedSlot) {
    std::string fields, guards;
    for (UINT i = 0; i < reflectedSlot; ++i) {
        const auto n = std::to_string(i);
        fields += "float4 a" + n + ":TEXCOORD" + n + ";\n";
        guards += "if(any(tri[j].a" + n + " != float4(1,2,3,4) + " + n + ")) return;\n";
    }
    return compile("struct In {" + fields + R"(
        float4 p:SV_Position; };
        struct Out { float4 p:SV_Position; };
        cbuffer Eye : register(b0) { float4 offset; };
        [maxvertexcount(3)]
        void main(triangle In tri[3], inout TriangleStream<Out> stream) {
            [unroll] for(int j=0; j<3; ++j) {
    )" + guards + R"(
                Out v;
                v.p = tri[j].p;
                v.p.x += offset.x * v.p.w;
                stream.Append(v);
            }
        })", "gs_5_0");
}

struct Raster {
    unsigned count = 0;
    double x = 0, y = 0;
};

struct Device {
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Texture2D> color, readback;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11Buffer> params;

    Device() {
        expect(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
                  D3D11_SDK_VERSION, &gpu, nullptr, &ctx)), "WARP unavailable");
        D3D11_TEXTURE2D_DESC d{};
        d.Width = width; d.Height = height;
        d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_RENDER_TARGET;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        expect(SUCCEEDED(gpu->CreateTexture2D(&d, nullptr, &color)) &&
               SUCCEEDED(gpu->CreateRenderTargetView(color.Get(), nullptr, &target)), "Create render target");
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        expect(SUCCEEDED(gpu->CreateTexture2D(&d, nullptr, &readback)), "Create staging texture");
        D3D11_BUFFER_DESC b{};
        b.ByteWidth = 16;
        b.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        expect(SUCCEEDED(gpu->CreateBuffer(&b, nullptr, &params)), "Create eye constants");
        auto code = compile("float4 main():SV_Target {return 1;}", "ps_5_0");
        ComPtr<ID3D11PixelShader> ps;
        expect(SUCCEEDED(gpu->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &ps)),
               "Create pixel shader");
        const D3D11_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
        ctx->RSSetViewports(1, &viewport);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->GSSetConstantBuffers(0, 1, params.GetAddressOf());
        ctx->PSSetShader(ps.Get(), nullptr, 0);
    }

    Raster draw(ID3D11GeometryShader* gs, int pixels) {
        const float eye[4] = {2.f*pixels/width, 0, 0, 0}, black[4]{};
        ctx->UpdateSubresource(params.Get(), 0, nullptr, eye, 0, 0);
        ctx->GSSetShader(gs, nullptr, 0);
        ctx->ClearRenderTargetView(target.Get(), black);
        ctx->OMSetRenderTargets(1, target.GetAddressOf(), nullptr);
        ctx->Draw(3, 0);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ctx->CopyResource(readback.Get(), color.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        expect(SUCCEEDED(ctx->Map(readback.Get(), 0, D3D11_MAP_READ, 0, &map)), "Map rendered triangle");
        Raster result;
        for (UINT y = 0; y < height; ++y) {
            auto row = static_cast<const BYTE*>(map.pData) + y*map.RowPitch;
            for (UINT x = 0; x < width; ++x) if (row[4*x]) {
                ++result.count;
                result.x += x + .5;
                result.y += y + .5;
            }
        }
        ctx->Unmap(readback.Get(), 0);
        expect(result.count > 0, "Empty triangle");
        result.x /= result.count;
        result.y /= result.count;
        return result;
    }

    void run(UINT slot) {
        const auto vsCode = vertex(slot);
        const auto output = positionRegister(vsCode.Get(), false);
        const auto gsCode = geometry(output);
        const auto input = positionRegister(gsCode.Get(), true);
        expect(output == slot && input == output, "Position register mismatch");
        ComPtr<ID3D11VertexShader> vs;
        ComPtr<ID3D11GeometryShader> gs;
        expect(SUCCEEDED(gpu->CreateVertexShader(vsCode->GetBufferPointer(), vsCode->GetBufferSize(), nullptr, &vs))
            && SUCCEEDED(gpu->CreateGeometryShader(gsCode->GetBufferPointer(), gsCode->GetBufferSize(), nullptr, &gs)),
            "Create test shaders");
        ctx->VSSetShader(vs.Get(), nullptr, 0);
        const auto center = draw(nullptr, 0);
        const auto left = draw(gs.Get(), -shift), right = draw(gs.Get(), shift);
        std::printf("VS o%u -> GS v%u  center %.2f  left %.2f  right %.2f  delta %.2f  pixels %u\n",
                    output, input, center.x, left.x, right.x, right.x-left.x, center.count);
        expect(center.count == left.count && center.count == right.count &&
               std::abs(center.x - width*.5) < .01 &&
               std::abs(left.x - center.x + shift) < .01 && std::abs(right.x - center.x - shift) < .01 &&
               left.y == center.y && right.y == center.y, "Incorrect eye raster displacement");
    }
};
} // namespace

int main() try {
    Device device;
    for (UINT slot = 0; slot <= 10; ++slot) device.run(slot);
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "Linkage test failed: %s\n", e.what());
    return 1;
}
