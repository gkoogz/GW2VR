#include "WarpReplay.h"
#include "ShadowFit.h"
#include "ShadowAffine.h"
#ifdef GW2VR_SIM
#include "ShadowBounds.h"
#endif
#include <map>
#include "CapturedBatch.h"
#include "CalibrationCache.h"
#include "VertexInput.h"
#include "Observer.h"
#include "../src/host/SystemD3D.h"
#include "ShaderLink.h"
#include <algorithm>
#include <cfloat>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <iomanip>
#include <sstream>
#include <utility>
#include <unordered_map>
#include <unordered_set>

namespace vr {
namespace {
using Microsoft::WRL::ComPtr;
using Buffer = ComPtr<ID3D11Buffer>;
constexpr UINT W = 512, H = 288;
constexpr UINT maxExpandedPerDraw = 1200000, maxExpandedBatch = 10500000;
constexpr UINT keptVertices = 1<<18; // 4 MB in each of the two stream buffers
constexpr float halfIpd = .032f;
struct Position { float x, y, z, w; };
struct Pass {
    std::vector<Position> points;
    std::vector<float> inverseW;
    UINT lit{};
    double centroid{};
};

bool valid(const Snapshot& s) {
    if (!s.vs || s.vs->code.empty() || s.vs->code.size() > 256*1024 ||
        !s.stride || s.stride > 256 || s.vb.empty() || s.vb.size() > 2*1024*1024 ||
        s.vb.size() % s.stride || s.cb.empty() || s.cb.size() % 16 || s.cb.size() > 65536 ||
        s.indices.empty() || s.indices.size()>192000 || s.indices.size() % 3 ||
        s.layout.empty() || s.layout.size() > 32 || !CalibrationCache::validStreams(s) ||
        s.instanceCount>maxExpandedPerDraw/s.indices.size())
        return false;
    return *std::max_element(s.indices.begin(), s.indices.end()) < s.vb.size() / s.stride;
}

struct ReplayError {};
void check(HRESULT hr) {
    if (hr != S_OK) throw ReplayError{};
}

// There is no shared resource, device context, shader or swap chain here.
// The position-only PS records the nearest reciprocal clip w in each draw.
struct Device {
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext> ctx;
    VertexMapCache vertexMaps;
    VertexBinding currentVertex;
    ComPtr<ID3D11Texture2D> mask, pixels;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11Query> stats;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11BlendState> blending;
    ComPtr<ID3D11PixelShader> nearest;
    Buffer stream, staging, transform;
    UINT count{},indexCount{},instanceCount{},capacity{};
    bool instanced{};

    Buffer buffer(UINT flags, UINT size, const void* data = nullptr) {
        Buffer result;
        D3D11_BUFFER_DESC d{};
        d.ByteWidth = size;
        d.BindFlags = flags;
        if (!flags) {
            d.Usage = D3D11_USAGE_STAGING;
            d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        }
        const D3D11_SUBRESOURCE_DATA init{data, 0, 0};
        check(gpu->CreateBuffer(&d, data ? &init : nullptr, &result));
        return result;
    }

    Device() {
        check(gw2vr::createSystemDevice(nullptr, D3D_DRIVER_TYPE_WARP, 0, nullptr, 0, &gpu, nullptr, &ctx));
        D3D11_TEXTURE2D_DESC d{};
        d.Width = W;
        d.Height = H;
        d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_R32_FLOAT;
        d.BindFlags = D3D11_BIND_RENDER_TARGET;
        check(gpu->CreateTexture2D(&d, nullptr, &mask));
        check(gpu->CreateRenderTargetView(mask.Get(), nullptr, &target));
        d.BindFlags = 0;
        d.Usage = D3D11_USAGE_STAGING;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check(gpu->CreateTexture2D(&d, nullptr, &pixels));
        const D3D11_QUERY_DESC q{D3D11_QUERY_SO_STATISTICS, 0};
        check(gpu->CreateQuery(&q, &stats));
        transform = buffer(D3D11_BIND_CONSTANT_BUFFER, 64);
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        check(gpu->CreateRasterizerState(&rd, &raster));
        CD3D11_BLEND_DESC blend(D3D11_DEFAULT);
        auto& rt = blend.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.DestBlend = D3D11_BLEND_ONE;
        rt.BlendOp = D3D11_BLEND_OP_MAX;
        check(gpu->CreateBlendState(&blend, &blending));

        // On the private WARP rasterizer the pixel shader receives clip w.
        // MAX of its reciprocal keeps the nearest depth for overlapping faces.
        constexpr char ps[] = "float main(float4 p:SV_Position):SV_Target { return rcp(p.w); }";
        ComPtr<ID3DBlob> code;
        check(D3DCompile(ps, sizeof(ps)-1, nullptr, nullptr, nullptr, "main", "ps_5_0", 0, 0, &code, nullptr));
        check(gpu->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &nearest));
    }

    // The state of a fresh device, whatever the last batch left behind.
    void begin() {
        ctx->ClearState();
        currentVertex={};
        ctx->GSSetConstantBuffers(0, 1, transform.GetAddressOf());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        const D3D11_VIEWPORT view{0,0,float(W),float(H),0,1};
        ctx->RSSetViewports(1, &view);
        ctx->RSSetState(raster.Get());
        ctx->OMSetBlendState(blending.Get(), nullptr, ~0u);
        ctx->PSSetShader(nearest.Get(), nullptr, 0);
    }
    // Keep the device, not the scene that was just replayed on it.
    void end() {
        ctx->ClearState();
        currentVertex={};
        vertexMaps={};
        if(capacity>keptVertices) { stream.Reset(); staging.Reset(); capacity=0; }
        ctx->Flush();
    }

    void bind(const Snapshot& s) {
        const auto& vs = s.vs->code;
        VertexBinding next;
        if(s.vs->vertex.active() && !next.prepare(gpu.Get(),vertexMaps,s.vs->vertex,s.vertexSample))
            throw ReplayError{};
        if(currentVertex.texture || next.texture)
            VertexBinding::switchTo(ctx.Get(),&currentVertex,&next);
        currentVertex=std::move(next);
        ComPtr<ID3D11VertexShader> shader;
        check(gpu->CreateVertexShader(vs.data(), vs.size(), nullptr, &shader));
        ComPtr<ID3D11InputLayout> layout;
        check(VertexInput::create(gpu.Get(),s,&layout));
        indexCount = UINT(s.indices.size());
        instanceCount = s.instanceCount;
        instanced = !s.instances.empty();
        count = indexCount*instanceCount; // validated before multiplication
        const auto vb = buffer(D3D11_BIND_VERTEX_BUFFER, UINT(s.vb.size()), s.vb.data());
        Buffer instances;
        if(instanced) instances=buffer(D3D11_BIND_VERTEX_BUFFER, UINT(s.instances.size()), s.instances.data());
        const auto ib = buffer(D3D11_BIND_INDEX_BUFFER, indexCount * 4, s.indices.data());
        const auto cb = buffer(D3D11_BIND_CONSTANT_BUFFER, UINT(s.cb.size()), s.cb.data());
        const UINT offsets[2]{},strides[2]{s.stride,s.instanceStride};
        ID3D11Buffer* inputs[]{vb.Get(),instances.Get()};
        ctx->IASetInputLayout(layout.Get());
        // Also clear the second slot when switching back to a regular draw.
        ctx->IASetVertexBuffers(0, 2, inputs, strides, offsets);
        ctx->IASetIndexBuffer(ib.Get(), DXGI_FORMAT_R32_UINT, 0);
        ctx->VSSetShader(shader.Get(), nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, cb.GetAddressOf());
        if(count>capacity) {
            stream.Reset(); staging.Reset(); capacity=0;
            stream = buffer(D3D11_BIND_STREAM_OUTPUT, count * UINT(sizeof(Position)));
            staging = buffer(0, count * UINT(sizeof(Position)));
            capacity=count;
        }
    }

    ComPtr<ID3D11GeometryShader> output(const void* code, size_t bytes,UINT rasterStream=0) {
        ComPtr<ID3D11GeometryShader> gs;
        const D3D11_SO_DECLARATION_ENTRY entry{0, "SV_Position", 0, 0, 4, 0};
        const UINT stride = sizeof(Position);
        check(gpu->CreateGeometryShaderWithStreamOutput(code, bytes, &entry, 1, &stride, 1, rasterStream, nullptr, &gs));
        return gs;
    }

    // The diagnostic light-space fit only needs vertex positions. Skip
    // rasterization, screen clipping and the per-draw depth read entirely.
    std::vector<Position> positions(const Snapshot& s) {
        if(!valid(s)) return {};
        bind(s);
        const auto& vs=s.vs->code;
        const auto gs=output(vs.data(),vs.size(),D3D11_SO_NO_RASTERIZED_STREAM);
        ctx->GSSetShader(gs.Get(),nullptr,0);
        const UINT offset=0;
        ctx->SOSetTargets(1,stream.GetAddressOf(),&offset);
        ctx->Begin(stats.Get());
        if(instanced) ctx->DrawIndexedInstanced(indexCount,instanceCount,0,0,0);
        else ctx->DrawIndexed(indexCount,0,0);
        ctx->End(stats.Get());
        ctx->SOSetTargets(0,nullptr,nullptr);
        const D3D11_BOX range{0,0,0,count*UINT(sizeof(Position)),1,1};
        ctx->CopySubresourceRegion(staging.Get(),0,0,0,0,stream.Get(),0,&range);
        std::vector<Position> points(count);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped));
        std::memcpy(points.data(),mapped.pData,size_t(count)*sizeof(Position));
        ctx->Unmap(staging.Get(),0);
        D3D11_QUERY_DATA_SO_STATISTICS so{};
        check(ctx->GetData(stats.Get(),&so,sizeof(so),0));
        if(so.NumPrimitivesWritten!=count/3 || so.PrimitivesStorageNeeded!=count/3) throw ReplayError{};
        return points;
    }

    Pass draw(ID3D11GeometryShader* gs, const float* matrix = nullptr) {
        if (matrix) ctx->UpdateSubresource(transform.Get(), 0, nullptr, matrix, 0, 0);
        ctx->GSSetShader(gs, nullptr, 0);
        const UINT offset = 0;
        ctx->SOSetTargets(1, stream.GetAddressOf(), &offset);
        const float black[4]{};
        ctx->ClearRenderTargetView(target.Get(), black);
        ctx->OMSetRenderTargets(1, target.GetAddressOf(), nullptr);
        ctx->Begin(stats.Get());
        if(instanced) ctx->DrawIndexedInstanced(indexCount,instanceCount,0,0,0);
        else ctx->DrawIndexed(indexCount,0,0);
        ctx->End(stats.Get());
        ctx->SOSetTargets(0, nullptr, nullptr);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        const D3D11_BOX region{0,0,0,count*UINT(sizeof(Position)),1,1};
        ctx->CopySubresourceRegion(staging.Get(),0,0,0,0,stream.Get(),0,&region);
        ctx->CopyResource(pixels.Get(), mask.Get());
        Pass p;
        p.points.resize(count);
        // Only the center image is needed to estimate depth. Accumulate
        // visibility statistics for each eye directly from its mapped rows.
        if(!matrix) p.inverseW.resize(W*H);
        D3D11_MAPPED_SUBRESOURCE m{};
        check(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m));
        std::memcpy(p.points.data(), m.pData, count * sizeof(Position));
        ctx->Unmap(staging.Get(), 0);
        D3D11_QUERY_DATA_SO_STATISTICS so{};
        check(ctx->GetData(stats.Get(), &so, sizeof(so), 0));
        if (so.NumPrimitivesWritten != count/3 || so.PrimitivesStorageNeeded != count/3) throw ReplayError{};
        check(ctx->Map(pixels.Get(), 0, D3D11_MAP_READ, 0, &m));
        for (UINT y=0; y<H; ++y) {
            const auto* row = reinterpret_cast<const float*>(static_cast<const BYTE*>(m.pData) + y*m.RowPitch);
            if(!matrix) std::memcpy(p.inverseW.data()+y*W, row, W*sizeof(float));
            for(UINT x=0;x<W;++x) if(row[x]>0 && std::isfinite(row[x])) {
                p.centroid+=x+.5;
                ++p.lit;
            }
        }
        ctx->Unmap(pixels.Get(), 0);
        if (p.lit) p.centroid /= p.lit;
        return p;
    }
};

// A new software device costs about 3 ms per replay, measured with a small
// scene. The capture workers are new threads every time, so idle devices wait
// here and not in the thread. The list itself is never destroyed: at process exit the software
// renderer's own threads are already gone.
struct Idle {
    std::mutex lock;
    std::vector<std::unique_ptr<Device>> devices;
    std::atomic<unsigned> created{};
    static Idle& get() { static auto* idle=new Idle; return *idle; }
};
class Lease {
    std::unique_ptr<Device> device_;
    int exceptions_=std::uncaught_exceptions();
public:
    Lease() {
        auto& idle=Idle::get();
        {
            std::lock_guard guard(idle.lock);
            if(!idle.devices.empty()) { device_=std::move(idle.devices.back()); idle.devices.pop_back(); }
        }
        if(!device_) { device_=std::make_unique<Device>(); ++idle.created; }
        device_->begin();
    }
    ~Lease() {
        // Anything unusual ends the device's life, as it did before.
        if(std::uncaught_exceptions()!=exceptions_ || FAILED(device_->gpu->GetDeviceRemovedReason())) return;
        try {
            device_->end();
            auto& idle=Idle::get();
            std::lock_guard guard(idle.lock);
            if(idle.devices.size()<2) idle.devices.push_back(std::move(device_));
        } catch(...) {}
    }
    Lease(const Lease&)=delete;
    Lease& operator=(const Lease&)=delete;
    Device& operator*() const { return *device_; }
};

float median(std::vector<float>& samples) {
    auto middle = samples.begin() + samples.size()/2;
    std::nth_element(samples.begin(), middle, samples.end());
    return *middle;
}

// Units per metre as the game has them, if the measurement says so.
float wholeInch(float units) {
    constexpr float inch=39.3700787f;
    return std::abs(units-inch)<=.0075f*inch ? inch : units;
}

struct Estimate {
    float units{};
    UINT samples{}, inliers{}, tight{}, matches{};
};

// Compare the nearest surface of this draw to the full scene's axial depth.
// Screen edges, sky and occluders are unreliable. Count a source texel at
// most once and require a majority within 5% of the draw's median.
Estimate estimateScale(const Calibration* c, const Pass& center,const ClipSource* reference=nullptr) {
    if (!c || !c->width || !c->height || c->width > 4096 || c->height > 4096 ||
        c->depth.size() != c->width*c->height || !(c->zFar > 0) || !std::isfinite(c->zFar) ||
        !c->lens.valid() || !std::isfinite(c->lens.tanX + c->lens.tanY)) return {};
    if(!center.lit) return {};
    std::vector<float> ratios;
    ratios.reserve(center.lit);
    const UINT nx=std::min(W,c->width), ny=std::min(H,c->height);
    // The centre raster and game depth can differ in either dimension.
    // Compute the same nearest pixel centres once per axis, avoiding
    // integer division in the hot loop over every texel of every draw.
    UINT depthX[W],rasterX[W];
    for(UINT i=0;i<nx;++i) {
        depthX[i]=(2*i+1)*c->width/(2*nx);
        rasterX[i]=(2*i+1)*W/(2*nx);
    }
    for(UINT j=0;j<ny;++j) {
        const UINT y=(2*j+1)*c->height/(2*ny), v=(2*j+1)*H/(2*ny);
        const auto* depthRow=c->depth.data()+size_t(y)*c->width;
        const auto* rasterRow=center.inverseW.data()+size_t(v)*W;
        for(UINT i=0;i<nx;++i) {
            const float inverseW=rasterRow[rasterX[i]];
            if(!(inverseW>0)) continue;
            const auto depth=depthRow[depthX[i]];
            if(!(depth>0 && depth<1)) continue;
            const auto ratio=1.f/(inverseW*depth*c->zFar);
            if(ratio>1e-5f && ratio<1e6f) ratios.push_back(ratio);
        }
    }
    Estimate result{0, UINT(ratios.size())};
    if(reference) {
        for(float r:ratios)
            if(CaptureProjection::close(r,reference->unitsPerMeter,.01f)) ++result.matches;
        return result;
    }
    if (ratios.size() < 8) return result;
    const float scale = median(ratios);
    ratios.erase(std::remove_if(ratios.begin(), ratios.end(),
        [scale](float r){ return std::abs(r-scale) > scale*.05f; }), ratios.end());
    result.inliers = UINT(ratios.size());
    if (result.inliers >= 8 && 2*result.inliers > result.samples) {
        result.units = median(ratios);
        for(auto value:ratios) if(std::abs(value-result.units)<=.005f*result.units) ++result.tight;
    }
    return result;
}

bool front(const Position& p) {
    return p.w > 1e-6f && std::isfinite(p.x) && std::isfinite(p.y) &&
           std::isfinite(p.z) && std::isfinite(p.w);
}

struct Eyes {
    float left[16]{}, right[16]{};
    ClipSource source;
    bool plane{};
};

// Ordinary and reversed perspective have clip z = a*w + b. Fit the
// coefficients from this draw alone, then validate the homogeneous term.
bool fit(const Pass& center, Lens lens, float units, Eyes& eyes) {
    UINT count = 0;
    float nearest = FLT_MAX, farthest = 0;
    double w=0, z=0, ww=0, wz=0;
    for (const auto& p : center.points) if (front(p)) {
        ++count;
        nearest = std::min(nearest,p.w);
        farthest = std::max(farthest,p.w);
        const double dw = p.w-w;
        w += dw/count;
        z += (p.z-z)/count;
        ww += dw*(p.w-w);
        wz += dw*(p.z-z);
    }
    if (count < 3) return false;
    if (farthest - nearest <= w*1e-5) {
        // With constant w, x += k*w/w0 is the exact parallel-eye shift
        // on that plane. There is no evidence for a general z fit.
        for (int i=0; i<16; i+=5) eyes.left[i] = eyes.right[i] = 1;
        eyes.left[12] = float(halfIpd*units/(lens.tanX*w));
        eyes.right[12] = -eyes.left[12];
        eyes.plane = true;
        return std::isfinite(eyes.left[12]);
    }
    double a = wz/ww;
    if (a > .99999 && a < 1) a = 1;
    if (a > 0 && a < .00001) a = 0;
    const ClipSource src{lens, units, float(a), float(z-a*w)};
    if (!src.valid()) return false;
    for (const auto& p : center.points) if (front(p)) {
        const double h = (p.z-double(src.zScale)*p.w)/src.zBias;
        if (!(std::abs(h-1) <= .02)) return false;
    }
    eyes.source = src;
    Eye e;
    e.left = -lens.tanX; e.right = lens.tanX;
    e.down = -lens.tanY; e.up = lens.tanY;
    e.position[0] = -halfIpd;
    if (!eyeClipMatrix(src, e, eyes.left)) return false;
    e.position[0] = halfIpd;
    return eyeClipMatrix(src, e, eyes.right);
}

struct Candidate {
    UINT draw;
    ShaderLink link;
    Pass center;
    float scale;
    UINT tight;
    bool fitted{};
};

// Close-by vertices give a noisy slope when regressing z against w. Compare
// the actual homogeneous coordinate of every emitted vertex instead. The
// permitted error in the translation term is 0.2% (0.064 mm per 32 mm eye).
bool supportsProjection(const Pass& pass,const ClipSource& source) {
    if(pass.points.size()<3 || !source.valid()) return false;
    const double tolerance=.002*std::abs(source.zBias);
    for(const auto& p:pass.points) {
        if(!std::isfinite(p.x) || !std::isfinite(p.y)) return false;
        const double error=double(p.z)-double(source.zScale)*p.w-source.zBias;
        if(!(std::abs(error)<=tolerance)) return false;
    }
    return true;
}

// Stream output precedes clipping. A complete draw behind the source
// camera can have no depth samples, but its signed clip w still encodes
// axial distance. Only test this *after* every vertex has passed the
// independent common projection check. Never use it to calibrate a camera.
bool rearProjection(const Pass& pass,const Snapshot& draw,const ClipSource& common) {
    const auto& m=draw.material;
    if(pass.lit || pass.points.size()<3 || draw.overlay!=OverlayBlend::None ||
       !m || !m->program || m->program->needsDiffuse || !(m->program->textures&1u) ||
       !m->textures[0] || (m->textures[0]->pixels.empty() && !m->textures[0]->blocks)) return false;
    double w=0,z=0,ww=0,wz=0;
    float low=FLT_MAX,high=-FLT_MAX;
    unsigned count=0;
    for(const auto& p:pass.points) {
        if(!(p.w < -1e-6f)) return false;
        low=std::min(low,p.w);
        high=std::max(high,p.w);
        const double dw=p.w-w;
        w+=dw/++count;
        z+=(p.z-z)/count;
        ww+=dw*(p.w-w);
        wz+=dw*(p.z-z);
    }
    // A plane or a numerically narrow range cannot independently identify
    // the projection. Require at least 5 cm of depth and a relative spread.
    if(!(ww>0 && high-low>=std::max(.05f*common.unitsPerMeter,-low*.0001f))) return false;
    const double slope=wz/ww;
    const double bias=z-slope*w;
    return std::abs(slope-common.zScale)<=1e-4 &&
           std::abs(bias-common.zBias)<=.002*std::abs(common.zBias);
}

// Report the effect of normalizing the fitted coefficients on this very
// same batch. Future material coverage also depends on the next frame.
size_t reusable(const std::vector<Snapshot>& batch,const SurfaceMesh& mesh) {
    CalibrationCache cache;
    SurfaceMesh predicted;
    cache.learn(batch,mesh);
    return cache.apply(batch,predicted);
}

// Each draw gets one vote. A large foreground occluder should not get more
// influence merely because it occupies more pixels. A split vote fails shut.
bool agrees(float value, float reference) {
    return std::abs(value-reference) <= .03f*reference;
}
float consensus(const std::vector<Candidate>& draws) {
    if (draws.empty()) return 0;
    std::vector<float> scales;
    for (const auto& d : draws) scales.push_back(d.scale);
    const float middle = median(scales);
    scales.erase(std::remove_if(scales.begin(), scales.end(),
        [middle](float s){ return !agrees(s,middle); }), scales.end());
    if (2*scales.size() <= draws.size()) return 0;
    const float units = median(scales);
    const auto count = std::count_if(draws.begin(), draws.end(),
        [units](const Candidate& d){ return agrees(d.scale,units); });
    return 2*size_t(count) > draws.size() ? units : 0;
}

// Partly occluded draws can each have a different scale estimate. If no
// majority agrees, isolate one independently supported cluster. Give each
// draw a limited vote so a single large occluder cannot set the scale.
float cluster(const std::vector<Candidate>& draws,UINT& votes) {
    float best=0;
    UINT runner=0;
    for(auto& pivot:draws) {
        std::vector<float> group;
        UINT score=0;
        for(auto& d:draws) if(std::abs(pivot.scale-d.scale)<=.015f*pivot.scale && d.tight>=4) {
            group.push_back(d.scale);
            score+=std::min(96u,d.tight);
        }
        if(group.size()<3 || score<32) continue;
        const float value=median(group);
        if(score>votes){
            if(!agrees(value,best)) runner=votes;
            votes=score; best=value;
        } else if(!agrees(value,best)) runner=std::max(runner,score);
    }
    return votes>runner*1.25f?best:0.f;
}

// The source projection is centered and +Z forward. Use the original clip
// positions before perspective division, including offscreen triangles.
// Keep whole triangles only. Reject invalid or degenerate faces.
UINT appendSurface(const Pass& center, Lens lens, float units, SurfaceMesh* mesh) {
    UINT accepted = 0;
    for (size_t i=0; i<center.points.size(); i+=3) {
        SurfacePoint t[3]{};
        bool ok = true;
        for (UINT k=0; k<3; ++k) {
            const auto& p = center.points[i+k];
            if (!front(p)) { ok=false; break; }
            auto& v = t[k];
            v = {p.x*lens.tanX/units, p.y*lens.tanY/units, p.w/units};
            if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) { ok=false; break; }
        }
        if (!ok) continue;
        const double ax=double(t[1].x)-t[0].x, ay=double(t[1].y)-t[0].y, az=double(t[1].z)-t[0].z;
        const double bx=double(t[2].x)-t[0].x, by=double(t[2].y)-t[0].y, bz=double(t[2].z)-t[0].z;
        if (ay*bz==az*by && az*bx==ax*bz && ax*by==ay*bx) continue;
        ++accepted;
        if (mesh) mesh->vertices.insert(mesh->vertices.end(),t,t+3);
    }
    return accepted;
}

// Each new input binding must independently reproduce the original
// depth relation, including vertices that would have clipped offscreen.
// A few distinct texels can corroborate a known scale, never establish
// one. Keep partially occluded surfaces but reject incidental hits.
bool verifiesCamera(const Pass& pass,const Estimate& depth,const ClipSource& reference) {
    if(depth.matches<4 || 5*depth.matches<depth.samples || !supportsProjection(pass,reference)) return false;
    Eyes e;
    if(!fit(pass,reference.lens,reference.unitsPerMeter,e) || e.plane ||
       std::abs(e.source.zScale-reference.zScale)>1e-4f ||
       std::abs(e.source.zBias-reference.zBias)>.02f*std::abs(reference.zBias)) return false;
    return appendSurface(pass,reference.lens,reference.unitsPerMeter,nullptr)>0;
}

struct Results {
    UINT linked{}, draws{}, invalid{}, failures{}, badFit{}, pairs{}, planes{};
    UINT instanced{}, instances{}, instanceElements{};
    UINT uncalibrated{}, outliers{}, candidates{}, depthSamples{}, inliers{}, faces{}, parts{};
    float units{};
    UINT score{};
    float firstQuartile{},midpoint{},thirdQuartile{};
    UINT triangles{}, positiveTriangles{}, positiveW{}, centerPixels{}, leftPixels{}, rightPixels{};
    UINT samples{}, positive{};
    double centroid{}, disparity{}, closest{}, farthest{};

    void measure(const Pass& center, const Pass& left, const Pass& right, const Eyes& eyes) {
        leftPixels += left.lit;
        rightPixels += right.lit;
        if (!left.lit || !right.lit) return;
        ++pairs;
        planes += eyes.plane;
        centroid += left.centroid-right.centroid;
        for (size_t i=0; i<center.points.size(); ++i) {
            const auto& c = center.points[i];
            const auto& l = left.points[i];
            const auto& r = right.points[i];
            if (!front(c) || !front(l) || !front(r) || std::abs(c.x)>c.w ||
                std::abs(c.y)>c.w || c.z<0 || c.z>c.w) continue;
            const double dx = (double(l.x)/l.w-double(r.x)/r.w)*W*.5;
            ++samples;
            if (dx > 0) {
                ++positive;
                disparity += dx;
                closest = std::max(closest, dx);
                farthest = positive==1 ? dx : std::min(farthest, dx);
            }
        }
    }

    std::string report(size_t total) const {
        std::ostringstream s;
        s << "Private WARP | snapshots " << total << " | linked " << linked << " | replayed " << draws
          << " | rejected " << invalid << " | D3D failures " << failures << " | unfit " << badFit
          << "\nInstanced WARP | draws " << instanced << " | instances " << instances
          << " | expanded indices " << instanceElements
          << "\nTriangles " << triangles << " | all w positive " << positiveTriangles << " | positive w vertices " << positiveW
          << "\nStereo pairs " << pairs << " | fitted " << pairs-planes << " | single plane " << planes
          << " | depth-estimated " << pairs << " | uncalibrated " << uncalibrated
          << "\nSilhouette pixels summed at " << W << 'x' << H << " C/L/R " << centerPixels << '/' << leftPixels << '/' << rightPixels
          << std::fixed << std::setprecision(3)
          << " | mean centroid L-R px " << (pairs ? centroid/pairs : 0)
          << "\nPositive disparity " << positive << '/' << samples << " | mean px " << (positive ? disparity/positive : 0)
          << " | near/far px " << closest << '/' << farthest
          << "\nDepth calibration | local inliers " << inliers << '/' << depthSamples
          << " | scale agreement " << candidates-outliers << '/' << candidates << " | clip units/m " << units
          << " | calibrated triangles " << faces << " | fitted parts " << parts
          << "\nScale mode " << (!units?"unresolved":score?"tight cluster":"majority")
          << " | cluster score " << score << " | raw scale quartiles " << firstQuartile << "/" << midpoint << "/" << thirdQuartile;
        return s.str();
    }
};
} // namespace

static std::string replayBatch(const std::vector<Snapshot>& batch,SurfaceMesh* mesh,ReplayPurpose purpose,
                               ClipSource* commonProjection,const ClipSource* reference) {
    if(commonProjection) *commonProjection={};
    const bool diagnostic=purpose==ReplayPurpose::Diagnostic;
    PositionLinkCache positions;
    if (mesh) *mesh = {};
    Results result;
    UINT remaining = maxExpandedBatch;
    if (batch.empty()) return result.report(0);
    const Lease lease;
    Device& gpu=*lease;
    std::vector<Candidate> draws;
    std::unordered_map<const Program*,ShaderLink> linkage;
    std::vector<Candidate> hidden;
    for (size_t i=0; i<batch.size(); ++i) {
        const auto& s = batch[i];
        if (i >= 1200 || !valid(s) || s.indices.size()*s.instanceCount>remaining) { ++result.invalid; continue; }
        const UINT expanded=UINT(s.indices.size())*s.instanceCount;
        remaining -= expanded;
        const auto& code = s.vs->code;
        auto& stored=linkage[s.vs.get()];
        if (!stored.bytecode && !positions.get(code.data(), code.size(), stored)) { ++result.invalid; continue; }
        auto link=stored;
        ++result.linked;
        try {
            gpu.bind(s);
            // A VS bytecode declaration creates a pass-through SO shader.
            // Each eye then runs the signature-specific GS on the original VS.
            const auto pass = gpu.output(code.data(), code.size());
            auto center = gpu.draw(pass.Get());
            ++result.draws;
            if(!s.instances.empty()) {
                ++result.instanced;
                result.instances+=s.instanceCount;
                result.instanceElements+=expanded;
            }
            result.centerPixels += center.lit;
            for (size_t j=0; j<center.points.size(); j+=3) {
                ++result.triangles;
                const int count = front(center.points[j]) + front(center.points[j+1]) + front(center.points[j+2]);
                result.positiveW += count;
                result.positiveTriangles += count == 3;
            }
            if(!center.lit && !s.material) continue;
            // Read-only overlays cannot have contributed to the measured
            // depth. They may only use an independently verified projection.
            const auto estimate = s.overlay==OverlayBlend::None ? estimateScale(s.camera.get(),center,reference) : Estimate{};
            if(reference) {
                if(verifiesCamera(center,estimate,*reference)) mesh->parts.push_back({UINT(i),*reference});
                continue;
            }
            result.depthSamples += estimate.samples;
            result.inliers += estimate.inliers;
            std::vector<float>().swap(center.inverseW);
            if (!estimate.units) {
                ++result.uncalibrated;
                if(s.material && s.camera && s.camera->lens.valid()) hidden.push_back({UINT(i),std::move(link),std::move(center),0,0});
                continue;
            }
            draws.push_back({UINT(i),std::move(link),std::move(center),estimate.units,estimate.tight});
        } catch (const ReplayError&) { ++result.failures; }
    }
    if(reference) return {};
    result.candidates = UINT(draws.size());
    result.units = consensus(draws);
    if(!draws.empty()) {
        std::vector<float> s;
        for(auto& d:draws) s.push_back(d.scale);
        std::sort(s.begin(),s.end());
        result.firstQuartile=s[s.size()/4]; result.midpoint=s[s.size()/2]; result.thirdQuartile=s[s.size()*3/4];
    }
    if(!result.units) result.units=cluster(draws,result.score);
    // One unit of the game is one inch. The fit reads a small raster in the
    // first scene and can miss that by some thousandths, for the whole
    // session. The camera check then finds the world at another distance
    // than reported, refuses every correction, and scenes drawn a tick
    // beside their camera report make the still world jump.
    result.units=wholeInch(result.units);
    // Ambiguous scales must not leak into downstream refreshes or shared
    // eye depth via independently scaled material draws.
    if(diagnostic && mesh && result.units) {
        size_t visible=0;
        for(const auto& d:draws) if(agrees(d.scale,result.units)) visible+=d.center.points.size();
        mesh->vertices.reserve(visible);
    }
    std::vector<float> zSlopes,zOffsets;
    std::vector<const Candidate*> direct;
    for (auto& draw : draws) {
        if (!agrees(draw.scale, result.units)) { ++result.outliers; continue; }
        const float units=result.units;
        const auto& s = batch[draw.draw];
        const auto lens = s.camera->lens;
        Eyes eyes;
        if (!fit(draw.center, lens, units, eyes)) { ++result.badFit; continue; }
        // Resolve exactly the same finite, nondegenerate triangles. A live
        // replay consumes the original draw streams and fitted parts only.
        const auto faces = appendSurface(draw.center, lens, units, diagnostic ? mesh : nullptr);
        result.faces += faces;
        // A constant-depth draw gives a calibrated surface, but cannot
        // identify the two coefficients needed to transform arbitrary poses.
        if (faces && !eyes.plane) {
            draw.fitted=true;
            direct.push_back(&draw);
            ++result.parts;
            zSlopes.push_back(eyes.source.zScale);
            zOffsets.push_back(eyes.source.zBias);
            if (mesh) mesh->parts.push_back({draw.draw,eyes.source});
        }
        // The left and right software renders only feed Results::measure.
        // Actual headset images are rendered separately by NativeStereo.
        if(!diagnostic) continue;
        try {
            gpu.bind(s);
            const auto& code = draw.link.bytecode;
            const auto gs = gpu.output(code->GetBufferPointer(), code->GetBufferSize());
            const auto left = gpu.draw(gs.Get(), eyes.left);
            const auto right = gpu.draw(gs.Get(), eyes.right);
            result.measure(draw.center, left, right, eyes);
        } catch (const ReplayError&) { ++result.failures; }
    }
    // A camera-wide projection needs a strict majority and at least three
    // depth-supported fits. Never let an occluded draw vote for that model.
    UINT inferred{}, inferredFaces{}, supporting{}, normalized{}, rejected{}, flat{};
    UINT rearCandidates{},rearDraws{},rearFaces{};
    size_t before{},after{};
    float slope=0,bias=0;
    if(mesh && result.units && direct.size()>=3) {
        slope=median(zSlopes); bias=median(zOffsets);
        const auto& camera=batch[direct.front()->draw].camera;
        const ClipSource common{camera->lens,result.units,slope,bias};
        std::vector<size_t> matches;
        std::unordered_set<const Program*> supported;
        for(size_t i=0;i<direct.size();++i) {
            const auto& d=*direct[i];
            const auto& s=batch[d.draw];
            if(s.camera!=camera || !supportsProjection(d.center,common)) continue;
            matches.push_back(i);
            supported.insert(s.vs.get());
        }
        supporting=UINT(matches.size());
        const bool valid=supporting>=3 && 2*supporting>direct.size();
        if(valid && commonProjection) *commonProjection=common;
        // Compute the no-normalization control on the same accepted draws.
        SurfaceMesh independent;
        independent.parts=mesh->parts;
        SurfaceMesh verified;
        if(valid) for(auto i:matches) {
            auto& src=mesh->parts[i].source;
            if(src.zScale!=slope || src.zBias!=bias) ++normalized;
            src=common;
            verified.parts.push_back(mesh->parts[i]);
        }
        // Reuse the existing program, input-layout, stride, constant size
        // and lens checks. A rear draw must already qualify for refresh
        // from forward evidence alone, so it cannot expand the whitelist.
        std::vector<bool> forwardShape(batch.size());
        CalibrationCache forward;
        SurfaceMesh allowed;
        if(valid && forward.learn(batch,verified)) {
            forward.apply(batch,allowed);
            for(const auto& p:allowed.parts) forwardShape[p.draw]=true;
        }
        auto include=[&](const Candidate& candidate) {
            const auto& s=batch[candidate.draw];
            if(!valid || candidate.fitted || !s.material || s.camera!=camera) return;
            const auto& points=candidate.center.points;
            const bool behind=!candidate.center.lit && !points.empty() &&
                std::all_of(points.begin(),points.end(),[](const Position& p){return p.w < -1e-6f;});
            if(behind) ++rearCandidates;
            if(!supportsProjection(candidate.center,common)) { ++rejected;return; }
            if(behind) {
                if(!forwardShape[candidate.draw] || !rearProjection(candidate.center,s,common)) {
                    ++rejected;
                    return;
                }
                mesh->parts.push_back({candidate.draw,common});
                ++rearDraws;
                rearFaces+=UINT(points.size()/3);
                return;
            }
            Eyes e;
            const bool ownFit=fit(candidate.center,camera->lens,result.units,e) && !e.plane;
            if(ownFit) {
                if(std::abs(e.source.zScale-slope)>1e-4f || std::abs(e.source.zBias-bias)>.02f*std::abs(bias)) {
                    ++rejected;return;
                }
                independent.parts.push_back({candidate.draw,e.source});
                if(e.source.zScale!=slope || e.source.zBias!=bias) ++normalized;
            } else {
                // Constant w alone cannot establish two coefficients. Use
                // it only for a program independently verified this frame.
                if(!e.plane || !supported.count(s.vs.get())) { ++rejected;return; }
                independent.parts.push_back({candidate.draw,common});
                ++flat;
            }
            mesh->parts.push_back({candidate.draw,common});
            ++inferred;
            inferredFaces+=UINT(candidate.center.points.size()/3);
        };
        for(const auto& d:draws) include(d);
        for(const auto& d:hidden) include(d);
        if(diagnostic) {
            before=reusable(batch,independent);
            after=reusable(batch,*mesh);
        }
    }
    std::ostringstream report;
    report<<result.report(batch.size())<<"\nMedian clip z coefficients "<<slope<<" / "<<bias
          <<" | additional projection-matched material draws "<<inferred<<" | triangles "<<inferredFaces
          <<"\nCommon projection | supporting fits "<<supporting<<"/"<<direct.size()
          <<" | normalized draws "<<normalized<<" | matched planes "<<flat<<" | rejected candidates "<<rejected
          <<" | same-batch refresh eligibility before/after "<<before<<"/"<<after
          <<"\nSigned W rear | candidates "<<rearCandidates<<" | accepted "<<rearDraws
          <<" | triangles "<<rearFaces;
    return report.str();
}

void releaseReplayDevices() {
    auto& idle=Idle::get();
    std::vector<std::unique_ptr<Device>> gone;
    std::lock_guard guard(idle.lock);
    gone.swap(idle.devices);
}
unsigned replayDevicesCreated() { return Idle::get().created; }

std::string replaySnapshots(const std::vector<Snapshot>& batch,SurfaceMesh* mesh,ReplayPurpose purpose,
                            ClipSource* commonProjection) {
    return replayBatch(batch,mesh,purpose,commonProjection,nullptr);
}

size_t CalibrationCache::survey(std::vector<Snapshot>& draws,UINT width,UINT height) {
    // Matching a fixed, independently established projection does not
    // require three unrelated objects to be visible again. Still require
    // the camera, stream declarations and original projection to agree.
    if(draws.empty() || draws.size()>16 || !draws.front().camera) return 0;
    const auto camera=draws.front().camera;
    if(!width || !height || camera->width>width || camera->height>height ||
       std::any_of(draws.begin(),draws.end(),[&](const auto& s) {
            return s.camera!=camera || s.surfaceOnly || s.overlay!=OverlayBlend::None;
       })) return 0;
    SurfaceMesh mesh;
    if(hasReference()) {
        if(!original_.matches({width,height,camera->lens,camera->zFar})) return 0;
        replayBatch(draws,&mesh,ReplayPurpose::DepthFit,nullptr,&reference_);
    } else {
        if(draws.size()<3) return 0;
        replaySnapshots(draws,&mesh,ReplayPurpose::DepthFit);
    }
    camera->depth.clear();
    camera->width=width;
    camera->height=height;
    if(!hasReference()) return admitProbe(draws,mesh);
    return merge(draws,mesh,1);
}

namespace {
struct LightSource {
    std::vector<shadow::Group> groups;
    std::vector<const Snapshot*> sources;
    shadow::Fit fit;
    bool calibrated(const Snapshot& s,bool raw) const {
        if(!fit.valid) return false;
        for(size_t i:fit.support) {
            const auto& v=*sources[i];
            if(raw) {
                // No transform program available. Absolute vertex positions
                // are usable only with a demonstrated common transform.
                if(s.instances.empty() && v.stride==s.stride && !s.cb.empty() && v.cb==s.cb) return true;
            } else if(v.vs && s.vs && (v.vs==s.vs || v.vs->code==s.vs->code) &&
                      v.cb.size()==s.cb.size() && v.instanceStride==s.instanceStride) return true;
        }
        return false;
    }
};
struct LightTile {
    std::vector<const Snapshot*> draws;
    std::unordered_set<uint64_t> seen;
    LightSource shader,raw;
    UINT pairs{},bad{},noProgram{},duplicates{};
};
bool finitePoint(SurfacePoint p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}
bool rawPoint(const Snapshot& s,size_t i,SurfacePoint& p) {
    if(i>=s.indices.size() || s.stride!=36 || s.indices[i]>=s.vb.size()/s.stride) return false;
    std::memcpy(&p,s.vb.data()+size_t(s.indices[i])*s.stride,sizeof(p));
    return finitePoint(p);
}
bool shadowPoint(const Position& v,SurfacePoint& p) {
    if(!(std::abs(v.w-1.f)<.001f)) return false;
    p={v.x,v.y,v.z};
    return finitePoint(p);
}
std::vector<Position> project(Device& gpu,const Snapshot& s) {
    try { return gpu.positions(s); }
    catch(const ReplayError&) { return {}; }
}
void match(Device& gpu,LightTile& tile,const Snapshot& light,const Snapshot& scene,const ClipSource& src) {
    if(!src.valid() || light.indices.empty() || light.indices!=scene.indices ||
       light.stride!=scene.stride || light.instanceCount!=1 || scene.instanceCount!=1 ||
       !light.instances.empty() || !scene.instances.empty() || light.extendedShadow) return;
    ++tile.pairs;
    const auto view=project(gpu,scene);
    if(view.size()!=scene.indices.size()) {++tile.bad;return;}
    const auto vertices=project(gpu,light);
    bool canUse=vertices.size()==view.size(),canRead=light.stride==36;
    shadow::Group shader,raw;
    const auto n=std::min<size_t>(64,view.size());
    for(size_t j=0;j<n;++j) {
        const auto i=j*view.size()/n;
        const auto& v=view[i];
        const SurfacePoint pos{v.x*src.lens.tanX/src.unitsPerMeter,v.y*src.lens.tanY/src.unitsPerMeter,
                               v.w/src.unitsPerMeter};
        if(!finitePoint(pos)) {++tile.bad;return;}
        SurfacePoint q{};
        if(canUse && (canUse=shadowPoint(vertices[i],q))) shader.points.push_back({q,pos});
        if(canRead && (canRead=rawPoint(light,i,q))) raw.points.push_back({q,pos});
    }
    if(canUse) {
        tile.shader.groups.push_back(std::move(shader));
        tile.shader.sources.push_back(&light);
    } else ++tile.noProgram;
    if(canRead) {
        tile.raw.groups.push_back(std::move(raw));
        tile.raw.sources.push_back(&light);
    }
}
// A stream identifies a mesh, not a placement. Compare corresponding
// indexed vertices in signed camera metres, independent of instance order,
// pass, light matrix and whether the draw has a second vertex stream.
using Placement=std::array<SurfacePoint,24>;
constexpr size_t maxCopies=512;
bool closePlacement(const Placement& a,const Placement& b) {
    double sum=0;
    for(size_t i=0;i<a.size();++i) {
        const auto x=a[i].x-b[i].x,y=a[i].y-b[i].y,z=a[i].z-b[i].z;
        const auto d=x*x+y*y+z*z;
        if(!(d<=.24f*.24f)) return false;
        sum+=d;
    }
    return sum<=.08*.08*a.size();
}
struct Family {
    std::vector<const SurfacePart*> views;
    std::vector<Placement> placements;
    unsigned cameraDraws{},cameraCopies{};
    bool reused{},examined{},complete{};
    const Snapshot* stream{};
    bool sameStream(const Snapshot& s) const {
        return stream && s.stride==stream->stride && s.indices==stream->indices;
    }
    bool has(const Placement& p) const {
        return std::any_of(placements.begin(),placements.end(),[&](const auto& q){return closePlacement(p,q);});
    }
    bool loadCamera(Device& gpu,const CapturedBatch& frame) {
        if(examined) return complete;
        examined=true;
        if(views.size()!=cameraDraws) return false;
        for(const auto* part:views) {
            const auto& s=frame.draws[part->draw];
            const auto& src=part->source;
            if(!sameStream(s) || !src.valid() || s.instanceCount>maxCopies-placements.size()) return false;
            const auto vertices=project(gpu,s);
            const auto n=s.indices.size();
            if(!n || vertices.size()!=n*s.instanceCount) return false;
            for(UINT k=0;k<s.instanceCount;++k) {
                Placement p;
                for(size_t i=0;i<p.size();++i) {
                    const auto& v=vertices[n*k+n*i/p.size()];
                    p[i]={v.x*src.lens.tanX/src.unitsPerMeter,v.y*src.lens.tanY/src.unitsPerMeter,
                          v.w/src.unitsPerMeter};
                    if(!finitePoint(p[i])) return false;
                }
                placements.push_back(p);
            }
        }
        cameraCopies=unsigned(placements.size());
        complete=true;
        return true;
    }
};
// A new shader may qualify by reproducing a known camera placement under
// the existing held-out fit. This never changes the matrix or its votes.
bool qualify(Device& gpu,LightSource& light,const Snapshot& s,const Family& family) {
    if(!light.fit.valid || !family.cameraCopies || !s.vs || s.instances.size()>8*1024*1024 ||
       s.instanceCount>maxCopies || !family.sameStream(s)) return false;
    const auto v=project(gpu,s);
    const auto n=s.indices.size();
    if(!n || v.size()!=n*s.instanceCount) return false;
    for(UINT k=0;k<s.instanceCount;++k) {
        Placement p;
        bool spread=false;
        for(size_t i=0;i<p.size();++i) {
            SurfacePoint q{};
            if(!shadowPoint(v[n*k+n*i/p.size()],q)) return false;
            p[i]=light.fit.model.convert(q);
            spread|=std::hypot(p[i].x-p[0].x,p[i].y-p[0].y,p[i].z-p[0].z)>.25f;
        }
        if(!spread || !family.has(p)) continue;
        light.fit.support.push_back(light.sources.size());
        light.sources.push_back(&s);
        return true;
    }
    return false;
}
constexpr size_t baselineCorners=1800000,expandedCorners=5400000;
#ifdef GW2VR_SIM
// A count is only a search hint. Measure *all* indexed vertices of
// each placement independently, including duplicates and overflows,
// before selection. Only emit relative extents, never vertex streams.
void surveyPlacement(std::ostringstream& log, Device& gpu, const CapturedBatch& frame,
                     const Snapshot& s, const LightSource& light) {
    const auto a=WalkAnchor{}.measure(frame.camera,frame.avatar);
    if(!a.valid || !light.calibrated(s,false) || !s.instanceCount || s.indices.empty()) return;
    const auto v=project(gpu,s);
    const auto n=s.indices.size();
    if(v.size()!=n*s.instanceCount) return;
    const auto& t=a.local;
    for(UINT k=0;k<s.instanceCount;++k) {
        float lo[]{FLT_MAX,FLT_MAX,FLT_MAX},hi[]{-FLT_MAX,-FLT_MAX,-FLT_MAX};
        bool complete=true;
        for(size_t i=0;i<n;++i) {
            SurfacePoint p{};
            if(!shadowPoint(v[k*n+i],p)){complete=false;break;}
            p=light.fit.model.convert(p);
            if(!finitePoint(p)){complete=false;break;}
            for(int j=0;j<3;++j) {
                const auto* r=t.rotation+3*j;
                const float value=(j==1?1.f:-1.f)*((p.x-t.translation[0])*r[0]+
                    (p.y-t.translation[1])*r[1]+(p.z-t.translation[2])*r[2]);
                lo[j]=std::min(lo[j],value); hi[j]=std::max(hi[j],value);
            }
        }
        if(!complete) continue;
        log<<"\nShadow box | source "<<frame.sequence<<" | tile "<<s.cascade
           <<" | indices "<<n<<" | stride "<<s.stride<<" | min "<<lo[0]<<" "<<lo[1]<<" "<<lo[2]
           <<" | max "<<hi[0]<<" "<<hi[1]<<" "<<hi[2];
    }
}
#endif
struct Emission {
    unsigned copies{},duplicates{},invalid{},limited{},unverified{},noCamera{},failed{},single{};
};
struct OutputStats {
    size_t triangles{},draws{},attempts{},added{},duplicate{},invalid{},limit{},shader{},camera{},failed{},single{};
    void record(const Snapshot& s,const Emission& e) {
        ++draws;
        attempts+=s.instanceCount; added+=e.copies;
        triangles+=e.copies*(s.indices.size()/3);
        duplicate+=e.duplicates; invalid+=e.invalid; limit+=e.limited;
        shader+=e.unverified; camera+=e.noCamera; failed+=e.failed; single+=e.single;
    }
    void log(std::ostringstream& report) const {
        report<<" | draws "<<draws<<" | placements "<<attempts<<" | added "<<added<<" | triangles "<<triangles
              <<" | duplicate "<<duplicate<<" | single camera "<<single<<" | no shader fit "<<shader
              <<" | missing camera "<<camera<<" | missing output "<<failed<<" | invalid "<<invalid<<" | cap "<<limit;
    }
};
// Preserve signed camera depth. The primary camera can face away from
// the missing surface. Drop non-finite or unreasonably far coordinates.
Emission emitShadow(Device& gpu,const Snapshot& s,const LightSource& source,bool raw,Family& family,
                    ShadowSurface& out,size_t limit) {
    Emission result;
    const auto n=s.indices.size();
    if(!n || n%3 || n>192000 || !s.instanceCount || !family.sameStream(s)) {
        result.failed=s.instanceCount;return result;
    }
    if(n+out.points.size()>limit || s.instanceCount>maxCopies) {result.limited=s.instanceCount;return result;}
    const auto vertices=raw ? std::vector<Position>{} : project(gpu,s);
    if(!raw && vertices.size()!=n*s.instanceCount) {result.failed=s.instanceCount;return result;}
    for(UINT k=0;k<s.instanceCount;++k) {
        const size_t begin=out.points.size();
        if(begin+n>limit || family.placements.size()>=maxCopies) {result.limited=s.instanceCount-k;break;}
        auto convert=[&](size_t i,SurfacePoint& p) {
            if(!(raw?rawPoint(s,i,p):shadowPoint(vertices[n*k+i],p))) return false;
            p=source.fit.model.convert(p);
            return finitePoint(p) && p.x*p.x+p.y*p.y+p.z*p.z<=500.f*500.f;
        };
        // Reject repeated placements before converting their complete mesh.
        Placement sample;
        bool validCopy=true;
        for(size_t i=0;i<sample.size();++i)
            if(!convert(n*i/sample.size(),sample[i])) {validCopy=false;break;}
        if(!validCopy) {++result.invalid;continue;}
        if(family.has(sample)) {++result.duplicates;continue;}
        out.points.resize(begin+n);
        for(size_t i=0;i<n;++i)
            if(!convert(i,out.points[begin+i])) {validCopy=false;break;}
        if(!validCopy) {++result.invalid;out.points.resize(begin);continue;}
        if(!out.baselineCorners && begin+n>baselineCorners) out.baselineCorners=begin;
        family.placements.push_back(sample);
        ++result.copies;
    }
    return result;
}
}

std::string calibrateShadows(CapturedBatch& frame) {
    auto& out=frame.supplement;
    out={};
    if(frame.shadows.empty()) return "Shadow fit | no shadow snapshots";
    try {
        const Lease lease;
        Device& gpu=*lease;
        std::unordered_map<uint64_t,const SurfacePart*> scenes;
        std::unordered_map<uint64_t,Family> families;
        for(auto& s:frame.draws) if(s.shadowId) {
            auto& f=families[s.shadowId];
            ++f.cameraDraws;
            f.reused|=f.cameraDraws>1 || !s.instances.empty();
        }
        const auto visible=families.size();
        for(auto& part:frame.mesh.parts) if(part.draw<frame.draws.size()) {
            const auto& s=frame.draws[part.draw];
            if(s.shadowId && s.overlay==OverlayBlend::None && !s.cascade) {
                families[s.shadowId].views.push_back(&part);
                if(s.instances.empty()) scenes.emplace(s.shadowId,&part);
            }
        }
        std::map<UINT,LightTile> tiles;
        for(auto& s:frame.shadows) if(s.shadowId && s.cascade && s.instanceCount) {
            auto& tile=tiles[s.cascade];
            auto& f=families[s.shadowId];
            if(!f.stream) f.stream=&s;
            f.reused|=!tile.seen.insert(s.shadowId).second || !s.instances.empty();
            tile.draws.push_back(&s);
        }
        auto hint=[](const Snapshot* s){return s->stride==36 && (s->indices.size()==33375 || s->indices.size()==4206);};
        auto extraHint=[](const Snapshot* s) {
            const auto n=s->indices.size();
            return n==28446 || n==25170 || n==14268 || n==1440;
        };
        std::ostringstream log;
        log<<"Shadow fit | scene slices "<<visible<<" | calibrated slices "<<scenes.size()
           <<" | light draws "<<frame.shadows.size();
        for(auto& [id,tile]:tiles) {
            std::unordered_set<uint64_t> paired;
            // Prefer the layout of the two landmark candidates. Counts
            // affect priority only. They never establish object identity.
            std::stable_sort(tile.draws.begin(),tile.draws.end(),[hint](auto a,auto b) {
                auto priority=[hint](auto p){return hint(p)?0:p->stride==36?1:2;};
                return priority(a)<priority(b);
            });
            for(auto s:tile.draws) {
                if(s->extendedShadow || !s->instances.empty()) continue;
                const auto found=scenes.find(s->shadowId);
                if(found==scenes.end() || tile.pairs>=160) continue;
                if(!paired.insert(s->shadowId).second) {++tile.duplicates;continue;}
                const auto& part=*found->second;
                match(gpu,tile,*s,frame.draws[part.draw],part.source);
            }
            log<<"\nShadow tile "<<id<<" | snapshots "<<tile.draws.size()<<" | matched "<<tile.pairs
               <<" | duplicate matches "<<tile.duplicates<<" | bad scene "<<tile.bad<<" | bad shadow "<<tile.noProgram;
            auto solve=[&](LightSource& source,const char* label) {
                source.fit=shadow::Fit::solve(source.groups);
                const auto& fit=source.fit;
                log<<" | "<<label<<" "<<fit.valid<<" | votes "<<fit.support.size()<<"/"<<source.groups.size()
                   <<" | test rms m "<<fit.heldOut<<" | worst rms m "<<fit.worst;
            };
            solve(tile.shader,"light");
            solve(tile.raw,"vertex");
            unsigned qualified=0;
            for(auto s:tile.draws) {
                auto& f=families.at(s->shadowId);
                if(!tile.shader.fit.valid || !f.cameraDraws || tile.shader.calibrated(*s,false) ||
                   (!f.reused && !s->extendedShadow)) continue;
                if(f.loadCamera(gpu,frame) && qualify(gpu,tile.shader,*s,f)) ++qualified;
            }
            log<<" | extra programs "<<qualified;
#ifdef GW2VR_SIM
            shadow::logBounds(log,frame,id,tile.shader.fit);
#endif
        }
        unsigned shaders=0,staticCount=0,targets=0,landmarks=0,missing=0;
        unsigned duplicates=0,distinct=0,instanced=0,extended=0,unknown=0,limited=0,invalid=0;
        std::map<UINT,OutputStats> byTile;
        std::map<size_t,OutputStats> byCount;
        const size_t limit=frame.expandedShadow ? expandedCorners : baselineCorners;
        std::unordered_set<const Snapshot*> attempted;
        auto facade=[](const Snapshot* s) {
            const auto n=s->indices.size();
            return n==5184 || n==1302 || n==16734 || n==2394 || n==2055;
        };
        // First give each previously unseen baseline stream a chance. Then
        // recover additional placements, checking each against all earlier
        // placements even across independently calibrated cascades.
        for(int pass=0;pass<4;++pass) for(auto& [id,tile]:tiles) for(auto s:tile.draws) {
            auto& f=families.at(s->shadowId);
            const bool baseline=!s->extendedShadow && s->instances.empty() && !f.cameraDraws;
            const bool priority=hint(s);
            const bool focus=priority || extraHint(s) || facade(s);
            if(pass<2) {
                if(!baseline || pass!=(priority?0:1) || !f.placements.empty()) continue;
                attempted.insert(s);
            } else if(pass!=(focus?2:3) || (baseline && attempted.count(s))) continue;
#ifdef GW2VR_SIM
            if(focus && frame.expandedShadow) surveyPlacement(log,gpu,frame,*s,tile.shader);
#endif
            auto record=[&](const Emission& e) {
                byTile[id].record(*s,e);
                if(focus) byCount[s->indices.size()].record(*s,e);
            };
            Emission result;
            if(f.cameraDraws && !f.reused) {
                result.single=s->instanceCount;record(result);continue;
            }
            if(f.cameraDraws && !f.loadCamera(gpu,frame)) {
                ++unknown;result.noCamera=s->instanceCount;record(result);continue;
            }
            if(priority && f.placements.empty()) ++targets;
            const auto old=out.points.size();
            const bool supported=tile.shader.calibrated(*s,false);
            if(supported) {
                result=emitShadow(gpu,*s,tile.shader,false,f,out,limit);
                shaders+=result.copies;
            } else result.unverified=s->instanceCount;
            if((result.unverified || result.failed || result.invalid) && !f.cameraDraws && !f.reused &&
               s->instanceCount==1 && !s->extendedShadow && tile.raw.calibrated(*s,true)) {
                result=emitShadow(gpu,*s,tile.raw,true,f,out,limit);
                staticCount+=result.copies;
            }
            record(result);
            duplicates+=result.duplicates;
            limited+=result.limited;
            invalid+=result.invalid;
            if(f.cameraDraws) distinct+=result.copies;
            if(!s->instances.empty()) instanced+=result.copies;
            if(s->extendedShadow) extended+=result.copies;
            if(extraHint(s) && !frame.expandedShadow) log<<"\nShadow placement | indices "<<s->indices.size()<<" | tile "<<id
                <<" | camera copies "<<f.cameraCopies<<" | added "<<result.copies
                <<" | duplicates "<<result.duplicates<<" | supported "<<supported;
            if(!result.copies) {missing+=!result.duplicates;continue;}
            if(priority) {
                if(f.placements.size()==result.copies) ++landmarks;
                size_t rear=0;
                for(size_t i=old;i<out.points.size();++i) rear+=out.points[i].z<0;
                log<<"\nShadow candidate | indices "<<s->indices.size()<<" | tile "<<id<<" | rear vertices "<<rear;
            }
        }
        if(!out.baselineCorners) out.baselineCorners=out.points.size();
        for(auto& [id,stats]:byTile) {
            log<<"\nShadow results | tile "<<id;
            stats.log(log);
        }
        for(auto& [n,stats]:byCount) {
            log<<"\nShadow hint results | indices "<<n;
            stats.log(log);
        }
        log<<"\nShadow tiers | baseline triangles "<<out.baselineCorners/3
           <<" | extra triangles "<<(out.points.size()-out.baselineCorners)/3<<" | corner limit "<<limit;
        out.indices.resize(out.points.size());
        for(size_t i=0;i<out.indices.size();++i) out.indices[i]=uint32_t(i);
        log<<"\nShadow output | light fits "<<shaders<<" | vertex fits "<<staticCount<<" | excluded "<<missing
           <<" | candidates "<<landmarks<<"/"<<targets<<" | triangles "<<out.indices.size()/3
           <<" | distinct from camera "<<distinct<<" | instanced "<<instanced<<" | extended "<<extended
           <<" | duplicate placements "<<duplicates<<" | unknown camera "<<unknown
           <<" | invalid "<<invalid<<" | limited "<<limited;
        return log.str();
    } catch(...) {
        out={};
        return "Shadow fit unavailable. Primary geometry retained.";
    }
}

} // namespace vr
