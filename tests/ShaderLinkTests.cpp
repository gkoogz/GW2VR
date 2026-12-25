#include <d3d11.h>
#include <limits>
#include <array>
// Synthetic shader signatures only. No game, display or GPU is needed.
#include "ShaderLink.h"
#include <cstring>
#include <d3d11shader.h>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace {
using Blob = Microsoft::WRL::ComPtr<ID3DBlob>;

void expect(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

Blob compile(const std::string& source, const char* profile = "vs_5_0") {
    Blob code, error;
    if (FAILED(D3DCompile(source.data(), source.size(), nullptr, nullptr, nullptr, "main", profile,
                          D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &error)))
        throw std::runtime_error(error ? static_cast<const char*>(error->GetBufferPointer()) :
                                         "Could not compile a fixture");
    return code;
}

Blob stripped(const Blob& code) {
    Blob result;
    expect(SUCCEEDED(D3DStripShader(code->GetBufferPointer(), code->GetBufferSize(),
                                   D3DCOMPILER_STRIP_REFLECTION_DATA, &result)), "Strip reflection");
    return result;
}

// All fixture fields are written, including filler values that a shader
// compiler might otherwise optimize out of the signature.
Blob vertex(const std::string& fields) {
    return compile("struct V {" + fields + R"(
       };
       V main(float4 p : POSITION) {
           V v = (V)0;
           v.pos = p;
           return v;
       })");
}

bool matches(const Blob& vs, const Blob& gs) {
    std::string reason;
    const bool linked = vr::verifyShaderLink(vs->GetBufferPointer(), vs->GetBufferSize(),
                                             gs->GetBufferPointer(), gs->GetBufferSize(), &reason);
    expect(linked == reason.empty(), "Verification omitted a failure reason");
    return linked;
}

vr::ShaderLink build(const Blob& vs, UINT slot) {
    vr::ShaderLink link;
    std::string reason = "old error";
    if (!vr::buildShaderLink(vs->GetBufferPointer(), vs->GetBufferSize(), link, &reason))
        throw std::runtime_error("Unexpected compilation rejection: " + reason);
    expect(reason.empty() && link.bytecode && link.positionRegister == slot, "Incorrect reflected VS slot");
    expect(matches(vs, link.bytecode), "Generated GS failed verification");
    return link;
}

void reject(const Blob& vs, vr::ShaderLink previous) {
    std::string reason;
    expect(!vr::buildShaderLink(vs->GetBufferPointer(), vs->GetBufferSize(), previous, &reason),
           "Accepted unsupported VS");
    expect(!previous.bytecode && previous.positionRegister == ~0u && !reason.empty(),
           "Failed build retained a stale GS or omitted a reason");
}

Blob otherMatrix(const char* slot, const char* storage) {
    return compile(std::string("cbuffer Eye : register(") + slot + ") { " + storage + R"(
        float4x4 transform;
        };
        struct V { float4 p : SV_Position; };
        [maxvertexcount(3)]
        void main(triangle V v[3], inout TriangleStream<V> stream) {
            for (int i=0; i<3; ++i) {
                V r; r.p = mul(v[i].p, transform);
                stream.Append(r);
            }
        })", "gs_5_0");
}
} // namespace

// The sky comes from the game's finished picture. None of its triangles may be
// drawn again, wherever their corners lie, and nothing else may go missing.
void skyTriangles() {
    using Microsoft::WRL::ComPtr;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> c;
    expect(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&c)),"Test device");
    const auto vs=compile("float4 main(float4 p:POSITION):SV_Position{return p;}");
    vr::MaterialLinkCache links;
    vr::ShaderLink link;
    expect(links.get(vs->GetBufferPointer(),vs->GetBufferSize(),link,vr::MaterialLinkCache::Use::CurrentOnly),"Material link");
    ComPtr<ID3D11VertexShader> v;
    ComPtr<ID3D11GeometryShader> g;
    ComPtr<ID3D11InputLayout> layout;
    const D3D11_INPUT_ELEMENT_DESC field{"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0};
    expect(SUCCEEDED(device->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,&v)) &&
           SUCCEEDED(device->CreateGeometryShader(link.bytecode->GetBufferPointer(),link.bytecode->GetBufferSize(),nullptr,&g)) &&
           SUCCEEDED(device->CreateInputLayout(&field,1,vs->GetBufferPointer(),vs->GetBufferSize(),&layout)),"Sky test shaders");
    auto drawn=[&](std::array<std::array<float,4>,3> corners) {
        float eye[52]{};
        eye[0]=eye[5]=eye[10]=eye[15]=1;           // clipTransform
        eye[48]=1;eye[49]=2*std::numeric_limits<float>::epsilon(); // depthParams, as NativeStereo sets them for the sky
        D3D11_BUFFER_DESC d{sizeof(eye),D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER,0,0,0};
        D3D11_SUBRESOURCE_DATA data{eye,0,0};
        ComPtr<ID3D11Buffer> constants,vertices;
        expect(SUCCEEDED(device->CreateBuffer(&d,&data,&constants)),"Sky test constants");
        d.ByteWidth=sizeof(corners);d.BindFlags=D3D11_BIND_VERTEX_BUFFER;data.pSysMem=corners.data();
        expect(SUCCEEDED(device->CreateBuffer(&d,&data,&vertices)),"Sky test triangle");
        const UINT stride=16,offset=0;
        c->IASetInputLayout(layout.Get());
        c->IASetVertexBuffers(0,1,vertices.GetAddressOf(),&stride,&offset);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->VSSetShader(v.Get(),nullptr,0);
        c->GSSetShader(g.Get(),nullptr,0);
        c->GSSetConstantBuffers(0,1,constants.GetAddressOf());
        const D3D11_QUERY_DESC q{D3D11_QUERY_PIPELINE_STATISTICS,0};
        ComPtr<ID3D11Query> query;
        expect(SUCCEEDED(device->CreateQuery(&q,&query)),"Sky test query");
        c->Begin(query.Get());c->Draw(3,0);c->End(query.Get());
        D3D11_QUERY_DATA_PIPELINE_STATISTICS result{};
        while(c->GetData(query.Get(),&result,sizeof(result),0)==S_FALSE) {}
        return result.GSPrimitives;
    };
    auto distant=[](float x,float y,float w) {return std::array<float,4>{x,y,w,w};}; // z = w: on the far plane
    auto wall=[](float x,float y,float w) {return std::array<float,4>{x,y,w-.1f,w};};
    expect(drawn({distant(-1.f,0.f,900.f),distant(1,0,900),distant(0,1,900)})==0,"A sky triangle was drawn a second time");
    expect(drawn({distant(-900,0,900),distant(900,0,900),distant(0,900,-300)})==0,"Half a sky quad behind the camera was drawn a second time");
    expect(drawn({wall(-1,0,2),wall(1,0,3),wall(0,1,-5)})==1,"A wall beside the camera went missing");
    expect(drawn({wall(-1,0,20),wall(1,0,30),wall(0,1,25)})==1,"A wall went missing");
    std::puts("PASS: sky triangles stay out of the eyes, also when they reach behind the camera.");
}
int main() try {
    skyTriangles();
    vr::MaterialLinkCache cache;
    vr::ShaderLink aLink,bLink,cLink;
    auto get=[&](const Blob& vs,vr::ShaderLink& link) {
        return cache.get(vs->GetBufferPointer(),vs->GetBufferSize(),link);
    };
    expect(get(vertex("float4 pos : SV_Position;"),aLink) &&
           get(compile("float4 main(float4 p:POSITION):SV_Position{return p+1;}"),bLink) &&
           aLink.bytecode.Get()==bLink.bytecode.Get(),"Equivalent layouts recompiled");
    expect(get(vertex("float4 pos:SV_Position; float2 tex:TEXCOORD0;"),cLink) &&
           cLink.bytecode.Get()!=aLink.bytecode.Get(),"Different vertex outputs shared a material link");
    expect(!cache.get(nullptr,0,cLink) && !cLink.bytecode,"Invalid input reused a cached shader");
    const char* basic = "float4 main(float4 p:POSITION):SV_Position { return p; }";
    for (const auto profile : {"vs_4_0", "vs_4_1", "vs_5_0"}) {
        const auto vs = compile(basic, profile);
        build(vs, 0);
        build(stripped(vs), 0);
    }
    const auto plain = compile(basic);
    const auto first = build(plain, 0);
    const auto packed = vertex(R"(
        float2 uv : TEXCOORD0; float2 atlas : TEXCOORD1;
        float3 normal : NORMAL; float ao : TEXCOORD2;
        float4 pos : SV_Position;
        float3 tangent : TANGENT; float handedness : TEXCOORD3;
        float4 tint : COLOR0;
    )");
    const auto packedLink = build(packed, 2);
    {
        vr::MaterialLinkCache fresh;
        const auto duplicate=compile("float4 main(float4 p:POSITION):SV_Position{return p+1;}");
        const auto alternate=vertex("float4 pos:SV_Position; float2 tex:TEXCOORD0;");
        auto input=[](const Blob& v) {return vr::MaterialLinkCache::Source{v->GetBufferPointer(),v->GetBufferSize()};};
        const std::vector<vr::MaterialLinkCache::Source> sources{
            input(plain),input(packed),{},input(duplicate),input(alternate),input(plain)};
        expect(fresh.prepare(sources)==3 && fresh.prepare(sources)==0,"Duplicate or invalid warmup layouts");
        for(auto vs:{plain,packed,alternate}) {
            const auto s=input(vs);
            vr::ShaderLink serial,warm,reused;
            expect(vr::buildMaterialLink(s.data,s.size,serial) && fresh.get(s.data,s.size,warm) &&
                   fresh.get(s.data,s.size,reused) && reused.bytecode.Get()==warm.bytecode.Get() &&
                   warm.positionRegister==serial.positionRegister &&
                   warm.bytecode->GetBufferSize()==serial.bytecode->GetBufferSize() &&
                   !std::memcmp(warm.bytecode->GetBufferPointer(),serial.bytecode->GetBufferPointer(),
                               serial.bytecode->GetBufferSize()),"Warmup changed verified bytecode");
        }
        using Use=vr::MaterialLinkCache::Use;
        auto current=sources;
        for(auto& source:current) source.use=Use::CurrentOnly;
        expect(fresh.prepare(current)==3 && fresh.prepare(sources)==0 && fresh.prepare(current)==0,
               "Current and retained draws shared a material program");
        for(auto vs:{plain,packed,alternate}) {
            const auto s=input(vs);
            vr::ShaderLink history,live,again;
            vr::MaterialLinkCache serial;
            expect(fresh.get(s.data,s.size,live,Use::CurrentOnly) && fresh.get(s.data,s.size,history) &&
                   serial.get(s.data,s.size,again,Use::CurrentOnly) &&
                   live.positionRegister==history.positionRegister &&
                   live.bytecode->GetBufferSize()<history.bytecode->GetBufferSize() &&
                   again.bytecode->GetBufferSize()==live.bytecode->GetBufferSize() &&
                   !std::memcmp(live.bytecode->GetBufferPointer(),again.bytecode->GetBufferPointer(),
                                live.bytecode->GetBufferSize()),"Bad live material program");
        }
        expect(fresh.prepare({{}})==0 && fresh.prepare({})==0,"Bad layout entered warmup cache");
    }
    vr::PositionLinkCache positions;
    auto position=[&](const Blob& vs,vr::ShaderLink& link) {
        return positions.get(vs->GetBufferPointer(),vs->GetBufferSize(),link);
    };
    vr::ShaderLink simplePos,packedPos,repeat;
    expect(position(plain,simplePos) && position(packed,packedPos) &&
           simplePos.bytecode.Get()!=packedPos.bytecode.Get(),"Incompatible position links shared a shader");
    expect(position(stripped(packed),repeat) && packedPos.bytecode.Get()==repeat.bytecode.Get() &&
           matches(packed,repeat.bytecode),"Failed to reuse a verified packed position link");
    expect(get(packed,cLink) && cLink.bytecode.Get()!=repeat.bytecode.Get(),
           "Material and position links used the same program");
    expect(!positions.get(packed->GetBufferPointer(),packed->GetBufferSize()-1,repeat) && !repeat.bytecode,
           "A damaged input reused the last good geometry shader");
    expect(matches(stripped(packed), packedLink.bytecode), "Stripped packed layout did not match");
    const auto mixed = vertex(R"(
        uint4 joints : BLENDINDICES; float4 weights : BLENDWEIGHT;
        int4 tile : TEXCOORD4; float4 previous : POSITION;
        float4 pos : SV_Position; float3 axis : BINORMAL;
    )");
    build(stripped(mixed), 4);
    std::string fields;
    for (UINT slot = 0; slot <= 10; ++slot) {
        build(vertex(fields + "float4 pos:SV_Position;"), slot);
        const auto index = std::to_string(slot);
        fields += "float4 f" + index + ":TEXCOORD" + index + ";";
    }

    const auto uv = vertex("float4 uv:TEXCOORD0; float4 pos:SV_Position;");
    const auto link = build(uv, 1);
    for (const auto mismatch : {
            "float4 uv:TEXCOORD1; float4 pos:SV_Position;",
            "float4 uv:COLOR; float4 pos:SV_Position;",
            "uint4 uv:TEXCOORD0; float4 pos:SV_Position;",
            "float2 uv:TEXCOORD0; float4 pos:SV_Position;",
            "float4 pos:SV_Position; float4 uv:TEXCOORD0;"}) {
        expect(!matches(vertex(mismatch), link.bytecode), "Mismatched signature was accepted");
    }
    expect(!matches(plain, otherMatrix("b1", "row_major")), "Accepted GS b1");
    expect(!matches(plain, otherMatrix("b0", "column_major")), "Accepted transposed matrix layout");
    expect(!matches(plain, plain), "Accepted a VS as a GS");
    expect(!matches(plain, stripped(first.bytecode)), "Accepted unverifiable GS constants");
    reject(vertex("float4 pos:SV_Position; float clip:SV_ClipDistance;"), first);
    reject(vertex("float4 pos:SV_Position; float cull:SV_CullDistance;"), first);
    reject(vertex("float4 pos:SV_Position; float4 extra:CUSTOM_PAYLOAD;"), first);
    reject(vertex("float4 pos:TEXCOORD;"), first);
    reject(compile("float4 main():SV_Target {return 1;}", "ps_5_0"), first);
    vr::ShaderLink bad;
    expect(!vr::buildShaderLink(nullptr, 0, bad), "Accepted null bytecode");
    expect(!vr::buildShaderLink(plain->GetBufferPointer(), plain->GetBufferSize()-1, bad),
           "Accepted truncated bytecode");
    std::puts("PASS: packed and mixed VS layouts, stripped DXBC, slots 0-10, linkage and rejection cases.");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "ShaderLink tests failed: %s\n", e.what());
    return 1;
}
