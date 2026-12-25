#pragma once
#include "SurfaceDepth.h"
#include "VertexInput.h"
#include "SurfaceMesh.h"
#include "SurfaceTags.h"
#include "SurfacePages.h"
#include <d3d11_1.h>
#include <cmath>
#include <algorithm>

namespace vr {
// A raw D3D depth value only has meaning under the projection which
// produced it. Infer one forward-depth convention from this packet's
// calibrated geometry. Outlier passes must never supply its near plane.
struct SourceProjection {
    float slope{},offset{};
    ClipSource clip{};
    explicit operator bool() const {return slope>=1 && offset<0 && std::isfinite(slope) && std::isfinite(offset);}
    static SourceProjection from(const SurfaceMesh& mesh) {
        SourceProjection candidate{};
        auto matches=[&](const ClipSource& s) {
            return s.valid() && std::abs(candidate.slope-s.zScale)<.00001f &&
                   std::abs(candidate.offset-s.zBias/s.unitsPerMeter)<.002f;
        };
        size_t balance=0;
        for(const auto& part:mesh.parts) {
            const auto& s=part.source;
            if(!s.valid() || s.zBias>=0) continue;
            if(!balance) candidate={s.zScale,s.zBias/s.unitsPerMeter,s};
            if(matches(s)) ++balance;
            else if(balance) --balance;
        }
        // A correct depth convention does not establish the original
        // units or field of view. Vote on those independently so a single
        // earlier draw with the same near plane cannot choose the lens.
        const auto sameClip=[&](const ClipSource& s) {
            return std::abs(s.unitsPerMeter-candidate.clip.unitsPerMeter)<.001f &&
                   std::abs(s.lens.tanX-candidate.clip.lens.tanX)<.0001f &&
                   std::abs(s.lens.tanY-candidate.clip.lens.tanY)<.0001f;
        };
        size_t votes=0,clipVotes=0;
        balance=0;
        for(const auto& part:mesh.parts) if(matches(part.source)) {
            ++votes;
            if(!balance) candidate.clip=part.source;
            if(sameClip(part.source)) ++balance;
            else --balance;
        }
        if(votes<3 || votes<=mesh.parts.size()/2) return {};
        for(const auto& part:mesh.parts)
            if(matches(part.source) && sameClip(part.source)) ++clipVotes;
        if(clipVotes<3 || clipVotes<=mesh.parts.size()/2) candidate.clip={};
        return candidate;
    }
};

// Run the captured position programs, constants and instance transforms
// without altering the game context. The result is geometric coverage,
// not opacity. The matched colour boundaries establish optical change.
// A returned view is scratch space, consumed before the next submission.
class SurfaceReplay {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct ProgramInput {
        std::shared_ptr<Program> program;
        Ptr<ID3D11VertexShader> vs;
        VertexInput input;
    };
    Ptr<ID3D11Device> device_;
    Ptr<ID3D11DepthStencilView> target_;
    Ptr<ID3D11ShaderResourceView> depth_;
    Ptr<ID3D11ShaderResourceView> nativeDepth_;
    // Nearest depth of the surfaces the eyes do NOT draw again, alone. Where
    // one of them lies behind a surface that is drawn again, its paint exists
    // only in the game's picture and must not be thrown away with the other's.
    Ptr<ID3D11DepthStencilView> otherTarget_;
    Ptr<ID3D11ShaderResourceView> otherDepth_;
    bool nativeIsComplete_{},otherIsCurrent_{};
    Ptr<ID3D11RasterizerState> cull_[6];
    std::vector<ProgramInput> programs_;
    UINT width_{},height_{};
    bool resize(UINT w,UINT h) {
        if(w==width_ && h==height_ && depth_) return true;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R32_TYPELESS;
        d.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
        D3D11_DEPTH_STENCIL_VIEW_DESC z{};
        z.Format=DXGI_FORMAT_D32_FLOAT;z.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
        D3D11_SHADER_RESOURCE_VIEW_DESC v{};
        v.Format=DXGI_FORMAT_R32_FLOAT;v.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;v.Texture2D.MipLevels=1;
        Ptr<ID3D11Texture2D> t;
        Ptr<ID3D11DepthStencilView> out;
        Ptr<ID3D11ShaderResourceView> in;
        if(FAILED(device_->CreateTexture2D(&d,nullptr,&t)) ||
           FAILED(device_->CreateDepthStencilView(t.Get(),&z,&out)) ||
           FAILED(device_->CreateShaderResourceView(t.Get(),&v,&in))) return false;
        nativeDepth_.Reset();
        otherTarget_.Reset();otherDepth_.Reset();
        target_=out;depth_=in;width_=w;height_=h;
        return true;
    }
    bool otherPlane() {
        if(otherTarget_ && otherDepth_) return true;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=width_;d.Height=height_;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R32_TYPELESS;
        d.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
        D3D11_DEPTH_STENCIL_VIEW_DESC z{};
        z.Format=DXGI_FORMAT_D32_FLOAT;z.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
        D3D11_SHADER_RESOURCE_VIEW_DESC v{};
        v.Format=DXGI_FORMAT_R32_FLOAT;v.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;v.Texture2D.MipLevels=1;
        Ptr<ID3D11Texture2D> t;
        if(FAILED(device_->CreateTexture2D(&d,nullptr,&t)) ||
           FAILED(device_->CreateDepthStencilView(t.Get(),&z,&otherTarget_)) ||
           FAILED(device_->CreateShaderResourceView(t.Get(),&v,&otherDepth_))) {
            otherTarget_.Reset();otherDepth_.Reset();
            return false;
        }
        return true;
    }
    ProgramInput* binding(const Snapshot& s) {
        for(auto& p:programs_) if(p.program==s.vs && p.input.matches(s.layout)) return &p;
        ProgramInput p;
        p.program=s.vs;
        const auto& code=s.vs->code;
        if(FAILED(device_->CreateVertexShader(code.data(),code.size(),nullptr,&p.vs)) ||
           FAILED(VertexInput::create(device_.Get(),s,&p.input.gpu))) return nullptr;
        p.input.fields=s.layout;
        if(programs_.size()>=128) programs_.erase(programs_.begin());
        programs_.push_back(std::move(p));
        return &programs_.back();
    }
    template<class T> Ptr<ID3D11Buffer> upload(UINT bind,const std::vector<T>& bytes) {
        Ptr<ID3D11Buffer> result;
        if(bytes.empty() || bytes.size()>(48u<<20)/sizeof(T)) return result;
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=UINT(bytes.size()*sizeof(T));d.BindFlags=bind;d.Usage=D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA data{bytes.data(),0,0};
        if(FAILED(device_->CreateBuffer(&d,&data,&result))) return {};
        return result;
    }
    bool submit(ID3D11DeviceContext* ctx,const Snapshot& s,const StreamTicket* ticket,
                ID3D11Buffer* stream,UINT streamBytes,const SurfacePages& data,const SurfacePages::Offset& o,
                ID3D11DeviceContext1* ranged) {
        if(!s.surfaceOnly || !s.vs || s.indices.empty() || s.indices.size()%3 || !s.stride ||
           s.cb.empty() || s.cb.size()%16 || s.cb.size()>65536 ||
           s.cull<D3D11_CULL_NONE || s.cull>D3D11_CULL_BACK ||
           !s.validInputRows()) return false;
        if(s.streamedVB && (!stream || s.streamedVB.get()!=ticket ||
            uint64_t(s.vbOffset)+s.vbBytes>streamBytes)) return false;
        if(*std::max_element(s.indices.begin(),s.indices.end())>=(s.streamedVB?s.vbBytes:s.vb.size())/s.stride) return false;
        auto* p=binding(s);
        if(!p) return false;
        auto& raster=cull_[2*(s.cull-D3D11_CULL_NONE)+unsigned(s.frontCCW)];
        if(!raster) {
            D3D11_RASTERIZER_DESC r{};
            r.CullMode=s.cull;r.FrontCounterClockwise=s.frontCCW;r.FillMode=D3D11_FILL_SOLID;r.DepthClipEnable=TRUE;
            if(FAILED(device_->CreateRasterizerState(&r,&raster))) return false;
        }
        if(data.constants && ranged && o.cb.count[0])
            ranged->VSSetConstantBuffers1(0,1,data.constants.GetAddressOf(),o.cb.first,o.cb.count);
        else {
            auto cb=upload(D3D11_BIND_CONSTANT_BUFFER,s.cb);
            if(!cb) return false;
            ctx->VSSetConstantBuffers(0,1,cb.GetAddressOf());
        }
        ID3D11Buffer* buffers[]={s.streamedVB?stream:data.vertices.Get(),s.instanceStride?data.vertices.Get():nullptr};
        UINT strides[]={s.stride,s.instanceStride},offsets[]={s.streamedVB?s.vbOffset:o.vertices,o.instances};
        ctx->RSSetState(raster.Get());
        ctx->IASetInputLayout(p->input.gpu.Get());
        ctx->IASetVertexBuffers(0,2,buffers,strides,offsets);
        ctx->VSSetShader(p->vs.Get(),nullptr,0);
        if(s.instanceStride) ctx->DrawIndexedInstanced(UINT(s.indices.size()),s.instanceCount,o.indices,0,0);
        else ctx->DrawIndexed(UINT(s.indices.size()),o.indices,0);
        return true;
    }
public:
    unsigned submitted{};
    bool split{};
    ID3D11ShaderResourceView* nativeDepth() const {
        return !split ? nullptr : nativeIsComplete_ ? depth_.Get() : nativeDepth_.Get();
    }
    // Null when every surface is drawn again or none is: then nothing lies hidden.
    ID3D11ShaderResourceView* otherDepth() const {return split && otherIsCurrent_ ? otherDepth_.Get() : nullptr;}
    unsigned otherDraws{};
    ID3D11ShaderResourceView* coverageDepth() const {return submitted?depth_.Get():nullptr;}
    ID3D11ShaderResourceView* render(ID3D11Device* device,ID3D11DeviceContext* ctx,UINT w,UINT h,
        const std::vector<Snapshot>& draws,const StreamTicket* ticket=nullptr,ID3D11Buffer* stream=nullptr,
        const std::vector<uint8_t>& native={},ledger::SurfaceTags* tags=nullptr,
        const SurfacePages* prepared=nullptr) {
        submitted=0;split=false;nativeIsComplete_=false;otherIsCurrent_=false;otherDraws=0;
        if(!device || !ctx || !w || !h || w>4096 || h>4096 || draws.empty() || draws.size()>SurfaceLimits::draws) return nullptr;
        Ptr<ID3D11Device> owner;
        ctx->GetDevice(&owner);
        if(owner.Get()!=device || ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return nullptr;
        if(device_.Get()!=device) {*this=SurfaceReplay{};device_=device;}
        if(!resize(w,h)) return nullptr;
        Ptr<ID3D11DeviceContext1> ranged;
        SurfacePages scratch;
        if(!prepared || !prepared->matches(device,draws)) {
            D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
            const bool offsets=SUCCEEDED(device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS,&options,sizeof(options))) &&
                               options.ConstantBufferOffsetting;
            if(!scratch.build(device,draws,offsets,false)) return nullptr;
            prepared=&scratch;
        }
        const auto& inputs=*prepared;
        if(inputs.constants) ctx->QueryInterface(IID_PPV_ARGS(&ranged));
        D3D11_BUFFER_DESC desc{};
        if(stream) stream->GetDesc(&desc);
        // This pass is scheduled only at the XR worker's import boundary.
        ctx->ClearState();
        struct End { ID3D11DeviceContext* ctx; ~End(){ctx->ClearState();} } end{ctx};
        ctx->ClearDepthStencilView(target_.Get(),D3D11_CLEAR_DEPTH,1,0);
        if(tags && !tags->ready(ctx,w,h,UINT(draws.size()))) {tags->reset();tags=nullptr;}
        auto bind=[&]{
            if(tags) tags->bind(target_.Get());
            else ctx->OMSetRenderTargets(0,nullptr,target_.Get());
        };
        bind();
        D3D11_VIEWPORT vp{0,0,float(w),float(h),0,SurfaceDepth::end};
        ctx->RSSetViewports(1,&vp);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetIndexBuffer(inputs.indices.Get(),DXGI_FORMAT_R32_UINT,0);
        const bool classified=native.size()==draws.size();
        auto pass=[&](bool eye) {
            for(size_t i=0;i<draws.size();++i) {
                if((classified && native[i]!=0)!=eye) continue;
                if(tags) tags->draw(UINT(i));
                if(submit(ctx,draws[i],ticket,stream,desc.ByteWidth,inputs,inputs.rows[i],ranged.Get())) ++submitted;
            }
        };
        // Save the exact depth of successfully prepared eye materials,
        // then continue the same depth test for unsupported draws.
        if(classified) pass(true);
        // Most busy frames replay every accepted surface. In that case
        // both planes are identical. A second full-size copy would simply
        // duplicate the 32-bit coverage image for every world refresh.
        if(submitted && submitted==draws.size()) {
            nativeIsComplete_=split=true;
            return depth_.Get();
        }
        if(submitted) {
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            Ptr<ID3D11Resource> src,dst;
            target_->GetResource(&src);
            if(!nativeDepth_) {
                D3D11_TEXTURE2D_DESC t{};
                t.Width=w;t.Height=h;t.Format=DXGI_FORMAT_R32_FLOAT;
                t.ArraySize=t.MipLevels=t.SampleDesc.Count=1;t.BindFlags=D3D11_BIND_SHADER_RESOURCE;
                Ptr<ID3D11Texture2D> copy;
                if(SUCCEEDED(device_->CreateTexture2D(&t,nullptr,&copy)))
                    device_->CreateShaderResourceView(copy.Get(),nullptr,&nativeDepth_);
            }
            if(nativeDepth_) {
                nativeDepth_->GetResource(&dst);
                ctx->CopyResource(dst.Get(),src.Get());
                split=true;
            }
            bind();
        }
        const auto drawnAgain=submitted;
        pass(false);
        // The few surfaces left to the game's picture once more, by themselves:
        // a clear and their own depth-only draws, once per scene.
        if(split && submitted>drawnAgain && otherPlane()) {
            ctx->ClearDepthStencilView(otherTarget_.Get(),D3D11_CLEAR_DEPTH,1,0);
            ctx->OMSetRenderTargets(0,nullptr,otherTarget_.Get());
            for(size_t i=0;i<draws.size();++i)
                if(!native[i] && submit(ctx,draws[i],ticket,stream,desc.ByteWidth,inputs,inputs.rows[i],ranged.Get()))
                    ++otherDraws;
            otherIsCurrent_=otherDraws!=0;
        }
        return submitted?depth_.Get():nullptr;
    }
};
}
