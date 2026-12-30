#pragma once
#include "ConstantReadback.h"
#ifdef GW2VR_TEST_MATERIAL_TIMING
#include "MaterialTiming.h"
#endif
#ifdef GW2VR_TEST_MAT_CACHE
#include "MatCache.h"
#endif
#ifdef GW2VR_TEST_DRAW_BINDINGS
#include "DrawBindings.h"
#endif
#ifdef GW2VR_TEST_BOUND_RUNS
#include "BoundRuns.h"
#endif
#include "DeviceDirectory.h"
#include "Material.h"
#include "SceneColorVersions.h"
#include "SharedLight.h"
#include "ShadowDepth.h"
#include "LightField.h"
#include "SharedBlocks.h"
#include "SceneEvidence.h"
#include "Snapshot.h"
#ifdef GW2VR_TEST_PIXEL_DELTA
#include "SurfacePages.h"
#endif
#include "Diffuse.h"
#include "ShaderLink.h"
#include "StagePool.h"
#include "ImmutableImages.h"
#include "EyeInputs.h"
#include "LiveSwitch.h"
#include "SceneMark.h"
#include <wrl/client.h>
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <cstring>
#include <atomic>
#include <sstream>
#include <mutex>
#include <unordered_map>
#ifdef GW2VR_EYE_AUDIT
#include <unordered_set>
#endif
#include <algorithm>

namespace vr {
// 0 keeps the legacy 256-pixel selection. Normal and High spend spare
// compressed GPU capacity on one sharper mip, at most 512 pixels.
inline std::atomic<unsigned> textureQuality{1};

// Captures only a bounded subset of texture-using programs. These
// GPU copies are ephemeral inputs of a separate renderer, never file data.
class MaterialCapture {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    // The ordinary path owns only the result of each individual query.
    // Bind the returned ComPtr to a local const reference at the call site.
    struct SingleInputs {
        ID3D11DeviceContext* c;
        Ptr<ID3D11PixelShader> shader() const {
            Ptr<ID3D11PixelShader> ps;
            c->PSGetShader(&ps,nullptr,nullptr);
            return ps;
        }
        Ptr<ID3D11DeviceContext1> context(UINT mask) const {
            Ptr<ID3D11DeviceContext1> newer;
            if(mask) c->QueryInterface(IID_PPV_ARGS(&newer));
            return newer;
        }
        Ptr<ID3D11Device> device() const {
            Ptr<ID3D11Device> dev;
            c->GetDevice(&dev);
            return dev;
        }
        Ptr<ID3D11Buffer> buffer(ID3D11DeviceContext1* newer,UINT i,UINT,UINT& first,UINT& count) const {
            Ptr<ID3D11Buffer> cb;
            if(newer) newer->PSGetConstantBuffers1(i,1,&cb,&first,&count);
            else c->PSGetConstantBuffers(i,1,&cb);
            return cb;
        }
        Ptr<ID3D11SamplerState> sampler(UINT i,UINT) const {
            Ptr<ID3D11SamplerState> sampler;
            c->PSGetSamplers(i,1,&sampler);
            return sampler;
        }
        Ptr<ID3D11ShaderResourceView> view(UINT i,UINT) const {
            Ptr<ID3D11ShaderResourceView> v;
            c->PSGetShaderResources(i,1,&v);
            return v;
        }
    };
    struct Entry {
        std::shared_ptr<PixelProgram> program, surface;
        // Keep the original for the few programs changed by SceneMark.
        std::vector<uint8_t> original;
        const std::vector<uint8_t>& source() const noexcept {
            if(!original.empty()) return original;
            return program->needsDiffuse?program->diffuseSource:program->code;
        }
    };
    using PixelDirectory=DeviceDirectory<ID3D11PixelShader,Entry>;
    struct Attempts {
        Ptr<ID3D11PixelShader> shader;
        uint8_t missed{}; unsigned tried{};
    };
    struct Plane {
        Ptr<ID3D11ShaderResourceView> source;
        Ptr<ID3D11Texture2D> staging;
        std::shared_ptr<TransientImage> result;
        UINT rows{};
        D3D11_MAPPED_SUBRESOURCE mapped{};
        bool light{},immutable{},busy{};
    };
    // Single worker, between launch and join. These are immutable CPU programs
    // from the shader registries, never game COM objects. Cache misses that
    // fail compilation too, so unsupported signatures are tried only once.
    struct DiffusePair {
        std::shared_ptr<Program> vs;
        std::shared_ptr<PixelProgram> source,replacement;
    };
public:
    // The game's pixel programs outlive a single scene. A second capture
    // lane reads the same directory, and one worker at a time adds pairs.
    struct Directory {
        std::mutex guard;
        PixelDirectory programs;
        // Per D3D object, never shared just because bytecode matches.
        std::array<Attempts,256> trials{};
        Attempts& trial(ID3D11PixelShader* ps) noexcept {
            auto& t=trials[((reinterpret_cast<uintptr_t>(ps)>>4)*0x9e3779b97f4a7c15ull)>>56];
            if(t.shader.Get()!=ps) {t={};t.shader=ps;}
            return t;
        }
        std::vector<DiffusePair> pairs;
        size_t codeBytes{},diffuse{};
        unsigned registered{},unsupported{},unmarked{};
        std::atomic<unsigned> captures{1}; // numbers the captures of both lanes
    };
private:
    std::shared_ptr<Directory> directory_=std::make_shared<Directory>();
    std::mutex& guard_=directory_->guard;
    PixelDirectory& programs_=directory_->programs;
    std::vector<DiffusePair>& diffusePairs_=directory_->pairs;
    size_t& codeBytes_=directory_->codeBytes;
    size_t& diffusePrograms_=directory_->diffuse;
    unsigned& registered_=directory_->registered;
    unsigned& unsupported_=directory_->unsupported;
    unsigned& unmarked_=directory_->unmarked; // SceneMark.h
    unsigned capture_{1};
    bool own_{true}; // switches::ownMaterial, read once per capture
    std::vector<Plane> planes_;
#ifdef GW2VR_TEST_MATERIAL_TIMING
    MaterialTiming::Lane matTiming_;
    static bool ordinaryTiming() noexcept {
#ifdef GW2VR_TEST_MAT_CACHE
        if(matCache.mode.load(std::memory_order_relaxed))return false;
#endif
#ifdef GW2VR_TEST_CB_FACTS
        if(cbFacts.mode.load(std::memory_order_relaxed))return false;
#endif
#ifdef GW2VR_TEST_BOUND_RUNS
        if(boundRuns.enabled.load(std::memory_order_relaxed) || boundRuns.split.load(std::memory_order_relaxed))return false;
#endif
#ifdef GW2VR_TEST_DRAW_BINDINGS
        if(drawBindings.enabled.load(std::memory_order_relaxed) || drawBindings.split.load(std::memory_order_relaxed))return false;
#endif
        return true;
    }
#endif
#ifdef GW2VR_TEST_MAT_CACHE
    friend struct MatCacheFixture;
    MatRun* matRun_{};
    // Append-only planes own their SRVs. An index survives vector growth.
    // Keep the texture interface for SceneColorVersions::illumination.
    struct KnownLight {
        size_t plane{};
        Ptr<ID3D11Texture2D> texture;
        D3D11_TEXTURE2D_DESC desc{};
    };
    KnownLight matLights_[2];
#endif
    size_t busy_{},recovered_{};
    template<class Context> void tryMap(Context* c,Plane& p) noexcept {
        auto& image=*p.result;
        D3D11_MAPPED_SUBRESOURCE m{};
        const HRESULT hr=c->Map(p.staging.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
        p.busy=hr==DXGI_ERROR_WAS_STILL_DRAWING;
        if(p.busy) {++busy_;return;}
        if(FAILED(hr)) {++failed_;return;}
        if(!m.pData || m.RowPitch<image.pitch) {
            c->Unmap(p.staging.Get(),0);
            ++failed_;
            return;
        }
        p.mapped=m;
        image.pendingCopy=true;
    }
    StagePool pool_;
    ImmutableImages immutable_;
    SceneColorVersions versions_;
    // Retain only scratch capacity. The last image owner can be the XR
    // worker, the private builder or the game thread. Never recycle storage
    // still referenced by NativeStereo's exact-content check.
    struct Scratch {
        std::mutex mutex;
        std::vector<std::vector<uint8_t>> unused;
        size_t total{};
        void acquire(std::vector<uint8_t>& out,size_t size) {
            std::lock_guard guard(mutex);
            for(auto i=unused.size();i>0;--i) if(unused[i-1].capacity()==size) {
                total-=size;
                out.swap(unused[i-1]);
                if(i!=unused.size()) unused[i-1].swap(unused.back());
                unused.pop_back();
                return;
            }
        }
        void put(std::vector<uint8_t>& data) noexcept {
            try {
                const auto n=data.capacity();
                if(n<4096) return;
                std::lock_guard guard(mutex);
                if(n+total>64u*1024*1024 || unused.size()>=2048) return;
                data.clear();
                unused.emplace_back(std::move(data));
                total+=n;
            } catch(...) {} // caching is optional during teardown
        }
    };
    std::shared_ptr<Scratch> scratch_=std::make_shared<Scratch>();
    size_t bytes_{}, visited_{}, matched_{}, ready_{}, sampled_{}, failed_{};
    size_t diffuseDraws_{},diffuseStaged_{};
    std::atomic<unsigned> polishedDraws_{},polishedMisses_{},simpleDraws_{};
    std::array<std::atomic<unsigned>,15> simpleWhy_{}; // by Refusal
    std::array<std::atomic<unsigned>,17> ownLost_{}; // failed tries of polished() by texture slot, 16: another input
    int lastLost_{-1};
    size_t lostSlot_[16]{},lightPlanes_{},lightBinds_{},missingProgram_{};
    NormalCapture normals_;
    LightPublisher lighting_,reflections_,atlasPublisher_;
    Ptr<ID3D11ShaderResourceView> mirrorInput_;
    std::shared_ptr<LightTicket> mirrorCopy_;
    Ptr<ID3D11ShaderResourceView> atlasView_;
    std::shared_ptr<TransientImage> atlasImage_;
    ShadowDepth comparisonDepth_;
    LightPublisher comparisonPublisher_;
    Ptr<ID3D11Texture2D> comparisonFallback_;
    bool shareComparison_{},comparisonUnavailable_{};
    Ptr<ID3D11ShaderResourceView> comparisonView_;
    std::shared_ptr<TransientImage> comparisonImage_;
    // Freeze authored material tiles within one pass. A full-detail
    // primary binding and a reduced mask can request different mips from
    // one SRV. The owning planes keep these keys alive. Never let the
    // primary pass seed the transparent pass or the next packet.
    using Tiles=std::unordered_map<ID3D11ShaderResourceView*,size_t>;
    Tiles primaryTiles_[2],surfaceTiles_;
    struct PositionTile {
        Ptr<ID3D11ShaderResourceView> source;
        std::shared_ptr<VertexMap> map;
    };
    std::unordered_map<ID3D11ShaderResourceView*,PositionTile> positionTiles_;
    size_t positionBytes_{};
    unsigned positionPlanes_{},positionLimit_{};
    scenery::PositionEvidence position_;
    void clearTiles() noexcept {
#ifdef GW2VR_TEST_MATERIAL_TIMING
        matTiming_.flush();
#endif
#ifdef GW2VR_TEST_MAT_CACHE
        for(auto& light:matLights_)light={};
#endif
        for(auto& tiles:primaryTiles_) tiles.clear();
        surfaceTiles_.clear();
        positionTiles_.clear();
    }
    size_t tileHits_{};
    BlockPublisher blocks_;
    size_t gpuBytes_{},gpuFallbacks_{};
    UINT quality_{};
    size_t upgraded_{},extraBytes_{};
    bool pressured_{};
    // GPU-only BC tiles have a separate fixed page capacity. Charge them
    // against the scene total, never against the CPU staging allowance
    // for the transparent pass. Reserve room for a single RG32F atlas.
    static constexpr size_t stagingLimit=16u<<20,sceneLimit=160u<<20,atlasLimit=32u<<20;
    size_t overlayBytes_{};
    // A staging-only lane may borrow the immutable program directory.
    // It never borrows main-frame page locks, textures or readback state.
    size_t intervalLimit_{},intervalConstants_{};
    bool fits(size_t size,bool surface,bool atlas) const {
        if(intervalLimit_) return !atlas && bytes_+size+intervalConstants_<=intervalLimit_;
        const auto reserve=surface && !atlas && !atlasImage_ ? atlasLimit : 0;
        return size+bytes_+immutable_.saved()+reserve<=sceneLimit;
    }
    D3D11_TEXTURE2D_DESC lightDescription_{};
    static bool slot(const std::string& line, const char* prefix, unsigned maxCount,unsigned& mask) {
        const auto pos=line.find(prefix);
        if(pos==std::string::npos) return false;
        const auto p=line.c_str()+pos+std::strlen(prefix);
        char* tail=nullptr;
        const auto n=std::strtoul(p,&tail,10);
        if(p==tail || n>=maxCount) return false;
        mask|=1u<<n;
        return true;
    }
    // Why a program is drawn with the simplified material, which shows a
    // dyed part's channel mask. Counted per draw so a session names the cause.
    enum Refusal : uint8_t {Accepted,Bytecode,Cube,Volume,Array,Kind,Slot,Flow,Loop,DepthOutput,Inputs,Plain,Budget,SceneDepth,Blended,refusals};
    static constexpr const char* refusalNames[refusals]{"exact inputs missing","bytecode","cube","volume texture","texture array",
        "other texture kind","slot","call","loop","depth output","inputs","no texture","budget","reads the scene depth","blended"};
    static_assert(refusals==15); // simpleWhy_
    static bool describe(const void* code,SIZE_T len,PixelProgram& result,bool allowCube=false,uint8_t* why=nullptr) {
        const auto no=[&](Refusal cause) {if(why) *why=cause;return false;};
        if(!code || len<32 || len>256*1024 || std::memcmp(code,"DXBC",4)) return no(Bytecode);
        Ptr<ID3DBlob> blob;
        if(FAILED(D3DDisassemble(code,len,0,nullptr,&blob))) return no(Bytecode);
        std::istringstream in(std::string(static_cast<const char*>(blob->GetBufferPointer()),blob->GetBufferSize()));
        bool body=false,fixedCoverage=true;
        ViewportUse use;
        for(std::string line;std::getline(in,line);) {
            if(!body) { body=line.rfind("ps_",0)==0; continue; }
            if(line.find("discard")!=std::string::npos || line.find("oMask")!=std::string::npos ||
               line.find("oCoverage")!=std::string::npos || line.find("oStencilRef")!=std::string::npos)
                fixedCoverage=false;
            use.inspect(line,result.viewport);
            if(use.declared() && line.find("sample")!=std::string::npos) {
                if(line.find(" t10.")!=std::string::npos) result.screenSamples|=Material::reflection;
                if(line.find(" t12.")!=std::string::npos) result.screenSamples|=Material::softDepth;
                if(line.find(" t14.")!=std::string::npos) result.screenSamples|=Material::background;
            }
            if(line.find("dcl_resource")!=std::string::npos) {
                const bool cube=allowCube && line.find("dcl_resource_texturecube ")!=std::string::npos;
                if(!cube && line.find("dcl_resource_texture2d ")==std::string::npos)
                    return no(line.find("texturecube ")!=std::string::npos ? Cube : line.find("texture3d")!=std::string::npos ? Volume :
                              line.find("array")!=std::string::npos ? Array : Kind);
                if(!slot(line," t",16,result.textures)) return no(Slot);
                if(cube && !slot(line," t",16,result.cubes)) return no(Slot);
            } else if(line.find("dcl_sampler")!=std::string::npos) {
                if(!slot(line," s",16,result.samplers)) return no(Slot);
            } else if(line.find("dcl_constantbuffer")!=std::string::npos) {
                // The register prefix is upper or lower case, by compiler version.
                if(!slot(line," CB",4,result.constants) && !slot(line," cb",4,result.constants)) return no(Slot);
            } else if(line.find("loop")!=std::string::npos) return no(Loop);
            else if(line.find("oDepth")!=std::string::npos) return no(DepthOutput);
            else if(line.find("dcl_uav")!=std::string::npos || line.find("dcl_interface")!=std::string::npos ||
                    line.find("dcl_function")!=std::string::npos || line.find("call")!=std::string::npos) return no(Flow);
        }
        if(!body) return no(Bytecode);
        if(!supportsMaterialInputs(code,len)) return no(Inputs);
        if(!result.textures) {
            // Procedural colour and vertex tint need no diffuse binding.
            // Exclude screen-generated masks and depth-only programs.
            Ptr<ID3D11ShaderReflection> shader;
            D3D11_SHADER_DESC desc{};
            D3D11_SIGNATURE_PARAMETER_DESC output{};
            if(result.samplers || FAILED(D3DReflect(code,len,IID_PPV_ARGS(&shader))) ||
               FAILED(shader->GetDesc(&desc)) || desc.OutputParameters!=1 ||
               FAILED(shader->GetOutputParameterDesc(0,&output)) || output.Register ||
               output.SystemValueType!=D3D_NAME_TARGET || (output.Mask&7)!=7 ||
               output.ComponentType!=D3D_REGISTER_COMPONENT_FLOAT32) return no(Plain);
            for(UINT i=0;i<desc.InputParameters;++i) {
                D3D11_SIGNATURE_PARAMETER_DESC input{};
                if(FAILED(shader->GetInputParameterDesc(i,&input)) ||
                   (input.SystemValueType==D3D_NAME_POSITION && input.ReadWriteMask)) return no(Plain);
            }
            result.colorOnly=true;
        }
        // Texture.Load uses integer addressing and does not declare a sampler.
        result.fixedCoverage=fixedCoverage;
        return true;
    }
    static bool shape(DXGI_FORMAT f,UINT w,UINT h,UINT& pitch,UINT& rows) {
        rows=h;
        switch(f) {
        case DXGI_FORMAT_BC1_UNORM:case DXGI_FORMAT_BC1_UNORM_SRGB:
        case DXGI_FORMAT_BC4_UNORM:case DXGI_FORMAT_BC4_SNORM: pitch=((w+3)/4)*8; rows=(h+3)/4; break;
        case DXGI_FORMAT_BC2_UNORM:case DXGI_FORMAT_BC2_UNORM_SRGB:
        case DXGI_FORMAT_BC3_UNORM:case DXGI_FORMAT_BC3_UNORM_SRGB:
        case DXGI_FORMAT_BC5_UNORM:case DXGI_FORMAT_BC5_SNORM:
        case DXGI_FORMAT_BC7_UNORM:case DXGI_FORMAT_BC7_UNORM_SRGB:
        case DXGI_FORMAT_BC6H_UF16:case DXGI_FORMAT_BC6H_SF16: pitch=((w+3)/4)*16; rows=(h+3)/4; break;
        case DXGI_FORMAT_R8_UNORM:case DXGI_FORMAT_A8_UNORM: pitch=w; break;
        case DXGI_FORMAT_R8G8_UNORM:case DXGI_FORMAT_R16_FLOAT:case DXGI_FORMAT_R16_UNORM: pitch=w*2; break;
        case DXGI_FORMAT_R8G8B8A8_UNORM:case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_R32_FLOAT:case DXGI_FORMAT_R16G16_FLOAT:case DXGI_FORMAT_R10G10B10A2_UNORM: pitch=w*4; break;
        case DXGI_FORMAT_R16G16B16A16_FLOAT:case DXGI_FORMAT_R16G16B16A16_UNORM:
        case DXGI_FORMAT_R32G32_FLOAT:pitch=w*8; break;
        default:return false;
        }
        return true;
    }
    static bool diffuseFormat(DXGI_FORMAT format) noexcept {
        switch(format) {
        case DXGI_FORMAT_BC1_UNORM:case DXGI_FORMAT_BC1_UNORM_SRGB:
        case DXGI_FORMAT_BC2_UNORM:case DXGI_FORMAT_BC2_UNORM_SRGB:
        case DXGI_FORMAT_BC3_UNORM:case DXGI_FORMAT_BC3_UNORM_SRGB:
        case DXGI_FORMAT_BC7_UNORM:case DXGI_FORMAT_BC7_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8A8_UNORM:case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        case DXGI_FORMAT_R8G8B8A8_UNORM:case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return true;
        default: return false;
        }
    }
    std::shared_ptr<TransientImage> cube(ID3D11DeviceContext* c,ID3D11ShaderResourceView* view) {
        if(!view) return {};
        for(auto& p:planes_) if(p.source.Get()==view && p.result->cubeMips) return p.result;
        // One cube lights every polished part of a place. If the game can't
        // change it, it is read back once and not for every capture.
        if(!intervalLimit_) if(auto kept=immutable_.find(view,sceneLimit-std::min(sceneLimit,bytes_+immutable_.saved())))
            return kept->cubeMips ? kept : nullptr;
        if(planes_.size()>=2048) return {};
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};view->GetDesc(&srv);
        if(srv.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURECUBE || !cubes::supported(srv.Format)) return {};
        Ptr<ID3D11Resource> res;view->GetResource(&res);
        Ptr<ID3D11Texture2D> tex;
        if(!res || FAILED(res.As(&tex))) return {};
        D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);
        UINT top=srv.TextureCube.MostDetailedMip;
        const UINT levels=d.MipLevels;
        const UINT last=top<levels?top+std::min(levels-top,srv.TextureCube.MipLevels):top;
        // Reflections on a curved surface don't need more than 256 texels.
        while(top+1<last && (d.Width>>top)>256) ++top;
        if(top>=levels || !d.Width || d.Width!=d.Height || d.ArraySize!=6 ||
           d.SampleDesc.Count!=1 || !(d.MiscFlags&D3D11_RESOURCE_MISC_TEXTURECUBE) ||
           d.BindFlags!=D3D11_BIND_SHADER_RESOURCE) return {};
        const UINT side=std::max(1u,d.Width>>top);
        UINT mips=last-top;
        const bool packed=cubes::block(srv.Format)!=0;
        // Compressed levels smaller than a block have no whole-texture copy.
        if(packed) while(mips>1 && (side>>(mips-1))<4) --mips;
        if(side>512 || !mips || (packed && (side<4 || side%4))) return {};
        UINT rows=0;
        for(UINT l=0;l<mips;++l) rows+=6*cubes::rows(srv.Format,std::max(1u,side>>l));
        const size_t bytes=size_t(cubes::pitch(srv.Format,side))*rows;
        if(overlayBytes_+bytes>stagingLimit || !fits(bytes,true,false)) return {};
#ifdef GW2VR_TEST_MATERIAL_TIMING
        MaterialTiming::Span freshClock(matTiming_,MaterialTiming::Fresh);
        MaterialTiming::Span cubeClock(matTiming_,MaterialTiming::Cube);
#endif
        Plane p;
        p.immutable=!intervalLimit_ && d.Usage==D3D11_USAGE_IMMUTABLE;
        d.Width=side;d.Height=packed?4*rows:rows;d.ArraySize=d.MipLevels=1;d.Usage=D3D11_USAGE_STAGING;
        d.Format=srv.Format;
        d.BindFlags=d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        Ptr<ID3D11Device> dev;c->GetDevice(&dev);
        if(!pool_.texture(dev.Get(),d,bytes,p.staging)) return {};
        auto img=std::make_shared<TransientImage>();
        img->cubeMips=mips;img->format=srv.Format;img->w=img->h=side;img->pitch=cubes::pitch(srv.Format,side);
        p.result=img;p.source=view;p.rows=rows;
        UINT row=0;
        for(UINT face=0;face<6;++face) for(UINT l=0;l<mips;++l) {
            c->CopySubresourceRegion(p.staging.Get(),0,0,row,0,tex.Get(),face*levels+top+l,nullptr);
            row+=packed?4*cubes::rows(srv.Format,std::max(1u,side>>l)):std::max(1u,side>>l);
        }
        bytes_+=bytes;overlayBytes_+=bytes;
        planes_.push_back(std::move(p));
        return img;
    }
    // A shadow atlas is depth from a light, not depth from the viewer.
    // Preserve the raw depth and the shader's sampler for both eyes.
    // Reject scene depth, layered resources, and ambiguous second maps.
    std::shared_ptr<TransientImage> comparisonMap(ID3D11DeviceContext* c,ID3D11ShaderResourceView* view,
        ID3D11Texture2D* source,const D3D11_SHADER_RESOURCE_VIEW_DESC& srv,D3D11_TEXTURE2D_DESC d) {
        if(intervalLimit_ || srv.Texture2D.MostDetailedMip || srv.Texture2D.MipLevels!=1 ||
           d.Format!=DXGI_FORMAT_R24G8_TYPELESS || d.Width!=d.Height || d.Width<64 || d.Width>2048 ||
           d.ArraySize!=1 || d.MipLevels!=1 || d.SampleDesc.Count!=1 || d.SampleDesc.Quality ||
           d.Usage!=D3D11_USAGE_DEFAULT || d.CPUAccessFlags || d.MiscFlags ||
           d.BindFlags!=(D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE)) return {};
        D3D11_VIEWPORT vp{};
        UINT count=1;
        c->RSGetViewports(&count,&vp);
        if(count!=1 || !vp.Width || !vp.Height || (vp.Width==d.Width && vp.Height==d.Height)) return {};
        if(comparisonView_) return comparisonView_.Get()==view?comparisonImage_:nullptr;
        const auto bytes=4ull*d.Width*d.Height;
        if(planes_.size()>=2048 || !fits(bytes,false,false)) return {};
#ifdef GW2VR_TEST_MATERIAL_TIMING
        MaterialTiming::Span freshClock(matTiming_,MaterialTiming::Fresh);
        MaterialTiming::Span shadowClock(matTiming_,MaterialTiming::Shadow);
#endif
        Ptr<ID3D11Device> device;
        c->GetDevice(&device);
        d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        Plane p;
        if(!pool_.texture(device.Get(),d,bytes,p.staging)) return {};
        auto img=std::shared_ptr<TransientImage>(new TransientImage,[pool=scratch_](TransientImage* t) {
            pool->put(t->pixels);delete t;
        });
        img->format=srv.Format;img->w=d.Width;img->h=d.Height;img->pitch=4*d.Width;
        p.source=view;p.result=img;p.rows=d.Height;
        // Preserve this exact version even when GW2 reuses the texture
        // for another light before the end of the frame. No dispatch in
        // the draw hook. Keep an ordinary staging allocation for fallback.
        if(shareComparison_ && !comparisonUnavailable_ && comparisonPublisher_.available()) {
            if(comparisonDepth_.snapshot(c,source))comparisonFallback_=p.staging;
            else comparisonUnavailable_=true;
        }
        if(!comparisonFallback_)c->CopyResource(p.staging.Get(),source);
        planes_.push_back(std::move(p));
        comparisonView_=view;comparisonImage_=img;
        bytes_+=bytes;
        return img;
    }
#ifdef GW2VR_TEST_MAT_CACHE
    // Restricted to opaque t13..15. These roles cannot enter the authored
    // mip cache. The caller still reads the current binding on every draw.
    std::shared_ptr<TransientImage> repeatedRole(ID3D11DeviceContext* c,ID3D11ShaderResourceView* view,
                                                 UINT index,bool& viewLight14,bool& viewLight13) {
        auto& run=*matRun_;
        ++run.probes;
        const auto ordinary=[&] {return stage(c,view,index,false,false,viewLight14,viewLight13,false,false);};
        const auto* known=index==15?nullptr:&matLights_[index-13];
        std::shared_ptr<TransientImage> image;
        bool out13=viewLight13,out14=viewLight14;
        constexpr auto bgra=DXGI_FORMAT_B8G8R8A8_UNORM;
        if(known) {
            if(!known->texture || known->plane>=planes_.size())return ordinary();
            const auto& p=planes_[known->plane];
            if(!p.light || p.source.Get()!=view || !p.result || p.result->format!=bgra)return ordinary();
            image=p.result;
            const auto& d=known->desc;
            if(index==14)out14=LightPublisher::eligible(index,bgra,d);
            else out13=(d.BindFlags&D3D11_BIND_RENDER_TARGET) && LightPublisher::viewImage(bgra,d);
        } else {
            if(atlasView_.Get()!=view || !atlasImage_)return ordinary();
            image=atlasImage_;
        }
        ++run.hits[index-13];
        if(run.verify) {
            // Re-query the live objects and compare the predicted result to
            // the ordinary implementation *on this draw*. Only the ordinary
            // path performs any illumination, accounting or copy work here.
            Ptr<ID3D11ShaderResourceView> bound;
            c->PSGetShaderResources(index,1,&bound);
            D3D11_SHADER_RESOURCE_VIEW_DESC srv{};view->GetDesc(&srv);
            Ptr<ID3D11Resource> source;view->GetResource(&source);
            Ptr<ID3D11Texture2D> tex;
            D3D11_TEXTURE2D_DESC d{};
            if(source && SUCCEEDED(source.As(&tex)))tex->GetDesc(&d);
            const bool same=bound.Get()==view && tex && srv.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D &&
                (known?(tex==known->texture && srv.Format==bgra && d.MipLevels==1 &&
                        !std::memcmp(&known->desc,&d,sizeof d)):
                    (srv.Format==DXGI_FORMAT_R32G32_FLOAT && d.Width==d.Height && d.MipLevels==1 &&
                     d.BindFlags==D3D11_BIND_SHADER_RESOURCE && d.Usage==D3D11_USAGE_DEFAULT));
            const auto expected=lightBinds_+size_t(known!=nullptr);
            auto description=lightDescription_;
            if(index==14 && !description.Width)description=known->desc;
            auto result=ordinary();
            ++run.checked;
            if(!same || result!=image || out13!=viewLight13 || out14!=viewLight14 ||
               lightBinds_!=expected || std::memcmp(&description,&lightDescription_,sizeof description))++run.wrong;
            return result;
        }
        if(known) {
            viewLight13=out13;viewLight14=out14;
            if(index==14) {
                if(out14)versions_.illumination(c,known->texture.Get(),known->desc);
                if(!lightDescription_.Width)lightDescription_=known->desc;
            }
            ++lightBinds_;
        }
        return image;
    }
#endif
    std::shared_ptr<TransientImage> stage(ID3D11DeviceContext* c, ID3D11ShaderResourceView* view,UINT index,
                                          bool diffuse,bool overlay,bool& viewLight14,bool& viewLight13,bool surface,
                                          bool refractive) {
        if(!view) return {};
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        view->GetDesc(&srv);
        if(srv.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D) return {};
        if(diffuse && (index!=0 || !diffuseFormat(srv.Format))) return {};
        const auto detailRequest=overlay?0u:colorQuality(quality_,index,srv.Format);
        auto& tiles=surface?surfaceTiles_:primaryTiles_[detailRequest!=0];
        if(!overlay || surface) {
            const auto it=tiles.find(view);
            if(it!=tiles.end()) {
                ++tileHits_;
                return planes_.at(it->second).result;
            }
        }
        Ptr<ID3D11Resource> resource;
        view->GetResource(&resource);
        Ptr<ID3D11Texture2D> tex;
        if(!resource || FAILED(resource.As(&tex))) return {};
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        if(srv.Format==DXGI_FORMAT_R24_UNORM_X8_TYPELESS && !diffuse && !overlay && index<10)
            return comparisonMap(c,view,tex.Get(),srv,d);
        // Some devices cannot share R32G32_FLOAT. Try a keyed GPU
        // copy, then use the existing bounded staging path if unavailable.
        // Freeze one map per scene, never alias another resource.
        const bool atlas=srv.Format==DXGI_FORMAT_R32G32_FLOAT;
        if(atlas) {
            if((overlay && !surface) || index!=15 || d.Width!=d.Height || d.MipLevels!=1 ||
               d.BindFlags!=D3D11_BIND_SHADER_RESOURCE || d.Usage!=D3D11_USAGE_DEFAULT) return {};
            if(atlasView_) return atlasView_.Get()==view?atlasImage_:nullptr;
        }
        if(overlay && (d.BindFlags&D3D11_BIND_RENDER_TARGET)) return {};
        // An authored, mipmapped colour tile cannot be a render target,
        // generated mip chain, dynamic map or single-level screen image.
        // Repeated animated quads often read one such mask hundreds of
        // times. One copy per pass leaves room for the rest of the scene.
        const bool chain=d.MipLevels>1 && srv.Texture2D.MipLevels>1 && d.ArraySize==1 &&
            d.SampleDesc.Count==1 && (srv.Format==DXGI_FORMAT_B8G8R8A8_UNORM ||
            srv.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || srv.Format==DXGI_FORMAT_R8G8B8A8_UNORM ||
            srv.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
        const bool materialTile=(!overlay || surface) && d.BindFlags==D3D11_BIND_SHADER_RESOURCE &&
            d.Usage==D3D11_USAGE_DEFAULT && !d.CPUAccessFlags && !d.MiscFlags &&
            (chain || blockSize(srv.Format,d.Format) || srv.Format==DXGI_FORMAT_BC7_UNORM ||
             srv.Format==DXGI_FORMAT_BC7_UNORM_SRGB || srv.Format==DXGI_FORMAT_BC6H_SF16 ||
             srv.Format==DXGI_FORMAT_BC6H_UF16);
        // One frozen per-view lighting input per distinct view in this
        // color pass. Never borrow a mutable screen image across captures.
        const bool light=index>=13 && srv.Format==DXGI_FORMAT_B8G8R8A8_UNORM && d.MipLevels==1;
        // Identify the actual t14 binding before a t13 alias, a second
        // distinct view or an unavailable shared surface forces CPU staging.
        if(index==14) viewLight14=LightPublisher::eligible(index,srv.Format,d);
        if(!overlay && index==14 && viewLight14) versions_.illumination(c,tex.Get(),d);
        // The same screen-sized light can also arrive at t13. Record
        // provenance before the per-view cache resolves an alias. A real
        // material texture in that slot must keep its original sampling.
        if(index==13) viewLight13=(d.BindFlags&D3D11_BIND_RENDER_TARGET) && LightPublisher::viewImage(srv.Format,d);
        if(light && intervalLimit_) return {};
        if(light && index==14 && !lightDescription_.Width) lightDescription_=d;
        if(light) ++lightBinds_;
        const bool immutable=!intervalLimit_ && !light && d.Usage==D3D11_USAGE_IMMUTABLE;
        if(immutable)
            if(auto cached=immutable_.find(view,160u*1024*1024-bytes_-immutable_.saved())) return cached;
        if(light || d.Usage==D3D11_USAGE_IMMUTABLE)
            for(auto& p:planes_) if(p.source.Get()==view && (!light || p.light)) {
#ifdef GW2VR_TEST_MAT_CACHE
                // Learn only a successful ordinary reuse. At this point d
                // is still the original descriptor, before staging changes.
                if(matRun_ && light && index<15 && !diffuse && !overlay && !surface && !refractive)
                    matLights_[index-13]={size_t(&p-planes_.data()),tex,d};
#endif
                return p.result;
            }
        if(planes_.size()>=2048) return {};
        UINT level=srv.Texture2D.MostDetailedMip;
        if(d.ArraySize!=1 || d.SampleDesc.Count!=1 || level>=d.MipLevels ||
            d.BindFlags&(D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_UNORDERED_ACCESS) ||
            d.MiscFlags & ~(D3D11_RESOURCE_MISC_GENERATE_MIPS)) return {};
        const UINT end=level+std::min(d.MipLevels-level,srv.Texture2D.MipLevels);
        while(level+1<end && ((d.Width>>level)>256 || (d.Height>>level)>256)) ++level;
        d.Width=std::max(1u,d.Width>>level);d.Height=std::max(1u,d.Height>>level);
        const UINT limit=light?4096:2048;
        if(d.Width>limit || d.Height>limit) return {};
#ifdef GW2VR_TEST_MATERIAL_TIMING
        // Includes allocation, budget failures and submission of new images.
        // Existing tiles, shared lights, atlases and immutable hits end above.
        MaterialTiming::Span freshClock(matTiming_,MaterialTiming::Fresh);
#endif
        Plane p;
        auto img=std::shared_ptr<TransientImage>(new TransientImage,[pool=scratch_](TransientImage* t){
            pool->put(t->pixels); delete t;
        });
        img->w=d.Width;img->h=d.Height;img->level=level-srv.Texture2D.MostDetailedMip;
        img->format=srv.Format;
        if(!shape(img->format,img->w,img->h,img->pitch,p.rows)) return {};
        size_t size=size_t(p.rows)*img->pitch;
        if(!fits(size,surface,atlas)) return {};
        if(overlay && !surface && (size+overlayBytes_>stagingLimit ||
           size+bytes_+immutable_.saved()>128u*1024*1024))
            return {};
        if(light && LightPublisher::eligible(index,srv.Format,d)) {
            // Keep only one export surface per capture. Subsequent distinct
            // views and unsupported devices use the normal capped CPU path.
            if(!gpuBytes_) {
#ifdef GW2VR_TEST_MATERIAL_TIMING
                MaterialTiming::Publication lightClock(matTiming_,MaterialTiming::Light);
#endif
                img->light=lighting_.publish(c,tex.Get());
            }
            if(img->light) {
                gpuBytes_+=size;
#ifdef GW2VR_TEST_MATERIAL_TIMING
                MaterialTiming::Publication normalClock(matTiming_,MaterialTiming::Normal);
#endif
                try {img->normals=normals_.match(c,tex.Get());} catch(...) {normals_.reset();}
            }
            else ++gpuFallbacks_;
        }
        if(atlas && !level) {
#ifdef GW2VR_TEST_MATERIAL_TIMING
            MaterialTiming::Publication atlasClock(matTiming_,MaterialTiming::Atlas);
#endif
            img->light=atlasPublisher_.publish(c,tex.Get(),DXGI_FORMAT_R32G32_FLOAT);
        }
        if(!img->light) {
            // Refraction reads a moving material field before it reads the
            // scene. Replaying just the largest mip aliases the wave into
            // bright flicker in the distance. Keep the authored chain on
            // those reads, with separate bounded transfers. Extending every
            // material chain here would starve later base-colour draws.
            bool preserve=refractive;
            bool late=preserve,colour=preserve;
#ifdef GW2VR_FRAME_AUDIT
            preserve=preserve && switches::rippleMips.on();
            late=preserve && switches::lateMips.on();
            colour=preserve && switches::colourMips.on();
#endif
            const bool room=!pressured_ && (!overlay || preserve) &&
                bytes_+immutable_.saved()+(512u*512u)<=112u*1024*1024;
            const UINT detail=room ? detailRequest : 0;
            const UINT viewEnd=room && materialTile ? end : 0;
            // Each level costs a transfer on both devices. Keep the
            // longest chains for the base material, where pixel footprint
            // changes most across a continuous surface like a hillside.
            const UINT tail=diffuse || preserve ? 5u : index==0 ? 4u : detail ? 2u : 1u;
#ifdef GW2VR_TEST_MATERIAL_TIMING
            MaterialTiming::Span blockClock(matTiming_,MaterialTiming::Block,!intervalLimit_);
#endif
            if(!intervalLimit_ && ((colour && chain && viewEnd && blocks_.stageColour(c,tex.Get(),level,*img,viewEnd)) ||
                blocks_.stage(c,tex.Get(),level,*img,detail,viewEnd,tail,late))) {
#ifdef GW2VR_TEST_MATERIAL_TIMING
                blockClock.finish();
#endif
                if(img->w!=d.Width) ++upgraded_;
                const size_t actual=img->blockBytes();
                extraBytes_+=actual-size;
                size=actual;
                p.rows=img->fourByteColour()?img->h:img->h/4;
            } else {
#ifdef GW2VR_TEST_MATERIAL_TIMING
                blockClock.finish();
#endif
                if(surface && !atlas && size+overlayBytes_>stagingLimit) return {};
#ifdef GW2VR_TEST_MATERIAL_TIMING
                MaterialTiming::Span readClock(matTiming_,MaterialTiming::Read);
#endif
                d.MipLevels=1; d.Usage=D3D11_USAGE_STAGING; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                d.BindFlags=d.MiscFlags=0;
                Ptr<ID3D11Device> dev;
                c->GetDevice(&dev);
                if(!pool_.texture(dev.Get(),d,size,p.staging)) return {};
                c->CopySubresourceRegion(p.staging.Get(),0,0,0,0,tex.Get(),level,nullptr);
            }
        }
        bytes_+=size;
        if(atlas) {atlasView_=view;atlasImage_=img;}
        else if(overlay && (!surface || !img->blocks)) overlayBytes_+=size;
        p.source=view;
        p.light=light;
        p.immutable=immutable;
        if(light) ++lightPlanes_;
        p.result=img;
        planes_.push_back(std::move(p));
        if(materialTile) tiles.emplace(view,planes_.size()-1);
        return img;
    }
public:
    MaterialCapture()=default;
#ifdef GW2VR_TEST_PIXEL_DELTA
    PixelTable pixelTable; // private to this lane, never shared with Directory
#endif
    explicit MaterialCapture(std::shared_ptr<Directory> programs):directory_(std::move(programs)) {}
    void usage(DirectoryUsage& status) const {
        std::lock_guard guard(guard_);
        status.pixel=programs_.size();
        status.bytes+=codeBytes_;
        status.aliases+=programs_.aliases();
        status.refused+=programs_.misses();
    }
    // A high-detail map can introduce over a thousand small PS variants
    // before the first camera revolution. Budget the actual code, with
    // a separate bound on retained COM references for tiny programs.
    static constexpr bool programFits(size_t entries,size_t used,size_t incoming) noexcept {
        return ProgramStorage::fits(entries,used,incoming);
    }
#ifdef GW2VR_EYE_AUDIT
#ifdef GW2VR_FRAME_AUDIT
    // Slot failures only. Count descriptors without retaining pointer
    // values, resource contents or a shader dump. One row per program,
    // slot and binding type sampled at the existing audit boundary.
    struct Loss {
        unsigned issue{},format{},width{},height{},levels{},binds{},usage{},seen{};
        uint64_t program{};
    };
    std::unordered_map<uint64_t,Loss> misses_;
    // Descriptor-only inventory. Group by binding and image, including the
    // first mip available in the SRV, without saving addresses or shader data.
    template<class Work> void auditRanges(const Work& work,UINT sequence) const {
        if(GetFileAttributesA(GW2VR_AUDIT_DIR "texture-ranges")==INVALID_FILE_ATTRIBUTES) return;
        static std::atomic<UINT> emitted{};
        if(emitted.fetch_add(1)>=36) return;
        std::unordered_map<const TransientImage*,UINT> sources;
        for(UINT i=0;i<planes_.size();++i) if(planes_[i].result) sources.emplace(planes_[i].result.get(),i);
        std::unordered_set<uint64_t> seen;
        FILE* trace=nullptr;
        if(fopen_s(&trace,GW2VR_AUDIT_DIR "texture-ranges.tsv","a") || !trace) return;
        for(const auto& w:work) {
            const auto* data=w.material.data.get();
            if(!data || !data->program) continue;
            const auto& program=*data->program;
            const UINT role=data->refractive ? 1 : data->screenInputs ? 2 : program.needsDiffuse ? 3 : 0;
            for(UINT i=0;i<16 && seen.size()<2048;++i) if(data->textures[i]) {
                const auto& img=*data->textures[i];
                auto it=sources.find(&img);
                if(it==sources.end() || !planes_[it->second].source) continue;
                const auto key=(uint64_t(program.serial)<<32)|(role<<24)|(i<<16)|it->second;
                if(!seen.insert(key).second) continue;
                D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
                const auto& v=planes_[it->second].source;
                v->GetDesc(&srv);
                if(srv.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D) continue;
                Ptr<ID3D11Resource> res;v->GetResource(&res);
                Ptr<ID3D11Texture2D> t;
                if(!res || FAILED(res.As(&t))) continue;
                D3D11_TEXTURE2D_DESC d{};t->GetDesc(&d);
                const auto& s=data->samplers[i];
                std::fprintf(trace,"%u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %.3g %.3g %.3g\n",
                    sequence,UINT(switches::rippleMips.on())+
                        4*UINT(switches::colourMips.on())+8*UINT(switches::lateMips.on()),
                    program.serial,role,data->screenInputs,i,it->second,UINT(srv.Format),d.Width,d.Height,d.MipLevels,
                    srv.Texture2D.MostDetailedMip,srv.Texture2D.MipLevels,UINT(d.Usage),d.BindFlags,d.MiscFlags,
                    img.w,img.h,img.level,img.tailCount,UINT(bool(img.blocks)),program.samplers,UINT(s.Filter),
                    s.MipLODBias,s.MinLOD,s.MaxLOD);
            }
        }
        std::fclose(trace);
    }
    void lost(const PixelProgram& p,ID3D11ShaderResourceView* v,UINT slot,bool surface,UINT issue) {
        if(intervalLimit_ || misses_.size()>=1024) return;
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        if(v) v->GetDesc(&srv);
        issue|=surface?16:0;
        issue|=p.needsDiffuse?32:0;
        const uint64_t key=(uint64_t(p.serial)<<32)|(uint64_t(srv.Format)<<16)|(issue<<8)|slot;
        auto& r=misses_[key];
        if(r.seen++) return;
        r.format=unsigned(srv.Format);r.issue=issue;
        uint64_t h=14695981039346656037ull;
        for(uint8_t ch:p.needsDiffuse?p.diffuseSource:p.code) h=(h^ch)*1099511628211ull;
        r.program=h;
        Ptr<ID3D11Resource> res;
        Ptr<ID3D11Texture2D> t;
        if(v) v->GetResource(&res);
        if(res && SUCCEEDED(res.As(&t))) {
            D3D11_TEXTURE2D_DESC d{};
            t->GetDesc(&d);
            r.width=d.Width;r.height=d.Height;r.levels=d.MipLevels;r.binds=d.BindFlags;r.usage=unsigned(d.Usage);
        }
    }
#endif
    struct SurfaceAudit {
        size_t attempted{},missing{},unsupported{},staged{},lost[16]{};
    } audit_;
    void auditBudget(FILE* out,UINT sequence) {
#ifdef GW2VR_FRAME_AUDIT
        FILE* trace=nullptr;
        if(!fopen_s(&trace,GW2VR_AUDIT_DIR "mips.tsv","a") && trace) {
            size_t sampled=0,levels=0,extra=0;
            for(const auto& p:planes_) if(p.result && p.result->blocks && p.result->tailCount) {
                ++sampled;
                levels+=p.result->tailCount;
                extra+=p.result->blockBytes()-size_t(p.result->pitch)*p.rows;
            }
            std::fprintf(trace,"%u %zu %zu %zu %zu %zu %zu\n",sequence,blocks_.count(),
                         sampled,levels,extra,blocks_.fallback(),upgraded_);
            std::fclose(trace);
        }
        if(!misses_.empty() && !fopen_s(&trace,GW2VR_AUDIT_DIR "loss.tsv","a") && trace) {
            for(const auto& item:misses_) {
                const auto& v=item.second;
                std::fprintf(trace,"%u %016llx %u %u %u %u %u %u %u %u %u\n",sequence,v.program,UINT(item.first&255),
                    v.issue,v.format,v.width,v.height,v.levels,v.binds,v.usage,v.seen);
            }
            std::fclose(trace);
        }
#endif
        size_t programs,code;
        { std::lock_guard guard(guard_);programs=programs_.size();code=codeBytes_; }
        std::fprintf(out,"%u %zu %zu %zu %zu %zu %zu %zu %zu",sequence,bytes_+immutable_.saved(),
                     overlayBytes_,blocks_.bytes(),planes_.size(),lostSlot_[0],lostSlot_[1],lostSlot_[15],tileHits_);
        std::fprintf(out," %zu %zu %zu %zu %zu %zu %zu",programs,code,missingProgram_,
                     audit_.attempted,audit_.missing,audit_.unsupported,audit_.staged);
        for(auto missed:audit_.lost) std::fprintf(out," %zu",missed);
        std::fputc('\n',out);
    }
#endif
    static UINT colorQuality(UINT quality,UINT slot,DXGI_FORMAT format) noexcept {
        if(!quality || quality>2 || slot>3) return 0;
        switch(format) {
        case DXGI_FORMAT_BC1_UNORM_SRGB: case DXGI_FORMAT_BC2_UNORM_SRGB: case DXGI_FORMAT_BC3_UNORM_SRGB:
            return quality;
        case DXGI_FORMAT_BC1_UNORM: case DXGI_FORMAT_BC2_UNORM: case DXGI_FORMAT_BC3_UNORM:
            return !slot || quality==2 ? quality : 0;
        default:return 0;
        }
    }
    struct Pending {
        std::shared_ptr<Material> data;
        UINT sceneTicket{};
        std::array<Ptr<ID3D11Buffer>,4> buffers;
        std::array<ConstantReadback::Range,4> ranges{};
    };
    void program(ID3D11PixelShader* ps,const void* bytes,SIZE_T len) {
        if(!ps || !bytes || len<32 || len>256*1024 || std::memcmp(bytes,"DXBC",4)) return;
        const auto key=PixelDirectory::key(bytes,len);
        const auto same=[&](const Entry& e){return PixelDirectory::same(e.source(),bytes,len);};
        [[maybe_unused]] unsigned serial;
        {
            std::lock_guard guard(guard_);
            serial=++registered_;
            if(programs_.reuse(ps,key,same)) return;
        }
        auto item=std::make_shared<PixelProgram>();
        bool good=describe(bytes,len,*item);
        std::lock_guard guard(guard_);
        // Creation callbacks can run on several game threads.
        if(programs_.reuse(ps,key,same)) return;
#ifdef GW2VR_EYE_AUDIT
        item->serial=serial;
#endif
        if(!good) {
            ++unsupported_;
            item->needsDiffuse=true;
            item->textures=item->samplers=1;
            item->constants=0;
        }
        if(!programFits(programs_.size(),codeBytes_,len)) {programs_.refused();return;}
        const auto* code=static_cast<const uint8_t*>(bytes);
        auto& data=good?item->code:item->diffuseSource;
        data.assign(code,code+len);
        size_t charge=len;
        Entry entry{item,{}};
        if(good && (item->screenSamples&Material::background) && SceneMark::ignore(data)) {
            entry.original.assign(code,code+len);
            charge+=len;++unmarked_;
        }
        std::shared_ptr<PixelProgram> surface;
        if(!good) {
            auto exact=std::make_shared<PixelProgram>();
            uint8_t why=Budget;
            if(describe(bytes,len,*exact,true,&why) && exact->cubes) {
                why=exact->screenSamples&Material::softDepth ? SceneDepth : Accepted;
                exact->code.assign(code,code+len);
                if((exact->screenSamples&Material::background) && SceneMark::ignore(exact->code))++unmarked_;
                charge+=len;
#ifdef GW2VR_EYE_AUDIT
                exact->serial=item->serial;
#endif
                surface=std::move(exact);
            }
            item->refusal=why;
        }
        if(!programFits(programs_.size(),codeBytes_,charge)) {programs_.refused();return;}
        entry.surface=std::move(surface);
        programs_.add(ps,key,std::move(entry));codeBytes_+=charge;
        if(!good) ++diffusePrograms_;
    }
    // A mark on the ground looks up the scene depth under its own pixel.
    enum class DepthUse {Ready, NoProgram, NoDepth};
    DepthUse readsSceneDepth(ID3D11DeviceContext* c,UINT w,UINT h) {
        Ptr<ID3D11PixelShader> ps;
        c->PSGetShader(&ps,nullptr,nullptr);
        {
            std::lock_guard guard(guard_);
            const auto it=programs_.find(ps.Get());
            if(!it) return DepthUse::NoProgram;
            const auto samples=it->program->screenSamples |
                (it->surface?it->surface->screenSamples:0u);
            if(!(samples&Material::softDepth)) return DepthUse::NoProgram;
        }
        Ptr<ID3D11ShaderResourceView> v;
        c->PSGetShaderResources(12,1,&v);
        if(!v) return DepthUse::NoDepth;
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};v->GetDesc(&srv);
        Ptr<ID3D11Resource> res;v->GetResource(&res);
        Ptr<ID3D11Texture2D> tex;
        if(srv.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || srv.Format!=DXGI_FORMAT_R32_FLOAT ||
           !res || FAILED(res.As(&tex))) return DepthUse::NoDepth;
        D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);
        return (d.BindFlags&D3D11_BIND_RENDER_TARGET) && d.Width==w && d.Height==h ?
            DepthUse::Ready : DepthUse::NoDepth;
    }
    // Translucent materials require the actual alpha computation. Never
    // substitute a diffuse approximation, depth texture or screen-space map.
    bool overlayProgram(ID3D11PixelShader* ps) {
        std::lock_guard guard(guard_);
        const auto it=programs_.find(ps);
        if(!it) return false;
        const auto& p=*it->program;
        return !p.needsDiffuse && p.textures && !(p.textures&~255u) && p.samplers;
    }
#ifdef GW2VR_EYE_AUDIT
    lab::EyeInputs inputAudit_;
    std::unordered_set<unsigned> inspected_;
    void inspectBindings(ID3D11DeviceContext* c,const PixelProgram& p,const PixelProgram* exact) {
        if(exact && (exact->textures&(1u<<10)) && exact->cubes && (exact->screenSamples&Material::softDepth))
            inputAudit_.request(c);
        if(!inspected_.insert(p.serial).second || inspected_.size()>250) return;
        FILE* f=nullptr;
        if(fopen_s(&f,GW2VR_AUDIT_DIR "bindings.tsv","a") || !f) return;
        std::fprintf(f,"shader %u %u %u %u %u %llu\n",p.serial,exact?exact->textures:0,exact?exact->cubes:0,
            exact?exact->screenSamples:0,exact?exact->samplers:0,GetTickCount64());
        for(unsigned i=0;i<16;++i) {
            if(exact && !(exact->textures&(1u<<i))) continue;
            Ptr<ID3D11ShaderResourceView> v;
            c->PSGetShaderResources(i,1,&v);
            if(!v) continue;
            D3D11_SHADER_RESOURCE_VIEW_DESC srv{};v->GetDesc(&srv);
            Ptr<ID3D11Resource> res;v->GetResource(&res);
            Ptr<ID3D11Texture2D> tex;
            if(!res || FAILED(res.As(&tex))) continue;
            D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);
            std::fprintf(f,"source %u %u %u %u %u %u %u %u %u %u %u %u %u\n",p.serial,i,UINT(srv.ViewDimension),UINT(srv.Format),
                d.Width,d.Height,d.MipLevels,d.ArraySize,UINT(d.Format),UINT(d.Usage),d.BindFlags,d.MiscFlags,d.SampleDesc.Count);
        }
        std::fclose(f);
    }
#endif
    // Refraction may be a depth-writing pass, before the late transparent
    // list. Recognise it by its actual colour/depth dependencies. Regular
    // opaque lighting also uses t14. A texture in t12 is often a small mask.
    static bool sceneReader(ID3D11DeviceContext* c,const PixelProgram& program) {
        SingleInputs inputs{c};
        return sceneReader(c,program,inputs);
    }
    template<class Inputs>
    static bool sceneReader(ID3D11DeviceContext* c,const PixelProgram& program,Inputs& inputs) {
        constexpr unsigned scene=Material::softDepth|Material::background;
        if((program.screenSamples&scene)!=scene || (program.cubes&scene)) return false;
        D3D11_VIEWPORT vp{};
        UINT count=1;
        c->RSGetViewports(&count,&vp);
        if(count!=1 || vp.TopLeftX || vp.TopLeftY || vp.Width<1 || vp.Height<1 ||
           vp.Width>4096 || vp.Height>4096) return false;
        for(UINT i:{12u,14u}) {
            const auto& v=inputs.view(i,scene);
            if(!v) return false;
            D3D11_SHADER_RESOURCE_VIEW_DESC srv{};v->GetDesc(&srv);
            Ptr<ID3D11Resource> res;v->GetResource(&res);
            Ptr<ID3D11Texture2D> tex;
            if(srv.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || !res || FAILED(res.As(&tex))) return false;
            D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);
            if(!(d.BindFlags&D3D11_BIND_RENDER_TARGET) || d.Width!=vp.Width || d.Height!=vp.Height ||
               d.SampleDesc.Count!=1 || d.ArraySize!=1 || d.MipLevels!=1 || srv.Texture2D.MostDetailedMip ||
               (i==12 ? srv.Format!=DXGI_FORMAT_R32_FLOAT || d.Format!=srv.Format :
                        !LightPublisher::eligible(i,srv.Format,d))) return false;
        }
        return true;
    }
    // A displacement field can be authored by a previous GPU pass.
    // Preserve the actual vertex-stage binding at the draw. No pixel
    // shader slot, desktop color or depth fallback may supply its data.
    std::shared_ptr<const VertexSample> vertex(ID3D11DeviceContext* c,VertexRead slots,bool forEyes=false) {
        if(!c || !slots.valid() || intervalLimit_) return {};
        Ptr<ID3D11ShaderResourceView> view;
        c->VSGetShaderResources(slots.resource-1,1,&view);
        if(!view) {++position_.missing;return {};}
        auto out=std::make_shared<VertexSample>();
        if(slots.sampler) {
            Ptr<ID3D11SamplerState> sampler;
            c->VSGetSamplers(slots.sampler-1,1,&sampler);
            if(!sampler) {++position_.sampler;return {};}
            sampler->GetDesc(&out->sampler);
            if(D3D11_DECODE_IS_COMPARISON_FILTER(out->sampler.Filter)) {++position_.sampler;return {};}
        }
        auto found=positionTiles_.find(view.Get());
        if(found!=positionTiles_.end()) {
            out->map=found->second.map;
            ++position_.accepted;
            return out;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        view->GetDesc(&srv);
        if(srv.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D) {++position_.view;return {};}
        Ptr<ID3D11Resource> resource;
        Ptr<ID3D11Texture2D> tex;
        view->GetResource(&resource);
        if(!resource || FAILED(resource.As(&tex))) {++position_.view;return {};}
        D3D11_TEXTURE2D_DESC desc{};
        tex->GetDesc(&desc);
        const UINT first=srv.Texture2D.MostDetailedMip;
        constexpr UINT outputs=D3D11_BIND_RENDER_TARGET|D3D11_BIND_UNORDERED_ACCESS;
        // Reproduce render-generated fields only from typed, single-level
        // SRVs. Neither camera calibration nor a later eye can safely
        // substitute a different view, an arbitrary UAV or an MSAA input.
        const bool generated=(desc.BindFlags&outputs)!=0;
        out->generated=generated;
        if(generated && (desc.BindFlags!=(D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE) ||
            desc.MipLevels!=1 || desc.Format!=srv.Format || !BlockTicket::transferable(srv.Format) ||
            desc.SampleDesc.Quality || desc.MiscFlags || desc.CPUAccessFlags || desc.Usage!=D3D11_USAGE_DEFAULT)) {
            ++position_.resource;
            return {};
        }
        if(desc.ArraySize!=1 || desc.SampleDesc.Count!=1 || first>=desc.MipLevels || first>=15 ||
           !(desc.BindFlags&D3D11_BIND_SHADER_RESOURCE) ||
           (desc.BindFlags&~(D3D11_BIND_SHADER_RESOURCE|outputs)) ||
           (desc.MiscFlags&~UINT(D3D11_RESOURCE_MISC_GENERATE_MIPS))) {
            ++position_.resource;
            return {};
        }
        const UINT count=std::min(srv.Texture2D.MipLevels,desc.MipLevels-first);
        if(!count || count>VertexMap::levels) {++position_.view;return {};}
        if(positionPlanes_+blocks_.fieldCount()+count>BlockTicket::maxFields) {++positionLimit_;return {};}
        if(generated && forEyes) {
            auto field=std::make_shared<TransientImage>();
            field->w=desc.Width;field->h=desc.Height;field->pitch=desc.Width*4;field->format=srv.Format;
            if(blocks_.stageField(c,tex.Get(),*field)) {
                // A separate fixed GPU allowance. Do not subtract it from
                // the room reserved for authored textures and transparency.
                out->field=std::move(field);
                ++position_.accepted;++position_.generated;
                return out;
            }
            // Once a field page has been used, avoid a burst of readbacks
            // when the pages fill. Unsupported devices start on CPU.
            if(blocks_.fieldCount()) {++positionLimit_;return {};}
        }
        if(planes_.size()+count>2048) {++positionLimit_;return {};}
        auto map=std::make_shared<VertexMap>();
        map->count=count;
        Plane levels[VertexMap::levels]{};
        size_t bytes=0;
        for(UINT i=0;i<count;++i) {
            auto& level=levels[i];
            auto image=std::make_shared<TransientImage>();
            image->w=std::max(1u,desc.Width>>(first+i));
            image->h=std::max(1u,desc.Height>>(first+i));
            image->format=srv.Format;
            if(!VertexMap::shape(image->format,image->w,image->h,image->pitch,level.rows)) {
                ++position_.format;
                return {};
            }
            bytes+=size_t(image->pitch)*level.rows;
            map->mips[i]=level.result=std::move(image);
        }
        if(bytes+positionBytes_>VertexMap::budget || !fits(bytes,false,false)) {++positionLimit_;return {};}
        Ptr<ID3D11Device> device;
        c->GetDevice(&device);
        auto staging=desc;
        staging.MipLevels=1;staging.Usage=D3D11_USAGE_STAGING;
        staging.BindFlags=staging.MiscFlags=0;staging.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        for(UINT i=0;i<count;++i) {
            const auto& image=*map->mips[i];
            staging.Width=image.w;staging.Height=image.h;
            if(!pool_.texture(device.Get(),staging,size_t(image.pitch)*levels[i].rows,levels[i].staging)) {
                ++position_.allocation;
                return {};
            }
        }
        for(UINT i=0;i<count;++i) {
            c->CopySubresourceRegion(levels[i].staging.Get(),0,0,0,0,tex.Get(),first+i,nullptr);
            planes_.push_back(std::move(levels[i]));
        }
        bytes_+=bytes;positionBytes_+=bytes;positionPlanes_+=count;
        // UpdateSubresource can replace any DEFAULT mip between draws,
        // even with no CPU access flag. Only IMMUTABLE permits aliasing.
        if(desc.Usage==D3D11_USAGE_IMMUTABLE)
            positionTiles_.emplace(view.Get(),PositionTile{view,map});
        out->map=std::move(map);
        ++position_.accepted;
        position_.generated+=bool(desc.BindFlags&outputs);
        return out;
    }
    void limitInterval(size_t bytes) noexcept {intervalLimit_=bytes;}
    // Polished armour and many mounts mix an environment cube into their
    // solid pass. Prefer the original program. The simplified material
    // shows the first texture as it is stored, and on dyed parts that is a
    // channel mask (mostly red). Use it only if an input can't be copied.
    void sample(ID3D11DeviceContext* c,Pending& pending,bool overlay=false,bool surface=false,
                MaterialCapture* programsFrom=nullptr,ConstantReadback* pages=nullptr
#ifdef GW2VR_TEST_DRAW_BINDINGS
                ,const Ptr<ID3D11PixelShader>* checked=nullptr
#endif
                ) {
#ifdef GW2VR_TEST_MATERIAL_TIMING
        MaterialTiming::Draw timing(matTiming_,!overlay && !surface && !programsFrom && !intervalLimit_,
                                    pending.data,ordinaryTiming);
#endif
#ifdef GW2VR_TEST_MAT_CACHE
        MatRun trial(matRun_,!overlay && !surface && !programsFrom && !intervalLimit_,pending.data);
#endif
        auto capture=[&](auto& inputs) {
#ifdef GW2VR_TEST_DRAW_BINDINGS
            if(checked && *checked && !surface && !overlay && !programsFrom) {
                DrawBindings::PixelInputs<std::remove_reference_t<decltype(inputs)>> borrowed{inputs,*checked};
                return sampleMaterial(c,pending,overlay,surface,programsFrom,pages,borrowed);
            }
#endif
            return sampleMaterial(c,pending,overlay,surface,programsFrom,pages,inputs);
        };
#ifdef GW2VR_TEST_BOUND_RUNS
        if(boundRuns.split.load(std::memory_order_relaxed)) {
            const bool grouped=BoundRuns::choose();
            boundRuns.sample(grouped,surface,[&] {
                if(grouped) {
                    BoundInputs inputs(c);
                    capture(inputs);
                } else {
                    SingleInputs inputs{c};
                    capture(inputs);
                }
                return bool(pending.data);
            });
            return;
        }
        if(boundRuns.enabled.load(std::memory_order_relaxed)) {
            BoundInputs inputs(c);
            return capture(inputs);
        }
#endif
        SingleInputs inputs{c};
        capture(inputs);
    }
    template<class Inputs>
    void sampleMaterial(ID3D11DeviceContext* c,Pending& pending,bool overlay,bool surface,
                        MaterialCapture* programsFrom,ConstantReadback* pages,Inputs& inputs) {
        if(!overlay && !surface && tryPolished(inputs)) {
            lastLost_=-1;
            sampleOnce(c,pending,overlay,surface,programsFrom,pages,true,inputs);
            recordPolished(inputs,bool(pending.data));
            if(pending.data) {++polishedDraws_;return;}
            pending={};
            ++polishedMisses_;
            ++ownLost_[lastLost_<0 ? 16 : lastLost_];
        }
        sampleOnce(c,pending,overlay,surface,programsFrom,pages,false,inputs);
    }
    bool polished(ID3D11DeviceContext* c) {
        SingleInputs inputs{c};
        return tryPolished(inputs);
    }
    template<class Inputs> bool tryPolished(Inputs& inputs) {
        if(!own_) return false;
#ifdef GW2VR_TEST_MATERIAL_TIMING
        MaterialTiming::Span directoryClock(matTiming_,MaterialTiming::Program);
#endif
        const auto& ps=inputs.shader();
        std::lock_guard guard(guard_);
        const auto it=programs_.find(ps.Get());
        // Nearly every solid material of the game reads the light of its view
        // at t14 by the pixel's place, a polished one too. That input is
        // frozen like for any other solid draw. Only the scene's depth is not.
        if(!it || !it->program->needsDiffuse || !it->surface ||
           (it->surface->screenSamples&Material::softDepth)) return false;
        // A try that fails costs the game's thread every copy made up to the
        // missing input. After three in a row one draw per capture tries
        // again, so the part has its own look back in the capture after its
        // inputs are.
        auto& e=directory_->trial(ps.Get());
        if(e.missed<3) return true;
        if(e.tried==capture_) return false;
        e.tried=capture_;
        return true;
    }
    void polished(ID3D11DeviceContext* c,bool kept) {
        SingleInputs inputs{c};
        recordPolished(inputs,kept);
    }
    template<class Inputs> void recordPolished(Inputs& inputs,bool kept) {
#ifdef GW2VR_TEST_MATERIAL_TIMING
        MaterialTiming::Span directoryClock(matTiming_,MaterialTiming::Program);
#endif
        const auto& ps=inputs.shader();
        std::lock_guard guard(guard_);
        if(programs_.find(ps.Get())) {
            auto& e=directory_->trial(ps.Get());
            e.missed=kept ? 0 : uint8_t(std::min(3,e.missed+1));
            if(e.missed==3) e.tried=capture_;
        }
    }
    struct Substitutes {
        unsigned polished{},missed{},simple{};
        std::array<unsigned,refusals> why{};
        std::array<unsigned,17> lost{}; // missed, by the texture slot that could not be copied
        void add(const Substitutes& more) noexcept {
            polished+=more.polished;missed+=more.missed;simple+=more.simple;
            for(unsigned i=0;i<refusals;++i) why[i]+=more.why[i];
            for(unsigned i=0;i<lost.size();++i) lost[i]+=more.lost[i];
        }
        // "t5 12, another input 1", the most frequent first.
        void losses(char* out,size_t bytes) const noexcept {
            if(bytes) *out=0;
            auto left=lost;
            for(int n=0;;) {
                unsigned top=0;
                for(unsigned i=1;i<left.size();++i) if(left[i]>left[top]) top=i;
                if(!left[top] || n<0 || size_t(n)+32>bytes) return;
                if(top<16) n+=std::snprintf(out+n,bytes-n,"%st%u %u",n?", ":"",top,left[top]);
                else n+=std::snprintf(out+n,bytes-n,"%sanother input %u",n?", ":"",left[top]);
                left[top]=0;
            }
        }
        // "loop 2100, cube 40", the most frequent first.
        void causes(char* out,size_t bytes) const noexcept {
            if(bytes) *out=0;
            auto left=why;
            for(int n=0;;) {
                unsigned top=0;
                for(unsigned i=1;i<refusals;++i) if(left[i]>left[top]) top=i;
                if(!left[top] || n<0 || size_t(n)+40>bytes) return;
                n+=std::snprintf(out+n,bytes-n,"%s%s %u",n?", ":"",refusalNames[top],left[top]);
                left[top]=0;
            }
        }
    };
    Substitutes takeSubstitutes() noexcept {
        Substitutes s{polishedDraws_.exchange(0),polishedMisses_.exchange(0),simpleDraws_.exchange(0)};
        for(unsigned i=0;i<refusals;++i) s.why[i]=simpleWhy_[i].exchange(0);
        for(unsigned i=0;i<s.lost.size();++i) s.lost[i]=ownLost_[i].exchange(0);
        return s;
    }
    void sample(ID3D11DeviceContext* c,Pending& pending,bool overlay,bool surface,
                MaterialCapture* programsFrom,ConstantReadback* pages,bool exact) {
        SingleInputs inputs{c};
        sampleOnce(c,pending,overlay,surface,programsFrom,pages,exact,inputs);
    }
    template<class Inputs>
    void sampleOnce(ID3D11DeviceContext* c,Pending& pending,bool overlay,bool surface,
                    MaterialCapture* programsFrom,ConstantReadback* pages,bool exact,Inputs& inputs) {
#ifdef GW2VR_EYE_AUDIT
        if(surface) ++audit_.attempted;
#endif
        if(!visited_) quality_=textureQuality.load(std::memory_order_relaxed);
        ++visited_;
#ifdef GW2VR_TEST_MATERIAL_TIMING
        MaterialTiming::Span directoryClock(matTiming_,MaterialTiming::Program);
#endif
        const auto& ps=inputs.shader();
        std::shared_ptr<PixelProgram> program,opaque;
        {
            auto& owner=programsFrom?*programsFrom:*this;
            std::lock_guard guard(owner.guard_);
            auto it=owner.programs_.find(ps.Get());
#ifdef GW2VR_EYE_AUDIT
            if(surface && !it) ++audit_.missing;
#endif
            if(!it) {++missingProgram_;return;}
            program=(surface || exact) && it->surface ? it->surface : it->program;
            if(!overlay && !surface) opaque=it->surface ? it->surface : program;
#ifdef GW2VR_EYE_AUDIT
            if(!overlay && program->needsDiffuse) inspectBindings(c,*program,it->surface.get());
#endif
        }
#ifdef GW2VR_EYE_AUDIT
        if(surface && program->needsDiffuse) ++audit_.unsupported;
#endif
        if(surface && program->needsDiffuse) {
#ifdef GW2VR_FRAME_AUDIT
            lost(*program,nullptr,255,surface,1);
#endif
            return;
        }
        if(intervalLimit_ && (!surface || !overlay || program->cubes)) return;
        if(!surface && program->colorOnly) return;
        const bool refractive=opaque && !opaque->needsDiffuse && sceneReader(c,*opaque,inputs);
#ifdef GW2VR_TEST_MATERIAL_TIMING
        if(refractive)matTiming_.refractive=true;
        directoryClock.finish();
#endif
        if(refractive) program=std::move(opaque);
        ++matched_;
        if(program->needsDiffuse) {
            ++diffuseDraws_;++simpleDraws_;
            // A blended draw never takes its own program on this way.
            const unsigned why=program->refusal<refusals?program->refusal:0;
            ++simpleWhy_[overlay && (why==Accepted || why==SceneDepth) ? Blended : why];
        }
#ifdef GW2VR_TEST_MATERIAL_TIMING
        MaterialTiming::Span allocationClock(matTiming_,MaterialTiming::Alloc);
#endif
        auto data=std::make_shared<Material>();
        data->program=program;
        data->refractive=refractive;
#ifdef GW2VR_TEST_MATERIAL_TIMING
        allocationClock.finish();
#endif
        auto captureConstants=[&](auto& bindings) {
#ifdef GW2VR_TEST_MATERIAL_TIMING
            MaterialTiming::Span constantsClock(matTiming_,MaterialTiming::Constants,program->constants!=0);
#endif
            const auto& newer=bindings.context(program->constants);
            for(UINT i=0;i<4;++i) if(program->constants&(1u<<i)) {
                UINT first{},count{};
                const auto& cb=bindings.buffer(newer.Get(),i,program->constants,first,count);
                if(!cb || first) return false;
                D3D11_BUFFER_DESC d{};
#ifdef GW2VR_TEST_CB_FACTS
                ConstantFacts::describe(bindings,cb.Get(),i,first,count,d);
#else
                cb->GetDesc(&d);
#endif
                if(!d.ByteWidth || d.ByteWidth>65536 || d.MiscFlags || (count && count*16<d.ByteWidth)) return false;
                const auto& dev=bindings.device();
                if(intervalLimit_) {
                    if(bytes_+intervalConstants_+d.ByteWidth>intervalLimit_) return false;
                    intervalConstants_+=d.ByteWidth;
                }
                if(!pages || !pages->copy(dev.Get(),c,cb.Get(),d.ByteWidth,pending.ranges[i])) {
                    if(!pool_.buffer(dev.Get(),d.ByteWidth,pending.buffers[i])) return false;
                    c->CopyResource(pending.buffers[i].Get(),cb.Get());
#ifdef GW2VR_TEST_COPY_TIME
                    ++audit::copyFrame.fallback;
#endif
                }
#ifdef GW2VR_TEST_COPY_TIME
                else audit::copyBindings.note(cb.Get(),d.ByteWidth,d.Usage==D3D11_USAGE_IMMUTABLE);
#endif
            }
            return true;
        };
#ifdef GW2VR_TEST_CB_FACTS
        if(pages && program->constants && !programsFrom && !intervalLimit_) {
            if(!pages->facts.run(c,inputs,captureConstants))return;
        } else
#endif
        if(!captureConstants(inputs))return;
        for(UINT slotIndex=0;slotIndex<16;++slotIndex) {
            // If t13 aliases t14, freeze the light under its primary slot.
            const UINT i=slotIndex==13 ? 14 : slotIndex==14 ? 13 : slotIndex;
            if(program->samplers&(1u<<i)) {
#ifdef GW2VR_TEST_MATERIAL_TIMING
                MaterialTiming::Span samplerClock(matTiming_,MaterialTiming::Sampler);
#endif
                const auto& sampler=inputs.sampler(i,program->samplers);
                if(!sampler) return;
#ifdef GW2VR_TEST_MATERIAL_TIMING
                samplerClock.next(MaterialTiming::Desc);
#endif
                sampler->GetDesc(&data->samplers[i]);
#ifdef GW2VR_TEST_MATERIAL_TIMING
                samplerClock.finish();
#endif
                if(program->needsDiffuse && D3D11_DECODE_IS_COMPARISON_FILTER(data->samplers[i].Filter)) return;
            }
            if(program->textures&(1u<<i)) {
#ifdef GW2VR_TEST_MATERIAL_TIMING
                // Declared before v so the last interval includes its Release.
                MaterialTiming::Span viewClock(matTiming_,MaterialTiming::View);
#endif
                const auto& v=inputs.view(i,program->textures);
#ifdef GW2VR_TEST_MATERIAL_TIMING
                viewClock.next(MaterialTiming::Stage);
#endif
                if(refractive && i==10 && v && !(program->cubes&Material::reflection)) {
                    Ptr<ID3D11Resource> res;
                    v->GetResource(&res);
                    Ptr<ID3D11Texture2D> src;
                    if(!res || FAILED(res.As(&src))) return;
                    D3D11_TEXTURE2D_DESC d{};src->GetDesc(&d);
                    if(d.BindFlags&D3D11_BIND_RENDER_TARGET) {
                        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};v->GetDesc(&srv);
                        D3D11_VIEWPORT vp{};UINT count=1;c->RSGetViewports(&count,&vp);
                        if(count!=1 || vp.Width!=d.Width || vp.Height!=d.Height ||
                           srv.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D ||
                           !LightPublisher::viewImage(srv.Format,d)) return;
                        if(!mirrorInput_) {
                            mirrorInput_=v;
                            mirrorCopy_=reflections_.publish(c,src.Get());
                        }
                        if(mirrorInput_.Get()!=v.Get()) return;
                        data->mirror=mirrorCopy_;
                        data->screenInputs|=Material::reflection;
                        continue;
                    }
                }
                if((surface || refractive) && (i==12 || i==14) && v && !(program->cubes&(1u<<i))) {
                    D3D11_SHADER_RESOURCE_VIEW_DESC srv{};v->GetDesc(&srv);
                    Ptr<ID3D11Resource> res;v->GetResource(&res);
                    Ptr<ID3D11Texture2D> tex;
                    if(srv.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D && res && SUCCEEDED(res.As(&tex))) {
                        D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);
                        if(d.BindFlags&D3D11_BIND_RENDER_TARGET) {
                            // Verify the viewport and view type as well as the binding.
                            // An opaque lighting input may occupy the same slot earlier.
                            D3D11_VIEWPORT vp{};
                            UINT count=1;
                            c->RSGetViewports(&count,&vp);
                            if(!(program->screenSamples&(1u<<i)) || count!=1 || vp.TopLeftX || vp.TopLeftY ||
                               vp.Width!=d.Width || vp.Height!=d.Height || d.SampleDesc.Count!=1 || d.ArraySize!=1 ||
                               d.MipLevels!=1 || srv.Texture2D.MostDetailedMip || d.Width>4096 || d.Height>4096 ||
                               (i==14 && !LightPublisher::eligible(i,srv.Format,d)) ||
                               (i==12 && (srv.Format!=DXGI_FORMAT_R32_FLOAT || d.Format!=srv.Format))) return;
                            data->sourceW=d.Width;data->sourceH=d.Height;
                            data->screenInputs|=1u<<i;
                            if(i==14 && surface && !programsFrom)
                                pending.sceneTicket=versions_.sample(c,tex.Get(),d);
                            continue;
                        }
                    }
                }
#ifdef GW2VR_TEST_MAT_CACHE
                if(matRun_ && v && i>=13 && !overlay && !surface && !refractive && !program->needsDiffuse &&
                   !(program->cubes&(1u<<i)))
                    data->textures[i]=repeatedRole(c,v.Get(),i,data->viewLight14,data->viewLight13);
                else
#endif
                data->textures[i]=(program->cubes&(1u<<i)) ? cube(c,v.Get()) :
                    stage(c,v.Get(),i,program->needsDiffuse,overlay,data->viewLight14,data->viewLight13,surface,refractive);
#ifdef GW2VR_TEST_MATERIAL_TIMING
                viewClock.next(MaterialTiming::ViewTail);
#endif
                if(!data->textures[i]) {
#ifdef GW2VR_EYE_AUDIT
                    if(surface) ++audit_.lost[i];
#ifdef GW2VR_FRAME_AUDIT
                    lost(*program,v.Get(),i,surface,!v?2:overlayBytes_>=(15u<<20)?3:4);
#endif
#endif
                    ++lostSlot_[i];lastLost_=int(i);return;
                }
            }
        }
        ++sampled_;
#ifdef GW2VR_EYE_AUDIT
        if(surface) ++audit_.staged;
#endif
        if(program->needsDiffuse) ++diffuseStaged_;
        pending.data=std::move(data);
    }
    std::shared_ptr<PixelProgram> normalProgram(ID3D11PixelShader* ps) {
        if(!ps) return {};
        std::lock_guard guard(guard_);
        auto item=programs_.find(ps);
        return item?item->program:nullptr;
    }
    ID3D11Texture2D* normalInput() const noexcept {return normals_.input();}
    void observeLight(ID3D11DeviceContext* c,UINT w,UINT h) {normals_.observe(c,w,h);}
    void observeLamp(ID3D11DeviceContext* c) {normals_.lamp(c);}
    void shareComparison(bool enable) noexcept { shareComparison_=enable; }
    // Only lives across the end of one capture. NormalMatch still owns the
    // game views used as keys. An absent result is cached as well.
    struct NormalTiles {
        std::unordered_map<ID3D11ShaderResourceView*,std::shared_ptr<TransientImage>> seen;
        static constexpr size_t capacity=8u<<20;
        size_t remaining=capacity;
#if defined(GW2VR_FRAME_AUDIT) && defined(GW2VR_LAB)
        unsigned budgetMisses{},pageMisses{};
#endif
    };
#if defined(GW2VR_FRAME_AUDIT) && defined(GW2VR_LAB)
    void auditNormals(const NormalTiles& tiles,UINT sequence) const {
        size_t ready=0;
        for(const auto& pair:tiles.seen) if(pair.second) ++ready;
        FILE* fp=nullptr;
        if(!fopen_s(&fp,GW2VR_AUDIT_DIR "direction-maps.tsv","a") && fp) {
            std::fprintf(fp,"%u %zu %zu %zu %u %u %zu\n",sequence,tiles.seen.size(),ready,
                tiles.capacity-tiles.remaining,tiles.budgetMisses,tiles.pageMisses,blocks_.fallback());
            std::fclose(fp);
        }
    }
#endif
    std::shared_ptr<TransientImage> normalTile(ID3D11DeviceContext* c,ID3D11ShaderResourceView* view,
                                               NormalTiles& cache) {
        if(!view || !c || intervalLimit_) return {};
        auto [it,fresh]=cache.seen.try_emplace(view);
        if(!fresh) return it->second;
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        view->GetDesc(&srv);
        if(srv.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D) return {};
        Ptr<ID3D11Resource> resource;view->GetResource(&resource);
        Ptr<ID3D11Texture2D> tex;
        if(!resource || FAILED(resource.As(&tex))) return {};
        D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);
        // This late copy is only for authored, compressed material maps.
        // Never transport a render target, a dynamic image or a screen pass.
        const auto stride=blockSize(srv.Format,d.Format);
        if(!stride || (d.Usage!=D3D11_USAGE_DEFAULT && d.Usage!=D3D11_USAGE_IMMUTABLE) ||
           d.BindFlags!=D3D11_BIND_SHADER_RESOURCE || d.CPUAccessFlags || d.MiscFlags ||
           d.ArraySize!=1 || d.SampleDesc.Count!=1 || !srv.Texture2D.MipLevels) return {};
        const auto first=srv.Texture2D.MostDetailedMip;
        if(first>=d.MipLevels) return {};
        const UINT end=first+std::min(srv.Texture2D.MipLevels,d.MipLevels-first);
        UINT level=first;
        while(level+1<end && ((d.Width>>level)>256 || (d.Height>>level)>256)) ++level;
        const UINT w=d.Width>>level,h=d.Height>>level;
        if(!w || !h || w>256 || h>256 || ((w|h)&3)) return {};
        // Reuse a map that was already copied for a colour draw.
        for(const auto& group:primaryTiles_) {
            const auto where=group.find(view);
            if(where!=group.end()) return it->second=planes_.at(where->second).result;
        }
        const size_t base=size_t(w/4)*(h/4)*stride;
        const size_t maximum=base+base/4;
        if(maximum>cache.remaining || !fits(maximum,false,false)) {
#if defined(GW2VR_FRAME_AUDIT) && defined(GW2VR_LAB)
            ++cache.budgetMisses;
#endif
            return {};
        }
        auto tile=std::make_shared<TransientImage>();
        tile->format=srv.Format;tile->level=level-first;
        tile->w=w;tile->h=h;tile->pitch=w/4*stride;
        // Normal detail has its own bounded area in the shared page. No
        // CPU readback, extra keyed handoff or competition with colour.
        if(!blocks_.stageNormal(c,tex.Get(),level,*tile,end)) {
#if defined(GW2VR_FRAME_AUDIT) && defined(GW2VR_LAB)
            ++cache.pageMisses;
#endif
            return {};
        }
        cache.remaining-=tile->blockBytes();
        bytes_+=tile->blockBytes();
        return it->second=std::move(tile);
    }
    // Called at the world boundary, before issuing the scene event.
    // Do not run compute on a partially captured or cancelled frame.
    void finishComparison(ID3D11DeviceContext* c,bool complete) noexcept {
        normals_.finish(c,complete);
        if(!comparisonFallback_ || !comparisonImage_)return;
        auto fallback=std::move(comparisonFallback_);
        auto& image=*comparisonImage_;
        if(complete && !comparisonUnavailable_) {
            try {
                auto* scalar=comparisonDepth_.convert(c);
                if(scalar)image.light=comparisonPublisher_.publish(c,scalar,DXGI_FORMAT_R32_FLOAT);
                else comparisonUnavailable_=true;
            } catch(...) {} // An allocation failure can still use the private R24 copy.
            // A busy keyed mutex only falls back for this capture. The
            // publisher remembers incompatible devices and failed imports.
        }
        if(!image.light)c->CopyResource(fallback.Get(),comparisonDepth_.original());
    }
    void sealGpu(ID3D11DeviceContext* ctx=nullptr) { blocks_.seal(ctx); }
    void cancelGpu() noexcept { comparisonFallback_.Reset();blocks_.cancel();normals_.reset(); }
    // A map's unavailable inputs say nothing about the next camera.
    // Call only after both lanes and the XR reader have retired.
    void resetTrials() {
        std::lock_guard guard(guard_);
        directory_->trials={};
    }
    void detailEvidence(scenery::Evidence& e) const noexcept {
        e.inputs.kiB=unsigned((positionBytes_+blocks_.fieldBytes()+1023)/1024);
        e.inputs.position.shared=unsigned(blocks_.fieldCount());
        e.inputs.position.sharedKiB=unsigned((blocks_.fieldBytes()+1023)/1024);
        e.inputs.positionBudget=positionLimit_;
        e.inputs.position.add(position_);
        e.blockViews=unsigned(blocks_.count());
        e.sharper=unsigned(upgraded_);
        e.fallback=unsigned(blocks_.fallback());
        e.pressured=pressured_;
    }
    void clearGpu() {
#ifdef GW2VR_TEST_PIXEL_DELTA
        pixelTable.clear();
#endif
        versions_.clear();
        clearTiles();
        atlasImage_.reset();atlasView_.Reset();
        comparisonView_.Reset();comparisonImage_.reset();
        comparisonFallback_.Reset();comparisonPublisher_={};comparisonDepth_={};
        comparisonUnavailable_=shareComparison_=false;
        lighting_={};atlasPublisher_={};normals_={};
        mirrorInput_.Reset();mirrorCopy_.reset();reflections_={};
        blocks_.clear();
    }
    // The producer owns the context and every COM reference in planes_.
    // A mapped staging resource remains untouched until the copy job ends.
    // The copy worker reads only addresses and ordinary host-side data.
    void mapReadback(ID3D11DeviceContext* c) {mapReadback(c,c);}
    template<class Context> void mapReadback(ID3D11DeviceContext* c,Context* reader) {
        finishComparison(c,false);
        sealGpu(); // Also supports stand-alone callers without DrawBatch.
        versions_.resolve(c);
        normals_.resolve(c);
#ifdef GW2VR_EYE_AUDIT
        inputAudit_.poll(c);
#endif
        for(auto& p:planes_) {
            const auto& image=*p.result;
            if(!image.light && !image.blocks && !p.mapped.pData && !p.busy) tryMap(reader,p);
        }
        // Give the asynchronous comparison the other staging reads'
        // duration to finish. Never wait solely for an optional delta.
        blocks_.resolveDeltas(c);
    }
#ifdef GW2VR_TEST_INPUT_BATCH
    bool readbackReady() const noexcept {return !busy_;}
#endif
    // An event can finish slightly before a staging texture is mappable.
    // The primary scene can continue at a subsequent host callback.
    // Never touch a successful map, failed resource or keyed view.
    template<class Context> bool retryBusy(Context* c) noexcept {
        if(!busy_) return true;
        busy_=0;
        for(auto& p:planes_) if(p.busy) {
            tryMap(c,p);
            if(p.mapped.pData) ++recovered_;
        }
        return !busy_;
    }
    void copyReadback() {
        for(auto& p:planes_) {
            if(!p.mapped.pData) continue;
            auto& image=*p.result;
            const auto bytes=size_t(image.pitch)*p.rows;
            if(bytes>=4096) scratch_->acquire(image.pixels,bytes);
            const auto first=static_cast<const uint8_t*>(p.mapped.pData);
            if(image.cubeMips) {
                // Smaller mips occupy only the left side of each staged
                // row. Ignore uninitialized padding in the byte cache.
                image.pixels.assign(bytes,0);
                UINT y=0;
                for(UINT face=0;face<6;++face) for(UINT level=0;level<image.cubeMips;++level)
                    for(UINT r=0;r<cubes::rows(image.format,image.h>>level);++r,++y)
                        std::memcpy(image.pixels.data()+size_t(y)*image.pitch,first+size_t(y)*p.mapped.RowPitch,
                                    cubes::pitch(image.format,image.w>>level));
            }
            else if(p.mapped.RowPitch==image.pitch) image.pixels.assign(first,first+bytes);
            else {
                image.pixels.reserve(bytes);
                for(UINT y=0;y<p.rows;++y) {
                    const auto row=first+size_t(y)*p.mapped.RowPitch;
                    image.pixels.insert(image.pixels.end(),row,row+image.pitch);
                }
            }
            image.pendingCopy=false;
        }
    }
    void unmapReadback(ID3D11DeviceContext* c) noexcept {
        clearTiles();
        for(auto& p:planes_) {
            if(!p.mapped.pData) {
                if(p.staging && p.result->light)try {pool_.recycle(p.staging);}catch(...) {}
                continue;
            }
            c->Unmap(p.staging.Get(),0);
            p.mapped={};
            if(!p.result->pendingCopy) try {
                if(p.immutable) immutable_.add(p.source.Get(),p.result);
                pool_.recycle(p.staging);
            } catch(...) {} // Optional caches never prevent later unmaps.
        }
        failed_+=busy_;
        busy_=0;
        planes_.clear();
    }
    void resolve(ID3D11DeviceContext* c) {
        mapReadback(c);
        retryBusy(c);
        try { copyReadback(); }
        catch(...) { unmapReadback(c); throw; }
        unmapReadback(c);
    }
    template<class Read> std::shared_ptr<Material> take(ID3D11DeviceContext* c,Pending& p,Read read) {
        if(!p.data) return {};
        for(auto& t:p.data->textures) if(t && t->pixels.empty() && !t->pendingCopy && !t->light &&
            (!t->blocks || t->blocks->state.load()!=BlockTicket::ready)) return {};
        for(unsigned i=0;i<4;++i) if(p.data->constant(i).empty()) {
            if(p.ranges[i].page)return {}; // Not staged yet.
            if(p.buffers[i] && !read(c,p.buffers[i].Get(),p.data->constants[i]))return {};
        }
        for(auto& buffer:p.buffers) pool_.recycle(buffer);
        ++ready_;
        p.data->backgroundVersion=versions_.version(p.sceneTicket);
        p.data->surfaceLight=p.data->screenInputs==Material::background && versions_.light(p.sceneTicket);
#ifdef GW2VR_FRAME_AUDIT
        static const bool roles=GetFileAttributesA(GW2VR_AUDIT_DIR "light-roles")!=INVALID_FILE_ATTRIBUTES;
        if(roles && p.sceneTicket) {
            FILE* log=nullptr;
            if(!fopen_s(&log,GW2VR_AUDIT_DIR "light-readers.tsv","a") && log) {
                std::fprintf(log,"%llu %u %u %u %u %u\n",GetTickCount64(),p.sceneTicket,p.data->program->serial,
                    p.data->screenInputs,p.data->backgroundVersion,unsigned(p.data->surfaceLight));
                std::fclose(log);
            }
        }
#endif
        return std::move(p.data);
    }
    // Called once per resolved batch on the private worker before publishing
    // it to either replay path. A failed substitution keeps geometry intact.
    std::string finishDiffuse(std::vector<Snapshot>& batch) {
        size_t requested=0,compiled=0,hits=0,used=0,limited=0;
        for(auto& draw:batch) {
            if(!draw.material || !draw.material->program || !draw.material->program->needsDiffuse) continue;
            ++requested;
            auto material=std::move(draw.material);
            const auto source=material->program;
            if(!draw.vs || source->diffuseSource.empty() || !material->textures[0] ||
               !diffuseFormat(material->textures[0]->format) ||
               (material->textures[0]->pixels.empty() && !material->textures[0]->blocks)) continue;
            auto entry=std::find_if(diffusePairs_.begin(),diffusePairs_.end(),[&](const DiffusePair& p){
                return p.vs==draw.vs && p.source==source;
            });
            std::shared_ptr<PixelProgram> replacement;
            if(entry!=diffusePairs_.end()) {
                ++hits;
                replacement=entry->replacement;
            } else {
                if(diffusePairs_.size()>=512) { ++limited; continue; }
                auto code=diffuseShader(draw.vs->code,source->diffuseSource);
                if(!code.empty() && code.size()<=32*1024 && supportsMaterialInputs(code.data(),code.size())) {
                    replacement=std::make_shared<PixelProgram>();
                    replacement->textures=replacement->samplers=1;
                    replacement->code=std::move(code);
#ifdef GW2VR_EYE_AUDIT
                    replacement->original=source;
#endif
                    ++compiled;
                }
                diffusePairs_.push_back({draw.vs,source,replacement});
            }
            if(!replacement) continue;
            // A shared material used by two different VS signatures must not
            // leak the first replacement into the second draw.
            if(material.use_count()>1) material=std::make_shared<Material>(*material);
            material->program=std::move(replacement);
            draw.material=std::move(material);
            ++used;
        }
        std::ostringstream out;
        out<<"Diffuse fallback | requested "<<requested<<" | used "<<used<<" | dropped "<<(requested-used)
           <<" | new programs "<<compiled<<" | cache hits "<<hits<<" | cached pairs "<<diffusePairs_.size()
           <<" | over limit "<<limited;
        return out.str();
    }
    void restartSurface() {
#ifdef GW2VR_TEST_MAT_CACHE
        for(auto& light:matLights_)light={};
#endif
        versions_.reset();
        // Previous copies stay in the frame budget until the GPU finishes.
        // Do not reuse mutable material views across opaque writes.
        surfaceTiles_.clear();
        positionTiles_.clear();
    }
    // Images the game can't change that this capture took from an earlier one.
    size_t keptImages() const noexcept {return immutable_.hits();}
    size_t keptBytes() const noexcept {return immutable_.saved();}
    void nextFrame() {
        capture_=++directory_->captures;
        own_=switches::ownMaterial.on();
        versions_.reset();
        normals_.reset();
#ifdef GW2VR_EYE_AUDIT
        audit_={};
#ifdef GW2VR_FRAME_AUDIT
        misses_.clear();
#endif
#endif
        intervalConstants_=0;
        positionBytes_=positionPlanes_=positionLimit_=0;
        position_={};
        clearTiles();tileHits_=0;
        mirrorInput_.Reset();mirrorCopy_.reset();
        atlasImage_.reset();atlasView_.Reset();
        if(visited_) pressured_=bytes_-extraBytes_+immutable_.saved()>112u*1024*1024;
        comparisonView_.Reset();comparisonImage_.reset();comparisonFallback_.Reset();
        shareComparison_=false;
        upgraded_=extraBytes_=0;
        planes_.clear();
        pool_.nextFrame();
        immutable_.advance();
        blocks_.next();
        bytes_=visited_=matched_=ready_=sampled_=failed_=busy_=recovered_=0;
        gpuBytes_=gpuFallbacks_=overlayBytes_=0;
        lightDescription_={};
        lightPlanes_=lightBinds_=missingProgram_=0;
        diffuseDraws_=diffuseStaged_=0;
        for(auto& n:lostSlot_) n=0;
    }
    std::string finish() {
        std::lock_guard guard(guard_);
        std::ostringstream out;
        out<<"Pixel programs observed "<<registered_<<" | excluded "<<unsupported_<<" | scene mark ignored in "<<unmarked_<<" | eligible "<<(programs_.size()-diffusePrograms_)
            <<" | draws checked "<<visited_<<" | matched "<<matched_<<" | complete "<<sampled_<<" | ready "<<ready_
            <<" | copied image bytes "<<(bytes_-gpuBytes_-blocks_.bytes())<<" | map failures "<<(failed_+busy_)
           <<" | map recoveries "<<recovered_<<" | material "<<pool_.report();
        out<<"\nColor pass | missing PS "<<missingProgram_<<" | light views "<<lightPlanes_
            <<" | light bindings "<<lightBinds_;
        for(int i=0;i<16;++i) if(lostSlot_[i]) out<<" | missing t"<<i<<" "<<lostSlot_[i];
        out<<"\nDiffuse capture | excluded programs retained "<<diffusePrograms_
           <<" | draws "<<diffuseDraws_<<" | staged "<<diffuseStaged_;
        out<<"\nGPU t14 | views "<<(gpuBytes_?1:0)<<" | bytes "<<gpuBytes_<<" | staged fallback "<<gpuFallbacks_
           <<" | size "<<lightDescription_.Width<<"x"<<lightDescription_.Height<<" | format "<<lightDescription_.Format
           <<" | usage "<<lightDescription_.Usage<<" | bind "<<lightDescription_.BindFlags<<" | flags "<<lightDescription_.MiscFlags;
        out<<"\nGPU BC | views "<<blocks_.count()<<" | bytes "<<blocks_.bytes()<<" | staged fallback "<<blocks_.fallback();
        out<<" | sharper mips "<<upgraded_<<" | extra GPU bytes "<<extraBytes_;
        clearGpu();
        out<<"\n"<<immutable_.report();
        immutable_={};
        diffusePairs_.clear(); diffusePrograms_=codeBytes_=0;
        programs_.clear();directory_->trials={};planes_.clear();pool_.clear();
        return out.str();
    }
};
}
