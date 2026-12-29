#pragma once
#include "DrawBatch.h"
#include <DirectXMath.h>
#include <stdexcept>

// Synthetic stepped panels for both the WARP capture tests and the full
// hardware capture / XR transition test. No game or desktop window.
namespace drawfixture {
using namespace DirectX;
using Microsoft::WRL::ComPtr;
constexpr UINT width = 320, height = 240;
constexpr float aspect = float(width)/height, farZ = 100;
constexpr UINT stride = sizeof(XMFLOAT3);
constexpr UINT fixtureCount = 2*6*6; // six quads per depth, two depths in each draw
constexpr D3D11_INPUT_ELEMENT_DESC element{
    "POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0
};

inline void expect(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
inline ComPtr<ID3DBlob> compile(const char* source, const char* profile) {
    ComPtr<ID3DBlob> code, error;
    if (FAILED(D3DCompile(source, std::strlen(source), nullptr, nullptr, nullptr, "main", profile,
                          D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &error)))
        throw std::runtime_error(error ? static_cast<const char*>(error->GetBufferPointer()) :
                                        "fixture shader compile");
    return code;
}

struct Fixture {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3DBlob> code;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> vertices, indices, constants;
    ComPtr<ID3D11ShaderResourceView> depth;
    ComPtr<ID3D11RenderTargetView> target;
    good_render::Camera camera{};
    good_render::Moment moment{};

    ComPtr<ID3D11Buffer> buffer(UINT bind, UINT size, const void* bytes) {
        D3D11_BUFFER_DESC d{};
        d.ByteWidth = size;
        d.BindFlags = bind;
        const D3D11_SUBRESOURCE_DATA initial{bytes,0,0};
        ComPtr<ID3D11Buffer> result;
        expect(SUCCEEDED(device->CreateBuffer(&d,&initial,&result)), "fixture buffer");
        return result;
    }

    explicit Fixture(ID3D11Device* source=nullptr) {
        if(source) {
            device=source;
            device->GetImmediateContext(&ctx);
        } else expect(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
            D3D11_SDK_VERSION,&device,nullptr,&ctx)), "fixture WARP device");
        code = compile("cbuffer View : register(b0) { row_major float4x4 projection; };"
            "float4 main(float3 p : POSITION) : SV_Position { return mul(float4(p,1),projection); }",
            "vs_5_0");
        auto pixel = compile("float main(float4 p : SV_Position) : SV_Target { return p.y < 120 ? .02 : .03; }", "ps_5_0");
        expect(SUCCEEDED(device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&vs)) &&
               SUCCEEDED(device->CreatePixelShader(pixel->GetBufferPointer(),pixel->GetBufferSize(),nullptr,&ps)) &&
               SUCCEEDED(device->CreateInputLayout(&element,1,code->GetBufferPointer(),code->GetBufferSize(),&layout)),
               "fixture shaders and layout");

        // The upper panels are 2 m deep, the lower panels 3 m. The rendered
        // R32_FLOAT target contains their normalized linear depth, 0.02/0.03.
        // Pad the input to exercise byte offsets, first index and base vertex.
        std::vector<XMFLOAT3> v(3);
        std::vector<uint16_t> i(4);
        for (float side : {-1.f,1.f}) for (float z : {2.f,3.f}) {
            for (int j = 0; j < 6; ++j) {
                const float x = side*.48f + (j%3-1)*.24f;
                const float y = (z == 2 ? .44f : -.44f) + (j/3-.5f)*.32f;
                const auto base = uint16_t(v.size()-2);
                for (int k = 0; k < 4; ++k)
                    v.emplace_back((x + (k%2 ? .1f : -.1f))*aspect*z,
                                   (y + (k/2 ? -.13f : .13f))*z, z);
                for (int k : {0,1,2,2,1,3}) i.push_back(uint16_t(base+k));
            }
        }
        expect(i.size() == 4+2*fixtureCount, "fixture index count");
        vertices = buffer(D3D11_BIND_VERTEX_BUFFER, UINT(v.size()*stride), v.data());
        indices = buffer(D3D11_BIND_INDEX_BUFFER, UINT(i.size()*sizeof(uint16_t)), i.data());
        XMFLOAT4X4 projection;
        XMStoreFloat4x4(&projection,XMMatrixPerspectiveFovLH(XM_PIDIV2,aspect,.1f,farZ));
        constants = buffer(D3D11_BIND_CONSTANT_BUFFER,sizeof(projection),&projection);

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = width; desc.Height = height;
        desc.Format = DXGI_FORMAT_R32_FLOAT;
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> surface;
        expect(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&surface)) &&
               SUCCEEDED(device->CreateShaderResourceView(surface.Get(),nullptr,&depth)) &&
               SUCCEEDED(device->CreateRenderTargetView(surface.Get(),nullptr,&target)), "fixture depth target");
        const float clear[4]{1,1,1,1};
        ctx->ClearRenderTargetView(target.Get(),clear);
        ctx->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
        const D3D11_VIEWPORT viewport{0,0,float(width),float(height),0,1};
        ctx->RSSetViewports(1,&viewport);
        ctx->IASetInputLayout(layout.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetVertexBuffers(0,1,vertices.GetAddressOf(),&stride,&stride);
        ctx->IASetIndexBuffer(indices.Get(),DXGI_FORMAT_R16_UINT,2);
        ctx->VSSetShader(vs.Get(),nullptr,0);
        ctx->VSSetConstantBuffers(0,1,constants.GetAddressOf());
        ctx->PSSetShader(ps.Get(),nullptr,0);

        camera.fov = XM_PIDIV2; camera.aspect = aspect;
        camera.front[2] = camera.up[1] = 1;
        moment.moment = good_render::MOMENT_AFTER_OPAQUE;
        moment.context = ctx.Get(); moment.camera = &camera;
        moment.width = width; moment.height = height; moment.z_far = farZ;
        moment.linear_depth = depth.Get();
    }

    void unchanged() const {
        ComPtr<ID3D11VertexShader> vertex;
        ComPtr<ID3D11PixelShader> pixel;
        ComPtr<ID3D11GeometryShader> geometry;
        ComPtr<ID3D11InputLayout> input;
        ComPtr<ID3D11Buffer> vb, ib, cb;
        ComPtr<ID3D11RenderTargetView> rt;
        UINT step{}, vo{}, io{}, views = 1;
        DXGI_FORMAT format{};
        D3D11_VIEWPORT viewport{};
        D3D11_PRIMITIVE_TOPOLOGY topology{};
        ctx->VSGetShader(&vertex,nullptr,nullptr);
        ctx->PSGetShader(&pixel,nullptr,nullptr);
        ctx->GSGetShader(&geometry,nullptr,nullptr);
        ctx->VSGetConstantBuffers(0,1,&cb);
        ctx->IAGetInputLayout(&input);
        ctx->IAGetPrimitiveTopology(&topology);
        ctx->IAGetVertexBuffers(0,1,&vb,&step,&vo);
        ctx->IAGetIndexBuffer(&ib,&format,&io);
        ctx->RSGetViewports(&views,&viewport);
        ctx->OMGetRenderTargets(1,&rt,nullptr);
        expect(vertex == vs && pixel == ps && !geometry && cb == constants, "changed source shader state");
        expect(input == layout && topology == D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST &&
               vb == vertices && step == stride && vo == stride && ib == indices &&
               format == DXGI_FORMAT_R16_UINT && io == 2, "changed source input state");
        expect(rt == target && views == 1 && viewport.Width == width && viewport.Height == height &&
               viewport.TopLeftX == 0 && viewport.TopLeftY == 0 && viewport.MinDepth == 0 &&
               viewport.MaxDepth == 1, "changed source output state");
    }

    template<class Receiver> void registerInputs(Receiver& batch) const {
        batch.program(vs.Get(),code->GetBufferPointer(),code->GetBufferSize());
        batch.layout(layout.Get(),&element,1);
    }

    void waitHost() const {
        // The test host may explicitly wait. DrawBatch itself only polls.
        D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
        ComPtr<ID3D11Query> done;
        expect(SUCCEEDED(device->CreateQuery(&q,&done)), "host event query");
        ctx->End(done.Get());
        ctx->Flush();
        const auto start = GetTickCount64();
        HRESULT status;
        while ((status = ctx->GetData(done.Get(),nullptr,0,0)) == S_FALSE) {
            expect(GetTickCount64()-start < 5000, "host event timed out");
            Sleep(1);
        }
        expect(status == S_OK, "host event failed");
    }
    std::string complete(vr::DrawBatch& batch) const {
        batch.opaque(moment);
        batch.post(ctx.Get());
        unchanged();
        waitHost();
        for (int i = 0; i < 3; ++i) batch.post(ctx.Get());
        auto report = batch.finish(); // joins the worker
        unchanged();
        std::puts(report.c_str());
        return report;
    }
};
} // namespace drawfixture
