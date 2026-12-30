// An offline source device. The worker creates its own private WARP device.
// All shaders, constant data, indices and camera samples are authored here.
#include "DrawFixture.h"
#include "TestDevice.h"
#include "AnimationCapture.h"
#include "GeometryStart.h"
#include "DrawCensus.h"
#include "CalibrationCache.h"
#include <cstdlib>
#include <string>
#include <DirectXMath.h>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <stdexcept>

namespace vr {
// The query and all successful reads are real. A test can delay a particular
// read even after the event, including the very last, moving vertex stream.
struct PoseReadbackTest {
    ID3D11DeviceContext* context;
    UINT delay{},reads{},mapped{},unmapped{},queries{},busy{};
    HRESULT event=S_FALSE,last=S_OK;
    bool holdTextures{};
    unsigned held{};
    HRESULT GetData(ID3D11Query* q,void* dst,UINT bytes,UINT flags) {
        ++queries;
        return event=context->GetData(q,dst,bytes,flags);
    }
    HRESULT Map(ID3D11Resource* b,UINT index,D3D11_MAP type,UINT flags,D3D11_MAPPED_SUBRESOURCE* m) {
        ++reads;
        if(holdTextures) {
            D3D11_RESOURCE_DIMENSION dimension{};
            b->GetType(&dimension);
            if(dimension==D3D11_RESOURCE_DIMENSION_TEXTURE2D) {
                ++held;
                return last=DXGI_ERROR_WAS_STILL_DRAWING;
            }
        }
        if(mapped+1==delay) {
            delay=0;
            return last=DXGI_ERROR_WAS_STILL_DRAWING;
        }
        last=context->Map(b,index,type,flags,m);
        if(last==DXGI_ERROR_WAS_STILL_DRAWING) ++busy;
        if(SUCCEEDED(last)) ++mapped;
        return last;
    }
    void Unmap(ID3D11Resource* b,UINT index) {
        context->Unmap(b,index);
        ++unmapped;
    }
    bool poll(AnimationCapture& c) {
        c.collect(this);
        for(const auto& p:c.ring_) if(p.waiting) return true;
        return false;
    }
    // Simulate future host callbacks only for packets the real producer
    // retained. A dropped packet has nothing to poll and fails immediately.
    void advance(AnimationCapture& c,bool throughDelay=false) {
        const auto start=GetTickCount64();
        while(poll(c)) {
            if(throughDelay && !delay) return;
            if(GetTickCount64()-start>=AnimationFrame::lifetime)
                throw std::runtime_error("Readback retained beyond its own expiry");
            Sleep(1);
        }
        if(throughDelay) throw std::runtime_error("Injected busy read dropped or published the packet");
    }
    // Whether a pose of the newest scene was sent on before that was read.
    bool ahead(AnimationCapture& c) {
        c.collect(this);
        for(const auto& p:c.ring_) if(p.waiting && !p.opening && p.feed==c.source_) return p.released!=0;
        throw std::runtime_error("The pose of an unread scene was not kept");
    }
    // Small packets of the newest scene that still wait for it.
    unsigned smallOnes(AnimationCapture& c) {
        c.collect(this);
        unsigned n=0;
        for(const auto& p:c.ring_) n+=p.waiting && p.compact && p.feed==c.source_;
        return n;
    }
    // Staging buffers for cloth that small packets can use again.
    size_t spare(const AnimationCapture& c) const {
        size_t bytes=0;
        for(const auto& p:c.ring_) if(p.compact || !p.waiting) bytes+=p.pool.retainedBytes();
        return bytes;
    }
    void trace() const {
        std::printf("Pose query %08lX (%u polls), read %08lX (%u calls, %u busy), mapped %u, unmapped %u.\n",
                    static_cast<unsigned long>(event),queries,static_cast<unsigned long>(last),reads,busy,mapped,unmapped);
    }
};
}

namespace {
using namespace DirectX;
using Microsoft::WRL::ComPtr;
static_assert([]{
    using Bounds=vr::PlayerGeometry;
    using Budget=Bounds::Inspection;
    Budget input{};
    constexpr UINT prefix=2048*56,whole=2331*56,more=whole-prefix;
    UINT n=prefix;
    if(!input.reserve(n,whole,more) || n!=whole || input.extra!=more || input.bytes!=whole)return false;
    n=prefix;
    if(!input.reserve(n,whole,more-1) || n!=prefix || input.extra!=more)return false;
    if(!input.reserve(n,0,UINT_MAX) || n!=prefix)return false;
    if(!input.reserve(n,Bounds::maxPiece+1,UINT_MAX) || n!=prefix)return false;
    input.extra=Bounds::maxBytes-more+1;
    if(!input.reserve(n,whole,UINT_MAX) || n!=prefix)return false;
    input.extra=0;
    input.bytes=Budget::limit-whole+1;
    if(!input.reserve(n,whole,UINT_MAX) || n!=prefix || input.extra)return false;
    if(input.reserve(n,whole,UINT_MAX))return false;
    input={};
    input.count=Bounds::maxInputs;
    if(input.reserve(n,whole,UINT_MAX))return false;
    n=0;
    input={};
    return !input.reserve(n,whole,UINT_MAX);
}(),"Failed to bound the additional per-scene copy for sparse vertex streams");
static_assert(vr::DrawBatch::programFits(2048,16u<<20,256));
static_assert(vr::DrawBatch::programFits(32767,(96u<<20)-256,256));
static_assert(!vr::DrawBatch::programFits(32768,0,256));
static_assert(!vr::DrawBatch::programFits(512,(96u<<20)-255,256));
static_assert(!vr::DrawBatch::programFits(0,SIZE_MAX,256));
static_assert(vr::DrawBatch::layoutFits(1024,512u<<10,512));
static_assert(vr::DrawBatch::layoutFits(8191,(8u<<20)-512,512));
static_assert(!vr::DrawBatch::layoutFits(8192,0,512));
static_assert(!vr::DrawBatch::layoutFits(2048,(8u<<20)-511,512));
static_assert(!vr::DrawBatch::layoutFits(0,SIZE_MAX,512));
// A calibration draw materializes every corner. A calibrated draw uploads
// a single triangle list and can repeat it with independent placements.
static_assert([]{
    vr::GeometryBudget b{};
    if(b.fits(3,6'000'000) || b.fits(0,6) || b.fits(6,5) || b.fits(9,6) ||
       b.fits(6,UINT64_MAX) || !b.fits(300,1'200'000) || b.fits(300,1'200'300)) return false;
    b.separated=true;
    if(!b.fits(300,2'400'000) || b.fits(300,2'400'300) || b.fits(1'200'003,1'200'003)) return false;
    for(unsigned i=0;i<10;++i) {
        if(!b.fits(300'000,2'400'000)) return false;
        b.add(300'000,2'400'000);
    }
    if(b.fits(300,600) || !b.fits(300,300) || !b.overlayFits(300)) return false;
    for(unsigned i=0;i<7;++i) b.add(1'050'000,1'050'000);
    if(b.overlayFits(6) || b.fits(150'003,150'003) || !b.fits(150'000,150'000)) return false;
    b.add(150'000,150'000);
    return !b.fits(6,6) && !b.overlayFits(UINT64_MAX) && b.invoked()==31'500'000;
}());
static_assert(vr::SurfaceLimits::accepts(570,999996,3));
static_assert(!vr::SurfaceLimits::accepts(vr::SurfaceLimits::draws,0,3));
static_assert(!vr::SurfaceLimits::accepts(1,vr::SurfaceLimits::elements-1,3));
static_assert(vr::SurfaceLimits::accepts(424,250000,1000000,64,115200));
static_assert(!vr::SurfaceLimits::accepts(424,250000,vr::SurfaceLimits::expanded-1,64,115200));
static_assert(!vr::SurfaceLimits::accepts(424,vr::SurfaceLimits::elements,0,3,3));
static_assert(!vr::SurfaceLimits::accepts(424,250000,0,3,UINT64_MAX));
static_assert(!vr::SurfaceLimits::accepts(1,3,UINT64_MAX));
using namespace drawfixture;

// Make the early pass while an older capture is still being prepared.
// The receiving lane must own its data even after the source changes,
// a frame goes uncaptured, or a second reception is attempted.
void normalPrelude(ID3D11Device* device=nullptr) {
    Fixture f(device);
    auto* ctx=f.ctx.Get();
    D3D11_TEXTURE2D_DESC d{};
    d.Width=width;d.Height=height;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> normal,z;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11DepthStencilView> depth;
    expect(SUCCEEDED(f.device->CreateTexture2D(&d,nullptr,&normal)) &&
           SUCCEEDED(f.device->CreateRenderTargetView(normal.Get(),nullptr,&target)),"Pre-light target");
    d.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    expect(SUCCEEDED(f.device->CreateTexture2D(&d,nullptr,&z)) &&
           SUCCEEDED(f.device->CreateDepthStencilView(z.Get(),nullptr,&depth)),"Pre-light depth");
    ctx->OMSetRenderTargets(1,target.GetAddressOf(),depth.Get());
    UINT offset=0;
    ctx->IASetVertexBuffers(1,1,f.vertices.GetAddressOf(),&stride,&offset);
    const UINT pixelBytes[4]{7,2,0,1};
    auto constants=f.buffer(D3D11_BIND_CONSTANT_BUFFER,sizeof pixelBytes,pixelBytes);
    ctx->PSSetConstantBuffers(0,1,constants.GetAddressOf());
    auto vertex=std::make_shared<vr::Program>();
    auto pixel=std::make_shared<vr::PixelProgram>();
    pixel->constants=1;
    vr::PixelProgram colour{};
    colour.textures=1u<<14;
    const vr::NormalMatch::Shape shape{6,0,0,2,0};
    vr::NormalPrelude early;
    auto fields=std::make_shared<std::vector<vr::Attribute>>();
    fields->push_back({"POSITION",0,DXGI_FORMAT_R32G32_FLOAT,0,0,0});
    auto input=[&](auto*,auto*,UINT,vr::NormalDraw& draw) {
        draw.vertex=vertex;
        draw.layout=fields;
    };
    auto observe=[&] {
        early.matches.observe(ctx,shape,width,height,input,[&](auto*){return pixel;},
                              early.vertices,early.pixels);
        expect(!early.matches.empty(),"Did not see the normal draw before capture");
    };
    vr::NormalMatch capture;
    vr::ConstantReadback vertices,pixels;
    observe();
    early.endFrame();
    expect(!early.transfer(capture,vertices,pixels),"Accepted a different frame's data");
    observe();
    expect(early.transfer(capture,vertices,pixels) && early.matches.empty() &&
           !early.transfer(capture,vertices,pixels),"Normal data was consumed more than once");
    const UINT replacement[4]{9,3,4,2};
    ctx->UpdateSubresource(constants.Get(),0,nullptr,replacement,0,0);
    observe();
    expect(!early.transfer(capture,vertices,pixels),"Overwrote in-flight normal data");
    early.endFrame();
    expect(!capture.find(ctx,shape,*vertex,colour).programs,"Matched without identifying the game's light input");
    capture.select(normal.Get());
    auto changed=shape;
    ++changed.copies;
    expect(!capture.find(ctx,changed,*vertex,colour).programs,"Mismatched instance counts");
    offset=stride;
    ctx->IASetVertexBuffers(1,1,f.vertices.GetAddressOf(),&stride,&offset);
    auto match=capture.find(ctx,shape,*vertex,colour);
    expect(bool(match.programs),"Did not link the repacked placements");
    capture.reset();
    f.waitHost();
    vr::ConstantReadback::Reader<ID3D11DeviceContext> v(ctx),p(ctx);
    auto inputs=match.resolve(v,p);
    expect(inputs && inputs->ps.size()==sizeof pixelBytes &&
           !std::memcmp(inputs->ps.data(),pixelBytes,sizeof pixelBytes),"Pre-light program read another frame");
    observe();observe();
    early.matches.select(normal.Get());
    expect(!early.matches.find(ctx,shape,*vertex,colour).programs,"Accepted two possible source materials");
    early.clear();

    // A regular DrawIndexed has no placement stream. Slot 1 may be
    // left over from grass. Never interpret it as part of this surface.
    const vr::NormalMatch::Shape single{6,0,0,0,0};
    const auto observeSingle=[&] {
        early.matches.observe(ctx,single,width,height,input,[&](auto*){return pixel;},early.vertices,early.pixels);
    };
    {
        const UINT notUsed=16;
        ctx->IASetVertexBuffers(1,1,f.vertices.GetAddressOf(),&stride,&notUsed);
        observeSingle();
        early.matches.select(normal.Get());
        ID3D11Buffer* empty=nullptr;
        ctx->IASetVertexBuffers(1,1,&empty,&stride,&offset);
        auto paired=early.matches.find(ctx,single,*vertex,colour);
        expect(paired.programs && paired.programs->ordinary,"Lost a single-stream lighting draw to unused instance state");
        expect(!early.matches.find(ctx,shape,*vertex,colour).programs,"An ordinary draw lit an instanced one");
        ctx->IASetIndexBuffer(f.indices.Get(),DXGI_FORMAT_R16_UINT,0);
        expect(!early.matches.find(ctx,single,*vertex,colour).programs,"Used a different index window for a surface");
        ctx->IASetIndexBuffer(f.indices.Get(),DXGI_FORMAT_R16_UINT,2);
        early.clear();
        observeSingle();observeSingle();
        early.matches.select(normal.Get());
        expect(!early.matches.find(ctx,single,*vertex,colour).programs,"An ambiguous ordinary draw supplied a normal");
        early.clear();
        // Repeated trees share buffers, lenses, textures and shaders.
        // Each tree still has to match its own position and pixel inputs.
        {
            vertex->projection={0,8,5};
            vr::Program scene;
            scene.projection={4,9,0};
            float a[8][4]{};
            for(unsigned i=0;i<4;++i) a[i][i]=1;
            for(unsigned i=0;i<3;++i) a[5+i][i]=1;
            auto transforms=f.buffer(D3D11_BIND_CONSTANT_BUFFER,sizeof a,a);
            ctx->VSSetConstantBuffers(0,1,transforms.GetAddressOf());
            auto place=[&](float t,UINT tag) {
                a[5][3]=t;
                ctx->UpdateSubresource(transforms.Get(),0,nullptr,a,0,0);
                UINT values[]{tag,10,2,1};
                ctx->UpdateSubresource(constants.Get(),0,nullptr,values,0,0);
                observeSingle();
            };
            place(1.f,9);place(17.f,43);place(82.f,12);place(82.f,33);
            early.matches.select(normal.Get());
            auto options=early.matches.find(ctx,single,scene,colour);
            expect(options.programs && options.alternatives && options.alternatives->size()==3,
                   "Did not retain alternative transforms");
            f.waitHost();
            // Busy during candidate selection, and after selection when
            // the second tree's pixel constants are still on the GPU.
            for(unsigned delay:{1u,2u}) {
                auto retry=options;
                std::vector<uint8_t> cb(16*9);
                a[5][3]=17;
                std::memcpy(cb.data(),a[5],48);
                std::memcpy(cb.data()+64,a,64);
                vr::PoseReadbackTest reads{ctx,delay};
                using Wait=vr::NormalMatch::Pending::Wait;
                Wait wait;
                const auto poll=[&] {
                    vr::ConstantReadback::Reader<vr::PoseReadbackTest> vs(&reads),ps(&reads);
                    return retry.resolve(vs,ps,scene.projection,cb,&wait);
                };
                expect(!poll() && !reads.delay && reads.mapped==reads.unmapped,"Mapped a busy normal page");
                expect(wait==(delay==1?Wait::Vertex:Wait::Pixel),"Wrong busy signal for normal page");
                expect(retry.programs && retry.alternatives,"Transient GPU delay discarded the normal candidates");
                const auto solved=poll();
                expect(solved && solved->ps.at(0)==43 && !retry.programs && wait==Wait::None && reads.mapped==reads.unmapped,
                       "Retry lost or mismatched the second tree's shading");
                retry=options;
                retry.vertex.page=nullptr;
                expect(!poll() && !retry.programs && wait==Wait::None,"Invalid normal page would delay the world forever");
            }
            vr::ConstantReadback::Reader<ID3D11DeviceContext> vs(ctx),ps(ctx);
            auto solve=[&](float t,bool shift=false,bool shortBlock=false) {
                auto choices=options;
                std::vector<uint8_t> cb(16*9);
                a[5][3]=t;
                std::memcpy(cb.data(),a[5],48);
                std::memcpy(cb.data()+64,a,64);
                if(shift) cb[64]^=1;
                if(shortBlock) cb.resize(64);
                return choices.resolve(vs,ps,scene.projection,cb);
            };
            auto second=solve(17);
            auto first=solve(1);
            expect(second && first && second!=first && first->ps.at(0)==9 && second->ps.at(0)==43,
                   "Mixed up two objects with different transforms");
            expect(!solve(82) && !solve(10) && !solve(17,true) && !solve(17,false,true),
                   "Selected a duplicate, absent or incompatible transform");
            vertex->projection={};
            ctx->VSSetConstantBuffers(0,1,f.constants.GetAddressOf());
        }
        early.clear();
        // Never let new terrain claims evict an otherwise matching
        // instanced batch that the game submits later.
        for(size_t j=0;j<=vr::NormalMatch::ordinaryCandidates;++j) observeSingle();
        ctx->IASetVertexBuffers(1,1,f.vertices.GetAddressOf(),&stride,&offset);
        observe();
        early.matches.select(normal.Get());
        expect(bool(early.matches.find(ctx,shape,*vertex,colour).programs),"Ordinary meshes displaced an instance batch");
        early.clear();
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        observeSingle();
        expect(early.matches.empty(),"A non-triangle list fed a regular material");
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D11_BUFFER_DESC dyn{};
        dyn.Usage=D3D11_USAGE_DYNAMIC;dyn.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        dyn.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;dyn.ByteWidth=1024;
        ComPtr<ID3D11Buffer> moving;
        expect(SUCCEEDED(f.device->CreateBuffer(&dyn,nullptr,&moving)),"Mutable vertices");
        ctx->IASetVertexBuffers(0,1,moving.GetAddressOf(),&stride,&stride);
        observeSingle();
        expect(early.matches.empty(),"A mutable stream entered ordinary surface matching");
        ctx->IASetVertexBuffers(0,1,f.vertices.GetAddressOf(),&stride,&stride);
    }

    // A common material reads colour and a normal in the first pass,
    // then only colour and the scene lighting in the second. Slot 1 is
    // already unbound when the colour draw arrives.
    D3D11_SAMPLER_DESC desc{};
    desc.AddressU=desc.AddressV=desc.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    desc.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
    desc.ComparisonFunc=D3D11_COMPARISON_NEVER;
    desc.MaxLOD=4;
    ComPtr<ID3D11SamplerState> point;
    expect(SUCCEEDED(f.device->CreateSamplerState(&desc,&point)),"Normal sampler");
    pixel->textures=pixel->samplers=3;
    colour.textures=(1u<<14)|1u;colour.samplers=1;
    ID3D11ShaderResourceView* both[]={f.depth.Get(),f.depth.Get()};
    ID3D11SamplerState* states[]={point.Get(),point.Get()};
    ctx->PSSetShaderResources(0,2,both);ctx->PSSetSamplers(0,2,states);
    // A late candidate must remain reachable even after the old 192 slots.
    for(UINT i=0;i<220;++i) {
        auto other=shape;
        other.first=i+1;
        early.matches.observe(ctx,other,width,height,input,[&](auto*){return pixel;},
                              early.vertices,early.pixels);
    }
    observe();
    early.matches.select(normal.Get());
    both[1]=nullptr;states[1]=nullptr;
    ctx->PSSetShaderResources(0,2,both);ctx->PSSetSamplers(0,2,states);
    auto separate=early.matches.find(ctx,shape,*vertex,colour);
    expect(separate.programs && separate.maps==2 && separate.states==2 &&
           !vr::NormalMatch::compatible(*separate.programs,*vertex,colour),"Lost separate normal binding");
    auto declined=separate;
    early.matches.complete(declined,[](auto*){return std::shared_ptr<vr::TransientImage>{};});
    expect(!declined.resolve(v,p),"Resolved a normal shader without its map");
    auto tile=std::make_shared<vr::TransientImage>();
    early.matches.complete(separate,[&](auto* srv){return srv==f.depth.Get()?tile:nullptr;});
    expect(separate.programs && vr::NormalMatch::compatible(*separate.programs,*vertex,colour) &&
           separate.programs->extra->maps[1]==tile && separate.programs->extra->states[1].MaxLOD==4,
           "Did not preserve the first pass texture and sampler");
    both[0]=nullptr;
    ctx->PSSetShaderResources(0,1,both);
    expect(!early.matches.find(ctx,shape,*vertex,colour).programs,"Accepted a missing shared binding");
    early.matches.reset();
    f.waitHost();
    auto ready=separate.resolve(v,p);
    expect(ready && ready->layout==fields,"Lost a complete normal or its layout before publication");
    // The normal shader of a layered material can read two independent
    // texture/sampler pairs missing from the colour pass, and another
    // pair which the colour draw must prove identical even at t7/s7.
    auto layered=std::make_shared<vr::PixelProgram>(*pixel);
    layered->textures=layered->samplers=(1u<<1)|(1u<<3)|(1u<<6)|(1u<<7);
    const auto shared=(1u<<3)|(1u<<7);
    const auto missing=(1u<<1)|(1u<<6);
    colour.textures=(1u<<14)|shared;colour.samplers=shared;
    for(UINT slot:{1u,3u,6u,7u}) {
        ctx->PSSetShaderResources(slot,1,f.depth.GetAddressOf());
        ctx->PSSetSamplers(slot,1,point.GetAddressOf());
    }
    early.matches.observe(ctx,shape,width,height,input,[&](auto*){return layered;},
                          early.vertices,early.pixels);
    early.matches.select(normal.Get());
    for(UINT slot:{1u,6u}) {
        ctx->PSSetShaderResources(slot,1,both);
        ctx->PSSetSamplers(slot,1,states+1);
    }
    auto combined=early.matches.find(ctx,shape,*vertex,colour);
    expect(combined.programs && combined.maps==missing && combined.states==missing &&
           combined.programs->layered(),"Lost a layered normal input");
    ctx->PSSetShaderResources(7,1,both);
    expect(!early.matches.find(ctx,shape,*vertex,colour).programs,"Ignored missing t7");
    ctx->PSSetShaderResources(7,1,f.depth.GetAddressOf());
    ctx->PSSetSamplers(7,1,states+1);
    expect(!early.matches.find(ctx,shape,*vertex,colour).programs,"Ignored missing s7");
    auto shortRead=combined;
    unsigned requested=0;
    early.matches.complete(shortRead,[&](auto*){return ++requested==1?tile:nullptr;});
    expect(requested==2 && !shortRead.resolve(v,p),"A partial normal material escaped");
    early.matches.complete(combined,[&](auto*){return tile;});
    expect(combined.programs && vr::NormalMatch::compatible(*combined.programs,*vertex,colour) &&
           combined.programs->extra->maps[6]==tile && combined.programs->extra->samplers==missing,
           "An extended normal binding was not retained");
    early.matches.reset();
    f.waitHost();
    expect(bool(combined.resolve(v,p)),"Lost a layered shader on publication");
}

// Compare against the previous one-resource-per-constant path, including
// DISCARD of the original D3D buffer between two uses of the same binding.
void packedConstants(ID3D11Device* device=nullptr) {
    Fixture f(device);
    auto* c=f.ctx.Get();
    constexpr UINT widths[]{16,80,256,768,2048,2048,2592,4096,65536};
    constexpr UINT n=384;
    using Buffer=ComPtr<ID3D11Buffer>;
    Buffer source[std::size(widths)];
    for(UINT i=0;i<std::size(widths);++i) {
        D3D11_BUFFER_DESC d{};
        d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;d.ByteWidth=widths[i];
        d.Usage=D3D11_USAGE_DYNAMIC;d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        expect(SUCCEEDED(f.device->CreateBuffer(&d,nullptr,&source[i])),"Dynamic constants");
    }
    vr::ConstantReadback pages;
    vr::StagePool direct;
    std::vector<Buffer> single(n);
    std::vector<vr::ConstantReadback::Range> ranges(n);
    std::vector<std::vector<uint8_t>> original(n),packed(n);
    std::vector<double> timing[2];
    for(UINT round=0;round<10;++round) {
        pages.reset();
        for(UINT i=0;i<n;++i) {
            const auto k=round==9?4:i%std::size(widths);
            auto* cb=source[k].Get();
            D3D11_MAPPED_SUBRESOURCE m{};
            expect(c->Map(cb,0,D3D11_MAP_WRITE_DISCARD,0,&m)==S_OK,"Discard constants");
            for(UINT j=0;j<widths[k]/4;++j)
                static_cast<UINT*>(m.pData)[j]=((round+1)*n+i)*65537+j;
            c->Unmap(cb,0);
            if(!round || round==9) {
                single[i].Reset();
                expect(direct.buffer(f.device.Get(),widths[k],single[i]),"Single resource");
            }
            c->CopyResource(single[i].Get(),cb);
            ranges[i]={};
            expect(pages.copy(f.device.Get(),c,cb,widths[k],ranges[i]),"Constant page");
        }
        f.waitHost();
        expect(pages.count()==(round==9?1u:4u),"Unexpected number of constant pages");
        for(UINT pass=0;pass<2;++pass) {
            const auto grouped=(pass+round)&1;
            vr::PoseReadbackTest reads{c};
            const auto start=std::chrono::steady_clock::now();
            if(grouped) {
                vr::ConstantReadback::Reader<vr::PoseReadbackTest> src(&reads);
                for(UINT i=0;i<n;++i)
                    expect(src.read(ranges[i],packed[i])==S_OK,"Read packed constants");
            } else for(UINT i=0;i<n;++i) {
                D3D11_MAPPED_SUBRESOURCE m{};
                expect(reads.Map(single[i].Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m)==S_OK,"Read single constants");
                const auto* bytes=static_cast<const uint8_t*>(m.pData);
                original[i].assign(bytes,bytes+ranges[i].bytes);
                reads.Unmap(single[i].Get(),0);
            }
            const auto elapsed=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count();
            if(round>=2 && round<9)timing[grouped].push_back(elapsed);
            expect(reads.mapped==reads.unmapped && reads.mapped==(grouped?pages.count():n),"Unexpected map count");
        }
        for(UINT i=0;i<n;++i) {
            unsigned a{},b{};
            std::memcpy(&a,packed[i].data(),4);std::memcpy(&b,packed[i].data()+packed[i].size()-4,4);
            expect(original[i]==packed[i] && a==((round+1)*n+i)*65537 && b==a+packed[i].size()/4-1,
                   "Constant snapshot changed across a DISCARD");
        }
        if(!round) {
            // The normal pass occupies the beginning of page zero. A
            // later colour call may reference any of those earlier rows.
            // On a busy third page even page zero must be surrendered.
            for(UINT delay:{3u,0u}) {
                vr::PoseReadbackTest reads{c,delay};
                {
                    vr::ConstantReadback::PairedReader<vr::PoseReadbackTest> src(&reads,pages);
                    std::vector<uint8_t> colour;
                    for(UINT i=0;i<n;++i) {
                        const auto hr=src.read(ranges[i],colour);
                        if(delay && hr==DXGI_ERROR_WAS_STILL_DRAWING) break;
                        expect(hr==S_OK && colour==original[i],"Changed colour constants");
                        const auto j=i%16;
                        const uint8_t* normal=nullptr;
                        expect(src.get(ranges[j],normal)==S_OK && normal &&
                               !std::memcmp(normal,original[j].data(),original[j].size()),"Changed normal constants");
                        expect(reads.mapped-reads.unmapped<=2,"More than two constant pages held");
                    }
                }
                expect(!reads.delay && reads.mapped==reads.unmapped &&
                       reads.mapped==(delay?delay-1:pages.count()),"Repeated or leaked a paired page mapping");
            }
        }
    }
    for(auto& group:timing)std::sort(group.begin(),group.end());
    std::printf("PASS: 384 mixed uniforms, 4 pages, identical through DISCARD. Median CPU read us %.1f direct %.1f packed.\n",
                timing[0][3],timing[1][3]);
}

// Intervening game frames can draw the same mesh many times, with
// different targets, materials and purposes. Exercise real D3D11 state
// capture and asynchronous readback, including a roster change in flight.
void posePasses(ID3D11Device* sourceDevice=nullptr) {
    Fixture f(sourceDevice);
    auto* c=f.ctx.Get();
    ComPtr<ID3D11RenderTargetView> color;
    ComPtr<ID3D11DepthStencilView> z;
    D3D11_TEXTURE2D_DESC d{};
    d.Width=width;d.Height=height;
    d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> t;
    expect(SUCCEEDED(f.device->CreateTexture2D(&d,nullptr,&t)) &&
           SUCCEEDED(f.device->CreateRenderTargetView(t.Get(),nullptr,&color)),"Pose color");
    d.Format=DXGI_FORMAT_D32_FLOAT;d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    expect(SUCCEEDED(f.device->CreateTexture2D(&d,nullptr,t.ReleaseAndGetAddressOf())) &&
           SUCCEEDED(f.device->CreateDepthStencilView(t.Get(),nullptr,&z)),"Pose depth");
    c->OMSetRenderTargets(1,color.GetAddressOf(),z.Get());
    D3D11_DEPTH_STENCIL_DESC dept{};
    dept.DepthEnable=TRUE;dept.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
    dept.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
    ComPtr<ID3D11DepthStencilState> transparent;
    expect(SUCCEEDED(f.device->CreateDepthStencilState(&dept,&transparent)),"Pose read-only depth");
    f.moment.moment=good_render::MOMENT_WORLD_FINISHED;
    vr::WalkAvatar avatar{};
    avatar.valid=true;
    const auto body=[](float x) {
        vr::Snapshot s;
        s.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,0});
        s.stride=stride;
        s.cb.resize(2048);
        for(unsigned j=0;j<8;++j) {
            const float a[12]={1,0,0,x, 0,1,0,float(j*3), 0,0,1,25};
            std::memcpy(s.cb.data()+16*(19+j*4),a,sizeof a);
        }
        return s;
    };
    auto one=body(-100),two=body(100);
    auto uniforms=f.buffer(D3D11_BIND_CONSTANT_BUFFER,UINT(one.cb.size()),one.cb.data());
    auto capture=std::make_unique<vr::AnimationCapture>();
    auto remember=[&](vr::Snapshot& s) {
        capture->remember(c,s,f.vertices.Get(),f.indices.Get(),f.vs.Get(),f.layout.Get(),stride,2,
                          fixtureCount,3,1,DXGI_FORMAT_R16_UINT,UINT(s.cb.size()),true);
    };
    unsigned serial{};
    auto start=[&](bool crowd,bool selected,bool late=false) {
        capture->scene(f.device.Get(),++serial,true,{});
        remember(one);
        if(crowd) remember(two);
        capture->end(f.moment,true,avatar);
        auto& feed=*capture->feed();
        expect(one.animationSlot==1 && (!crowd || (two.animationSlot==2 && feed.repeated.size()==1)),
               "No repeated pose slots");
        feed.locate(crowd ? std::vector<vr::Snapshot>{one,two} : std::vector<vr::Snapshot>{one},
                    GetTickCount64(),nullptr);
        feed.selected[1]=1;
        feed.selected[2]=crowd && selected;
        if(!late) feed.ready.store(true);
        capture->start(c);
        expect(capture->active(),"Pose observer did not start");
    };
    // Unlike an accepted draw, these have no matching argument tuple
    // in the actor capture. The input layout is still bound throughout.
    if(!sourceDevice) {
        start(false,false);
        const auto startedAt=std::chrono::steady_clock::now();
        for(unsigned round=0;round<8;++round)
            for(unsigned n=0;n<5000;++n)
                capture->observe(c,n%2?fixtureCount:3*(n+2),n+30,INT(n%23)-10);
        const auto elapsed=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-startedAt).count();
        std::printf("Actor filter, 5000 irrelevant calls, %.1f us.\n",elapsed/8);
        capture->end(f.moment,true,avatar);
        vr::PoseReadbackTest idle{c};
        expect(!idle.poll(*capture) && !idle.queries,"Irrelevant draws scheduled a pose readback");
    }
    auto submit=[&](float x) {
        auto s=body(x);
        c->UpdateSubresource(uniforms.Get(),0,nullptr,s.cb.data(),0,0);
        c->VSSetConstantBuffers(0,1,uniforms.GetAddressOf());
        capture->observe(c,fixtureCount,3,1);
    };
    vr::PoseReadbackTest check{c};
    auto end=[&]() {
        capture->feed()->ready.store(true);
        capture->end(f.moment,true,avatar);
        f.waitHost();
        check.advance(*capture);
        return std::atomic_load(&capture->feed()->latest);
    };
    auto has=[&](const std::shared_ptr<const vr::AnimationFrame>& packet,unsigned slot,float x) {
        if(!packet || !packet->rows[slot].valid(packet->data.size(),UINT(one.cb.size()))) return false;
        const auto* row=packet->data.data()+packet->rows[slot].first;
        return !std::memcmp(row,body(x).cb.data(),one.cb.size());
    };
    // Wait for the fixture setup outside the measured capture window.
    // A device can be cold. The producer itself still never waits.
    if(sourceDevice) f.waitHost();
    const auto started=GetTickCount64();
    start(false,false);
    submit(-101);
    auto early=f.moment;
    early.moment=good_render::MOMENT_AFTER_OPAQUE;capture->boundary(early);
    early.moment=good_render::MOMENT_AFTER_DECALS;capture->boundary(early);
    const auto issued=GetTickCount64();
    const auto control=end();
    if(!has(control,1,-101)) {
        check.trace();
        std::printf("Actor first-packet submit %llu ms, fence and consume %llu ms, lifetime %llu ms.\n",
                    issued-started,GetTickCount64()-issued,vr::AnimationFrame::lifetime);
        throw std::runtime_error("Single pose control");
    }
    expect(control->earlyFence && control->opaque.valid,"Opaque boundary was lost");
    start(false,false);
    submit(-102);
    capture->end(f.moment,true,avatar);
    f.waitHost();
    vr::PoseReadbackTest delayed{c,1};
    delayed.advance(*capture,true);
    expect(!delayed.delay && !std::atomic_load(&capture->feed()->latest),
           "Busy player constants lost their readback");
    check.advance(*capture);
    const auto rescued=std::atomic_load(&capture->feed()->latest);
    expect(has(rescued,1,-102) && rescued->retried,"Busy player did not advance next poll");
    // A real over-age readback must be rejected, but must not wedge
    // the ring or require a replacement world to resume updates.
    start(false,false);
    submit(-102);
    capture->end(f.moment,true,avatar);
    f.waitHost();
    Sleep(DWORD(vr::AnimationFrame::lifetime+20));
    capture->poll(c);
    expect(!std::atomic_load(&capture->feed()->latest),"Expired readback advanced the actor");
    const auto restart=GetTickCount64();
    capture->start(c);
    expect(capture->active(),"Expired readback left no slot for the next player update");
    submit(-103);
    capture->feed()->ready.store(true);
    capture->end(f.moment,true,avatar);
    const auto sent=GetTickCount64();
    f.waitHost();
    const auto waited=GetTickCount64();
    vr::PoseReadbackTest recovery{c};
    recovery.advance(*capture);
    if(!has(std::atomic_load(&capture->feed()->latest),1,-103)) {
        recovery.trace();
        std::printf("Recovery pose submit %llu ms, GPU fence %llu ms, read %llu ms, lifetime %llu ms.\n",
                    sent-restart,waited-sent,GetTickCount64()-waited,vr::AnimationFrame::lifetime);
        throw std::runtime_error("Expired readback stalled the next player update");
    }
    start(false,false);
    c->OMSetDepthStencilState(transparent.Get(),0);
    submit(342);
    c->OMSetDepthStencilState(nullptr,0);
    submit(-101);
    c->PSSetShader(nullptr,nullptr,0);
    submit(343);
    c->PSSetShader(f.ps.Get(),nullptr,0);
    expect(has(end(),1,-101),"Secondary draw suppressed a valid actor update");
    for(bool late:{false,true}) {
        start(true,false,late);
        submit(102);
        submit(-103);
        const auto packet=end();
        expect(has(packet,1,-103) && packet->count==1 && !packet->rows[2].bytes,
               "Pre-filtering by submission order lost a selected actor");
    }
    start(true,true);
    c->OMSetRenderTargets(1,f.target.GetAddressOf(),z.Get());
    submit(-200);
    c->OMSetRenderTargets(1,color.GetAddressOf(),z.Get());
    submit(105);
    c->PSSetShaderResources(0,1,f.depth.GetAddressOf());
    submit(-199);
    ID3D11ShaderResourceView* empty=nullptr;
    c->PSSetShaderResources(0,1,&empty);
    submit(-104);
    const auto both=end();
    expect(has(both,1,-104) && has(both,2,105),"Secondary draw displaced a crowd member");
    start(false,false);
    submit(-101);
    submit(-102);
    expect(!end(),"Two compatible draws selected an arbitrary single actor");
    start(true,true);
    submit(-101);
    submit(102);
    submit(-103);
    expect(!end(),"Overflow selected an arbitrary pair of actors");
    start(true,false);
    submit(-101);
    expect(!end(),"Incomplete crowd was rebound");
    // A second path uses two dynamic buffers on each game frame.
    // Saturate the ordinary 384-row queue before the actor arrives.
    // The clock, readback query, DISCARDs and slot offsets are real.
    {
        using namespace vr;
        const ClipSource source=ClipSource::perspective(Lens::perspective(f.camera.fov,f.camera.aspect),1,.1f,farZ);
        WalkAvatar feet{{0.f,0.f,25.f},true};
        auto armor=body(0);
        XMFLOAT4X4 projection{};
        XMStoreFloat4x4(&projection,XMMatrixPerspectiveFovLH(f.camera.fov,f.camera.aspect,.1f,farZ));
        std::memcpy(armor.cb.data(),&projection,sizeof projection);
        armor.material=std::make_shared<Material>();
        armor.material->textures[0]=std::make_shared<TransientImage>();
        Snapshot strand;
        strand.transientGeometry=true;
        strand.stride=stride;strand.material=armor.material;
        strand.layout={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0}};
        strand.cb.resize(sizeof(projection));
        std::memcpy(strand.cb.data(),&projection,sizeof projection);
        using Vertices=std::array<XMFLOAT3,4>;
        const Vertices shape{{{-.05f,.75f,25.f},{.05f,.75f,25.f},{.05f,.9f,25.f},{-.05f,.9f,25.f}}};
        using Triangles=std::array<uint16_t,6>;
        const Triangles faces{0,1,2,2,3,0};
        const auto makeBuffer=[&](UINT binding) {
            ComPtr<ID3D11Buffer> buf;
            D3D11_BUFFER_DESC desc{};
            desc.Usage=D3D11_USAGE_DYNAMIC;desc.ByteWidth=256;desc.BindFlags=binding;
            desc.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
            expect(SUCCEEDED(f.device->CreateBuffer(&desc,nullptr,&buf)),"Dynamic mesh buffer");
            return buf;
        };
        const auto write=[&](ID3D11Buffer* buf,UINT where,const void* data,UINT length) {
            D3D11_MAPPED_SUBRESOURCE m{};
            expect(SUCCEEDED(c->Map(buf,0,D3D11_MAP_WRITE_DISCARD,0,&m)),"Mesh discard");
            std::memcpy(static_cast<uint8_t*>(m.pData)+where,data,length);
            c->Unmap(buf,0);
        };
        auto vb=makeBuffer(D3D11_BIND_VERTEX_BUFFER),ib=makeBuffer(D3D11_BIND_INDEX_BUFFER);
        std::vector<uint16_t> objects(AnimationFrame::maxRows*6);
        auto hardware=f.buffer(D3D11_BIND_INDEX_BUFFER,UINT(objects.size()*2),objects.data());
        c->PSSetShaderResources(0,1,f.depth.GetAddressOf());
        capture->scene(f.device.Get(),++serial,true,source);
        auto object=armor;
        object.layout.clear();
        for(UINT i=0;i<AnimationFrame::maxRows;++i)
            capture->remember(c,object,f.vertices.Get(),hardware.Get(),f.vs.Get(),f.layout.Get(),
                stride,0,6,6*i,0,DXGI_FORMAT_R16_UINT,UINT(object.cb.size()),true);
        remember(armor);
        capture->remember(c,strand,vb.Get(),ib.Get(),f.vs.Get(),f.layout.Get(),0,0,6,0,0,
                          DXGI_FORMAT_R16_UINT,UINT(strand.cb.size()),false,true);
        capture->end(f.moment,true,feet);
        auto& feed=*capture->feed();
        std::vector<Snapshot> list{armor,strand};
        PlayerGeometry::Inputs inputs;
        inputs.add({strand.animationSlot,reinterpret_cast<const uint8_t*>(faces.data()),
                    reinterpret_cast<const uint8_t*>(shape.data()),sizeof faces,2,sizeof shape});
        feed.prioritize(list,f.camera,feet,inputs);
        feed.locate(list,GetTickCount64(),nullptr);
        expect(feed.pieces.size()==1 && feed.priority[armor.animationSlot] && feed.priority[strand.animationSlot] &&
               feed.vertexBudget==sizeof shape && feed.cohort[armor.animationSlot] &&
               feed.cohort[armor.animationSlot]==feed.cohort[strand.animationSlot],"No ownership proof for attachment");
        for(unsigned i=1;i<=strand.animationSlot;++i) feed.selected[i]=1;
        feed.ready.store(true);
        const auto pass=[&](unsigned mode) {
            capture->start(c);
            c->IASetVertexBuffers(0,1,f.vertices.GetAddressOf(),&stride,&stride);
            c->IASetIndexBuffer(hardware.Get(),DXGI_FORMAT_R16_UINT,0);
            c->UpdateSubresource(uniforms.Get(),0,nullptr,armor.cb.data(),0,0);
            c->VSSetConstantBuffers(0,1,uniforms.GetAddressOf());
            if(!mode) for(unsigned i=0;i<AnimationFrame::maxRows;++i) capture->observe(c,6,i*6,0);
            c->IASetIndexBuffer(f.indices.Get(),DXGI_FORMAT_R16_UINT,2);
            capture->observe(c,fixtureCount,3,1);
            if(!mode)capture->boundary(early);
            auto moved=shape;
            for(auto& p:moved) p.x+=.08f;
            const auto expected=moved;
            if(mode==2) for(auto& p:moved) p.x+=12.f;
            auto topology=faces;if(mode==1) topology[1]=2;
            const UINT offset=24;
            write(vb.Get(),offset+stride,moved.data(),sizeof moved);
            write(ib.Get(),10,topology.data(),sizeof topology);
            c->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
            c->IASetIndexBuffer(ib.Get(),DXGI_FORMAT_R16_UINT,4);
            c->VSSetConstantBuffers(0,1,f.constants.GetAddressOf());
            if(mode!=3) capture->observe(c,6,3,1);
            if(mode==4) capture->observe(c,6,3,1);
            write(vb.Get(),offset+stride,shape.data(),sizeof shape);
            capture->end(f.moment,true,feet);
            f.waitHost();
            if(!mode) {
                // Fill 384 rows then delay the attachment's vertex read.
                vr::PoseReadbackTest split{c,2};
                split.advance(*capture,true);
                expect(!split.delay && split.mapped==split.unmapped &&
                       !std::atomic_load(&feed.latest),"Busy attachment split a player from the rest of the frame");
                const auto prior=split.mapped;
                expect(prior==1,"The constants for the crowded packet did not fit one read");
                split.advance(*capture);
                expect(split.mapped==prior+2 && split.mapped==split.unmapped,
                       "Retried the entire frame for one late vertex range");
                std::printf("Packed %u pose ranges, %u successful maps through a late vertex retry.\n",
                            AnimationFrame::maxRows,split.mapped);
                expect(feed.latest && !feed.latest->earlyFence,
                       "Late geometry was paired with an invalidated query");
            }
            check.advance(*capture);
            auto fresh=std::atomic_load(&feed.latest);
            expect(fresh && fresh->count==AnimationFrame::maxRows &&
                   fresh->rows[armor.animationSlot].bytes && fresh->rows[strand.animationSlot].vertexBytes==sizeof moved &&
                   fresh->vertices.size()==sizeof moved &&
                   !std::memcmp(fresh->vertices.data(),expected.data(),sizeof expected) && fresh->ordinal==2,
                   "Lost priority, refreshed an invalid player or split streamed vertices from their owner");
        };
        for(unsigned i=0;i<=4;++i) pass(i);
        // Somebody else wears the same armour in the next scene. Only the
        // whole scene can tell the two apart, so the rest of him waits.
        for(int k=0;k<3;++k) {
            const bool twin=k>0,late=k==2;
            capture->scene(f.device.Get(),++serial,true,source);
            auto mine=armor,coat=strand;
            const auto put=[&](Snapshot& s,uint64_t began) {
                capture->remember(c,s,f.vertices.Get(),f.indices.Get(),f.vs.Get(),f.layout.Get(),stride,2,
                                  fixtureCount,3,1,DXGI_FORMAT_R16_UINT,UINT(s.cb.size()),true,false,began);
            };
            const auto wear=[&](Snapshot& s) {
                capture->remember(c,s,vb.Get(),ib.Get(),f.vs.Get(),f.layout.Get(),0,0,6,0,0,
                                  DXGI_FORMAT_R16_UINT,UINT(s.cb.size()),false,true);
            };
            put(mine,0);wear(coat);
            capture->end(f.moment,true,feet);
            auto& shown=*capture->feed();
            std::vector<Snapshot> both{mine,coat};
            PlayerGeometry::Inputs in;
            in.add({coat.animationSlot,reinterpret_cast<const uint8_t*>(faces.data()),
                    reinterpret_cast<const uint8_t*>(shape.data()),sizeof faces,2,sizeof shape});
            shown.prioritize(both,f.camera,feet,in);
            shown.locate(both,GetTickCount64(),nullptr);
            for(unsigned i=1;i<=2;++i) shown.selected[i]=1;
            shown.ready.store(true);
            expect(shown.pieces.size()==1 && shown.his(mine.animationSlot),"Twin fixture");
            capture->scene(f.device.Get(),++serial,true,source);
            auto next=armor,other=armor,cloth=strand;
            put(next,GetTickCount64()-(late?AnimationFrame::splitAfter:0));
            if(twin) put(other,0);
            wear(cloth);
            capture->end(f.moment,true,feet);
            capture->start(c);
            c->IASetVertexBuffers(0,1,f.vertices.GetAddressOf(),&stride,&stride);
            c->IASetIndexBuffer(f.indices.Get(),DXGI_FORMAT_R16_UINT,2);
            c->UpdateSubresource(uniforms.Get(),0,nullptr,armor.cb.data(),0,0);
            c->VSSetConstantBuffers(0,1,uniforms.GetAddressOf());
            for(int n=0;n<=twin;++n) capture->observe(c,fixtureCount,3,1);
            const UINT offset=24;
            write(vb.Get(),offset+stride,shape.data(),sizeof shape);
            write(ib.Get(),10,faces.data(),sizeof faces);
            c->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
            c->IASetIndexBuffer(ib.Get(),DXGI_FORMAT_R16_UINT,4);
            c->VSSetConstantBuffers(0,1,f.constants.GetAddressOf());
            capture->observe(c,6,3,1);
            capture->end(f.moment,true,feet);
            f.waitHost();
            const bool went=check.ahead(*capture);
            std::printf("Armour %s, scene %s. His parts went ahead %u.\n",twin?"worn twice":"his alone",late?"late":"new",unsigned(went));
            expect(went==(!twin || late),twin && !late?"The body left a part behind that has a twin":"His parts were held back");
        }
        // The large packets are busy, so his last pose is a small one. The
        // scene on display refuses it or takes it. Either way the scene it
        // was drawn for gets all of him, with the vertices of his cloth.
        for(bool refused:{false,true}) {
            const float origin[]{100,20,50};
            const auto camera=f.camera;
            std::memcpy(f.camera.position,origin,sizeof origin);
            auto there=feet;
            for(int k=0;k<3;++k) there.position[k]+=origin[k];
            XMFLOAT4X4 view{};
            XMStoreFloat4x4(&view,XMMatrixTranslation(-origin[0],-origin[1],-origin[2])*XMLoadFloat4x4(&projection));
            auto suit=armor,cape=strand,prop=object;
            std::memcpy(suit.cb.data(),&view,sizeof view);
            for(unsigned j=0;j<8;++j) for(int k=0;k<3;++k) {
                float v;auto* at=suit.cb.data()+16*(19+4*j+k)+12;
                std::memcpy(&v,at,4);v+=origin[k];std::memcpy(at,&v,4);
            }
            cape.cb.resize(sizeof view);std::memcpy(cape.cb.data(),&view,sizeof view);
            prop.cb=cape.cb;
            auto suitView=f.buffer(D3D11_BIND_CONSTANT_BUFFER,UINT(suit.cb.size()),suit.cb.data());
            auto world=f.buffer(D3D11_BIND_CONSTANT_BUFFER,sizeof view,&view);
            const std::shared_ptr<Program> programs[]{std::make_shared<Program>(),std::make_shared<Program>()};
            auto placed=shape;
            for(auto& p:placed) {p.x+=origin[0];p.y+=origin[1];p.z+=origin[2];}
            constexpr unsigned props=16;
            struct Roster {std::vector<Snapshot> draws;uint64_t began;};
            const auto draw=[&] {
                capture->scene(f.device.Get(),++serial,true,source);
                Roster r{{},GetTickCount64()};
                for(unsigned i=0;i<props;++i) {
                    auto p=prop;p.vs=programs[i%2];
                    capture->remember(c,p,f.vertices.Get(),hardware.Get(),f.vs.Get(),f.layout.Get(),stride,0,6,6*i,0,
                                      DXGI_FORMAT_R16_UINT,UINT(p.cb.size()),true);
                }
                auto s=suit,k=cape;
                capture->remember(c,s,f.vertices.Get(),f.indices.Get(),f.vs.Get(),f.layout.Get(),stride,2,
                                  fixtureCount,3,1,DXGI_FORMAT_R16_UINT,UINT(s.cb.size()),true);
                capture->remember(c,k,vb.Get(),ib.Get(),f.vs.Get(),f.layout.Get(),0,0,6,0,0,
                                  DXGI_FORMAT_R16_UINT,UINT(k.cb.size()),false,true);
                capture->end(f.moment,true,there);
                r.draws={s,k};
                return r;
            };
            const auto finish=[&](Roster& r,AnimationFeed* front) {
                auto& feed=*capture->feed();
                PlayerGeometry::Inputs in;
                in.add({r.draws[1].animationSlot,reinterpret_cast<const uint8_t*>(faces.data()),
                        reinterpret_cast<const uint8_t*>(placed.data()),sizeof faces,2,sizeof placed});
                feed.prioritize(r.draws,f.camera,there,in);
                feed.locate(r.draws,r.began,front);
                for(unsigned i=1;i<=props+2;++i) feed.selected[i]=1;
                feed.metric.units=source.unitsPerMeter;
                expect(feed.pieces.size()==1,"Small packet fixture");
                feed.ready.store(true);
                if(const auto waits=std::atomic_exchange(&feed.standby,std::shared_ptr<const AnimationFrame>{})) feed.accept(waits);
            };
            auto first=draw();
            finish(first,nullptr);
            const auto shown=capture->feed();
            // He wore one more piece there.
            if(refused) {shown->cohort[props+3]=shown->cohort[first.draws[0].animationSlot];shown->selected[props+3]=1;}
            auto second=draw();
            auto worn=placed;
            for(unsigned pose=0;pose<4;++pose) {
                capture->start(c);
                c->IASetVertexBuffers(0,1,f.vertices.GetAddressOf(),&stride,&stride);
                c->IASetIndexBuffer(hardware.Get(),DXGI_FORMAT_R16_UINT,0);
                c->VSSetConstantBuffers(0,1,world.GetAddressOf());
                for(unsigned i=0;i<props;++i) capture->observe(c,6,i*6,0);
                c->IASetIndexBuffer(f.indices.Get(),DXGI_FORMAT_R16_UINT,2);
                c->VSSetConstantBuffers(0,1,suitView.GetAddressOf());
                capture->observe(c,fixtureCount,3,1);
                for(auto& p:worn) p.x+=.02f;
                const UINT offset=24;
                write(vb.Get(),offset+stride,worn.data(),sizeof worn);
                write(ib.Get(),10,faces.data(),sizeof faces);
                c->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
                c->IASetIndexBuffer(ib.Get(),DXGI_FORMAT_R16_UINT,4);
                c->VSSetConstantBuffers(0,1,world.GetAddressOf());
                capture->observe(c,6,3,1);
                capture->end(f.moment,true,there);
            }
            f.waitHost();
            const auto kept=check.smallOnes(*capture);
            const auto ahead=std::atomic_load(&shown->completePlayer);
            expect(kept==unsigned(refused) && bool(ahead)==!refused && (refused || ahead->compact),"The small packet took the wrong way");
            if(!refused) expect(check.spare(*capture)>=sizeof worn,"The buffers of a small packet were thrown away");
            finish(second,shown.get());
            check.advance(*capture);
            const auto last=std::atomic_load(&capture->feed()->completePlayer);
            const auto slot=second.draws[1].animationSlot;
            const auto* row=last ? &last->rows[slot] : nullptr;
            const bool cloth=row && row->vertexBytes==sizeof worn && row->verticesFit(last->vertices.size()) &&
                             !std::memcmp(last->vertices.data()+row->vertexOffset,worn.data(),sizeof worn);
            std::printf("Small packet %s by the scene on display. Its own scene shows pose %u of 5, small %u, cloth %u.\n",
                        refused?"refused":"taken",last?last->ordinal:0,last && last->compact,cloth);
            expect(last && last->ordinal==5 && last->compact && cloth,"A small packet lost his cloth before its own scene read it");
            f.camera=camera;
        }
        c->IASetVertexBuffers(0,1,f.vertices.GetAddressOf(),&stride,&stride);
        c->IASetIndexBuffer(f.indices.Get(),DXGI_FORMAT_R16_UINT,2);
        c->PSSetShaderResources(0,1,&empty);
        std::puts("PASS: full crowd before player, mutable VB and IB, offsets, topology, disappearance, duplicates and distance.");
    }
    c->VSSetConstantBuffers(0,1,f.constants.GetAddressOf());
    c->OMSetRenderTargets(1,f.target.GetAddressOf(),nullptr);
    f.unchanged();
    expect(check.mapped==check.unmapped,"Pose source remained mapped");
    if(check.busy) check.trace();
    std::puts("PASS: pose pass identity, reordered visibility, late selection and ambiguous crowd rejection.");
}

void restartCensus(Fixture& f) {
    D3D11_TEXTURE2D_DESC d{};
    d.Width=width; d.Height=height;
    d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
    d.BindFlags=D3D11_BIND_RENDER_TARGET;
    d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    ComPtr<ID3D11Texture2D> color,depth;
    ComPtr<ID3D11RenderTargetView> rt;
    ComPtr<ID3D11DepthStencilView> z;
    expect(SUCCEEDED(f.device->CreateTexture2D(&d,nullptr,&color)) &&
           SUCCEEDED(f.device->CreateRenderTargetView(color.Get(),nullptr,&rt)),"Census color target");
    d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    d.Format=DXGI_FORMAT_D32_FLOAT;
    expect(SUCCEEDED(f.device->CreateTexture2D(&d,nullptr,&depth)) &&
           SUCCEEDED(f.device->CreateDepthStencilView(depth.Get(),nullptr,&z)),"Census depth target");
    f.ctx->OMSetRenderTargets(1,rt.GetAddressOf(),z.Get());
    f.ctx->ClearDepthStencilView(z.Get(),D3D11_CLEAR_DEPTH,1.f,0);
    vr::DrawCensus probe;
    unsigned accepted=0;
    auto draw=[&] {
        probe.inspect(f.ctx.Get(),fixtureCount,3,1,[&](ID3D11VertexShader* vs) {
            if(vs!=f.vs.Get()) return false;
            ++accepted;
            return true;
        });
        f.ctx->DrawIndexed(fixtureCount,3,1);
    };
    for(unsigned cycle=0;cycle<3;++cycle) {
        expect(probe.init(f.device.Get(),width,height),"Census failed to initialize");
        draw();
        expect(accepted==cycle,"Census admitted an indexed draw before poll");
        probe.poll(f.ctx.Get());
        draw();
        expect(accepted==cycle+1 && probe.selected()==accepted,"Restarted census missed the scene draw");
        probe.poll(f.ctx.Get());
        draw();
        expect(accepted==cycle+1,"Census accepted a draw after its one-frame interval");
    }
    f.ctx->OMSetRenderTargets(1,f.target.GetAddressOf(),nullptr);
    f.unchanged();
}

void packedGeometry(Fixture& f) {
    using Pages=vr::GeometryPages;
    Pages pages;
    Pages::Indices indices;
    vr::StagePool pool;
    constexpr UINT budget=6*1024*1024;
    // Across the signed 16-bit boundary, with a ninth index in the scalar
    // tail. Separate source offsets include prefix padding before every range.
    uint16_t compactData[]{99,32768,32769,32770,32770,32769,32768,32768,32769,32767};
    uint32_t wide[]{88,2,3,4,4,3,2};
    std::vector<uint32_t> verts(32772);
    for(UINT k=0;k<verts.size();++k) verts[k]=k;
    const UINT vertexBytes=UINT(verts.size())*4;
    auto vb=f.buffer(D3D11_BIND_VERTEX_BUFFER,vertexBytes,verts.data());
    auto ib=f.buffer(D3D11_BIND_INDEX_BUFFER,sizeof(compactData),compactData);
    auto ib32=f.buffer(D3D11_BIND_INDEX_BUFFER,sizeof(wide),wide);
    for(UINT pass=0;pass<2;++pass) {
        std::vector<vr::Snapshot> valid;
        std::vector<Pages::Slice> slices;
        const auto add=[&](bool large) {
            valid.emplace_back().stride=4;
            const Pages::Range r=large?Pages::Range{ib32.Get(),4,24}:Pages::Range{ib.Get(),2,18};
            expect(pages.stage(f.ctx.Get(),pool,budget,r,large?4:2,{vb.Get(),4,vertexBytes-4},
                               {vb.Get(),12,8},slices.emplace_back()),"packed geometry staging");
        };
        // The same bound resources change between draws and between pages.
        const auto seed=pass*100;
        verts[3]=seed+3;
        f.ctx->UpdateSubresource(vb.Get(),0,nullptr,verts.data(),0,0);
        add(false);
        verts[3]=seed+73;
        f.ctx->UpdateSubresource(vb.Get(),0,nullptr,verts.data(),0,0);
        add(true);
        compactData[3]=UINT16_MAX;
        f.ctx->UpdateSubresource(ib.Get(),0,nullptr,compactData,0,0);
        add(false);
        compactData[3]=32770;
        f.ctx->UpdateSubresource(ib.Get(),0,nullptr,compactData,0,0);
        wide[6]=UINT_MAX;
        f.ctx->UpdateSubresource(ib32.Get(),0,nullptr,wide,0,0);
        add(true);
        wide[6]=2;
        f.ctx->UpdateSubresource(ib32.Get(),0,nullptr,wide,0,0);
        while(valid.size()<18) add(false);
        f.waitHost();
        if(pass) {
            vr::PoseReadbackTest latePage{f.ctx.Get(),2};
            expect(!pages.mapReady(&latePage) && latePage.mapped==1 && latePage.unmapped==1 &&
                   !pool.retainedBytes(),"Late geometry page held a map or retired the other page");
        }
        pages.map(f.ctx.Get());
        expect(pages.stats.maps==(pass?4u:2u) && pages.stats.streams==54 && !pages.stats.failures,
               "one map per packed page");
        expect(indices.compact.empty() && valid[0].vb.empty() && !pool.retainedBytes(),
               "geometry copied or retired on map");
        Pages::Slice busy;
        expect(!pages.stage(f.ctx.Get(),pool,budget,{ib.Get(),2,18},2,{vb.Get(),4,12},{},busy),
               "borrowed bytes reused before unmap");
        UINT rejected{};
        std::thread reader([&]{rejected=pages.resolve(valid,slices,indices);});
        reader.join();
        pages.unmap(f.ctx.Get(),pool);
        expect(rejected==2 && valid.size()==16 && !valid[0].vb.empty() && valid[0].indices.empty(),
               "incorrect deferred geometry range validation");
        expect(pool.retainedBytes()==4*1024*1024,"unmap did not return both pages");
        indices.finish(valid);
        const std::vector<uint32_t> a{1,2,3,3,2,1,1,2,0},b{0,1,2,2,1,0};
        expect(valid[0].indices==a && valid[1].indices==b && valid.back().indices==a,
               "wrong packed indices or rebase after rejection");
        uint32_t first{},second{};
        expect(valid[0].vb.size()==16 && valid[1].vb.size()==12 &&
               valid[0].instances.size()==8 && valid[1].instances.size()==8,"wrong packed stream sizes");
        std::memcpy(&first,valid[0].instances.data(),4);
        std::memcpy(&second,valid[1].vb.data(),4);
        expect(first==seed+3 && second==seed+73,"mutable stream leaked across draws or pages");
        if(pass) expect(pool.hits()==2,"pages not recycled across capture");
        pages.reset();
        pool.nextFrame();
    }
    Pages::Slice rejected;
    expect(!pages.stage(f.ctx.Get(),pool,16,{ib.Get(),2,18},2,{vb.Get(),4,12},{},rejected),
           "packed page exceeded budget");
    f.unchanged();
}

void extraTopology(Fixture& f) {
    using namespace vr;
    std::vector<uint32_t> out;
    uint32_t low=0,high=0;
    const DrawShape direct{true,false},strip{true,true};
    expect(!direct.valid(4) && strip.elements(4,2)==12 && strip.elements(UINT_MAX,100)==UINT64_MAX,
        "expanded shape budget");
    expect(strip.normalize<uint32_t>(nullptr,4,4,out,low,high) &&
        out==std::vector<uint32_t>{0,1,2,1,3,2} && low==0 && high==3,"direct strip winding");
    uint16_t split[]{5,6,7,8,UINT16_MAX,7,6,8,8,10,11};
    const DrawShape cuts{false,true,5};
    expect(cuts.normalize(split,11,7,out,low,high) &&
        out==std::vector<uint32_t>{0,1,2,1,3,2,2,1,3,3,6,5} && high==6,"strip cut or degenerate parity");
    uint32_t more[]{7,8,9,UINT_MAX,6,7,8,9};
    expect(cuts.normalize(more,8,5,out,low,high) && out==std::vector<uint32_t>{2,3,4,1,2,3,2,4,3},
        "32-bit restart");
    more[0]=4;
    expect(!cuts.normalize(more,8,5,out,low,high),"negative address survived");
    more[0]=10;
    expect(!cuts.normalize(more,8,5,out,low,high),"partial strip survived overflow");
    expect(!direct.normalize<uint16_t>(nullptr,6,5,out,low,high),"truncated direct list");
    expect(!DrawShape{true,false,1}.normalize<uint32_t>(nullptr,3,3,out,low,high),"shifted direct list");
    // Mix R16 negative, no index, R16 strip, direct strip and an invalid
    // draw. Exercise the same packed map and queued worker as the game.
    GeometryPages pages;
    GeometryPages::Indices indices;
    StagePool pool;
    std::vector<Snapshot> draws;
    std::vector<GeometryPages::Slice> slices;
    uint32_t v[]{100,101,102,103,104,105,106,107};
    uint16_t index[]{12,13,14,14,13,15};
    auto vertices=f.buffer(D3D11_BIND_VERTEX_BUFFER,sizeof(v),v);
    auto ib=f.buffer(D3D11_BIND_INDEX_BUFFER,sizeof(index),index);
    auto input=[&](DrawShape shape,UINT n) {
        draws.emplace_back().stride=4;
        auto src=shape.direct?GeometryPages::Range{}:GeometryPages::Range{ib.Get(),0,n*2};
        expect(pages.stage(f.ctx.Get(),pool,4096,src,shape.direct?0:2,{vertices.Get(),4,shape.direct?n*4:28},
            {vertices.Get(),20,8},slices.emplace_back(),shape),"shape staging failed");
    };
    input({false,false,10},6); input(direct,6);
    input({false,true,11},3); input(strip,4);
    input({false,false,13},6);
    f.waitHost(); pages.map(f.ctx.Get());
    expect(pages.resolve(draws,slices,indices)==1 && draws.size()==4,"invalid stream accepted");
    pages.unmap(f.ctx.Get(),pool);
    indices.finish(draws);
    expect(draws[0].vb[0]==103 && draws[0].indices==std::vector<uint32_t>{0,1,2,2,1,3} &&
        draws[1].vb[0]==101 && draws[1].indices==std::vector<uint32_t>{0,1,2,3,4,5} &&
        draws[2].vb[0]==102 && draws[2].indices==std::vector<uint32_t>{0,1,2} &&
        draws[3].instances[0]==105 && draws[3].indices==std::vector<uint32_t>{0,1,2,1,3,2},
        "packed geometry dispatch not rebased");
    // A list can use the full unsigned index domain. The maximum value
    // is a strip cut only for strips. Compare both widths to the scalar
    // normalizer, including invalid lists and a second vertex stream.
    pages.reset();
    draws.clear();slices.clear();
    std::vector<Snapshot> expected;
    const auto shifted=[&](auto top) {
        using T=decltype(top);
        const T raw[]{T(top-3),T(top-2),top,T(top-1),top,T(top-2),T(top-1),T(top-3),top};
        auto source=f.buffer(D3D11_BIND_INDEX_BUFFER,sizeof raw,raw);
        const auto add=[&](UINT shift,UINT count) {
            const DrawShape list{false,false,shift};
            auto& s=draws.emplace_back();
            s.stride=s.instanceStride=4;
            s.splitVertices=true;
            expect(pages.stage(f.ctx.Get(),pool,4096,{source.Get(),0,count*UINT(sizeof(T))},UINT(sizeof(T)),
                {vertices.Get(),0,28},{vertices.Get(),4,28},slices.emplace_back(),list),"shifted list staging");
            Snapshot reference;
            UINT lo{},hi{};
            if(!list.normalize(raw,count,7,reference.indices,lo,hi)) return;
            for(auto& i:reference.indices) i-=lo;
            const auto* bytes=reinterpret_cast<const uint8_t*>(v);
            reference.vb.assign(bytes+4*lo,bytes+4*(hi+1));
            reference.instances.assign(bytes+4*(lo+1),bytes+4*(hi+2));
            expected.push_back(std::move(reference));
        };
        add(top-6u,9); // high is the last valid row, low is nonzero
        add(top-2u,9); // negative address
        add(top-7u,9); // one row beyond the vertex buffer
        add(top-3u,8); // incomplete triangle
        add(top-3u,9); // low is zero
    };
    shifted(uint16_t(UINT16_MAX));
    shifted(uint32_t(UINT32_MAX));
    f.waitHost();pages.map(f.ctx.Get());
    expect(pages.resolve(draws,slices,indices)==6 && draws.size()==4 && draws.size()==expected.size(),
           "Wrong shifted list acceptance");
    pages.unmap(f.ctx.Get(),pool);
    indices.finish(draws);
    for(size_t i=0;i<draws.size();++i)
        expect(draws[i].indices==expected[i].indices && draws[i].vb==expected[i].vb &&
               draws[i].instances==expected[i].instances,"Shifted list differed from scalar normalization");
    f.unchanged();
}

void negative(Fixture& f) {
    vr::DrawBatch batch;
    f.registerInputs(batch);
    batch.sample(f.ctx.Get(),f.vs.Get(),fixtureCount,3,1); // unarmed
    batch.arm(f.device.Get());
    batch.sample(f.ctx.Get(),f.vs.Get(),3,3,1); // too few triangles
    batch.sample(f.ctx.Get(),f.vs.Get(),fixtureCount,3,INT_MIN); // every R16 index underflows
    batch.sample(f.ctx.Get(),f.vs.Get(),fixtureCount,UINT_MAX,1); // invalid byte range
    ID3D11Buffer* empty = nullptr;
    f.ctx->VSSetConstantBuffers(0,1,&empty);
    batch.sample(f.ctx.Get(),f.vs.Get(),fixtureCount,3,1);
    f.ctx->VSSetConstantBuffers(0,1,f.constants.GetAddressOf());
    auto report = f.complete(batch);
    expect(report.find("indices 0 |") != std::string::npos &&
           report.find("No completed private replay") != std::string::npos, "unsafe sample accepted");

    // Staging succeeds. Index validation must still reject a vertex outside
    // the copied buffer. Never actually draw this invalid set of indices.
    vr::DrawBatch malformed;
    f.registerInputs(malformed);
    malformed.arm(f.device.Get());
    std::vector<uint16_t> data(fixtureCount,0);
    data.back() = UINT16_MAX;
    auto invalid = f.buffer(D3D11_BIND_INDEX_BUFFER,UINT(data.size()*2),data.data());
    f.ctx->IASetIndexBuffer(invalid.Get(),DXGI_FORMAT_R16_UINT,0);
    malformed.sample(f.ctx.Get(),f.vs.Get(),fixtureCount,0,1);
    f.ctx->IASetIndexBuffer(f.indices.Get(),DXGI_FORMAT_R16_UINT,2);
    report = f.complete(malformed);
    expect(report.find("rejected snapshots 1") != std::string::npos &&
           report.find("No eligible indexed input") != std::string::npos, "invalid index escaped staging");
}

void positive(Fixture& f) {
    vr::DrawBatch batch;
    batch.arm(f.device.Get());
    for (UINT i = 0; i < 2; ++i) {
        f.registerInputs(batch);
        batch.sample(f.ctx.Get(),f.vs.Get(),fixtureCount,3+i*fixtureCount,1);
        f.unchanged();
        f.ctx->DrawIndexed(fixtureCount,3+i*fixtureCount,1);
    }
    const auto report = f.complete(batch);
    expect(report.find("Geometry read 1 | maps 1 | streams 4 | failures 0")!=std::string::npos,
           "unpacked draw readback");
    expect(report.find("Game readback retirement | batches 1 |")!=std::string::npos &&
           report.find(" | game unmap ms ")!=std::string::npos,"missing render-thread retirement");
    expect(report.find("eligible VS 1 | known layouts 1") != std::string::npos &&
           report.find("indices " + std::to_string(2*fixtureCount) + " | rejected snapshots 0") != std::string::npos,
           "fixture inputs did not survive staging");
    expect(report.find("Stereo pairs 2 | fitted 2") != std::string::npos &&
           report.find("depth-estimated 2") != std::string::npos,
           "expected two stereo pairs calibrated from fixture depth");
    const std::string label = "near/far px ";
    const auto at = report.find(label);
    expect(at != std::string::npos && report.find("Positive disparity 144/144") != std::string::npos,
           "wrong eye order or missing vertex samples");
    std::istringstream values(report.substr(at+label.size()));
    double nearPx{}, farPx{};
    char slash{};
    // For a 64 mm pair viewing the same lens, disparity scales as 1/z.
    expect((values >> nearPx >> slash >> farPx) && slash == '/' && farPx > 0 &&
           std::abs(nearPx-6.144)<.002 && std::abs(farPx-4.096)<.002 &&
           std::abs(nearPx/farPx - 1.5) < .002, "incorrect depth-dependent disparity");
}

void calibratedMesh(const Fixture& f) {
    // Independent source data in metres. Two triangles are visible, the
    // third is entirely offscreen but still present in the submitted draw.
    const XMFLOAT3 points[]{
        {-.7f,.2f,2}, {0,1,2}, {.7f,.2f,2},
        {-1,-.3f,3}, {0,-1,3}, {1,-.3f,3},
        {5,0,2.5f}, {6,1,2.5f}, {6,0,2.5f}
    };
    vr::Snapshot draw;
    draw.vs = std::make_shared<vr::Program>();
    const auto* bytes = static_cast<const uint8_t*>(f.code->GetBufferPointer());
    draw.vs->code.assign(bytes,bytes+f.code->GetBufferSize());
    draw.layout.push_back({"POSITION",0,element.Format,0});
    draw.stride = stride;
    draw.vb.resize(sizeof(points));
    std::memcpy(draw.vb.data(),points,sizeof(points));
    draw.indices = {0,1,2,3,4,5,6,7,8};
    draw.camera = std::make_shared<vr::Calibration>();
    auto& c = *draw.camera;
    c.width=width; c.height=height; c.lens={aspect,1}; c.zFar=farZ;
    c.depth.resize(width*height);
    for (UINT i=0; i<width*height; ++i) {
        // Occluding pixels and missing depth should not determine scale.
        c.depth[i] = i%7==0 ? .001f : i%11==0 ? 1.f : (i/width<height/2 ? 2.f : 3.f)/farZ;
    }
    const auto projection = [](vr::Snapshot& s, float scale) {
        // Infinite far plane. Clip w = scale*z and clip z = w - 0.1*scale.
        const float m[16]{scale/aspect,0,0,0, 0,scale,0,0, 0,0,scale,scale, 0,0,-.1f*scale,0};
        s.cb.resize(sizeof(m));
        std::memcpy(s.cb.data(),m,sizeof(m));
    };
    projection(draw,40);
    {
        // Depth on this slanted panel varies continuously from 2 m to 4 m.
        // Analytic reciprocal depth is affine in normalized screen x.
        auto slope = draw;
        const XMFLOAT3 panel[]{
            {-1.5f*aspect,-1,2}, {-1.5f*aspect,1,2}, {3*aspect,-2,4}, {3*aspect,2,4}
        };
        slope.vb.resize(sizeof(panel));
        std::memcpy(slope.vb.data(),panel,sizeof(panel));
        slope.indices = {0,1,2,1,2,3};
        slope.camera = std::make_shared<vr::Calibration>(c);
        for (UINT i=0; i<width*height; ++i) {
            const float x = (i%width+.5f)*2.f/width-1.f;
            slope.camera->depth[i] = 1.f/((.375f-x/6.f)*farZ);
        }
        vr::SurfaceMesh sloped;
        vr::replaySnapshots({slope},&sloped);
        expect(sloped.vertices.size()==6 && sloped.parts.size()==1 &&
               std::abs(sloped.parts[0].source.unitsPerMeter-40)<.02,
               "incorrect scale from perspective-interpolated depths");
    }
    auto outlier = draw, plane = draw, invalid = draw;
    projection(outlier,80);
    plane.indices.resize(3);
    invalid.indices[0] = UINT_MAX;
    vr::SurfaceMesh mesh;
    const auto report = vr::replaySnapshots({invalid,draw,outlier,plane},&mesh);
    std::puts(report.c_str());
    expect(report.find("scale agreement 2/3") != std::string::npos && mesh.parts.size()==1 &&
           mesh.parts[0].draw==1 && mesh.vertices.size()==12, "outlier, plane or part index");
    const auto& src = mesh.parts[0].source;
    expect(src.valid() && std::abs(src.unitsPerMeter-40)<.001 && std::abs(src.zScale-1)<.00001 &&
           std::abs(src.zBias+4)<.001, "incorrect clip calibration");
    for (size_t i=0; i<mesh.vertices.size(); ++i) {
        const auto& p = points[i%9];
        const auto& q = mesh.vertices[i];
        expect(std::abs(p.x-q.x)<.0001 && std::abs(p.y-q.y)<.0001 && std::abs(p.z-q.z)<.0001,
               "incorrect camera-space metres or vertex order");
    }
    vr::replaySnapshots({draw,outlier},&mesh);
    expect(mesh.vertices.empty() && mesh.parts.empty(), "accepted ambiguous unit scales");
    auto large=draw, lowScale=draw;
    projection(large,160); projection(lowScale,20);
    const auto grouped=vr::replaySnapshots({draw,lowScale,draw,outlier,large,draw},&mesh);
    expect(grouped.find("Scale mode tight cluster")!=std::string::npos &&
           mesh.parts.size()==3 && std::abs(mesh.parts[0].source.unitsPerMeter-40)<.001,
           "failed to isolate a tight group from split, occluded estimates");
    vr::replaySnapshots({draw,draw,draw,outlier,outlier,outlier},&mesh);
    expect(mesh.parts.empty() && mesh.vertices.empty(),"failed to reject equal competing clusters");
    // A projection fit over a narrow depth range may drift by more than
    // 1e-6 in slope despite tiny world-space error. Verify the actual clip
    // relation before sharing it, including the draw's offscreen points.
    auto body=draw,otherScale=outlier;
    body.material=otherScale.material=std::make_shared<vr::Material>();
    vr::replaySnapshots({body,body,body,otherScale,otherScale,otherScale},&mesh);
    expect(mesh.parts.empty() && mesh.vertices.empty(),"material path retained competing scales");
    auto perturbed=body,hidden=body;
    const float noisySlope=40.f*1.00002f;
    std::memcpy(perturbed.cb.data()+10*sizeof(float),&noisySlope,sizeof(float));
    hidden.indices={6,7,8}; // A constant depth triangle outside the source FOV.
    auto unknownPlane=hidden,wrongPlane=hidden;
    unknownPlane.vs=std::make_shared<vr::Program>(*body.vs);
    const float wrongBias=-8;
    std::memcpy(wrongPlane.cb.data()+14*sizeof(float),&wrongBias,sizeof(float));
    const std::vector<vr::Snapshot> snapshots{body,body,body,perturbed,hidden,unknownPlane};
    const auto normalized=vr::replaySnapshots(snapshots,&mesh);
    std::puts(normalized.c_str());
    expect(mesh.parts.size()==5 && mesh.parts.back().draw==4 &&
           mesh.parts[0].source.zScale==mesh.parts[3].source.zScale &&
           normalized.find("same-batch refresh eligibility before/after 0/5")!=std::string::npos,
           "common projection lost valid materials or accepted an unverified plane");
    {
        // The software device is kept between calls. Whatever ran on it
        // before, the result is the same to the last bit as on a new one.
        vr::SurfaceMesh fresh,used,noise;
        vr::releaseReplayDevices();
        const auto made=vr::replayDevicesCreated();
        const auto text=vr::replaySnapshots(snapshots,&fresh);
        for(int i=0;i<3;++i) {
            vr::replaySnapshots({draw,outlier,large},&noise);
            expect(vr::replaySnapshots(snapshots,&used)==text && !fresh.vertices.empty() &&
                   used.vertices.size()==fresh.vertices.size() && used.parts.size()==fresh.parts.size() &&
                   !std::memcmp(used.vertices.data(),fresh.vertices.data(),fresh.vertices.size()*sizeof(vr::SurfacePoint)),
                   "A used software device changed the calibration");
        }
        expect(vr::replayDevicesCreated()==made+1,"A replay still creates its own software device");
    }
    auto sameParts=[](const vr::SurfaceMesh& report,const vr::SurfaceMesh& fit) {
        expect(!report.vertices.empty() && fit.vertices.empty(),"Live fit retained diagnostic triangles");
        expect(!report.parts.empty() && report.parts.size()==fit.parts.size(),"Calibration lost a material");
        for(size_t k=0;k<report.parts.size();++k) {
            const auto& a=report.parts[k]; const auto& b=fit.parts[k];
            expect(a.draw==b.draw && a.source.zBias==b.source.zBias &&
                a.source.zScale==b.source.zScale && a.source.unitsPerMeter==b.source.unitsPerMeter &&
                a.source.lens.tanX==b.source.lens.tanX && a.source.lens.tanY==b.source.lens.tanY,
                "Calibration changed the depth fit");
        }
    };
    vr::SurfaceMesh active;
    vr::replaySnapshots(snapshots,&active,vr::ReplayPurpose::DepthFit);
    sameParts(mesh,active);
    vr::replaySnapshots({body,body,body,otherScale,otherScale,otherScale},&active,vr::ReplayPurpose::DepthFit);
    expect(active.parts.empty() && active.vertices.empty(),"Calibration accepted ambiguous scales");
    {
        std::vector<vr::Snapshot> population(96,body);
        for(auto& item:population) item.vs=std::make_shared<vr::Program>(*body.vs);
        vr::SurfaceMesh diagnosticMesh;
        auto time=[&](vr::ReplayPurpose mode,vr::SurfaceMesh& out) {
            const auto start=std::chrono::steady_clock::now();
            vr::replaySnapshots(population,&out,mode);
            return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        };
        const auto full=time(vr::ReplayPurpose::Diagnostic,diagnosticMesh);
        const auto fit=time(vr::ReplayPurpose::DepthFit,active);
        sameParts(diagnosticMesh,active);
        expect(active.parts.size()==population.size(),"Camera calibration fixture incomplete");
        std::printf("Calibration WARP, %zu draws. Full diagnostic %.2f ms, live fit %.2f ms, all transforms identical.\n",
                    population.size(),full,fit);
    }
    vr::CalibrationCache calibrated;
    vr::SurfaceMesh refreshed;
    expect(calibrated.learn(snapshots,mesh)==1 && calibrated.apply(snapshots,refreshed)==5,
           "small homogeneous residual disabled the entire refresh program");
    {
        // A player can enter alone between two frames. The survey runs on
        // a reduced grid from one depth image. It can verify a new layout
        // against an established camera, never define or alter that camera.
        vr::SurfaceMesh fitted;
        vr::ClipSource common;
        vr::replaySnapshots({body,body,body},&fitted,vr::ReplayPurpose::DepthFit,&common);
        vr::CalibrationCache live;
        expect(common.valid() && live.learn({body,body,body},fitted,common)==1 && live.hasReference(),
               "Initial consensus was not retained");
        auto newcomer=body;
        newcomer.vs=std::make_shared<vr::Program>(*body.vs);
        newcomer.material.reset();
        const auto probe=[&](vr::Snapshot item,unsigned w=width,unsigned h=height) {
            item.camera=std::make_shared<vr::Calibration>(*item.camera);
            std::vector<vr::Snapshot> local{item};
            return live.survey(local,w,h);
        };
        auto bad=newcomer;
        bad.camera=std::make_shared<vr::Calibration>(c);
        bad.camera->lens.tanX+=.1f;
        expect(!probe(bad) && !probe(newcomer,width+1) && !probe(newcomer,width,height-1),
               "Survey ignored a camera resize or lens change");
        bad.camera->lens=c.lens;
        bad.camera->zFar+=1;
        expect(!probe(bad),"Survey ignored a changed far clip");
        bad.camera->zFar=c.zFar;
        for(auto& z:bad.camera->depth) z*=.6f;
        expect(!probe(bad),"Unrelated scene depth verified a shader");
        bad.camera->depth.assign(width*height,1);
        expect(!probe(bad),"Sky established a new binding");
        bad=newcomer;bad.overlay=vr::OverlayBlend::Add;
        expect(!probe(bad),"Read-only overlay taught a binding");
        bad=newcomer;bad.surfaceOnly=true;
        expect(!probe(bad),"A late surface taught an opaque binding");
        bad=newcomer;bad.indices.resize(3);
        expect(!probe(bad),"A flat draw taught an unverified transform");
        bad=newcomer;
        std::memcpy(bad.cb.data()+14*sizeof(float),&wrongBias,sizeof(float));
        expect(!probe(bad),"Matching pixel depths hid a foreign projection");
        bad=newcomer;
        projection(bad,80);
        expect(!probe(bad) && !live.knows(newcomer.vs),"A different unit scale established a new layout");
        bad=newcomer;
        for(size_t i=2;i<bad.vb.size()/sizeof(float);i+=3) {
            const float z=-2.f;
            std::memcpy(bad.vb.data()+sizeof(float)*i,&z,sizeof(float));
        }
        expect(!probe(bad),"A rear-only object verified its own projection");
        expect(probe(newcomer)==1 && !probe(newcomer) && live.knows(newcomer.vs),
               "A lone visible object was delayed or admitted twice");
        newcomer.material=body.material;
        vr::SurfaceMesh ready;
        expect(live.apply({body,newcomer},ready)==2 && ready.parts[1].source.zBias==common.zBias &&
               ready.parts[1].source.unitsPerMeter==common.unitsPerMeter,"A survey replaced the camera");
        vr::replaySnapshots({body,body},&fitted,vr::ReplayPurpose::DepthFit,&common);
        expect(!common.valid() && !live.learn({body,body},fitted,common) && !live.hasReference(),
               "Two visible objects seeded a projection or kept the last camera");
        expect(!probe(newcomer) && !live.knows(newcomer.vs),"A survey rebuilt an empty scene");
    }
    vr::replaySnapshots({body,body,body,wrongPlane},&mesh);
    expect(mesh.parts.size()==3,"incorrect homogeneous term on a submitted offscreen triangle");
    vr::replaySnapshots({body,body,hidden},&mesh);
    expect(mesh.parts.size()==2,"two visible draws inferred an unverified third transform");
    {
        // The game can submit a whole object behind its camera. The WARP
        // stream-output pass must keep its original negative clip W, even
        // though none of these triangles can write a source depth pixel.
        auto rear=body;
        const XMFLOAT3 behind[]{
            {-.7f,.2f,-2}, {0,1,-2}, {.7f,.2f,-2},
            {-1,-.3f,-3}, {0,-1,-3}, {1,-.3f,-3}
        };
        rear.indices.resize(6);
        rear.vb.resize(sizeof(behind));
        std::memcpy(rear.vb.data(),behind,sizeof(behind));
        rear.material=std::make_shared<vr::Material>();
        rear.material->program=std::make_shared<vr::PixelProgram>();
        rear.material->program->textures=1;
        auto& t=rear.material->textures[0];
        t=std::make_shared<vr::TransientImage>();
        t->format=DXGI_FORMAT_R8G8B8A8_UNORM;
        t->w=t->h=1;
        t->pitch=4;
        t->pixels={255,128,64,255};
        auto unknown=rear,flat=rear,badBias=rear,changed=rear,transparent=rear,untextured=rear;
        unknown.vs=std::make_shared<vr::Program>(*rear.vs);
        flat.indices.resize(3);
        std::memcpy(badBias.cb.data()+14*sizeof(float),&wrongBias,sizeof(float));
        changed.cb.resize(80);
        transparent.overlay=vr::OverlayBlend::Alpha;
        untextured.material=body.material;
        const std::vector<vr::Snapshot> input{body,body,body,rear,unknown,flat,badBias,changed,transparent,untextured};
        const auto result=vr::replaySnapshots(input,&mesh);
        expect(result.find("Signed W rear | candidates 7 | accepted 1 | triangles 2")!=std::string::npos &&
               mesh.parts.size()==4 && mesh.parts.back().draw==3 && mesh.vertices.size()==27,
               "rear draw required a matched opaque textured program, shape and independent signed fit");
        // Rear geometry cannot teach refresh a new shader or declaration.
        vr::CalibrationCache forwardOnly,complete;
        auto front=mesh;
        front.parts.pop_back();
        vr::SurfaceMesh a,b;
        expect(forwardOnly.learn(input,front)==1 && complete.learn(input,mesh)==1 &&
               forwardOnly.apply(input,a)==complete.apply(input,b) && !a.parts.empty(),
               "rear geometry changed the forward refresh whitelist");
        for(size_t i=0;i<a.parts.size();++i)
            expect(a.parts[i].draw==b.parts[i].draw,"rear capture changed eligible refresh draws");
        // Check the actual eye transform on the center of a plane 2 m
        // behind the original view. Turning 180 degrees restores positive W.
        for(float sign:{1.f,-1.f}) {
            vr::Eye eye{};
            eye.orientation[1]=1;eye.orientation[3]=0;
            eye.position[0]=sign*.032f;
            eye.left=-aspect;eye.right=aspect;eye.down=-1;eye.up=1;
            float m[16]{};
            expect(vr::eyeClipMatrix(mesh.parts.back().source,eye,m),"rear clip transform");
            const float x=-84*m[8]-80*m[12];
            const float w=-84*m[11]-80*m[15];
            expect(w>0 && std::abs(x/w-sign*.032f/(2.f*aspect))<.0001f,"rear eye disparity or visibility");
        }
        vr::replaySnapshots({body,body,rear},&mesh);
        expect(mesh.parts.size()==2,"rear geometry contributed a vote for its own calibration");
    }
    vr::replaySnapshots({draw},&mesh);
    expect(mesh.vertices.size()==9 && mesh.parts.size()==1, "single calibrated draw");
    c.depth.clear();
    const auto missing = vr::replaySnapshots({draw},&mesh);
    expect(mesh.vertices.empty() && mesh.parts.empty() && missing.find("Stereo pairs 0")!=std::string::npos,
           "missing depth produced artificial or stale geometry");
}
// The same material is needed for the WARP calibration and subsequent
// refreshes, where only draws with replayable materials are retained.
struct PanelMaterial {
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> view;
    explicit PanelMaterial(Fixture& f,vr::DrawBatch& batch) {
        auto code=compile("Texture2D<float4> tex:register(t0); SamplerState samp:register(s0);"
            "float4 main(float4 p:SV_Position):SV_Target{return tex.Sample(samp,p.xy/64);}","ps_5_0");
        ComPtr<ID3D11PixelShader> pixel;
        expect(SUCCEEDED(f.device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&pixel)),
               "Primary material");
        batch.pixel(pixel.Get(),code->GetBufferPointer(),code->GetBufferSize());
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        expect(SUCCEEDED(f.device->CreateTexture2D(&d,nullptr,&texture)) &&
               SUCCEEDED(f.device->CreateShaderResourceView(texture.Get(),nullptr,&view)),"Primary sample");
        D3D11_SAMPLER_DESC sd{};
        sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
        sd.MaxAnisotropy=1;sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
        ComPtr<ID3D11SamplerState> sampler;
        expect(SUCCEEDED(f.device->CreateSamplerState(&sd,&sampler)),"Primary sampler");
        for(unsigned i=0;i<2;++i) f.ctx->DrawIndexed(fixtureCount,3+i*fixtureCount,1);
        f.ctx->PSSetShader(pixel.Get(),nullptr,0);
        f.ctx->PSSetSamplers(0,1,sampler.GetAddressOf());
        const UINT texel=0xff80a0c0;
        f.ctx->UpdateSubresource(texture.Get(),0,nullptr,&texel,4,0);
        f.ctx->PSSetShaderResources(0,1,view.GetAddressOf());
    }
};
// A front-only VS must still pass the preflight after three side captures
// that use a different program. The returning view owns its new pose, UV
// texture and input records, regardless of which angle was fitted last.
void returnToPrimary() {
    Fixture f;
    vr::takeBatch();
    vr::consumedBatch=vr::importedBatch=0;
    vr::DrawBatch batch;
    f.registerInputs(batch);
    auto sideCode=compile("cbuffer View:register(b0){row_major float4x4 projection;};"
        "float4 main(float3 p:POSITION):SV_Position {return mul(float4(-p.x,p.yz,1),projection);}","vs_5_0");
    ComPtr<ID3D11VertexShader> side;
    expect(SUCCEEDED(f.device->CreateVertexShader(sideCode->GetBufferPointer(),sideCode->GetBufferSize(),nullptr,&side))
           && side!=f.vs,"Secondary camera VS");
    batch.program(side.Get(),sideCode->GetBufferPointer(),sideCode->GetBufferSize());
    PanelMaterial surface(f,batch);
    std::shared_ptr<vr::Program> primary;
    constexpr float headings[][2]={{0,1},{1,0},{0,-1},{-1,0},{0,1},{0,1}};
    for(unsigned i=0;i<6;++i) {
        const bool append=i>0 && i<4;
        if(!i) {
            batch.arm(f.device.Get());
            expect(!batch.interruptRefresh() && !batch.resumeRefresh(f.device.Get()),
                   "Initial calibration was interruptible");
        }
        else expect(batch.refresh(f.device.Get(),append),"Refresh after a fitted view");
        f.camera.front[0]=headings[i][0];f.camera.front[2]=headings[i][1];
        f.camera.position[0]=float(i);
        auto* shader=append ? side.Get() : f.vs.Get();
        f.ctx->VSSetShader(shader,nullptr,0);
        const UINT color=0xff855000u+i;
        f.ctx->UpdateSubresource(surface.texture.Get(),0,nullptr,&color,4,0);
        if(i==5) {
            f.ctx->VSSetShader(side.Get(),nullptr,0);
            batch.sample(f.ctx.Get(),side.Get(),fixtureCount,3,1);
            expect(batch.unknownDraws()==1,"Appended angles unexpectedly taught walking refresh");
            f.ctx->VSSetShader(shader,nullptr,0);
        }
        for(unsigned j=0;j<3;++j) batch.sample(f.ctx.Get(),shader,fixtureCount,3+(j%2)*fixtureCount,1);
        batch.opaque(f.moment);
        batch.post(f.ctx.Get());
        f.waitHost();
        batch.post(f.ctx.Get());
        batch.join();
        auto packet=vr::takeBatch();
        expect(packet && packet->sequence==i+1 && packet->mergeAngle==append &&
               packet->draws.size()==3 && packet->mesh.parts.size()==3,"Lost primary or append calibration");
        if(!i) primary=packet->draws[0].vs;
        const auto& shot=packet->draws[0];
        expect((shot.vs==primary)==!append && shot.camera && shot.camera->depth.empty()==(i>=4) &&
               shot.material && shot.material->textures[0] && shot.material->textures[0]->pixels.size()==4 &&
               !std::memcmp(shot.material->textures[0]->pixels.data(),&color,4),"Stale primary program, depth or texture");
        expect(packet->camera.front[0]==headings[i][0] && packet->camera.front[2]==headings[i][1] &&
               packet->camera.position[0]==float(i),"Reused a stale camera pose");
        vr::consumedBatch=i+1;
    }
    // Unlike an appended angle, a deliberate walking calibration can admit
    // new programs. The next ordinary packet must still use the first one.
    auto draw=[&](ID3D11VertexShader* shader,UINT first) {
        f.ctx->VSSetShader(shader,nullptr,0);
        batch.sample(f.ctx.Get(),shader,fixtureCount,first,1);
    };
    auto finish=[&](unsigned sequence) {
        batch.opaque(f.moment);
        auto world=f.moment;
        world.moment=good_render::MOMENT_WORLD_FINISHED;
        batch.world(world);
        batch.post(f.ctx.Get());
        expect(!batch.interruptRefresh(),"Interrupted an already sealed GPU batch");
        f.waitHost();
        batch.post(f.ctx.Get());
        batch.join();
        auto packet=vr::takeBatch();
        expect(packet && packet->sequence==sequence && !packet->mergeAngle &&
               !batch.interruptRefresh(),"Lost or interrupted a completed walking packet");
        vr::consumedBatch=sequence;
        return packet;
    };
    expect(batch.refresh(f.device.Get(),false,true),"Walking depth calibration did not start");
    for(unsigned i=0;i<3;++i) draw(side.Get(),3+(i%2)*fixtureCount);
    auto learned=finish(7);
    expect(batch.learnedShapes()==1 && learned->draws.size()==3 && learned->mesh.parts.size()==3 &&
           learned->draws[0].vs!=primary && learned->draws[0].camera && !learned->draws[0].camera->depth.empty(),
           "Walking depth calibration failed to extend the shader set");
    auto newProgram=learned->draws[0].vs;
    learned.reset();
    const bool originalEffects=vr::captureOverlays.exchange(true);
    expect(batch.refresh(f.device.Get()) && !batch.resumeRefresh(f.device.Get()),
           "Ordinary walking refresh did not start cleanly");
    batch.allowEffects(true);
    f.camera.position[0]=7.f;
    draw(f.vs.Get(),3);
    batch.opaque(f.moment);
    expect(batch.interruptRefresh() && !batch.interruptRefresh(),"Unsealed refresh did not pause once");
    batch.post(f.ctx.Get());
    expect(!vr::takeBatch() && !batch.resumeRefresh(nullptr) && batch.resumeRefresh(f.device.Get()) &&
           !batch.resumeRefresh(f.device.Get()),"Interrupted refresh was published or not resumed exactly once");
    expect(batch.effectsAllowed(),"Map resume lost the requested surface pass");
    // A changed lens can leave every draw unmatched for one interval.
    // There is no XR reader to acknowledge this failed sequence.
    const auto initialFov=f.camera.fov;
    f.camera.fov=initialFov*.85f;
    draw(f.vs.Get(),3);
    batch.opaque(f.moment);
    batch.post(f.ctx.Get());f.waitHost();batch.post(f.ctx.Get());batch.join();
    expect(batch.emptyResult() && batch.needsNewView() && batch.projectionChanged() &&
           !vr::takeBatch() && !vr::canRecapture(8),
           "An empty projection was sent to the XR reader");
    expect(!batch.retryEmpty(nullptr) && batch.retryEmpty(f.device.Get()) &&
           !batch.retryEmpty(f.device.Get()),"Could not retry an empty packet exactly once");
    expect(batch.effectsAllowed(),"Empty retry lost the requested surface pass");
    vr::captureOverlays=originalEffects;
    f.camera.fov=initialFov;
    f.camera.position[0]=8.f;
    draw(side.Get(),3);
    draw(f.vs.Get(),3+fixtureCount);
    auto resumed=finish(8);
    expect(!batch.emptyResult() && !batch.needsNewView() && !batch.projectionChanged() &&
           !batch.retryEmpty(f.device.Get()),"Reused an already published packet");
    vr::lab::ProbeSchedule cadence;
    cadence.started(100);
    expect(!cadence.request(200,false,3) && cadence.request(200,true,3),"Warm probe ignored pacing or urgency");
    cadence.change();
    for(unsigned t=0;t<vr::lab::ProbeSchedule::rounds;++t) {
        const auto now=200+t*210;
        expect(cadence.request(now,false,10) && !cadence.request(now,false,0),"Empty or late background survey");
        cadence.started(now);
        if(t<3) cadence.change();
        expect(!cadence.request(now+200,false,10),"Overlapping background surveys");
    }
    expect(!cadence.remaining && !cadence.request(2000,false,10),"Background survey did not return to idle pacing");
    cadence.arrival();
    expect(!cadence.request(1249,false,1) && cadence.request(1250,false,1),
           "A single new shader was delayed by the idle timer or defeated pacing");
    cadence.started(1250);
    cadence.arrival();
    expect(!cadence.request(1459,false,1) && cadence.request(1460,false,1) &&
           cadence.remaining==vr::lab::ProbeSchedule::rounds-1,"New shaders stacked overlapping surveys");
    vr::lab::LayoutChange layouts;
    expect(!layouts.observe(1,900,35) && !layouts.observe(2,930,498) &&
           !layouts.observe(2,930,498) && !layouts.observe(3,905,48),
           "A repeated packet or one spike triggered calibration");
    expect(!layouts.observe(4,890,462) && !layouts.observe(5,907,473) &&
           layouts.observe(6,940,490),"A shader quality transition failed to request a new fit");
    layouts.scanning(8);
    for(unsigned n=7;n<=40;++n)
        expect(!layouts.observe(n,980,491),"Persistent unsupported shaders caused a rescan loop");
    for(unsigned n=41;n<=44;++n)
        expect(!layouts.observe(n,750,44),"Rearming triggered calibration");
    expect(!layouts.observe(45,800,360) && !layouts.observe(46,810,349) &&
           layouts.observe(47,900,347),"A second transition did not rearm");
    vr::lab::GeometryStart startup;
    vr::lab::GeometryStart loading;
    expect(loading.recover(true,2) && !loading.restore(23) && loading.restore(24) &&
           loading.allowLayer(25,24) && !loading.recover(true,2),"Early recovery did not restore layers exactly once");
    expect(!loading.restore(25),"Unexpected repeated recovery");
    vr::lab::GeometryStart cold;
    expect(!cold.beginLayer(3,2) && !cold.beginLayer(6,0) && cold.budget(6,true,false)==1500 &&
           cold.beginLayer(7,6) && cold.budget(7,true,false)==5000 &&
           cold.beginLayer(8,6) && cold.budget(8,true,false)==5000 &&
           cold.beginLayer(9,8) && cold.budget(9,true,false)==1500 &&
           cold.budget(9,true,true)==20000 && cold.budget(8,false,false)==20000 &&
           !cold.queueGrace(8,cold.budget(8,true,false),true),
           "Cold material compilation needs exactly one bounded in-flight window");
    vr::lab::GeometryStart latePair;
    expect(latePair.queued(170,true,168,168,169) && latePair.queued(170,true,169,169,169) &&
           !latePair.queued(170,true,168,168,168) && !latePair.queued(170,true,0,168,169) &&
           !latePair.queued(170,false,168,168,169) && !latePair.queued(170,true,44,44,169) &&
           !latePair.queued(170,true,169,168,169) && !latePair.queued(170,true,170,170,170) &&
           latePair.queueGrace(170,1500,true)==3500 && !latePair.queueGrace(170,1500,true),
           "A late stereo pair received no grace or extended the wrong queue");
    vr::lab::GeometryStart busy;
    expect(!busy.queueGrace(17,1500,false) && !busy.queueGrace(1,20000,true) &&
           busy.queueGrace(17,1500,true)==3500 && !busy.queueGrace(17,1500,true) &&
           busy.queueGrace(18,1500,true)==3500 && busy.recover(true,18,true) &&
           !busy.restore(23) && busy.restore(24) && !busy.recover(true,30,true),
           "GPU delay lost effects permanently or removed the hard recovery bound");
    expect(!startup.allowLayer(2,1) && !startup.allowLayer(5,0) && startup.allowLayer(4,3) &&
           startup.timeout(2,true,false)>startup.timeout(4,true,false) && startup.timeout(4,true,false)==1500,
           "Walking effects started before fresh geometry");
    expect(startup.allowLayer(57,4) && !startup.allowLayer(4,57) && !startup.allowLayer(4,4),
           "Effect readiness must survive missed display frames and reject stale session reports");
    expect(!startup.recover(false) && startup.recover(true) && !startup.allowLayer(5,4) &&
           !startup.restore(24) && !startup.recover(true),
           "Restart bypassed the recovery limit");
    expect(!batch.unknownDraws() && resumed->camera.position[0]==8.f &&
           resumed->draws.size()==2 && resumed->mesh.parts.size()==2 &&
           resumed->draws[0].vs==newProgram && resumed->draws[1].vs==primary &&
           resumed->draws[0].camera && resumed->draws[0].camera->depth.empty(),
           "Resumed walking lost a learned shader or retained the interrupted draw");
    expect(!batch.resetCapture(),"Restart accepted an active producer");
    batch.cancelCapture();
    expect(batch.resetCapture() && !vr::canRecapture(8),"Restart kept old publication tokens");
    batch.arm(f.device.Get());
    for(unsigned i=0;i<3;++i) draw(f.vs.Get(),3+(i%2)*fixtureCount);
    auto restarted=finish(1);
    expect(restarted->mesh.parts.size()==3 && restarted->draws.front().vs==primary &&
           !restarted->draws.front().camera->depth.empty(),"Fresh calibration lost the shader registry");
    // Simulate a mount arriving with a program absent from the initial frame.
    // A sparse private probe runs beside a normal primary-only refresh.
    batch.setAutoLearn(true);
    batch.prioritizeAutoLearn();
    expect(batch.refresh(f.device.Get()) && batch.autoLearning(),"Mount priority did not start a probe");
    for(unsigned i=0;i<3;++i) draw(f.vs.Get(),3+(i%2)*fixtureCount);
    draw(side.Get(),3);
    auto probing=finish(2);
    expect(probing->draws.size()==3 && probing->mesh.parts.size()==3 && batch.unknownDraws()==1 &&
           !batch.autoLearnedShapes() && probing->draws[0].camera->depth.empty(),
           "Probe leaked the unknown draw or forced a full calibration");
    const auto deadline=GetTickCount64()+5000;
    unsigned seq=2;
    while(!batch.autoLearnedShapes()) {
        expect(GetTickCount64()<deadline && batch.refresh(f.device.Get()),"Automatic fit did not complete");
        draw(f.vs.Get(),3);
        draw(side.Get(),3+fixtureCount);
        auto packet=finish(++seq);
        if(!batch.autoLearnedShapes()) {
            expect(packet->mesh.parts.size()==1,"Unknown program admitted before validation");
            Sleep(4);
        } else {
            expect(batch.autoLearnedShapes()==1 && !batch.unknownDraws() && packet->draws.size()==2 &&
                   packet->mesh.parts.size()==2 && packet->draws[0].vs==primary &&
                   packet->draws[1].vs==newProgram && packet->draws[1].camera->depth.empty(),
                   "Automatic fit lost the primary or did not admit the validated program");
        }
    }
    batch.setAutoLearn(false);
    batch.cancelCapture();
    expect(batch.resetCapture() && !batch.autoLearning() && !batch.autoLearnedShapes(),
           "Automatic probe survived capture reset");
    vr::consumedBatch=0;
    batch.finish();
}
void readyBetweenFrames() {
    vr::takeBatch();
    vr::consumedBatch=vr::importedBatch=0;
    Fixture f;
    vr::DrawBatch batch;
    f.registerInputs(batch);
    PanelMaterial surface(f,batch);
    expect(batch.arm(f.device.Get(),true),"Starting calibration for late checks");
    for(unsigned i=0;i<3;++i) batch.sample(f.ctx.Get(),f.vs.Get(),fixtureCount,3+(i%2)*fixtureCount,1);
    batch.opaque(f.moment);
    batch.post(f.ctx.Get());
    f.waitHost();
    expect(!batch.afterBridge(f.ctx.Get()) && !batch.nextDraw(f.ctx.Get()),"Calibration entered late checks");
    batch.post(f.ctx.Get());
    batch.join();
    auto firstPair=vr::takeBatch();
    expect(firstPair && firstPair->sequence==1 && firstPair->mesh.parts.size()==3,"Calibrating the test scene");
    vr::consumedBatch=1;
    D3D11_TEXTURE2D_DESC d{};
    d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    // Full colour and depth on WARP. Only a live, matched world can
    // use the two extra checks. Simulate late calls, a missed opportunity,
    // an interrupt and an ordinary refresh. Never change the source state.
    d.Width=width;d.Height=height;
    d.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> canvas;
    ComPtr<ID3D11RenderTargetView> target;
    expect(SUCCEEDED(f.device->CreateTexture2D(&d,nullptr,&canvas)) &&
           SUCCEEDED(f.device->CreateRenderTargetView(canvas.Get(),nullptr,&target)),"World color");
    f.ctx->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
    auto* ctx=f.ctx.Get();
    auto world=f.moment;
    world.moment=good_render::MOMENT_WORLD_FINISHED;
    for(unsigned i=2;i<=9;++i) {
        expect(batch.refresh(f.device.Get()),"Could not refresh after a late check");
        f.camera.position[0]=float(i);
        const float rgba[]{.2f,float(i)*.05f,.4f,1.f};
        ctx->ClearRenderTargetView(target.Get(),rgba);
        batch.sample(ctx,f.vs.Get(),fixtureCount,3,1);
        batch.opaque(f.moment);
        expect(!batch.nextDraw(ctx) && !batch.afterBridge(ctx),"Partial packet eligible");
        batch.world(world);
        batch.advance(world,i!=2);
        expect(!batch.nextDraw(ctx) && !batch.afterBridge(nullptr),"Out-of-order check");
        if(i==3) expect(!batch.interruptRefresh(),"Cancelled a sealed packet");
        if(i==4) batch.advance(f.moment,true);
        if(i==9) {
            batch.cancelCapture();
            expect(!batch.afterBridge(ctx) && !batch.nextDraw(ctx) && !vr::takeBatch(),
                   "Cancelled capture survived teardown");
            break;
        }
        if(i==5 || i==6) f.waitHost();
        const bool first=batch.afterBridge(ctx);
        const bool retry=batch.waitingForGpu();
        expect(first==(i>=5) && !batch.afterBridge(ctx) && !batch.nextDraw(nullptr),"Late check not single use");
        f.waitHost();
        expect(batch.nextDraw(ctx)==(first && retry) && !batch.nextDraw(ctx),"Draw retry escaped its scene");
        if(i>=5) {
            batch.join();
            expect(!batch.waitingForGpu() && std::atomic_load(&vr::queuedBatch),
                   "Ready scene waited an extra game frame");
        }
        batch.post(ctx);
        batch.join();
        auto got=vr::takeBatch();
        if(!got) std::fprintf(stderr,"Scene %u missing, %s\n",i,batch.progress().c_str());
        expect(got && got->sequence==i,"Lost matched scene");
        expect(got->matched.color && got->matched.depth && got->matched.info.sequence==i,
               "Wrong colour or depth after a late check");
        expect(got->camera.position[0]==float(i) && got->mesh.parts.size()==1,
               "Wrong camera or mesh after a late check");
        expect(!vr::takeBatch(),"A scene was submitted twice");
        expect(!batch.afterBridge(ctx) && !batch.nextDraw(ctx),"Stale callback launched a second job");
        vr::consumedBatch=i;
    }
    batch.join();
    std::puts("PASS: complete-scene handoff, bounded late checks, fallback and cancellation.");
    vr::consumedBatch=0;
    batch.finish();
}
void cachedCalibration() {
    vr::Snapshot a;
    a.vs=std::make_shared<vr::Program>();
    a.stride=stride;
    a.cb.resize(64);
    a.layout.push_back({"POSITION",0,element.Format,0});
    a.camera=std::make_shared<vr::Calibration>();
    a.camera->width=width; a.camera->height=height; a.camera->zFar=farZ; a.camera->lens={aspect,1};
    auto b=a;
    b.vs=std::make_shared<vr::Program>();
    const auto source=vr::ClipSource::perspective(a.camera->lens,40,4,4000);
    vr::SurfaceMesh fitted, fresh;
    fitted.parts={{0,source},{1,source},{2,source}};
    vr::CalibrationCache cache;
    expect(cache.learn({a,a,b},fitted)==2,"failed to learn three validated draws");

    auto next=a;
    next.camera=std::make_shared<vr::Calibration>(*a.camera);
    next.material=std::make_shared<vr::Material>();
    auto unrelated=next;
    unrelated.vs=std::make_shared<vr::Program>(*next.vs);
    expect(cache.knows(a.vs) && cache.knows(b.vs) && !cache.knows(nullptr) && !cache.knows(unrelated.vs),
           "refresh program preflight lost identity");
    auto changedStride=next, changedConstants=next, changedLayout=next;
    ++changedStride.stride;
    changedConstants.cb.resize(96);
    ++changedLayout.layout[0].offset;
    expect(cache.apply({changedStride,changedConstants,changedLayout},fresh)==0,
           "refresh accepted unknown input bindings");
    fresh.vertices.push_back({0,0,1});
    expect(cache.apply({a,unrelated,next},fresh)==1 && fresh.vertices.empty() &&
           fresh.parts[0].draw==2 && fresh.parts[0].source.zBias==source.zBias,
           "refresh retained geometry, used missing material or matched another program");
    vr::CalibrationCache unseeded;
    expect(!unseeded.extend({next,next,next},fitted),"extension created an unanchored calibration");
    auto duplicate=fitted;
    duplicate.parts.back().draw=1;
    expect(!cache.extend({unrelated,changedStride,next},duplicate) && !cache.knows(unrelated.vs),
           "extension counted duplicate votes");
    auto wrong=fitted;
    for(auto& part:wrong.parts) part.source.unitsPerMeter*=3;
    expect(!cache.admitProbe({unrelated,unrelated,unrelated},wrong) && !cache.knows(unrelated.vs),
           "Automatic probe accepted a foreign projection");
    auto overlay=unrelated;
    overlay.overlay=vr::OverlayBlend::Alpha;
    auto alpha=fitted;
    expect(!cache.admitProbe({overlay,overlay,overlay},alpha) && !cache.knows(overlay.vs),
           "An overlay taught a camera projection");
    unsigned unfamiliar=0;
    expect(cache.apply({next,changedLayout,overlay},fresh,&unfamiliar)==1 && unfamiliar==1 &&
           cache.knownBinding(next,64) && !cache.knownBinding(next,96) &&
           !cache.knownBinding(changedLayout,64),"Automatic binding preflight missed a new declaration");
    for (int change=0; change<5; ++change) {
        *next.camera=*a.camera;
        if (change==0) ++next.camera->width;
        if (change==1) ++next.camera->height;
        if (change==2) next.camera->lens.tanX+=.01f;
        if (change==3) next.camera->lens.tanY+=.01f;
        if (change==4) next.camera->zFar+=1;
        expect(!cache.apply({next},fresh) && fresh.parts.empty(),"reused changed camera calibration");
        auto other=fitted;
        for(auto& p:other.parts) p.source.lens=next.camera->lens;
        expect(!cache.extend({unrelated,unrelated,unrelated},other) && !cache.knows(unrelated.vs),
               "extension admitted new program after source camera change");
    }
    *next.camera=*a.camera;
    for(int change=0;change<3;++change) {
        auto conflict=fitted;
        for(auto& p:conflict.parts) {
            if(change==0) p.source.unitsPerMeter*=2;
            if(change==1) p.source.zScale+=.001f;
            if(change==2) p.source.zBias*=2;
        }
        expect(!cache.extend({unrelated,changedStride,next},conflict) &&
               !cache.knows(unrelated.vs) && cache.apply({changedStride,next},fresh)==1,
               "conflicting extension leaked a partial update");
    }
    auto nearFit=fitted;
    for(auto& p:nearFit.parts) p.source.unitsPerMeter*=1.00075f;
    expect(cache.extend({unrelated,changedStride,next},nearFit)==2 &&
           !cache.extend({unrelated,changedStride,next},nearFit) &&
           cache.apply({next,changedStride,unrelated,changedLayout},fresh)==3 &&
           fresh.parts[0].source.unitsPerMeter==source.unitsPerMeter &&
           fresh.parts[1].source.unitsPerMeter==source.unitsPerMeter &&
           fresh.parts[2].source.unitsPerMeter==nearFit.parts[0].source.unitsPerMeter &&
           cache.knows(b.vs),"extension lost prior fits, doubled a shape or changed a projection");
    for(auto& p:nearFit.parts) p.source.unitsPerMeter*=1.00075f;
    expect(!cache.extend({changedLayout,next,next},nearFit) &&
           cache.apply({changedLayout,changedStride,unrelated,next},fresh)==3,
           "successive fits drifted away from the primary projection");
    std::vector<vr::Snapshot> many(vr::CalibrationCache::programCapacity/2,next);
    vr::SurfaceMesh wide;
    for(unsigned i=0;i<many.size();++i) {
        many[i].vs=std::make_shared<vr::Program>();
        wide.parts.push_back({i,source});
    }
    expect(cache.extend(many,wide)==many.size(),"valid fit near program limit failed");
    const auto previous=many.front().vs;
    for(auto& d:many) d.vs=std::make_shared<vr::Program>();
    expect(!cache.extend(many,wide) && !cache.knows(many.front().vs) &&
           cache.knows(previous) && cache.knows(next.vs),"extension exceeded program limit or evicted old fits");
    for (int change=0; change<4; ++change) {
        auto mixed=fitted;
        auto& other=mixed.parts[1].source;
        if (change==0) other.unitsPerMeter*=2;
        if (change==1) other.zScale+=.001f;
        if (change==2) other.zBias*=2;
        if (change==3) other.lens.tanX+=.01f;
        expect(cache.learn({a,a,b},mixed)==0,"inconsistent program survived validation");
    }
    fitted.parts[2].draw=1;
    expect(!cache.learn({a,a,b},fitted) && !cache.knows(next.vs) && !cache.apply({next},fresh),
           "a duplicate draw counted twice or failed learning left stale calibration");
}
} // namespace


namespace vr {
// WARP has no need for an XR device or cross-device keyed handles in
// this test. Use real state, the production staging and an event fence.
struct IntervalTest {
#include "PlacementCaptureTests.inl"
    static void delayedInputs(ID3D11Device* gpu=nullptr,bool cancel=false) {
        using namespace drawfixture;
        vr::takeBatch();
        vr::consumedBatch=vr::importedBatch=0;
        Fixture f(gpu);
        const auto ctx=f.ctx.Get();
        auto batch=std::make_unique<DrawBatch>();
        f.registerInputs(*batch);
        PanelMaterial surface(f,*batch);
        auto code=compile("Texture2D<float4> tex:register(t0); SamplerState samp:register(s0);"
            "cbuffer Shade:register(b0){float4 color;}"
            "float4 main(float4 p:SV_Position):SV_Target{return tex.Sample(samp,p.xy/64)*color;}","ps_5_0");
        ComPtr<ID3D11PixelShader> ps;
        expect(SUCCEEDED(f.device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps)),
               "Readback shader");
        batch->pixel(ps.Get(),code->GetBufferPointer(),code->GetBufferSize());
        ctx->PSSetShader(ps.Get(),nullptr,0);
        const float shade[]{.12f,.4f,.6f,.9f};
        auto constants=f.buffer(D3D11_BIND_CONSTANT_BUFFER,sizeof shade,shade);
        ctx->PSSetConstantBuffers(0,1,constants.GetAddressOf());
        expect(batch->arm(f.device.Get(),true),"Readback arm");
        for(unsigned i=0;i<3;++i) batch->sample(ctx,f.vs.Get(),fixtureCount,3+(i%2)*fixtureCount,1);
        batch->opaque(f.moment);
        batch->post(ctx);
        const float later[]{0.f,0.f,0.f,0.f};
        ctx->UpdateSubresource(constants.Get(),0,nullptr,later,0,0);
        f.waitHost();
        expect(batch->work_.size()==3 && batch->work_[0].material.data && batch->work_[0].vertex.page &&
               batch->work_[0].material.ranges[0].page && batch->vertexReadback_.count()==1 &&
               batch->pixelReadback_.count()==1,
               "Missing staged constant sources");
        PoseReadbackTest delayed{ctx};
        // Delay first vertex, first pixel, depth and mesh. A busy pixel
        // unmaps its matching vertex page. The second draw then needs
        // one more map of that shared page to continue at its own range.
        for(UINT at:{1u,2u,4u,5u}) {
            delayed.delay=at;
            const auto start=GetTickCount64();
            do {
                expect(!batch->stageInputs(&delayed) && delayed.mapped==delayed.unmapped &&
                       !batch->delivered_ && !vr::takeBatch(),"Partial scene leaked during a busy read");
                if(!delayed.delay) break;
                expect(GetTickCount64()-start<500,"Stalled test fixture");
                Sleep(1);
            } while(true);
            expect(delayed.mapped+1==at,"A staged row was read more than once");
        }
        delayed.holdTextures=true;
        batch->launch(ctx,&delayed);
        const auto held=delayed.held;
        expect(held>=2 && batch->mappedContext_ && batch->readersDone_ && batch->waitingForGpu() &&
               !batch->delivered_ && !vr::takeBatch(),"First texture delay published a partial scene");
        batch->launch(ctx,&delayed);
        expect(delayed.held>held && batch->waitingForGpu() && !batch->delivered_ && !vr::takeBatch(),
               "Second texture delay discarded the scene");
        if(cancel) {
            batch->cancelCapture();
            expect(!batch->mappedContext_ && batch->resetCapture() && !vr::takeBatch(),
                   "Travel failed to release a deferred readback");
            batch->finish();
            return;
        }
        const auto start=GetTickCount64();
        do {
            batch->post(ctx);
            if(!batch->waitingForGpu()) break;
            expect(GetTickCount64()-start<500,"Stalled full scene");
            Sleep(1);
        } while(true);
        batch->join();
        auto first=vr::takeBatch();
        expect(first && first->draws.size()==3 && first->mesh.parts.size()==3,"Busy read removed a mesh");
        const auto& stats=first->evidence.inputs;
        expect(stats.vertexWait && stats.pixelWait && stats.depthWait && stats.pageWait && stats.textureWait>=2,
               "Busy input was not attributed to its staging group");
        for(const auto& d:first->draws) {
            expect(d.material && d.material->textures[0] && d.material->textures[0]->pixels.size()==4 &&
                   d.material->constants[0].size()==sizeof shade &&
                   !std::memcmp(d.material->constants[0].data(),shade,sizeof shade),
                   "Material came from the wrong frame");
        }
        batch->finish();
        std::puts("PASS: independent vertex, pixel, depth, mesh and texture delays preserved the original scene.");
    }
    static void run() {
        using namespace drawfixture;
        using Microsoft::WRL::ComPtr;
        Fixture f;
        auto batch=std::make_unique<DrawBatch>();
        // Reproduce the resize stall with no dependence on host speed.
        // Capture 12 was past its fence, but still owned by the reader
        // when the display temporarily stopped reporting scene 11.
        {
            auto step=std::make_unique<DrawBatch>();
            vr::lab::GeometryStart timing;
            step->sequence_=12;
            step->enabled_=step->sealed_=true;
            expect(!step->processingCapture(12),"An unsubmitted job requested CPU time");
            step->delivered_=true;
            expect(step->processingCapture(12) && !step->processingCapture(11) &&
                   timing.queueGrace(12,1500,step->processingCapture(12))==3500,
                   "A delayed scene reader restarted the renderer");
            step->completed_=true;
            step->published_=true;
            expect(!step->processingCapture(12) && timing.queued(12,step->readyForImport(),11,11,11) &&
                   !timing.queueGrace(12,1500,true),"Publication extended the same timeout twice");
            step->enabled_=false;
            step->completed_=false;
            expect(!step->processingCapture(12),"A cancelled copy requested time on the next map");
        }
        f.registerInputs(*batch);
        const auto now=GetTickCount64();
        auto& gate=batch->historyGate_;
        gate=std::make_unique<BetweenFrames>();
        const BetweenFrames::Key old{1,2,3,4},flash{1,2,4,4};
        gate->full(old);
        gate->advance(f.moment,100);
        gate->begin(f.moment,120);
        expect(!gate->eligible(old,10) && gate->eligible(flash,10),"Duplicate previous emission");
        expect(!gate->eligible(flash,12),"Mixed render targets");
        gate->end(12);
        BetweenFrame data;
        expect(!gate->accept(flash,1,f.moment,140,data),"Missing colour boundary");
        gate->begin(f.moment,154); gate->eligible(flash,10);gate->end(10);
        const auto flashView=DrawCamera::begin();
        gate->finish(flashView);
        expect(gate->accept(flash,2,f.moment,170,data) && data.captured==154,"Missing complete pulse");
        auto emitted=f.camera,received=f.camera;
        emitted.position[0]+=.375f;received.position[0]-=.25f;
        flashView->publish(emitted,true);
        CameraDelta reference{};
        expect(relativeCamera(emitted,received,reference) && data.align(received) &&
               !std::memcmp(&data.toCurrent,&reference,sizeof(reference)),
               "Flash and destination applied different registrations");
        received.position[0]+=25;
        expect(!data.align(received),"Late correction crossed a teleport");
        expect(!gate->accept(flash,2,f.moment,281,data) && !gate->accept(flash,2,f.moment,145,data),"Stale or future frame");
        f.camera.aspect+=.2f;
        expect(!gate->accept(flash,2,f.moment,170,data),"Mixed fields of view");
        f.camera.aspect-=.2f;
        f.camera.position[2]=22;
        expect(!gate->accept(flash,2,f.moment,170,data),"Teleport");
        f.camera.position[2]=0;
        gate->full(flash);
        expect(!gate->accept(flash,2,f.moment,170,data),"Duplicate next emission");
        gate->clear();gate->begin(f.moment,175);
        expect(!gate->active(),"Map change retained skipped emissions");
        expect(!BetweenFrame::fresh(now,now+126),"Time bound");
        for(unsigned i=1;i<=4096;++i) gate->full({1,i,1,1});
        gate->advance(f.moment,200);gate->begin(f.moment,211);
        expect(!gate->active(),"Overflow treated as absence");
        gate->clear();
        auto* gpu=f.device.Get();
        auto* ctx=f.ctx.Get();
        ComPtr<ID3D11Texture2D> colour,z;
        ComPtr<ID3D11RenderTargetView> rt;
        ComPtr<ID3D11DepthStencilView> ds;
        D3D11_TEXTURE2D_DESC t{};
        t.ArraySize=t.MipLevels=t.SampleDesc.Count=1;t.Width=width;t.Height=height;
        t.Format=DXGI_FORMAT_B8G8R8A8_UNORM;t.BindFlags=D3D11_BIND_RENDER_TARGET;
        expect(SUCCEEDED(gpu->CreateTexture2D(&t,nullptr,&colour)) &&
            SUCCEEDED(gpu->CreateRenderTargetView(colour.Get(),nullptr,&rt)),"effect target");
        t.Format=DXGI_FORMAT_D32_FLOAT;t.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        expect(SUCCEEDED(gpu->CreateTexture2D(&t,nullptr,&z)) &&
            SUCCEEDED(gpu->CreateDepthStencilView(z.Get(),nullptr,&ds)),"effect depth");
        ctx->OMSetRenderTargets(1,rt.GetAddressOf(),ds.Get());
        D3D11_DEPTH_STENCIL_DESC d{}; d.DepthEnable=true;d.DepthFunc=D3D11_COMPARISON_LESS;
        d.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
        ComPtr<ID3D11DepthStencilState> depth;
        expect(SUCCEEDED(gpu->CreateDepthStencilState(&d,&depth)),"effect test");
        ctx->OMSetDepthStencilState(depth.Get(),0);
        D3D11_BLEND_DESC b{};auto& blend=b.RenderTarget[0];blend.BlendEnable=1;
        blend.BlendOp=blend.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        blend.SrcBlend=blend.SrcBlendAlpha=blend.DestBlend=blend.DestBlendAlpha=D3D11_BLEND_ONE;
        blend.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        ComPtr<ID3D11BlendState> bs;
        expect(SUCCEEDED(gpu->CreateBlendState(&b,&bs)),"effect blend");
        ctx->OMSetBlendState(bs.Get(),nullptr,~0u);
        auto code=compile("Texture2D<float4> c:register(t0);float4 main():SV_Target{return c.Load(int3(0,0,0));}","ps_5_0");
        ComPtr<ID3D11PixelShader> ps;
        expect(SUCCEEDED(gpu->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps)),"flash PS");
        batch->pixel(ps.Get(),code->GetBufferPointer(),code->GetBufferSize());
        ctx->PSSetShader(ps.Get(),nullptr,0);
        t.Width=t.Height=1;t.Format=DXGI_FORMAT_R8G8B8A8_UNORM;t.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> fire;
        ComPtr<ID3D11ShaderResourceView> view;
        expect(SUCCEEDED(gpu->CreateTexture2D(&t,nullptr,&fire)) &&
            SUCCEEDED(gpu->CreateShaderResourceView(fire.Get(),nullptr,&view)),"flash image");
        ctx->PSSetShaderResources(0,1,view.GetAddressOf());
        UINT original=0xff123456,mutated=0xffeeeeee;
        ctx->UpdateSubresource(fire.Get(),0,nullptr,&original,4,0);
        {
            auto stage=std::make_unique<DrawBatch>();
            f.registerInputs(*stage);
            stage->pixel(ps.Get(),code->GetBufferPointer(),code->GetBufferSize());
            stage->enabled_=stage->layer_.single=stage->allowFx_=stage->overlays_.enabled=true;
            stage->overlays_.observe(rt.Get(),ds.Get());
            const auto draw=[&](ID3D11BlendState* blendState,UINT mask=~0u) {
                ctx->OMSetBlendState(blendState,nullptr,mask);
                stage->observeBlend(ctx,width,height);
                stage->captureSurface(ctx,width,height,6,3,1,0,0);
            };
            // The rig's census (switched to 0) notes the draw that opens the
            // see-through pass as the game bound it and as the add-on took it.
            expect(LiveSwitch::set("effect-census",false),"The effect census has no switch");
            draw(nullptr);
            expect(!stage->haveOpaque_ && stage->work_.empty(),"Opaque prepass opened the effects interval");
            expect(!stage->census().active(),"The census began before the see-through pass");
            draw(bs.Get());
            expect(stage->haveOpaque_ && stage->work_.size()==1,"Original effect did not open the interval");
            {
                auto& census=stage->census();
                expect(census.active() && census.rows().size()==1,"The census missed the draw that opens the see-through pass");
                const auto& row=census.rows().front();
                expect(row.n==6 && row.blendOn && row.src==D3D11_BLEND_ONE && row.dst==D3D11_BLEND_ONE && row.sceneTarget &&
                       row.game[0].w==1 && row.game[0].h==1 && row.game[0].format==DXGI_FORMAT_R8G8B8A8_UNORM && !row.game[1].w,
                       "The census holds another state than the game bound");
                expect(row.staged && row.surfaceOnly && row.overlay==unsigned(OverlayBlend::Add) && !row.mark,
                       "The census does not say that the add-on took the draw as a see-through one");
                expect(row.material && row.copy[0].w==1 && row.copy[0].h==1 && row.programBytes,
                       "The census does not hold the add-on's copy of the draw's material");
                // The written line, as tools/effect_census.py reads it.
                char folder[MAX_PATH]{};
                GetTempPathA(MAX_PATH,folder);
                const auto path=std::string(folder)+"gw2vr-census-test-"+std::to_string(GetCurrentProcessId())+".txt";
                DeleteFileA(path.c_str());
                expect(census.write(path),"The census was not written");
                std::string text;
                FILE* file=nullptr;
                if(!fopen_s(&file,path.c_str(),"rb") && file) {
                    char part[4096];
                    for(size_t got;(got=std::fread(part,1,sizeof part,file))>0;) text.append(part,got);
                    std::fclose(file);
                }
                if(!std::getenv("GW2VR_KEEP_CENSUS")) DeleteFileA(path.c_str());
                else std::printf("Effect census kept at %s\n",path.c_str());
                expect(text.find(" blend=1 2>2 op1 ")!=std::string::npos && text.find(" tex=1x1f28m1,-,")!=std::string::npos &&
                       text.find("| mark=0 taken=1 see-through=1 ")!=std::string::npos && text.find(" way=4 ")!=std::string::npos &&
                       text.find(" material=1 program=")!=std::string::npos && text.find(" tex=1x1f28L0,-,")!=std::string::npos,
                       "The written census does not say how the add-on took the draw");
                std::printf("Effect census: one draw of the see-through pass written with the game's state and the add-on's copy, %zu bytes.\n",text.size());
            }
            LiveSwitch::set("effect-census",true);
            draw(nullptr);
            expect(stage->work_.size()==2,"Default colour replacement missing");
            auto disabled=b;
            disabled.RenderTarget[0].BlendEnable=FALSE;
            ComPtr<ID3D11BlendState> off,partial;
            expect(SUCCEEDED(gpu->CreateBlendState(&disabled,&off)),"disabled blend state");
            draw(off.Get());
            expect(stage->work_.size()==3 && stage->work_.front().draw.overlay==OverlayBlend::Add,
                   "Disabled blend did not retain its draw position");
            for(unsigned i:{1u,2u}) {
                const auto& out=stage->work_[i].draw;
                expect(out.surfaceOnly && out.strictDepth && out.overlay==OverlayBlend::Captured &&
                       out.factors.src==D3D11_BLEND_ONE && out.factors.dst==D3D11_BLEND_ZERO,
                       "Read-only replacement must preserve RGB and strict depth");
            }
            disabled.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALPHA;
            expect(SUCCEEDED(gpu->CreateBlendState(&disabled,&partial)),"partial blend state");
            draw(partial.Get());draw(off.Get(),0);
            stage->overlays_.depth=0;
            draw(nullptr);
            stage->overlays_.observe(rt.Get(),ds.Get());
            ctx->PSSetShader(nullptr,nullptr,0);
            draw(nullptr);
            ctx->PSSetShader(ps.Get(),nullptr,0);
            expect(stage->work_.size()==3,"Alpha, masked or unverified replacement entered the eye");
            auto stencil=d;
            stencil.StencilEnable=true;
            stencil.StencilWriteMask=0;
            stencil.FrontFace.StencilFunc=D3D11_COMPARISON_ALWAYS;
            stencil.BackFace.StencilFunc=D3D11_COMPARISON_EQUAL;
            expect(OverlayCapture::independentStencil(stencil,D3D11_CULL_BACK) &&
                   !OverlayCapture::independentStencil(stencil,D3D11_CULL_NONE),
                   "Ignored an active stencil mask or rejected an inert one");
            stencil.StencilWriteMask=255;
            stencil.FrontFace.StencilPassOp=D3D11_STENCIL_OP_REPLACE;
            stencil.FrontFace.StencilDepthFailOp=D3D11_STENCIL_OP_KEEP;
            expect(!OverlayCapture::independentStencil(stencil,D3D11_CULL_BACK),"Stencil writer was classified inert");
            {
                // A sheet that blends over the picture AND writes depth, drawn
                // among the see-through effects (the bold rim of Chaos Storm in
                // the census of 24 December: 5220 indices, alpha blend, taken by
                // nobody). Left alone by the solid route it is a see-through
                // surface; taken by the solid route, unblended or with the rig's
                // switch off it stays where it was.
                auto writing=d;
                writing.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
                writing.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
                ComPtr<ID3D11DepthStencilState> writer;
                expect(SUCCEEDED(gpu->CreateDepthStencilState(&writing,&writer)),"writing depth state");
                ctx->OMSetDepthStencilState(writer.Get(),0);
                const auto& counted=stage->surfaceRefusals()[SurfaceRefusal::Writers];
                const auto held=stage->work_.size();
                draw(bs.Get());
                expect(stage->work_.size()==held && !counted,"A depth writer the solid route never saw became a see-through surface");
                stage->observeMarks(ctx,width,height,6,false);
                draw(off.Get());
                expect(stage->work_.size()==held && !counted,"Solid scenery drawn late became a see-through surface");
                expect(LiveSwitch::set("blended-writers",false),"Blended depth writers have no switch");
                stage->observeMarks(ctx,width,height,6,false);
                draw(bs.Get());
                const bool rested=stage->work_.size()==held && !counted;
                LiveSwitch::set("blended-writers",true);
                expect(rested,"The switch does not keep blended depth writers out");
                stage->observeMarks(ctx,width,height,6,false);
                stage->work_.push_back(stage->work_.back()); // the solid route takes it
                draw(bs.Get());
                expect(stage->work_.size()==held+1 && !counted,"A sheet the solid route took was taken a second time");
                stage->work_.pop_back();
                stage->observeMarks(ctx,width,height,6,false);
                draw(bs.Get());
                expect(stage->work_.size()==held+1 && counted==1,"A blended sheet that writes depth was left to nobody");
                const auto& sheet=stage->work_.back().draw;
                expect(sheet.surfaceOnly && sheet.overlay==OverlayBlend::Add && !sheet.strictDepth && stage->work_.back().material.data,
                       "The blended sheet that writes depth is not drawn again with its own blend and material");
                draw(bs.Get());
                expect(stage->work_.size()==held+1 && counted==1,"One look of the solid route served two draws");
                std::printf("Blended sheet that writes depth: taken as a see-through surface %u time, way %u.\n",counted,unsigned(sheet.overlay));
                ctx->OMSetDepthStencilState(depth.Get(),0);
            }
            ctx->OMSetBlendState(bs.Get(),nullptr,~0u);
            std::puts("PASS: ordered read-only replacement, exact depth identity, sample and stencil masks.");
        }
        batch->enabled_=batch->sealed_=batch->layer_.single=batch->allowFx_=true;
        gate->advance(f.moment,GetTickCount64());
        f.camera.position[0]=.4f;
        batch->betweenMoment(f.moment,true);
        expect(batch->betweenActive(),"Skipped frame did not open");
        ledger::Counters ticket;
        ledger::current={&ticket};
        batch->captureBetween(ctx,width,height,6,3,1,0,0,false);
        expect(ledger::drawRoute==ledger::Pulse,"did not stage an interframe indexed emission");
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        batch->captureBetween(ctx,width,height,4,2,0,0,0,true);
        expect(batch->gap_ && batch->gap_->work.size()==2,"ordered direct strip not captured");
        auto boundary=f.moment;boundary.moment=good_render::MOMENT_SURFACE_END;
        batch->betweenMoment(boundary,true);
        expect(!batch->betweenActive(),"interframe spill into UI");
        ctx->UpdateSubresource(fire.Get(),0,nullptr,&mutated,4,0);
        batch->betweenMoment(f.moment,true);
        batch->captureBetween(ctx,width,height,4,2,0,0,0,true);
        expect(batch->gap_->work.size()==2,"a second missed frame repeated a sampled emitter");
        batch->betweenMoment(boundary,true);
        f.camera.position[0]=0;
        expect(batch->gap_->validate(*gate,f.moment,GetTickCount64()),"effect did not survive the following boundary");
        f.waitHost();
        CapturedBatch packet;
        batch->gap_->map(ctx);
        batch->gap_->copy(packet);
        batch->gap_->unmap(ctx);
        ledger::current={};
        expect(packet.between.size()==1 && packet.between[0].draws.size()==2 &&
            std::abs(packet.between[0].toCurrent.translation[0]-.4f)<.001f &&
            ticket.counts[ledger::Resolved]==2 && ticket.counts[ledger::Material]==2,"baked pose or material");
        for(const auto& shot:packet.between[0].draws) {
            auto img=shot.material->textures[0];
            expect(shot.surfaceOnly && shot.overlay==OverlayBlend::Add && shot.indices.size()==6 &&
                !shot.streamedVB && img && img->pixels.size()==4 &&
                !std::memcmp(img->pixels.data(),&original,4),"transient survived with mutated input");
        }
        batch->betweenMoment(f.moment,false);
        expect(!gate && !batch->gap_,"Map or stop retained a transient");
        std::puts("PASS: bounded interframe effect capture with mutable image, list and direct strip, dedupe and expiry.");
    }
};
} // namespace vr

int main(int argc,char** argv) try {
    if(argc==2 && !std::strcmp(argv[1],"--player-hardware")) {
        Microsoft::WRL::ComPtr<ID3D11Device> gpu;
        if(!vr::test::create(false,nullptr,0,&gpu,nullptr) || !vr::test::hardware(gpu.Get())) return 77;
        normalPrelude(gpu.Get());
        packedConstants(gpu.Get());
        posePasses(gpu.Get());
        vr::IntervalTest::placementCapture(gpu.Get());
        vr::IntervalTest::delayedInputs(gpu.Get());
        vr::IntervalTest::delayedInputs(gpu.Get(),true);
        return 0;
    }
    if(argc!=1) throw std::runtime_error("Expected no arguments or --player-hardware");
    normalPrelude();
    packedConstants();
    posePasses();
    vr::IntervalTest::placementCapture();
    vr::IntervalTest::delayedInputs();
    vr::IntervalTest::delayedInputs(nullptr,true);
    vr::IntervalTest::run();
    Fixture f;
    restartCensus(f);
    packedGeometry(f);
    extraTopology(f);
    negative(f);
    positive(f);
    calibratedMesh(f);
    cachedCalibration();
    returnToPrimary();
    readyBetweenFrames();
    std::puts("PASS: indexed staging, WARP stereo replay, calibrated mesh, source state and negative controls.");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
