#include "Project.h"
#include "Theater.h"
#include <d3dcompiler.h>
#include <cmath>
#include <stdexcept>
#include <string>

namespace vr {
Lens Lens::perspective(float vfov, float aspect) {
    if (!std::isfinite(vfov) || !std::isfinite(aspect) || vfov <= 0.01f || vfov >= 3.13f ||
        aspect <= 0.05f || aspect > 16.f) return {};
    const float y = std::tan(vfov * .5f);
    return {y * aspect, y};
}

// Estimate what proportion of pixels have a source ray before translation,
// occlusion, edge fading and lens correction. No GPU readback in the hot path.
float rotationCoverage(const Eye& eye, Lens lens) {
    if (!lens.valid()) return 0;
    const auto* q = eye.orientation;
    const float x=q[0], y=q[1], z=q[2], w=q[3];
    constexpr int n = 32;
    int visible = 0;
    for (int j=0; j<n; ++j) for (int i=0; i<n; ++i) {
        float u = eye.left + (eye.right-eye.left) * ((i+.5f) / n);
        float v = eye.down + (eye.up-eye.down) * ((j+.5f) / n);
        float a = (1-2*y*y-2*z*z)*u + 2*(x*y-z*w)*v - 2*(x*z+y*w);
        float b = 2*(x*y+z*w)*u + (1-2*x*x-2*z*z)*v - 2*(y*z-x*w);
        float d = -2*(x*z-y*w)*u - 2*(y*z+x*w)*v + (1-2*x*x-2*y*y);
        visible += d>0 && std::abs(a) <= d*lens.tanX && std::abs(b) <= d*lens.tanY;
    }
    return float(visible) / (n*n);
}
namespace {
struct Constants {
    float q[4], origin[3], farPlane;
    float left, right, down, up;
    float tanX, tanY, width, height;
    float cursorX, cursorY, hud, aspect;
    float history, inverseScale, screenDistance, pointerPhase;
    float center[3], pad;
    float edge[4];
};
static_assert(sizeof(Constants) == 128);

constexpr char source[] =
#include "Wedge.hlsli"
R"hlsl(
cbuffer Params : register(b0) {
    float4 q;
    float3 origin; float zFar;
    float4 angles;
    float2 lens, targetSize;
    float2 cursor; float hud, aspect;
    float history, inverseScale, screenDistance, pointerPhase;
    float3 center; float pad;
    float4 pulse;
};
Texture2D<float4> world : register(t0);
Texture2D<float> linearZ : register(t1);
Texture2D<float4> finalImage : register(t2);
SamplerState smoothSampler : register(s0);
SamplerState sharpSampler : register(s1);

float4 vs(uint id : SV_VertexID) : SV_Position {
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2,-2) + float2(-1,1), 0, 1);
}
float3 linearRGB(float3 c) {
    return lerp(c / 12.92, pow((c + .055) / 1.055, 2.4), step(.04045, c));
}
float fade(float2 uv) {
    float2 e = min(uv, 1-uv);
    return smoothstep(0, .036, min(e.x, e.y));
}
float4 ps(float4 pos : SV_Position) : SV_Target {
    float2 pixel = pos.xy / targetSize;
    float3 local = float3(lerp(angles.x, angles.y, pixel.x), lerp(angles.w, angles.z, pixel.y), -1);
    float3 ray = local + 2*cross(q.xyz, cross(q.xyz, local) + q.w * local);
    // XR forward is -Z. Good Render stores positive view depth in metres / zFar.
    float3 outside = float3(.002,.003,.005);
    if (ray.z >= -.0001) return float4(outside*(1-history),1-history);
    float2 slope = ray.xy / -ray.z;
    float2 map = float2(.5,-.5) / lens;
    float2 base = .5 + slope * map;
    float2 offset = (origin.xy + slope * origin.z) * map;
    float2 delta = offset * inverseScale;
    bool theater = screenDistance>0;
    float2 ui = base + offset / (theater ? screenDistance : 2);
    // Both eyes see the same physical aperture. The HUD lies on that
    // plane. World samples retain their own depth-dependent disparity.
    if (theater) {
        if(any(ui<0) || any(ui>=1)) return float4(outside,1);
        // Translate both eyes together across the physical screen.
        // Only their difference should separate the near and far layers.
        // Otherwise a lean makes the scene slide out from under its HUD.
        float3 baseline=origin-center;
        float2 stereo=(baseline.xy+slope*baseline.z)*map;
        base=ui-stereo/screenDistance;
        delta=stereo*inverseScale;
    }
    // Project an eye ray into the source camera. For the plane Z=-d,
    // uv(d) = base + delta/d. Iteratively solve using source view depth.
    float weight = theater ? 1 : fade(base);
    if (weight <= 0) return float4(outside*(1-history),1-history);
    float current = weight;
    // At a silhouette the unshifted background and the projected foreground
    // can both be valid roots. Seed the solver from the closest surface found
    // along the epipolar line, then validate it against its own view depth.
    float nearest = linearZ.SampleLevel(sharpSampler, base, 0);
    nearest = min(nearest, linearZ.SampleLevel(sharpSampler, base + delta*.25, 0));
    nearest = min(nearest, linearZ.SampleLevel(sharpSampler, base + delta*.5, 0));
    nearest = min(nearest, linearZ.SampleLevel(sharpSampler, base + delta, 0));
    float2 uv = base + delta / max(nearest*zFar,.08);
    [unroll] for (int i=0; i<3; ++i) {
        float z = linearZ.SampleLevel(sharpSampler, uv, 0) * zFar;
        float2 next = base + delta / max(z,.08);
        if (i == 2) {
            // When a ray oscillates across an occlusion edge, the source
            // has a hole here. Borrow the farther sample rather than
            // widening the nearby silhouette into the newly visible strip.
            float residual = length(next-uv);
            float nextDepth = linearZ.SampleLevel(sharpSampler,next,0) * zFar;
            if (nextDepth < z*.9 && residual > .0005) next = uv;
            weight *= 1 - smoothstep(.006,.030,residual);
            if (z < .08 || z + origin.z <= .01) weight = 0;
        }
        uv = next;
    }
    if (!theater) weight *= fade(uv);
    float3 rgb = linearRGB(world.SampleLevel(smoothSampler, uv, 0).rgb);
    float3 backing = theater ? linearRGB(world.SampleLevel(smoothSampler,ui,0).rgb) : outside;
    float3 combined = lerp(backing, rgb, weight);

    // A fixed plane two metres ahead in the game's forward direction. The
    // difference mask approximates HUD coverage. No world texture is shifted
    // into the missing periphery by clamping its samples to the screen edge.
    if (hud > 0) {
        float3 flat = finalImage.SampleLevel(smoothSampler, ui, 0).rgb;
        float3 diff = abs(flat - world.SampleLevel(smoothSampler, ui, 0).rgb);
        float alpha = smoothstep(.015, .075, max(max(diff.r, diff.g), diff.b));
        combined = lerp(combined, linearRGB(flat), alpha * (theater ? 1 : fade(ui)));
    }
    if (all(cursor>=0) && all(cursor<1)) {
        [branch] if(pulse.z>0) {
            float4 flash=pointerEdge(ui,pulse);
            combined=flash.rgb+(1-flash.a)*combined;
        }
        float2 uvPixels=2*lens*targetSize/(angles.yw-angles.xz);
        float2 d=(ui-cursor)*uvPixels;
        float2 extent=float2(.029*lens.y/lens.x,.029);
        float2 model=(ui-cursor)/extent;
        float2 sx=ddx(model),sy=ddy(model);
        [branch] if(all(model>-.50) && all(model<1.6)) {
            float3 toEye=float3(-slope.x,slope.y,1);
            float2 det=float2(sy.y,-sy.x);
            float2 pixelOffset=float2(dot(det,model),dot(float2(-sx.y,sx.x),model));
            float f=dot(det,sx);
            pixelOffset=abs(f)>1e-8 ? pixelOffset/f : d;
            float4 marker=wedge(float3(model,0),toEye,float3(sx,0),float3(sy,0),pointerPhase,pixelOffset);
            combined=marker.rgb+(1-marker.a)*combined;
        }
    }
    return float4(combined - history*outside*(1-current), lerp(1,current,history));
}
)hlsl";

ComPtr<ID3DBlob> compile(const char* entry, const char* model) {
    ComPtr<ID3DBlob> shader, errors;
    if (FAILED(D3DCompile(source, sizeof(source)-1, "Reprojection", nullptr, nullptr,
                         entry, model, D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,
                         0, &shader, &errors)))
        throw std::runtime_error(errors ? static_cast<const char*>(errors->GetBufferPointer()) :
                                  "Could not compile projection shader.");
    return shader;
}
} // namespace

void Project::init(ID3D11Device* d) {
    auto vs = compile("vs", "vs_4_0"), ps = compile("ps", "ps_4_0");
    check(d->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,&vs_),"Projection VS");
    check(d->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&ps_),"Projection PS");
    D3D11_BUFFER_DESC b{};
    b.ByteWidth = sizeof(Constants);
    b.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    check(d->CreateBuffer(&b, nullptr, &params_), "Projection parameters");
    D3D11_SAMPLER_DESC s{};
    s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    s.MaxAnisotropy = 1;
    s.ComparisonFunc = D3D11_COMPARISON_NEVER;
    s.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    check(d->CreateSamplerState(&s, &linear_), "World sampler");
    s.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    check(d->CreateSamplerState(&s, &point_), "Depth sampler");
    D3D11_BLEND_DESC blend{};
    auto& b0=blend.RenderTarget[0];
    b0.BlendEnable=TRUE;
    b0.SrcBlend=D3D11_BLEND_ONE; b0.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
    b0.BlendOp=b0.BlendOpAlpha=D3D11_BLEND_OP_ADD;
    b0.SrcBlendAlpha=D3D11_BLEND_ONE; b0.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
    b0.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    check(d->CreateBlendState(&blend,&composite_),"Surround blend");
}

void Project::draw(ID3D11DeviceContext* c, ID3D11RenderTargetView* target, unsigned width, unsigned height,
                   const Eye& eye, const Sample& src, bool hud, bool cursor, bool overHistory,
                   Lens aperture,float scale,const float* headCenter) {
    auto& f = src.info;
    if (!f.lens.valid() || !f.height || !src.depth || !src.color || !src.world)
        throw std::runtime_error("Incomplete projection source");
    const auto* q = eye.orientation;
    const auto* p = eye.position;
    const bool theater=aperture.valid();
    if(theater) overHistory=false;
    const Lens lens=theater?aperture:f.lens;
    const Constants k{{q[0],q[1],q[2],q[3]}, {p[0],p[1],p[2]}, f.zFar,
        eye.left,eye.right,eye.down,eye.up, lens.tanX,lens.tanY,float(width),float(height),
        cursor ? f.cursorX : -1.f, cursor ? f.cursorY : -1.f, hud ? 1.f : 0.f, float(f.width)/f.height,
        overHistory?1.f:0.f, theater && scale>0?1.f/scale:1.f, theater?Theater::distance:0.f,f.pointerPhase,
        {headCenter?headCenter[0]:0,headCenter?headCenter[1]:0,headCenter?headCenter[2]:0},0,
        {f.edge.x,f.edge.y,f.edge.light,float(f.width)/f.height}};
    c->UpdateSubresource(params_.Get(),0,nullptr,&k,0,0);
    D3D11_VIEWPORT viewport{0,0,float(width),float(height),0,1};
    c->RSSetViewports(1,&viewport);
    c->RSSetState(nullptr);
    c->OMSetBlendState(overHistory?composite_.Get():nullptr,nullptr,0xffffffff);
    c->OMSetDepthStencilState(nullptr,0);
    c->IASetInputLayout(nullptr);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(vs_.Get(),nullptr,0);
    c->PSSetShader(ps_.Get(),nullptr,0);
    c->PSSetConstantBuffers(0,1,params_.GetAddressOf());
    ID3D11SamplerState* samplers[]{linear_.Get(),point_.Get()};
    c->PSSetSamplers(0,2,samplers);
    ID3D11ShaderResourceView* resources[]{src.world.Get(),src.depth.Get(),src.color.Get()};
    c->PSSetShaderResources(0,3,resources);
    c->OMSetRenderTargets(1,&target,nullptr);
    c->Draw(3,0);
    ID3D11ShaderResourceView* empty[3]{};
    c->PSSetShaderResources(0,3,empty);
    c->OMSetRenderTargets(0,nullptr,nullptr);
    if(overHistory) c->OMSetBlendState(nullptr,nullptr,0xffffffff);
}
} // namespace vr
