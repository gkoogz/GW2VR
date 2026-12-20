// Two isolated WARP devices. The generated GS runs only on the second one.
// No borrowed contexts, state swaps, live shaders or captured application data.
#include "Observer.h"
#include "ShaderLink.h"
#include <d3d11.h>
#include <DirectXMath.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
using namespace DirectX;
using Microsoft::WRL::ComPtr;
constexpr UINT W=1000, H=600;
constexpr float nearM=.1f, farM=1000, units=40;
constexpr vr::Lens lens{1.2f,.72f};
constexpr UINT nearId=1, farId=2, post=3, ribbon=4, vane=5;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
ComPtr<ID3DBlob> compile(const char* text,const char* profile) {
    ComPtr<ID3DBlob> code, error;
    if (FAILED(D3DCompile(text,std::strlen(text),nullptr,nullptr,nullptr,"main",profile,
                          D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&error)))
        throw std::runtime_error(error ? static_cast<const char*>(error->GetBufferPointer()) : "Shader compile");
    return code;
}

// Authored in metres, +Z forward. Each draw reuses the same six-vertex
// buffer and joint constant. The recording owns copies of the input values.
struct Packet {
    XMFLOAT4 vertices[6]; // xyz and upper joint weight
    XMFLOAT4X4 joint;
    unsigned id;
};
using List=std::array<Packet,5>;
Packet quad(unsigned id,float x,float y,float z,float halfX,float halfY) {
    Packet p{};
    p.id=id;
    XMStoreFloat4x4(&p.joint,XMMatrixIdentity());
    for (int i=0;i<6;++i)
        p.vertices[i]={x+(i%2 ? halfX:-halfX),y+(1-i/2)*halfY,z,0};
    return p;
}

List author(unsigned frame) {
    auto cloth=quad(vane,1.20f,-.56f,3,.116f,.48f);
    // Blend identity with a rotating upper bone, plus an independent change
    // in tip width. A stale vertex buffer and a stale joint are both detectable.
    for (int i=0;i<6;++i) {
        cloth.vertices[i].w=1-(i/2)*.5f;
        if (i<2 && frame) cloth.vertices[i].x+=i ? .054f:-.054f;
    }
    XMStoreFloat4x4(&cloth.joint,XMMatrixTranslation(-1.2f,1.04f,-3)*
        XMMatrixRotationRollPitchYaw(.12f,.23f,frame ? .42f:-.34f)*XMMatrixTranslation(1.2f,-1.04f,3));
    // Draw the rear ribbon AFTER the opaque post. Only depth testing hides it.
    return {quad(nearId,-.50f,.32f,2,.08f,.08f),quad(farId,3.20f,1.28f,8,.32f,.32f),
            quad(post,0,0,2,.25f,.32f),quad(ribbon,-.952f,0,8,.032f,.50f),cloth};
}

XMFLOAT4X4 originalView() {
    XMFLOAT4X4 m;
    XMStoreFloat4x4(&m,XMMatrixScaling(units,units,units)*
        XMMatrixPerspectiveLH(2*lens.tanX*nearM*units,2*lens.tanY*nearM*units,nearM*units,farM*units));
    return m;
}

// Independent direct world-to-eye render. No source projection, Observer
// matrix or geometry shader participates in this reference calculation.
XMFLOAT4X4 reference(const vr::Eye& e) {
    const auto* p=e.position;
    const auto* q=e.orientation;
    auto orientation=XMMatrixRotationQuaternion(XMVectorSet(q[0],q[1],q[2],q[3]));
    auto projection=XMMatrixPerspectiveOffCenterRH(e.left*nearM,e.right*nearM,
        e.down*nearM,e.up*nearM,nearM,farM);
    XMFLOAT4X4 result;
    XMStoreFloat4x4(&result,XMMatrixScaling(1,1,-1)*XMMatrixTranslation(-p[0],-p[1],-p[2])*
        XMMatrixTranspose(orientation)*projection);
    return result;
}

struct Image {
    std::vector<float> id, depth;
    struct Region { double x=0, y=0, metres=0; unsigned count=0; };
    Region measure(unsigned marker) const {
        Region hit;
        for (unsigned i=0;i<W*H;++i) if (id[i]==float(marker)) {
            hit.x+=i%W+.5;
            hit.y+=i/W+.5;
            hit.metres+=double(nearM)*farM/(farM-double(depth[i])*(farM-nearM));
            ++hit.count;
        }
        if (hit.count) { hit.x/=hit.count; hit.y/=hit.count; hit.metres/=hit.count; }
        return hit;
    }
};

constexpr char vertexCode[]=R"(
    cbuffer View : register(b0) { row_major float4x4 worldToClip; };
    cbuffer Pose : register(b1) { row_major float4x4 joint; };
    struct V {
        float4 a:TEXCOORD0; float4 b:TEXCOORD1;
        float4 c:TEXCOORD2; float4 d:TEXCOORD3;
        float4 clip:SV_Position;
    };
    V main(float4 data : POSITION) {
        float4 p=float4(data.xyz,1);
        V o;
        o.a=p; o.b=mul(p,joint); o.c=data; o.d=lerp(p,o.b,data.w);
        o.clip=mul(o.d,worldToClip);
        return o;
    }
)";
constexpr char pixelCode[]=R"(
    cbuffer Tag : register(b0) { float4 tag; };
    float main():SV_Target { return tag.x; }
)";

struct Device {
    using Buffer=ComPtr<ID3D11Buffer>;
    using Texture=ComPtr<ID3D11Texture2D>;
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11GeometryShader> gs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11RenderTargetView> rt;
    ComPtr<ID3D11DepthStencilView> ds;
    Texture color,depth,readColor,readDepth;
    Buffer vb,ib,camera,joint,transform,tag;

    Buffer buffer(UINT bind,UINT bytes) {
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=bytes;
        d.BindFlags=bind;
        Buffer b;
        require(SUCCEEDED(gpu->CreateBuffer(&d,nullptr,&b)),"Create replay buffer");
        return b;
    }
    Texture texture(DXGI_FORMAT format,UINT bind) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=W; d.Height=H;
        d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=format;
        d.BindFlags=bind;
        if (!bind) { d.Usage=D3D11_USAGE_STAGING; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ; }
        Texture tex;
        require(SUCCEEDED(gpu->CreateTexture2D(&d,nullptr,&tex)),"Create replay image");
        return tex;
    }

    Device(ID3DBlob* v,ID3DBlob* p,ID3DBlob* g=nullptr) {
        require(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,
            D3D11_CREATE_DEVICE_SINGLETHREADED,nullptr,0,D3D11_SDK_VERSION,&gpu,nullptr,&ctx)),
            "Create isolated WARP device");
        require(SUCCEEDED(gpu->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs)) &&
                SUCCEEDED(gpu->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&ps)),
                "Create synthetic scene shaders");
        if (g) require(SUCCEEDED(gpu->CreateGeometryShader(g->GetBufferPointer(),
            g->GetBufferSize(),nullptr,&gs)),"Create generated GS");
        constexpr D3D11_INPUT_ELEMENT_DESC element{"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,
            0,0,D3D11_INPUT_PER_VERTEX_DATA,0};
        require(SUCCEEDED(gpu->CreateInputLayout(&element,1,v->GetBufferPointer(),v->GetBufferSize(),
                &layout)),"Create vertex layout");

        color=texture(DXGI_FORMAT_R32_FLOAT,D3D11_BIND_RENDER_TARGET);
        depth=texture(DXGI_FORMAT_R32_TYPELESS,D3D11_BIND_DEPTH_STENCIL);
        readColor=texture(DXGI_FORMAT_R32_FLOAT,0);
        readDepth=texture(DXGI_FORMAT_R32_TYPELESS,0);
        D3D11_DEPTH_STENCIL_VIEW_DESC depthDesc{};
        depthDesc.Format=DXGI_FORMAT_D32_FLOAT;
        depthDesc.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
        require(SUCCEEDED(gpu->CreateRenderTargetView(color.Get(),nullptr,&rt)) &&
                SUCCEEDED(gpu->CreateDepthStencilView(depth.Get(),&depthDesc,&ds)),"Create ID and depth views");
        static constexpr uint16_t indices[]{0,1,2,1,3,2,2,3,4,3,5,4};
        vb=buffer(D3D11_BIND_VERTEX_BUFFER,sizeof(Packet::vertices));
        ib=buffer(D3D11_BIND_INDEX_BUFFER,sizeof(indices));
        ctx->UpdateSubresource(ib.Get(),0,nullptr,indices,0,0);
        camera=buffer(D3D11_BIND_CONSTANT_BUFFER,64);
        joint=buffer(D3D11_BIND_CONSTANT_BUFFER,64);
        transform=buffer(D3D11_BIND_CONSTANT_BUFFER,64);
        tag=buffer(D3D11_BIND_CONSTANT_BUFFER,16);
        const UINT stride=sizeof(XMFLOAT4), offset=0;
        ctx->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
        ctx->IASetIndexBuffer(ib.Get(),DXGI_FORMAT_R16_UINT,0);
        ctx->IASetInputLayout(layout.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs.Get(),nullptr,0);
        ctx->VSSetConstantBuffers(0,1,camera.GetAddressOf());
        ctx->VSSetConstantBuffers(1,1,joint.GetAddressOf());
        ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->PSSetConstantBuffers(0,1,tag.GetAddressOf());
        const D3D11_VIEWPORT view{0,0,float(W),float(H),0,1};
        ctx->RSSetViewports(1,&view);
        ctx->OMSetRenderTargets(1,rt.GetAddressOf(),ds.Get());
    }
    void draw(const List& packets,const XMFLOAT4X4& view,const float* eye=nullptr,List* record=nullptr) {
        const float clear[4]{};
        ctx->ClearRenderTargetView(rt.Get(),clear);
        ctx->ClearDepthStencilView(ds.Get(),D3D11_CLEAR_DEPTH,1,0);
        ctx->UpdateSubresource(camera.Get(),0,nullptr,&view,0,0);
        if (eye) {
            require(gs!=nullptr,"Missing generated geometry shader");
            ctx->UpdateSubresource(transform.Get(),0,nullptr,eye,0,0);
        }
        ctx->GSSetShader(eye ? gs.Get():nullptr,nullptr,0);
        ID3D11Buffer* b=eye ? transform.Get():nullptr;
        ctx->GSSetConstantBuffers(0,1,&b);
        for (size_t i=0;i<packets.size();++i) {
            const auto& packet=packets[i];
            if (!packet.id) continue; // negative control for a draw culled before capture
            if (record) (*record)[i]=packet;
            const float marker[]{float(packet.id),0,0,0};
            ctx->UpdateSubresource(vb.Get(),0,nullptr,packet.vertices,0,0);
            ctx->UpdateSubresource(joint.Get(),0,nullptr,&packet.joint,0,0);
            ctx->UpdateSubresource(tag.Get(),0,nullptr,marker,0,0);
            ctx->DrawIndexed(12,0,0);
        }
    }

    std::vector<float> read(const Texture& src,const Texture& staging) {
        ctx->CopyResource(staging.Get(),src.Get());
        std::vector<float> values(W*H);
        D3D11_MAPPED_SUBRESOURCE map{};
        require(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&map)),"Read synthetic output");
        for (unsigned y=0;y<H;++y)
            std::memcpy(&values[y*W],static_cast<const BYTE*>(map.pData)+y*map.RowPitch,W*sizeof(float));
        ctx->Unmap(staging.Get(),0);
        return values;
    }
    Image image() { return {read(color,readColor),read(depth,readDepth)}; }

    void unchanged(const Image& original) {
        ComPtr<ID3D11RenderTargetView> out;
        ComPtr<ID3D11DepthStencilView> z;
        ComPtr<ID3D11VertexShader> vertex;
        ComPtr<ID3D11GeometryShader> geometry;
        ComPtr<ID3D11PixelShader> pixel;
        ComPtr<ID3D11InputLayout> input;
        D3D11_PRIMITIVE_TOPOLOGY topology{};
        D3D11_VIEWPORT viewport{};
        UINT views=1;
        Buffer stream,index,v0,v1,p0,g0;
        UINT stride=0, offset=0, start=0;
        DXGI_FORMAT fmt{};
        ctx->OMGetRenderTargets(1,&out,&z);
        ctx->VSGetShader(&vertex,nullptr,nullptr);
        ctx->GSGetShader(&geometry,nullptr,nullptr);
        ctx->PSGetShader(&pixel,nullptr,nullptr);
        ctx->VSGetConstantBuffers(0,1,&v0);
        ctx->VSGetConstantBuffers(1,1,&v1);
        ctx->GSGetConstantBuffers(0,1,&g0);
        ctx->PSGetConstantBuffers(0,1,&p0);
        ctx->IAGetPrimitiveTopology(&topology);
        ctx->IAGetInputLayout(&input);
        ctx->RSGetViewports(&views,&viewport);
        ctx->IAGetVertexBuffers(0,1,&stream,&stride,&offset);
        ctx->IAGetIndexBuffer(&index,&fmt,&start);
        require(out.Get()==rt.Get() && z.Get()==ds.Get() && vertex.Get()==vs.Get() &&
                !geometry && !g0 && pixel.Get()==ps.Get() && v0.Get()==camera.Get() && v1.Get()==joint.Get() &&
                p0.Get()==tag.Get() && stream.Get()==vb.Get() && index.Get()==ib.Get() &&
                input.Get()==layout.Get() && topology==D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST &&
                views==1 && viewport.Width==W && viewport.Height==H &&
                stride==16 && offset==0 && start==0 && fmt==DXGI_FORMAT_R16_UINT,"Source binding changed");
        auto after=image();
        require(after.id==original.id && after.depth==original.depth,"Source ID or depth changed");
    }
};

struct Pose {
    const char* name;
    float yaw,pitch,roll, x,y,z;
    bool asymmetric;

    vr::Eye eye(bool left) const {
        vr::Eye e{};
        auto q=XMQuaternionRotationRollPitchYaw(XMConvertToRadians(pitch),XMConvertToRadians(yaw),
                                               XMConvertToRadians(roll));
        XMFLOAT4 rotation;
        XMStoreFloat4(&rotation,q);
        std::memcpy(e.orientation,&rotation,sizeof(rotation));
        // Rotate the interpupillary baseline with the head, then translate.
        XMFLOAT3 position;
        XMStoreFloat3(&position,XMVectorSet(x,y,z,0)+
            XMVector3Rotate(XMVectorSet(left ? -.032f:.032f,0,0,0),q));
        std::memcpy(e.position,&position,sizeof(position));
        const float shift=asymmetric ? (left ? .020f:-.034f) : 0;
        e.left=-1+shift; e.right=1+shift;
        e.down=asymmetric ? -.62f:-.60f;
        e.up=asymmetric ? .58f:.60f;
        return e;
    }
};

struct Match {
    unsigned maxChanged=0;
    float maxDepth=0;
    void compare(const Image& replay,const Image& fresh) {
        unsigned changed=0, matched=0;
        for (unsigned i=0;i<W*H;++i) {
            if (replay.id[i]!=fresh.id[i]) { ++changed; continue; }
            if (!fresh.id[i]) continue;
            ++matched;
            const float diff=std::abs(replay.depth[i]-fresh.depth[i]);
            require(diff<.000005f,"Replay depth diverged from direct eye render");
            maxDepth=std::max(maxDepth,diff);
        }
        require(matched>500,"Turn comparison lacks visible geometry");
        require(changed<=8,"Replay silhouette diverged from direct eye render");
        maxChanged=std::max(maxChanged,changed);
    }
};

void disparity(const Image& left,const Image& right,const Pose& pose) {
    const double principalDelta=500*(pose.eye(false).left-pose.eye(true).left);
    for (unsigned id : {nearId,farId}) {
        const auto l=left.measure(id), r=right.measure(id);
        const double depth=id==nearId ? 2:8;
        require(l.count==1600 && r.count==1600,"Calibration marker coverage");
        require(std::abs(l.metres-depth)<.001 && std::abs(r.metres-depth)<.001,"Metric depth");
        const double pixels=l.x-r.x-principalDelta;
        require(std::abs(pixels-500*.064/depth)<.01 && l.y==r.y,"Calibration disparity");
        std::printf("%s %.0f m | raw L-R %.2f px | optical-center corrected %.2f px\n",
                    pose.name,depth,l.x-r.x,pixels);
    }
}

void run() {
    auto vs=compile(vertexCode,"vs_5_0"), ps=compile(pixelCode,"ps_5_0");
    vr::ShaderLink link;
    std::string why;
    if (!vr::buildShaderLink(vs->GetBufferPointer(),vs->GetBufferSize(),link,&why))
        throw std::runtime_error(why);
    require(link.positionRegister==4,"Expected SV_Position after four interpolants");
    Device source(vs.Get(),ps.Get());
    Device privateGpu(vs.Get(),ps.Get(),link.bytecode.Get());
    require(source.gpu.Get()!=privateGpu.gpu.Get(),"Device isolation");
    const auto src=vr::ClipSource::perspective(lens,units,nearM*units,farM*units);
    const auto original=originalView();
    List capture[2];
    // Finish both source frames first. All dynamic GPU inputs now contain
    // the last draw of the last frame, so a retained handle cannot pass.
    for (unsigned i=0;i<2;++i) source.draw(author(i),original,nullptr,&capture[i]);
    const Image untouched=source.image();
    require(!untouched.measure(ribbon).count && untouched.id[300*W+451]==post,"Source occlusion");
    const Pose poses[]{
        {"Center",0,0,0,0,0,0,false},
        {"Asymmetric",0,0,0,0,0,0,true},
        {"Right turn",-24,0,0,0,0,0,true},
        {"Lean and tilt",13,-6,8,.15f,.035f,-.09f,true},
        {"Large turn",-45,3,-4,-.085f,.05f,.08f,true}
    };
    Match match;
    double firstX=0;
    for (unsigned frame=0;frame<2;++frame) {
        for (const auto& pose : poses) {
            Image pair[2];
            for (int eyeIndex=0;eyeIndex<2;++eyeIndex) {
                const auto eye=pose.eye(eyeIndex==0);
                float matrix[16];
                require(vr::eyeClipMatrix(src,eye,matrix),"Compute eye transform");
                privateGpu.draw(capture[frame],original,matrix);
                pair[eyeIndex]=privateGpu.image();
                privateGpu.draw(author(frame),reference(eye));
                match.compare(pair[eyeIndex],privateGpu.image());
            }
            if (pose.yaw==0) disparity(pair[0],pair[1],pose);
            if (!pose.asymmetric) {
                auto left=pair[0].measure(ribbon), right=pair[1].measure(ribbon);
                require(left.count>170 && !right.count && std::abs(left.metres-8)<.001,
                        "Missing disoccluded geometry or wrong occlusion");
                auto animated=pair[0].measure(vane);
                require(animated.count>2000,"Missing animated geometry");
                if (!frame) firstX=animated.x;
                else require(std::abs(animated.x-firstX)>20,"Stale bone transform");
                std::printf("Frame %u | ribbon L/R %u/%u pixels | vane x %.2f px\n",
                    frame,left.count,right.count,animated.x);
            }
            source.unchanged(untouched);
        }
    }
    std::printf("20 fresh/replay comparisons | max ID differences %u pixels | max depth error %.9g\n",
                match.maxChanged,match.maxDepth);

    // Negative controls. A valid matrix alone cannot recover stale animation
    // inputs or an entire missing draw. Compare against the same reference eye.
    const auto eye=poses[0].eye(true);
    float matrix[16];
    require(vr::eyeClipMatrix(src,eye,matrix),"Control eye transform");
    privateGpu.draw(author(1),reference(eye));
    const auto baseline=privateGpu.image();
    auto differences=[&](const List& altered) {
        privateGpu.draw(altered,original,matrix);
        const auto rendered=privateGpu.image();
        unsigned changed=0;
        for (unsigned i=0;i<W*H;++i) if (baseline.id[i]!=rendered.id[i]) ++changed;
        return changed;
    };
    List bad=capture[1];
    bad.back().joint=capture[0].back().joint;
    const unsigned staleJoint=differences(bad);
    bad=capture[1];
    std::memcpy(bad.back().vertices,capture[0].back().vertices,sizeof(Packet::vertices));
    const unsigned staleStream=differences(bad);
    bad=capture[1];
    bad[ribbon-1].id=0;
    const unsigned missing=differences(bad);
    require(staleJoint>1000 && staleStream>100 && missing==baseline.measure(ribbon).count,
            "Stale input or missing draw escaped detection");
    std::printf("Negative controls | stale joint %u, stale stream %u, omitted ribbon %u pixels\n",
                staleJoint,staleStream,missing);
    source.unchanged(untouched);
    require(source.gpu->GetDeviceRemovedReason()==S_OK && privateGpu.gpu->GetDeviceRemovedReason()==S_OK,
            "WARP device lost");
}
} // namespace

int main() try {
    run();
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr,"Stereo replay failed. %s\n",e.what());
    return 1;
}

