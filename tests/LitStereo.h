#pragma once
#include "SurfaceDepth.h"
#include "Bridge.h"
#include "EyeTiming.h"
#include "EyeBloom.h"
#include "Observer.h"
#include "HudPlacement.h"
#include "GoldPointer.h"
#include "panes/Types.h"
#include "LightArchive.h"
#ifdef GW2VR_TEST_MIRROR_INPUTS
#include "LightTape.h"
#endif
#include "LightField.h"
#include "LampInsert.h"
#if defined(GW2VR_TEST_MIRROR_INPUTS) || defined(GW2VR_FRAME_AUDIT)
#include "LightInputs.h"
#endif
#include "ReferenceDump.h"
#include "PoseCoverage.h"
#include "EyeResolution.h"
#include "LensBands.h"
#include "SkyTiles.h"
#include "LiveSwitch.h"
#include "LightMemory.h"
#include "EstimateUse.h"
#include "CornerLight.h"
#include "TwoPassLight.h"
#include "SurfaceLight.h"
#include "GainColumns.h"
#include "SceneryLight.h"
#include "HiddenJoin.h"
#include "SkyEdge.h"
#ifdef GW2VR_TEST_SHADE_POOL
#include "ShadePool.h"
#endif
#ifdef GW2VR_TEST_SIBLING_AUDIT
#include "SiblingAudit.h"
#endif
#include <memory>
#include <new>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <d3dcompiler.h>
#include <stdexcept>
#if defined(GW2VR_BAKE_SHADERS) || defined(GW2VR_TEST_SPARSE_LIGHT)
#include <string>
#endif
#if defined(GW2VR_MOTION_AUDIT) && defined(GW2VR_TEST_LIGHT_CARRY)
#include "LightCarry.h"
#endif
#ifdef GW2VR_FIXED_SHADERS
#include "FixedStereoShaders.h"
#endif

namespace vr {
// World vertical expressed in the source's LH view axes. Older captures
// without orientation retain their camera-relative horizon.
inline void sourceWorldUp(const good_render::Camera& camera,float (&up)[3]) {
    good_render::Camera world{};
    world.front[2]=world.up[1]=1;
    CameraDelta delta;
    if(relativeCamera(camera,world,delta)) {
        for(int i=0;i<3;++i) up[i]=delta.rotation[3*i+1];
    } else {
        up[0]=up[2]=0;
        up[1]=1;
    }
}

// The light is updated at the observer midpoint once, before either
// eye. Keep the stereo baselines in the geometry, never in the shared
// reference. In Orbit Mode the displacement often vanishes.
struct ShineInput {
    ID3D11ShaderResourceView *light{},*normals{};
    LightField field{};
    LightField::Row center{};
    // What it takes to work out the light of places the game does not show.
    std::shared_ptr<const NormalTicket> lamps;
    ID3D11ShaderResourceView* shadow{};
    ID3D11ShaderResourceView* patterns{};
    ShineInput with(std::shared_ptr<const NormalTicket> records,ID3D11ShaderResourceView* map,
                    ID3D11ShaderResourceView* sheet=nullptr) const {
        auto r=*this;
        r.lamps=std::move(records);r.shadow=map;r.patterns=sheet;
        return r;
    }
    bool valid(float x,float y) const noexcept {
        return light && normals && !field.sunless() && field.fits(x,y) && center[3]>0 && center[3]<=1 &&
               LightField::dot(center,center)>.01f && LightField::dot(center,center)<10000;
    }
    static ShineInput from(const LightField& data,ID3D11ShaderResourceView* light,
                           ID3D11ShaderResourceView* normals,const Eye& pose,float offset,float neutral) {
        const auto& q=pose.orientation;
        const float x=pose.position[0]-offset*(1-2*(q[1]*q[1]+q[2]*q[2]));
        const float y=pose.position[1]-2*offset*(q[0]*q[1]+q[2]*q[3]);
        const float z=pose.position[2]-2*offset*(q[0]*q[2]-q[1]*q[3]);
        LightField::Row displacement{};
        for(unsigned i=0;i<3;++i)
            displacement[i]=x*data.right[i]+y*data.up[i]-z*data.forward[i];
        displacement[3]=neutral;
        return {light,normals,data,displacement};
    }
};

// On the private XR device only, immediately after NativeStereo::draw.
// The world image, linear depth and eye geometry must describe one capture.
// This transfers pre-HUD scene colour onto verified fragments. Reflections
// use a separate depth guide. Transparent surfaces sample the current
// eye's opaque background, while lighting still comes from the capture.
// By default rejected pixels leave the material pass intact. Optional stone
// shading hides encoded prepass data on unverified geometry. Hybrid mode
// fills holes and restores clearly nearer surfaces missing from the replay.
class LitStereo {
public:
    // Repeated integer source rows become common when fitting 8x8 rays
    // to a tall receiver. Keep the ordinary program on small receivers.
    static constexpr bool reuseGainRows(UINT sourceHeight,UINT targetHeight) noexcept {
        return sourceHeight && 8ull*targetHeight>=15ull*sourceHeight;
    }
    // The depth buffer before refraction belongs to opaque materials.
    // Only a combined replay may need water colour inferred from the source.
    enum class Layer { Combined, OpaqueBeforeRefraction };
    struct SkyEvidence {
        UINT sampled{},clear{},varied{},remembered{};
        // Directions seen again after at least 10 s, since the last poll:
        // encoded colour then and now, summed ages of 100 ms and a count.
        UINT before[3]{},after[3]{},age{},again{};
    };
private:
    // A sequence number can recur across map changes, resizes and
    // offline captures. Reuse a projection only for its actual camera.
    static bool sameCapture(const FrameInfo& a,const FrameInfo& b) noexcept {
        return a.sequence==b.sequence && a.capturedMs==b.capturedMs && a.generation==b.generation && a.map==b.map &&
               a.width==b.width && a.height==b.height && a.zFar==b.zFar &&
               a.lens.tanX==b.lens.tanX && a.lens.tanY==b.lens.tanY &&
               std::memcmp(a.camera.position,b.camera.position,sizeof(a.camera.position))==0 &&
               std::memcmp(a.camera.front,b.camera.front,sizeof(a.camera.front))==0 &&
               std::memcmp(a.camera.up,b.camera.up,sizeof(a.camera.up))==0;
    }
    ComPtr<ID3D11SamplerState> linear_;
    struct Dome {
        ComPtr<ID3D11ComputeShader> update;
        ComPtr<ID3D11ComputeShader> reduce;
        ComPtr<ID3D11ShaderResourceView> radiance,moments;
        ComPtr<ID3D11UnorderedAccessView> base,timeBase;
        ComPtr<ID3D11ShaderResourceView> view;
        ComPtr<ID3D11UnorderedAccessView> output,counters,current,change,anchor;
        ComPtr<ID3D11Buffer> stats,readback,commands,gains;
        ComPtr<ID3D11Texture2D> lastTint;
        ComPtr<ID3D11ShaderResourceView> lastTintView;
        // What sparse sky added to the strips, averaged over time: of the
        // capture before this one, which every draw of this capture reads
        // alike, and of this capture. Two textures each.
        ComPtr<ID3D11RenderTargetView> looseTargets[2][2];
        ComPtr<ID3D11ShaderResourceView> looseViews[2][2];
        uint64_t looseAt[2]{},captures{},looseOf{};
        bool looseKnown[2]{};
        std::unique_ptr<SkyTiles> tiles;
        SkyEvidence evidence{};
        FrameInfo info{};
        unsigned lastMap{}; // retain through a missing ID without rewriting the capture identity
        uint64_t nextPoll{};
        // Runs with the captures and never faster, so a stalled game
        // cannot skip the relabelling of an observation.
        uint64_t clock{};
        SkyGain gain{};
        // When the last tint and the last complete sky bands were drawn.
        uint64_t tintAt{},bandsAt{};
        bool attempted{},pending{},active{},filtered{},tinted{},bands{};
        static constexpr uint64_t borrowMs=2000;
        // None within one capture, so both eyes get the same guess.
        float follow() const noexcept {return tinted?1.f-std::exp(-float(clock-tintAt)*.0005f):1.f;}
        float followLoose() const noexcept {return looseKnown[0]?1.f-std::exp(-float(clock-looseAt[0])*.0005f):1.f;}
        float tick() const noexcept {return float(clock/100%SkyGain::cycle);}
        // Kept in finished colours, and the curve of the scene it was last
        // filled from. Empty for a picture that is finished itself.
        bool finished{};
        ComPtr<ID3D11ShaderResourceView> curve;
    } dome_;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11VertexShader> vs_,lensVS_;
    struct EyeCover {
        ComPtr<ID3D11Buffer> gpu;
        LensBands mask;
    } cover_[2];
    unsigned activeCover_=2;
#ifdef GW2VR_TEST_SPARSE_LIGHT
public:
    // Private LightingCost probe, armed for one offline draw at a time.
    static const char* sparseShaderSource() {return ordinarySource();}
    static std::string carryShaderSource(bool first) {return lightingSource(first,!first);}
    // For the offline renderer only. Leave the full-resolution surface,
    // depth, half estimates and recovery shaders untouched.
    void costPrograms(bool opaque,ID3D11PixelShader* perPixel,ID3D11PixelShader* leading) {
        (opaque?opaquePS_:ps_)=perPixel;
        (opaque?opaqueFirstPS_:firstPS_)=leading;
    }
    struct SparseProbe {
        virtual void recovered(ID3D11DeviceContext*,ID3D11ShaderResourceView*,bool,const void*,UINT)=0;
        virtual bool shade(ID3D11DeviceContext*)=0;
        virtual void lit(ID3D11DeviceContext*,ID3D11DepthStencilView*,UINT,bool)=0;
    };
    SparseProbe* sparseProbe{};
private:
#endif
    void shadeEye(ID3D11DeviceContext* ctx) const noexcept {
#ifdef GW2VR_TEST_SPARSE_LIGHT
        if(sparseProbe && sparseProbe->shade(ctx)) {
            ctx->VSSetShader(vs_.Get(),nullptr,0);
            return;
        }
#endif
        if(activeCover_>1){ctx->Draw(3,0);return;}
        auto* data=cover_[activeCover_].gpu.Get();
        ctx->VSSetShader(lensVS_.Get(),nullptr,0);
        ctx->VSSetConstantBuffers(3,1,&data);
        ctx->Draw(6*LensBands::count,0);
        data=nullptr;
        ctx->VSSetConstantBuffers(3,1,&data);
        ctx->VSSetShader(vs_.Get(),nullptr,0);
    }
    ComPtr<ID3D11PixelShader> ps_,opaquePS_,skyPS_,solidPS_;
    // The light of an eye in two passes (src/TwoPassLight.h).
    // One leading program for each of the two programs that light an eye.
    ComPtr<ID3D11PixelShader> opaqueFirstPS_,firstPS_;
    struct SurfacePass {
        ComPtr<ID3D11PixelShader> first,rest;
        explicit operator bool() const noexcept {return first && rest;}
    } surfaces_[2];
    ComPtr<ID3D11DepthStencilView> restDepth_;
#if defined(GW2VR_MOTION_AUDIT) && defined(GW2VR_TEST_LIGHT_CARRY)
    audit::motion::LightCarry lightCarry_;
#endif
    scenery::SceneryLight sceneryLight_;
    ComPtr<ID3D11DepthStencilState> restMark_,restOnly_;
    UINT restW_{},restH_{},restRefused_{};
    // The private depth picture of the size of this eye picture, or nothing:
    // then the eye is lit in one pass. A refusal is asked for again later
    // (another program fills the card's memory at times).
    ID3D11DepthStencilView* restFor(ID3D11RenderTargetView* rt,ID3D11PixelShader* first) {
        if(!first || !rt || !switches::lightTwoPass.on()) return nullptr;
        ComPtr<ID3D11Resource> resource;
        ComPtr<ID3D11Texture2D> picture;
        rt->GetResource(&resource);
        if(FAILED(resource.As(&picture))) return nullptr;
        D3D11_TEXTURE2D_DESC d{};
        picture->GetDesc(&d);
        if(d.SampleDesc.Count!=1 || d.ArraySize!=1) return nullptr;
        if(restDepth_ && restW_==d.Width && restH_==d.Height) return restDepth_.Get();
        if(restRefused_ && restW_==d.Width && restH_==d.Height && --restRefused_) return nullptr;
        restDepth_.Reset();
        restW_=d.Width;restH_=d.Height;restRefused_=400;
        try {
            if(!restMark_) {
                D3D11_DEPTH_STENCIL_DESC z{};
                z.DepthEnable=TRUE;z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;z.DepthFunc=D3D11_COMPARISON_ALWAYS;
                check(device_->CreateDepthStencilState(&z,&restMark_),"Light mark");
                z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;z.DepthFunc=D3D11_COMPARISON_EQUAL;
                check(device_->CreateDepthStencilState(&z,&restOnly_),"Light rest");
            }
            D3D11_TEXTURE2D_DESC t{};
            t.Width=d.Width;t.Height=d.Height;t.ArraySize=t.MipLevels=t.SampleDesc.Count=1;
            t.Format=DXGI_FORMAT_D16_UNORM;t.BindFlags=D3D11_BIND_DEPTH_STENCIL;
            ComPtr<ID3D11Texture2D> depth;
            check(device_->CreateTexture2D(&t,nullptr,&depth),"Light depth");
            check(device_->CreateDepthStencilView(depth.Get(),nullptr,&restDepth_),"Light depth view");
            restRefused_=0;
        } catch(...) {restDepth_.Reset();restMark_.Reset();restOnly_.Reset();return nullptr;}
        return restDepth_.Get();
    }
#ifdef GW2VR_COMPARE_LIGHTING
public:
    bool useGeneralLighting{},usedOpaqueLighting{};
#ifdef GW2VR_SKY_AUDIT
    unsigned gathers{},fields{};
    void serialSkyControl(ID3D11Device* device) {
        ComPtr<ID3DBlob> code,errors;
        const D3D_SHADER_MACRO macros[]={{"SERIAL_SKY_CONTROL","1"},{nullptr,nullptr}};
        auto hr=D3DCompile(ordinarySource(),std::strlen(ordinarySource()),"LitStereo",macros,nullptr,"skySolidity","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors);
        if(FAILED(hr))throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):"skySolidity");
        check(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,
              solidPS_.ReleaseAndGetAddressOf()),"serial sky control");
    }
    template<class Append>
    void appendSkyHistory(Append append) const {
        if(gathers)append(bands_.Get(),bandRows);
        if(dome_.active) {
            if(dome_.tinted)append(dome_.lastTintView.Get(),1u);
            for(unsigned r=0;r<2;++r)if(dome_.looseKnown[r])
                for(auto& view:dome_.looseViews[r])append(view.Get(),bandRows);
        }
    }
#endif
private:
#endif
    // Material scratch is reused after the source pass. Only the light
    // measured from the original camera can be shared across eye views.
    ComPtr<ID3D11PixelShader> gainPS_,neutralGainPS_,rowGainPS_;
    struct {
        ComPtr<ID3D11ComputeShader> reduce,refine,settle;
        ComPtr<ID3D11UnorderedAccessView> sums;
        ComPtr<ID3D11ShaderResourceView> light;
        bool attempted{},valid{};
    } planes_;
    struct {
        ComPtr<ID3D11ComputeShader> adjust;
        ComPtr<ID3D11Buffer> constants;
        bool attempted{};
    } shine_;
#ifdef GW2VR_TEST_SHADE_POOL
    audit::ShadePool shadePool_;
#endif
    ComPtr<ID3D11Texture2D> materialCopy_;
    bool cheapCorners_{}; // the far corners of this pair get the cheap light (CornerLight.h)
    ComPtr<ID3D11ShaderResourceView> materialSRV_,gainSRV_,ambientSRV_,receiverSRV_;
    ComPtr<ID3D11RenderTargetView> gainRT_,ambientRT_,receiverRT_;
    ComPtr<ID3D11ComputeShader> columnGain_;
    ComPtr<ID3D11UnorderedAccessView> columnWrites_[3];
#ifdef GW2VR_TEST_GAIN_COST
    bool measuredWithColumns_{};
#endif
    ComPtr<ID3D11RenderTargetView> materialRT_;
    // The neutral reference can still be needed after both eye materials
    // and the display transform have used the scratch target. Exchange
    // targets only for a tagged scene. Never copy, map or rerender it.
    struct {
        ComPtr<ID3D11Texture2D> image;
        ComPtr<ID3D11ShaderResourceView> view;
        ComPtr<ID3D11RenderTargetView> target;
        bool unavailable{};
    } neutralPair_;
    struct Reference {
        ComPtr<ID3D11ShaderResourceView> world,depth;
        FrameInfo info;
        ComPtr<ID3D11ShaderResourceView> decoded;
        UINT bandFlags=~0u;
        ComPtr<ID3D11ShaderResourceView> taggedDepth;
        bool separated=true;
        ComPtr<ID3D11ShaderResourceView> neutral;
        ComPtr<ID3D11ShaderResourceView> steady; // the picture sharpened for the steady filter
        ComPtr<ID3D11ShaderResourceView> mixed; // its pixels that have part of a nearer thing's colour
        bool trueLight{}; // measured against the light of the game's own lamps
        bool belongsTo(const Sample& scene) const noexcept {
            return separated==scene.separated && world && world==scene.world && depth && depth==scene.depth &&
                   sameCapture(info,scene.info);
        }
        bool matches(const Sample& scene) const noexcept {return scene.separated && belongsTo(scene);}
    } reference_;
    struct TrueLight {
        // As TrueLight.hlsli reads it.
        struct Constants {
            float right[4]{},up[4]{},forward[4]{},camera[4]{},sky[3][4]{};
            float sun[4]{},colour[4]{},ray[4]{},cascade[12][4]{},centre[4][4]{},reach[4]{},bias[4]{},spread[4]{},grid[2][4]{},distant[3][4]{},atlas[4]{};
        };
        static_assert(sizeof(Constants)==35*16);
        struct Projector { Lamp lamp; LampPattern pattern; };
        static_assert(sizeof(Projector)==112);
        static constexpr unsigned cells=32*32*16;
        ComPtr<ID3D11Buffer> constants,lamps,cellBuffer;
        ComPtr<ID3D11ShaderResourceView> lampView,cellView,shadow,patterns;
        ComPtr<ID3D11SamplerState> compare;
        // How much of a colour the haze leaves to the light, by distance.
        ComPtr<ID3D11ComputeShader> count,resolve;
        ComPtr<ID3D11UnorderedAccessView> clear[3];
        ComPtr<ID3D11ShaderResourceView> clearView;
        ULONGLONG generation{};
        bool counted{};
        std::vector<std::array<uint32_t,4>> masks;
        bool attempted{},last{};
#ifdef GW2VR_RIG
        Constants used{};
        std::vector<Lamp> usedLamps;
#endif
    } true_;
    struct Steady {
        ComPtr<ID3D11ComputeShader> make;
        ComPtr<ID3D11ShaderResourceView> view;
        ComPtr<ID3D11UnorderedAccessView> output;
        UINT width{},height{};
    } steady_,mixed_,halo_;
    DXGI_FORMAT materialFormat_{DXGI_FORMAT_UNKNOWN};
    UINT materialWidth_{},materialHeight_{};
    static constexpr UINT tileSize=8;
    ComPtr<ID3D11VertexShader> surfaceVS_;
    ComPtr<ID3D11PixelShader> surfacePS_;
    ComPtr<ID3D11DepthStencilState> surfaceDepth_;
    ComPtr<ID3D11RasterizerState> surfaceRaster_,recoveryRaster_;
    bool attemptedRecovery_{};
    ComPtr<ID3D11ComputeShader> coverageCS_,effectScatter_;
#ifdef GW2VR_TEST_EFFECT_ROUTE
    ComPtr<ID3D11PixelShader> effectResolve_;
    unsigned effectRoute_{1};
#endif
    ComPtr<ID3D11ComputeShader> separateCS_,fitCS_,responseCS_;
    ComPtr<ID3D11ShaderResourceView> responseTable_;
    ComPtr<ID3D11UnorderedAccessView> responseSum_;
    ComPtr<ID3D11DepthStencilView> readersTarget_;
    ComPtr<ID3D11ShaderResourceView> readersDepth_;
    ComPtr<ID3D11PixelShader> responsePS_;
    ComPtr<ID3D11VertexShader> pointerVS_;
    ComPtr<ID3D11VertexShader> poseVS_;
    ComPtr<ID3D11PixelShader> posePS_;
    bool poseLight_{};
    ComPtr<ID3D11PixelShader> pointerPS_;
    ComPtr<ID3D11Buffer> pointerParams_;
    using PointerParams=GoldPointerParams;
    ComPtr<ID3D11ComputeShader> linearDepthCS_,mirrorCS_,projectMirrorCS_,closeMirrorCS_;
    struct MirrorGuide {
        ComPtr<ID3D11ShaderResourceView> view,source;
        ComPtr<ID3D11UnorderedAccessView> output;
        ComPtr<ID3D11ShaderResourceView> border;
        ComPtr<ID3D11UnorderedAccessView> borderOutput;
        bool measuredBorder{};
        FrameInfo info{};
        ReflectionPlane plane{};
        bool matches(const FrameInfo& f,ID3D11ShaderResourceView* image) const noexcept {
            return image && source.Get()==image && view && plane.valid() && sameCapture(info,f);
        }
    } guide_;
    ComPtr<ID3D11UnorderedAccessView> mirrorOutput_;
    ComPtr<ID3D11ShaderResourceView> mirrored_;
    ComPtr<ID3D11ShaderResourceView> linearDepth_,background_;
    ComPtr<ID3D11UnorderedAccessView> linearOutput_;
    ComPtr<ID3D11PixelShader> coveragePS_;
    ComPtr<ID3D11BlendState> effectBlend_,coverBlend_; // the second one also closes a see-through opening
    ComPtr<ID3D11UnorderedAccessView> candidates_;
    ComPtr<ID3D11ShaderResourceView> candidateView_;
    UINT candidateW_{},candidateH_{};
    bool attemptedCoverage_{},dense_{},poseRepair_{};
    struct Counter {
        ComPtr<ID3D11Query> query;
        UINT pixels{};
        ULONGLONG next{};
        bool pending{};
        int perMille{-1};
        int count{-1};
    } counters_[2],effectCounters_[2];
    ComPtr<ID3D11BlendState> edgeBlend_;
    ComPtr<ID3D11RenderTargetView> bandsRT_,solidRT_;
    ComPtr<ID3D11ShaderResourceView> bands_,solid_;
    // The first half retains the original filter footprint (24 rows of
    // directional bands and a 64-square sky field). Doubling the height
    // makes the new normalized Y exactly half the old float. Only the
    // rows used by the aperture search are drawn in the lower half.
    static constexpr UINT bandWidth=64,bandHeight=2*(24+bandWidth),bandRows=24+bandWidth+40+2;
    ComPtr<ID3D11Buffer> constants_;
    EyeBloom bloom_;
    LightingHistory history_;
    LightArchive archive_;
    struct Constants {
        float orientation[4], origin[3], farZ;
        float tangents[4], lens[2], size[2];
        UINT sourceW,sourceH,flags,mode;
        float worldUp[3],pad;
        float axisX[4]{},axisY[4]{},axisZ[4]{};
        LightingHistory::Transform previous[2]{};
        float sceneOrigin[4]{};
        LightingHistory::Transform archive[4]{};
        PoseCoverage::Mask moved{};
    };
    static_assert(sizeof(Constants)==576);
    // Only the offline bake and comparison tool assemble alternate
    // programs. In all other targets these are adjacent string literals,
    // the original single shader source, with no extra runtime work.
#if defined(GW2VR_BAKE_SHADERS) || defined(GW2VR_TEST_SPARSE_LIGHT)
#define GW2VR_LIGHT_SECTION(name) ; static constexpr char name[]=
    static constexpr char sharedLight_[]=
#else
#define GW2VR_LIGHT_SECTION(name)
    static constexpr char code_[]=
#endif
R"hlsl(
struct Observation { float4 x,y,z,projection; };
cbuffer Params:register(b0) {
    float4 q;
    float3 origin;
    float zFar;
    float4 tangents;
    float2 lens, targetSize;
    uint2 sourceSize;
#ifdef EFFECT_ONLY
    uint effectOptions, mode;
#define flags (32u | (effectOptions & 256u))
#elif defined(DENSE_LIGHT)
    uint drawFlags,mode;
#define flags ((drawFlags | 10005u) & ~138u)
#else
    uint flags, mode;
#endif
    float3 worldUp;
    float pad;
    float4 axisX,axisY,axisZ;
    Observation previous[2];
    float4 sceneOrigin;
    Observation archive[4];
    uint4 moved[2];
};
Texture2D<float4> world:register(t0);
Texture2D<float> sourceDepth:register(t1);
Texture2D<float> nativeDepth:register(t2);
SamplerState skyLinear:register(s0);
Texture2D<float4> skyBands:register(t3);
Texture2D<float4> eyeMaterial:register(t10);
Texture2D<float4> gainTiles:register(t11);
Texture2D<float4> ambientTiles:register(t12);
Texture2D<float4> recentColor:register(t13);
Texture2D<float> recentDepth:register(t14);
Texture2D<float4> receiverTiles:register(t21);
Texture2D<float4> decodedWorld:register(t25);
Texture2D<float4> baselineColor:register(t15);
Texture2D<float> baselineDepth:register(t16);
Texture2D<float> poseDepth:register(t28);
Texture2D<uint2> poseTags:register(t29);
static const int BAND_WIDTH=64;
static const int APERTURE_ROW=24+BAND_WIDTH;
static const int APERTURE_ROWS=40;
static const int BAND_HEIGHT=2*APERTURE_ROW;
// One texel in the last row drawn (bandRows): the share of the picture's width that
// shows sky at the horizon.
static const int HORIZON_ROW=APERTURE_ROW+APERTURE_ROWS+1;
cbuffer VisibleBounds:register(b3) { float4 lensRect[64]; }
float4 lensVS(uint id:SV_VertexID):SV_Position {
    float4 r=lensRect[id/6];
    uint tri=id%6,j=tri%3;
    float2 st=float2(j&1,j>>1);
    if(tri>=3)st=1-st;
    return float4(lerp(r.xy,r.zw,st)*float2(2,-2)+float2(-1,1),0,1);
}
float4 vs(uint id:SV_VertexID):SV_Position {
    float2 t=float2((id<<1)&2,id&2);
    return float4(t*float2(2,-2)+float2(-1,1),0,1);
}
bool inside(float2 uv) { return all(uv>=0) && all(uv<1); }
bool farSample(float d) { return isfinite(d) && d>=.998 && d<=1.01; }
float readZ(float2 uv) {
    if(!inside(uv)) return 0;
    return sourceDepth.Load(int3(int2(uv*sourceSize),0));
}
bool agrees(float sampleZ,float z) {
    if(z==0) return farSample(sampleZ); // sky in a forward-facing hole only
    return sampleZ>0 && sampleZ<1 && abs(sampleZ*zFar-z)<=max(.015,.01*z);
}
bool poseUpdated(int2 pixel) {
    uint code=poseTags.Load(int3(pixel,0)).y;
    return code && (moved[code>>7][(code>>5)&3]&(1u<<(code&31)))!=0;
}
bool poseDepthAgrees(int2 pixel,float z) {
    float sample=poseDepth.Load(int3(pixel,0));
    return sample>0 && abs(sample*z-.08)<=max(.015*sample,.0004);
}
// The reference uses the desktop lens at eye resolution. The closest
// sample takes precedence, including a surviving static occluder. At
// silhouettes the sample centre can land on the floor. Check only the
// remaining texels straddling this ray, still requiring depth agreement.
bool supersededPose(int2 source,float z) {
    [branch] if((flags&32768u)==0) return false;
    float2 at=(source+.5)*targetSize/sourceSize;
    int2 pixel=int2(at);
    [branch] if(poseDepthAgrees(pixel,z)) return poseUpdated(pixel);
    int2 step=int2(sign(frac(at)-.5));
    [unroll] for(int i=1;i<4;++i) {
        int2 tap=pixel+step*int2(i&1,i>>1);
        if(poseUpdated(tap) && poseDepthAgrees(tap,z)) return true;
    }
    return false;
}
// Resolve a point on the actual eye ray. Never paint a foreground texel
// over a replay fragment merely because it is nearer at the original UV.
bool resolveScene(float3 ray,float2 map,float d,out float2 uv,out float z) {
    uv=0;
    z=0;
    if(ray.z>=-.0001) return false;
    float2 slope=ray.xy/-ray.z;
    float2 base=.5+map*slope;
    float2 offset=map*(origin.xy+slope*origin.z);
    float seed=readZ(base);
    if(!(seed>0 && seed<=1.01)) return false;
    if(farSample(seed)) {
        // Sky is at infinity and can never occlude geometry. The actual
        // depth image can round slightly beyond the normalized far plane.
        uv=base;
        return d==0;
    }
    float distanceM=seed*zFar;
    // Prefer the near root where two projection solutions straddle a
    // silhouette. A probe is only a seed and must pass the same checks.
    float nearSeed=readZ(base+.5*offset);
    if(nearSeed>0 && nearSeed<seed) distanceM=nearSeed*zFar;
    [unroll] for(int i=0;i<3;++i) {
        if(distanceM<.08 || distanceM+origin.z<=.01) return false;
        uv=base+offset/distanceM;
        z=distanceM;
        float scene=readZ(uv);
        if(!(scene>0 && scene<.998)) return false;
        distanceM=scene*zFar;
    }
    if(!agrees(readZ(uv),z) || supersededPose(int2(uv*sourceSize),distanceM)) return false;
    // Reject roots that oscillate between objects or slide along an edge.
    float2 residual=abs((base+offset/distanceM-uv)*sourceSize);
    if(any(residual>.75)) return false;
    float axial=(distanceM+origin.z)/-ray.z;
    if(!(axial>=.08 && isfinite(axial))) return false;
    if(d==0) return true;
    float nativeM=.08/d;
    return axial+max(.03,.02*nativeM)<nativeM;
}
float3 linearColor(float3 c) {
    // Untyped 8-bit scene copies carry display-encoded bytes. A typed
    // sRGB SRV already supplies linear samples. Float sources are linear.
    if(mode==1) return lerp(c/12.92,pow((c+.055)/1.055,2.4),step(.04045,c));
    return max(c,0);
}
float3 displayColor(float3 rgb) {
    if(mode==2) {
        // Only for linear float input sent to the SDR OpenXR target. Retain
        // hue and roll highlights smoothly into the available 0..1 range.
        float peak=max(rgb.r,max(rgb.g,rgb.b));
        if(peak>.75) rgb*=(.75+.25*(peak-.75)/(peak-.50))/peak;
    }
    return rgb;
}
)hlsl"
R"hlsl(
Texture2D<float4> beforeSurface:register(t8);
Texture2D<float4> afterSurface:register(t9);
Texture2D<float> surfaceCoverage:register(t12);
Texture2D<float4> markBefore[3]:register(t34);
Texture2D<float4> markAfter[3]:register(t37);
Texture2D<float> nativeCoverage:register(t17);
Texture2D<float> readers:register(t20); // current source lens, .08 / metres
RWTexture2D<float4> opaqueResult:register(u2);
RWTexture2D<float4> effectResult:register(u3);
RWTexture2D<float> effectZ:register(u4);
// A display transform has no position. Fit a shared colour function for
// the packet, in the encoded RGB domain of the three matched snapshots.
// A pointwise (finished - post) image contains the foreground silhouette
// even under a perfectly uniform colour grade. Never reproject that image.
Texture2D<float4> curve:register(t18);
RWTexture2D<float4> fitResult:register(u5);
Texture2D<float4> opticalField:register(t51);
Texture2D<float4> opticalGain:register(t52);
float3 scattered(float2 uv,float gain) {
    return gain*saturate(opticalField.SampleLevel(skyLinear,uv,0).rgb*4.28-.078);
}
// Undo only the measured spatial response. A highlight can run
// out of display range. Do not darken a white object to pay for
// photons that never made it into the 8-bit source image.
float3 surfaceDisplay(int2 p,float3 after) {
    float3 measured=world.Load(int3(p,0)).rgb;
    [branch] if((flags&128u)!=0) {
        float gain=opticalGain.Load(int3(0,0,0)).x;
        [branch] if(gain>0)
            measured=saturate(measured-min(1-after,scattered((p+.5)/sourceSize,gain)));
    }
    return measured;
}
float3 localChange(int2 p) {
    float3 after=afterSurface.Load(int3(p,0)).rgb;
    return surfaceDisplay(p,after)-after;
}
)hlsl"
R"hlsl(
// A uniform lattice can completely miss a repeating set of silhouettes
// at one camera angle while finding every edge in the next view.
uint2 meterPoint(uint2 cell,uint2 grid) {
    uint n=cell.y*grid.x+cell.x;
    float2 offset=frac(float2(n*.75487767,n*.569840296)+.5);
    return min(sourceSize-1,uint2((cell+offset)*sourceSize/grid));
}
// Seven basis functions, 28 entries of X'X and 21 of X'Y per lane.
// One workgroup, 24.5 KiB of shared storage. No CPU readback or atomics.
groupshared float sums[49][128];
[numthreads(128,1,1)]
void fitDisplay(uint lane:SV_GroupIndex) {
    float accum[49];
    [unroll] for(int j=0;j<49;++j) accum[j]=0;
    [loop] for(uint y=0;y<64;++y) {
        uint2 p=meterPoint(uint2(lane,y),uint2(128,64));
        float3 c=afterSurface.Load(int3(p,0)).rgb;
        float3 change=surfaceDisplay(p,c)-c;
        // Desktop anti-aliasing can make a railing's colour depend
        // primarily on its surroundings. Do not fit this local operation
        // as a global exposure or colour cross-talk.
        if((flags&256u)!=0) {
            int2 q=int2(p);
            float d=sourceDepth.Load(int3(q,0));
            float4 other=float4(sourceDepth.Load(int3(q+int2(1,0),0)),sourceDepth.Load(int3(q-int2(1,0),0)),
                                sourceDepth.Load(int3(q+int2(0,1),0)),sourceDepth.Load(int3(q-int2(0,1),0)));
            if(any(min(d,other)>0 && abs(d-other)>.04*min(d,other)))continue;
        }
        // Only learn from rays without a change in the transparent pass.
        if(any(abs(beforeSurface.Load(int3(p,0)).rgb-c)>.5/255)) continue;
        float3 x=c-.4;
        float a[7]={x.x,x.y,x.z,x.x*x.x,x.y*x.y,x.z*x.z,1};
        int k=0;
        [unroll] for(int i=0;i<7;++i) {
            [unroll] for(int j=0;j<=i;++j) {
                accum[k]+=a[i]*a[j];
                ++k;
            }
            [unroll] for(int channel=0;channel<3;++channel) {
                accum[k]+=a[i]*change[channel];
                ++k;
            }
        }
    }
    [loop] for(int j=0;j<49;++j) sums[j][lane]=accum[j];
    GroupMemoryBarrierWithGroupSync();
    [loop] for(uint stride=64;stride>0;stride>>=1) {
        if(lane<stride) {
            [loop] for(int j=0;j<49;++j) sums[j][lane]+=sums[j][lane+stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if(lane!=0) return;
    float m[49];
    float3 b[7];
    int k=0;
    [loop] for(int i=0;i<7;++i) {
        [loop] for(int j=0;j<=i;++j) {
            m[i*7+j]=m[j*7+i]=sums[k][0];
            ++k;
        }
        b[i]=float3(sums[k][0],sums[k+1][0],sums[k+2][0]);
        k+=3;
    }
    float count=m[48];
    float variation=count*(m[0]+m[8]+m[16])-dot(float3(m[42],m[43],m[44]),float3(m[42],m[43],m[44]));
    // Variance of the two colour differences. A grey ramp cannot
    // constrain the response to a saturated highlight in a new view.
    float2 tint=float2(m[42]-m[43],m[44]-m[43]);
    float chroma=count*(m[0]+2*m[8]+m[16]-2*(m[1]+m[9]))-dot(tint,tint);
    // A flat colour or a scene with almost no clear samples cannot
    // identify a transform. Identity keeps measured opaque colours exact.
    // With the curve of the last scene bound (steady-curve, LightMemory.h) the
    // result follows it: axisX.x is this scene's share, below one.
    const bool follow=(flags&8u)!=0;
    if(count<256 || variation<.0001*count*count || chroma<.00001*count*count) {
        [unroll] for(int i=0;i<7;++i) fitResult[uint2(i,0)]=follow?curve.Load(int3(i,0,0)):0;
        return;
    }
    // Solve for a regularized *difference* from identity. The diagonal
    // prior keeps the symmetric system positive even for a grey scene.
    [unroll] for(int i=0;i<7;++i) m[8*i]+=count*(i==6?.000001:.00005);
    [unroll] for(int i=0;i<7;++i) {
        float inv=rcp(m[i*7+i]);
        [unroll] for(int j=i+1;j<7;++j) m[i*7+j]*=inv;
        b[i]*=inv;
        [unroll] for(int r=0;r<7;++r) if(r!=i) {
            float v=m[r*7+i];
            [unroll] for(int j=i+1;j<7;++j) m[r*7+j]-=v*m[i*7+j];
            b[r]-=v*b[i];
        }
    }
    // Bound the derivative of the correction over the entire RGB cube.
    // Then c = finished - delta(c) is a contraction, even for an unusual
    // exposure or a spatial effect that a colour function cannot model.
    float3 bound=0;
    [unroll] for(int i=0;i<3;++i)
        bound+=max(abs(b[i]-.8*b[i+3]),abs(b[i]+1.2*b[i+3]));
    float scale=.6/max(.6,max(bound.x,max(bound.y,bound.z)));
    // A mixture of two curves keeps the bound on the derivative.
    [unroll] for(int i=0;i<7;++i) {
        float4 fresh=float4(b[i]*scale,scale);
        float4 last=follow?curve.Load(int3(i,0,0)):0;
        fitResult[uint2(i,0)]=last.a>0?lerp(last,fresh,axisX.x):fresh;
    }
}
)hlsl"
R"hlsl(
float3 displayDelta(float3 c) {
    float3 x=c-.4;
    float3 delta=curve.Load(int3(6,0,0)).rgb;
    [unroll] for(int i=0;i<3;++i)
        delta+=x[i]*(curve.Load(int3(i,0,0)).rgb+x[i]*curve.Load(int3(i+3,0,0)).rgb);
    return delta;
}
// Start at the real scene colour. Residual spatial lighting, outlines
// and sky detail survive in the inverse on samples owned by that surface.
float3 undoDisplay(float3 start,float3 finished) {
    float3 c=start;
    [unroll] for(int i=0;i<5;++i) c=saturate(finished-displayDelta(c));
    return c;
}
)hlsl"
R"hlsl(
// Keep an occluded receiver in the same incident colour space as a clear
// receiver. Limiting the derivative of displayDelta for safe inversion
// leaves part of the exposure in the intermediate scene colour. Simply
// using pre at split pixels leaves a dark copy of the foreground, even
// though no foreground RGB was copied. Learn the remaining response only
// on clear samples. This transient table has no screen coordinates,
// material IDs or history. A new pair cannot see an old table.
RWTexture2D<float2> responseSum:register(u6);
Texture2D<float2> responseTable:register(t27);
)hlsl"
#include "OpticalEdge.hlsli"
R"hlsl(
groupshared int responseCount[768];
groupshared int responseBias[768];
[numthreads(256,1,1)]
void measureResponse(uint lane:SV_GroupIndex) {
    // 128 knots per channel, with independent sky and finite responses.
    [unroll] for(int i=0;i<3;++i) {
        responseCount[lane+i*256]=rimCount[lane+i*256]=0;
        responseBias[lane+i*256]=rimBias[lane+i*256]=0;
    }
    GroupMemoryBarrierWithGroupSync();
    uint3 votes=0;
    if(curve.Load(int3(0,0,0)).a>0) {
        [loop] for(uint y=0;y<64;++y) {
            uint2 p=meterPoint(uint2(lane,y),uint2(256,64));
            float3 c=beforeSurface.Load(int3(p,0)).rgb;
            if(any(abs(afterSurface.Load(int3(p,0)).rgb-c)>.5/255)) continue;
            float3 corrected=undoDisplay(c,surfaceDisplay(p,c));
            float depth=sourceDepth.Load(int3(p,0));
            int base=farSample(depth) ? 384 : 0;
            uint3 edges=0;
            if((flags&256u)!=0)edges=edgeSample(p,depth,c,corrected-c);
            votes+=edges;
            // Signed fixed point. Even an all-white frame with all 16384
            // samples in a single bin cannot exceed 16384 * 256 * 256.
            [unroll] for(int channel=0;channel<3;++channel) {
                float at=saturate(c[channel])*127;
                int lo=min(126,int(at));
                int high=int(round((at-lo)*256));
                int k=base+channel*128+lo;
                float shift=(corrected[channel]-c[channel])*256;
                if(edges.y>0) {
                    InterlockedAdd(rimCount[k],256-high);
                    InterlockedAdd(rimCount[k+1],high);
                    InterlockedAdd(rimBias[k],int(round(shift*(256-high))));
                    InterlockedAdd(rimBias[k+1],int(round(shift*high)));
                } else {
                    InterlockedAdd(responseCount[k],256-high);
                    InterlockedAdd(responseCount[k+1],high);
                    InterlockedAdd(responseBias[k],int(round(shift*(256-high))));
                    InterlockedAdd(responseBias[k+1],int(round(shift*high)));
                }
            }
        }
    }
    decideEdge(lane,votes);
    [unroll] for(int j=0;j<3;++j) {
        uint k=lane+j*256;
        // The samples being corrected must not teach the estimator
        // that a wall becomes brighter when it meets a blade of grass.
        float2 votesHere=float2(responseBias[k]/256.,responseCount[k]);
        votesHere+=(1-mixtureEvidence)*float2(rimBias[k]/256.,rimCount[k]);
        responseSum[uint2(k%128,k/128)]=votesHere/256.;
    }
}
float3 hiddenReceiver(float3 pre,bool sky) {
    float3 value=pre;
    [unroll] for(int i=0;i<3;++i) {
        int row=(sky?3:0)+i;
        float at=saturate(pre[i])*127;
        int lo=min(126,int(at));
        float2 evidence=lerp(responseTable.Load(int3(lo,row,0)),responseTable.Load(int3(lo+1,row,0)),at-lo);
        // Do not extrapolate an unsupported colour. Fade to the input
        // prior in very sparse bins rather than amplifying one outlier.
        value[i]+=evidence.x/max(4.,evidence.y);
    }
    return saturate(value);
}
// The original soft-particle input is axial distance divided by the
// game's far distance. Reconstruct it from this eye after opaque recovery.
[numthreads(16,16,1)]
void linearEyeDepth(uint3 id:SV_DispatchThreadID) {
    if(any(id.xy>=targetSize)) return;
    float d=nativeDepth.Load(int3(id.xy,0));
    float slope=dot(float2(id.xy)+.5,axisZ.xy)+axisZ.z;
    effectZ[id.xy]=d>0 ? saturate((.08*slope/d+axisZ.w)/zFar) : 1;
}
float3 encodeRGB(float3 c) {
    return lerp(c*12.92,1.055*pow(max(c,0),1.0/2.4)-.055,step(.0031308,c));
}
// The sky is kept in the colours the player saw (live switch finished-sky).
// The scene's curve fits its colours badly, and in every scene differently: by
// night hardly any sky is among its samples, by day it is made flatter than
// the game's by a changing factor to stay reversible. Taken off with one curve and laid on with the next, all remembered
// sky changed with every scene. Now what the picture shows of the sky enters
// its memory and its estimates finished, and what they give is prepared so
// that this scene's own curve ends in exactly that colour. Without a curve
// bound here nothing is changed.
float3 fromEncoded(float3 c) {
    return lerp(c/12.92,pow(max((c+.055)/1.055,0),2.4),step(.04045,c));
}
static float3 skyCurve[7];
static bool skyCurved=false;
void loadSkyCurve() {
    skyCurved=curve.Load(int3(0,0,0)).a>0;
    [unroll] for(int i=0;i<7;++i) skyCurve[i]=curve.Load(int3(i,0,0)).rgb;
}
float3 skyDelta(float3 c) {
    float3 y=c-.4;
    return skyCurve[6]+y.r*(skyCurve[0]+y.r*skyCurve[3])+y.g*(skyCurve[1]+y.g*skyCurve[4])+y.b*(skyCurve[2]+y.b*skyCurve[5]);
}
float3 skyShown(float3 c) {
    [branch] if(skyCurved) {
        float3 e=encodeRGB(saturate(c));
        c=fromEncoded(saturate(e+skyDelta(e)));
    }
    return c;
}
float3 skyScene(float3 c) {
    [branch] if(skyCurved) {
        float3 e=encodeRGB(saturate(c)),x=e;
        // The slope of the curve is at most .6: a sixtieth of the first error is left.
        [loop] for(int i=0;i<8;++i) x=saturate(e-skyDelta(x));
        c=fromEncoded(x);
    }
    return c;
}
// Represent a measured colour operation as light + incident * (1-opacity).
// Choose the smallest attenuation that leaves every light channel positive.
// The identity is exactly zero. This lets a replayed eye keep its own RGB
// underneath the effect, even if its view through a layer has changed.
float4 operation(float3 from,float3 to) {
    float3 incident=linearColor(from), transmitted=linearColor(to);
    float3 loss=(incident-transmitted)/max(.00001,incident);
    float opacity=saturate(max(loss.r,max(loss.g,loss.b)));
    return float4(encodeRGB(max(0,transmitted-incident*(1-opacity))),opacity);
}
float spread(float3 v) {return max(v.r,max(v.g,v.b))-min(v.r,min(v.g,v.b));}
// A silhouette drawn outside a selected mesh changes the colour of a
// *background* texel. Its opaque depth belongs to the road or sky. Look for
// the paired signals of an illuminated interior and a thin chromatic rim.
// Subtract the local display change on the far side so exposure, tint and
// bloom can stay with the receiver. A depth jump alone proves nothing.
bool rimOwner(int2 p,float z,float3 change,out float owner,out float3 ambient) {
    owner=z;
    ambient=0;
    [branch] if(!(z>.08) || spread(change)<.085) return false;
    // Establish the local foreground independently of the background
    // estimate. With thin or concave features the diametrically opposite
    // texel is often a different part of the same highlighted silhouette.
    float best=0, enclosed=0;
    float3 highlight=0;
    float continuation=0,fartherContinuation=0;
    int2 size=int2(sourceSize);
    bool signedChange=any(change<-.025) && any(change>.035);
    // A post-process outline may brighten every channel (e.g. against
    // dark ground). At a concave edge the fine gap can contain nothing
    // but other fragments of the same contour. Test for continuation of
    // its chromatic residual independently of the sign of the change.
    float3 grade=displayDelta(afterSurface.Load(int3(p,0)).rgb);
    float3 excess=change-grade;
    bool strongRim=spread(excess)>.15 && any(excess>.16);
    [unroll] for(int k=0;k<9;++k) {
        if(k==4) continue;
        int2 dir=int2(k%3,k/3)-1;
        int2 front=p+dir;
        if(any(front<0)||any(front>=size)) continue;
        float nearZ=sourceDepth.Load(int3(front,0))*zFar;
        if(strongRim && nearZ>.95*z) {
            float3 next=afterSurface.Load(int3(front,0)).rgb;
            float3 adjacent=surfaceDisplay(front,next)-next-displayDelta(next);
            if(dot(adjacent,excess)>.65*dot(excess,excess) && spread(adjacent-excess)<.09) {
                if(nearZ<1.05*z) continuation++;
                else fartherContinuation++;
            }
        }
        if(!(nearZ>.08 && nearZ<.985*z)) continue;
        float3 interior=localChange(front);
        if(any(interior<-.012) || !any(interior>.014)) continue;
        float score=dot(interior,float3(.333,.333,.333))/(1+dot(dir,dir));
        if(score>best) {owner=nearZ;highlight=interior;best=score;}
        // Across a gap in the mesh there may be no nearby background
        // sample. Require a highlighted surface on both sides.
        int2 opposite=p-dir;
        if((!signedChange && !strongRim) || any(opposite<0) || any(opposite>=size)) continue;
        float oppositeZ=sourceDepth.Load(int3(opposite,0))*zFar;
        if(abs(oppositeZ-nearZ)<.015*nearZ && all(interior>=0)) {
            float3 other=localChange(opposite);
            if(all(other>=0) && any(other>.014)) enclosed=.5*(nearZ+oppositeZ);
        }
    }
    [branch] if(best==0) return false;
    // Estimate the local grade on a depth-consistent ring outside the
    // one-pixel outline. Ignore continuations of the line and require
    // evidence of a light gain over the ambient response.
    float3 sum=0;
    float count=0, support=0;
    [unroll] for(int j=0;j<9;++j) {
        if(j==4) continue;
        int2 back=p+3*(int2(j%3,j/3)-1);
        if(any(back<0)||any(back>=size)) continue;
        float farZ=sourceDepth.Load(int3(back,0))*zFar;
        if(abs(farZ-z)>=.04*z) continue;
        float3 surround=localChange(back);
        float3 rim=change-surround;
        // The ring can land back on the contour. Such a fragment
        // supplies no independent measurement of the local grade.
        if(strongRim && fartherContinuation>=2 && spread(rim)<.09 && all(abs(rim)<.10)) continue;
        count+=1;
        if(spread(rim)<.09 || !any(rim>.035)) continue;
        // Grading varies with the material. A cool background may gain
        // more blue than the highlighted foreground. Check for channel
        // loss on the interior itself, and for a net light gain over
        // the surround. A broad grade alone cannot supply a thin rim.
        if(dot(highlight-surround,float3(.333,.333,.333))<=.004) continue;
        sum+=surround;
        support+=1;
    }
    if(support>0 && (support*2>=count || signedChange)) {
        ambient=sum/support;
        return true;
    }
    // The contour is drawn in screen space. A single intermediate
    // depth sample can interrupt the background along it. Require two
    // corroborating fragments when crossing that discontinuity.
    if(strongRim && (continuation>0 || fartherContinuation>=2) && (enclosed>0 || support>0 || count==0)) {
        // Neighboring contour pixels cannot estimate the background
        // grade. Use the scene fit, preserving the original surface.
        ambient=grade;
        return true;
    }
    if(enclosed==0) return false;
    if(!signedChange) return false;
    owner=enclosed;
    return true;
}
)hlsl"
#include "OpticalHalo.hlsli"
R"hlsl(
// The measured transparent pass and the pre/post colours have the same
// projection and sequence. Never manufacture a distance from the avatar,
// a neighbouring opaque edge or a sky sample.
[numthreads(16,16,1)]
void separateSurface(uint3 id:SV_DispatchThreadID) {
    if(any(id.xy>=sourceSize)) return;
    int2 p=id.xy;
    float3 pre=markedSurface(p);
    float3 post=afterSurface.Load(int3(p,0)).rgb;
    float opaqueZ=sourceDepth.Load(int3(p,0));
    float3 finished=surfaceDisplay(p,post);
    bool sky=farSample(opaqueZ);
    float4 layer=0;
    float depthOut=1;
    float stored=(flags&1u)!=0 ? surfaceCoverage.Load(int3(p,0)) : 1;
    float raw=stored*axisY.w;
    bool covered=stored>0 && stored<1 && raw<=1;
    float measured=covered && raw<1 ? axisZ.w/(raw-axisX.w) : 0;
    float solid=opaqueZ*zFar;
    bool native=(flags&2u)!=0 && covered && stored==nativeCoverage.Load(int3(p,0));
    // The distance margin is for assigning an unknown colour delta to a
    // free-standing surface. Applying it to a native pane on a support
    // bakes the pane into the support before the late pass draws it again.
    // Compare in forward clip depth, allowing the round trip through the
    // game's linear depth and the two nearest D32 steps below 1.0.
    float clipZ=axisX.w+axisZ.w/max(.08,solid);
    bool front=measured>.08 && measured<zFar && solid>.08 &&
        (native ? raw<=clipZ+1.1920929e-7 : measured+max(.015,.001*solid)<solid);
    bool changed=any(abs(pre-post)>.5/255.0);
    // A scene-reading solid (e.g. a displaced water surface) can be drawn
    // after the game exported its opaque depth. The after image contains
    // refraction and reflection, but that depth still hits the riverbed.
    // Use only linked, rerendered coverage on the original optical axis.
    // No assumptions about elevation, colour, screen region or object type.
    float readerZ=(flags&4u)!=0 ? readers.Load(int3(p,0)) : 0;
    bool transmitted=readerZ>0 && readerZ<=1 && solid>.08 &&
        readerZ*min(solid,zFar)>=.08-2.e-6;
    // Depending on pass order the painted backdrop can arrive between
    // these two samples. It has a real far-plane depth, distinct from a
    // cleared coverage target. The material GS leaves directional
    // triangles in this channel to avoid blending them again on the
    // graded background. Never accept an unknown or finite-depth layer.
    float farClip=axisX.w+axisZ.w/zFar;
    bool directional=(flags&8u)!=0 && raw>=1.-axisY.z;
    bool backdrop=sky && covered &&
        (directional || (!native && abs(raw-farClip)<=1.1920929e-7 && !front));
    bool split=changed && !backdrop && (sky || front);
    // Only the incident colour belongs to the receiver. The native
    // effect will get its grade from the fully composed eye. If we have
    // to reconstruct a layer, its residual belongs at the layer depth.
    float3 receiverRGB=pre;
    bool verified=false;
    [branch] if(split || transmitted) receiverRGB=hiddenReceiver(pre,sky);
    // Keep a pane in front of a scene reader in the native late pass.
    // An unlinked colour delta includes the underlying refraction and
    // cannot safely be copied to either the front pane or the bottom.
    [branch] if(!transmitted && (!split || (front && !native))) {
        float3 scene=undoDisplay(post,finished);
        if(split) {
            layer=operation(receiverRGB,scene);
            depthOut=1-.08/measured;
        } else {
            receiverRGB=scene;
            float owner;
            float3 ambient;
            float unmix=0;
            float confidence=responseTable.Load(int3(0,6,0)).x;
            bool4 different;
            [branch] if(confidence>0 && !changed && edgeMagnitude(scene-post)>2./255 &&
                        acrossDepth(p,opaqueZ,different)) {
                float3 receiver=hiddenReceiver(post,sky);
                float3 deviation=scene-receiver;
                unmix=confidence*axialMixture(p,different,post,deviation)*
                      smoothstep(2./255,6./255,edgeMagnitude(deviation));
                receiverRGB=lerp(scene,receiver,unmix);
                verified=unmix>=.96;
            } else if(confidence>=.96 && !changed && edgeMagnitude(scene-post)<1.75/255) {
                verified=true;
            }
            [branch] if(unmix<=0 && rimOwner(p,solid,finished-post,owner,ambient)) {
                receiverRGB=undoDisplay(post,saturate(post+ambient));
                layer=operation(receiverRGB,scene);
                depthOut=1-.08/owner;
            } else [branch] if(unmix<=0 && (flags&64u)!=0 && !changed && !sky && solid>.08 && solid<zFar) {
                float share=haloOwner(p,solid,owner);
                [branch] if(share>0 && owner>.08 && owner<solid) {
                    // Only lift light in excess of the colour response of
                    // an equivalent unoccluded surface. Never lift a shadow,
                    // erase an outline or attenuate the new background.
                    float3 excess=max(0,scene-hiddenReceiver(pre,false));
                    float gain=.55*dot(excess,float3(1,1,1)/3)+.45*min(excess.r,min(excess.g,excess.b));
                    // The diffuse tail often contributes fewer than eight
                    // display levels. Keep a two-code noise floor and let
                    // depth support bound the amount that can move.
                    float lift=share*smoothstep(2./255,8./255,gain);
                    [branch] if(lift>0) {
                        receiverRGB=scene-excess*lift;
                        layer=float4(encodeRGB(max(0,linearColor(scene)-linearColor(receiverRGB))),0);
                        depthOut=1-.08/owner;
                    }
                }
            }
        }
    }
    // One code below opaque is a private confidence tag, consumed
    // during reference construction only on signed, separated inputs.
    opaqueResult[p]=float4(receiverRGB,verified?254./255:1);
    effectResult[p]=layer;
    effectZ[p]=depthOut;
}
)hlsl"
R"hlsl(
// Only this eye's own composited colour can enter the display function.
// There is no desktop UV, camera, source depth or screen-space mask here.
float4 finishEye(float4 pixel:SV_Position):SV_Target {
    float3 color;
    [branch] if((flags&1u)!=0) {
        // Interpolate in linear light and preserve exact texel centres.
        // A mild cubic weight keeps thin edges crisp without overshoot.
        float2 pos=pixel.xy*sourceSize/targetSize-.5;
        float2 a=frac(pos);
        float2 uv=(floor(pos)+.5+lerp(a,a*a*(3.-2.*a),.38))/sourceSize;
        color=eyeMaterial.SampleLevel(skyLinear,uv,0).rgb;
    } else color=eyeMaterial.Load(int3(int2(pixel.xy),0)).rgb;
    if((flags&2u)!=0)return float4(color,1);
    float3 c=encodeRGB(saturate(color));
    // The display curve is fitted to encoded colours. For a single
    // unfiltered sRGB texel the code is known exactly, even on devices
    // whose sRGB decode and encode do not quite invert one another.
    // Preserve fractional codes from filtering and float sources.
    if((flags&4u)!=0) c=round(255*c)*(1./255.);
    float3 mapped=saturate(c+displayDelta(c));
    [branch] if((flags&16u)!=0) {
        float gain=opticalGain.Load(int3(0,0,0)).x;
        [branch] if(gain>0)mapped=saturate(mapped+scattered(pixel.xy/targetSize,gain));
    }
    // Round only at an actual 8-bit display boundary. Otherwise two
    // different approximations can move a steady sky across two codes.
    if((flags&8u)!=0) mapped=round(255*mapped)*(1./255.);
    return float4(linearColor(mapped)+max(0,color-1),1);
}
)hlsl"
R"hlsl(
// Assign a source pixel to an eye pixel without needing a matching mesh,
// material or object ID. Never connect edges across a depth discontinuity.
RWTexture2D<uint> candidates:register(u0);
Texture2D<uint> winners:register(t4);
Texture2D<float> opaqueDepth:register(t5);
)hlsl"
#include "Specular.hlsli"
#include "Wedge.hlsli"
#include "GoldRay.hlsli"
R"hlsl(
// RGB and a time label for each direction in a 3 x 2 cube atlas.
// The game gives us a painted sky in its finished image, not a cube SRV.
// Rotate that observation into world space only where depth confirms sky.
Texture2D<uint> skyMap:register(t6);
Texture2D<float> effectMask:register(t7);
// The RGB target is collected after particles. Its ordinary scene depth
// is still that of the ground or wall behind them. Never project a second
// copy of an independently measured particle onto that opaque surface.
bool coveredByEffect(int2 p,float background) {
    if((flags&128u)==0 || axisZ.w>=0) return false;
    float d=effectMask.Load(int3(p,0));
    if(!(d>0 && d<1 && d<axisY.w)) return false;
    float z=axisZ.w/(d-axisY.w);
    float surface=background*zFar;
    return z>=.08 && z<zFar && (background>=.998 || z<=surface+max(.035,.004*surface));
}
RWBuffer<uint> skyStats:register(u1);
static const uint faceSize=1024;
// Each entry names the origin of a 32 x 32 block in the original atlas.
// Bit 31 means only retained observations and expiry are possible.
cbuffer SkyBlocks:register(b4) { uint4 skyBlocks[1536]; }
uint skyBlock(uint i) { return skyBlocks[i>>2][i&3]; }
// Labels 1 to 120 count 100 ms, for the fades of a fresh observation.
// Before they wrap paintSky moves them to 121 to 255, which name the
// nearest step of 2 s. The age itself never moves in steps, or tiles
// visited a moment apart would look like different observations.
static const uint SKY_LIFE=2400;
// How far the older and the younger sky of one neighbourhood must differ in
// brightness, as a share of it, before their join is softened at all, and
// fully. Clouds alone reach about .13 in a footprint of 1.4 to 2.8 degrees.
static const float SKY_Q0=.10,SKY_Q1=.30;
uint skyAge(uint label) {
    uint tick=uint(axisX.w);
    return label<=120 ? (tick+121-label)%120 : (tick+5120-20*label)%2700;
}
// Day, night and weather go on where nobody looks. The directions seen
// again tell how far the sky has changed since each 2 s step.
cbuffer SkyChange:register(b5) { float4 skyGain[135]; }
float3 skyColor(uint v) {
    float3 c=float3(v&255u,(v>>8)&255u,(v>>16)&255u)/255.;
    uint label=v>>24;
    return label>120 ? saturate(c*skyGain[label-121].rgb) : c;
}
uint keepSky(uint v,out bool aged) {
    aged=false;
    uint label=v>>24;
    if(label==0) return 0;
    uint age=skyAge(label);
    if(age>=SKY_LIFE) return 0;
    if(label<=120 && age>=90) {
        label=121+(uint(axisX.w)+5410-age)/20%135;
        v=(v&0xffffffu)|(label<<24);
    }
    aged=label>120 && age>=100;
    return v;
}
RWTexture2D<uint> skyAnchor:register(u2);
uint2 blockCorner(uint t) { return uint2(t&65535u,(t>>16)&32767u); }
bool clearSky(int2 p) {
    if(any(p<0) || any(p>=int2(sourceSize))) return false;
    if(!farSample(sourceDepth.Load(int3(p,0)))) return false;
    if((flags&128u)!=0 && effectMask.Load(int3(p,0))<1) return false;
    return true;
}
[numthreads(16,16,1)]
void paintSky(uint3 tid:SV_DispatchThreadID) {
    uint command=(flags&131072u)!=0 ? skyBlock(tid.z) : 0u;
    uint2 pixel=blockCorner(command)+tid.xy;
    uint old=candidates[pixel];
    bool aged,compare=false;
    uint kept=keepSky(old,aged);
    if(kept!=old) candidates[pixel]=kept;
    bool measure=((pixel.x|pixel.y)&15u)==0;
    // A sparse copy that is replaced only every 10 s. Its steps are large
    // enough to measure, also when one part of the sky is always in view.
    uint anchor=0;
    [branch] if(measure) {
        uint before=skyAnchor[pixel/16];
        anchor=keepSky(before,compare);
        if(anchor!=before) skyAnchor[pixel/16]=anchor;
        if(kept) InterlockedAdd(skyStats[3],1);
    }
    if(command&0x80000000u) return;
    float2 a=(float2(pixel%faceSize)+.5)*(2.0/faceSize)-1;
    uint axis=pixel.x/faceSize;
    float signAxis=pixel.y<faceSize?1:-1;
    float3 d=axis==0?float3(signAxis,a.x,a.y):
             axis==1?float3(a.x,signAxis,a.y):float3(a,signAxis);
    float3 local=float3(dot(d,axisX.xyz),dot(d,axisY.xyz),dot(d,axisZ.xyz));
    if(local.z<=0 || any(abs(local.xy)>=local.z*lens)) return;
    float2 uv=.5+float2(.5,-.5)*local.xy/(local.z*lens);
    int2 p=int2(uv*sourceSize);
    if(measure) InterlockedAdd(skyStats[0],1);
    if(!clearSky(p) || !clearSky(p+int2(2,0)) || !clearSky(p-int2(2,0)) ||
       !clearSky(p+int2(0,2)) || !clearSky(p-int2(0,2))) return;
    float3 c=world.Load(int3(p,0)).rgb;
    if(!all(isfinite(c))) return;
    if(measure) {
        InterlockedAdd(skyStats[1],1);
        int2 other=p+int2(14,0); // whether the sky has detail here: the same with or without the curve
        if(clearSky(other) && any(abs(c-world.Load(int3(other,0)).rgb)>.0157))
            InterlockedAdd(skyStats[2],1);
    }
    loadSkyCurve();
    [branch] if(skyCurved) c=saturate(c+skyDelta(saturate(c)));
    uint3 rgb=uint3(round(255*saturate(c)));
    uint label=(1+uint(axisX.w)%120)<<24;
    uint fresh=rgb.r|(rgb.g<<8)|(rgb.b<<16)|label;
    // One sky, kept by direction. A game picture enters it at full strength
    // in its middle only, and less and less towards its four edges. So no
    // picture leaves an edge behind, however much brighter, darker or
    // differently clouded it is than the last. Turns are mostly sideways:
    // over the last twenty degrees there, three pictures of a quick turn
    // share every direction and what differs between them evens out.
    // At rest even the outermost rim follows the picture within seconds.
    float2 margin=(local.z*lens-abs(local.xy))*rsqrt(1+lens*lens)*rsqrt(dot(local,local));
    float share=max(.08,smoothstep(0,.34,margin.x)*smoothstep(0,.14,margin.y));
    uint blended=fresh;
    // Only pictures of the same turn are mixed. What the camera left more
    // than a second ago is another sky by now: mixed in, a second sweep
    // would keep a streak of it along its upper and lower border, under a
    // fresh label. It is replaced at once, and the eye joins the picture
    // to older sky by their ages.
    [branch] if(kept && share<1) share=lerp(share,1,smoothstep(8,20,float(skyAge(kept>>24))));
    [branch] if(kept && share<1) {
        uint3 mixed=uint3(round(255*lerp(skyColor(kept),saturate(c),share)));
        blended=mixed.r|(mixed.g<<8)|(mixed.b<<16)|label;
    }
    candidates[pixel]=blended;
    if(measure && (anchor==0 || compare)) skyAnchor[pixel/16]=fresh;
    if(measure && compare) {
        uint3 then=uint3(round(255*skyColor(anchor)));
        [unroll] for(int i=0;i<3;++i) {
            InterlockedAdd(skyStats[4+i],then[i]);
            InterlockedAdd(skyStats[7+i],rgb[i]);
        }
        InterlockedAdd(skyStats[10],skyAge(anchor>>24));
        InterlockedAdd(skyStats[11],1);
    }
}
)hlsl"
R"hlsl(
// Convert the six packed sky faces to the D3D cube convention. Store
// *sums* of linear colour and valid area. An occluded direction has
// zero weight, never black radiance. Hardware mip generation filters
// both quantities identically. No inferred sky enters the history.
RWTexture2DArray<float4> skyBase:register(u0);
TextureCube<float4> radiance:register(t19);
RWTexture2DArray<float4> timeBase:register(u6);
TextureCube<float4> skyTime:register(t26);
// Sine of the angle to the nearest edge of the game picture, inside positive.
float apertureMargin(float3 local) {
    float2 margin=(local.z*lens-abs(local.xy))*rsqrt(1+lens*lens);
    return min(margin.x,margin.y)*rsqrt(dot(local,local));
}
float measuredAperture(float3 local) {return smoothstep(0,.07,apertureMargin(local));}
float skySupport(uint v,float exposed) {
    float age=skyAge(v>>24);
    // A direction inside the game picture that something hides from the
    // game camera now: its memory is dropped within 1.6 s, as before, or
    // kept for 20 to 60 s (live switch forget-hidden-sky off, SkyEdge.h).
    float hidden=(flags&4194304u)!=0?smoothstep(200.,600.,age):smoothstep(1.,16.,age);
    // The last 40 s fade into the estimate instead of vanishing at once.
    return (1-exposed*hidden)*(1-smoothstep(SKY_LIFE-400.,SKY_LIFE,age));
}
[numthreads(8,8,1)]
void reduceSky(uint3 id:SV_DispatchThreadID) {
    uint f=id.z;
    uint2 from,origin;
    if(flags&131072u) {
        origin=blockCorner(skyBlock(id.z))+4*id.xy;
        f=(origin.x/faceSize)*2+origin.y/faceSize;
        from=(origin%faceSize)/4;
        // Invert the dense cube mapping. Keep the sixteen additions
        // for every texel in exactly the same order as the full pass.
        uint2 rev=faceSize/4-1-from;
        uint2 p=f==0?rev.yx:f==1?uint2(from.y,rev.x):
                f==2?from:f==3 || f==4?uint2(from.x,rev.y):rev;
        id=uint3(p,f);
    } else {
        uint2 p=id.xy;
        uint2 rev=faceSize/4-1-p;
        from=f==0?rev.yx:f==1?uint2(rev.y,p.x):
             f==2?p:f==3 || f==4?uint2(p.x,rev.y):rev;
        origin=uint2(f/2,f%2)*faceSize+4*from;
    }
    // A sky direction outside the current lens should stay stable as
    // the player turns. Only decorrelate observations now hidden within
    // that lens. Use angular distance to avoid a rectangular transition.
    float2 uv=(float2(from)+.5)*(8./faceSize)-1;
    float signAxis=(f&1)?-1:1;
    float3 dir=f<2?float3(signAxis,uv):f<4?float3(uv.x,signAxis,uv.y):float3(uv,signAxis);
    float3 local=float3(dot(dir,axisX.xyz),dot(dir,axisY.xyz),dot(dir,axisZ.xyz));
    float exposed=measuredAperture(local);
    float4 sum=0;
    float4 moments=0;
    [unroll] for(uint i=0;i<16;i++) {
        uint v=skyMap.Load(int3(origin+uint2(i%4,i/4),0));
        if(v>>24) {
            // The same ray sampled through different silhouettes can
            // legitimately change colour as clouds move. Do not treat
            // an old observation as full support for local detail.
            float support=skySupport(v,exposed);
            // Ticks are modular and a ray may cross a wrap while retained.
            // Logarithmic age distinguishes adjacent fresh captures without
            // over-weighting a sparse, much older part of the hemisphere.
            // Counted from the middle of the range the squares stay small.
            // Otherwise their rounding alone looks like a mixture of ages.
            // Never exactly zero, which stands for a device without ages.
            float age=log2(1.+float(skyAge(v>>24)))-6.03;
            // With the brightness, so that a neighbourhood can tell how far
            // its older and its younger part differ (angularSky).
            float3 seen=linearColor(skyColor(v));
            float light=dot(seen,float3(.2126,.7152,.0722));
            moments+=support*float4(age,age*age,age*light,light*light);
            sum+=float4(seen,1)*support;
        }
    }
    skyBase[id]=sum/16;
    timeBase[id]=moments/16;
}
float4 observedSky(float3 d,out float2 at,out int2 face) {
    float3 m=abs(d);
    uint axis=(m.x>=m.y && m.x>=m.z)?0:m.y>=m.z?1:2;
    float2 a=axis==0?d.yz:axis==1?d.xz:d.xy;
    at=(.5+.5*a/m[axis])*faceSize-.5;
    int2 base=int2(floor(at));
    float2 f=frac(at);
    face=int2(axis,d[axis]<0?1:0)*faceSize;
    float3 local=float3(dot(d,axisX.xyz),dot(d,axisY.xyz),dot(d,axisZ.xyz));
    float exposure=(flags&2048u)!=0?measuredAperture(local):0;
    float3 sum=0;float weight=0;
    [unroll] for(int i=0;i<4;++i) {
        int2 u=int2(i&1,i>>1);
        uint v=skyMap.Load(int3(face+clamp(base+u,0,int(faceSize)-1),0));
        if((v>>24)==0) continue;
        float2 w=lerp(1-f,f,float2(u));
        float supported=w.x*w.y*skySupport(v,exposure);
        sum+=linearColor(skyColor(v))*supported;
        weight+=supported;
    }
    return float4(sum/max(weight,1e-6),weight);
}
)hlsl"
R"hlsl(
// Resolve a whole angular neighbourhood, including the directions the
// desktop didn't see. Refine only where the surrounding area supports
// that scale. This avoids tracing an old silhouette with a hard switch
// between a direct sky sample and a search for the nearest clear pixel.
float4 skyPerimeter(float2 uv,float cosine,float width);
)hlsl"
R"hlsl(
float4 sampleReceiver(float2 uv,float z,float2 dx,float2 dy,float2 dz,bool canRelight);
// An eye with no opaque fragment can see sky underneath a foreground
// edge. Trace the ray as a *line* in the source image. The first sample
// can be outside the old lens or on a surface behind the new eye, so
// neither is sufficient reason to reject the rest of the segment.
bool skyBehindEdge(float3 ray,float2 map) {
    if(ray.z>=-.0001) return false;
    float2 slope=ray.xy/-ray.z;
    float2 base=.5+map*slope;
    // Inside the desktop lens, the projection of the eye and infinity
    // bound the line. Keep the precise test on the distant half first.
    bool bounded=origin.z<=-.08 && inside(.5+map*origin.xy/max(-origin.z,.08));
    float z=bounded ? -2*origin.z : 0;
    if(z==0) {
        float depth=readZ(base);
        if(!(depth>0 && depth<.998)) return false;
        z=depth*zFar;
        if(!(z>=.08 && z+origin.z>.01)) return false;
    }
    float2 segment=map*(origin.xy+slope*origin.z)/z;
    float2 pixels=segment*sourceSize;
    if(dot(pixels,pixels)<1) return false;
    // The witness establishes visibility only. Always fetch colour by
    // direction, never from an offset sample on the line.
    [loop] for(int i=1;i<=8;++i) {
        int2 at=int2(floor((base+segment*(.125*i))*sourceSize));
        if(clearSky(at) && (clearSky(at+int2(1,0)) || clearSky(at+int2(0,1)))) return true;
    }
    if(!bounded) return false;
    // A nearer obstruction can cover every distant probe. Search a
    // narrow corridor along the complete epipolar line in this frame's
    // coverage field. Never sample the convergence point itself: a
    // single patch of sky there would open every ray in the image.
    const float2 cells=float2(BAND_WIDTH,APERTURE_ROWS);
    float2 span=2*segment;
    float2 reach=abs(span)*cells;
    float lengthCells=max(reach.x,reach.y);
    // Stop short of the eye by the full support radius of a cell
    // plus the bilinear filter. Zoom only changes the number of
    // samples, never the footprint of a measurement.
    float steps=clamp(ceil(lengthCells),1,32);
    [loop] for(uint k=0;k<steps;++k) {
        float t=(k+.5)/steps;
        if((1-t)*lengthCells<=1.5) break;
        float2 a=base+t*span;
        if(!inside(a)) continue;
        float row=clamp(a.y*APERTURE_ROWS,.5,APERTURE_ROWS-.5);
        float2 uv=float2(a.x,(APERTURE_ROW+row)/BAND_HEIGHT);
        if(skyBands.SampleLevel(skyLinear,uv,0).x>=.0625) return true;
    }
    return false;
}
float4 angularSky(float3 ray,bool currentSky,bool revealed) {
    float3 d=normalize(ray.x*axisX.xyz+ray.y*axisY.xyz-ray.z*axisZ.xyz);
    float4 tint=skyBands.Load(int3(0,3,0));
    float e=clamp(d.y*BAND_WIDTH-.5,0,BAND_WIDTH-1);
    float4 average=lerp(skyBands.Load(int3(int(e),20,0)),
                        skyBands.Load(int3(min(int(e)+1,BAND_WIDTH-1),20,0)),frac(e));
    float4 result=float4(average.a>0?average.rgb:tint.rgb,abs(tint.a)*smoothstep(0,.03,d.y));
    // Past the edge of the game picture the land lies below the horizon,
    // and right after a quick turn nothing of it is known. Under open sky
    // the colour of the horizon reaches all the way down: haze, never a
    // black hole. Open means sky along most of the horizon in the game
    // picture: a room keeps its dark, however wide its door.
    if(!inside(.5+float2(.5,-.5)*ray.xy/(max(-ray.z,.0001)*lens)) || ray.z>-.0001) {
        float open=smoothstep(.35,.65,skyBands.Load(int3(0,HORIZON_ROW,0)).x)*saturate(average.a);
        result.a=max(result.a,abs(tint.a)*max(smoothstep(-.21,-.16,d.y),open));
    }
    if(revealed || currentSky) result.a=max(abs(tint.a),average.a);
    // At an exposed horizon outside the aperture, a measured band
    // of sky at this elevation is a better background than the
    // empty eye target. Require current exterior evidence. This
    // fallback writes no geometry, depth or observed sky history.
    else if(tint.a>0 && (flags&262400u)!=0 && ray.z<-.0001) {
        float2 beyond=(abs(ray.xy)+ray.z*lens)*rsqrt(1+lens*lens);
        float outer=smoothstep(0,.045,max(beyond.x,beyond.y)*rsqrt(dot(ray,ray)));
        result.a=max(result.a,outer*average.a*smoothstep(-.12,-.035,d.y));
    }
    // Use the next larger footprint to choose how much detail can be
    // supported. A confidence computed at the missing sample itself
    // would carry an exact outline of the obstacle into the estimate.
    float4 local=radiance.SampleLevel(skyLinear,d,2);
    float4 area=radiance.SampleLevel(skyLinear,d,3);
    float4 neighbourhood=radiance.SampleLevel(skyLinear,d,4);
    float density=smoothstep(.58,.91,neighbourhood.a);
    // Where the capture surrounds the ray, even narrow clearings hold
    // useful neighbourhoods. Outside its lens keep a larger guard band
    // so a remembered cloud cannot spill across an unobserved direction.
    float enclosed=measuredAperture(float3(ray.xy,-ray.z));
    // A remembered piece of sky must never end in a line. Its detail fades
    // out over the last degrees before what nobody has seen, and over the
    // seconds after the game camera left it: the clouds move on, and two
    // pieces of different times meet. Beyond that only soft sky is drawn,
    // in which neither their edges nor their brightness can form a patch.
    float4 wide=radiance.SampleLevel(skyLinear,d,5);
    float retained=0,wideVariance=0,sharp=lerp(smoothstep(.55,.97,wide.a),1,enclosed);
    // A wide mean of a small, bright source is a luminous square the
    // size of a cube texel. The fraction of the local second moment lost
    // to averaging tells us where a coarse estimate is unsuitable. Keep
    // the original observation there only with dense angular support.
    [branch] if(wide.a>.05) {
        float4 m=skyTime.SampleLevel(skyLinear,d,5)/wide.a;
        wideVariance=max(0,m.y-m.x*m.x);
        float light=dot(wide.rgb/wide.a,float3(.2126,.7152,.0722));
        float loss=saturate((m.w-light*light)/max(m.w,1e-5));
        retained=smoothstep(.55,.82,loss)*smoothstep(.74,.98,neighbourhood.a)*smoothstep(.4,.78,wide.a);
        if(m.y>0) {
            sharp*=lerp(1-smoothstep(-2.57,-.86,m.x),1,(flags&4194304u)!=0?enclosed:0);
            sharp=lerp(sharp,1,retained);
        }
    }
    // The game picture itself is such a piece. Clouds that cross its edge
    // would be cut off there in a straight line, against soft sky nobody
    // has seen or against a memory of another time. Towards that edge, on
    // both sides of it, the sky loses its detail scale by scale: the six
    // degree level over six degrees, everything finer over eleven. Only
    // the levels of eleven degrees and more cross the edge, and they are
    // the same on both sides. Not so where the sky seven degrees beyond
    // the edge is known and as fresh as the picture: while the camera
    // turns, what it has just left joins the picture without loss.
    // Behind the live switch sharp-sky-edge (SkyEdge.h), not the default.
    float join=1,join4=1;
    float3 inPicture=float3(ray.xy,-ray.z);
    [branch] if((flags&2097152u)!=0 && inPicture.z>0) {
        // Sines of the angles to the side edges and to the upper and lower
        // edge, inside positive.
        float2 gap=(inPicture.z*lens-abs(inPicture.xy))*rsqrt(1+lens*lens)*rsqrt(dot(inPicture,inPicture));
        [branch] if(min(gap.x,gap.y)>-.19 && min(gap.x,gap.y)<.19) {
            [unroll] for(int i=0;i<2;++i) {
                float near=abs(gap[i]),along=gap[1-i];
                [branch] if(near<.19 && along>-.19) {
                    float3 past=inPicture;
                    past[i]=(inPicture[i]<0?-1.3:1.3)*inPicture.z*lens[i];
                    float3 beyond=normalize(past.x*axisX.xyz+past.y*axisY.xyz+past.z*axisZ.xyz);
                    float4 outside=radiance.SampleLevel(skyLinear,beyond,5);
                    float alike=smoothstep(.55,.97,outside.a);
                    [branch] if(outside.a>.05) {
                        float2 m=skyTime.SampleLevel(skyLinear,beyond,5).xy/outside.a;
                        if(m.y>0) alike*=1-smoothstep(-2.57,-.86,m.x);
                    }
                    // Past the corner the edge ends, and its fade with it.
                    alike=max(alike,smoothstep(0,.19,-along));
                    join*=lerp(smoothstep(.03,.19,near),1,alike);
                    join4*=lerp(smoothstep(0,.10,near),1,alike);
                }
            }
        }
    }
    // Retain the colour already resolved at the seam's angular scale.
    // A footprint on the edge of the entire observed sky may contain
    // only a corner of cloud. The age filter may soften detail into
    // this estimate, but it must never uncover that corner as a solid
    // stripe just because the next older sample came into view.
    float3 seam=neighbourhood.rgb/max(neighbourhood.a,1e-6);
    if(neighbourhood.a<.999 || area.a<.999 || local.a<.999 || sharp<.999 || join<.999) {
        // The source lens is rectangular. Resolve the low frequencies
        // on an equal-area disk above the world horizon so clouds need
        // not end at one of its four edges or at a foreground occluder.
        if(d.y>0) {
            float2 at=.5+.5*d.xz*rsqrt(1+d.y);
            float row=clamp(at.y*BAND_WIDTH,.5,BAND_WIDTH-.5);
            float4 sky=skyBands.SampleLevel(skyLinear,float2(at.x,(row+24)/BAND_HEIGHT),0);
            float blend=sky.w*smoothstep(0,.16,d.y);
            result=lerp(result,float4(sky.rgb/max(sky.w,1e-6),1),blend);
        }
        float4 broad=radiance.SampleLevel(skyLinear,d,6);
        float4 coarse=wide+.4*broad;
        float w=smoothstep(.37,.91,wide.a)*smoothstep(.3,.91,broad.a);
        result=lerp(result,float4(coarse.rgb/max(coarse.a,1e-6),1),w);
        w=join4*smoothstep(.07,lerp(.48,.33,enclosed),neighbourhood.a)*smoothstep(.17,lerp(.95,.67,enclosed),wide.a);
        result=lerp(result,float4(neighbourhood.rgb/max(neighbourhood.a,1e-6),1),w);
        seam=result.rgb;
        w=join*sharp*smoothstep(.02,lerp(.50,.24,enclosed),area.a)*smoothstep(.14,lerp(.95,.54,enclosed),neighbourhood.a);
        result=lerp(result,float4(area.rgb/max(area.a,1e-6),1),w);
    }
    float weight=join*sharp*smoothstep(.10,lerp(.89,.50,enclosed),local.a)*smoothstep(.28,lerp(.93,.62,enclosed),area.a);
    result=lerp(result,float4(local.rgb/max(local.a,1e-6),1),weight);
    // How much of this pixel is the game picture itself.
    float direct=currentSky?enclosed:0,shown=0;
    if(local.a>.75) {
        float4 detail=radiance.SampleLevel(skyLinear,d,0);
        float blend=sharp*smoothstep(.75,.98,local.a)*smoothstep(.6,lerp(.94,.80,enclosed),area.a);
        float2 at;int2 face;
        // In a clear, current opening the source has more detail
        // than a cube texel. Keep the original filtered stars and fine
        // cloud edges. A reflected ray has no direct world image bound.
        float4 raw=0;
        if(direct<1) raw=observedSky(d,at,face);
        [branch] if(direct>0) {
            float2 uv=.5+float2(.5,-.5)*ray.xy/(-ray.z*lens);
            float4 current=sampleReceiver(uv,0,0,0,0,false);
            current.rgb=skyShown(current.rgb);
            raw=lerp(raw,current,direct);
        }
        float3 fine=lerp(detail.rgb/max(detail.a,1e-6),raw.rgb,
                         density*smoothstep(.92,1,local.a)*raw.a);
        float known=blend*smoothstep(.65,.99,detail.a);
        result.rgb=lerp(result.rgb,fine,known*join);
        shown=direct*known*density*smoothstep(.92,1,local.a)*raw.a;
    }
    // A coverage of one can be two different observations, with a hard
    // seam in the exact shape of the old occluder or lens. Use one time
    // distribution per angular footprint. Both eyes filter exactly the
    // same directions, independently of eye position and source UV.
    [branch] if(neighbourhood.a>.05) {
        float4 m=skyTime.SampleLevel(skyLinear,d,4)/neighbourhood.a;
        float spread=max(0,m.y-m.x*m.x);
        // The support is half precision. Allow for cancellation when
        // the entire neighbourhood is equally old.
        // Fresh sky always meets older sky at the border of the game
        // picture. Pictures enter the memory softly there, and the rim of
        // the picture itself must not be blurred or cut off along it.
        float rim=shown*shown*(1-smoothstep(.14,.24,apertureMargin(float3(ray.xy,-ray.z))));
)hlsl"
R"hlsl(
        // A single older corner of the footprint can raise the variance
        // by a unit within a tiny fraction of a sky texel. Normalise the
        // transition by the amount of age variation in the surrounding
        // footprint, so the angular width of the seam does not shrink
        // when the views are further apart in time. A real exposure
        // mismatch between older views still softens in the overlap.
        float range=(1-enclosed)*max(0,wideVariance-.15);
        float mixed=join4*(1-rim)*smoothstep(.019+.04*range,.095+.60*range,spread)
                    *smoothstep(.05,.55,neighbourhood.a);
        // With kept sky inside the game picture one of the two is the
        // picture itself, of no age. Mean and spread then tell the share
        // of the older one, and the two are mixed as their shares: most
        // where they meet, less and less to either side. A threshold on
        // the spread alone lays a flat band with hard borders along the
        // outline of whatever hides a part of the sky from the game camera.
        [branch] if((flags&4194304u)!=0) {
            float lead=max(0,m.x+6.03);
            float older=lead*lead/max(lead*lead+spread,1e-4);
            // Or as far as the two disagree (live switch soften-kept-sky
            // off): where kept and fresh sky are the same sky, any mixing is
            // itself the band. In a footprint that holds both, the ages and
            // the brightness vary together by exactly their difference.
            float soften=smoothstep(0,1,4*older*(1-older));
            if((flags&8388608u)!=0) soften=0;
            [branch] if((flags&8388608u)!=0 && mixed>0) {
                [unroll] for(int k=0;k<3;++k) {
                    float4 c=k==0?local:k==1?area:neighbourhood;
                    // Six degrees of cloud differ more from side to side.
                    float wider=k==2?2.5:1;
                    [branch] if(c.a>.05) {
                        float3 t=skyTime.SampleLevel(skyLinear,d,2+k).xyz/c.a;
                        float light=dot(c.rgb/c.a,float3(.2126,.7152,.0722));
                        float since=max(0,t.x+6.03),apart=max(0,t.y-t.x*t.x);
                        float differ=abs(t.z-t.x*light)*(1/max(since,.05)+since/max(apart,.01));
                        float part=since*since/max(since*since+apart,1e-4);
                        soften=max(soften,4*part*(1-part)*smoothstep(SKY_Q0*wider,SKY_Q1*wider,differ/max(light,.02)));
                    }
                }
            }
            mixed*=lerp(1,soften,enclosed);
        }
        // A seam is evidence for a blur only if the change in age also
        // predicts the change in brightness. A moving aperture across
        // stationary detail can produce a large age variance by itself.
        // Keep a real exposure step soft even beside bright detail.
        float light=dot(neighbourhood.rgb/neighbourhood.a,float3(.2126,.7152,.0722));
        float cov=m.z-m.x*light;
        float explained=cov*cov/max(1e-7,spread*max(0,m.w-light*light));
        mixed*=lerp(1,smoothstep(.12,.55,explained),retained);
        result.rgb=lerp(result.rgb,seam,mixed);
    }
    return result;
}
float4 paintedSky(float3 ray) {
    float3 d=ray.x*axisX.xyz+ray.y*axisY.xyz-ray.z*axisZ.xyz;
    float2 at;int2 face;
    float4 direct=observedSky(d,at,face);
    direct.a=direct.a>.20?1:0;
    if((flags&256u)==0 || normalize(d).y<.10) return direct;
    // Holes in the sky atlas have the shape of the objects which hid
    // those directions. A binary choice between cloud and flat tint
    // would project a second silhouette, even with perfect sky colour.
    // Estimate coverage and colour on a fixed angular grid. Never write
    // estimates back to the atlas. Preserve full detail in dense sky.
    const int stepSize=24;
    float2 cell=(at+.5)/stepSize-.5;
    float4 mean=0;
    [loop] for(int j=0;j<9;++j) {
        int2 knot=int2(round(cell))+int2(j%3-1,j/3-1);
        float2 t=abs(float2(knot)-cell);
        float2 w=lerp(.75-t*t,.5*(1.5-t)*(1.5-t),step(.5,t));
        [unroll] for(int k=0;k<4;k++) {
            int2 sampleAt=knot*stepSize+stepSize/4+int2(k&1,k>>1)*(stepSize/2);
            uint v=skyMap.Load(int3(face+clamp(sampleAt,0,int(faceSize)-1),0));
            if((v>>24)==0) continue;
            mean+=float4(skyColor(v),1)*(.25*w.x*w.y);
        }
    }
    float3 filtered=linearColor(mean.rgb/max(1e-6,mean.w));
    float3 colour=lerp(filtered,direct.rgb,direct.a*smoothstep(.77,.99,mean.w));
    return float4(colour,smoothstep(.09,.96,mean.w));
}
)hlsl"
R"hlsl(
float toMetres(float d) {
    return (flags&32u)!=0 ? worldUp.y/(d-worldUp.x) : d*zFar;
}
float3 sourceToEye(uint2 pixel,float z) {
    float2 slope=((float2(pixel)+.5)/sourceSize*float2(2,-2)+float2(-1,1))*lens;
    float3 r=float3(slope,-1)*z-origin;
    return r+2*cross(-q.xyz,cross(-q.xyz,r)+q.w*r);
}
// One source pixel as a small quad in the eye image. A neighbour on the
// same surface pulls the shared edge to the midpoint of the two centres,
// so a tilted surface stays closed however far its pixels move apart.
struct Footprint {
    float2 at,size;       // centre and the plain upright size, in eye pixels
    float2 right,left,down,up; // half steps, all along source +x or +y
    float w;
    float4 other;         // axial distance of the joined neighbours, or 0
};
bool eyePixel(uint2 p,float z,out float2 at,out float w) {
    float3 r=sourceToEye(p,z);
    w=-r.z;
    at=0;
    if(!(w>=.08 && isfinite(w))) return false;
    float2 uv=(r.xy/w-tangents.xz)/(tangents.yw-tangents.xz);
    at=float2(uv.x,1-uv.y)*targetSize;
    return true;
}
// Inverse distance is linear across a plane, similar depth is not enough:
// neighbouring twigs, leaves and blades are often centimetres apart. Join
// a gentle step, or a steep one that continues the slope beside it.
float inverseDepth(int2 p) {
    if(any(p<0) || any(p>=int2(sourceSize))) return 0;
    float d=sourceDepth.Load(int3(p,0));
    float z=d*zFar;
    return z>=.08 && d<.998 ? 1/z : 0;
}
bool sameSurface(float before,float a,float b,float after,float gentle) {
    if(!(a>0 && b>0)) return false;
    float step=b-a,limit=gentle*min(a,b);
    if(abs(step)<=1.2*limit) return true;
    if(abs(step)>24*limit) return false;
    float2 beside=float2(before>0?a-before:0,after>0?after-b:0)/step;
    return any(beside>=.5 && beside<=2);
}
// A grazing plane can change depth too rapidly to bridge adjacent
// pixels safely. Its inverse depths still have a constant slope. Accept
// a consistent three-point run for sidedness only, never to grow a quad.
bool planeStep(float aa,float a,float mid,float b,float bb,out float slope) {
    float l=mid-a,r=b-mid;
    if(a>0 && b>0 && abs(l-r)<=.02*abs(l)) {slope=.5*(b-a);return true;}
    if(b>0 && bb>0 && abs(bb-b-r)<=.02*abs(r)) {slope=r;return true;}
    if(a>0 && aa>0 && abs(a-aa-l)<=.02*abs(l)) {slope=l;return true;}
    slope=0;
    return false;
}
bool footprint(uint2 p,float z,out Footprint o) {
    o=(Footprint)0;
    if(!eyePixel(p,z,o.at,o.w)) return false;
    // A projected texel can cover several centres when the headset is
    // closer than the monitor camera. Bound work near the viewer.
    o.size=clamp(2*lens*targetSize/((tangents.yw-tangents.xz)*sourceSize)*(z/o.w),1,3);
    float2 half0[2]={float2(.5*o.size.x,0),float2(0,.5*o.size.y)};
    float2 ahead[2]={half0[0],half0[1]},behind[2]={half0[0],half0[1]};
    // An effect layer has no surface of its own to follow.
    [branch] if((flags&32u)==0) {
        float mid=1/z;
        float2 gradient=0;
        bool oriented=true;
        [unroll] for(int k=0;k<2;++k) {
            int2 e=int2(k==0,k==1);
            float a=inverseDepth(int2(p)-e),b=inverseDepth(int2(p)+e);
            float gentle=2*(k?lens.y/sourceSize.y:lens.x/sourceSize.x);
            float aa=inverseDepth(int2(p)-2*e),bb=inverseDepth(int2(p)+2*e);
            float2 at;float w;
            bool front=sameSurface(a,mid,b,bb,gentle) && eyePixel(uint2(int2(p)+e),1/b,at,w);
            if(front) {ahead[k]=.5*(at-o.at);o.other[2*k]=w;}
            bool back=sameSurface(aa,a,mid,b,gentle) && eyePixel(uint2(int2(p)-e),1/a,at,w);
            if(back) {behind[k]=.5*(o.at-at);o.other[2*k+1]=w;}
            if(front && back) gradient[k]=.5*(b-a);
            else if(front) gradient[k]=b-mid;
            else if(back) gradient[k]=mid-a;
            else if(!planeStep(aa,a,mid,b,bb,gradient[k])) oriented=false;
            // The free edge of a surface keeps its slant and never
            // reaches past the pixel's own half.
            float reach=.5*o.size[k];
            if(front && !back) behind[k]=ahead[k]*min(1,reach/max(length(ahead[k]),1e-5));
            if(back && !front) ahead[k]=behind[k]*min(1,reach/max(length(behind[k]),1e-5));
        }
        // Source ray R=(sx,sy,-1), plane N.P=1, so N.R=1/z. The two
        // inverse-depth derivatives give N.xy in lens coordinates. Recover
        // N.z at the centre and test which side contains the eye. A single
        // strand with no measured slope on one axis keeps its prior coverage.
        float2 ray=((float2(p)+.5)/sourceSize*float2(2,-2)+float2(-1,1))*lens;
        float2 n=gradient*(float2(.5,-.5)*sourceSize/lens);
        if(oriented && dot(n,origin.xy+origin.z*ray)-mid*origin.z>1) return false;
    }
    o.right=ahead[0];o.left=behind[0];o.down=ahead[1];o.up=behind[1];
    return true;
}
// Position in the quad, -1 to 1 along each source axis.
float2 within(Footprint f,float2 pixel) {
    float2 e=pixel-f.at;
    float2 x=f.right+f.left,y=f.down+f.up;
    float2 s=float2(e.x*y.y-e.y*y.x,x.x*e.y-x.y*e.x)*sign(x.x*y.y-x.y*y.x);
    x=s.x>=0?f.right:f.left;
    y=s.y>=0?f.down:f.up;
    float area=x.x*y.y-x.y*y.x;
    if(abs(area)<1e-4) return 9;
    return float2(e.x*y.y-e.y*y.x,x.x*e.y-x.y*e.x)/area;
}
)hlsl"
#include "MixedPixels.hlsli"
R"hlsl(
uint addressBits() {return max(1u,firstbithigh(sourceSize.x*sourceSize.y-1)+1u);}
// Keep real triangles at the same depth, including the floor under
// particles. Native depth uses .08 / eye-axial distance in metres.
float behindNative(float w) {return .08/(w+((flags&32u)!=0 ? -.002 : max(.06,.025*w)));}
void propose(int2 at,uint key,float w,int2 source,float z,bool keepEdge) {
    if(any(at<0) || any(at>=int2(targetSize))) return;
    float d=nativeDepth.Load(int3(at,0));
    if(!(d>=0 && d<behindNative(w))) return;
    if(keepEdge && d>0) return; // never prevent filling a clear eye pixel
    if(supersededPose(source,z)) return;
    InterlockedMax(candidates[at],key);
}
[numthreads(16,16,1)]
void scatter(uint3 index:SV_DispatchThreadID) {
    uint2 p=index.xy;
    if(any(p>=sourceSize)) return;
    float d=sourceDepth.Load(int3(p,0));
    float z=toMetres(d);
    if((flags&32u)!=0) {
        if(!(d>0 && d<1 && z>=.08 && z<zFar)) return;
        float solid=opaqueDepth.Load(int3(p,0));
        if(!(solid>0) || (solid<.998 && z>solid*zFar+max(.035,.004*z))) return;
        if(!any(world.Load(int3(p,0))>0)) return;
    } else if(!(z>=.08 && d<.998) || coveredByEffect(int2(p),d)) return;
    float2 dst;
    float w;
    if(!eyePixel(p,z,dst,w) || !all(dst>=0 && dst<targetSize)) return;
    // Most pixels lie on a surface the eye already has. Leave before the
    // neighbours are read if nothing is missing within two eye pixels.
    float2 corner=round(dst);
    float4 ul=nativeDepth.Gather(skyLinear,(corner-1)/targetSize);
    float4 ur=nativeDepth.Gather(skyLinear,(corner+float2(1,-1))/targetSize);
    float4 dl=nativeDepth.Gather(skyLinear,(corner+float2(-1,1))/targetSize);
    float4 dr=nativeDepth.Gather(skyLinear,(corner+1)/targetSize);
    float4 open=min(min(ul,ur),min(dl,dr));
    if(!any(open<behindNative(w))) return;
    Footprint f;
    if(!footprint(p,z,f)) return;
    // One deterministic 32-bit winner. Keep the exact source address.
    // Use remaining bits to sort by logarithmic distance. Re-evaluate
    // full precision depth for the winning texel during the resolve.
    uint bits=addressBits();
    uint limit=(1u<<(32u-bits))-1u;
    uint rank=1u+uint(saturate((14-log2(w))/18)*(limit-1u));
    uint key=(rank<<bits)|(p.x+p.y*sourceSize.x);
    int2 centre=int2(dst);
    bool keepEdge=false;
    [branch] if((flags&(134217728u|32u))==134217728u) keepEdge=eyeOwnsEdge(p,w,ul,ur,dl,dr);
    propose(centre,key,w,p,z,keepEdge);
    float2 reach=min(max(abs(f.right),abs(f.left))+max(abs(f.down),abs(f.up)),4);
    int2 lo=max(0,int2(ceil(dst-reach-.5)));
    int2 hi=min(int2(targetSize)-1,int2(floor(dst+reach-.5)));
    [loop] for(int y=lo.y;y<=hi.y;++y)
        [loop] for(int x=lo.x;x<=hi.x;++x) {
            int2 at=int2(x,y);
            float2 e=within(f,at+.5);
            // Shared corners of a curved sheet do not meet exactly.
            float2 edge=float2((e.x>=0?f.other.x:f.other.y)>0,(e.y>=0?f.other.z:f.other.w)>0);
            if(any(at!=centre) && all(abs(e)<=1+.15*edge)) propose(at,key,w,p,z,keepEdge);
        }
}
// Effect samples are flat sprites. Eye visibility, source occlusion
// and the winning source index have already been resolved in scatter.
float4 resolvedEffect(float3 rgb,float a) {
    float weight=max(a,max(rgb.r,max(rgb.g,rgb.b)));
    return (flags&256u)!=0 ? float4(linearColor(rgb),a) : float4(linearColor(rgb/max(weight,1e-6))*weight,a);
}
#ifdef EFFECT_ONLY
// No depth target is bound for this composite. There are no joined
// surface neighbours and no new coverage decisions in the pixel shader.
float4 resolveCoverage(float4 pixel:SV_Position):SV_Target {
    uint key=winners.Load(int3(int2(pixel.xy),0));
    if(!key) discard;
    uint id=key&((1u<<addressBits())-1u);
    uint2 p=uint2(id%sourceSize.x,id/sourceSize.x);
    float4 c=world.Load(int3(p,0));
    if(!all(isfinite(c.rgb)))discard;
    return resolvedEffect(c.rgb,c.a);
}
#else
struct Filled {float4 rgb:SV_Target;float depth:SV_Depth;};
Filled resolveCoverage(float4 pixel:SV_Position) {
    uint key=winners.Load(int3(int2(pixel.xy),0));
    if(!key) discard;
    uint id=key&((1u<<addressBits())-1u);
    uint2 p=uint2(id%sourceSize.x,id/sourceSize.x);
    float z=toMetres(sourceDepth.Load(int3(p,0)));
    Footprint f;
    float3 rgb=world.Load(int3(p,0)).rgb;
    if(!(footprint(p,z,f) && all(isfinite(rgb)))) discard;
    // Blend towards the joined neighbours instead of repeating blocks.
    float2 at=within(f,pixel.xy);
    at=all(at==9)?0:clamp(at,-1,1);
    float2 share=.5*abs(at);
    float2 beside=float2(at.x>=0?f.other.x:f.other.y,at.y>=0?f.other.z:f.other.w);
    if(!(beside.x>0)) share.x=0;
    if(!(beside.y>0)) share.y=0;
    float3 colour=linearColor(rgb);
    float inverse=1/f.w;
    [branch] if(any(share>0)) {
        int2 side=at>=0?1:-1;
        int2 a=int2(p)+int2(side.x,0),b=int2(p)+int2(0,side.y),c=int2(p)+side;
        float3 x=share.x>0?world.Load(int3(a,0)).rgb:rgb,y=share.y>0?world.Load(int3(b,0)).rgb:rgb;
        x=all(isfinite(x))?linearColor(x):colour;
        y=all(isfinite(y))?linearColor(y):colour;
        // The corner texel counts only if it lies on the same sheet.
        float flat=inverseDepth(a)+inverseDepth(b)-1/z,corner=inverseDepth(c);
        float3 xy=x+y-colour;
        if(all(share>0) && abs(corner-flat)<=.01*flat) {
            float3 raw=world.Load(int3(c,0)).rgb;
            if(all(isfinite(raw))) xy=linearColor(raw);
        }
        colour=max(0,lerp(lerp(colour,x,share.x),lerp(y,xy,share.x),share.y));
        if(share.x>0) inverse+=share.x*(1/beside.x-1/f.w);
        if(share.y>0) inverse+=share.y*(1/beside.y-1/f.w);
    }
    Filled o;
    o.depth=.08*inverse;
    o.rgb=float4(displayColor(colour),1);
    if((flags&32u)!=0) {
        float a=world.Load(int3(p,0)).a;
        o.rgb=resolvedEffect(rgb,a);
    }
    return o;
}
#endif
)hlsl"
R"hlsl(
// Directly project a sparse grid of the current source depth into each
// eye. This fills steep ground and near objects that the inverse lookup
// misses when the game camera is far behind the headset. No history.
struct Recovered {float4 clip:SV_Position; float3 source:TEXCOORD0;};
Recovered recoverVS(uint index:SV_VertexID) {
    Recovered o=(Recovered)0;
    o.clip=float4(0,0,-1,1);
    uint skip=uint(pad);
    uint cols=(sourceSize.x-2)/skip+1;
    uint cell=index/6, vertex=index%3;
    // Both source triangles must wind clockwise. The recovery rasterizer
    // then rejects front colours seen from the reverse side, just as for
    // the dense footprint above. Native meshes keep their own cull modes.
    if(index%6<3 && vertex!=0) vertex=3-vertex;
    uint2 tl=uint2(cell%cols,cell/cols)*skip;
    uint2 br=min(tl+skip,sourceSize-1);
    uint2 corner=(index%6<3)?uint2(br.x,tl.y):uint2(tl.x,br.y);
    float3 zs=float3(sourceDepth.Load(int3(tl,0)),sourceDepth.Load(int3(br,0)),
                     sourceDepth.Load(int3(corner,0)));
    float nearest=min(zs.x,min(zs.y,zs.z));
    float farthest=max(zs.x,max(zs.y,zs.z));
    // Reject all three vertices together across depth breaks. Never build
    // a sheet between a foreground silhouette, the sky or the background.
    if(!all(isfinite(zs)) || nearest*zFar<.08 || farthest>=.998 ||
       (farthest-nearest)>max(.055/zFar,.085*nearest)) return o;
    float2 uv=(float2(vertex==0?tl:vertex==1?br:corner)+.5)/sourceSize;
    float z=zs[vertex]*zFar;
    float3 r=float3((uv*float2(2,-2)+float2(-1,1))*lens,-1)*z-origin;
    r+=2*cross(-q.xyz,cross(-q.xyz,r)+q.w*r);
    float w=-r.z;
    float2 lo=tangents.xz,hi=tangents.yw;
    // Reverse depth. Keep the original rendering wherever the game image
    // describes the same surface. Only clearly closer opaque depth can win.
    float reverse=.08*saturate(w/max(.001,w+max(.14,.06*w)));
    o.clip=float4((2*r.xy-(lo+hi)*w)/(hi-lo),reverse,w);
    o.source=float3(uv*z,z);
    return o;
}
float4 recoverPS(Recovered i):SV_Target {
    float z=i.source.z;
    float2 uv=i.source.xy/z;
    if(!(z>.08 && z<zFar && inside(uv))) discard;
    int2 texel=int2(uv*sourceSize);
    float scene=sourceDepth.Load(int3(texel,0));
    if(coveredByEffect(texel,scene)) discard;
    if(!(scene>0 && scene<.998 && abs(scene*zFar-z)<max(.035,.008*z))) discard;
    if(supersededPose(texel,scene*zFar)) discard;
    float3 rgb=world.Load(int3(texel,0)).rgb;
    if(!all(isfinite(rgb))) discard;
    return float4(displayColor(linearColor(rgb)),1);
}
)hlsl"
R"hlsl(
// The last row holds a single broad sky tint. Count independent columns
// across the source, not the overlapping neighborhoods in the other strips.
// A slit in a ceiling or a sparse set of invalid depths should not open it.
Texture2D<float4> lastTint:register(t17);
float4 broadSky();
// Any known colour is better than a black sky. After the measured ones
// comes the last tint of this map, then its farthest visible scenery.
float4 skyTint() {
    float4 tint=broadSky();
    if(tint.a!=0 || (flags&64u)==0) return tint;
    float4 last=lastTint.Load(int3(0,0,0));
    if(last.a!=0 && last.a>-1.001) return float4(last.rgb,-1);
    if((flags&256u)==0) return last;
    float range=0;
    [loop] for(int i=0;i<576;++i) {
        float z=readZ((float2(i%32,i/32)+.5)/float2(32,18));
        if(z<.998) range=max(range,z);
    }
    if(!(range>0)) return last;
    float4 sum=0;
    [loop] for(int k=0;k<576;++k) {
        float2 uv=(float2(k%32,k/32)+.5)/float2(32,18);
        float z=readZ(uv);
        float3 c=world.Load(int3(int2(uv*sourceSize),0)).rgb;
        if(!(z>0 && z<.998) || !all(isfinite(c))) continue;
        sum+=float4(skyShown(linearColor(c)),1)*pow(z/range,6);
    }
    if(!(sum.w>0)) return last;
    // The samples land on other scenery with every turn. Follow slowly,
    // or the whole sky flickers. The odd weight tells a guess from a tint.
    float share=last.a!=0 ? lastTint.Load(int3(1,0,0)).x : 1;
    return float4(lerp(last.rgb,sum.rgb/sum.w,share),-1.002);
}
float4 broadSky() {
    if(any(sourceSize<128)) return 0;
    float3 sum=0;
    float total=0;
    uint columns=0;
    [loop] for(int i=0;i<32;++i) {
        float3 column=0;
        int hits=0;
        [unroll] for(int j=0;j<4;++j) {
            float2 uv=float2((i+.5)/32,.003+.012*j);
            if(!farSample(readZ(uv))) continue;
            float3 raw=world.Load(int3(int2(uv*sourceSize),0)).rgb;
            if(!all(isfinite(raw))) continue;
            column+=skyShown(linearColor(raw));
            hits++;
        }
        if(hits<3) continue;
        column/=hits;
        float weight=1/(.25+max(column.r,max(column.g,column.b)));
        sum+=column*weight;
        total+=weight;
        columns++;
    }
    if(columns<5 || total<=0) {
        // The monitor may see only the wall while the raised eye can see
        // past its top. Use a low-frequency estimate from measured upper
        // directions only. These samples expire with the same atlas.
        // This runs in one pixel per eye. Never store the tint in history.
        if((flags&320u)!=320u) return 0;
        float3 prior=0;
        float samples=0;
        [loop] for(int j=0;j<384;++j) {
            int face=j/96;
            int along=((j%12)*2+1)*int(faceSize)/24;
            int high=int(faceSize)/2+(((j/12)%8)*2+1)*int(faceSize)/32;
            int2 cell=face<2 ? int2(high,along) : int2(2*int(faceSize)+along,high);
            cell.y+=(face&1)*int(faceSize);
            uint v=skyMap.Load(int3(cell,0));
            if((v>>24)==0) continue;
            prior+=skyColor(v);
            samples++;
        }
        if(samples<6) {
            if((flags&2048u)==0) return 0;
            // The point survey can step over the first small patch of
            // sky above a wall. Integrate all the upper-hemisphere cube
            // cells at mip 6 (4x4 per face) exactly once. Their alpha is
            // measured area, not luminance. Only the eroded, far-depth
            // interior of an opening has weight. No silhouettes, edge
            // colours or inferred samples are written back to the cube.
            float4 field=0;
            [loop] for(uint k=0;k<16;k++) {
                float2 a=(float2(k%4,k/4)+.5)*.5-1;
                field+=radiance.SampleLevel(skyLinear,float3(a.x,1,a.y),6);
                if(a.y<=0) continue;
                field+=radiance.SampleLevel(skyLinear,float3( 1,a.y,a.x),6);
                field+=radiance.SampleLevel(skyLinear,float3(-1,a.y,a.x),6);
                field+=radiance.SampleLevel(skyLinear,float3(a, 1),6);
                field+=radiance.SampleLevel(skyLinear,float3(a,-1),6);
            }
            if(field.a*(faceSize/4)*(faceSize/4)<8) return 0;
            return float4(field.rgb/field.a,-1);
        }
        // Negative validity marks a last resort for unobserved rays.
        // It must never colour a known cloud or light the terrain.
        return float4(linearColor(prior/samples),-1);
    }
    return float4(sum/total,1);
}
)hlsl"
R"hlsl(
// Four small strips describe the perimeter of this source
// image. No history, eye position, CPU readback, or clamped scene texture.
// Store only local low-frequency color, never a copy of the edge pixels.
bool estimateWater() {
#ifdef BEFORE_REFRACTION
    // This permutation only runs when bit 4096 is set. Refraction
    // still gets its original surface, colour and depth in the next pass.
    return false;
#else
    return (flags&256u)!=0 && (flags&4096u)==0 && axisY.w>.15;
#endif
}
float4 airAt(float distanceM,bool bounds);
// Sky between leaves and branches is hit by other samples in every capture,
// and all the unseen sky that continues it would change colour with them.
// What such sparse sky adds to a strip is first averaged over seconds, in
// two textures per strip. Sky in one piece counts at once and in full, so
// a sky that really changes is followed without delay.
Texture2D<float4> lastLoose:register(t34);
Texture2D<float4> lastMore:register(t35);
static float4 looseNow,moreNow;
float4 averaged(float4 now,float4 before) {
    float share=lastTint.Load(int3(1,0,0)).y;
    // Never nothing, or sparse sky seen first would have no colour at all.
    return share<1 ? lerp(before,now,max(share,.0005)) : now;
}
// How much of a sample of the picture counts at once: all of it where the
// samples around it are sky as well, nothing where most of them are not.
float solidAt(float2 uv,float2 step) {
    float sky=0,all=0;
    [unroll] for(int i=0;i<9;++i) {
        float2 at=uv+step*float2(i%3-1,i/3-1);
        if(i==4 || !inside(at)) continue;
        all+=1;
        if(farSample(readZ(at))) sky+=1;
    }
    return smoothstep(.5,1,sky/all);
}
// The two loops below visit fixed points of the picture, 40 x 24 and 48 x 24,
// for every pixel of their strips. Ask once per capture, side by side.
float skySolidity(float4 p:SV_Position):SV_Target {
    int2 at=int2(p.xy);
    if(at.y>=24) {
        // One more value: how much of the picture is sky at all. Through a
        // gate or a window only a few fixed points hit it, others in every
        // capture, and the whole unseen sky took its colour from them.
        if(at.x>0) return 0;
        if(flags&16777216u) return 1;
        uint hits=0;
#ifdef SERIAL_SKY_CONTROL
        [loop] for(uint i=0;i<48*27;++i) hits+=farSample(readZ((float2(i%48,i/48)+.5)/float2(48,27)))?1:0;
#else
        // This reduction runs in one lane. Issue small batches of
        // independent depth reads. Keep the same 1296 UVs and integer
        // count, with no rounding or changed sample pattern.
        [loop] for(uint start=0;start<48*27;start+=16) {
            [unroll] for(uint b=0;b<16;++b) {
                uint i=start+b;
                hits+=farSample(readZ((float2(i%48,i/48)+.5)/float2(48,27)))?1:0;
            }
        }
#endif
        return smoothstep(.04,.25,hits/float(48*27));
    }
    float2 n=at.x<40?float2(40,24):float2(48,24);
    return solidAt((float2(at.x<40?at.x:at.x-40,at.y)+.5)/n,1/n);
}
Texture2D<float> solidity:register(t36);
// The same for remembered sky, from the area that is known around it.
// In a picture with little sky the memory changes as well: what the walls hide
// is dropped soon and comes back with the next turn.
float openPicture() { return solidity.Load(int3(0,24,0)); }
float solidKnown(float area) { return smoothstep(.2,.6,area); }
// Angular field of exterior sky colour. Gather once per scene on a
// small Lambert azimuthal equal-area disk, shared by both eyes. Only
// use measured radiance in the current aperture. An old observation
// still supplies detail inside its own footprint via angularSky.
float4 skyField(float2 pixel) {
    float2 p=pixel-float2(0,24);
    float2 disk=p*(2./BAND_WIDTH)-1;
    float radius=dot(disk,disk);
    if(radius>1.08) return 0;
    float2 dir=disk*sqrt(2-radius);
    float3 d=float3(dir.x,1-radius,dir.y);
    // Use a fixed quadrature over the measured aperture, rather than
    // dragging a grid of samples over the edges of the opening. Weight
    // by solid angle so equivalent rays are independent of lens shape.
    float3 local=float3(dot(d,axisX.xyz),dot(d,axisY.xyz),dot(d,axisZ.xyz));
    // Farther out carry the colour of the nearest known sky on, seen now
    // or before. Its share falls with the distance, so no edge is left
    // where the estimate from this scene ends.
    float4 beyond=0,sparse=0;
    float evidence=0,sparseEvidence=0;
    const float open=openPicture();
    [loop] for(uint j=0;j<4*128+256;++j) {
        uint side=min(j/128,4);
        float2 a=(float2(j%16,(j-side*128)/16)+.5)*.125-float2(1,side<4?0:1);
        float3 dir=side<4 ? float3(side<2?1-2.*side:a.x,a.y,side<2?a.x:5-2.*side) : float3(a.x,1,a.y);
        float4 known=radiance.SampleLevel(skyLinear,dir,4);
        float inverse=rsqrt(dot(dir,dir)); // cubed, the solid angle of the cell
        float solid=solidKnown(known.a)*open;
        evidence+=known.a*solid;
        sparseEvidence+=known.a*(1-solid);
        known*=exp2(-14*acos(clamp(dot(d,dir)*inverse,-1,1)))*inverse*inverse*inverse;
        beyond+=known*solid;
        sparse+=known*(1-solid);
    }
    // The strip of the elevations keeps the sparse evidence, alike for all.
    evidence+=averaged(sparseEvidence,lastMore.Load(int3(0,20,0)).z).x;
    moreNow=averaged(sparse,lastMore.Load(int3(pixel,0)));
    beyond+=moreNow;
    // The sum itself tells the distance: about 4.3 inside the known sky
    // and 14 powers of two less per radian. A cell that just comes into
    // view adds its share smoothly instead of moving the nearest edge.
    // The last remains of a fading memory count less and less.
    if(beyond.a>0) beyond=float4(beyond.rgb/beyond.a,1)*pow(saturate(beyond.a/4.3),2.5/14)*smoothstep(0,8,evidence);
    if(any(abs(local.xy)-local.z*lens>.46*sqrt(1+lens*lens))) return beyond;
    const int nx=40,ny=24;
    const float falloff=64;
    float4 sum=0;
    sparse=0;
    [loop] for(int i=0;i<nx*ny;++i) {
        float2 uv=(float2(i%nx,i/nx)+.5)/float2(nx,ny);
        float3 tap=float3((uv-.5)*float2(2,-2)*lens,1);
        float inverse=rsqrt(dot(tap,tap));
        float cosine=dot(local,tap)*inverse;
        if(cosine<.89) continue;
        int2 at=int2(uv*sourceSize);
        if(!clearSky(at) || !clearSky(at-int2(2,0)) || !clearSky(at+int2(2,0)) ||
           !clearSky(at+int2(0,2)) || !clearSky(at-int2(0,2))) continue;
        float3 c=world.Load(int3(at,0)).rgb;
        if(!all(isfinite(c))) continue;
        float w=exp2(-2*falloff*(1-cosine));
        float4 add=float4(skyShown(linearColor(c)),1)*(w+16*w*w*w*w)*inverse*inverse*inverse;
        float solid=solidity.Load(int3(i%nx,i/nx,0))*open;
        sum+=add*solid;
        sparse+=add*(1-solid);
    }
    float scale=4*lens.x*lens.y*falloff*.69314718/(3.14159265*nx*ny);
    looseNow=averaged(sparse*scale,lastLoose.Load(int3(pixel,0)));
    sum=sum*scale+looseNow;
    if(!(sum.w>0)) return beyond;
    return lerp(beyond,float4(sum.rgb/sum.w,1),sum.w/(sum.w+.056));
}
)hlsl"
R"hlsl(
float4 gatherStrips(float4 p);
struct Strips {
    float4 now:SV_Target0;
    float4 loose:SV_Target1;
    float4 more:SV_Target2;
};
Strips gatherSky(float4 p:SV_Position) {
    looseNow=moreNow=0;
    loadSkyCurve();
    Strips s;
    s.now=gatherStrips(p);
    s.loose=looseNow;
    s.more=moreNow;
    return s;
}
float4 gatherStrips(float4 p) {
    int edge=int(p.y);
    if(edge==HORIZON_ROW) {
        // Open land has sky along the whole horizon, a room with a door or
        // a window only in a few columns, however bright it is there.
        if(p.x>=1 || (flags&2048u)==0) return 0;
        float wide=0;
        [loop] for(uint column=0;column<48;++column) {
            float best=0;
            [loop] for(uint row=0;row<24;++row) {
                float2 uv=(float2(column,row)+.5)/float2(48,24);
                if(!farSample(readZ(uv))) continue;
                float rise=dot(normalize(float3((uv-.5)*float2(2,-2)*lens,1)),worldUp);
                best=max(best,exp2(-120*rise*rise)*solidity.Load(int3(40+column,row,0)));
            }
            wide+=best;
        }
        return wide/48;
    }
    if(edge>=APERTURE_ROW) {
        // One shared depth-only visibility field per light sample. Never
        // add inferred radiance, eye colour or a previous frame here.
        if((flags&2052u)!=2052u) return 0;
        float2 size=float2(BAND_WIDTH,APERTURE_ROWS);
        float2 cell=floor(p-float2(0,APERTURE_ROW));
        [loop] for(uint k=0;k<16;++k) {
            float2 uv=(cell+(float2(k%4,k/4)+.5)*.25)/size;
            int2 at=int2(uv*sourceSize);
            if(clearSky(at) && clearSky(at-int2(1,0)) && clearSky(at+int2(1,0)) &&
               clearSky(at-int2(0,1)) && clearSky(at+int2(0,1))) return 1;
        }
        return 0;
    }
    if(edge>=24) {
        if((flags&2052u)!=2052u) return 0;
        return skyField(p.xy);
    }
    if(edge>=22) {
        if((flags&8192u)==0) return 0;
        return airAt((p.x-.5)*zFar/(BAND_WIDTH-1),edge==23);
    }
    if(edge==20) {
        // Approximate the vertical colour gradient only from verified
        // source sky. A single tint from the top row can be nearly black
        // at night even with a very bright horizon behind the player.
        if((flags&2048u)==0) return 0;
        float elevation=p.x/BAND_WIDTH;
        // Beyond the highest or lowest known sky the colour of that edge
        // goes on. An exponential weight does not depend on the distance.
        // Colour and weight, the weight of this capture near the elevation,
        // the evidence, and that of the memory for the field of the sky.
        float4 known=0,sparse=0;
        float3 firm=0,loose=0;
        const float open=openPicture();
        float edges=0;
        [loop] for(uint k=0;k<48*24;k++) {
            float2 uv=(float2(k%48,k/48)+.5)/float2(48,24);
            if(!farSample(readZ(uv))) continue;
            float3 dir=normalize(float3((uv-.5)*float2(2,-2)*lens,1));
            float delta=dot(dir,worldUp)-elevation;
            float w=exp2(-120*delta*delta);
            float3 c=world.Load(int3(int2(uv*sourceSize),0)).rgb;
            if(!all(isfinite(c))) continue;
            float rim=exp2(-30*abs(delta));
            float4 add=float4(skyShown(linearColor(c)),1)*(w+.02*rim);
            float solid=solidity.Load(int3(40+k%48,k/48,0))*open;
            known+=add*solid;
            sparse+=add*(1-solid);
            firm+=float3(w,1,0)*solid;
            loose+=float3(w,1,0)*(1-solid);
            edges+=rim;
        }
        [loop] for(uint j=0;j<5*128;j++) {
            // Remembered sky counts as well, over the upper half cube.
            float2 a=(float2(j%16,j/16%8)+.5)/float2(8,8)-float2(1,j<512?0:1);
            uint side=j/128;
            float3 dir=side<4 ? float3(side<2?1-2.*side:a.x,a.y,side<2?a.x:5-2.*side) : float3(a.x,1,a.y);
            [loop] for(uint more=0;more<(side<4?1u:2u);++more) {
                if(more) dir.z+=1;
                float4 seen=radiance.SampleLevel(skyLinear,dir,4);
                float solid=solidKnown(seen.a)*open;
                float delta=normalize(dir).y-elevation;
                float rim=exp2(-30*abs(delta));
                float4 add=.06*seen*(exp2(-120*delta*delta)+.02*rim);
                known+=add*solid;
                sparse+=add*(1-solid);
                firm+=float3(0,.06,0)*seen.a*solid;
                loose+=float3(0,.06,1)*seen.a*(1-solid);
                edges+=seen.a*rim;
            }
        }
        if(!(edges>0)) return 0;
        looseNow=averaged(sparse,lastLoose.Load(int3(p.xy,0)));
        moreNow=averaged(float4(loose,0),lastMore.Load(int3(p.xy,0)));
        known+=looseNow;
        firm+=moreNow.xyz;
        if(!(known.a>0)) return 0;
        // The last remains of a fading memory hand over to the last tint,
        // but the smallest patch of real sky is better than a guess.
        float4 last=lastTint.Load(int3(0,0,0));
        float share=last.a!=0 && last.a>-1.001 ? smoothstep(0,1,firm.y) : 1;
        return float4(lerp(last.rgb,known.rgb/known.a,share),max(smoothstep(.01,2,firm.x),.001));
    }
    if(edge>=4 && edge<20) {
        // Sample the sea plane at half-octave intervals. A single mean
        // for an entire column stretches a reflection from bank to bank
        // when the source view is behind an obstruction.
        if(!estimateWater() || abs(worldUp.y)<.05) return 0;
        float3 sum=0;
        float weight=0;
        [loop] for(int i=0;i<35;i++) {
            float u=(p.x+((i%5)-2)*.20)/BAND_WIDTH;
            float axial=8*exp2(.5*(edge-4)+(i/5-3)*.061);
            float sx=(u*2-1)*lens.x;
            float sy=(-axisY.w/axial-worldUp.z-sx*worldUp.x)/worldUp.y;
            float2 at=float2(u,.5-.5*sy/lens.y);
            float z=readZ(at);
            if(!(z<.998 && z*zFar>axial*1.015)) continue;
            float3 sampleRGB=world.Load(int3(int2(at*sourceSize),0)).rgb;
            if(!all(isfinite(sampleRGB))) continue;
            float w=1.0/(1+abs(i/5-3)*.25);
            sum+=linearColor(sampleRGB)*w;
            weight+=w;
        }
        float confidence=saturate(weight*.125);
        return float4(sum/max(weight,.001)*confidence,confidence);
    }
    if(edge==3) {
        if(p.x<1) return skyTint();
        // Unused cells beside the sky tint hold measured colours from
        // below the waterline. Only used for an eye-visible water plane
        // completely hidden behind objects in the desktop camera.
        if(!estimateWater()) return 0;
        float3 water=0;
        int count=0;
        [loop] for(int i=0;i<144;i++) {
            float2 uv=float2((p.x-1+((i%3)-1)*.24)/(BAND_WIDTH-1),(i+.5)/144.);
            float d=readZ(uv);
            if(!(d>0 && d<.998)) continue;
            float3 at=float3((uv-.5)*float2(2,-2)*lens,1)*d*zFar;
            if(axisY.w+dot(at,worldUp)>-.25) continue;
            float3 col=world.Load(int3(int2(uv*sourceSize),0)).rgb;
            if(!all(isfinite(col))) continue;
            water+=linearColor(col);
            ++count;
        }
        return count>=2 ? float4(water/count,1) : 0;
    }
    if((flags&4u)==0) return 0; // aerial perspective only needs the broad tint
    float3 sum=0;
    float total=0;
    uint hits=0,rows=0,columns=0;
    [loop] for(int k=0;k<66;++k) {
        int i=k%11,j=k/11;
        float along=p.x/BAND_WIDTH+(i-5)*.011;
        float inset=.002+j*.009;
        float2 uv=edge==0?float2(along,inset):edge==21?float2(along,1-inset):float2(edge==1?inset:1-inset,along);
        if(!farSample(readZ(uv))) continue;
        float3 raw=world.Load(int3(int2(uv*sourceSize),0)).rgb;
        if(!all(isfinite(raw))) continue;
        float3 rgb=skyShown(linearColor(raw));
        // Favor nearby evidence and limit the influence of bright effects
        // which did not write to the world depth buffer.
        float weight=1/((1+abs(i-5)*.24+j*.22)*(.25+max(rgb.r,max(rgb.g,rgb.b))));
        sum+=rgb*weight;
        total+=weight;
        hits++;
        rows|=1u<<j;
        columns|=1u<<i;
    }
    if(hits<10 || countbits(rows)<3 || countbits(columns)<4 || total<=0) return 0;
    return float4(sum/total,1)*smoothstep(9.,44.,float(hits));
}
float4 skyBand(int edge,float along,float spread) {
    float4 sum=0;
    [unroll] for(int i=-2;i<=2;++i) {
        float x=clamp((along+i*spread)*BAND_WIDTH-.5,0,BAND_WIDTH-1);
        int a=int(x);
        float4 lo=skyBands.Load(int3(a,edge,0));
        float4 hi=skyBands.Load(int3(min(a+1,BAND_WIDTH-1),edge,0));
        sum+=(3-abs(i))*lerp(lo,hi,frac(x));
    }
    return sum/9;
}
// At infinity only orientation matters. Both eyes choose the same sky
// color for parallel rays. Fade local detail to a plain measured tint
// by 25 degrees beyond the lens. No projected imagery outside the lens.
float4 skyPerimeter(float2 uv,float cosine,float width) {
    float2 dir=uv-.5;
    float2 border=.5+dir*(.5/max(.5,max(abs(dir.x),abs(dir.y))));
    // Broaden the angular neighborhood as evidence becomes less local.
    float spread=.009+width*sqrt(saturate(2*(1-cosine)));
    float side=min(border.x,1-border.x);
    // Looking up can put the entire bottom of the desktop in the sky.
    // Use the bottom edge too so the other two strips never meet
    // abruptly down the centre of the headset.
    float vertical=min(border.y,1-border.y);
    float weight=smoothstep(-.045,.045,side-vertical);
    float4 estimate=0;
    if(weight>0) estimate+=weight*skyBand(border.y<.5?0:21,border.x,spread);
    if(weight<1) estimate+=(1-weight)*skyBand(border.x<.5?1:2,border.y,spread);
    return estimate;
}
float4 skyEstimate(float3 ray,float2 map) {
    // The XR ray uses -Z forward. Test the world horizon in LH axes.
    float altitude=dot(float3(ray.xy,-ray.z),worldUp);
    if(altitude<=0) return 0;
    float4 broad=skyBands.Load(int3(0,3,0));
    broad.w=max(0,broad.w);
    float3 unitRay=normalize(ray);
    float horizon=smoothstep(0,.16,altitude/length(ray));
    broad.w*=horizon;
    if(ray.z>=-.0001) return broad;
    float2 uv=.5+map*ray.xy/-ray.z;
    float3 nearest=float3((saturate(uv)-.5)/map,-1);
    float cosine=dot(unitRay,normalize(nearest));
    if(cosine<.90631) return broad;
    float4 estimate=skyPerimeter(uv,cosine,.14);
    float support=smoothstep(.10,.36,estimate.w);
    float local=smoothstep(.90631,.966,cosine)*support;
    float3 tint=estimate.rgb/max(estimate.w,1e-6);
    // Without an outdoor backdrop, fade the local estimate via alpha
    // alone. Blending RGB toward a missing tint would dim the sky twice.
    if(broad.w==0) return float4(tint,horizon*local);
    // A tower may obscure an entire strip of the source border. Above
    // its roof the private eye has clear depth. With a separated outdoor
    // scene, keep the measured sky there instead of cutting a black wedge
    // into it. Stay conservative near the horizon and for unpaired images.
    float openSky=(flags&256u)!=0 ? smoothstep(.13,.32,dot(float3(unitRay.xy,-unitRay.z),worldUp)) : 0;
    broad.w*=max(openSky,max(support,1-smoothstep(.94,.98,cosine)));
    return lerp(broad,float4(tint,horizon),local);
}
)hlsl"
R"hlsl(
// The private depth value is proportional to reciprocal axial distance.
// Its screen derivative is constant on a plane. Avoid crossing silhouette
// edges by choosing the more consistent side when one neighbor jumps.
float planeSlope(int2 pixel,int2 axis,float d,float footprint) {
    float a=nativeDepth.Load(int3(pixel-axis,0));
    float b=nativeDepth.Load(int3(pixel+axis,0));
    float limit=clamp(8*footprint,.018,.16)*d;
    bool leftOK=a>0 && a<=1 && abs(d-a)<=limit;
    bool rightOK=b>0 && b<=1 && abs(b-d)<=limit;
    float l=d-a;
    float r=b-d;
    float scale=max(d,1e-10);
    if(leftOK && rightOK) {
        if(abs(l-r)<.25*max(abs(l),abs(r))+scale*.00001) return .5*(l+r)/scale;
        return (abs(l)<abs(r)?l:r)/scale;
    }
    // At a grazing angle both neighbours of a continuous slope can
    // exceed the one-sided limit. Returning zero would turn a row
    // toward the viewer and change both its sunlight and history.
    // Require matching signs and gradients within a factor of two.
    // A peak or trough (thin cutout) can never pass this test.
    float span=max(abs(l),abs(r));
    if(!leftOK && !rightOK && span<.06*scale && abs(l-r)<.5*span)
        return .5*(l+r)/scale;
    return leftOK?l/scale:(rightOK?r/scale:0);
}
float4 unmatched(int2 pixel,float3 local,float d) {
    if((flags&2u)==0 || !(d>0 && d<=1)) discard;
    float2 du=float2(tangents.y-tangents.x,tangents.w-tangents.z)/targetSize;
    // Differentiate local * (0.08 / d) along screen right and up. The
    // common positive scale cancels when the cross product is normalized.
    float3 tx=float3(du.x,0,0)-local*planeSlope(pixel,int2(1,0),d,du.x);
    float3 ty=float3(0,du.y,0)-local*planeSlope(pixel,int2(0,-1),d,du.y);
    float3 n=cross(tx,ty);
    n*=rsqrt(max(dot(n,n),1e-24));
    // Rotate back to the capture frame so both eyes and all head directions
    // share one light. This neutral estimate uses no encoded material colors.
    n+=2*cross(q.xyz,cross(q.xyz,n)+q.w*n);
    float sky=saturate(.5+.5*n.y);
    float key=saturate(dot(n,normalize(float3(-.48,.80,.36))));
    float3 stone=lerp(float3(.035,.041,.049),float3(.100,.122,.148),sky);
    stone+=key*float3(.142,.150,.159);
    float metres=length(local)*(.08/max(d,1e-7));
    float haze=.68*(1-exp2(-metres/85));
    return float4(lerp(stone,float3(.165,.202,.234),haze),1);
}
// An eye may see sky hidden by a foreground silhouette from the source.
// Find far samples just outside that silhouette without using its colour.
// Below the horizon only what lies below it itself counts: the far side of
// a chasm, never the sky above a wall or through a window.
float4 revealedSky(float2 uv,bool low) {
    float3 sum=0;
    float n=0;
    [loop] for(int radius=2;radius<=512;radius*=2) {
        if(radius>128 && ((flags&256u)==0 || skyBands.Load(int3(0,3,0)).a==0)) break;
        [unroll] for(int k=0;k<8;++k) {
            int2 dirs[8]={int2(-1,0),int2(1,0),int2(0,1),int2(0,-1),
                          int2(-1,-1),int2(1,-1),int2(1,1),int2(-1,1)};
            float2 dir=float2(dirs[k])/float2(sourceSize);
            float2 sampleUv=uv+dir*radius;
            if(!farSample(readZ(sampleUv)) || !farSample(readZ(sampleUv+dir*2))) continue;
            if(low && dot(float3((float2(sampleUv.x,sampleUv.y+min(dir.y,0)*2)-.5)*float2(2,-2)*lens,1),worldUp)>0) continue;
            float3 raw=world.Load(int3(int2((sampleUv+dir*2)*sourceSize),0)).rgb;
            if(!all(isfinite(raw))) continue;
            sum+=linearColor(raw);n+=1;
        }
        if(n>=2) break;
    }
    return float4(sum/max(1,n),n>=2?1:0);
}
// Resolve a visible world point in a different capture. This is only
// callable for existing eye geometry. A previous observation can never
// supply a surface, motion, transparency, or a depth of its own.
float4 observeReceiver(float3 hit,float3 normal,Observation view,Texture2D<float4> rgb,Texture2D<float> depth) {
    if(view.projection.w==0) return 0;
    float4 local=float4(hit.xy,-hit.z,1);
    float3 old=float3(dot(view.x,local),dot(view.y,local),dot(view.z,local));
    if(!(old.z>.08 && old.z<view.projection.z*.998)) return 0;
    float2 uv=.5+view.projection.xy*old.xy/old.z;
    if(!inside(uv)) return 0;
    // Compare each stored texel with the hit of its own ray on the
    // receiver plane. A single eye-centre Z accepts alternating bands
    // on a grazing surface. A different lens needs its own gradient.
    float3 n=float3(normal.xy,-normal.z);
    float3 oldNormal=float3(dot(view.x.xyz,n),dot(view.y.xyz,n),dot(view.z.xyz,n));
    float facing=dot(oldNormal,old);
    if(abs(facing)<=1.e-5*old.z) return 0;
    float2 dz=oldNormal.xy*(old.z/facing)/(sourceSize*view.projection.xy);
    if(!all(abs(dz)<.08)) return 0;
    float2 texel=uv*sourceSize-.5;
    int2 base=int2(floor(texel));
    if(any(base<0) || any(base+1>=int2(sourceSize))) return 0;
    float2 f=frac(texel);
    float3 total=0;
    float weight=0;
    [unroll] for(int i=0;i<4;++i) {
        int2 delta=int2(i&1,i>>1);
        int2 at=base+delta;
        float d=depth.Load(int3(at,0));
        float expected=old.z/(1+dot(dz,float2(delta)-f));
        float error=abs(d*view.projection.z-expected)/(.012+.004*expected);
        if(!(d>0 && d<.998 && error<1)) continue;
        float2 w=lerp(1-f,f,float2(delta));
        // Only today's mask is cached. An older observation must qualify
        // against its own depth, in its own projection. Otherwise a leaf
        // that moved away can paint its old fringe back onto the wall.
        if((flags&134217728u)!=0 && besideSilhouette(depth,at,d)) continue;
        float3 color=rgb.Load(int3(at,0)).rgb;
        if(all(isfinite(color))) {
            float area=w.x*w.y*(1-smoothstep(.55,1,error));
            total+=linearColor(color)*area;
            weight+=area;
        }
    }
    return weight>.5 ? float4(displayColor(total/weight),smoothstep(.5,.98,weight)) : 0;
}
// Index measurements by source ray so changing eye orientation does not
// move the sample pattern across the game image. Every tile keeps the
// source axial distance and the geometric mean of supported light ratios.
// Capping each observation limits the influence of extreme exposures.
float2 fieldSize() {return ceil(targetSize/8);}
float3 fieldRay(float2 cell) {
    return float3(((cell+.5)/fieldSize()-.5)*float2(2,-2)*lens,-1);
}
)hlsl"
#include "TrueLight.hlsli"
#include "PlaneLight.hlsli"
R"hlsl(
struct LightingFit {
    float4 gain:SV_Target0;
    float4 ambient:SV_Target1;
    float4 surface:SV_Target2;
};
// An infinite tangent plane through a road often intersects a foreground
// object. Test reciprocity at the *measured* point, in the same coordinate
// frame as the receiving eye. Computing this once on the neutral grid
// avoids per-eye depth neighbourhood reads for every candidate.
float3 normalAt(int2 mid,float pivot) {
    float2 du=2*lens/targetSize;
    float3 ray=float3(((mid+.5)/targetSize-.5)*float2(2,-2)*lens,-1);
    float3 u=float3(du.x,0,0)-ray*planeSlope(mid,int2(1,0),pivot,du.x);
    float3 v=float3(0,-du.y,0)-ray*planeSlope(mid,int2(0,1),pivot,du.y);
    return normalize(cross(u,v));
}
// All observations use the same pixel centers, projection and reciprocal
// depth test, including the four lamp observations. Preserve the original
// arithmetic even for an identity pose, where folding it can move a sample
// into a neighbouring pixel at a floating-point boundary.
bool gainHit(int2 at,float depth,bool excluded,float ref,
             out float3 r,out int2 dst,out float3 src,out float3 raw) {
    r=0;dst=0;src=0;raw=0;
    if(!(depth>0 && depth<.998 && abs(depth-ref)<.05*ref) || excluded)return false;
    r=sourceToEye(at,depth*zFar);
    if(r.z>=-.08)return false;
    float2 uv=(r.xy/(-r.z)-tangents.xz)/(tangents.yw-tangents.xz);
    uv.y=1-uv.y;
    if(!inside(uv))return false;
    dst=int2(uv*targetSize);
    float d=nativeDepth.Load(int3(dst,0));
    if(!(d>0 && abs(d*(-r.z)-.08)<.0008))return false;
    src=world.Load(int3(at,0)).rgb;
    raw=eyeMaterial.Load(int3(dst,0)).rgb;
    return all(isfinite(src)) && all(isfinite(raw)) && max(raw.r,max(raw.g,raw.b))>=.003;
}
void gainLamp(int2 at,int2 dst,float3 r,float3 raw,float3 shown,float3 ownNormal,
              inout float3 barePlain,inout float3 shownLight,inout float3 ownLight,
              inout float3 residualSum,inout float residualEnergy,inout float owned) {
    barePlain+=raw;
    // The light and shading normal are a matched pair from GW2. Even at
    // equal depth a neighbouring blade can face away from the sun. Only
    // older inputs need the replay normal at the destination instead.
    int2 normalPixel=trueSunColour.w>1.5 ? at : dst;
    float3 transferable=shown;
    float3 predicted=measureIllumination(r,ownNormal,normalPixel,transferable);
    shownLight+=transferable;
    ownLight+=predicted;
    // Compare fractional differences before summing. The measured light
    // on the visible ray stays intact through this calculation.
    float3 delta=(transferable-predicted)/(transferable+predicted+.01);
    residualSum+=delta;
    residualEnergy+=dot(delta,delta);
    owned+=1;
}
#ifdef COOPERATIVE_GAIN
// Eight threads visit the columns of each cell. One thread takes the
// eight contributions in source order. Each row must be fully consumed
// before the next row may replace it, even in a partially filled group.
groupshared float4 gainLit[256];
groupshared float3 gainRaw[256];
groupshared float3 gainLog[256];
LightingFit cellGain(float4 p,uint cell,uint column) {
#else
LightingFit measureGain(float4 p:SV_Position) {
#endif
    LightingFit fit=(LightingFit)0;
    float2 grid=fieldSize();
    float ref=readZ(p.xy/grid);
#ifdef BATCHED_GAIN
    const bool neutral=true;
#else
    const bool neutral=(flags&512u)==0;
#endif
    // Pair each lighting cell with the neutral receiver. A leaf sweeping
    // across the centre of a tile must not replace the ground depth used
    // by all the other estimates. The eye-only fallback is off-axis.
    if(neutral) {
        int2 mid=int2((p.xy/grid)*targetSize);
        float pivot=nativeDepth.Load(int3(mid,0));
        // Estimate which receiver owns this footprint independently of
        // whether a thin foreground occluder crossed the centre texel.
        // Keep the exact centre for slopes, seams and ambiguous cells.
        // Opposite pairs are equidistant on the neutral projection.
        float a=nativeDepth.Load(int3(mid+int2(2,2),0));
        float b=nativeDepth.Load(int3(mid-int2(2,2),0));
        float c=nativeDepth.Load(int3(mid+int2(-2,2),0));
        float d=nativeDepth.Load(int3(mid-int2(-2,2),0));
        float l=max(min(a,b),min(c,d));
        float h=min(max(a,b),max(c,d));
        float middle=.5*(l+h);
        if(middle>0 && abs(l-h)<.048*middle && abs(pivot-middle)>.05*middle)
            pivot=middle;
        else if(pivot>0 && pivot<=1)
            fit.surface.xyz=normalAt(mid,pivot);
        if(pivot>0 && pivot<=1) ref=.08/(zFar*pivot);
    }
#ifdef COOPERATIVE_GAIN
    // Neither empty cells nor the unused lanes of the final group can
    // exit before the last barrier. Zero fails gainHit for every depth.
    if(!(ref>0 && ref<.998) || p.x>=grid.x) ref=0;
#else
    if(!(ref>0 && ref<.998)) return fit;
#endif
    float3 exposure=0;
    float3 meanRaw=0,meanScene=0;
    float rawEnergy=0,crossEnergy=0,sceneEnergy=0;
    float count=0;
    float3 barePlain=0,shownLight=0,ownLight=0;
    float3 residualSum=0;
    float owned=0,residualEnergy=0;
    const float3 ownNormal=-fit.surface.xyz; // that one points away from the eye
    const bool checked=neutral && lightKnown() && trueSunColour.w>0 && any(ownNormal!=0) && ref*zFar<lightEnds();
#ifdef COOPERATIVE_GAIN
    float3 rawColumn=0,litColumn=0;
    bool accepted=false;
    int previousRow=-1;
    [loop] for(int lineIndex=0;lineIndex<8;lineIndex++) {
        float2 offset=(float2(column,lineIndex)+.5)*.125;
        int2 at=int2((floor(p.xy)+offset)*sourceSize/grid);
        [branch] if(at.y!=previousRow) {
            float depth=sourceDepth.Load(int3(at,0));
            float3 r,src,raw;int2 dst;
            accepted=gainHit(at,depth,mixedTexel(at),ref,r,dst,src,raw);
            if(accepted) {
                litColumn=linearColor(src);
                [branch] if(lightKnown()) {
                    float3 shown=trueSeen.Load(int3(at,0)).rgb;
                    raw=underLight(raw,shown,gameDistance(at,depth));
                }
            }
            rawColumn=raw;
            previousRow=at.y;
        }
        uint slot=column*32+cell;
        gainLit[slot]=float4(litColumn,accepted?1:0);
        gainRaw[slot]=rawColumn;
        gainLog[slot]=clamp(log2((litColumn+.006)/(max(rawColumn,0)+.006)),-2.7,3.5);
        GroupMemoryBarrierWithGroupSync();
        [branch] if(column==0) {
            [unroll] for(uint col=0;col<8;col++) {
                uint index=col*32+cell;
                if(!gainLit[index].a)continue;
                float3 raw=gainRaw[index],lit=gainLit[index].rgb;
                exposure+=gainLog[index];
                meanRaw+=raw; meanScene+=lit;
                rawEnergy+=dot(raw,raw);
                sceneEnergy+=dot(lit,lit);
                crossEnergy+=dot(raw,lit);
                count+=1;
            }
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if(column || !ref)return fit;
#elif defined(ROW_GAIN)
    // A repeated row in this neutral cell uses identical source positions,
    // receiver depth and inputs. Reuse the hits, including underLight.
    // Keep the reductions in the original order. Pre-summing the row or
    // caching the dot products changes the half-precision output.
    int lastY=-1;
    float4 lineScene[8];
    float3 lineRaw[8];
    [unroll] for(int init=0;init<8;init++) {
        lineScene[init]=0;lineRaw[init]=0;
    }
    [loop] for(int j=0;j<8;j++) {
        int y=int((floor(p.y)+(float(j)+.5)*.125)*sourceSize.y/grid.y);
        [branch] if(y!=lastY) {
            [unroll] for(int k=0;k<8;k++) {
                int2 at=int2(int((floor(p.x)+(float(k)+.5)*.125)*sourceSize.x/grid.x),y);
                float depth=sourceDepth.Load(int3(at,0));
                float3 r,src,raw;int2 dst;
                lineScene[k]=0;
                if(gainHit(at,depth,mixedTexel(at),ref,r,dst,src,raw)) {
                    float3 lit=linearColor(src);
                    [branch] if(lightKnown()) {
                        float3 shown=trueSeen.Load(int3(at,0)).rgb;
                        raw=underLight(raw,shown,gameDistance(at,depth));
                    }
                    lineScene[k]=float4(lit,1);lineRaw[k]=raw;
                }
            }
            lastY=y;
        }
        [unroll] for(int col=0;col<8;col++) if(lineScene[col].w) {
            float3 raw=lineRaw[col],lit=lineScene[col].xyz;
            exposure+=clamp(log2((lit+.006)/(max(raw,0)+.006)),-2.7,3.5);
            rawEnergy+=dot(raw,raw);
            sceneEnergy+=dot(lit,lit);
            crossEnergy+=dot(raw,lit);
            meanRaw+=raw;meanScene+=lit;
            count+=1;
        }
    }
#else
    // Integrate the same rays in the same order. While measuring the neutral
    // reference, the next four depths and exclusions are independent. Read
    // them together in one row of the 8x8 footprint to hide texture latency.
#ifdef BATCHED_GAIN
    [loop] for(int base=0;base<64;base+=4) {
        int4 xs;int y=0;float4 depths;bool4 excluded;
        [unroll] for(int k=0;k<4;++k) {
            int n=base+k;
            float2 offset=(float2(n&7,n>>3)+.5)*.125;
            int2 a=int2((floor(p.xy)+offset)*sourceSize/grid);
            xs[k]=a.x;y=a.y;
            depths[k]=sourceDepth.Load(int3(a,0));
            excluded[k]=mixedTexel(a);
        }
        [loop] for(int j=0;j<4;++j) {
        int2 at=int2(xs.x,y);
        float depth=depths.x;
        bool mixed=excluded.x;
        xs=xs.yzwx;depths=depths.yzwx;excluded=excluded.yzwx;
#else
    [loop] for(int i=0;i<(neutral?64:16);++i) {
        float2 offset=neutral?(float2(i&7,i>>3)+.5)*.125:(float2(i&3,i>>2)+.5)*.25;
        int2 at=int2((floor(p.xy)+offset)*sourceSize/grid);
        float depth=sourceDepth.Load(int3(at,0));
        bool mixed=mixedTexel(at);
#endif
        float3 r,src,raw;int2 dst;
        if(!gainHit(at,depth,mixed,ref,r,dst,src,raw))continue;
        float3 lit=linearColor(src);
        [branch] if(lightKnown()) {
            float3 shown=trueSeen.Load(int3(at,0)).rgb;
#ifndef BATCHED_GAIN
            [branch] if(checked && (i==18 || i==21 || i==42 || i==45))
                gainLamp(at,dst,r,raw,shown,ownNormal,barePlain,shownLight,ownLight,residualSum,residualEnergy,owned);
#endif
            raw=underLight(raw,shown,gameDistance(at,depth));
        }
        exposure+=clamp(log2((lit+.006)/(max(raw,0)+.006)),-2.7,3.5);
        meanRaw+=raw; meanScene+=lit;
        rawEnergy+=dot(raw,raw);
        sceneEnergy+=dot(lit,lit);
        crossEnergy+=dot(raw,lit);
        count+=1;
    }
#ifdef BATCHED_GAIN
    }
#endif
#endif
#ifdef BATCHED_GAIN
    // These sums are independent of exposure. Revisit just the original
    // four texels, so no lamp temporaries live through the 64-ray loop.
    [branch] if(checked) {
        [loop] for(int j=0;j<4;++j) {
            int i=18+(j&1)*3+(j>>1)*24;
            float2 offset=(float2(i&7,i>>3)+.5)*.125;
            int2 at=int2((floor(p.xy)+offset)*sourceSize/grid);
            float depth=sourceDepth.Load(int3(at,0));
            float3 r,src,raw;int2 dst;
            if(!gainHit(at,depth,mixedTexel(at),ref,r,dst,src,raw))continue;
            float3 shown=trueSeen.Load(int3(at,0)).rgb;
            gainLamp(at,dst,r,raw,shown,ownNormal,barePlain,shownLight,ownLight,residualSum,residualEnergy,owned);
        }
    }
#endif
)hlsl"
R"hlsl(
    if(count<3) return fit;
    exposure/=count;
    // Not everything the game shines with is known here: blocks of baked
    // light, lamps with a shadow of their own, whatever another map brings.
    // Where our sum does not explain the light the game shows, the difference
    // is carried to hidden places nearby, as all light was before. Below 7 %
    // it is texture and rounding, from 27 % on it counts in full.
    [branch] if(owned>1) {
        float metres=ref*zFar;
        float3 plain=barePlain/owned;
        float3 rest=log2((underLight(plain,shownLight/owned,metres)+.006)/(underLight(plain,ownLight/owned,metres)+.006));
        float size=max(abs(rest.r),max(abs(rest.g),abs(rest.b)));
        // Pairwise agreement without comparing every pair. Subtract
        // the self-products so a single sample cannot confirm itself.
        // Two independent, agreeing samples can carry a whole lamp
        // beside an occluder. Across a light gradient the magnitudes
        // need not be equal. An isolated outlier still gives zero.
        float crossTerms=dot(residualSum,residualSum)-residualEnergy;
        float agreement=crossTerms/max(1.e-7,(owned-1)*residualEnergy);
        float support=smoothstep(0,.5,agreement);
        exposure+=clamp(rest,-2.7,3.5)*(support*smoothstep(.1,.35,size));
    }
    fit.gain=float4(exposure,ref*zFar);
    fit.surface.w=dot(meanRaw,float3(.2126,.7152,.0722))/count;
    fit.ambient.rgb=meanScene/count;
    // Unlit materials and lit surfaces need not have the same contrast.
    // Fit a regularized affine response to corresponding samples of the
    // neutral camera. With no variance retain the multiplicative model.
    // Never train a contrast adjustment from a particular moving eye.
    if(neutral && count>=8) {
        meanRaw/=count; meanScene/=count;
        float variance=max(0,rawEnergy/count-dot(meanRaw,meanRaw));
        float targetVariance=max(0,sceneEnergy/count-dot(meanScene,meanScene));
        float covariance=crossEnergy/count-dot(meanRaw,meanScene);
        float scale=dot(exp2(exposure),float3(.2126,.7152,.0722));
        float prior=.01*dot(meanRaw,meanRaw)+.0001;
        float weight=saturate((variance-max(0,covariance)/scale)/(variance+prior));
        // Small registration errors can destroy covariance on repeating
        // texture. Require evidence of contrast loss in the actual scene.
        float ratio=targetVariance/max(1.e-7,variance*scale*scale);
        weight*=1-smoothstep(.1,.5,ratio);
        fit.ambient.a=weight;
    }
    return fit;
}
#ifdef COOPERATIVE_GAIN
RWTexture2D<float4> measuredGain:register(u0);
RWTexture2D<float4> measuredAmbient:register(u1);
RWTexture2D<float4> measuredSurface:register(u2);
[numthreads(32,8,1)]
void measureColumns(uint3 group:SV_GroupID,uint3 lane:SV_GroupThreadID) {
    uint2 at=uint2(32*group.x+lane.x,group.y);
    LightingFit fit=cellGain(float4(at+.5,0,1),lane.x,lane.y);
    if(lane.y || at.x>=fieldSize().x)return;
    measuredGain[at]=fit.gain;
    measuredAmbient[at]=fit.ambient;
    measuredSurface[at]=fit.surface;
}
#endif
float2 depthSlope(int2 pixel,float d) {
    float2 stepUV=(tangents.yw-tangents.xz)/targetSize;
    return float2(planeSlope(pixel,int2(1,0),d,stepUV.x),
                  planeSlope(pixel,int2(0,1),d,stepUV.y));
}
float3 intoCapture(float3 v) {
    return v+2*cross(q.xyz,cross(q.xyz,v)+q.w*v);
}
// Derive the mapping between neighbouring samples on this receiver.
// A valid centre depth alone says nothing about how much of the eye's
// surface the source can resolve. At grazing angles even a very sharp
// source image may span several metres per texel in one direction.
struct Receiver {
    float3 hit;
    float3 normal;
    float2 cell;
    float2 dx,dy;
    float2 slope; // relative change of reciprocal depth per eye pixel
    float incidence;
    float detail;
    float coarse;
    float tangentRisk;
};
Receiver receiver(int2 pixel,float d,float3 local,float3 hit) {
    float2 slope=depthSlope(pixel,d);
    float2 stepSize=(tangents.yw-tangents.xz)/targetSize;
    float3 u=intoCapture(float3(stepSize.x,0,0)-local*slope.x);
    float3 v=intoCapture(float3(0,-stepSize.y,0)-local*slope.y);
    Receiver r=(Receiver)0;
    r.hit=hit;
    r.slope=slope;
    r.normal=normalize(cross(u,v));
    // Position and normal exist on both sides of the reference camera.
    // Its texture footprint only exists on the forward side. In particular,
    // never divide by the signed depth as a wall passes through that plane.
    if(hit.z>=-.01) return r;
    float2 projected=hit.xy/(-hit.z);
    r.cell=(.5+float2(.5,-.5)*projected/lens)*fieldSize()-.5;
    float2 scale=(.08/d)*sourceSize/(-2*hit.z*lens);
    float2 dx=(u.xy+projected*u.z)*scale;
    float2 dy=(v.xy+projected*v.z)*scale;
    r.dx=dx*float2(1,-1);
    r.dy=dy*float2(1,-1);
    // Smallest singular value of the perspective Jacobian, in source
    // texels per eye pixel. Keep the real eye texture if undersampled.
    float area=abs(dx.x*dy.y-dx.y*dy.x);
    float trace=dot(dx,dx)+dot(dy,dy);
    float minor=area*rsqrt(max(1e-8,.5*(trace+sqrt(max(0,trace*trace-4*area*area)))));
    r.incidence=abs(dot(normalize(hit),r.normal));
    r.detail=1-smoothstep(.5,1,minor);
    // Past about twelve eye pixels a source texel is a streak. Only
    // there does the coarse light describe the surface better.
    r.coarse=1-smoothstep(.05,.10,minor);
    // One direction can collapse to a single row when the desktop sees
    // a surface edge-on and the eye sees its face. Keep the resolved eye
    // detail. A uniformly enlarged, front-facing wall stays eligible.
    r.tangentRisk=(1-smoothstep(.08,.18,r.incidence))*(1-smoothstep(.10,.36,minor));
    r.coarse=max(r.coarse,r.tangentRisk);
    return r;
}
// Local and coarse taps share the same two-plane visibility test.
// Empty fits and reads outside a fine grid return zero in all channels.
// Mask their weight at the end to keep the four adjacent loads together.
float lightWeight(Receiver r,float angleTolerance,int2 at,float4 t,float2 delta,bool small) {
    // Test the measured surface at its actual location. Keep
    // the original kernel coordinate so a tap enters and leaves
    // with zero weight when the camera crosses a cell boundary.
    float3 offset=t.w*fieldRay(at)-r.hit;
    float span=length(offset);
    float tolerance=.025+.005*t.w+angleTolerance*span;
    float coplanar=1-smoothstep(.25*tolerance,tolerance,abs(dot(r.normal,offset)));
    float3 donor=receiverTiles.Load(int3(at,0)).xyz;
    // Adjacent texels on a curved surface can have different
    // normals. Beyond that footprint, only join surfaces with
    // compatible orientation and separation in BOTH planes.
    float separation=abs(dot(donor,offset));
    float reciprocal=(1-smoothstep(tolerance,3*tolerance,separation))*
                      smoothstep(.52,.92,dot(donor,r.normal));
    float gate=smoothstep(.03+.01*t.w,.1+.06*t.w,span);
    if(dot(donor,donor)>.5) coplanar*=lerp(1,reciprocal,gate);
    float2 w=saturate(1-.25*delta*delta);
    // Match confidence on a uniform plane to the integral of the
    // wider one-dimensional biweight kernel.
    float2 pair=small ? (32./15.)*saturate(1-abs(delta)) : w*w;
    return t.w>0?coplanar*pair.x*pair.y:0;
}
// Round bodies turn away from every measured plane within a hand's
// breadth. Their nearest measured points still share the material and
// most of the light. Accept other directions here, close by in space.
float4 bodyLight(Receiver r,float2 center) {
    float4 sum=0;
    [loop] for(int stride=2;stride<=6;stride+=4) {
        int2 corner=(int2(floor(center/stride))-1)*stride;
        [loop] for(int row=0;row<4;++row) {
            [unroll] for(int k=0;k<4;++k) {
                int2 at=corner+int2(k,row)*stride;
                float4 t=gainTiles.Load(int3(at,0));
                float3 n=receiverTiles.Load(int3(at,0)).xyz;
                float2 w=saturate(1-.25*(at-center)*(at-center)/(stride*stride));
                float near=saturate(1-length(t.w*fieldRay(at)-r.hit)/(.12+.04*t.w));
                sum+=float4(t.rgb,1)*(t.w>0?w.x*w.x*w.y*w.y*near*(.1+.9*saturate(dot(n,r.normal))):0);
            }
        }
        if(sum.w>.25) break;
    }
    return float4(sum.rgb/max(sum.w,1e-6),smoothstep(0,.25,sum.w));
}
// Two independent distances inward must agree with the local change
// in irradiance. The samples can only confirm a gradient, never paint
// their own colour. Interpolate along the boundary to avoid tile jumps.
float inwardEvidence(Receiver r,float2 uv,float3 variation,float3 mean) {
    float4 measured=gainTiles.SampleLevel(skyLinear,uv,0);
    float3 n=receiverTiles.SampleLevel(skyLinear,uv,0).xyz;
    float3 delta=float3((uv-.5)*float2(2,-2)*lens,-1)*measured.w-r.hit;
    float span=.025+.005*measured.w+.024*length(delta);
    float separation=max(abs(dot(n,delta)),abs(dot(r.normal,delta)));
    float valid=smoothstep(.93,.99,dot(n,r.normal))*(1-smoothstep(.25*span,span,separation));
    return measured.w>0 ? dot(measured.rgb-mean,variation)*valid : 0;
}
float broadContinuation(Receiver r,float2 uv,float2 axis,float3 variation,float3 mean) {
    float2 inward=(.5-uv)*axis;
    float a=inwardEvidence(r,uv+inward*.5,variation,mean);
    float b=inwardEvidence(r,uv+inward,variation,mean);
    return smoothstep(.2,.85,min(a,b)/(dot(variation,variation)+.01));
}
)hlsl"
R"hlsl(
// Interpolate illumination on the receiver's tangent plane. Fixed
// source-space grids let both eyes share the same interpolation knots.
// Broader grids contribute only when closer measurements are missing.
// farCorner: this pixel lies outside the circle that touches the sides of
// the eye square and the test rig asked for the cheap sum there (524288):
// the same levels, but four knots instead of sixteen from the third on, as
// inside the lens. Starting at a broader level instead drops shadows there.
static bool farCorner=false;
// Where a scene provides actual lights, the remaining desktop correction
// (specular response, decals, local occlusion) is evidence about the surface
// there. It cannot illuminate a continuation of unlimited extent. Measure
// separation from the physical side planes, before clamping the search cell.
// Both eyes agree at the same world hit, including asymmetric lens corners.
// x relinquishes extrapolated light outside the lens, y measures the loss
// of surrounding observations approaching the boundary from either side.
float2 lightBoundary(float3 hit) {
    if(!lightKnown()) return 0;
    if(hit.z>=-.01) return 1;
    float metres=sqrt(max(dot(hit,hit),1.e-8));
    float2 outside=(abs(hit.xy)+hit.z*lens)*rsqrt(1+lens*lens)/metres;
    // Match the angular handoff of an observed surface in archiveEstimate.
    // Far haze and scenery beyond the range of the model retain their fit.
    float side=max(outside.x,outside.y);
    return float2(smoothstep(0,.08,side),smoothstep(-.08,0,side))*lightReach(metres);
}
float3 relight(Receiver r,float3 raw,bool measured,out float supported) {
    float2 boundary=lightBoundary(r.hit);
    [branch] if(boundary.x>=1) {supported=1;return saturate(raw);}
    float3 exposure=0;
    float4 ambient=0;
    // A near-tangent desktop ray has an ill-conditioned footprint.
    // Along the surface it stretches as 1 / cos(theta), even with a
    // close depth match. Taper local lighting between roughly 6x and
    // 12x stretch. Use one angle in capture space for both eyes and
    // all render scales. A missing reference keeps the old fallback.
    float localWeight=(flags&8192u)!=0 ? smoothstep(.08,.18,r.incidence) : 1;
    float remaining=localWeight;
    float reserved=1-localWeight;
    float2 center=clamp(r.cell,0,fieldSize()-1);
    // Grow the support continuously beyond the last observed ray.
    // Extending just the edge texel would stretch individual shadows.
    float outside=length(r.cell-center);
    float lod=min(3,log2(1+outside*.20));
    // Past the lens a triangle's local slope is a progressively poorer
    // fit to gently curved surfaces. Allow about twelve degrees of bend
    // at most. Use a fraction of the source view for this transition,
    // independent of eye target resolution.
    float beyond=length((r.cell-center)/fieldSize());
    float angleTolerance=.024+.19*smoothstep(0,.08,beyond);
    float4 knownPoint=0;
    int first=int(lod);
    // A sample on this actual surface from another direction is better
    // evidence than today's nearest *different* surface. On a direct
    // depth match the two finest current scales always go first.
    int historyLevel=measured?max(2,first):first;
    [loop] for(int level=first;level<6;++level) {
        [branch] if(level==historyLevel && sceneOrigin.w>0) {
            // The saved view has its own incidence and a verified match
            // at this point. The current ray cannot invalidate its shadow.
            float4 known=archiveEstimate(r.hit,r.normal,raw);
            knownPoint=(remaining+reserved)*known;
            exposure+=knownPoint.rgb;
            remaining*=1-known.w;
            reserved*=1-known.w;
        }
        if(remaining<.001) {
            if(level<historyLevel && reserved>.001 && sceneOrigin.w>0) continue;
            break;
        }
        float4 sum=0;
        float4 extra=0;
        [branch] if(level==0) {
            // Every well-observed pixel starts here. Group a row's
            // loads without carrying the sparse-grid addressing or
            // branching for each missing knot. Keep the summation order.
            int2 corner=int2(floor(center))-1;
            [loop] for(int y=0;y<4;++y) {
                [unroll] for(int x=0;x<4;++x) {
                    int2 at=corner+int2(x,y);
                    float4 t=gainTiles.Load(int3(at,0));
                    float weight=lightWeight(r,angleTolerance,at,t,at-center,false);
                    sum+=float4(t.rgb,1)*weight;
                    float4 observation=ambientTiles.Load(int3(at,0));
                    extra+=float4(observation.rgb,1)*(observation.a*weight);
                }
            }
        } else {
            int stride=1<<level;
            // Inside the lens two overlapping fine searches already tested
            // the surrounding surface. At coarser scales use only the four
            // enclosing knots. Preserve the broad reflected kernel beyond
            // the lens, where there is no local evidence to start with.
            bool small=level>=2 && (outside==0 || farCorner);
            int2 originCell=int2(floor(center/stride))-(small?0:1);
            // At a lens boundary, up to three quarters of a coarse filter
            // can land outside the captured image. A foreground object can
            // then cover every remaining tap on a single regular grid.
            // Reflect missing taps onto the intermediate half-stride nodes.
            // 'upper' is twice the last in-bounds half-stride node plus
            // half a stride, even when the texture ends between two nodes.
            int2 upper=((2*int2(fieldSize()-1)) & ~(stride-1))+stride/2;
            // Issue four independent texel addresses together. Keep the
            // same fine-to-coarse and within-row accumulation order.
            [loop] for(int row=0;row<(small?1:4);++row) {
                [unroll] for(int i=0;i<4;++i) {
                    int2 select=small?int2(i&1,i>>1):int2(i,row);
                    int2 knot=(originCell+select)*stride;
                    int2 at=min(upper-knot,max(knot,-knot-stride/2));
                    float4 t=gainTiles.Load(int3(at,0));
                    // Test the reflected tap at its actual location but
                    // measure kernel distance to the original grid point.
                    float weight=lightWeight(r,angleTolerance,at,t,(knot-center)/stride,small);
                    sum+=float4(t.rgb,1)*weight;
                }
            }
        }
        float confidence=smoothstep(0,.62,sum.w)*saturate(level+1-lod);
        float normalizer=remaining*confidence/max(sum.w,1.e-6);
        exposure+=sum.rgb*normalizer;
        ambient+=extra*normalizer;
        remaining*=1-confidence;
    }
    // Keep native detail when a desktop texel would be a long streak.
    // Only relinquish local detail when a well-conditioned measurement
    // lacks support. Carry the reserved light into the plane estimate,
    // never into an unrelated foreground colour.
    supported=1-remaining;
    remaining+=reserved;
    // Use the distance beyond each side plane. The two weights must
    // join continuously at corners, including asymmetric headset views.
    float2 outsideLens=max(0,abs(r.cell-center)-.5)/fieldSize();
    float2 edge=smoothstep(0,.18,outsideLens*2*lens);
    [branch] if((flags&8192u)!=0 && (remaining>.001 || any(edge>0))) {
        float4 prior=planeEstimate(r.hit,r.normal,raw);
        float localSupport=max(0,1-remaining-knownPoint.w);
        [branch] if(localSupport*prior.w>.001 && any(edge>0)) {
            float3 variation=(exposure-knownPoint.rgb)/localSupport-prior.rgb;
            float2 uv=(center+.5)/fieldSize();
            [branch] if(edge.x>0) edge.x*=1-broadContinuation(r,uv,float2(1,0),variation,prior.rgb);
            [branch] if(edge.y>0) edge.y*=1-broadContinuation(r,uv,float2(0,1),variation,prior.rgb);
            float confidence=prior.w*(1-(1-edge.x)*(1-edge.y));
            exposure-=variation*(localSupport*confidence);
            ambient*=1-confidence;
        }
        exposure+=remaining*prior.w*prior.rgb;
        // Give what is still missing the typical light at this range,
        // height and direction. Unlit texture beside a lit triangle of
        // the same hill shows every edge of the mesh.
        float missing=remaining*(1-prior.w);
        [branch] if(missing>.002) {
            float4 body=bodyLight(r,center);
            exposure+=missing*body.a*body.rgb;
            missing*=1-body.a;
            float4 typical=typicalLight(r.hit,r.normal,raw);
            exposure+=missing*typical.a*typical.rgb;
        }
    }
    // Near a side plane an extrapolation has measurements on only one
    // side. Bound its *residual* in stops relative to the world lighting.
    // Keep directly observed light at this point out of that limit. A
    // common RGB weight preserves hue and scales the affine fit as well.
    float3 residual=exposure-knownPoint.rgb;
    const float limit=.8;
    float reject=boundary.y*(1-limit*rsqrt(limit*limit+dot(residual,residual)/3));
    exposure=(exposure-reject*residual)*(1-boundary.x);
    ambient*=(1-reject)*(1-boundary.x);
    // At grazing angles the reference cannot resolve the eye's detail.
    // Restrict the contrast fit to the measured receiver footprint.
    float3 exposed=(raw+.006)*exp2(exposure)-.006;
    float3 relative=abs(ambient.rgb-exposed*ambient.a)/(.015+max(0,exposed)*ambient.a);
    ambient*=(1-r.detail)*(1-smoothstep(.25,.9,max(relative.r,max(relative.g,relative.b))));
    return saturate(exposed*(1-ambient.a)+ambient.rgb);
}
)hlsl"
R"hlsl(
// A sample peeking through an alpha-tested blade can have a correct
// depth even though nearly every adjacent ray hits that blade. Estimate
// how much of the background neighbourhood the source camera really saw.
float nearCover(float2 uv,float metres) {
    float hits=0;
    [unroll] for(int i=0;i<8;i++) {
        float2 delta[8]={float2(3,1),float2(-3,-1),float2(1,-4),float2(-1,4),
                         float2(-8,-5),float2(8,5),float2(7,-7),float2(-7,7)};
        float test=readZ(uv+delta[i]/sourceSize)*zFar;
        hits+=test>.05 && test<.48*metres;
    }
    return smoothstep(.5,4.5,hits);
}
// A hole in the desktop depth behind a branch must not choose a
// different cloud fade from the immediately adjacent clear sky.
float3 skyTransition(float3 rgb,float3 ray,float2 map,float4 patch) {
    float margin=ray.z<-.0001 ? .5-max(abs(map.x*ray.x),abs(map.y*ray.y))/-ray.z : -1;
    if(margin>=.035) return rgb;
    float weight=smoothstep(0,.035,margin);
    if((flags&320u)==320u && (margin<=0 || ray.y>0)) {
        rgb=lerp(rgb,patch.rgb,(1-weight)*patch.a);
        weight=max(weight,patch.a);
    }
    if(weight>=1) return rgb;
    float4 tint=skyEstimate(ray,map);
    return lerp(rgb,tint.rgb,tint.a*(1-weight));
}
)hlsl"
#include "SteadyPicture.hlsli"
R"hlsl(
// Integrate each visible texel over the projected footprint of one
// eye pixel. The sum of squared slopes along a source axis is invariant
// under head roll. This gives a separable box with the same projected
// second moments and no phase-dependent choice of discrete sample points.
// A one-texel box reduces exactly to bilinear filtering. The 3-texel cap
// bounds traffic even for very oblique surfaces. Fetch no history here.
float4 sampleReceiver(float2 uv,float z,float2 dx,float2 dy,float2 dz,bool canRelight) {
    float2 width=sqrt(dx*dx+dy*dy);
    // The steady filter is as wide as a box of 1.7 texels. Hand over there.
    // From very near, many eye pixels share a texel. All positions show at
    // once, nothing shimmers, and the sharpened edges would show instead.
    float wide=max(smoothstep(1.6,2.2,max(width.x,width.y)),1-smoothstep(.3,.6,min(width.x,width.y)));
    width=clamp(width,1.,3.);
    float4 steady=0;
    [branch] if(z>0 && wide<1) {
        steady=steadyReceiver(uv,z,dz,width);
        if(steady.a>0 && wide<=0) return steady;
    }
    float2 from=uv*sourceSize-.5;
    int2 anchor=int2(floor(from));
    float2 fraction=frac(from);
    float3 sum=0;
    float total=0,tainted=0;
    // Central four taps first. Common non-minified pixels use only these.
    [loop] for(int quad=0;quad<4;++quad) {
        if((quad&1) && width.x<=1) continue;
        if((quad&2) && width.y<=1) break;
        int2 outside=int2(quad&1,quad>>1);
        [unroll] for(int k=0;k<4;++k) {
            int2 sign=int2(k&1,k>>1);
            int2 delta=sign+(2*sign-1)*outside;
            float2 f=saturate(.5*(width+1)-abs(fraction-float2(delta)));
            float weight=f.x*f.y;
            if(weight<=0) continue;
            int2 address=clamp(anchor+delta,0,int2(sourceSize)-1);
            float opaque=sourceDepth.Load(int3(address,0));
            // The centre of a source texel is generally not the point the
            // eye sees. Inverse axial depth is affine on a planar receiver.
            float rayZ=z/(1+dot(dz,float2(address)-from));
            if(!agrees(opaque,rayZ) || coveredByEffect(address,opaque)) continue;
            // A fractional vote from a stained texel is still the entire
            // answer when the gap contains no other samples. Keep that
            // fallback only in views without independent surface lighting.
            if(mixedTexel(address)) {
                tainted+=weight;
                if(canRelight) continue;
                weight*=.005;
            }
            // Sample the same incident texel through the hardware sRGB
            // view when available. The packed sky and history remain encoded.
            [branch] if((flags&16384u)!=0) {
                sum+=decodedWorld.Load(int3(address,0)).rgb*weight;
                total+=weight;
            } else {
                float3 value=world.Load(int3(address,0)).rgb;
                if(all(isfinite(value))) {sum+=linearColor(value)*weight;total+=weight;}
            }
        }
    }
    // From near by the box is one texel. Look a little further then.
    [branch] if(total<.01*tainted) {
        float4 clean=cleanReceiver(uv,z,dz);
        // A neighbouring observation is useful but does not cover the
        // direct footprint. Never declare a full measurement to history.
        if(clean.a>0) return float4(clean.rgb,(canRelight ? clean.a : 1)*width.x*width.y);
        if(canRelight) return steady;
    }
    float4 boxed=float4(sum/max(total,1.e-7),total);
    return steady.a>0?lerp(steady,boxed,total>0?wide:0):boxed;
}
// The same for the common pixel: about as large as a texel of the game, with all
// four texels around it on its surface. One look at their depths and one filtered
// read by the card then give what sampleReceiver adds up from eight reads.
bool sampleWhole(float2 uv,float z,float2 dx,float2 dy,float2 dz,out float4 result) {
    result=0;
    float2 area=dx*dx+dy*dy;
    if((flags&33554432u)==0 || any(area>4)) return false;
    float2 from=uv*sourceSize-.5;
    float2 base=floor(from),f=from-base;
    if(any(base<0) || any(base+1>=sourceSize)) return false;
    // The two taps on each axis own the entire footprint iff neither
    // outer tap has positive measure. At phase f, that requires
    // (width-1)/2 <= min(f,1-f). In that case the right texel owns
    // f+(width-1)/2 of the box. The usual bilinear coordinate is exact
    // only at width 1. A width threshold alone strobes thin stripes.
    float2 width=sqrt(max(1,area)),extra=(width-1)*.5;
    if(any(extra>min(f,1-f))) return false;
    float4 there=sourceDepth.GatherRed(skyLinear,(base+1)/sourceSize);
    float4 px=float4(0,1,1,0)-f.x,py=float4(1,1,0,0)-f.y; // the order of a gather
    float4 ray=z/(1+dz.x*px+dz.y*py);
    if(!all(there>0 && there<1 && abs(there*zFar-ray)<=max(.015,.01*ray))) return false;
    // A pixel mixed with something nearer hardly counts there (clean-edges).
    if(any(mixedPixels.GatherRed(skyLinear,(base+1)/sourceSize)>.5)) return false;
    float2 pos=(base+.5+(f+extra)/width)/sourceSize;
    result=float4(decodedWorld.SampleLevel(skyLinear,pos,0).rgb,width.x*width.y);
    return true;
}
// The desktop depth points to the bottom of a body of water. The
// replayed surface can be displaced by waves. A broad height threshold
// alone also selects beaches and props. Verify the tangent plane and the
// submerged receiver independently before extending the accepted range.
bool waterSheet(Receiver r,float sourceZ,float height,float z,bool outside) {
    if(abs(height)>1.25 || abs(dot(r.normal,float3(worldUp.xy,-worldUp.z)))<.96) return false;
    // Outside the original lens there is no observation of a deeper bed
    // to confirm a raised crest. A slope alone does not identify water.
    if(outside) return abs(height)<.025;
    if(!(sourceZ>0 && sourceZ<.998)) return false;
    float bottom=axisY.w+(height-axisY.w)*sourceZ*zFar/z;
    // Occluded parts need support from a separate ray.
    if(sourceZ*zFar>=z*.985) {
        // The first opaque sample under a crest can be the sloping
        // shoreline itself. Do not fall through to the encoded material
        // between the mean waterline and the visible displaced sheet.
        return bottom<-.025 || (height>0 && bottom<height && sourceZ*zFar>z*1.009);
    }
    return (flags&4u)!=0 && abs(height)<.025;
}
float4 measuredWater(float u,float z) {
    float row=clamp(4+2*log2(max(z,1)/8),4,18.999);
    float along=saturate(u)*BAND_WIDTH-.5;
    float4 slice=0,mean=0;
    [loop] for(int i=-4;i<=4;i++) {
        int x=clamp(int(along+.5)+i,0,BAND_WIDTH-1);
        float weight=max(0,4.5-abs(float(x)-along));
        float4 a=skyBands.Load(int3(x,int(row),0));
        float4 b=skyBands.Load(int3(x,int(row)+1,0));
        slice+=weight*lerp(a,b,frac(row));
        mean+=weight*skyBands.Load(int3(max(1,x),3,0));
    }
    float4 s=slice+mean*.08;
    return float4(s.rgb/max(s.a,1.e-7),s.a>0?1:0);
}
)hlsl"
#include "PlanarReflection.hlsli"
R"hlsl(
// The game's pixel holds the real shadows, glows and relief, but only
// down to its own size. Return the variation of the eye's texture inside
// one game pixel, relative to its mean, to multiply into that pixel.
// Twelve taps follow the projected texel, so a stretched floor is
// averaged along its streak. Taps off this receiver's plane belong to
// another surface and never define the mean. With no tap left the ratio
// is one. The offset and the limits keep dark texels stable.
float3 fineTexture(int2 at,float d,Receiver r) {
    float area=r.dx.x*r.dy.y-r.dy.x*r.dx.y;
    float scale=.5/(abs(area)>1e-6?area:1e-6);
    float2 a=float2(r.dy.y,-r.dx.y)*scale;
    float2 b=float2(-r.dy.x,r.dx.x)*scale;
    a*=clamp(length(a),1,6)/max(length(a),1e-6);
    b*=clamp(length(b),1,6)/max(length(b),1e-6);
    float3 centre=eyeMaterial.Load(int3(at,0)).rgb;
    float3 mean=centre*.3;
    float total=.3;
    float slack=dot(abs(r.slope),1);
    const bool fewer=(flags&67108864u)!=0; // live switch fewer-fine-reads
    [loop] for(int i=0;i<(fewer?2:3);++i) {
        [unroll] for(int k=0;k<4;++k) {
            // A four by four grid around the centre without its corners.
            float2 t=(float2(k&1,k>>1)*2-1)*float2(i==1?1.5:.5,i==2?1.5:.5);
            // Or its inner four and every second one of the outer eight, a
            // pinwheel, each for two: along either axis the same weights.
            [flatten] if(fewer && i==1) t=(k&1)?float2(1.5,.5)*(k>>1?-1:1):float2(-.5,1.5)*(k>>1?-1:1);
            float2 o=a*t.x+b*t.y;
            float2 uv=(at+.5+o)/targetSize;
            float change=dot(r.slope,o);
            // All four texels under a filtered tap have to agree.
            float4 off=abs(nativeDepth.GatherRed(skyLinear,uv)-d*(1+change));
            float2 s=r.dx*o.x+r.dy*o.y;
            // A box of one texel seen through bilinear filtering.
            float w=all(off<d*(.012+.25*abs(change)+slack)) ? exp2(-2.885*dot(s,s))*(fewer && i==1?2:1) : 0;
            mean+=w*eyeMaterial.SampleLevel(skyLinear,uv,0).rgb;
            total+=w;
        }
    }
    mean/=total;
    // A channel this material hardly has follows the luminance, or the
    // texture would shift the hue of light the game did measure in it.
    const float3 luma=float3(.2126,.7152,.0722)*.15;
    return lerp(1,clamp((centre+dot(centre,luma)+.01)/(mean+dot(mean,luma)+.01),.33,3.),r.detail);
}
// One filtered game colour with only the texels on this plane, as
// sampleReceiver gives, but as gathers without its wider footprint.
float4 gameTap(float2 from,float z,float2 dz) {
    float2 corner=floor(from),f=from-corner,at=(corner+1)/sourceSize;
    float4 w=float4((1-f.x)*f.y,f.x*f.y,f.x*(1-f.y),(1-f.x)*(1-f.y));
    float4 rayZ=z/(1+dot(dz,-f)+dz.x*float4(0,1,1,0)+dz.y*float4(1,1,0,0));
    float4 depth=sourceDepth.GatherRed(skyLinear,at);
    w*=depth>0 && depth<1 && abs(depth*zFar-rayZ)<=max(.015,.01*rayZ);
    // A silhouette pixel can have background depth and a mixture of two
    // colours. It cannot measure the lighting of that background.
    w*=mixedPixels.GatherRed(skyLinear,at)<.5;
    [branch] if((flags&128u)!=0 && axisZ.w<0) {
        float4 e=effectMask.GatherRed(skyLinear,at);
        float4 front=axisZ.w/min(e-axisY.w,-1e-7);
        w*=!(e>0 && e<1 && e<axisY.w && front>=.08 && front<zFar && front<=depth*zFar+max(.035,.004*depth*zFar));
    }
    float4 r,g,b;
    [branch] if((flags&16384u)!=0) {
        r=decodedWorld.GatherRed(skyLinear,at);g=decodedWorld.GatherGreen(skyLinear,at);b=decodedWorld.GatherBlue(skyLinear,at);
    } else {
        r=world.GatherRed(skyLinear,at);g=world.GatherGreen(skyLinear,at);b=world.GatherBlue(skyLinear,at);
        float3 k0=linearColor(float3(r.x,g.x,b.x)),k1=linearColor(float3(r.y,g.y,b.y));
        float3 k2=linearColor(float3(r.z,g.z,b.z)),k3=linearColor(float3(r.w,g.w,b.w));
        r=float4(k0.r,k1.r,k2.r,k3.r);g=float4(k0.g,k1.g,k2.g,k3.g);b=float4(k0.b,k1.b,k2.b,k3.b);
        bool4 good=isfinite(r) && isfinite(g) && isfinite(b);
        w*=good;r=good?r:0;g=good?g:0;b=good?b:0;
    }
    float total=dot(w,1);
    return total>0?float4(dot(w,r),dot(w,g),dot(w,b),total):0;
}
// Whether the game saw this plane at a place beside the hidden pixel.
bool groundAt(float2 from,float2 off,float z,float2 dz) {
    float inverse=1+dot(dz,off);
    if(inverse<.3) return false;
    float depth=sourceDepth.Load(int3(int2(round(from+off)),0)),rayZ=z/inverse;
    return depth>0 && depth<1 && abs(depth*zFar-rayZ)<=max(.015,.01*rayZ);
}
// Ground that a figure hides from the game camera. Its light comes from
// tiles that lie further out, so a glow or shadow changes at the outline.
// Compare the game's pixels just outside the outline with this estimate
// of them, and let the ratio carry inward. Near rings count most.
float3 joinMeasured(int2 at,float d,Receiver r,float2 uv,float z,float2 dz,float3 raw,float3 estimate) {
    float area=r.dx.x*r.dy.y-r.dy.x*r.dx.y;
    // At a glancing angle a highlight outside says little about inside.
    // Far figures shift by less than a pixel or two between the views.
    // Grass and feet stand close to the ground they hide. The tiles
    // around them already know its light. A body hiding part of itself
    // is just as close, so ask this of level ground only.
    float strength=smoothstep(.08,.18,r.incidence)*(1-smoothstep(25,40,z));
    float level=smoothstep(.7,.9,abs(dot(r.normal,float3(worldUp.xy,-worldUp.z))));
    strength*=1-level*(1-smoothstep(.7,1.6,z-readZ(uv)*zFar));
    if(abs(area)<1e-4 || strength==0) return estimate;
    float2 a=float2(r.dy.y,-r.dx.y)/area,b=float2(-r.dy.x,r.dx.x)/area;
    float slack=dot(abs(r.slope),1);
    // A game pixel covers a streak of a stretched floor. Average it.
    // Taps between four texels do not alias with a fine texture.
    float2 streak=dot(a,a)>dot(b,b)?a:b;
    streak=round(streak*min(1,12/max(length(streak),1e-6))/3)/targetSize;
    float3 seen=0,material=0;
    float total=0;
    float2 from=uv*sourceSize-.5;
    float share=1;
    // Deep behind a near figure both rings see only the figure. The eye
    // looks past it on one side: where its own ray is as far away as the
    // figure, the game saw past the figure too. Walk towards that place
    // until the game saw this plane, find the outline between the last
    // two steps and take the ground just outside it. Pixels behind one
    // piece of outline then share its light, with no step between them.
    // Fixed far taps jump over a narrow shadow or glow and carry the
    // light beyond it inward.
    float2 toward=0; // one game pixel towards that place
    float way=0;     // and how many of them
    [branch] if((flags&1048576u)!=0) {
        float zf=readZ(uv)*zFar;
        float3 dir=r.hit-origin;
        float s=dir.z<-1e-4 ? (zf+origin.z)/-dir.z : 0;
        if(zf>.08 && s>.02 && s<1) {
            float2 beside=.5+float2(.5,-.5)/lens*(origin.xy+dir.xy*s)/zf;
            float2 span=(beside-uv)*sourceSize;
            // The rings cover a short way, and a long one is no plane.
            float reach=length(span);
            if(reach>7) {toward=span/reach;way=min(reach,160);}
        }
    }
    bool directed=way>0;
    float found=0;
    [loop] for(uint i=0;i<(directed?11u:12u);++i) {
        uint ring=i>>2;
        // Look further out only as far as the nearer ring saw no ground.
        if(i>0 && (i&3)==0) {
            share=(ring==1?.1:.02)*saturate(1-total);
            if(share<=0) break;
        }
        float2 turn;
        sincos((i&3)*1.570796+ring*.785398,turn.y,turn.x);
        // Rejecting the one-pixel colour fringe moves the first usable
        // wall texel one pixel further from the figure. Keep the same
        // reach into a real, narrow band of shadow beside that fringe.
        float nearRadius=(flags&134217728u)!=0 ? 3.5 : 2.5;
        float2 off=turn*(ring==0?nearRadius:ring==1?6:15);
        float2 tap=uv+off/sourceSize,o=a*off.x+b*off.y;
        float2 eye=round(at+.5+o)/targetSize;
        float inverse=1+dot(dz,off),change=dot(r.slope,o);
        float expected=d*(1+change),width=d*(.012+.05*abs(change)+slack);
        if(directed && i>=8) {
            if(i==8) {
                float lo=0,hi=0;
                [loop] for(uint k=1;k<=6 && hi==0;++k) {
                    float t=(k==6?1.4:k*.2)*way;
                    if(groundAt(from,toward*t,z,dz)) hi=t; else lo=t;
                }
                if(hi==0) break;
                [unroll] for(uint j=0;j<6;++j) {
                    float mid=.5*(lo+hi);
                    if(groundAt(from,toward*mid,z,dz)) hi=mid; else lo=mid;
                }
                found=hi;
                // The ground beside the outline has the say that is left,
                // and none from 40 game pixels in: a glow or a shadow is
                // often no wider, and its light drawn out further showed
                // as bright streaks beside a hand at the Lion's Arch gate.
                // So the step at the outline becomes a slope, and deep
                // inside the tiles decide as before. A third each for
                // three places.
                share=saturate(1-total)*(1-smoothstep(10,40,hi))/3;
                if(share<.007) break;
            }
            // Two pixels further all four texels of the tap are ground.
            // The two beside it lie apart as the pixel lies deep.
            off=toward*(found+2)+float2(-toward.y,toward.x)*(i==8?0:i==9?.3:-.3)*found;
            tap=uv+off/sourceSize;
            inverse=1+dot(dz,off);
            if(inverse<.3) break;
            // So far out the place in the eye is worked out, not stepped to.
            float3 e=float3((tap*float2(2,-2)+float2(-1,1))*lens,-1)*(z/inverse)-origin;
            e+=2*cross(-q.xyz,cross(-q.xyz,e)+q.w*e);
            if(e.z>-.08) break;
            float2 there=(e.xy/-e.z-tangents.xz)/(tangents.yw-tangents.xz);
            there.y=1-there.y;
            eye=round(there*targetSize)/targetSize;
            expected=.08/-e.z;change=0;width=expected*(.02+slack);
        }
        if(!inside(tap) || !inside(eye) || inverse<.3 || change<-.7) continue;
        float4 gap=abs(nativeDepth.GatherRed(skyLinear,eye)-expected);
        if(any(gap>width)) continue;
        float4 game=gameTap(from+off,z/inverse,dz/inverse);
        float w=share*game.a;
        seen+=share*game.rgb;
        material+=w/3*(eyeMaterial.SampleLevel(skyLinear,eye,0).rgb+eyeMaterial.SampleLevel(skyLinear,eye-streak,0).rgb+
                       eyeMaterial.SampleLevel(skyLinear,eye+streak,0).rgb);
        total+=w;
    }
    if(total<=0) return estimate;
    float3 expected=(material/total+.006)*(estimate+.006)/(raw+.006);
    float3 ratio=clamp((seen/total+.012)/(expected+.006),.3,3.);
    return estimate*lerp(1,ratio,strength*total/(total+.1));
}
)hlsl"
#include "LightMemory.hlsli"
#include "SurfaceGuide.hlsli"
R"hlsl(
// The game has a finite far clip. Our reverse projection is infinite.
// Beyond the last illuminated receiver, prefer light at the same radial
// range. The skyline colour is used only at the limit of observed depth.
float4 distantLight(float3 hit,out float4 limits) {
    float range=length(hit)/zFar;
    float i=saturate(range)*(BAND_WIDTH-1);
    int k=min(int(i),BAND_WIDTH-2);
    float4 air=lerp(skyBands.Load(int3(k,22,0)),skyBands.Load(int3(k+1,22,0)),i-k);
    limits=lerp(skyBands.Load(int3(k,23,0)),skyBands.Load(int3(k+1,23,0)),i-k);
    [branch] if(range>.78 && air.a<.999) {
        float4 horizon=skyBands.Load(int3(0,20,0));
        float4 tint=skyBands.Load(int3(0,3,0));
        if(tint.a>0 || horizon.a>.002) {
            float a=smoothstep(.78,1,range)*(1-air.a);
            float3 rgb=skyScene(lerp(tint.rgb,horizon.rgb,tint.a>0?horizon.a:1));
            air.rgb=(air.rgb*air.a+rgb*a)/max(1.e-6,air.a+a);
            air.a+=a;
        }
    }
    return air;
}
// Set where the colour returned is sky as the player should see it.
static bool skyPixel=false;
// A subpixel cutout can occupy both sides of a bilinear footprint. Resolving
// it with just the one closest sample turns a moving blade into a strobe.
// Only keep the game's coverage where the eye cannot separate those two
// layers. For a desktop ray at z meeting a second surface at m, pull the ray
// back to eye space and project again. Its displacement in pixels is
//   (m-z) * (O.xy + local.xy*O.z) * focal / (m*v - (m-z)*O.z)
// where O is the eye offset in eye coordinates and v its axial distance.
// Over a positive depth interval the extreme displacements are at the ends.
// This is colour coverage, never an observation of incident light.
float4 subpixelCoverage(float2 uv,float z,float v,float3 local) {
    float4 range=sourceDepth.GatherRed(skyLinear,(floor(uv*sourceSize-.5)+1)/sourceSize);
    float lo=min(min(range.x,range.y),min(range.z,range.w))*zFar;
    float hi=max(max(range.x,range.y),max(range.z,range.w))*zFar;
    float spread=(hi-lo)/z;
    float apart=max(lo-z,z-hi)/z;
    float gap=max(hi-z,z-lo)/z;
    if(!(lo>0 && hi<.998*zFar && spread>.003 && gap<.18 && apart<.01)) return 0;
    float3 o=origin+2*cross(q.xyz,cross(q.xyz,origin)-q.w*origin);
    float2 scale=(o.xy+local.xy*o.z)*targetSize/(tangents.yw-tangents.xz);
    float2 m=float2(lo,hi);
    float2 denom=v*m-(m-z)*o.z;
    if(any(denom<=0)) return 0;
    float2 offset=abs(m-z)/denom;
    float drift=length(scale)*max(offset.x,offset.y);
    float share=(1-smoothstep(.08,.45,drift))*smoothstep(.003,.014,spread)*
                (1-smoothstep(.10,.18,gap))*(1-smoothstep(.003,.01,apart));
    [branch] if(share>0) return float4(decodedWorld.SampleLevel(skyLinear,uv,0).rgb,share);
    return 0;
}
static float4 areaNow=0;
)hlsl"
GW2VR_LIGHT_SECTION(halfDeclaration_)
R"hlsl(static float4 halfNow=0; // LIGHT_HALF: residual over the lighting evaluated at this exact receiver
)hlsl"
GW2VR_LIGHT_SECTION(eyeRay_)
R"hlsl(float4 lightEye(float4 p) {
    keptNow=0;
    float2 screen=p.xy/targetSize;
    float3 local=float3(lerp(tangents.x,tangents.y,screen.x),lerp(tangents.w,tangents.z,screen.y),-1);
    // Around the lens axis, not the middle of the picture: a headset's eye
    // reaches further outward than inward. The circle touches the farthest
    // side, as the circle of the dynamic resolution levels does.
    if((flags&524288u)!=0) {
        float reach=max(max(abs(tangents.x),abs(tangents.y)),max(abs(tangents.z),abs(tangents.w)));
        farCorner=dot(local.xy,local.xy)>reach*reach;
    }
    float3 ray=local+2*cross(q.xyz,cross(q.xyz,local)+q.w*local);
    float2 map=float2(.5,-.5)/lens;
    float d=nativeDepth.Load(int3(int2(p.xy),0));
)hlsl"
GW2VR_LIGHT_SECTION(eyeOrigin_)
R"hlsl(
#if defined(DENSE_LIGHT) && !defined(LIGHT_FIRST)
    // This is the second draw only. In the holes-only route every
    // positive depth already skipped resolveScene. A zero depth cannot
    // request relight and an earlier discarded clear stays discarded.
    if(!(d>0 && d<=1)) {discard;return 0;}
    float2 uv=0;
    float z=0;
    const bool reconstructed=false;
    bool behindCamera=false;
    {
#else
    if(!(d>=0 && d<=1)) discard;
    // Finished RGB includes particles and other effects which never wrote
    // the opaque depth underneath them. Even an exact depth match cannot
    // assign that color to a surface. Preserve every real eye fragment.
    if((flags&16u)!=0 && d>0 && (flags&256u)==0) discard;
    float2 uv=0;
    float z=0;
    bool reconstructed=false,behindCamera=false;
    if((flags&1u)!=0 && !((flags&16u)!=0 && d>0)) reconstructed=resolveScene(ray,map,d,uv,z);
    // A capture without a separated scene (262144) borrows the sky of the
    // one before, but keeps its own picture with the effects in front.
    float4 thin=0;
    if((flags&264192u)!=0 && d==0 && (!reconstructed || (z==0 && (flags&2048u)!=0))) {
        float altitude=dot(float3(ray.xy,-ray.z),worldUp);
        bool revealed=false;
        [branch] if(!reconstructed && altitude<.16*length(ray))
            revealed=skyBehindEdge(ray,map);
        if(altitude>0 || revealed || reconstructed ||
           ray.z>=-.0001 || !inside(.5+map*ray.xy/-ray.z)) {
            float4 sky=angularSky(ray,reconstructed,revealed);
            // Made-up sky fades out towards the horizon, and below it the
            // memory knows little. Where the game picture hides this ray,
            // what it shows beside the thing in the way comes first.
            bool faint=!reconstructed && (flags&20u)==20u && (altitude<=0 || (sky.a<1 && !revealed)) &&
                       ray.z<-.0001 && inside(.5+map*ray.xy/-ray.z);
            if(sky.a>0 && !faint) {skyPixel=true;return float4(displayColor(sky.rgb),sky.a);}
            if(faint) thin=sky;
        }
    }
    if(!reconstructed) {
        if(d==0) {
            if((flags&4u)==0) discard;
            skyPixel=true;
            // Direct observations from this direction precede any estimated
            // colour. The sky is infinitely distant, so IPD and camera orbit
            // translate foreground geometry without moving the clouds.
            bool inLens=ray.z<-.0001 && inside(.5+map*ray.xy/-ray.z);
            float4 painted=0;
            if((flags&64u)!=0) {
                painted=paintedSky(ray);
                if(painted.a>0 && (!inLens || painted.a>=.999 || (flags&256u)==0)) {
                    if((flags&256u)!=0) painted.rgb=skyTransition(painted.rgb,ray,map,painted);
                    return float4(displayColor(painted.rgb),1);
                }
            }
            if(inLens) {
                if((flags&16u)==0) discard;
                bool low=dot(float3(ray.xy,-ray.z),worldUp)<=0;
                float4 revealed=revealedSky(.5+map*ray.xy/-ray.z,low);
                revealed.rgb=skyShown(revealed.rgb);
                // The eye has nothing on this ray, so it sees what lies far
                // behind the thing that hides it from the game camera: the
                // player's own figure or a ledge in front of a chasm. Never
                // leave the outline of that thing as a black hole.
                if(low) {
                    if(revealed.a>0) return float4(displayColor(revealed.rgb),1);
                    if(thin.a>0) return float4(displayColor(thin.rgb),thin.a);
                    discard;
                }
                if(revealed.a==0 && painted.a>0) revealed=painted;
                if(revealed.a==0 && (flags&256u)!=0) revealed=skyBands.Load(int3(0,3,0));
                if(revealed.a==0) {
                    if(thin.a>0) return float4(displayColor(thin.rgb),thin.a);
                    discard;
                }
                if((flags&256u)!=0) revealed.rgb=skyTransition(revealed.rgb,ray,map,painted);
                return float4(displayColor(lerp(revealed.rgb,thin.rgb,thin.a)),1);
            }
            float4 sky=skyEstimate(ray,map);
            if(sky.w==0 && (flags&64u)!=0) {
                float4 prior=skyBands.Load(int3(0,3,0));
                if(prior.w<0)
                    sky=float4(prior.rgb,smoothstep(.01,.15,dot(normalize(float3(ray.xy,-ray.z)),worldUp)));
            }
            if(sky.w==0) discard;
            return float4(displayColor(sky.rgb),sky.w);
        }
        // The private eye DSV uses an 8 cm infinite reverse projection.
        // Keep ray.z at -1 before rotation. Its multiplier is axial distance.
#endif
        float3 surfacePos=origin+(.08/d)*ray;
        z=-surfacePos.z;
        if((flags&8u)!=0) {
            // Use the actual surface in capture space, not a head-relative
            // vignette. Never touch a clear ray, an in-lens depth mismatch,
            // or the first four metres. The depth is deliberately unchanged.
            float2 lateral=abs(surfacePos.xy)/lens;
            float outside=max(lateral.x,lateral.y)-z;
            float metres=length(local)*(.08/d);
            if(outside>0 && metres>4 && isfinite(metres)) {
                float4 tint=skyBands.Load(int3(0,3,0));
                if(tint.w>0) {
                    float transition=smoothstep(0,.12,outside/max(length(surfacePos),.01));
                    float haze=.21*(1-exp2(-(metres-4)/38));
                    skyPixel=true;
                    return float4(displayColor(tint.rgb),transition*haze);
                }
            }
        }
        // The near plane is relative to the game, not to the eye. Behind
        // it there is no desktop UV. Keep the eye's own surface and use the
        // same world lighting, including its shadows, without a screen tap.
        behindCamera=z<=.01 && (flags&8704u)==8704u && lightKnown() &&
                     dot(surfacePos,surfacePos)<lightEnds()*lightEnds();
        if(behindCamera) uv=-1;
        else if(!(z>.01 && z<zFar)) {
            if((flags&8196u)==8196u && dot(surfacePos,surfacePos)>.0196*zFar*zFar) {
                float4 unused;
                float4 air=distantLight(surfacePos,unused);
                if(air.a>0) return air;
            }
            return unmatched(int2(p.xy),local,d);
        }
        else uv=.5+map*surfacePos.xy/z;
    }
    // Keep the transition continuous where the narrower desktop lens
    // ends. The receiver remains real geometry beyond the source lens.
    float margin=.5-max(abs(uv.x-.5),abs(uv.y-.5));
    // The dense pass may have replaced the material AND depth since
    // measurement. Such a pixel already owns the winning source colour.
    bool recovered=(flags&1024u)!=0 && winners.Load(int3(int2(p.xy),0))!=0;
    bool carry=(flags&512u)!=0 && !reconstructed && !recovered && d>0;
    if(!inside(uv) && !carry) return unmatched(int2(p.xy),local,d);
    float sourceZ=readZ(uv);
    bool matched=agrees(sourceZ,z);
#ifdef LIGHT_HALF
    // The game shows this place. The few of these pixels that need an estimate
    // all the same, on streaks at a grazing angle, make their own.
    if(!carry || (matched && margin>=.035)) {discard;return 0;}
#endif
    float3 extension=0;
    float3 plain=0;
    float coarse=0;
    float2 dx=0,dy=0;
    bool displacedWater=false,measuredSheet=false;
    [branch] if(!reconstructed && d>0 && z>.08 && estimateWater()) {
        float3 hit=origin+ray*(.08/d);
        float height=axisY.w+dot(float3(hit.xy,-hit.z),worldUp);
        [branch] if(abs(height)<=1.25) {
            Receiver sheet=receiver(int2(p.xy),d,local,hit);
            displacedWater=waterSheet(sheet,sourceZ,height,z,!inside(uv));
            // At the bank the shallow bottom passes the normal 1%
            // solid-depth test. Use the measured game pixel there too.
            // A fitted diffuse gain is invalid for a reflection input.
            measuredSheet=matched && (displacedWater || abs(height)<.035) &&
                abs(dot(sheet.normal,float3(worldUp.xy,-worldUp.z)))>.96;
            if(measuredSheet) carry=false;
            if(displacedWater && !inside(uv) && (flags&4u)!=0) {
                float4 estimate=measuredWater(uv.x,z);
                if(estimate.a>0) return float4(displayColor(estimate.rgb),1);
                // A downward glance can put the entire surface below
                // the desktop lens. Widen only the reflected colour
                // estimate, never the range of eligible geometry.
                float4 wide=0;
                [loop] for(int k=1;k<BAND_WIDTH;k++) wide+=skyBands.Load(int3(k,3,0));
                if(wide.a>0) return float4(displayColor(wide.rgb/wide.a),1);
                // With no water anywhere in the source image, the
                // remaining measured incident light is the outdoor sky.
                // Limit this last resort to the mean plane. No material
                // input from the water shader represents diffuse colour.
                if(abs(height)<.035) {
                    float3 direction=normalize(ray);
                    float3 up=float3(worldUp.xy,-worldUp.z);
                    float4 sky=skyEstimate(reflect(direction,up),map);
                    if(sky.a==0) sky=skyBands.Load(int3(0,3,0));
                    if(abs(sky.a)>0) {
                        skyPixel=true;
                        float grazing=1-saturate(-dot(direction,up));
                        float reflectance=.02+.98*pow(grazing,5);
                        return float4(displayColor(sky.rgb*reflectance),1);
                    }
                }
            }
        }
    }
)hlsl"
R"hlsl(
    // At an alpha-tested edge, a tiny stereo shift can land the centre
    // sample behind an object whose native depth both eyes still own.
    // Search the support of a single desktop texel in each direction.
    // Keep the ordinary depth and effect-ownership test on every tap.
    // A closer obstruction is a real disocclusion, never a licence to
    // fetch an adjacent foreground colour.
    bool rim=carry && !matched && !displacedWater && inside(uv) && z>.08 && sourceZ*zFar>z;
    int2 at=int2(p.xy);
    Receiver r=(Receiver)0;
    // A displaced receiver can be either nearer or farther than the
    // desktop sample. Choosing between raw material and measured light
    // by the sign of that error draws the desktop silhouette across it.
    // A neutral reference lets us light the eye's own geometry in both
    // cases. The material must pass the same plane tests inside relight.
    bool independent=carry && !displacedWater && (z>.08 || behindCamera) && (flags&8192u)!=0;
#ifndef LIGHT_HALF
    // Separated opaque colour only. Do not use this for reflections,
    // grazing the lens edge, or the half-size illumination estimates.
)hlsl"
GW2VR_LIGHT_SECTION(eyeArea_)
R"hlsl(    [branch] if(independent && z>1 && margin>=.035 && (flags&33554432u)!=0) {
        areaNow=subpixelCoverage(uv,z,.08/d,local);
        if(areaNow.w>=1) return float4(areaNow.rgb,1);
    }
#endif
)hlsl"
GW2VR_LIGHT_SECTION(eyeReceiverTest_)
R"hlsl(    if(carry && (independent || matched || rim || sourceZ*zFar<z*1.07 || margin<=0)) {
)hlsl"
GW2VR_LIGHT_SECTION(eyeReceiver_)
R"hlsl(        r=receiver(at,d,local,origin+ray*(.08/d));
        dx=r.dx;dy=r.dy;
        coarse=(flags&4u)!=0 ? r.coarse : 0;
        if((flags&4u)==0) r.detail=0;
    }
    // Evaluate depth at the actual centre of each source ray. Comparing
    // all taps against one z accepts every third row of a grazing floor
    // when the eye is three times higher than the camera. Limit the fit
    // to one continuous surface and never extrapolate through its horizon.
    float2 dz=0;
    float centerZ=z;
    if(carry && !displacedWater && inside(uv) && z>.08) {
        float facing=dot(r.normal,r.hit);
        if(abs(facing)>1.e-5*z) {
            float2 gradient=r.normal.xy*float2(2,-2)*lens*(z/facing)/sourceSize;
            if(all(abs(gradient)<.08)) {
                dz=gradient;
                centerZ=z/(1+dot(dz,.5-frac(uv*sourceSize)));
)hlsl"
GW2VR_LIGHT_SECTION(eyeFootprint_)
R"hlsl(                matched=agrees(sourceZ,centerZ);
                rim=!matched && sourceZ*zFar>centerZ;
            }
        }
    }
    // A single ownership-aware footprint, shared by direct and rim
    // samples. No colour samples in the true disocclusion path.
#ifdef LIGHT_HALF
    if(!independent || (matched && coarse<=0 && margin>=.035)) {discard;return 0;}
#endif
    float4 samples=0;
    float missing=0;
    [branch] if(matched || rim) {
        [branch] if(rim || z<=0 || !sampleWhole(uv,z,dx,dy,dz,samples)) {
            bool local=independent && !measuredSheet;
            // A single continuous footprint across a depth edge. An
            // opaque eye receiver already has its own lighting. Reaching
            // farther into the background only when the centre misses
            // makes a bright neighbour turn on and off with each sway.
            bool wide=rim && !local;
            samples=sampleReceiver(uv,z,wide?float2(2.5,0):dx,wide?float2(0,2.5):dy,dz,local);
            if(local) {
                // Alpha is the unnormalised area belonging to this
                // surface. sampleWhole's fast path already owns it all.
                float2 span=clamp(sqrt(dx*dx+dy*dy),1.,3.);
                missing=1-smoothstep(.08,.96,samples.a/(span.x*span.y));
                coarse=max(coarse,missing);
            }
        }
        if(rim) matched=samples.a>.06;
        else if(independent && !measuredSheet && samples.a<=0) matched=false;
    }
    if(carry && (independent || matched || sourceZ*zFar<z*1.07 || margin<=0)) {
        // What the eye knows of this place from the scene before is enough
        // for a pair in between. The estimate costs a hundred look-ups.
        float4 then=0;
#ifndef LIGHT_HALF
        [branch] if(independent && keepReuse>0 && (!matched || coarse>0 || margin<.035))
            then=recallLight(r.hit,dot(abs(r.slope),1));
#endif
        bool needsEstimate=!matched || coarse>0 || margin<.035;
#ifdef LIGHT_FIRST
        // Never compile the general search into the leading pass.
        // The second program already draws every unfinished pixel.
)hlsl"
GW2VR_LIGHT_SECTION(eyeDefer_)
R"hlsl(        [branch] if(needsEstimate && then.a<=0) {discard;return 0;}
)hlsl"
GW2VR_LIGHT_SECTION(eyeRecall_)
R"hlsl(#endif
        // This receiver has exactly one material and one lamp solution.
        // Compute it at most once, before the estimate and history paths
        // diverge. The sparse grid carries no shadow or material colour.
        [branch] if(needsEstimate || (independent && keepSpare.y>0))
            plain=plainAt(r,at);
        [branch] if(then.a>0) {
            extension=lightBy(plain,then.rgb);
            if(keepSpare.z<=0) {
                keptWhy=float3(saturate((then.a-.01)/.99),0,0);
                if(!matched) return float4(extension,1);
            }
        } else if(needsEstimate) {
#ifndef LIGHT_FIRST
)hlsl"
GW2VR_LIGHT_SECTION(eyeEstimate_)
R"hlsl(            float supported;
            extension=relight(r,plain,matched,supported);
            [branch] if(independent && (flags&4u)!=0 && dot(r.hit,r.hit)>.0196*zFar*zFar) {
                float4 limits;
                float4 air=distantLight(r.hit,limits);
                // Very distant tiles include additive scattering. A gain
                // transferred between different diffuse materials can put
                // an unobserved channel many deviations outside its range.
                // Bound only the extrapolated light, never a measured pixel.
                float3 mean=sqrt(max(0,air.rgb));
                float3 delta=sqrt(max(0,extension))-mean;
                float3 width=2*max(.015,limits.rgb);
                float3 estimate=mean+delta*width*rsqrt(width*width+delta*delta);
                // Inside the desktop lens a well-sampled plane may hide
                // fine eye-only detail behind a lower-resolution reference.
                // Preserve that detail. The range bound is for extrapolation
                // past the last observed ray, with a continuous transition.
                extension=lerp(extension,estimate*estimate,limits.a*smoothstep(0,.035,-margin));
                extension=lerp(extension,air.rgb,air.a);
            }
            coarse=max(missing,coarse*supported);
            [branch] if(independent && inside(uv) && !matched && sourceZ*zFar<centerZ)
                extension=saturate(joinMeasured(at,d,r,uv,z,dz,eyeMaterial.Load(int3(at,0)).rgb,extension));
#endif
        }
#ifdef LIGHT_HALF
        if(matched && coarse<=0 && margin>=.035) {discard;return 0;}
        halfNow=settleEstimate(r,at,lightRatio(plain,extension));
        return 0;
#endif
        if(!inside(uv)) return float4(independent?rememberLight(r,plain,extension,0,false):extension,1);
    }
)hlsl"
R"hlsl(
    // Apply the same footprint rule when a moving object exposes a
    // historical source colour. Otherwise the outline reappears for one
    // frame as a different texture mip inside the newly revealed region.
    [branch] if(carry && !matched && coarse<1 && (independent || (sourceZ>0 && sourceZ*zFar<z)) &&
                previous[0].projection.w>0) {
        float3 hit=origin+ray*(.08/d);
        float4 known=observeReceiver(hit,r.normal,previous[0],recentColor,recentDepth);
        [branch] if(known.w<1 && previous[1].projection.w>0) {
            float4 older=observeReceiver(hit,r.normal,previous[1],baselineColor,baselineDepth);
            float other=older.w*(1-known.w);
            if(other>0) {
                known.rgb=(known.rgb*known.w+older.rgb*other)/(known.w+other);
                known.w+=other;
            }
        }
        if(known.w>0) {
            [branch] if(r.detail>0) known.rgb=saturate(known.rgb*fineTexture(at,d,r));
            float share=(1-coarse)*known.w;
            known.rgb=lerp(extension,known.rgb,share);
            return float4(independent?rememberLight(r,plain,known.rgb,share,true):known.rgb,1);
        }
    }
    if(!matched) {
        // The opaque depth can be the bottom of a lake. Test the native
        // eye surface itself against the horizontal water plane in metres.
        // Sample the game's pre-HUD reflection at the ray/plane intersection.
        if(estimateWater() && d>0 && !reconstructed && z>.08) {
            float3 hit=origin+ray*(.08/d);
            float height=axisY.w+dot(float3(hit.xy,-hit.z),worldUp);
            if(displacedWater || abs(height)<.025+min(.11,.00014*z)) {
                // At a shoreline the source camera can see a house where
                // one eye sees water. Search along the line of constant
                // plane depth. Reject every tap in front of that plane.
                float2 across=float2(worldUp.y*lens.y,worldUp.x*lens.x);
                across/=max(.001,length(across));
                float2 sampleUV=uv;
                float original=readZ(uv);
                bool visible=original*zFar>=z*.985 && original<.998;
                // If a near occluder covers most of the water, a single
                // surviving texel makes the occluder's outline visible on
                // the reflection. Use verified underwater rays in adjacent
                // columns when the eye and source are far apart.
                if((flags&4u)!=0 && dot(origin,origin)>1 && z>12) {
                    float cover=nearCover(uv,z);
                    if(!visible && original*zFar<z*.48) cover=1;
                    if(cover>0) {
                        float4 tint=measuredWater(uv.x,z);
                        if(tint.w>0) {
                            float3 color=tint.rgb/tint.w;
                            if(visible) {
                                float3 raw=world.Load(int3(int2(uv*sourceSize),0)).rgb;
                                if(all(isfinite(raw))) color=lerp(linearColor(raw),color,cover*.65);
                            }
                            return float4(displayColor(color),1);
                        }
                    }
                }
                [loop] for(int i=1;!visible && i<=512;i*=2) {
                    float2 offset=across*(i/2048.0);
                    float2 a=uv+offset,b=uv-offset;
                    float da=readZ(a),db=readZ(b);
                    bool validA=da*zFar>=z*1.005 && da<.998;
                    bool validB=db*zFar>=z*1.005 && db<.998;
                    if(validA || validB) {
                        sampleUV=validA?a:b;
                        visible=true;
                    }
                }
                // Foreground grass can hide an entire row. Stay on the
                // measured plane when checking slightly farther rays.
                [loop] for(int j=1;!visible && j<=32;j*=2) {
                    float2 test=uv+float2(0,-j/2048.0);
                    float3 probeRay=float3((test-.5)/map,1);
                    float h=-dot(probeRay,worldUp);
                    float behind=readZ(test)*zFar;
                    if(h>0 && behind*h>axisY.w*1.01 && behind<zFar*.998) {
                        visible=true;
                        sampleUV=test;
                    }
                }
                if(visible) {
                    float3 value=world.Load(int3(int2(sampleUV*sourceSize),0)).rgb;
                    if(all(isfinite(value))) return float4(displayColor(linearColor(value)),1);
                }
                if((flags&4u)!=0) {
                    int column=1+int(uv.x*(BAND_WIDTH-1));
                    float4 mean=0;
                    [loop] for(int s=0;s<=18;s++) {
                        int offset=(s%2==0?1:-1)*((s+1)/2);
                        int tap=column+offset;
                        if(tap<=0 || tap>=BAND_WIDTH) continue;
                        mean+=skyBands.Load(int3(tap,3,0));
                        if(mean.w>=3) break;
                    }
                    if(mean.w>0) return float4(displayColor(mean.rgb/mean.w),1);
                }
            }
        }
        // Without a neutral measurement retain the conservative bound
        // on the old eye-only estimate. Never transfer mismatched colour.
        if(independent || (carry && sourceZ>0 && sourceZ*zFar<z*1.07))
            return float4(independent?rememberLight(r,plain,extension,0,false):extension,1);
        return unmatched(int2(p.xy),local,d);
    }
    // Check depth and transparent ownership for every source texel.
    // Never integrate an effect, an occluder or a previous headset frame
    // into the colour of a different surface.
    if(samples.a<=0) return unmatched(int2(p.xy),local,d);
    float3 rgb=samples.rgb;
    // The magnification and edge fades below expose an underlying
    // diffuse texture. A measured reflection has no such underlay.
    if(measuredSheet) return float4(displayColor(rgb),1);
    float alpha=1;
    if((flags&4u)!=0) {
        float2 edge=min(uv,1-uv);
        float distanceToEdge=min(edge.x,edge.y);
        // Only feather verified material lighting. A newly reconstructed
        // foreground surface must remain opaque over more distant geometry.
        if(!reconstructed) {
            float edgeBlend=smoothstep(0,.035,distanceToEdge);
            if(carry) {
                [branch] if(r.detail>0) rgb=saturate(rgb*fineTexture(at,d,r));
                // The next triangle may be just steep enough to keep the
                // game's pixel. Leave it only where both agree, or the
                // edge between them shows.
                [branch] if(coarse>0) {
                    float3 gap=abs(extension-rgb)/(extension+rgb+.012);
                    // On a silhouette the pixel is partly another surface.
                    float whole=1-smoothstep(.002,.007,abs(sourceZ*zFar-centerZ)/centerZ);
                    float2 span=clamp(sqrt(dx*dx+dy*dy),1.,3.);
                    whole*=smoothstep(.6,1,samples.a/(span.x*span.y));
                    // A depth match on one row does not give it the
                    // missing resolution. Preserve the angle limit even
                    // when this texel differs sharply from the eye.
                    float restore=whole*smoothstep(.08,.25,max(gap.r,max(gap.g,gap.b)));
                    coarse=lerp(coarse,min(coarse,max(missing,r.tangentRisk)),restore);
                }
                rgb=lerp(extension,rgb,edgeBlend*(1-coarse));
                if(independent) rgb=rememberLight(r,plain,rgb,edgeBlend*(1-coarse),false);
            }
            else alpha=edgeBlend;
        }
#if !defined(DENSE_LIGHT) || defined(LIGHT_FIRST)
        else if(d==0 && z==0 && distanceToEdge<.035) {
            float4 observed=0;
            if((flags&320u)==320u && uv.y<.5) observed=paintedSky(ray);
            rgb=skyTransition(skyShown(rgb),ray,map,observed);
            skyPixel=true;
        }
#endif
        if((flags&256u)!=0 && d>0 && !reconstructed) {
            // A backward look can put the game camera 25 m behind the
            // eye. Keep the native texture when a single source sample
            // would replace several nearby eye texels. Normalise by the
            // angular resolution of each image, including asymmetric FOV.
            float2 span=float2(tangents.y-tangents.x,tangents.w-tangents.z);
            float2 footprint=(2*lens*targetSize)/(span*sourceSize);
            float magnification=(z*d/.08)*max(footprint.x,footprint.y);
            if(!carry) alpha*=1-smoothstep(1.10,1.85,magnification);
            if((flags&512u)==0 && z>12 && dot(origin,origin)>1)
                alpha*=1-nearCover(uv,z);
        }
    }
    return float4(displayColor(rgb),alpha);
}
#ifdef LIGHT_HALF
// Everything the game's picture does not show is estimated here once per scene
// for every second pixel in each direction, and only the ratio of light to
// plain material is kept. The eye's own pixels keep their own texture.
struct LightHalf {float4 light:SV_Target0;float depth:SV_Target1;};
LightHalf ps(float4 p:SV_Position) {
    int2 at=min(int2(p.xy)*int(keepSpare.z)+(int(keepSpare.z)-1)/2,int2(targetSize)-1);
    LightHalf o;
    lightEye(float4(at+.5,p.zw));
    if(halfNow.a<=0) discard;
    o.light=halfNow;
    o.depth=nativeDepth.Load(int3(at,0));
    return o;
}
#else
// The first of two passes also marks what it finished in a private depth
// picture. The second pass is the plain program behind a depth test.
#ifdef LIGHT_FIRST
struct LightFirst {float4 colour:SV_Target0;float4 kept:SV_Target1;float depth:SV_Depth;};
LightFirst ps(float4 p:SV_Position) {
    LightFirst o;
    loadSkyCurve();
    o.colour=lightEye(p);
    o.colour.rgb=lerp(o.colour.rgb,areaNow.rgb,areaNow.w);
    [branch] if(skyPixel) o.colour.rgb=skyScene(o.colour.rgb);
    o.kept=keptNow;
    if(keepSpare.x>0) o.colour=float4(keptWhy,1);
)hlsl"
GW2VR_LIGHT_SECTION(eyeMark_)
R"hlsl(    o.depth=1;
)hlsl"
GW2VR_LIGHT_SECTION(eyeTail_)
R"hlsl(    return o;
}
#else
struct LightWhole {float4 colour:SV_Target0;float4 kept:SV_Target1;};
LightWhole ps(float4 p:SV_Position) {
    LightWhole o;
    loadSkyCurve();
    o.colour=lightEye(p);
    o.colour.rgb=lerp(o.colour.rgb,areaNow.rgb,areaNow.w);
    [branch] if(skyPixel) o.colour.rgb=skyScene(o.colour.rgb);
    o.kept=keptNow;
    if(keepSpare.x>0) o.colour=float4(keptWhy,1);
    return o;
}
#endif
#endif
)hlsl"
#include "PoseLighting.hlsli"
    ;
#undef GW2VR_LIGHT_SECTION
#if defined(GW2VR_BAKE_SHADERS) || defined(GW2VR_TEST_SPARSE_LIGHT)
    static std::string lightingSource(bool writer,bool reader) {
        std::string s=sharedLight_;
        if(writer)s+="static uint why=0;\nRWTexture2D<uint4> savedTap:register(u4);\n";
        s+=halfDeclaration_;
        if(reader)s+="Texture2D<uint4> savedTap:register(t124);\n";
        s+=eyeRay_;
        if(reader)s+=
#include "LightCarryReceiver.hlsli"
            ;
        else s+=eyeOrigin_;
        s+=eyeArea_;
        s+=reader?"    {\n":eyeReceiverTest_;
        s+=eyeReceiver_;
        if(reader) {
            s+=
#include "LightCarryFootprint.hlsli"
                ;
        } else {
            s+=eyeFootprint_;
            if(writer)s+=
#include "LightCarryWrite.hlsli"
                ;
            else s+=eyeDefer_;
            s+=eyeRecall_;
        }
        s+=eyeEstimate_;
        s+=writer?"    o.depth=why ? float(why)/65535. : 1.;\n":eyeMark_;
        s+=eyeTail_;
        return s;
    }
    static const char* ordinarySource() {
        static const std::string s=lightingSource(false,false);
        return s.c_str();
    }
#else
    static constexpr const char* ordinarySource() {return code_;}
#endif
#ifdef GW2VR_BAKE_SHADERS
public:
    static ComPtr<ID3DBlob> compileCarry(const char* name,const char* target) {
        const bool first=!std::strcmp(name,"writer");
        const bool opaque=!std::strcmp(name,"readOpaque");
        if(!first && !opaque && std::strcmp(name,"read"))throw std::runtime_error("Unknown light carry stage");
        // The writer is general even before refraction. b0 bit 4096
        // selects the identical water condition used in the opaque PS.
        const auto source=lightingSource(first,!first);
        const D3D_SHADER_MACRO write[]={{"LIGHT_FIRST","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO before[]={{"BEFORE_REFRACTION","1"},{nullptr,nullptr}};
        ComPtr<ID3DBlob> code,errors;
        if(FAILED(D3DCompile(source.data(),source.size(),"LightContinuation",first?write:opaque?before:nullptr,
                       nullptr,"ps",target,D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors)))
            throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):"Carry shader");
        return code;
    }
#endif
    static ComPtr<ID3DBlob> compile(const char* name,const char* target) {
#ifdef GW2VR_FIXED_SHADERS
#ifdef GW2VR_TEST_EFFECT_ROUTE
        if(!std::strcmp(name,"effectResolve"))
            return baked::effectTrial(name,target);
#endif
#if defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_TEST_SPARSE_LIGHT) || defined(GW2VR_TEST_DENSE_LIGHT)
        if(!std::strncmp(name,"surface",7))
            return baked::surfaceTrial(name,target);
#endif
        return baked::lighting(name,target);
#else
        ComPtr<ID3DBlob> code,err;
        const D3D_SHADER_MACRO opaque[]={{"BEFORE_REFRACTION","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO batched[]={{"BATCHED_GAIN","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO rows[]={{"BATCHED_GAIN","1"},{"ROW_GAIN","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO columns[]={{"BATCHED_GAIN","1"},{"COOPERATIVE_GAIN","1"},{nullptr,nullptr}};
        const bool perColumn=std::strcmp(name,"measureColumns")==0;
        const bool perRow=std::strcmp(name,"measureRowGain")==0;
        const bool neutral=perRow || std::strcmp(name,"measureNeutralGain")==0;
        const D3D_SHADER_MACRO leading[]={{"BEFORE_REFRACTION","1"},{"LIGHT_FIRST","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO generalLeading[]={{"LIGHT_FIRST","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO halves[]={{"BEFORE_REFRACTION","1"},{"LIGHT_HALF","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO generalHalves[]={{"LIGHT_HALF","1"},{nullptr,nullptr}};
        const bool half=std::strcmp(name,"opaqueHalfPS")==0,generalHalf=std::strcmp(name,"halfPS")==0;
        const bool first=std::strcmp(name,"opaqueFirstPS")==0,generalFirst=std::strcmp(name,"firstPS")==0;
        const bool before=first || std::strcmp(name,"opaquePS")==0;
        const D3D_SHADER_MACRO effect[]={{"EFFECT_ONLY","1"},{nullptr,nullptr}};
        const bool scatterFx=std::strcmp(name,"effectScatter")==0,resolveFx=std::strcmp(name,"effectResolve")==0;
        const bool surfaceFirst=!std::strcmp(name,"surfaceFirst") || !std::strcmp(name,"surfaceOpaqueFirst");
        const bool surfaceOpaque=!std::strcmp(name,"surfaceOpaqueFirst") || !std::strcmp(name,"surfaceOpaqueRest");
        const bool surface=surfaceFirst || surfaceOpaque || !std::strcmp(name,"surfaceRest");
        if(surface) {
            D3D_SHADER_MACRO defines[4]{{"DENSE_LIGHT","1"}};
            unsigned n=1;
            if(surfaceOpaque)defines[n++]={"BEFORE_REFRACTION","1"};
            if(surfaceFirst)defines[n++]={"LIGHT_FIRST","1"};
            const HRESULT built=D3DCompile(ordinarySource(),std::strlen(ordinarySource()),"LitStereo",defines,nullptr,
                                           "ps",target,D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&err);
            if(FAILED(built))throw std::runtime_error(err?static_cast<const char*>(err->GetBufferPointer()):"Surface lighting");
            return code;
        }
        const HRESULT hr=D3DCompile(ordinarySource(),std::strlen(ordinarySource()),"LitStereo",scatterFx || resolveFx?effect:perColumn?columns:perRow?rows:neutral?batched:half?halves:generalHalf?generalHalves:first?leading:generalFirst?generalLeading:before?opaque:nullptr,nullptr,
                                   scatterFx?"scatter":resolveFx?"resolveCoverage":neutral?"measureGain":before || generalFirst || half || generalHalf?"ps":name,target,
                                   D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&err);
        if(FAILED(hr)) throw std::runtime_error(err?static_cast<const char*>(err->GetBufferPointer()):
                                                "Compile stereo lighting");
        return code;
#endif
    }
    bool owns(ID3D11DeviceChild* child) const {
        ComPtr<ID3D11Device> owner;
        if(child) child->GetDevice(&owner);
        return device_ && owner.Get()==device_.Get();
    }
    bool textureSize(ID3D11View* view,UINT& w,UINT& h) const {
        if(!owns(view)) return false;
        ComPtr<ID3D11Resource> resource;
        ComPtr<ID3D11Texture2D> tex;
        view->GetResource(&resource);
        if(!resource || FAILED(resource.As(&tex))) return false;
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        w=d.Width;h=d.Height;
        return w && h && d.SampleDesc.Count==1 && d.ArraySize==1;
    }
    bool texture(ID3D11View* view,UINT w,UINT h) const {
        UINT width{},height{};
        return textureSize(view,width,height) && width==w && height==h;
    }
    DXGI_FORMAT format(ID3D11ShaderResourceView* srv,UINT w,UINT h) const {
        if(!texture(srv,w,h)) return DXGI_FORMAT_UNKNOWN;
        D3D11_SHADER_RESOURCE_VIEW_DESC d{};
        srv->GetDesc(&d);
        return d.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D && d.Texture2D.MostDetailedMip==0 ?
            d.Format : DXGI_FORMAT_UNKNOWN;
    }
    static bool valid(const Eye& eye) {
        float norm=0;
        for(float x:eye.position) if(!std::isfinite(x)) return false;
        for(float x:eye.orientation) norm+=x*x;
        return std::abs(norm-1)<.001f && eye.left<eye.right && eye.down<eye.up &&
            std::isfinite(eye.right-eye.left) && std::isfinite(eye.up-eye.down);
    }
    static bool lightAxes(Constants& data,const good_render::Camera& camera) {
        good_render::Camera world{};
        world.front[2]=world.up[1]=1;
        CameraDelta basis;
        if(!relativeCamera(camera,world,basis)) return false;
        for(unsigned i=0;i<3;++i) {
            data.axisX[i]=basis.rotation[i];
            data.axisY[i]=basis.rotation[3+i];
            data.axisZ[i]=basis.rotation[6+i];
            data.sceneOrigin[i]=camera.position[i];
        }
        return true;
    }
    bool preparePlanes() noexcept {
        if(planes_.attempted) return planes_.light!=nullptr;
        planes_.attempted=true;
        try {
            auto code=compile("reducePlanes","cs_5_0");
            if(FAILED(device_->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,
                                                   &planes_.reduce))) return false;
            code=compile("refinePlanes","cs_5_0");
            if(FAILED(device_->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,
                                                   &planes_.refine))) return false;
            code=compile("settleLight","cs_5_0");
            if(FAILED(device_->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,
                                                   &planes_.settle))) return false;
            D3D11_BUFFER_DESC d{};
            d.StructureByteStride=4*sizeof(INT);
            d.ByteWidth=2*27*160*10*d.StructureByteStride;
            d.BindFlags=D3D11_BIND_UNORDERED_ACCESS|D3D11_BIND_SHADER_RESOURCE;
            d.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            ComPtr<ID3D11Buffer> stats;
            if(FAILED(device_->CreateBuffer(&d,nullptr,&stats)) ||
               FAILED(device_->CreateUnorderedAccessView(stats.Get(),nullptr,&planes_.sums)) ||
               FAILED(device_->CreateShaderResourceView(stats.Get(),nullptr,&planes_.light))) return false;
            return true;
        } catch(...) {return false;}
    }
    void reducePlanes(ID3D11DeviceContext* ctx,UINT w,UINT h) {
        const UINT zero[4]{};
        ctx->ClearUnorderedAccessViewUint(planes_.sums.Get(),zero);
        ctx->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ctx->CSSetShader(planes_.reduce.Get(),nullptr,0);
        ID3D11ShaderResourceView* inputs[]{gainSRV_.Get(),ambientSRV_.Get()};
        ctx->CSSetShaderResources(11,2,inputs);
        ctx->CSSetShaderResources(21,1,receiverSRV_.GetAddressOf());
        ctx->CSSetUnorderedAccessViews(6,1,planes_.sums.GetAddressOf(),nullptr);
        ctx->Dispatch((w+63)/64,(h+63)/64,1);
        // The first dispatch publishes the observations for the whole
        // neutral image. Reweight once here, shared by both eyes.
        ctx->CSSetShader(planes_.refine.Get(),nullptr,0);
        ctx->Dispatch((w+63)/64,(h+63)/64,1);
        ctx->CSSetShader(planes_.settle.Get(),nullptr,0);
        ctx->Dispatch(1,1,1);
        ID3D11UnorderedAccessView* none=nullptr;
        ID3D11ShaderResourceView* empty=nullptr;
        ctx->CSSetUnorderedAccessViews(6,1,&none,nullptr);
        ID3D11ShaderResourceView* emptyPair[2]{};
        ctx->CSSetShaderResources(11,2,emptyPair);
        ctx->CSSetShaderResources(21,1,&empty);
        ctx->CSSetShader(nullptr,nullptr,0);
    }
    void retainNeutral() noexcept {
        if(neutralPair_.unavailable || !materialCopy_) return;
        if(!neutralPair_.image) {
            ComPtr<ID3D11Texture2D> other;
            if(!makeLightMaterial(device_.Get(),materialWidth_,materialHeight_,materialFormat_,
                    other,neutralPair_.view,neutralPair_.target)) {
                neutralPair_={};neutralPair_.unavailable=true;
                return;
            }
            neutralPair_.image=std::move(other);
        }
        neutralPair_.image.Swap(materialCopy_);
        neutralPair_.view.Swap(materialSRV_);
        neutralPair_.target.Swap(materialRT_);
        reference_.neutral=neutralPair_.view;
    }
    // The light memory of both eyes (src/LightMemory.h). It is read by every
    // pair and written once per scene, so that a picture carried along is
    // sampled again 15 times a second and not 90.
    struct Memory {
        struct Constants {float axes[3][4]{},tangents[4]{},size[2]{},glide{},fade{},reuse{},spare[3]{};};
        static_assert(sizeof(Constants)==96);
        struct Kept {
            ComPtr<ID3D11ShaderResourceView> light,depth;
            ComPtr<ID3D11RenderTargetView> lightTarget,depthTarget;
        };
        struct Side {
            Kept kept[2];
            unsigned now{};
            bool known{};
            Eye eye;
            FrameInfo info{};
        } side[2];
        ComPtr<ID3D11PixelShader> keep;
        ComPtr<ID3D11BlendState> blend;
        ComPtr<ID3D11Buffer> constants;
        ComPtr<ID3D11ShaderResourceView> left;
        ComPtr<ID3D11RenderTargetView> leftTarget;
        UINT width{},height{},refused{};
        // The scene of this pair, the previous scene and whether this is a repeat.
        decltype(FrameInfo::sequence) scene{},before{};
        bool repeated{};
    } memory_;
    bool prepareMemory(UINT w,UINT h) noexcept {
        auto& m=memory_;
        if(!m.keep || !m.blend) return false;
        if(m.width==w && m.height==h) {
            if(m.left) return true;
            if(m.refused && --m.refused) return false;
        }
        for(auto& s:m.side) s={};
        m.left.Reset();m.leftTarget.Reset();
        m.width=w;m.height=h;m.refused=400; // asked again some seconds later
        const auto make=[&](UINT width,UINT height,DXGI_FORMAT format,ComPtr<ID3D11ShaderResourceView>& view,ComPtr<ID3D11RenderTargetView>& target) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=width;d.Height=height;d.Format=format;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
            ComPtr<ID3D11Texture2D> t;
            return SUCCEEDED(device_->CreateTexture2D(&d,nullptr,&t)) &&
                SUCCEEDED(device_->CreateShaderResourceView(t.Get(),nullptr,&view)) &&
                SUCCEEDED(device_->CreateRenderTargetView(t.Get(),nullptr,&target));
        };
        if(!m.constants) {
            D3D11_BUFFER_DESC b{};
            b.ByteWidth=sizeof(Memory::Constants);b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
            if(FAILED(device_->CreateBuffer(&b,nullptr,&m.constants))) return false;
        }
        for(auto& s:m.side) for(auto& k:s.kept)
            if(!make((w+1)/2,(h+1)/2,DXGI_FORMAT_R16G16B16A16_FLOAT,k.light,k.lightTarget) ||
               !make((w+1)/2,(h+1)/2,DXGI_FORMAT_R32G32_FLOAT,k.depth,k.depthTarget)) {for(auto& x:m.side) x={};return false;}
        if(!make(w,h,DXGI_FORMAT_R16G16B16A16_FLOAT,m.left,m.leftTarget)) {for(auto& x:m.side) x={};m.left.Reset();return false;}
        return true;
    }
    // The estimates of both eyes at half their resolution (live switch
    // half-estimates): made once per scene, read by all its pairs.
    struct Halves {
        struct Side {
            ComPtr<ID3D11ShaderResourceView> light,depth;
            ComPtr<ID3D11RenderTargetView> lightTarget,depthTarget;
            bool known{},prior{};
            Layer layer{};
            Eye eye;
            FrameInfo info{};
        } side[2],spare;
        ComPtr<ID3D11PixelShader> opaque,general;
        ComPtr<ID3D11Buffer> constants;
        UINT width{},height{},refused{};
        uint64_t scene{};
        Eye first; // the left eye in the first pair of the scene, for the count
        static constexpr UINT step=2; // 3 shows steps on the edges of shadows
        UINT across() const noexcept {return (width+step-1)/step;}
        UINT down() const noexcept {return (height+step-1)/step;}
    } halves_;
    bool prepareHalves(UINT w,UINT h) noexcept {
        auto& m=halves_;
        if(!m.opaque || !m.general || !switches::halfEstimates.on()) return false;
        if(m.width==w && m.height==h) {
            if(m.side[1].depth) return true;
            if(m.refused && --m.refused) return false;
        }
        for(auto& s:m.side) s={};
        m.spare={};
        m.width=w;m.height=h;m.refused=400;
        if(!m.constants) {
            D3D11_BUFFER_DESC b{};
            b.ByteWidth=sizeof(Memory::Constants);b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
            if(FAILED(device_->CreateBuffer(&b,nullptr,&m.constants))) return false;
        }
        const auto make=[&](DXGI_FORMAT format,ComPtr<ID3D11ShaderResourceView>& view,ComPtr<ID3D11RenderTargetView>& target) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=m.across();d.Height=m.down();d.Format=format;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
            ComPtr<ID3D11Texture2D> t;
            return SUCCEEDED(device_->CreateTexture2D(&d,nullptr,&t)) &&
                SUCCEEDED(device_->CreateShaderResourceView(t.Get(),nullptr,&view)) &&
                SUCCEEDED(device_->CreateRenderTargetView(t.Get(),nullptr,&target));
        };
        for(auto& s:m.side) if(!make(DXGI_FORMAT_R16G16B16A16_FLOAT,s.light,s.lightTarget) || !make(DXGI_FORMAT_R32_FLOAT,s.depth,s.depthTarget)) {
            for(auto& x:m.side) x={};
            return false;
        }
        // A single unshared destination rotates between the two eyes.
        // Allocation failure leaves the single-scene implementation intact.
        auto& t=m.spare;
        if(!make(DXGI_FORMAT_R16G16B16A16_FLOAT,t.light,t.lightTarget) ||
           !make(DXGI_FORMAT_R32_FLOAT,t.depth,t.depthTarget)) t={};
        return true;
    }
    // What this eye may read of its last scene. False: nothing fits.
    bool recall(const FrameInfo& f,unsigned index,Memory::Constants& c) noexcept {
        return recall(f,memory_.side[index],(memory_.width+1)/2,(memory_.height+1)/2,c);
    }
    template<class Side> bool recall(const FrameInfo& f,Side& s,UINT width,UINT height,Memory::Constants& c) noexcept {
        // The time between the two scenes. Pairs can follow each other faster
        // or slower than the game's pictures.
        const double age=f.capturedMs>s.info.capturedMs?double(f.capturedMs-s.info.capturedMs)*.001:0;
        CameraDelta delta;
        if(!s.known || s.info.capturedMs>f.capturedMs || age>1.5 || s.info.map!=f.map ||
           s.info.generation!=f.generation || s.info.width!=f.width ||
           s.info.height!=f.height || !relativeCamera(f.camera,s.info.camera,delta)) {s.known=false;return false;}
        // Row vectors: capture now -> capture then (both z forward) -> eye then.
        const auto* q=s.eye.orientation;
        const float x=q[0],y=q[1],z=q[2],w=q[3];
        const float axis[3][3]{{1-2*(y*y+z*z),2*(x*y+z*w),2*(x*z-y*w)},
                               {2*(x*y-z*w),1-2*(x*x+z*z),2*(y*z+x*w)},
                               {2*(x*z+y*w),2*(y*z-x*w),1-2*(x*x+y*y)}}; // the eye's x, y, z in the capture, z backward
        for(int a=0;a<3;++a) {
            const float sign=a==2?-1.f:1.f;
            const float g[3]{sign*axis[a][0],sign*axis[a][1],-sign*axis[a][2]}; // forward axes
            for(int k=0;k<3;++k) c.axes[a][k]=delta.rotation[3*k]*g[0]+delta.rotation[3*k+1]*g[1]+delta.rotation[3*k+2]*g[2];
            c.axes[a][3]=(delta.translation[0]-s.eye.position[0])*g[0]+(delta.translation[1]-s.eye.position[1])*g[1]+
                         (delta.translation[2]+s.eye.position[2])*g[2];
        }
        c.tangents[0]=s.eye.left;c.tangents[1]=s.eye.right;c.tangents[2]=s.eye.down;c.tangents[3]=s.eye.up;
        c.size[0]=float(width);c.size[1]=float(height);
        c.glide=std::max(.001f,float(std::exp(-age/.35)));
        c.fade=float(std::exp(-age/12));
        return true;
    }
    // Same scene, same light: one pair of a scene leaves it, the others only
    // read. The left eye does so in the first pair of a scene and the right
    // eye in the second, so that no pair carries both. An eye that missed a
    // whole scene does not wait.
    bool leaves(const FrameInfo& f,unsigned index) noexcept {
        auto& m=memory_;
        if(!index) {
            m.repeated=m.scene==f.sequence;
            if(!m.repeated) {m.before=m.scene;m.scene=f.sequence;}
        }
        const auto& s=m.side[index];
        if(!s.known) return true;
        if(s.info.sequence==f.sequence && s.info.capturedMs==f.capturedMs && s.info.generation==f.generation) return false;
        return !index || m.repeated || s.info.sequence!=m.before;
    }
    bool prepareGain(UINT w,UINT h,DXGI_FORMAT fmt) {
        if(!gainPS_) return false;
        if(materialWidth_==w && materialHeight_==h && materialFormat_==fmt && gainRT_) return true;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.Format=fmt;
        d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11ShaderResourceView> material,view;
        ComPtr<ID3D11RenderTargetView> target,materialTarget;
        if(!makeLightMaterial(device_.Get(),w,h,fmt,texture,material,materialTarget))return false;
        d.Width=(w+tileSize-1)/tileSize;d.Height=(h+tileSize-1)/tileSize;
        d.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        ComPtr<ID3D11Texture2D> tiles,ambient,receiver;
        ComPtr<ID3D11RenderTargetView> ambientTarget,receiverTarget;
        ComPtr<ID3D11ShaderResourceView> ambientView,receiverView;
        const auto makeField=[&](auto& image,auto& read,auto& draw) {
            return SUCCEEDED(device_->CreateTexture2D(&d,nullptr,&image)) &&
                   SUCCEEDED(device_->CreateShaderResourceView(image.Get(),nullptr,&read)) &&
                   SUCCEEDED(device_->CreateRenderTargetView(image.Get(),nullptr,&draw));
        };
        const auto makeFields=[&] {
            return makeField(tiles,view,target) &&
                   makeField(ambient,ambientView,ambientTarget) &&
                   makeField(receiver,receiverView,receiverTarget);
        };
        // Try writable views on the same three fields. The ordinary pixel
        // draw can still use them. Never mix output views across resizes.
        ComPtr<ID3D11UnorderedAccessView> writes[3];
        bool made=false;
#if defined(GW2VR_TEST_GAIN_COST) || defined(GW2VR_MOTION_AUDIT)
        constexpr bool compare=true; // identical resources for the control and the trial
#else
        constexpr bool compare=false;
#endif
        if(columnGain_ && (compare || columns::prefer(w,h))) {
            d.BindFlags|=D3D11_BIND_UNORDERED_ACCESS;
            made=makeFields();
            d.BindFlags&=~D3D11_BIND_UNORDERED_ACCESS;
            if(!made) {
                tiles.Reset();view.Reset();target.Reset();
                ambient.Reset();ambientView.Reset();ambientTarget.Reset();
                receiver.Reset();receiverView.Reset();receiverTarget.Reset();
            }
            if(made && (FAILED(device_->CreateUnorderedAccessView(tiles.Get(),nullptr,&writes[0])) ||
                        FAILED(device_->CreateUnorderedAccessView(ambient.Get(),nullptr,&writes[1])) ||
                        FAILED(device_->CreateUnorderedAccessView(receiver.Get(),nullptr,&writes[2]))))
                for(auto& output:writes)output.Reset();
        }
        if(!made && !makeFields())return false;
        for(unsigned i=0;i<3;++i)columnWrites_[i]=std::move(writes[i]);
        materialCopy_=std::move(texture);materialSRV_=std::move(material);
        materialRT_=std::move(materialTarget);reference_={};neutralPair_={};
        gainRT_=std::move(target);gainSRV_=std::move(view);
        ambientRT_=std::move(ambientTarget);ambientSRV_=std::move(ambientView);
        receiverRT_=std::move(receiverTarget);receiverSRV_=std::move(receiverView);
        materialWidth_=w;materialHeight_=h;materialFormat_=fmt;
        return true;
    }
    bool measured(const Sample& frame) const {
        return reference_.matches(frame);
    }
    void measure(ID3D11DeviceContext* ctx,UINT neutralSourceHeight=0,
                 const columns::Dispatch* work=nullptr) {
        const auto pixels=[&] {
            ID3D11RenderTargetView* targets[]={gainRT_.Get(),ambientRT_.Get(),receiverRT_.Get()};
            ctx->OMSetRenderTargets(3,targets,nullptr);
            const bool rows=rowGainPS_ && reuseGainRows(neutralSourceHeight,materialHeight_) && switches::gainRows.on();
            const bool batched=neutralSourceHeight && neutralGainPS_ && switches::batchedGain.on();
            ctx->PSSetShader(rows?rowGainPS_.Get():batched?neutralGainPS_.Get():gainPS_.Get(),nullptr,0);
        };
#ifdef GW2VR_TEST_GAIN_COST
        // The offline comparison measures all programs, then verifies
        // the fields the ordinary route below actually leaves behind.
        pixels();
        audit::probeGain(ctx,ordinarySource(),gainPS_.Get(),rowGainPS_.Get(),work);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        measuredWithColumns_=false;
#endif
        if(neutralSourceHeight && work && columns::prefer(materialWidth_,materialHeight_)
#ifdef GW2VR_MOTION_AUDIT
           && columns::selected()
#endif
        ) {
#ifdef GW2VR_MOTION_AUDIT
            ++columns::requested;
#endif
            if(work->valid()) {
                work->issue(ctx);
#ifdef GW2VR_MOTION_AUDIT
                ++columns::issued;
#endif
#ifdef GW2VR_TEST_GAIN_COST
                measuredWithColumns_=true;
#endif
                return;
            }
        }
        pixels();
        ctx->Draw(3,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    }
public:
#ifdef GW2VR_TEST_GAIN_COST
    bool measuredWithColumns() const noexcept {return measuredWithColumns_;}
    void omitAmbientWriteForTest() {columnWrites_[1].Reset();}
#endif
    bool hasReference(const Sample& frame) const {return measured(frame);}
    // Uninitialised private storage for one eye. The late draw pass
    // populates it at the corresponding scene-colour version boundaries.
    ID3D11ShaderResourceView* reserveBackground(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h) {
        if(!owns(ctx) || !texture(rt,w,h)) return nullptr;
        D3D11_RENDER_TARGET_VIEW_DESC target{};
        rt->GetDesc(&target);
        if(target.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D || target.Texture2D.MipSlice) return nullptr;
        const auto f=target.Format;
        const auto fmt=(f==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || f==DXGI_FORMAT_B8G8R8A8_UNORM) ? DXGI_FORMAT_B8G8R8A8_UNORM :
                       (f==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f==DXGI_FORMAT_R8G8B8A8_UNORM) ? DXGI_FORMAT_R8G8B8A8_UNORM :
                       DXGI_FORMAT_UNKNOWN;
        if(fmt==DXGI_FORMAT_UNKNOWN) return nullptr;
        if(format(background_.Get(),w,h)!=fmt) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w;d.Height=h;d.Format=fmt;
            d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            ComPtr<ID3D11Texture2D> tex;
            if(FAILED(device_->CreateTexture2D(&d,nullptr,&tex)) ||
               FAILED(device_->CreateShaderResourceView(tex.Get(),nullptr,background_.ReleaseAndGetAddressOf()))) return nullptr;
        }
        return background_.Get();
    }
    // Opaque water and glass require a snapshot before their first draw.
    ID3D11ShaderResourceView* background(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h,
                                        ID3D11Predicate* visible=nullptr) {
        if(!reserveBackground(ctx,rt,w,h)) return nullptr;
        ComPtr<ID3D11Resource> src,dst;
        rt->GetResource(&src);background_->GetResource(&dst);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        if(visible) ctx->SetPredication(visible,FALSE);
        ctx->CopySubresourceRegion(dst.Get(),0,0,0,0,src.Get(),0,nullptr);
        if(visible) ctx->SetPredication(nullptr,FALSE);
        return background_.Get();
    }
    // The game's vertex shader still interpolates a particle's distance
    // in the source camera. Express the *eye's* hit on that same axis.
    // For a fixed eye, axial distance per metre is affine in pixel XY.
    static bool depthAxis(const Eye& eye,UINT w,UINT h,float (&axis)[4]) noexcept {
        const auto* q=eye.orientation;
        const float norm=q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3];
        if(!w || !h || !(eye.left<eye.right && eye.down<eye.up) ||
           !(std::abs(norm-1.f)<.01f)) return false;
        const float k=2.f/norm;
        const float x=k*(q[3]*q[1]-q[0]*q[2]);
        const float y=-k*(q[3]*q[0]+q[1]*q[2]);
        const float z=1-k*(q[0]*q[0]+q[1]*q[1]);
        axis[0]=x*(eye.right-eye.left)/float(w);
        axis[1]=y*(eye.down-eye.up)/float(h);
        axis[2]=z+x*eye.left+y*eye.up;
        axis[3]=-eye.position[2];
        for(float value:axis) if(!std::isfinite(value)) return false;
        return true;
    }
    ID3D11ShaderResourceView* linearDepth(ID3D11DeviceContext* ctx,ID3D11ShaderResourceView* depth,UINT w,UINT h,
                                          float farZ,const Eye& basis=Eye{},ID3D11Predicate* visible=nullptr) {
        if(!owns(ctx) || !(farZ>.08f) || !std::isfinite(farZ) || format(depth,w,h)!=DXGI_FORMAT_R32_FLOAT) return nullptr;
        if(!linearDepthCS_) {
            auto cs=compile("linearEyeDepth","cs_5_0");
            if(FAILED(device_->CreateComputeShader(cs->GetBufferPointer(),cs->GetBufferSize(),nullptr,&linearDepthCS_))) return nullptr;
        }
        if(!linearOutput_ || format(linearDepth_.Get(),w,h)!=DXGI_FORMAT_R32_FLOAT) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w;d.Height=h;d.Format=DXGI_FORMAT_R32_FLOAT;
            d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
            ComPtr<ID3D11Texture2D> tex;
            if(FAILED(device_->CreateTexture2D(&d,nullptr,&tex)) ||
               FAILED(device_->CreateShaderResourceView(tex.Get(),nullptr,linearDepth_.ReleaseAndGetAddressOf())) ||
               FAILED(device_->CreateUnorderedAccessView(tex.Get(),nullptr,linearOutput_.ReleaseAndGetAddressOf()))) return nullptr;
        }
        Constants p{};p.farZ=farZ;p.size[0]=float(w);p.size[1]=float(h);
        if(!depthAxis(basis,w,h,p.axisZ)) return nullptr;
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,&p,0,0);
        ctx->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ctx->CSSetShader(linearDepthCS_.Get(),nullptr,0);
        ctx->CSSetShaderResources(2,1,&depth);
        ctx->CSSetUnorderedAccessViews(4,1,linearOutput_.GetAddressOf(),nullptr);
        if(visible) ctx->SetPredication(visible,FALSE);
        ctx->Dispatch((w+15)/16,(h+15)/16,1);
        if(visible) ctx->SetPredication(nullptr,FALSE);
        ID3D11ShaderResourceView* none=nullptr;
        ID3D11UnorderedAccessView* clear=nullptr;
        ctx->CSSetShaderResources(2,1,&none);
        ctx->CSSetUnorderedAccessViews(4,1,&clear,nullptr);
        ctx->CSSetShader(nullptr,nullptr,0);
        return linearDepth_.Get();
    }
    // The mirror has colour but no exported depth. Measure it before
    // the first eye. Both eyes and all poses of this capture share it.
    // This is independent of the lighting and transparent pass boundary.
    template<class Render>
    bool measureReflection(ID3D11DeviceContext* ctx,UINT w,UINT h,const FrameInfo& f,
                           ID3D11ShaderResourceView* mirror,Render render) {
        if(!owns(ctx) || !w || !h || w>maxEyeSide || h>maxEyeSide || !f.sequence || !f.capturedMs ||
           !(f.zFar>0) || !std::isfinite(f.zFar) || !f.width || !f.height ||
           format(mirror,f.width,f.height)!=DXGI_FORMAT_B8G8R8A8_UNORM) return false;
        if(guide_.matches(f,mirror) && texture(guide_.view.Get(),w,h)) return true;
        guide_.source.Reset();
        const auto plane=ReflectionPlane::water(f.camera,f.lens);
        if(!plane.valid()) return false;
        if(!closeMirrorCS_) {
            auto code=compile("closeMirror","cs_5_0");
            if(FAILED(device_->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&closeMirrorCS_)))
                return false;
        }
        if(!texture(guide_.view.Get(),w,h)) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w;d.Height=h;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_R32_FLOAT;d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
            ComPtr<ID3D11Texture2D> tex;
            ComPtr<ID3D11ShaderResourceView> view;
            ComPtr<ID3D11UnorderedAccessView> output;
            if(FAILED(device_->CreateTexture2D(&d,nullptr,&tex)) ||
               FAILED(device_->CreateShaderResourceView(tex.Get(),nullptr,&view)) ||
               FAILED(device_->CreateUnorderedAccessView(tex.Get(),nullptr,&output))) return false;
            guide_.view=std::move(view);guide_.output=std::move(output);
        }
        guide_.measuredBorder=false;
        if(w>=96 && h>=4 && !guide_.border) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=96;d.Height=4;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
            ComPtr<ID3D11Texture2D> tex;
            ComPtr<ID3D11ShaderResourceView> view;
            ComPtr<ID3D11UnorderedAccessView> out;
            if(SUCCEEDED(device_->CreateTexture2D(&d,nullptr,&tex)) &&
               SUCCEEDED(device_->CreateShaderResourceView(tex.Get(),nullptr,&view)) &&
               SUCCEEDED(device_->CreateUnorderedAccessView(tex.Get(),nullptr,&out))) {
                guide_.border=std::move(view);guide_.borderOutput=std::move(out);
            }
        }
        auto* depth=render(plane);
        if(format(depth,w,h)!=DXGI_FORMAT_R32_FLOAT) return false;
        // Preserve measured depth and look for missing interior coverage
        // before reusing the renderer's private depth buffer for the eyes.
        Constants data{{},{},f.zFar,{},{f.lens.tanX,f.lens.tanY},
                       {float(f.width),float(f.height)},w,h,0,1,{},0};
        std::copy_n(plane.up,3,data.worldUp);
        data.axisY[3]=plane.height;
        data.axisZ[3]=plane.scale;
        if(guide_.borderOutput && w>=96 && h>=4) data.flags|=4u;
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
        ctx->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ctx->CSSetShader(closeMirrorCS_.Get(),nullptr,0);
        ID3D11ShaderResourceView* inputs[]={mirror,depth};
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CSSetShaderResources(0,2,inputs);
        ctx->CSSetUnorderedAccessViews(0,1,guide_.output.GetAddressOf(),nullptr);
        if(data.flags&4u) ctx->CSSetUnorderedAccessViews(7,1,guide_.borderOutput.GetAddressOf(),nullptr);
        ctx->Dispatch((w+15)/16,(h+15)/16,1);
        ID3D11ShaderResourceView* empty[2]{};
        ID3D11UnorderedAccessView* none=nullptr;
        if(data.flags&4u) ctx->CSSetUnorderedAccessViews(7,1,&none,nullptr);
        ctx->CSSetUnorderedAccessViews(0,1,&none,nullptr);
        ctx->CSSetShaderResources(0,2,empty);
        ctx->CSSetShader(nullptr,nullptr,0);
        guide_.source=mirror;
        guide_.plane=plane;
        guide_.measuredBorder=bool(data.flags&4u);
        guide_.info=f;
        return true;
    }
#ifdef GW2VR_TEST_MIRROR_INPUTS
    // The capture records the measured *output* of closeMirror. A second
    // run of the closure shader would recursively grow estimated coverage.
    bool restoreGuide(const FrameInfo& f,ID3D11ShaderResourceView* mirror,ID3D11ShaderResourceView* depth,
                      UINT w,UINT h) {
        if(guide_.view || !mirror || format(depth,w,h)!=DXGI_FORMAT_R32_FLOAT) return false;
        guide_.plane=ReflectionPlane::water(f.camera,f.lens);
        guide_.info=f;
        guide_.source=mirror;
        guide_.view=depth;
        return guide_.matches(f,mirror);
    }
    unsigned bandDraws{};
    unsigned restDraws{}; // eyes lit in two passes
    audit::LightTape replayLights;
    audit::LightInputs replayInputs;
    ID3D11ShaderResourceView* reflectedOwners() const {return candidateView_.Get();}
#endif
    bool usesTrueLight() const noexcept {return reference_.trueLight;}
    ID3D11ShaderResourceView* reflectionDepth(const FrameInfo& f,ID3D11ShaderResourceView* mirror) const {
        return guide_.matches(f,mirror)?guide_.view.Get():nullptr;
    }
    ID3D11ShaderResourceView* reflection(ID3D11DeviceContext* ctx,UINT w,UINT h,const Eye& eye,
                                        const FrameInfo& f,ID3D11ShaderResourceView* mirror,
                                        ID3D11Predicate* visible=nullptr) {
        if(!owns(ctx) || !valid(eye) || !f.lens.valid() || !w || !h || w>maxEyeSide || h>maxEyeSide) return nullptr;
        if(mirror && format(mirror,f.width,f.height)!=DXGI_FORMAT_B8G8R8A8_UNORM) return nullptr;
        if(!mirrorCS_) {
            auto code=compile("mirrorEye","cs_5_0");
            if(FAILED(device_->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&mirrorCS_))) return nullptr;
        }
        if(!mirrorOutput_ || format(mirrored_.Get(),w,h)!=DXGI_FORMAT_R8G8B8A8_UNORM) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
            ComPtr<ID3D11Texture2D> tex;
            ComPtr<ID3D11ShaderResourceView> view;
            ComPtr<ID3D11UnorderedAccessView> out;
            if(FAILED(device_->CreateTexture2D(&d,nullptr,&tex)) ||
               FAILED(device_->CreateShaderResourceView(tex.Get(),nullptr,&view)) ||
               FAILED(device_->CreateUnorderedAccessView(tex.Get(),nullptr,&out))) return nullptr;
            mirrored_=std::move(view);mirrorOutput_=std::move(out);
        }
        const auto& q=eye.orientation;
        Constants data{{q[0],q[1],q[2],q[3]},{},f.zFar,
            {eye.left,eye.right,eye.down,eye.up},{f.lens.tanX,f.lens.tanY},
            {float(w),float(h)},f.width,f.height,mirror?1u:0u,1,{},0};
        good_render::Camera world{};
        world.front[2]=world.up[1]=1;
        CameraDelta basis{};
        if(dome_.active && sameCapture(dome_.info,f) && relativeCamera(f.camera,world,basis)) {
            for(unsigned i=0;i<3;++i) {
                data.axisX[i]=basis.rotation[i];
                data.axisY[i]=basis.rotation[i+3];
                data.axisZ[i]=basis.rotation[i+6];
                data.worldUp[i]=basis.rotation[3*i+1];
            }
            data.flags|=64u;
            // The mirrored sky follows the same rule as the eyes' sky.
            if(!switches::forgetHiddenSky.on()) data.flags|=switches::keepHiddenSky;
            if(!switches::softenKeptSky.on()) data.flags|=switches::plainKeptSky;
            if(!switches::slowSmallSky.on()) data.flags|=switches::quickSmallSky;
            if(dome_.filtered) {
                data.axisX[3]=dome_.tick();
                data.flags|=2048u;
            }
        }
        const bool finite=reflectionDepth(f,mirror) && texture(guide_.view.Get(),w,h) &&
                          prepareCoverage(w,h);
        if(finite && !projectMirrorCS_) {
            auto code=compile("projectMirror","cs_5_0");
            if(FAILED(device_->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&projectMirrorCS_)))
                return nullptr;
        }
        if(finite) {
            data.flags|=2u;
            if(guide_.measuredBorder && (data.flags&64u)) data.flags|=4u;
            std::copy_n(eye.position,3,data.origin);
            std::copy_n(guide_.plane.up,3,data.worldUp);
            data.axisY[3]=guide_.plane.height;
            data.axisZ[3]=guide_.plane.scale;
            data.sourceW=w;data.sourceH=h;
        }
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
        ctx->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
        // Scope the predicate to this private eye's mirror work. No
        // constants, CPU bookkeeping, timers or other passes depend on it.
        if(visible) ctx->SetPredication(visible,FALSE);
        if(finite) {
            const UINT zero[4]{};
            ctx->ClearUnorderedAccessViewUint(candidates_.Get(),zero);
            ctx->CSSetShader(projectMirrorCS_.Get(),nullptr,0);
            ctx->CSSetShaderResources(1,1,guide_.view.GetAddressOf());
            ctx->CSSetUnorderedAccessViews(0,1,candidates_.GetAddressOf(),nullptr);
            ctx->Dispatch((w+15)/16,(h+15)/16,1);
            ID3D11UnorderedAccessView* blank=nullptr;
            ctx->CSSetUnorderedAccessViews(0,1,&blank,nullptr);
            ctx->CSSetShaderResources(4,1,candidateView_.GetAddressOf());
        }
        if(data.flags&2048u) {
            ctx->CSSetShaderResources(3,1,bands_.GetAddressOf());
            ctx->CSSetShaderResources(19,1,dome_.radiance.GetAddressOf());
            ctx->CSSetShaderResources(26,1,dome_.moments.GetAddressOf());
            ctx->CSSetSamplers(0,1,linear_.GetAddressOf());
        }
        if(data.flags&64u) ctx->CSSetConstantBuffers(5,1,dome_.gains.GetAddressOf());
        ctx->CSSetShader(mirrorCS_.Get(),nullptr,0);
        if(data.flags&4u) ctx->CSSetShaderResources(32,1,guide_.border.GetAddressOf());
        ctx->CSSetShaderResources(0,1,&mirror);
        if(data.flags&64u) {
            ctx->CSSetShaderResources(6,1,dome_.view.GetAddressOf());
            ctx->CSSetShaderResources(18,1,dome_.curve.GetAddressOf());
        }
        ctx->CSSetUnorderedAccessViews(3,1,mirrorOutput_.GetAddressOf(),nullptr);
        ctx->Dispatch((w+15)/16,(h+15)/16,1);
        if(visible) ctx->SetPredication(nullptr,FALSE);
        ID3D11ShaderResourceView* empty=nullptr;
        ID3D11UnorderedAccessView* none=nullptr;
        ctx->CSSetUnorderedAccessViews(3,1,&none,nullptr);
        ctx->CSSetShaderResources(0,1,&empty);
        ctx->CSSetShaderResources(6,1,&empty);
        ctx->CSSetShaderResources(18,1,&empty);
        if(data.flags&4u) ctx->CSSetShaderResources(32,1,&empty);
        if(finite) {
            ctx->CSSetShaderResources(1,1,&empty);
            ctx->CSSetShaderResources(4,1,&empty);
        }
        if(data.flags&2048u) {
            ID3D11SamplerState* blank=nullptr;
            ctx->CSSetSamplers(0,1,&blank);
            ctx->CSSetShaderResources(3,1,&empty);
            ctx->CSSetShaderResources(19,1,&empty);
            ctx->CSSetShaderResources(26,1,&empty);
        }
        ctx->CSSetShader(nullptr,nullptr,0);
        return mirrored_.Get();
    }
private:
    // Optional correction on a private, separated scene only. Never
    // mutate a surface shared with the game or with lighting history.
    bool adaptLight(ID3D11DeviceContext* ctx,Sample& frame,ID3D11ShaderResourceView* z,
                    const ShineInput& sample) {
        const auto& f=frame.info;
        if(frame.observerLight || !frame.separated || !sample.valid(f.lens.tanX,f.lens.tanY) ||
           format(sample.light,f.width,f.height)!=DXGI_FORMAT_B8G8R8A8_UNORM ||
           format(sample.normals,f.width,f.height)!=DXGI_FORMAT_B8G8R8A8_UNORM) return false;
        struct Model {LightField field;LightField::Row center;};
        static_assert(sizeof(Model)==144);
        if(!shine_.attempted) {
            shine_.attempted=true;
            try {
                auto cs=compile("adjustShine","cs_5_0");
                D3D11_BUFFER_DESC b{};
                b.ByteWidth=sizeof(Model);b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
                if(FAILED(device_->CreateBuffer(&b,nullptr,&shine_.constants)) ||
                   FAILED(device_->CreateComputeShader(cs->GetBufferPointer(),cs->GetBufferSize(),nullptr,
                                                       &shine_.adjust))) return false;
            } catch(...) {return false;}
        }
        if(!shine_.adjust) return false;
        ComPtr<ID3D11ShaderResourceView> lit;
        ComPtr<ID3D11UnorderedAccessView> output;
#ifdef GW2VR_TEST_SHADE_POOL
        audit::ShadeStats::Clock allocate(audit::shadeStats.clock,audit::shadeStats.adaptUs);
        if(!shadePool_.acquire(ctx,device_.Get(),f.width,f.height,audit::ShadePool::World,lit,output) &&
           !incidentTexture(device_.Get(),f.width,f.height,lit,output)) return false;
        allocate.stop();
#else
        if(!incidentTexture(device_.Get(),f.width,f.height,lit,output)) return false;
#endif
        const Model model{sample.field,sample.center};
        ctx->UpdateSubresource(shine_.constants.Get(),0,nullptr,&model,0,0);
        ctx->CSSetShader(shine_.adjust.Get(),nullptr,0);
        ctx->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ctx->CSSetConstantBuffers(2,1,shine_.constants.GetAddressOf());
        ID3D11ShaderResourceView* source[]={frame.world.Get(),frame.depth.Get(),z};
        ID3D11ShaderResourceView* field[]={sample.light,sample.normals};
        ctx->CSSetShaderResources(0,3,source);
        ctx->CSSetShaderResources(10,1,materialSRV_.GetAddressOf());
        ctx->CSSetShaderResources(28,2,field);
        ctx->CSSetUnorderedAccessViews(2,1,output.GetAddressOf(),nullptr);
        ctx->Dispatch((f.width+7)/8,(f.height+7)/8,1);
        ID3D11UnorderedAccessView* none=nullptr;
        ID3D11ShaderResourceView* empty[3]{};
        ID3D11Buffer* blank=nullptr;
        ctx->CSSetUnorderedAccessViews(2,1,&none,nullptr);
        ctx->CSSetShaderResources(0,3,empty);
        ctx->CSSetShaderResources(10,1,empty);
        ctx->CSSetShaderResources(28,2,empty);
        ctx->CSSetConstantBuffers(0,1,&blank);
        ctx->CSSetConstantBuffers(2,1,&blank);
        ctx->CSSetShader(nullptr,nullptr,0);
        frame.world=std::move(lit);
        frame.observerLight=true;
        return true;
    }
    bool prepareTrueLight() noexcept {
        auto& t=true_;
        if(t.attempted) return t.compare!=nullptr;
        t.attempted=true;
        try {
            t.masks.resize(2*TrueLight::cells);
            D3D11_BUFFER_DESC b{};
            b.ByteWidth=sizeof(TrueLight::Constants);b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
            check(device_->CreateBuffer(&b,nullptr,&t.constants),"True light constants");
            b.BindFlags=D3D11_BIND_SHADER_RESOURCE;b.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            b.StructureByteStride=sizeof(TrueLight::Projector);b.ByteWidth=sizeof(TrueLight::Projector)*NormalTicket::maxLamps;
            check(device_->CreateBuffer(&b,nullptr,&t.lamps),"Lamps");
            b.StructureByteStride=16;b.ByteWidth=16*2*TrueLight::cells;
            check(device_->CreateBuffer(&b,nullptr,&t.cellBuffer),"Lamp cells");
            check(device_->CreateShaderResourceView(t.lamps.Get(),nullptr,&t.lampView),"Lamps");
            check(device_->CreateShaderResourceView(t.cellBuffer.Get(),nullptr,&t.cellView),"Lamp cells");
            D3D11_SAMPLER_DESC s{};
            s.Filter=D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
            s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
            s.ComparisonFunc=D3D11_COMPARISON_LESS_EQUAL;s.MaxLOD=D3D11_FLOAT32_MAX;s.MaxAnisotropy=1;
            // Five bounded moment sums per distance band, their running
            // values and the two coefficients shared by both eyes.
            const std::array<float,24*5*2> zero{};
            const D3D11_SUBRESOURCE_DATA start{zero.data(),0,0};
            const std::pair<UINT,UINT> shapes[]{{4,24*5*2},{4,24*5},{8,24}};
            for(int i=0;i<3;++i) {
                ComPtr<ID3D11Buffer> buffer;
                b.BindFlags=D3D11_BIND_UNORDERED_ACCESS|D3D11_BIND_SHADER_RESOURCE;
                b.StructureByteStride=shapes[i].first;b.ByteWidth=shapes[i].first*shapes[i].second;
                check(device_->CreateBuffer(&b,&start,&buffer),"Haze sums");
                check(device_->CreateUnorderedAccessView(buffer.Get(),nullptr,&t.clear[i]),"Haze sums");
                if(i==2) check(device_->CreateShaderResourceView(buffer.Get(),nullptr,&t.clearView),"Clear share");
            }
            auto count=compile("clearCount","cs_5_0"),resolve=compile("clearResolve","cs_5_0");
            check(device_->CreateComputeShader(count->GetBufferPointer(),count->GetBufferSize(),nullptr,&t.count),"Haze sums");
            check(device_->CreateComputeShader(resolve->GetBufferPointer(),resolve->GetBufferSize(),nullptr,&t.resolve),"Clear share");
            check(device_->CreateSamplerState(&s,&t.compare),"Shadow comparison");
        } catch(...) {t=TrueLight{};t.attempted=true;}
        return t.compare!=nullptr;
    }
    // The lamps, the sun and the sky of this scene, for both eyes.
    bool loadTrueLight(ID3D11DeviceContext* ctx,const Sample& frame,const ShineInput& sample,
                       bool sourceDirections) {
        const auto& f=frame.info;
        if(!switches::trueLight.on() || !sample.lamps || !sample.lamps->sunKnown || !sample.lamps->lampsKnown ||
           sample.lamps->lamps.size()>NormalTicket::maxLamps ||
           !sample.light || !sample.field.fits(f.lens.tanX,f.lens.tanY) || !(sample.center[3]>0 && sample.center[3]<=1) || !planes_.valid ||
           format(sample.light,f.width,f.height)!=DXGI_FORMAT_B8G8R8A8_UNORM || !prepareTrueLight()) {
#ifdef GW2VR_RIG
            if(auto* log=std::fopen("D:/GW2VR/Claude/swarm/scratch/motion/truelight.txt","a")) {
                std::fprintf(log,"%llu NONE: switch %d records %d sun %d lamps %d picture %d planes %d\n",
                    static_cast<unsigned long long>(f.sequence),int(switches::trueLight.on()),int(sample.lamps!=nullptr),
                    int(sample.lamps && sample.lamps->sunKnown),int(sample.lamps && sample.lamps->lampsKnown),int(sample.light!=nullptr),int(planes_.valid));
                std::fclose(log);
            }
#endif
            return false;
        }
        const auto& t=*sample.lamps;
        const auto& s=t.sun;
        const float scale=s[0][0];
        TrueLight::Constants c;
        auto row=[](float (&to)[4],const LightField::Row& from) {std::copy(from.begin(),from.end(),to);};
        row(c.right,sample.field.right);row(c.up,sample.field.up);row(c.forward,sample.field.forward);
        c.right[3]=39.3700787f;c.up[3]=sample.center[3];c.forward[3]=1;
        row(c.camera,s[13]);c.camera[3]=float(t.lamps.size());
        for(int i=0;i<3;++i) {row(c.sky[i],s[50+i]);for(auto& v:c.sky[i]) v*=scale;}
        row(c.sun,s[53]);row(c.colour,s[54]);for(auto& v:c.colour) v*=scale;
        c.colour[3]=switches::lightRest.on()?(sourceDirections?2.f:1.f):0.f;
        row(c.ray,s[55]);
        // The world's variance map and the camera's comparison cascades are
        // independent. With close shadows off the former can cover the whole map.
        const float cascades=s[14][1];
        const bool sunless=sample.field.sunless();
        if(sunless) {std::fill(std::begin(c.sun),std::end(c.sun),0.f);std::fill(std::begin(c.colour),std::begin(c.colour)+3,0.f);}
        const bool atlas=!sunless && sample.shadow && t.shadowWidth && t.shadowHeight>=SunShadow::farSide;
        const bool close=atlas && t.shadowHeight>SunShadow::farSide && cascades>=1 &&
                         cascades<=4 && cascades==std::floor(cascades);
        bool world=atlas && t.shadowWidth>=2*SunShadow::farSide && t.worldAddress!=SunShadow::Address::Missing;
        if(world) for(int i=1;i<=3;++i)
            for(float v:s[i]) if(!std::isfinite(v)) world=false;
        const bool shadows=close || world;
        for(int i=0;close && i<int(cascades);++i) {
            for(int k=0;k<3;++k) row(c.cascade[3*i+k],s[16+4*i+k]);
            row(c.centre[i],s[32+i]);
            c.reach[i]=s[15][i];c.bias[i]=s[4][i];
        }
        c.centre[0][3]=switches::nearLight.on()?140.f:1e6f;
        if(close) {
            c.spread[0]=s[14][2]*1.723f;c.spread[1]=s[14][3]*1.723f;
            c.atlas[0]=t.nearColumns?float(t.nearColumns)/t.shadowWidth:1;
            c.atlas[1]=float(t.shadowHeight-SunShadow::farSide)/t.shadowHeight;
            c.centre[1][3]=float(t.nearColumns?t.nearColumns:t.shadowWidth);
        }
        if(world) for(int k=0;k<3;++k) row(c.distant[k],s[1+k]);
        c.atlas[2]=atlas?float(t.shadowHeight-SunShadow::farSide):0;
        c.atlas[3]=world?static_cast<float>(t.worldAddress):0;
        c.spread[2]=close?cascades:0;c.spread[3]=shadows?1.f:0.f;
        for(int g=0;g<2;++g) {
            const float size=g?640.f:160.f,half[]{16*size,16*size,8*size};
            for(int i=0;i<3;++i) c.grid[g][i]=(std::floor(c.camera[i]/size))*size-half[i];
            c.grid[g][3]=size;
            auto* cells=true_.masks.data()+g*TrueLight::cells;
            std::memset(cells,0,TrueLight::cells*sizeof(*cells));
            for(unsigned l=0;l<t.lamps.size();++l)insertLamp(cells,c.grid[g],t.lamps[l],l);
        }
        ctx->UpdateSubresource(true_.constants.Get(),0,nullptr,&c,0,0);
        ctx->UpdateSubresource(true_.cellBuffer.Get(),0,nullptr,true_.masks.data(),0,0);
        true_.patterns=sample.patterns && t.projections.size()==t.lamps.size()?sample.patterns:nullptr;
        if(!t.lamps.empty()) {
            std::array<TrueLight::Projector,NormalTicket::maxLamps> lamps;
            for(size_t i=0;i<t.lamps.size();++i) {
                lamps[i].lamp=t.lamps[i];
                for(auto& v:lamps[i].lamp.color) v*=scale;
                if(true_.patterns) lamps[i].pattern=t.projections[i];
            }
            const D3D11_BOX box{0,0,0,UINT(t.lamps.size()*sizeof(TrueLight::Projector)),1,1};
            ctx->UpdateSubresource(true_.lamps.Get(),0,&box,lamps.data(),0,0);
        }
        true_.shadow=shadows?sample.shadow:nullptr;
#ifdef GW2VR_RIG
        true_.used=c;true_.usedLamps=t.lamps;
#endif
#ifdef GW2VR_RIG
        if(auto* log=std::fopen("D:/GW2VR/Claude/swarm/scratch/motion/truelight.txt","a")) {
            std::fprintf(log,"%llu lamps %zu other %u shadow %d far %d cascades %g ray %.4f %.4f %.4f %.4f colour %.3f\n",
                static_cast<unsigned long long>(f.sequence),t.lamps.size(),t.otherLamps,int(shadows),int(world),cascades,s[55][0],s[55][1],s[55][2],s[55][3],s[54][0]);
            std::fclose(log);
        }
#endif
        return true;
    }
    void bindTrueLight(ID3D11DeviceContext* ctx,bool on,ID3D11ShaderResourceView* seen=nullptr) const {
        ID3D11Buffer* buffer=on?true_.constants.Get():nullptr;
        ID3D11ShaderResourceView* views[]{on?true_.lampView.Get():nullptr,on?true_.cellView.Get():nullptr,
                                          on?true_.shadow.Get():nullptr,seen};
        ID3D11SamplerState* compare=on?true_.compare.Get():nullptr;
        ctx->PSSetConstantBuffers(6,1,&buffer);
        ctx->PSSetShaderResources(42,4,views);
        ID3D11ShaderResourceView* clear=on?true_.clearView.Get():nullptr;
        ctx->PSSetShaderResources(46,1,&clear);
        ID3D11ShaderResourceView* patterns=on?true_.patterns.Get():nullptr;
        ctx->PSSetShaderResources(48,1,&patterns);
        ctx->PSSetSamplers(11,1,&compare);
    }
    // Once per scene, before anything is lit by the lamps.
    void measureHaze(ID3D11DeviceContext* ctx,const Sample& frame,ID3D11ShaderResourceView* z,ID3D11ShaderResourceView* light,const Constants& own) {
        auto& t=true_;
        const auto& f=frame.info;
        auto data=own;
        data.mode=t.counted && t.generation==f.generation;
        t.counted=true;t.generation=f.generation;
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
        ID3D11Buffer* buffers[]{constants_.Get(),t.constants.Get()};
        ID3D11ShaderResourceView* input[]{frame.world.Get(),frame.depth.Get(),z};
        ID3D11UnorderedAccessView* output[]{t.clear[0].Get(),t.clear[1].Get(),t.clear[2].Get()};
        ctx->CSSetConstantBuffers(0,1,&buffers[0]);
        ctx->CSSetConstantBuffers(6,1,&buffers[1]);
        ctx->CSSetShaderResources(0,3,input);
        ctx->CSSetShaderResources(10,1,materialSRV_.GetAddressOf());
        ctx->CSSetShaderResources(45,1,&light);
        ctx->CSSetUnorderedAccessViews(0,3,output,nullptr);
        ctx->CSSetShader(t.count.Get(),nullptr,0);
        ctx->Dispatch((f.width+63)/64,(f.height+63)/64,1);
        ctx->CSSetShader(t.resolve.Get(),nullptr,0);
        ctx->Dispatch(1,1,1);
        ID3D11ShaderResourceView* none[3]{};
        ID3D11UnorderedAccessView* closed[3]{};
        ID3D11Buffer* noBuffer=nullptr;
        ctx->CSSetUnorderedAccessViews(0,3,closed,nullptr);
        ctx->CSSetShaderResources(0,3,none);
        ctx->CSSetShaderResources(10,1,none);
        ctx->CSSetShaderResources(45,1,none);
        ctx->CSSetConstantBuffers(0,1,&noBuffer);
        ctx->CSSetConstantBuffers(6,1,&noBuffer);
        ctx->CSSetShader(nullptr,nullptr,0);
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,&own,0,0);
    }
    // Store both sides of occlusion boundaries once, while the reference
    // is still available. Later the two eyes have independent coverage.
    ID3D11ShaderResourceView* markMixed(ID3D11DeviceContext* ctx,const Sample& frame,
                                      ID3D11ShaderResourceView* referenceDepth) {
        const auto& f=frame.info;
        if(!mixed_.make || !switches::cleanEdges.on()) return nullptr;
        if(mixed_.width!=f.width || mixed_.height!=f.height) {
            mixed_.view.Reset();mixed_.output.Reset();mixed_.width=f.width;mixed_.height=f.height;
            D3D11_TEXTURE2D_DESC d{};
            d.Width=f.width;d.Height=f.height;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_R8_UNORM;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
            ComPtr<ID3D11Texture2D> t;
            if(FAILED(device_->CreateTexture2D(&d,nullptr,&t)) ||
               FAILED(device_->CreateShaderResourceView(t.Get(),nullptr,&mixed_.view)) ||
               FAILED(device_->CreateUnorderedAccessView(t.Get(),nullptr,&mixed_.output))) mixed_.view.Reset();
        }
        if(!mixed_.view) return nullptr;
        ctx->CSSetShader(mixed_.make.Get(),nullptr,0);
        ctx->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ID3D11ShaderResourceView* inputs[]{frame.ownEdges && switches::ownEdges.on()?frame.world.Get():nullptr,
                                           frame.depth.Get(),referenceDepth};
        ctx->CSSetShaderResources(0,3,inputs);
        ctx->CSSetUnorderedAccessViews(6,1,mixed_.output.GetAddressOf(),nullptr);
        ctx->Dispatch((f.width+7)/8,(f.height+7)/8,1);
        ID3D11UnorderedAccessView* noOutput=nullptr;
        ID3D11ShaderResourceView* noSource[3]{};
        ID3D11Buffer* noBuffer=nullptr;
        ctx->CSSetUnorderedAccessViews(6,1,&noOutput,nullptr);
        ctx->CSSetShaderResources(0,3,noSource);
        ctx->CSSetConstantBuffers(0,1,&noBuffer);
        ctx->CSSetShader(nullptr,nullptr,0);
        return mixed_.view.Get();
    }
    // One picture for both eyes and every pair of a scene.
    ID3D11ShaderResourceView* steadyPicture(ID3D11DeviceContext* ctx,const Sample& frame) {
        const auto& f=frame.info;
        if(!steady_.make || !switches::steadyPicture.on()) return nullptr;
        if(steady_.width!=f.width || steady_.height!=f.height) {
            steady_.view.Reset();steady_.output.Reset();steady_.width=f.width;steady_.height=f.height;
            D3D11_TEXTURE2D_DESC d{};
            d.Width=f.width;d.Height=f.height;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
            ComPtr<ID3D11Texture2D> t;
            if(FAILED(device_->CreateTexture2D(&d,nullptr,&t)) ||
               FAILED(device_->CreateShaderResourceView(t.Get(),nullptr,&steady_.view)) ||
               FAILED(device_->CreateUnorderedAccessView(t.Get(),nullptr,&steady_.output))) steady_.view.Reset();
        }
        if(!steady_.view) return nullptr;
        ID3D11ShaderResourceView* source[]{frame.world.Get(),frame.depth.Get()};
        ctx->CSSetShader(steady_.make.Get(),nullptr,0);
        ctx->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ctx->CSSetShaderResources(0,2,source);
        ctx->CSSetUnorderedAccessViews(7,1,steady_.output.GetAddressOf(),nullptr);
        ctx->CSSetShaderResources(47,1,reference_.mixed.GetAddressOf());
        ctx->Dispatch((f.width+7)/8,(f.height+7)/8,1);
        ID3D11ShaderResourceView* noMarks=nullptr;
        ctx->CSSetShaderResources(47,1,&noMarks);
        ID3D11UnorderedAccessView* noOutput=nullptr;
        ID3D11ShaderResourceView* noSource[2]{};
        ID3D11Buffer* noBuffer=nullptr;
        ctx->CSSetUnorderedAccessViews(7,1,&noOutput,nullptr);
        ctx->CSSetShaderResources(0,2,noSource);
        ctx->CSSetConstantBuffers(0,1,&noBuffer);
        ctx->CSSetShader(nullptr,nullptr,0);
        return steady_.view.Get();
    }
public:
    // Borrowed until the first eye. A reference can reuse the same
    // normal target as the eyes, and must describe only what the replay
    // can reproduce on its own geometry, at its own resolution.
    struct ReferenceBuffers {
        ID3D11ShaderResourceView* depth;
        ID3D11ShaderResourceView* normals;
        ReferenceBuffers(ID3D11ShaderResourceView* z,ID3D11ShaderResourceView* n=nullptr)
            :depth(z),normals(n) {}
    };
    // One neutral replay from the source camera for each adopted scene.
    // The neutral witness stays at the source pose. The optional light
    // calculation uses the observer centre and never a prior eye image.
    template<class Render>
    bool measureReference(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h,
                          Sample& frame,Render render,const ShineInput& sample={},bool trackCombined=false) {
        const auto& info=frame.info;
        if(!owns(ctx) || !texture(rt,w,h) || (!frame.separated && !trackCombined) || !info.lens.valid() || !info.sequence ||
           !info.capturedMs || !(info.zFar>0) || !std::isfinite(info.zFar) ||
           format(frame.depth.Get(),info.width,info.height)!=DXGI_FORMAT_R32_FLOAT) return false;
        const auto worldFormat=format(frame.world.Get(),info.width,info.height);
        Eye eye{};
        eye.left=-info.lens.tanX;eye.right=info.lens.tanX;eye.down=-info.lens.tanY;eye.up=info.lens.tanY;
        if(!frame.separated) {
            // Early captures and graphics settings without a split pass
            // still need ownership. Use the unwritten first eye as scratch.
            // Its normal opaque draw clears it immediately afterwards.
            // Never use this combined image as a neutral lighting sample.
            if(worldFormat==DXGI_FORMAT_UNKNOWN) return false;
            if(reference_.belongsTo(frame) && texture(reference_.taggedDepth.Get(),w,h)) return true;
            reference_={};
            auto* z=ReferenceBuffers(render(rt,eye)).depth;
            if(format(z,w,h)!=DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS) return false;
            reference_={frame.world,frame.depth,info,{}};
            reference_.separated=false;
            reference_.taggedDepth=z;
            return true;
        }
        if(worldFormat!=DXGI_FORMAT_R8G8B8A8_UNORM && worldFormat!=DXGI_FORMAT_B8G8R8A8_UNORM) return false;
        D3D11_RENDER_TARGET_VIEW_DESC desc{};rt->GetDesc(&desc);
        if((desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB && desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) ||
           !prepareGain(w,h,desc.Format)) return false;
        if(measured(frame)) return true;
        // Sparse samples belong to one reference. The same sequence
        // and time can arrive with a replacement colour or depth view.
        // Invalidate the samples, retain the allocations.
        // Estimates are eligible for one transition between adjacent
        // observations. A replacement for the same capture, a missing
        // scene, or a new world starts without any residual history.
        for(auto& s:halves_.side) {
            s.prior=s.known && s.info.map==info.map && s.info.generation==info.generation &&
                    s.info.sequence+1==info.sequence && s.info.capturedMs<info.capturedMs &&
                    info.capturedMs-s.info.capturedMs<=180 && s.info.zFar==info.zFar &&
                    s.info.lens.tanX==info.lens.tanX && s.info.lens.tanY==info.lens.tanY;
            s.known=false;
        }
        reference_={};
        const ReferenceBuffers observed=render(materialRT_.Get(),eye);
        auto* z=observed.depth;
        lab::passMark(0);
        const auto depthFormat=format(z,w,h);
        if(depthFormat!=DXGI_FORMAT_R32_FLOAT && depthFormat!=DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS) return false;
        Constants data{{0,0,0,1},{},info.zFar,{eye.left,eye.right,eye.down,eye.up},
            {info.lens.tanX,info.lens.tanY},{float(w),float(h)},info.width,info.height,0,1,{},0};
        sourceWorldUp(info.camera,data.worldUp);
        planes_.valid=w<=maxEyeSide && h<=maxEyeSide && lightAxes(data,info.camera) && preparePlanes();
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        ctx->OMSetDepthStencilState(nullptr,0);
        ctx->RSSetState(nullptr);
        const D3D11_VIEWPORT viewport{0,0,float((w+tileSize-1)/tileSize),float((h+tileSize-1)/tileSize),0,1};
        ctx->RSSetViewports(1,&viewport);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs_.Get(),nullptr,0);
        ctx->GSSetShader(nullptr,nullptr,0);
        ctx->PSSetConstantBuffers(0,1,constants_.GetAddressOf());
        // Measure and shade against the same visibility evidence. The
        // tag belongs to this source view only and never crosses a map.
        auto* mixed=planes_.valid ? markMixed(ctx,frame,z) : nullptr;
        adaptLight(ctx,frame,z,sample);
        lab::passMark(1);
        // t49 belongs to this measurement only. Actual eye shading
        // binds the eye's own normals, including those behind occluders.
        const bool sourceDirections=format(sample.normals,info.width,info.height)==DXGI_FORMAT_B8G8R8A8_UNORM;
        const bool lamps=loadTrueLight(ctx,frame,sample,sourceDirections);
        if(lamps!=true_.last) {
            // Ratios to the one and to the other material do not mix.
            archive_.invalidate();
            for(auto& side:memory_.side) side.known=false;
            for(auto& side:halves_.side) side.prior=false;
            true_.last=lamps;
        }
        if(lamps) {
#ifdef GW2VR_TEST_MIRROR_INPUTS
            if(!replayInputs.restoreHaze(ctx,true_.clearView.Get()))
#endif
                measureHaze(ctx,frame,z,sample.light,data);
            bindTrueLight(ctx,true,sample.light);
            auto* normals=sourceDirections ? sample.normals : observed.normals;
            ctx->PSSetShaderResources(49,1,&normals);
            // Projected lamps are evaluated while measuring the reference
            // as well as in the eyes. Do not inherit a material's sampler.
            if(true_.patterns) ctx->PSSetSamplers(0,1,linear_.GetAddressOf());
        }
        ID3D11ShaderResourceView* input[]{frame.world.Get(),frame.depth.Get(),z};
        ID3D11ShaderResourceView* none[3]{};
        ctx->PSSetShaderResources(0,3,input);
        ctx->PSSetShaderResources(10,1,materialSRV_.GetAddressOf());
        ctx->PSSetShaderResources(47,1,&mixed);
        // Only this projection has the neutral geometry and the 64-ray
        // sampling grid. Per-eye fallback measurements have 16 rays.
        columns::Dispatch work{
            columnGain_.Get(),(w+tileSize-1)/tileSize,(h+tileSize-1)/tileSize,
            {columnWrites_[0].Get(),columnWrites_[1].Get(),columnWrites_[2].Get()},
            constants_.Get(),lamps?true_.constants.Get():nullptr,
            {input[0],input[1],input[2]},materialSRV_.Get(),
            {lamps?true_.lampView.Get():nullptr,lamps?true_.cellView.Get():nullptr,
             lamps?true_.shadow.Get():nullptr,lamps?sample.light:nullptr,
             lamps?true_.clearView.Get():nullptr,mixed,lamps?true_.patterns.Get():nullptr,
             lamps?(sourceDirections?sample.normals:observed.normals):nullptr},
            lamps && true_.patterns?linear_.Get():nullptr,lamps?true_.compare.Get():nullptr};
        measure(ctx,info.height,&work);
        ctx->PSSetShaderResources(47,1,none);
        if(lamps) {
            bindTrueLight(ctx,false);
            ctx->PSSetShaderResources(49,1,none);
            if(true_.patterns) {
                ID3D11SamplerState* blank=nullptr;
                ctx->PSSetSamplers(0,1,&blank);
            }
        }
#ifdef GW2VR_RIG
        if(!switches::referenceDump.on() && lamps) {
            // What our own sum of the light is made of, to repeat it on the desk.
            ReferenceDump::bytes("true.bin",&true_.used,sizeof true_.used);
            const float view[]{info.zFar,info.lens.tanX,info.lens.tanY};
            ReferenceDump::bytes("view.bin",view,sizeof view);
            ReferenceDump::bytes("lamps.bin",true_.usedLamps.data(),true_.usedLamps.size()*sizeof(Lamp));
        }
        ReferenceDump::write(ctx,{{"material",materialSRV_.Get()},{"eyedepth",z},{"world",frame.world.Get()},
                                  {"depth",frame.depth.Get()},{"light",sample.light},{"normals",sample.normals},
                                  {"shadow",lamps?true_.shadow.Get():nullptr}});
#endif
        lab::passMark(2);
        ctx->PSSetShaderResources(0,3,none);
        ctx->PSSetShaderResources(10,1,none);
        if(planes_.valid) {
            reducePlanes(ctx,w,h);
            lab::passMark(3);
            archive_.record(device_.Get(),ctx,info,(w+7)/8,(h+7)/8,gainSRV_.Get(),receiverSRV_.Get());
        } else archive_.invalidate();
        lab::passMark(4);
        reference_={frame.world,frame.depth,info,{}};
        if(depthFormat==DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS) {
            reference_.taggedDepth=z;
            retainNeutral();
        }
        if(planes_.valid) {
            ctx->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
            reference_.mixed=mixed;
            reference_.steady=steadyPicture(ctx,frame);
        }
        reference_.trueLight=lamps;
        // Keep the alias tied to the exact source reference. Never use a
        // decoded SRV from the previous packet after a format or map change.
        if(worldFormat==DXGI_FORMAT_R8G8B8A8_UNORM) {
            ComPtr<ID3D11Resource> r;
            ComPtr<ID3D11Texture2D> image;
            frame.world->GetResource(&r);
            if(SUCCEEDED(r.As(&image))) {
                D3D11_TEXTURE2D_DESC d{};image->GetDesc(&d);
                if(d.Format==DXGI_FORMAT_R8G8B8A8_TYPELESS && d.Width==info.width && d.Height==info.height &&
                   d.MipLevels==1 && d.ArraySize==1 && d.SampleDesc.Count==1) {
                    D3D11_SHADER_RESOURCE_VIEW_DESC srgb{};
                    srgb.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;srgb.Texture2D.MipLevels=1;
                    srgb.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
                    device_->CreateShaderResourceView(image.Get(),&srgb,&reference_.decoded);
#ifdef GW2VR_TEST_SHADE_POOL
                    shadePool_.alias(image.Get(),reference_.decoded.Get());
#endif
                }
            }
        }
        return true;
    }
    void init(ID3D11Device* device) {
        if(!device) throw std::runtime_error("Missing lighting device");
        if(device_.Get()==device && constants_) return;
        *this=LitStereo{};
        device_=device;
        D3D11_SAMPLER_DESC filter{};
        filter.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        filter.AddressU=filter.AddressV=filter.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        filter.ComparisonFunc=D3D11_COMPARISON_NEVER;filter.MaxLOD=8;filter.MaxAnisotropy=1;
        check(device_->CreateSamplerState(&filter,&linear_),"Lighting sampler");
        bloom_.init(device);
        auto vs=compile("vs","vs_5_0"),ps=compile("ps","ps_5_0");
        check(device->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,&vs_),"Lit VS");
        check(device->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&ps_),"Lit PS");
        try {
            auto opaque=compile("opaquePS","ps_5_0");
            check(device->CreatePixelShader(opaque->GetBufferPointer(),opaque->GetBufferSize(),nullptr,&opaquePS_),
                  "Pre-refraction lighting");
        } catch(...) {opaquePS_.Reset();} // The general shader handles both layers.
        try {
            auto first=compile("opaqueFirstPS","ps_5_0");
            check(device->CreatePixelShader(first->GetBufferPointer(),first->GetBufferSize(),nullptr,&opaqueFirstPS_),
                  "First light pass");
        } catch(...) {opaqueFirstPS_.Reset();} // Then the eye is lit in one pass.
        try {
            auto first=compile("firstPS","ps_5_0");
            check(device->CreatePixelShader(first->GetBufferPointer(),first->GetBufferSize(),nullptr,&firstPS_),
                  "First general light pass");
        } catch(...) {firstPS_.Reset();}
#if defined(GW2VR_FIXED_SHADERS) && (defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_TEST_SPARSE_LIGHT) || defined(GW2VR_TEST_DENSE_LIGHT))
        // Never compile on a live frame and never select half a family.
        for(unsigned opaque=0;opaque<2;++opaque)try {
            SurfacePass next;
            auto first=compile(opaque?"surfaceOpaqueFirst":"surfaceFirst","ps_5_0");
            auto rest=compile(opaque?"surfaceOpaqueRest":"surfaceRest","ps_5_0");
            check(device->CreatePixelShader(first->GetBufferPointer(),first->GetBufferSize(),nullptr,&next.first),"Surface leading");
            check(device->CreatePixelShader(rest->GetBufferPointer(),rest->GetBufferSize(),nullptr,&next.rest),"Surface residual");
            surfaces_[opaque]=std::move(next);
        } catch(...) {surfaces_[opaque]={};}
#endif
        try {
            auto a=compile("opaqueHalfPS","ps_5_0"),b=compile("halfPS","ps_5_0");
            check(device->CreatePixelShader(a->GetBufferPointer(),a->GetBufferSize(),nullptr,&halves_.opaque),"Half estimates");
            check(device->CreatePixelShader(b->GetBufferPointer(),b->GetBufferSize(),nullptr,&halves_.general),"Half estimates");
        } catch(...) {halves_.opaque.Reset();} // Then every pixel makes its own estimate.
        // Optional. Without it every scene is estimated afresh.
        try {
            auto keep=compile("keepLight","ps_5_0");
            check(device->CreatePixelShader(keep->GetBufferPointer(),keep->GetBufferSize(),nullptr,&memory_.keep),"Light memory");
        } catch(...) {memory_.keep.Reset();}
        // Optional. Without it the picture is filtered bilinearly.
        try {
            auto make=compile("steadyPicture","cs_5_0");
            check(device->CreateComputeShader(make->GetBufferPointer(),make->GetBufferSize(),nullptr,&steady_.make),"Steady picture");
        } catch(...) {steady_.make.Reset();}
        // Optional. Without it a mixed pixel counts as ground.
        try {
            auto make=compile("markMixed","cs_5_0");
            check(device->CreateComputeShader(make->GetBufferPointer(),make->GetBufferSize(),nullptr,&mixed_.make),"Mixed pixels");
        } catch(...) {mixed_.make.Reset();}
        try {
            auto make=compile("measureHalo","cs_5_0");
            check(device->CreateComputeShader(make->GetBufferPointer(),make->GetBufferSize(),nullptr,&halo_.make),"Emitter depth");
        } catch(...) {halo_.make.Reset();}
        // Optional. Never prevent creation of the ordinary full-eye path.
        try {
            auto bands=compile("lensVS","vs_5_0");
            if(bands)device->CreateVertexShader(bands->GetBufferPointer(),bands->GetBufferSize(),nullptr,&lensVS_);
        } catch(...) {lensVS_.Reset();}
        auto sky=compile("gatherSky","ps_5_0");
        check(device->CreatePixelShader(sky->GetBufferPointer(),sky->GetBufferSize(),nullptr,&skyPS_),"Sky PS");
        auto solid=compile("skySolidity","ps_5_0");
        check(device->CreatePixelShader(solid->GetBufferPointer(),solid->GetBufferSize(),nullptr,&solidPS_),"Sky solidity PS");
        auto gain=compile("measureGain","ps_5_0");
        check(device->CreatePixelShader(gain->GetBufferPointer(),gain->GetBufferSize(),nullptr,&gainPS_),"Illumination PS");
        // Optional neutral reference path. Off-axis and fallback measurement
        // always use the general program, including on constrained devices.
        neutralGainPS_.Reset();
        try {
            auto neutral=compile("measureNeutralGain","ps_5_0");
            device->CreatePixelShader(neutral->GetBufferPointer(),neutral->GetBufferSize(),nullptr,&neutralGainPS_);
        } catch(...) {neutralGainPS_.Reset();}
        rowGainPS_.Reset();
        try {
            auto rows=compile("measureRowGain","ps_5_0");
            if(rows)device->CreatePixelShader(rows->GetBufferPointer(),rows->GetBufferSize(),nullptr,&rowGainPS_);
        } catch(...) {rowGainPS_.Reset();}
        columnGain_.Reset();
        try {
            auto code=compile("measureColumns","cs_5_0");
            if(code)device->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&columnGain_);
        } catch(...) {columnGain_.Reset();}
        auto response=compile("finishEye","ps_5_0");
        check(device->CreatePixelShader(response->GetBufferPointer(),response->GetBufferSize(),nullptr,&responsePS_),"Eye display response");
        auto point=compile("pointerVS","vs_5_0"),ink=compile("pointerPS","ps_5_0");
        check(device->CreateVertexShader(point->GetBufferPointer(),point->GetBufferSize(),nullptr,&pointerVS_),"3D cursor VS");
        check(device->CreatePixelShader(ink->GetBufferPointer(),ink->GetBufferSize(),nullptr,&pointerPS_),"3D cursor PS");
        auto previous=compile("poseVS","vs_5_0"),transfer=compile("posePS","ps_5_0");
        device->CreateVertexShader(previous->GetBufferPointer(),previous->GetBufferSize(),nullptr,&poseVS_);
        device->CreatePixelShader(transfer->GetBufferPointer(),transfer->GetBufferSize(),nullptr,&posePS_);
        D3D11_TEXTURE2D_DESC bands{};
        bands.Width=bandWidth;
        bands.Height=bandHeight;
        bands.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        bands.ArraySize=bands.MipLevels=bands.SampleDesc.Count=1;
        bands.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> texture;
        check(device->CreateTexture2D(&bands,nullptr,&texture),"Sky bands");
        check(device->CreateRenderTargetView(texture.Get(),nullptr,&bandsRT_),"Sky target");
        check(device->CreateShaderResourceView(texture.Get(),nullptr,&bands_),"Sky samples");
        bands.Width=40+48;bands.Height=25; // the last row: openPicture
        bands.Format=DXGI_FORMAT_R16_UNORM;
        check(device->CreateTexture2D(&bands,nullptr,&texture),"Sky solidity");
        check(device->CreateRenderTargetView(texture.Get(),nullptr,&solidRT_),"Sky solidity target");
        check(device->CreateShaderResourceView(texture.Get(),nullptr,&solid_),"Sky solidity samples");
        D3D11_BLEND_DESC blends{};
        auto& blend=blends.RenderTarget[0];
        blend.BlendEnable=TRUE;
        blend.SrcBlend=D3D11_BLEND_SRC_ALPHA;
        blend.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
        blend.SrcBlendAlpha=D3D11_BLEND_ONE;
        blend.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
        blend.BlendOp=blend.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        blend.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        check(device->CreateBlendState(&blends,&edgeBlend_),"Lighting edge blend");
        // The same for the eye, and the light it leaves for later as it is.
        blends.IndependentBlendEnable=TRUE;
        blends.RenderTarget[1].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        device->CreateBlendState(&blends,&memory_.blend);
        blends.IndependentBlendEnable=FALSE;blends.RenderTarget[1]={};
        blend.SrcBlend=D3D11_BLEND_ONE;
        blend.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED|D3D11_COLOR_WRITE_ENABLE_GREEN|D3D11_COLOR_WRITE_ENABLE_BLUE;
        check(device->CreateBlendState(&blends,&effectBlend_),"Translucent layer blend");
        blend.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        check(device->CreateBlendState(&blends,&coverBlend_),"Late cursor blend");
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth=sizeof(Constants);
        desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        check(device->CreateBuffer(&desc,nullptr,&constants_),"Lit constants");
        desc.ByteWidth=sizeof(PointerParams);
        check(device->CreateBuffer(&desc,nullptr,&pointerParams_),"3D cursor constants");
    }
    // Only what pointer() needs. The headset thread draws no world itself.
    void initPointer(ID3D11Device* device) {
        *this=LitStereo{};
        device_=device;
        auto point=compile("pointerVS","vs_5_0"),ink=compile("pointerPS","ps_5_0");
        check(device->CreateVertexShader(point->GetBufferPointer(),point->GetBufferSize(),nullptr,&pointerVS_),"3D cursor VS");
        check(device->CreatePixelShader(ink->GetBufferPointer(),ink->GetBufferSize(),nullptr,&pointerPS_),"3D cursor PS");
        D3D11_BLEND_DESC blends{};
        auto& blend=blends.RenderTarget[0];
        blend.BlendEnable=TRUE;
        blend.SrcBlend=blend.SrcBlendAlpha=D3D11_BLEND_ONE;
        blend.DestBlend=blend.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
        blend.BlendOp=blend.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        blend.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED|D3D11_COLOR_WRITE_ENABLE_GREEN|D3D11_COLOR_WRITE_ENABLE_BLUE;
        check(device->CreateBlendState(&blends,&effectBlend_),"Translucent layer blend");
        blend.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        check(device->CreateBlendState(&blends,&coverBlend_),"Late cursor blend");
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth=sizeof(PointerParams);
        desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        check(device->CreateBuffer(&desc,nullptr,&pointerParams_),"3D cursor constants");
    }
    // The input image pair consists solely of GPU copies. All processing
    // and shader work here is on the XR worker's private device.
    // One private, reusable D32 witness per source packet containing
    // refractive solids. Compute before splitting, independent of eye FOV.
    template<class Render>
    ID3D11ShaderResourceView* measureReaders(ID3D11DeviceContext* ctx,const FrameInfo& f,Render render) {
        if(!owns(ctx) || !f.width || !f.height || f.width>4096 || f.height>4096 ||
           !f.lens.valid() || !std::isfinite(f.lens.tanX) || !std::isfinite(f.lens.tanY)) return nullptr;
        if(!readersTarget_ || format(readersDepth_.Get(),f.width,f.height)!=DXGI_FORMAT_R32_FLOAT) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=f.width;d.Height=f.height;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_R32_TYPELESS;
            d.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
            D3D11_DEPTH_STENCIL_VIEW_DESC ds{};
            ds.Format=DXGI_FORMAT_D32_FLOAT;ds.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
            D3D11_SHADER_RESOURCE_VIEW_DESC s{};
            s.Format=DXGI_FORMAT_R32_FLOAT;s.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;s.Texture2D.MipLevels=1;
            ComPtr<ID3D11Texture2D> t;
            ComPtr<ID3D11ShaderResourceView> input;
            ComPtr<ID3D11DepthStencilView> target;
            if(FAILED(device_->CreateTexture2D(&d,nullptr,&t)) ||
               FAILED(device_->CreateDepthStencilView(t.Get(),&ds,&target)) ||
               FAILED(device_->CreateShaderResourceView(t.Get(),&s,&input))) return nullptr;
            readersDepth_=std::move(input);readersTarget_=std::move(target);
        }
        Eye source;
        source.left=-f.lens.tanX;source.right=f.lens.tanX;
        source.down=-f.lens.tanY;source.up=f.lens.tanY;
        ctx->ClearDepthStencilView(readersTarget_.Get(),D3D11_CLEAR_DEPTH,0,0);
        try {render(readersTarget_.Get(),source);}
        catch(...) {
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            return nullptr;
        }
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        return readersDepth_.Get();
    }
    // One allocation holds both byte-exact input for the colour fit and
    // linear samples for the two eyes. No full-frame conversion or copy.
    static bool incidentTexture(ID3D11Device* device,UINT width,UINT height,
                                ComPtr<ID3D11ShaderResourceView>& view,
                                ComPtr<ID3D11UnorderedAccessView>& output,
                                const uint32_t* initial=nullptr) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=width;d.Height=height;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R8G8B8A8_TYPELESS;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
        D3D11_SHADER_RESOURCE_VIEW_DESC read{};
        read.Format=DXGI_FORMAT_R8G8B8A8_UNORM;read.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
        read.Texture2D.MipLevels=1;
        D3D11_UNORDERED_ACCESS_VIEW_DESC write{};
        write.Format=read.Format;write.ViewDimension=D3D11_UAV_DIMENSION_TEXTURE2D;
        D3D11_SUBRESOURCE_DATA data{initial,width*4,0};
        ComPtr<ID3D11Texture2D> t;
        ComPtr<ID3D11ShaderResourceView> sr;
        ComPtr<ID3D11UnorderedAccessView> ua;
        if(FAILED(device->CreateTexture2D(&d,initial?&data:nullptr,&t)) ||
           FAILED(device->CreateShaderResourceView(t.Get(),&read,&sr)) ||
           FAILED(device->CreateUnorderedAccessView(t.Get(),&write,&ua))) return false;
        view=std::move(sr);output=std::move(ua);
        return true;
    }
    // The colour curve of the last scene, and how much of the next fit counts.
    // A scene from elsewhere or after a pause stands on its own.
    struct LastCurve {
        ComPtr<ID3D11ShaderResourceView> view;
        uint64_t capturedMs{};
        decltype(FrameInfo::sequence) sequence{};
        decltype(FrameInfo::generation) generation{};
        decltype(FrameInfo::map) map{};
    } lastCurve_;
    float curveShare(const FrameInfo& f) const noexcept {
        const auto& l=lastCurve_;
        if(!switches::steadyCurve.on() || !l.view || !f.capturedMs || f.generation!=l.generation || f.map!=l.map ||
           f.sequence<=l.sequence || f.capturedMs<=l.capturedMs || f.capturedMs-l.capturedMs>1500) return 1;
        return 1.f-std::exp(-float(f.capturedMs-l.capturedMs)/1000.f);
    }
    // Reused for both eyes. The grid is rebuilt from scratch for every
    // measured scene and has no lifetime or invalidation across packets.
    bool prepareHalo(Constants& data) {
        if(!halo_.make) return false;
        const auto stride=std::clamp((data.sourceH+360u)/720u,1u,4u);
        const auto pitch=8u*stride;
        const UINT w=(data.sourceW+pitch-1)/pitch,h=(data.sourceH+pitch-1)/pitch;
        if(w!=halo_.width || h!=halo_.height) {
            halo_.width=w;halo_.height=h;
            halo_.view.Reset();halo_.output.Reset();
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
            ComPtr<ID3D11Texture2D> texture;
            if(FAILED(device_->CreateTexture2D(&d,nullptr,&texture)) ||
               FAILED(device_->CreateUnorderedAccessView(texture.Get(),nullptr,&halo_.output)) ||
               FAILED(device_->CreateShaderResourceView(texture.Get(),nullptr,&halo_.view))) return false;
        }
        if(!halo_.view || !halo_.output) return false;
        data.pad=float(stride);data.size[0]=1.f/w;data.size[1]=1.f/h;
        return true;
    }
    bool separate(ID3D11DeviceContext* ctx,Sample& frame,
                  ID3D11ShaderResourceView* surface=nullptr,float slope=0,float offset=0,
                  ID3D11ShaderResourceView* native=nullptr,ID3D11ShaderResourceView* readers=nullptr,
                  float coverageEnd=1.f) {
        const auto& f=frame.info;
        if(!owns(ctx) || !frame.world || !frame.depth || !frame.opaqueColor || !frame.surfaceColor ||
           !f.width || !f.height || !f.lens.valid() || !(f.zFar>0) || frame.separated) return false;
        if(surface && ((coverageEnd!=1.f && coverageEnd!=SurfaceDepth::end) || !(slope>=1 && offset<0) || !std::isfinite(slope) || !std::isfinite(offset) ||
            format(surface,f.width,f.height)!=DXGI_FORMAT_R32_FLOAT)) return false;
        if(!fitCS_) {
            auto cs=compile("fitDisplay","cs_5_0");
            if(FAILED(device_->CreateComputeShader(cs->GetBufferPointer(),cs->GetBufferSize(),nullptr,&fitCS_))) return false;
        }
        if(!responseCS_) {
            auto cs=compile("measureResponse","cs_5_0");
            if(FAILED(device_->CreateComputeShader(cs->GetBufferPointer(),cs->GetBufferSize(),nullptr,&responseCS_))) return false;
        }
        if(!responseTable_ || !responseSum_) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=128;d.Height=7;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_R32G32_FLOAT;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
            ComPtr<ID3D11Texture2D> data;
            ComPtr<ID3D11ShaderResourceView> table;
            ComPtr<ID3D11UnorderedAccessView> sums;
            if(FAILED(device_->CreateTexture2D(&d,nullptr,&data)) ||
               FAILED(device_->CreateUnorderedAccessView(data.Get(),nullptr,&sums)) ||
               FAILED(device_->CreateShaderResourceView(data.Get(),nullptr,&table))) return false;
            responseTable_=std::move(table);responseSum_=std::move(sums);
        }
        if(!separateCS_) {
            auto cs=compile("separateSurface","cs_5_0");
            if(FAILED(device_->CreateComputeShader(cs->GetBufferPointer(),cs->GetBufferSize(),nullptr,&separateCS_))) return false;
        }
        ComPtr<ID3D11ShaderResourceView> result[4];
        ComPtr<ID3D11UnorderedAccessView> outputs[4];
#ifdef GW2VR_TEST_SHADE_POOL
        audit::ShadeStats::Clock allocate(audit::shadeStats.clock,audit::shadeStats.separateUs);
#endif
        for(unsigned i=0;i<4;++i) {
#ifdef GW2VR_TEST_SHADE_POOL
            if(i<3 && shadePool_.acquire(ctx,device_.Get(),f.width,f.height,i,result[i],outputs[i]))continue;
#endif
            if(!i && incidentTexture(device_.Get(),f.width,f.height,result[0],outputs[0])) continue;
            D3D11_TEXTURE2D_DESC d{};
            d.Width=f.width;d.Height=f.height;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
            d.Format=i==2?DXGI_FORMAT_R32_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM;
            if(i==3) { d.Width=7;d.Height=1;d.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; }
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
            ComPtr<ID3D11Texture2D> tex;
            if(FAILED(device_->CreateTexture2D(&d,nullptr,&tex)) ||
               FAILED(device_->CreateUnorderedAccessView(tex.Get(),nullptr,&outputs[i])) ||
               FAILED(device_->CreateShaderResourceView(tex.Get(),nullptr,&result[i]))) return false;
        }
#ifdef GW2VR_TEST_SHADE_POOL
        allocate.stop();
#endif
        Constants data{{},{},f.zFar,{},{f.lens.tanX,f.lens.tanY},{},f.width,f.height,0,1,{},0};
        if(native) {
            if(!surface || format(native,f.width,f.height)!=DXGI_FORMAT_R32_FLOAT) return false;
            data.flags|=2u;
        }
        if(readers) {
            if(format(readers,f.width,f.height)!=DXGI_FORMAT_R32_FLOAT) return false;
            data.flags|=4u;
        }
        if(surface) {
            data.axisX[3]=slope;
            data.axisY[2]=SurfaceDepth::clipTolerance;
            data.axisY[3]=1.f/coverageEnd;
            data.axisZ[3]=offset;
            data.flags|=1u;
            if(SurfaceDepth::farPlane(slope,offset,f.zFar)) data.flags|=8u;
        }
        ID3D11ShaderResourceView* marks[6]{};
        const unsigned markCount=switches::groundMarks.on()?std::min(frame.marks,3u):0u;
        for(unsigned i=0;i<markCount;++i) {marks[i]=frame.markBefore[i].Get();marks[3+i]=frame.markAfter[i].Get();}
        data.flags|=markCount<<4;
        const bool halo=native && prepareHalo(data);
        if(halo) data.flags|=64u;
        ComPtr<ID3D11ShaderResourceView> response;
        auto* field=switches::eyeBloom.on() ? bloom_.measure(device_.Get(),ctx,linear_.Get(),f.width,f.height,
            frame.opaqueColor.Get(),frame.surfaceColor.Get(),frame.world.Get(),response) : nullptr;
        if(field) {
            data.flags|=128u;
            ID3D11ShaderResourceView* optics[]{field,response.Get()};
            ctx->CSSetShaderResources(51,2,optics);
            ctx->CSSetSamplers(0,1,linear_.GetAddressOf());
        }
        // The fit has its own flags. The other passes read theirs below.
        if(switches::unmixEdges.on()) data.flags|=256u;
        const uint32_t separateFlags=data.flags;
        const float share=curveShare(f);
        data.flags=(share<1?8u:0u)|(field?128u:0u)|(separateFlags&256u);data.axisX[0]=share;
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
        ID3D11ShaderResourceView* inputs[]={frame.world.Get(),frame.depth.Get(),frame.opaqueColor.Get(),frame.surfaceColor.Get()};
        ID3D11UnorderedAccessView* out[]={outputs[0].Get(),outputs[1].Get(),outputs[2].Get(),outputs[3].Get()};
        ctx->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ctx->CSSetShaderResources(0,2,inputs);
        ctx->CSSetShaderResources(8,2,inputs+2);
        ID3D11UnorderedAccessView* none[4]{};
        ID3D11ShaderResourceView* empty[2]{};
        ctx->CSSetShader(fitCS_.Get(),nullptr,0);
        if(share<1) ctx->CSSetShaderResources(18,1,lastCurve_.view.GetAddressOf());
        ctx->CSSetUnorderedAccessViews(5,1,out+3,nullptr);
        ctx->Dispatch(1,1,1);
        ctx->CSSetUnorderedAccessViews(5,1,none,nullptr);
        lastCurve_={result[3],f.capturedMs,f.sequence,f.generation,f.map};
        data.flags=separateFlags;data.axisX[0]=0;
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
        ctx->CSSetShaderResources(18,1,result[3].GetAddressOf());
        ctx->CSSetShader(responseCS_.Get(),nullptr,0);
        ctx->CSSetUnorderedAccessViews(6,1,responseSum_.GetAddressOf(),nullptr);
        ctx->Dispatch(1,1,1);
        ctx->CSSetUnorderedAccessViews(6,1,none,nullptr);
        ctx->CSSetShaderResources(27,1,responseTable_.GetAddressOf());
        ctx->CSSetShaderResources(12,1,&surface);
        ctx->CSSetShaderResources(17,1,&native);
        ctx->CSSetShaderResources(20,1,&readers);
        ctx->CSSetShaderResources(34,6,marks);
        if(halo) {
            ctx->CSSetShader(halo_.make.Get(),nullptr,0);
            ctx->CSSetUnorderedAccessViews(7,1,halo_.output.GetAddressOf(),nullptr);
            ctx->Dispatch(halo_.width,halo_.height,1);
            ctx->CSSetUnorderedAccessViews(7,1,none,nullptr);
            ctx->CSSetShaderResources(50,1,halo_.view.GetAddressOf());
            ctx->CSSetSamplers(0,1,linear_.GetAddressOf());
        }
        ctx->CSSetShader(separateCS_.Get(),nullptr,0);
        ctx->CSSetUnorderedAccessViews(2,3,out,nullptr);
        ctx->Dispatch((f.width+15)/16,(f.height+15)/16,1);
        ID3D11Buffer* blank=nullptr;
        ctx->CSSetUnorderedAccessViews(2,3,none,nullptr);
        ctx->CSSetShaderResources(0,2,empty);
        ctx->CSSetShaderResources(8,2,empty);
        ctx->CSSetShaderResources(12,1,empty);
        ctx->CSSetShaderResources(17,2,empty);
        ctx->CSSetShaderResources(20,1,empty);
        ctx->CSSetShaderResources(27,1,empty);
        ID3D11ShaderResourceView* noMarks[6]{};
        ctx->CSSetShaderResources(34,6,noMarks);
        if(field)ctx->CSSetShaderResources(51,2,empty);
        if(field || halo) {
            ID3D11SamplerState* noFilter=nullptr;
            ctx->CSSetSamplers(0,1,&noFilter);
            ctx->CSSetShaderResources(50,1,empty);
        }
#ifdef GW2VR_RIG
        if(SkyDump::wanted()) SkyDump::write(ctx,f.sequence,f.capturedMs,f.camera.position,{{"finished",frame.world.Get()},{"depth",frame.depth.Get()},
            {"pre",frame.opaqueColor.Get()},{"post",frame.surfaceColor.Get()},{"cover",surface},{"native",native},{"readers",readers},
            {"clean",result[0].Get()},{"layer",result[1].Get()},{"curve",result[3].Get()}});
#endif
        frame.markBefore={};frame.markAfter={};frame.marks=0;
        ctx->CSSetConstantBuffers(0,1,&blank);
        ctx->CSSetShader(nullptr,nullptr,0);
        frame.world=std::move(result[0]);
        frame.effectColor=std::move(result[1]);frame.effectDepth=std::move(result[2]);
        frame.displayCurve=std::move(result[3]);
        frame.displayBloom=std::move(response);
        frame.ownEdges=(separateFlags&256u)!=0;
        frame.effectSlope=1;frame.effectOffset=-.08f;
        frame.separated=true;
        frame.observerLight=false;
        if(!frame.auditSource) {frame.opaqueColor.Reset();frame.surfaceColor.Reset();}
        return true;
    }
    // Optional pass. Keep ordinary lighting functional on unsupported GPUs.
    bool prepareRecovery() {
        if(surfaceRaster_) return true;
        if(!device_ || attemptedRecovery_) return false;
        attemptedRecovery_=true; // An unsupported device must not recompile on every eye.
        try {
            auto vs=compile("recoverVS","vs_5_0"),ps=compile("recoverPS","ps_5_0");
            check(device_->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,&surfaceVS_),"Recovery VS");
            check(device_->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&surfacePS_),"Recovery PS");
            D3D11_DEPTH_STENCIL_DESC z{};
            z.DepthEnable=TRUE;z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
            z.DepthFunc=D3D11_COMPARISON_GREATER;
            check(device_->CreateDepthStencilState(&z,&surfaceDepth_),"Recovery depth");
            D3D11_RASTERIZER_DESC r{};
            r.CullMode=D3D11_CULL_BACK;r.FillMode=D3D11_FILL_SOLID;r.DepthClipEnable=TRUE;
            check(device_->CreateRasterizerState(&r,&recoveryRaster_),"Recovery raster");
            r.CullMode=D3D11_CULL_NONE;
            check(device_->CreateRasterizerState(&r,&surfaceRaster_),"Pose raster");
            return true;
        } catch(...) {return false;}
    }
    bool prepareDome() {
        if(dome_.attempted) return dome_.readback!=nullptr;
        dome_.attempted=true;
        try {
            auto cs=compile("paintSky","cs_5_0");
            check(device_->CreateComputeShader(cs->GetBufferPointer(),cs->GetBufferSize(),nullptr,&dome_.update),"Sky cache shader");
            D3D11_TEXTURE2D_DESC d{};
            d.Width=3072;d.Height=2048;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_R32_UINT;d.BindFlags=D3D11_BIND_UNORDERED_ACCESS|D3D11_BIND_SHADER_RESOURCE;
            ComPtr<ID3D11Texture2D> map;
            check(device_->CreateTexture2D(&d,nullptr,&map),"Sky cube");
            check(device_->CreateUnorderedAccessView(map.Get(),nullptr,&dome_.output),"Sky output");
            check(device_->CreateShaderResourceView(map.Get(),nullptr,&dome_.view),"Sky map");
            D3D11_BUFFER_DESC b{};b.ByteWidth=sizeof(SkyEvidence);b.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
            check(device_->CreateBuffer(&b,nullptr,&dome_.stats),"Sky stats");
            D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
            u.Format=DXGI_FORMAT_R32_UINT;u.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;u.Buffer.NumElements=12;
            check(device_->CreateUnorderedAccessView(dome_.stats.Get(),&u,&dome_.counters),"Sky counters");
            u.Buffer.NumElements=4;
            check(device_->CreateUnorderedAccessView(dome_.stats.Get(),&u,&dome_.current),"Sky scene counters");
            u.Buffer.FirstElement=4;u.Buffer.NumElements=8;
            check(device_->CreateUnorderedAccessView(dome_.stats.Get(),&u,&dome_.change),"Sky change counters");
            d.Width/=16;d.Height/=16;
            check(device_->CreateTexture2D(&d,nullptr,map.ReleaseAndGetAddressOf()),"Sky anchors");
            check(device_->CreateUnorderedAccessView(map.Get(),nullptr,&dome_.anchor),"Sky anchor output");
            // The tint, and beside it how far a guess may follow the scenery.
            d.Width=2;d.Height=1;d.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            check(device_->CreateTexture2D(&d,nullptr,&dome_.lastTint),"Last sky tint");
            check(device_->CreateShaderResourceView(dome_.lastTint.Get(),nullptr,&dome_.lastTintView),"Last sky tint view");
            d.Width=bandWidth;d.Height=bandHeight;d.BindFlags|=D3D11_BIND_RENDER_TARGET;
            for(unsigned i=0;i<4;++i) {
                ComPtr<ID3D11Texture2D> loose;
                check(device_->CreateTexture2D(&d,nullptr,&loose),"Sparse sky");
                check(device_->CreateRenderTargetView(loose.Get(),nullptr,&dome_.looseTargets[i/2][i%2]),"Sparse sky target");
                check(device_->CreateShaderResourceView(loose.Get(),nullptr,&dome_.looseViews[i/2][i%2]),"Sparse sky view");
            }
            D3D11_BUFFER_DESC g{};
            g.ByteWidth=UINT(sizeof(dome_.gain.table));g.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
            check(device_->CreateBuffer(&g,nullptr,&dome_.gains),"Sky gains");
            b.BindFlags=0;b.Usage=D3D11_USAGE_STAGING;b.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            check(device_->CreateBuffer(&b,nullptr,&dome_.readback),"Sky evidence");
            // Allocation failure keeps the original full-face dispatch.
            D3D11_BUFFER_DESC blocks{};
            blocks.ByteWidth=UINT(sizeof(SkyTiles::Commands));blocks.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
            if(SUCCEEDED(device_->CreateBuffer(&blocks,nullptr,&dome_.commands)))
                dome_.tiles.reset(new(std::nothrow) SkyTiles{});
            prepareSkyFilter();
        } catch(...) {return false;}
        return true;
    }
    // Only the GPU's private eye device owns this filtered view. The
    // packed map remains usable if a device lacks floating point mipmaps.
    void prepareSkyFilter() {
        try {
            constexpr auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
            UINT support{};
            if(FAILED(device_->CheckFormatSupport(fmt,&support)) ||
               !(support&D3D11_FORMAT_SUPPORT_MIP_AUTOGEN)) return;
            auto cs=compile("reduceSky","cs_5_0");
            check(device_->CreateComputeShader(cs->GetBufferPointer(),cs->GetBufferSize(),nullptr,&dome_.reduce),"Sky reduction");
            D3D11_TEXTURE2D_DESC d{};
            d.Width=d.Height=256;d.ArraySize=6;d.MipLevels=9;d.SampleDesc.Count=1;
            d.Format=fmt;
            d.BindFlags=D3D11_BIND_UNORDERED_ACCESS|D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
            d.MiscFlags=D3D11_RESOURCE_MISC_TEXTURECUBE|D3D11_RESOURCE_MISC_GENERATE_MIPS;
            ComPtr<ID3D11Texture2D> field;
            check(device_->CreateTexture2D(&d,nullptr,&field),"Sky colour and weight");
            D3D11_UNORDERED_ACCESS_VIEW_DESC base{};
            base.Format=fmt;base.ViewDimension=D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
            base.Texture2DArray.ArraySize=6;
            check(device_->CreateUnorderedAccessView(field.Get(),&base,&dome_.base),"Sky reduction output");
            D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format=fmt;srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURECUBE;
            srv.TextureCube.MipLevels=d.MipLevels;
            check(device_->CreateShaderResourceView(field.Get(),&srv,&dome_.radiance),"Sky radiance");
            // The spread is a small difference of large squares, and half
            // precision flickers. A device that cannot filter more does
            // without: an unbound time shows no mixture of ages.
            constexpr auto precise=DXGI_FORMAT_R32G32B32A32_FLOAT;
            constexpr UINT needed=D3D11_FORMAT_SUPPORT_MIP_AUTOGEN|D3D11_FORMAT_SUPPORT_SHADER_SAMPLE|
                D3D11_FORMAT_SUPPORT_TEXTURECUBE|D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW;
            if(FAILED(device_->CheckFormatSupport(precise,&support)) || (support&needed)!=needed) return;
            d.Format=base.Format=srv.Format=precise;
            field.Reset();
            check(device_->CreateTexture2D(&d,nullptr,&field),"Sky time distribution");
            check(device_->CreateUnorderedAccessView(field.Get(),&base,&dome_.timeBase),"Sky time output");
            check(device_->CreateShaderResourceView(field.Get(),&srv,&dome_.moments),"Sky time sampling");
        } catch(...) {dome_.radiance.Reset();}
    }
    void updateDome(ID3D11DeviceContext* ctx,const Sample& frame,Constants& data) {
        const auto& f=frame.info;
        good_render::Camera world{};
        world.front[2]=world.up[1]=1;
        CameraDelta basis;
        if(!f.sequence || !f.capturedMs || data.mode!=1 ||
           !relativeCamera(f.camera,world,basis) || !prepareDome()) return;
        for(unsigned i=0;i<3;++i) {
            data.axisX[i]=basis.rotation[i];
            data.axisY[i]=basis.rotation[3+i];
            data.axisZ[i]=basis.rotation[6+i];
        }
        data.axisX[3]=dome_.tick();
        data.flags|=64u;
        if(!switches::forgetHiddenSky.on()) data.flags|=switches::keepHiddenSky;
        if(!switches::softenKeptSky.on()) data.flags|=switches::plainKeptSky;
        if(!switches::slowSmallSky.on()) data.flags|=switches::quickSmallSky;
        if(frame.separated && dome_.radiance) data.flags|=2048u;
        dome_.active=true;
        if(dome_.pending) {
            D3D11_MAPPED_SUBRESOURCE read{};
            if(SUCCEEDED(ctx->Map(dome_.readback.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&read))) {
                std::memcpy(&dome_.evidence,read.pData,sizeof(SkyEvidence));
                ctx->Unmap(dome_.readback.Get(),0);
                dome_.pending=false;
                dome_.gain.learn(dome_.evidence.before,dome_.evidence.after,dome_.evidence.age,
                                 dome_.evidence.again,dome_.clock);
            }
        }
        const bool filtered=(data.flags&2048u)!=0;
        if(sameCapture(dome_.info,f) && dome_.filtered==filtered) return;
        constexpr UINT zero[4]{};
        const auto& p=f.camera.position;
        const auto& old=dome_.info.camera.position;
        // Another map has another sky. Within one map only a teleport or a
        // very long pause clears it, and the last tint stays even then.
        const auto map=f.map?f.map:dome_.lastMap;
        const bool elsewhere=!dome_.info.capturedMs || (dome_.lastMap && map!=dome_.lastMap) ||
            f.generation!=dome_.info.generation || f.sequence<=dome_.info.sequence ||
            f.capturedMs<dome_.info.capturedMs;
        const uint64_t gap=elsewhere?0:f.capturedMs-dome_.info.capturedMs;
        const bool finished=switches::finishedSky.on(),other=finished!=dome_.finished;
        dome_.finished=finished;
        dome_.curve=finished && frame.separated?frame.displayCurve:nullptr;
        const bool reset=elsewhere || other || gap>=SkyTiles::expiryTicks*100 ||
            std::hypot(p[0]-old[0],p[1]-old[1],p[2]-old[2])>std::max(35.f,.06f*float(gap));
        if(reset) {
            ctx->ClearUnorderedAccessViewUint(dome_.output.Get(),zero);
            ctx->ClearUnorderedAccessViewUint(dome_.anchor.Get(),zero);
            ctx->ClearUnorderedAccessViewUint(dome_.change.Get(),zero);
            dome_.evidence={};dome_.nextPoll=0;dome_.pending=false;
            dome_.clock=0;dome_.gain={};
            dome_.tinted=dome_.bands=dome_.looseKnown[0]=dome_.looseKnown[1]=false;
        }
        if(elsewhere || other) {
            constexpr float none[8]{};
            ctx->UpdateSubresource(dome_.lastTint.Get(),0,nullptr,none,sizeof none,0);
        }
        dome_.clock+=std::min<uint64_t>(gap,2500);
        ++dome_.captures;
        data.axisX[3]=dome_.tick();
        dome_.gain.advance(dome_.clock);
        ctx->UpdateSubresource(dome_.gains.Get(),0,nullptr,dome_.gain.table.data(),0,0);
        unsigned blocks=0;
        if(auto* plan=dome_.tiles.get()) {
            const bool resumed=filtered && !dome_.filtered;
            if(reset) plan->clear();
            // The cube is cleared below. Fill every known direction at
            // once, not when its turn comes.
            else if(resumed) plan->revisit();
            plan->plan(data.axisX,data.axisY,data.axisZ,data.lens,dome_.clock);
            blocks=plan->count();
            if(blocks) {
                ctx->UpdateSubresource(dome_.commands.Get(),0,nullptr,plan->commands().data(),0,0);
                ctx->CSSetConstantBuffers(4,1,dome_.commands.GetAddressOf());
                data.flags|=131072u;
                // Never leave unobserved pixels from a different scene
                // or from a prior period with filtering turned off.
                if(filtered && (reset || resumed)) {
                    constexpr float clear[4]{};
                    ctx->ClearUnorderedAccessViewFloat(dome_.base.Get(),clear);
                    if(dome_.timeBase) ctx->ClearUnorderedAccessViewFloat(dome_.timeBase.Get(),clear);
                }
            }
        }
        dome_.info=f;dome_.lastMap=map;
        dome_.filtered=filtered;
        if(!frame.separated && frame.effectDepth) data.flags|=128u;
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
        data.flags&=~131072u;
        ctx->ClearUnorderedAccessViewUint(dome_.current.Get(),zero);
        ID3D11ShaderResourceView* input[]={frame.world.Get(),frame.depth.Get()};
        ID3D11UnorderedAccessView* output[]={dome_.output.Get(),dome_.counters.Get(),dome_.anchor.Get()};
        ctx->CSSetShader(dome_.update.Get(),nullptr,0);
        ctx->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ctx->CSSetShaderResources(0,2,input);
        ctx->CSSetShaderResources(7,1,frame.effectDepth.GetAddressOf());
        ctx->CSSetShaderResources(18,1,dome_.curve.GetAddressOf());
        ctx->CSSetConstantBuffers(5,1,dome_.gains.GetAddressOf());
        ctx->CSSetUnorderedAccessViews(0,3,output,nullptr);
        if(blocks)ctx->Dispatch(2,2,blocks);
        else ctx->Dispatch(3072/16,2048/16,1);
        ID3D11UnorderedAccessView* noUav[3]{};
        ID3D11ShaderResourceView* empty[2]{};
        ID3D11Buffer* noCB=nullptr;
        ctx->CSSetUnorderedAccessViews(0,3,noUav,nullptr);
        ctx->CSSetShaderResources(0,2,empty);
        ctx->CSSetShaderResources(7,1,empty);
        ctx->CSSetShaderResources(18,1,empty);
        if((data.flags&2048u)!=0) {
            ctx->CSSetShader(dome_.reduce.Get(),nullptr,0);
            ctx->CSSetShaderResources(6,1,dome_.view.GetAddressOf());
            ctx->CSSetUnorderedAccessViews(0,1,dome_.base.GetAddressOf(),nullptr);
            ctx->CSSetUnorderedAccessViews(6,1,dome_.timeBase.GetAddressOf(),nullptr);
            if(blocks)ctx->Dispatch(1,1,blocks);
            else ctx->Dispatch(256/8,256/8,6);
            ctx->CSSetUnorderedAccessViews(0,1,noUav,nullptr);
            ctx->CSSetShaderResources(6,1,empty);
            ctx->CSSetUnorderedAccessViews(6,1,noUav,nullptr);
            ctx->GenerateMips(dome_.radiance.Get());
            if(dome_.moments) ctx->GenerateMips(dome_.moments.Get());
        }
        ctx->CSSetConstantBuffers(0,1,&noCB);
        if(blocks)ctx->CSSetConstantBuffers(4,1,&noCB);
        ctx->CSSetConstantBuffers(5,1,&noCB);
        ctx->CSSetShader(nullptr,nullptr,0);
        if(!dome_.pending && f.capturedMs>=dome_.nextPoll) {
            ctx->CopyResource(dome_.readback.Get(),dome_.stats.Get());
            ctx->ClearUnorderedAccessViewUint(dome_.change.Get(),zero);
            dome_.pending=true;dome_.nextPoll=f.capturedMs+1500;
        }
    }
#ifdef GW2VR_TEST_MIRROR_INPUTS
    struct SkyCheck {
        ID3D11ShaderResourceView *atlas{},*radiance{},*moments{};
        ID3D11Buffer* stats{};
        unsigned blocks{};
    };
    SkyCheck inspectDome(ID3D11DeviceContext* ctx,const Sample& frame,bool dense) {
        if(!prepareDome())return {};
        if(dense)dome_.tiles.reset();
        Constants data{};
        data.mode=1;
        data.sourceW=frame.info.width;data.sourceH=frame.info.height;
        data.lens[0]=frame.info.lens.tanX;data.lens[1]=frame.info.lens.tanY;
        updateDome(ctx,frame,data);
        return {dome_.view.Get(),dome_.filtered?dome_.radiance.Get():nullptr,
                dome_.filtered?dome_.moments.Get():nullptr,dome_.stats.Get(),
                dome_.tiles?dome_.tiles->count():0};
    }
    // As on a device that cannot filter the ages.
    bool withoutSkyAges() {
        const bool had=prepareDome() && dome_.moments;
        dome_.moments.Reset();dome_.timeBase.Reset();
        return had;
    }
#endif
    bool domeActive() const noexcept {return dome_.active;}
    SkyEvidence skyEvidence() const noexcept {return dome_.evidence;}
#ifdef GW2VR_FRAME_AUDIT
    ID3D11ShaderResourceView* skyObservations() const noexcept {
        return dome_.active && dome_.filtered ? dome_.view.Get() : nullptr;
    }
#endif
    bool prepareCoverage(UINT w,UINT h) {
        // The packed winner addresses a desktop source pixel. The destination
        // is a separate 2D texture and can exceed 2^24 pixels.
        if(!device_ || !w || !h || w>maxEyeSide || h>maxEyeSide) return false;
        if(!attemptedCoverage_) {
            attemptedCoverage_=true;
            try {
                auto cs=compile("scatter","cs_5_0"),ps=compile("resolveCoverage","ps_5_0");
                check(device_->CreateComputeShader(cs->GetBufferPointer(),cs->GetBufferSize(),nullptr,&coverageCS_),"Coverage CS");
                check(device_->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&coveragePS_),"Coverage PS");
            } catch(...) {return false;}
            // Same source and ownership test. Specialize the fixed effect
            // flags once. A driver can decline this optional variant without
            // losing the ordinary particle or gap-fill path.
            try {
                auto cs=compile("effectScatter","cs_5_0");
                check(device_->CreateComputeShader(cs->GetBufferPointer(),cs->GetBufferSize(),nullptr,&effectScatter_),"Effect CS");
            } catch(...) {effectScatter_.Reset();}
        }
        if(!coverageCS_ || !coveragePS_) return false;
        if(w==candidateW_ && h==candidateH_) return candidates_ && candidateView_;
        candidateW_=w;candidateH_=h;
        candidates_.Reset();candidateView_.Reset();
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=w;desc.Height=h;desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R32_UINT;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
        ComPtr<ID3D11Texture2D> tex;
        return SUCCEEDED(device_->CreateTexture2D(&desc,nullptr,&tex)) &&
               SUCCEEDED(device_->CreateUnorderedAccessView(tex.Get(),nullptr,&candidates_)) &&
               SUCCEEDED(device_->CreateShaderResourceView(tex.Get(),nullptr,&candidateView_));
    }
    int effectCount(unsigned eye) const {return eye<2?effectCounters_[eye].count:-1;}
#ifdef GW2VR_TEST_EFFECT_ROUTE
    ID3D11ShaderResourceView* effectWinners() const noexcept {return candidateView_.Get();}
    void testEffectRoute(unsigned mode) {
        if((mode&2) && !effectResolve_) {
            auto ps=compile("effectResolve","ps_5_0");
            check(device_->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&effectResolve_),"Effect resolve");
        }
        effectRoute_=mode;
    }
#endif
    bool denseActive() const {return dense_;}
#if defined(GW2VR_TEST_MIRROR_INPUTS) || defined(GW2VR_MOTION_AUDIT)
    // Test only. Replay can associate a proposed gap fill with the
    // original camera ray and check it against both depth images.
    ID3D11ShaderResourceView* repairSources() const noexcept {
        return dense_ ? candidateView_.Get() : nullptr;
    }
#endif
    bool poseRepair() const noexcept {return poseRepair_;}
    bool poseLighting() const noexcept {return poseLight_;}
    int repairedPerMille(unsigned eye) const {return dense_ && eye<2 ? counters_[eye].perMille : -1;}
    // Count actual depth-test winners in a single fullscreen triangle.
    // Poll a previous sample without flushing or mapping either image.
    ID3D11Query* measure(ID3D11DeviceContext* ctx,unsigned eye,UINT pixels,bool fx=false) {
        if(eye>=2) return nullptr;
        auto& c=fx?effectCounters_[eye]:counters_[eye];
        if(c.pending) {
            UINT64 samples{};
            const auto hr=ctx->GetData(c.query.Get(),&samples,sizeof(samples),D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if(hr==S_FALSE) return nullptr;
            c.pending=false;
            c.count=hr==S_OK && samples<=c.pixels && pixels==c.pixels?int(samples):-1;
            c.perMille=hr==S_OK && samples<=c.pixels && pixels==c.pixels ?
                int((samples*1000+c.pixels/2)/c.pixels) : -1;
        }
        const auto now=GetTickCount64();
        if(now<c.next) return nullptr;
        c.next=now+1500;
        if(!c.query) {
            const D3D11_QUERY_DESC desc{D3D11_QUERY_OCCLUSION,0};
            if(FAILED(device_->CreateQuery(&desc,&c.query))) return nullptr;
        }
        c.pixels=pixels;c.pending=true;
        return c.query.Get();
    }
    // Borrowed only immediately after finishEye succeeds, on the same
    // private context. There is no additional eye image allocation or copy.
    const LightArchive& lightObservations() const noexcept {return archive_;}
#ifdef GW2VR_FRAME_AUDIT
    bool saveInputs(ID3D11DeviceContext* ctx,const Sample& frame,const ShineInput& shine,bool glass,
                    audit::LightInputs& inputs,const std::string& path) const {
        return inputs.capture(ctx,frame,shine,reference_.trueLight,true_.clearView.Get(),history_,glass,path);
    }
#endif
    ID3D11ShaderResourceView* preGradeEye() const noexcept {return materialSRV_.Get();}
    // The neutral material scratch is no longer needed after late shading.
    // Its sRGB SRV supplies this eye's linear image, including refraction.
    bool finishEye(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h,const Sample& frame,
                   const Eye& eye=Eye{}) {
        if(!frame.separated || !responsePS_ || !effectBlend_ || !owns(ctx) || !texture(rt,w,h) ||
           format(frame.displayCurve.Get(),7,1)!=DXGI_FORMAT_R32G32B32A32_FLOAT) return false;
        D3D11_RENDER_TARGET_VIEW_DESC target{};
        rt->GetDesc(&target);
        if(target.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D || target.Texture2D.MipSlice ||
           (target.Format!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB && target.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB &&
            target.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT) || !prepareGain(w,h,target.Format)) return false;
        ComPtr<ID3D11Resource> output;
        rt->GetResource(&output);
        if(output.Get()==materialCopy_.Get()) return false;
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CopySubresourceRegion(materialCopy_.Get(),0,0,0,0,output.Get(),0,nullptr);
        resolveWorld(ctx,rt,w,h,materialSRV_.Get(),w,h,frame.displayCurve.Get(),
                     frame.displayBloom.Get(),eye,frame.info.lens);
        return true;
    }
    // Mask only passes that fill one eye: recovery, lighting, effects and
    // the final resolve. Reference, mirror and material surfaces remain
    // complete. The margin around the lens feeds their neighbour samples.
    float selectCover(unsigned index,const LensBands* area) noexcept {
        static_assert(LensBands::count==64 && sizeof(LensBands::Rect)==16);
        activeCover_=2;
        if(index>1 || !area || !area->active() || !lensVS_ || !device_)return 1;
        auto& c=cover_[index];
        if(std::memcmp(c.mask.rows.data(),area->rows.data(),sizeof c.mask.rows)) {
            c.mask=*area;
            c.gpu.Reset();
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth=sizeof c.mask.rows;
            desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
            desc.Usage=D3D11_USAGE_IMMUTABLE;
            D3D11_SUBRESOURCE_DATA data{c.mask.rows.data(),0,0};
            if(FAILED(device_->CreateBuffer(&desc,&data,&c.gpu)))return 1;
        }
        if(!c.gpu)return 1;
        activeCover_=index;
        return c.mask.fraction;
    }
    bool canResolve() const noexcept {return responsePS_ && linear_ && constants_ && vs_;}
    // Whether finishEye would give this frame its display response. A caller
    // that draws the world into a picture of its own asks this first.
    bool grades(const Sample& frame) const {
        return frame.separated && responsePS_ && effectBlend_ && gainPS_ &&
               format(frame.displayCurve.Get(),7,1)==DXGI_FORMAT_R32G32B32A32_FLOAT;
    }
    // Both routes end here. With separate scene and display surfaces we
    // can grade and reconstruct in one draw, with no full-eye copy.
    void resolveWorld(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h,
                      ID3D11ShaderResourceView* image,UINT sw,UINT sh,ID3D11ShaderResourceView* curve,
                      ID3D11ShaderResourceView* response=nullptr,const Eye& eye=Eye{},Lens lens={}) {
        Constants data{};
        data.mode=1;
        data.size[0]=float(w);data.size[1]=float(h);data.sourceW=sw;data.sourceH=sh;
        const bool scaled=sw!=w || sh!=h;
        data.flags=(scaled?1u:0u) | (curve?0u:2u);
        if(curve && response) {
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            if(auto* field=bloom_.render(device_.Get(),ctx,linear_.Get(),eye,lens,image,response)) {
                ID3D11ShaderResourceView* optics[]{field,response};
                ctx->PSSetShaderResources(51,2,optics);
                data.flags|=16u;
            }
        }
        if(curve) {
            const auto srgb8=[](DXGI_FORMAT format) noexcept {
                return format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
            };
            if(!scaled) {
                D3D11_SHADER_RESOURCE_VIEW_DESC input{};
                image->GetDesc(&input);
                if(srgb8(input.Format)) data.flags|=4u;
            }
            D3D11_RENDER_TARGET_VIEW_DESC output{};
            rt->GetDesc(&output);
            if(srgb8(output.Format)) data.flags|=8u;
        }
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
        const D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
        ctx->RSSetState(nullptr);ctx->RSSetViewports(1,&vp);
        ctx->OMSetRenderTargets(1,&rt,nullptr);
        ctx->OMSetBlendState(effectBlend_.Get(),nullptr,~0u);
        ctx->OMSetDepthStencilState(nullptr,0);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs_.Get(),nullptr,0);ctx->GSSetShader(nullptr,nullptr,0);
        ctx->PSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ctx->PSSetShaderResources(10,1,&image);
        ctx->PSSetShaderResources(18,1,&curve);
        ctx->PSSetSamplers(0,1,linear_.GetAddressOf());
        ctx->PSSetShader(responsePS_.Get(),nullptr,0);
        if(activeCover_<2) {
            // Never leave an older frame outside the lens.
            constexpr float black[]{0,0,0,1};
            ctx->ClearRenderTargetView(rt,black);
        }
        shadeEye(ctx);
        ID3D11ShaderResourceView* empty=nullptr;
        ctx->PSSetShaderResources(10,1,&empty);
        ctx->PSSetShaderResources(18,1,&empty);
        if(data.flags&16u) {
            ID3D11ShaderResourceView* none[2]{};
            ctx->PSSetShaderResources(51,2,none);
        }
        ID3D11SamplerState* blank=nullptr;
        ctx->PSSetSamplers(0,1,&blank);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
    }
    // Borrowed from one displayed Map picture for this draw only.
    struct MapContact {
        ID3D11ShaderResourceView *image{},*book{};
        unsigned width{},height{};
        float u{},v{},ratio{}; // front distance / label distance from the seat
    };
    // late: drawn after the keyboard opening, which must not shine through it.
    bool pointer(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h,const Eye& eye,
                 const good_render::Camera& anchor,const Sample& live,float eyeOffset=0,
                 const HudPlacement* control=nullptr,float scale=1,
                 HudPlacement::Point emitter=HudPlacement::neutralEmitter,float red=0,bool late=false,
                 const MapContact* map=nullptr,float paneMetres=1.f) {
        const auto& f=live.info;
        // The normalized client ray is shared, but render sampling and
        // window resizing can give depth a different grid from the HUD.
        UINT dw{},dh{};
        if(!pointerVS_ || !pointerPS_ || !owns(ctx) || !w || !h || !texture(rt,w,h) ||
           !(f.cursorX>=0 && f.cursorX<1 && f.cursorY>=0 && f.cursorY<1) ||
           !f.width || !f.height || !(scale>0 && std::isfinite(scale)))return false;
        if(control)dw=dh=1;
        else {
            D3D11_SHADER_RESOURCE_VIEW_DESC z{};
            if(!(f.zFar>.08f && std::isfinite(f.zFar)) || !textureSize(live.depth.Get(),dw,dh))return false;
            live.depth->GetDesc(&z);
            if(z.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || z.Texture2D.MostDetailedMip ||
               z.Format!=DXGI_FORMAT_R32_FLOAT)return false;
        }
        CameraDelta delta;
        const float fx=w/(eye.right-eye.left),fy=h/(eye.up-eye.down);
        if(!(fx>0 && fy>0 && std::isfinite(fx) && std::isfinite(fy))) return false;
        const float size=std::clamp(.053f*fy,16.f,86.f);
        PointerParams data{{},{f.cursorX,f.cursorY},{float(w),float(h)},dw,dh,
                           control?1.f:f.zFar,size,std::isfinite(eyeOffset)?eyeOffset*scale:0.f,
                           f.pointerPhase,{fx,fy},{-eye.left*fx,eye.up*fy},
                           {f.cursorX,f.cursorY},f.cursorContact.z,control?1.f:scale,
                           !control && f.mapped && f.grid?1.f:0.f,0,
                           {f.edge.x,f.edge.y,f.edge.light,float(f.width)/f.height},
                           {},0,{},0,{emitter.x,emitter.y,emitter.z,red}};
        if(f.cameraOnly) {
            const auto& tile=f.pointerTile;
            if(tile.cols!=int(dw) || tile.rows!=int(dh) || !tile.local(data.uv[0],data.uv[1]))
                data.uv[0]=-1;
        }
        data.handX=f.grid?f.grid.x:data.tipUV[0];
        data.handY=f.grid?f.grid.y:data.tipUV[1];
        std::copy_n(f.grid.across,3,data.across);
        std::copy_n(f.grid.down,3,data.down);
        if(f.grid) data.pulse[3]=float(f.grid.width)/f.grid.height;
        if(control){
            if(!control->pointer(eye,scale,f.cursorX,f.cursorY,data.transform))return false;
            data.uv[0]=-2;
            data.tipUV[0]=data.handX=f.cursorX;
            data.tipUV[1]=data.handY=f.cursorY;
            // The UI branch has unit contact in local coordinates. Use
            // its otherwise unused depth slot for metres per local unit.
            data.contact=paneMetres;
            data.across[0]=2;data.across[1]=data.across[2]=0;
            data.down[1]=-2;data.down[0]=data.down[2]=0;
            data.pulse[2]=0;
            if(late && red==0 && map && map->image && map->book && map->width && map->height &&
               map->u>=0 && map->u<1 && map->v>=0 && map->v<1 && map->ratio>0 && map->ratio<1 &&
               f.cursorX==.5f && f.cursorY==.5f) {
                // Pane::spot normalizes distances about the seat. The front
                // spot has identical angles but needs a larger eye offset.
                // Restore the label units for the fixed physical emitter.
                float front[16];
                const float k=map->ratio;
                if(control->pointer(eye,scale/k,.5f,.5f,front) && front[15]*k>.08f) {
                    data.across[0]=front[12]*k;data.across[1]=front[13]*k;data.across[2]=front[15]*k;
                    data.width=map->width;data.height=map->height;
                    data.handX=map->u;data.handY=map->v;data.spare=1;
                }
            }
        } else if(!relativeCamera(f.camera,anchor,delta) ||
                  !eyeClipMatrix({f.lens,1,0,1},eye,data.transform,&delta)) return false;
        ctx->UpdateSubresource(pointerParams_.Get(),0,nullptr,&data,0,0);
        const D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
        ctx->RSSetState(nullptr);ctx->RSSetViewports(1,&vp);
        ctx->OMSetRenderTargets(1,&rt,nullptr);
        ctx->OMSetBlendState((late?coverBlend_:effectBlend_).Get(),nullptr,~0u);
        ctx->OMSetDepthStencilState(nullptr,0);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(pointerVS_.Get(),nullptr,0);ctx->GSSetShader(nullptr,nullptr,0);
        ctx->VSSetConstantBuffers(1,1,pointerParams_.GetAddressOf());
        ctx->VSSetShaderResources(1,1,live.depth.GetAddressOf());
        if(data.spare>0) {
            ID3D11ShaderResourceView* pictures[]{map->image,map->book};
            ctx->VSSetShaderResources(53,2,pictures);
        }
        ctx->PSSetConstantBuffers(1,1,pointerParams_.GetAddressOf());
        ctx->PSSetShader(pointerPS_.Get(),nullptr,0);
        ctx->Draw(data.pulse[2]>0?42:18,0);
        if(data.spare>0) {
            ID3D11ShaderResourceView* clear[2]{};
            ctx->VSSetShaderResources(53,2,clear);
        }
        ID3D11ShaderResourceView* empty=nullptr;
        ID3D11Buffer* none=nullptr;
        ctx->VSSetShaderResources(1,1,&empty);
        ctx->VSSetConstantBuffers(1,1,&none);
        ctx->PSSetConstantBuffers(1,1,&none);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        return true;
    }
    // Where the wedge floats while the ring is off the game's sheet. Goes on
    // from HudPlacement::emitter without a jump. Once per pair, for both eyes.
    static HudPlacement::Point surfaceEmitter(const HudPlacement& hud,const pane::View& head,
                                              const pane::Sight& sight,float range) noexcept {
        const auto neutral=HudPlacement::neutralEmitter;
        if(!(hud.halfWidth>0))return neutral;
        const auto p=pane::along(sight,range),c=hud.placed(.5f,.5f);
        const float d[]{p.x-c.x,p.y-c.y,-(p.z-c.z)},n=std::hypot(d[0],d[1],d[2]); // -z is forward for a head
        const float motion=std::min(hud.handScale(),.31f/std::max(n,.01f));
        const float x=head.q[0],y=head.q[1],z=head.q[2],w=head.q[3];
        const float side=d[0]*(1-2*(y*y+z*z))+d[1]*2*(x*y+w*z)+d[2]*2*(x*z-w*y);
        const float rise=d[0]*2*(x*y-w*z)+d[1]*(1-2*(x*x+z*z))+d[2]*2*(y*z+w*x);
        const float back=d[0]*2*(x*z+w*y)+d[1]*2*(y*z-w*x)+d[2]*(1-2*(x*x+y*y));
        if(!std::isfinite(side+rise+back))return neutral;
        return {neutral.x+motion*side,neutral.y-motion*rise,neutral.z-motion*back};
    }
    // The same pointer on a pane, reddish outside the game's rectangle.
    // False: not ready, draw something simpler.
    bool surfacePointer(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h,const Eye& eye,float eyeOffset,
                        float worldScale,const pane::Sight& sight,float range,float phase,float red,
                        HudPlacement::Point emitter=HudPlacement::neutralEmitter,
                        const MapContact* map=nullptr) noexcept {
        try {
            const auto spot=pane::Pane::spot(sight,range);
            if(!spot.valid() || !std::isfinite(phase) || !coverBlend_)return false;
            Eye turned;
            float scale;
            spot.eye(eye,worldScale,turned,scale);
            // Everything grows with the spot, so the picture is that of its true distance.
            const float grow=HudPlacement::distance/spot.distance;
            Sample here{};
            here.info.width=here.info.height=1;
            here.info.cursorX=here.info.cursorY=.5f;
            here.info.pointerPhase=phase;
            return pointer(ctx,rt,w,h,turned,{},here,eyeOffset,&spot.shape,scale,
                           {emitter.x*grow,emitter.y*grow,emitter.z*grow},std::clamp(red,0.f,1.f),true,map,1.f/grow);
        } catch(...) {return false;}
    }
    bool effects(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h,const Eye& eye,
                 const Sample& frame,ID3D11ShaderResourceView* native,unsigned eyeIndex=2) {
        const auto& f=frame.info;
        if(!frame.effectDepth || !frame.effectColor || !native || !frame.depth || !effectBlend_ ||
           !frame.effectOffset || !valid(eye) || !owns(ctx) || !w || !h || !f.width || !f.height ||
           uint64_t(f.width)*f.height>4096u*4096 || !prepareCoverage(w,h)) return false;
        const auto& q=eye.orientation;
        const auto& p=eye.position;
        Constants data{{q[0],q[1],q[2],q[3]},{p[0],p[1],p[2]},f.zFar,
            {eye.left,eye.right,eye.down,eye.up},{f.lens.tanX,f.lens.tanY},{float(w),float(h)},
            f.width,f.height,32u|(frame.separated?256u:0u),1,{frame.effectSlope,frame.effectOffset,0},0};
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ID3D11ShaderResourceView* input[]={frame.effectColor.Get(),frame.effectDepth.Get(),native,
                                          nullptr,nullptr,frame.depth.Get()};
        ID3D11ShaderResourceView* empty[6]{};
        constexpr UINT clear[4]{};
        ctx->ClearUnorderedAccessViewUint(candidates_.Get(),clear);
        auto* scatter=effectScatter_?effectScatter_.Get():coverageCS_.Get();
        auto* resolve=coveragePS_.Get();
#ifdef GW2VR_TEST_EFFECT_ROUTE
        if(!(effectRoute_&1))scatter=coverageCS_.Get();
        else if(!effectScatter_)throw std::runtime_error("Missing effect specialization");
        if(effectRoute_&2)resolve=effectResolve_.Get();
#endif
        ctx->CSSetShader(scatter,nullptr,0);
        ctx->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ctx->CSSetShaderResources(0,6,input);
        ctx->CSSetSamplers(0,1,linear_.GetAddressOf());
        ctx->CSSetUnorderedAccessViews(0,1,candidates_.GetAddressOf(),nullptr);
        ctx->Dispatch((f.width+15)/16,(f.height+15)/16,1);
        ID3D11UnorderedAccessView* noUav=nullptr;
        ID3D11Buffer* noCB=nullptr;
        ctx->CSSetUnorderedAccessViews(0,1,&noUav,nullptr);
        ctx->CSSetShaderResources(0,6,empty);
        ctx->CSSetConstantBuffers(0,1,&noCB);
        ctx->CSSetShader(nullptr,nullptr,0);
        const D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
        ctx->RSSetState(nullptr);ctx->RSSetViewports(1,&vp);
        ctx->OMSetRenderTargets(1,&rt,nullptr);
        ctx->OMSetBlendState(effectBlend_.Get(),nullptr,~0u);
        ctx->OMSetDepthStencilState(nullptr,0);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs_.Get(),nullptr,0);ctx->GSSetShader(nullptr,nullptr,0);
        ctx->PSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ctx->PSSetShaderResources(0,2,input);
        ctx->PSSetShaderResources(4,1,candidateView_.GetAddressOf());
        ctx->PSSetShader(resolve,nullptr,0);
        auto* count=measure(ctx,eyeIndex,w*h,true);
        if(count) ctx->Begin(count);
        shadeEye(ctx);
        if(count) ctx->End(count);
        ctx->PSSetShaderResources(0,5,empty);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        return true;
    }
#ifdef GW2VR_FRAME_AUDIT
    unsigned lastLightAction{};
#endif
    void forgetScenery() noexcept {sceneryLight_.invalidate();}
    scenery::SurfaceMask sceneryMask(scenery::SceneryLight::Request request,UINT w,UINT h) noexcept {
        return sceneryLight_.begin(device_.Get(),request,w,h);
    }
    bool draw(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h,const Eye& eye,
              const Sample& frame,ID3D11ShaderResourceView* eyeDepth,bool fillGaps=false,
              bool shadeUnmatched=false,bool extendSky=false,bool aerial=false,bool holesOnly=false,
              ID3D11DepthStencilView* recover=nullptr,bool dense=true,unsigned eyeIndex=2,
              Layer layer=Layer::Combined,PoseCoverage actors={},scenery::SceneryLight::Request cadence={},
              ID3D11ShaderResourceView* directions=nullptr
#ifdef GW2VR_TEST_SIBLING_AUDIT
              ,audit::motion::SiblingAudit* sibling=nullptr
#endif
              ) {
#ifdef GW2VR_FRAME_AUDIT
        lastLightAction=0;
#endif
        dense_=poseRepair_=poseLight_=false;
        const auto& f=frame.info;
        if(!constants_ || !owns(ctx) || !texture(rt,w,h) || !valid(eye) || !f.lens.valid() ||
           !std::isfinite(f.lens.tanX) || !std::isfinite(f.lens.tanY) ||
           !std::isfinite(f.zFar) || f.zFar<=.08f ||
           format(frame.depth.Get(),f.width,f.height)!=DXGI_FORMAT_R32_FLOAT ||
           format(eyeDepth,w,h)!=DXGI_FORMAT_R32_FLOAT) return false;
        D3D11_RENDER_TARGET_VIEW_DESC target{};
        rt->GetDesc(&target);
        if(target.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D || target.Texture2D.MipSlice) return false;
        const bool fp=target.Format==DXGI_FORMAT_R16G16B16A16_FLOAT;
        if(!fp && target.Format!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB &&
           target.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) return false;
#if defined(GW2VR_MOTION_AUDIT) && defined(GW2VR_TEST_LIGHT_CARRY)
        const bool trial=lightCarry_.begin(ctx,w,h,eyeIndex);
#endif
        UINT mode=0;
        switch(format(frame.world.Get(),f.width,f.height)) {
        case DXGI_FORMAT_R8G8B8A8_UNORM:case DXGI_FORMAT_B8G8R8A8_UNORM:mode=1;break;
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:break;
        case DXGI_FORMAT_R16G16B16A16_FLOAT:mode=fp?0:2;break;
        default:return false; // Unknown transfer, including packed HDR10.
        }
        ComPtr<ID3D11Resource> worldResource,targetResource;
        rt->GetResource(&targetResource);
        frame.world->GetResource(&worldResource);
        if(targetResource.Get()==worldResource.Get()) return false;
        const UINT step=std::max(2u,std::max((f.width+447)/448,(f.height+319)/320));
        if(recover && holesOnly && f.width>1 && f.height>1 && texture(recover,w,h)) {
            ComPtr<ID3D11Resource> z,checkZ;
            recover->GetResource(&z);
            eyeDepth->GetResource(&checkZ);
            if(z.Get()!=checkZ.Get() || !prepareRecovery()) recover=nullptr;
        } else recover=nullptr;
        const auto* q=eye.orientation;
        const auto* p=eye.position;
        const bool soften=fillGaps && extendSky;
        const bool atmosphere=aerial && !shadeUnmatched && !holesOnly;
        Constants data{{q[0],q[1],q[2],q[3]},{p[0],p[1],p[2]},f.zFar,
            {eye.left,eye.right,eye.down,eye.up},{f.lens.tanX,f.lens.tanY},
            {float(w),float(h)},f.width,f.height,
            (fillGaps?1u:0u)|(shadeUnmatched?2u:0u)|(soften?4u:0u)|(atmosphere?8u:0u)|
            (holesOnly?16u:0u),mode,{},float(step)};
        if(soften || atmosphere || frame.separated) sourceWorldUp(f.camera,data.worldUp);
        if(frame.separated) {
            data.flags|=256u;
            data.axisY[3]=f.camera.position[1];
        }
        if(layer==Layer::OpaqueBeforeRefraction) data.flags|=4096u;
        const bool mask=!frame.separated && frame.effectDepth && frame.effectColor && frame.effectOffset<0 &&
            format(frame.effectDepth.Get(),f.width,f.height)==DXGI_FORMAT_R32_FLOAT;
        if(mask) {
            data.flags|=128u;
            data.axisY[3]=frame.effectSlope;
            data.axisZ[3]=frame.effectOffset;
        }
        dome_.active=false;
        if(holesOnly && soften) updateDome(ctx,frame,data);
        const bool borrowed=dome_.active && !frame.separated && dome_.bands &&
                            dome_.clock-dome_.bandsAt<=Dome::borrowMs;
        if(borrowed) data.flags|=262144u;
        const bool angular=(data.flags&264192u)!=0;
        lab::passMark(6,eyeIndex);
        const bool carryLight=holesOnly && frame.separated && !fp && mode==1 &&
                              prepareGain(w,h,target.Format);
        if(carryLight) data.flags|=512u;
        // One choice for both eyes of a pair: the left eye asks.
        if(eyeIndex!=1) cheapCorners_=!switches::cornerLight.on();
        if(carryLight && cheapCorners_) data.flags|=switches::cheapCornerLight;
        if(carryLight && !switches::fixedJoin.on()) data.flags|=switches::towardOutline;
        if(!switches::sharpSkyEdge.on()) data.flags|=switches::softSkyEdge;
        if(!switches::forgetHiddenSky.on()) data.flags|=switches::keepHiddenSky;
        if(!switches::softenKeptSky.on()) data.flags|=switches::plainKeptSky;
        if(!switches::slowSmallSky.on()) data.flags|=switches::quickSmallSky;
        const bool decoded=carryLight && reference_.decoded && measured(frame);
        if(decoded) data.flags|=16384u;
        if(decoded && !mask && switches::wholeSamples.on() && !reference_.steady && linear_) data.flags|=33554432u;
        if(switches::fewerFineReads.on()) data.flags|=67108864u;
        const bool planes=carryLight && measured(frame) && planes_.valid && lightAxes(data,f.camera);
        ID3D11ShaderResourceView* archive[2]{};
        if(planes) {
            data.flags|=8192u;
            data.sceneOrigin[3]=float(archive_.views(f,data.archive,archive));
#ifdef GW2VR_TEST_MIRROR_INPUTS
            replayLights.restore(data.archive,archive,data.sceneOrigin[3]);
#endif
        } else archive_.invalidate();
        const bool steady=planes && reference_.steady;
        const bool marks=planes && reference_.mixed;
        if(marks) data.flags|=134217728u;
        const bool scatter=recover && dense && uint64_t(f.width)*f.height<=4096u*4096 && prepareCoverage(w,h);
        if(carryLight && scatter) data.flags|=1024u;
        // A fresh scene can briefly show its original pose. Keep the
        // same valid depth and tag views bound across that transition.
        // Swapping to null views can trigger expensive shader work on
        // first use. Only the moved mask enables ownership or relighting.
        const bool tagged=holesOnly && actors.depth && actors.depth==reference_.taggedDepth.Get() &&
            reference_.belongsTo(frame) && format(actors.labels,w,h)==DXGI_FORMAT_X32_TYPELESS_G8X24_UINT;
        const bool moved=tagged && actors.moved.any();
        ID3D11ShaderResourceView* poses[]{actors.depth,actors.labels};
        if(moved) {data.flags|=32768u;data.moved=actors.moved;poseRepair_=true;}
        const bool neighbours=moved && carryLight && reference_.neutral;
        if(neighbours) data.flags|=65536u;
        ID3D11ShaderResourceView* prior[4]{};
        if(carryLight) history_.prepare(frame,data.previous,prior);
        else history_={};
#ifdef GW2VR_TEST_MIRROR_INPUTS
        if(carryLight) replayInputs.restore(data.previous,prior);
#endif
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
        const D3D11_VIEWPORT viewport{0,0,float(w),float(h),0,1};
        ctx->RSSetState(nullptr);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        ctx->OMSetDepthStencilState(nullptr,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs_.Get(),nullptr,0);
        ctx->GSSetShader(nullptr,nullptr,0);
        ctx->PSSetConstantBuffers(0,1,constants_.GetAddressOf());
        const bool memory=carryLight && planes && eyeIndex<2 && switches::lightMemory.on() && prepareMemory(w,h);
        if(!memory && eyeIndex<2) memory_.side[eyeIndex].known=false;
        ID3D11ShaderResourceView* input[]{frame.world.Get(),frame.depth.Get(),eyeDepth};
        ID3D11ShaderResourceView* none[4]{};
        if(carryLight) {
            ctx->CopySubresourceRegion(materialCopy_.Get(),0,0,0,0,targetResource.Get(),0,nullptr);
            lab::lightMark(104); // inside recovery
            ctx->PSSetShaderResources(10,1,materialSRV_.GetAddressOf());
            if(!measured(frame)) {
                reference_={};
                const D3D11_VIEWPORT tileViewport{0,0,float((w+tileSize-1)/tileSize),float((h+tileSize-1)/tileSize),0,1};
                ctx->RSSetViewports(1,&tileViewport);
                ctx->PSSetShaderResources(0,3,input);
                measure(ctx);
                ctx->PSSetShaderResources(0,3,none);
            }
            ID3D11ShaderResourceView* tiles[]={gainSRV_.Get(),ambientSRV_.Get()};
            ctx->PSSetShaderResources(11,2,tiles);
            ctx->PSSetShaderResources(21,1,receiverSRV_.GetAddressOf());
            if(planes) ctx->PSSetShaderResources(22,1,planes_.light.GetAddressOf());
            if(data.sceneOrigin[3]>0) ctx->PSSetShaderResources(23,2,archive);
        }
        if(mask) ctx->PSSetShaderResources(7,1,frame.effectDepth.GetAddressOf());
        if(tagged) ctx->PSSetShaderResources(28,2,poses);
        if(scatter) {
            dense_=true;
            constexpr UINT clear[4]{};
            ctx->ClearUnorderedAccessViewUint(candidates_.Get(),clear);
            ctx->CSSetShader(coverageCS_.Get(),nullptr,0);
            ctx->CSSetSamplers(0,1,linear_.GetAddressOf());
            ctx->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
            ctx->CSSetShaderResources(1,2,input+1);
            if(marks) ctx->CSSetShaderResources(47,1,reference_.mixed.GetAddressOf());
            if(tagged) ctx->CSSetShaderResources(28,2,poses);
            if(mask) ctx->CSSetShaderResources(7,1,frame.effectDepth.GetAddressOf());
            ctx->CSSetUnorderedAccessViews(0,1,candidates_.GetAddressOf(),nullptr);
            ctx->Dispatch((f.width+15)/16,(f.height+15)/16,1);
            ID3D11UnorderedAccessView* noUav=nullptr;
            ID3D11Buffer* noCB=nullptr;
            ctx->CSSetUnorderedAccessViews(0,1,&noUav,nullptr);
            ctx->CSSetShaderResources(1,2,none);
            if(marks) ctx->CSSetShaderResources(47,1,none);
            if(tagged) ctx->CSSetShaderResources(28,2,none);
            if(mask) ctx->CSSetShaderResources(7,1,none);
            ctx->CSSetConstantBuffers(0,1,&noCB);
            ctx->CSSetShader(nullptr,nullptr,0);
            ctx->RSSetViewports(1,&viewport);
            ctx->OMSetRenderTargets(1,&rt,recover);
            ctx->OMSetDepthStencilState(surfaceDepth_.Get(),0);
            ctx->PSSetShaderResources(0,2,input);
            ctx->PSSetShaderResources(4,1,candidateView_.GetAddressOf());
            ctx->PSSetShader(coveragePS_.Get(),nullptr,0);
            auto* query=measure(ctx,eyeIndex,w*h);
            if(query) ctx->Begin(query);
            shadeEye(ctx);
            if(query) ctx->End(query);
            ctx->PSSetShaderResources(4,1,none);
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ctx->OMSetDepthStencilState(nullptr,0);
            recover=nullptr; // Use the older grid only as a fallback.
        }
#ifdef GW2VR_TEST_SIBLING_AUDIT
        if(sibling)sibling->resolved(ctx,targetResource.Get(),eyeDepth,scatter?candidateView_.Get():nullptr);
#endif
#ifdef GW2VR_TEST_SPARSE_LIGHT
        if(sparseProbe)sparseProbe->recovered(ctx,scatter?candidateView_.Get():nullptr,
                                              planes && reference_.trueLight,&data,sizeof(data));
#endif
        lab::eyeMark(6+7*eyeIndex);
        ctx->PSSetShaderResources(0,3,input);
        if(dome_.active) {
            ctx->PSSetShaderResources(6,1,dome_.view.GetAddressOf());
            ctx->PSSetConstantBuffers(5,1,dome_.gains.GetAddressOf());
            if(dome_.finished && frame.separated) ctx->PSSetShaderResources(18,1,frame.displayCurve.GetAddressOf());
        }
        if(angular) {
            ctx->PSSetShaderResources(19,1,dome_.radiance.GetAddressOf());
            ctx->PSSetShaderResources(26,1,dome_.moments.GetAddressOf());
        }
        if(planes || angular) ctx->PSSetSamplers(0,1,linear_.GetAddressOf());
        if(soften || atmosphere) {
            // gatherSky samples the captured colour, depth and dome in
            // the source camera. Only the later lookups use an eye ray.
            // Share that reduction for the lifetime of a measured scene.
            // A different pass can overwrite the same scratch target, so
            // every write either replaces the key or invalidates it.
            const bool share=carryLight && measured(frame);
            const UINT bandFlags=data.flags&(4u|64u|256u|2048u|4096u|8192u);
            if(!borrowed && (!share || reference_.bandFlags!=bandFlags)) {
                // Which samples of the picture lie in sky of one piece: asked
                // here once, not eight depths for each sample of each pixel.
                const D3D11_VIEWPORT lattice{0,0,40+48,25,0,1};
#ifdef GW2VR_SKY_AUDIT
                ++gathers;
                if((data.flags&2052u)==2052u)++fields;
#endif
                ctx->RSSetViewports(1,&lattice);
                ctx->OMSetRenderTargets(1,solidRT_.GetAddressOf(),nullptr);
                ctx->PSSetShader(solidPS_.Get(),nullptr,0);
                ctx->Draw(3,0);
                ctx->OMSetRenderTargets(0,nullptr,nullptr);
                ctx->PSSetShaderResources(36,1,solid_.GetAddressOf());
                const D3D11_VIEWPORT bands{0,0,float(bandWidth),float(bandRows),0,1};
                ctx->RSSetViewports(1,&bands);
                ID3D11RenderTargetView* targets[3]{bandsRT_.Get()};
                // Only a draw of all the strips for unseen sky may keep them.
                const bool keep=dome_.active && (data.flags&2052u)==2052u;
                ctx->PSSetShader(skyPS_.Get(),nullptr,0);
                if(dome_.active) {
                    if(dome_.looseKnown[1] && dome_.looseOf!=dome_.captures) {
                        for(unsigned i=0;i<2;++i) {
                            std::swap(dome_.looseTargets[0][i],dome_.looseTargets[1][i]);
                            std::swap(dome_.looseViews[0][i],dome_.looseViews[1][i]);
                        }
                        dome_.looseAt[0]=dome_.looseAt[1];
                        dome_.looseKnown[0]=true;dome_.looseKnown[1]=false;
                    }
                    const float follow[4]{dome_.follow(),dome_.followLoose()};
                    const D3D11_BOX beside{1,0,0,2,1,1};
                    ctx->UpdateSubresource(dome_.lastTint.Get(),0,&beside,follow,sizeof follow,0);
                    ID3D11ShaderResourceView* before[]{dome_.looseViews[0][0].Get(),dome_.looseViews[0][1].Get()};
                    ctx->PSSetShaderResources(17,1,dome_.lastTintView.GetAddressOf());
                    ctx->PSSetShaderResources(34,2,before);
                    if(keep) {
                        targets[1]=dome_.looseTargets[1][0].Get();targets[2]=dome_.looseTargets[1][1].Get();
                        dome_.looseAt[1]=dome_.clock;dome_.looseOf=dome_.captures;dome_.looseKnown[1]=true;
                    }
                }
                ctx->OMSetRenderTargets(keep?3:1,targets,nullptr);
                ctx->Draw(3,0);
                ctx->OMSetRenderTargets(0,nullptr,nullptr);
                ctx->PSSetShaderResources(36,1,none);
                if(dome_.active) {
                    ctx->PSSetShaderResources(17,1,none);
                    ctx->PSSetShaderResources(34,2,none);
                }
                // An image with its effects is no source for a lasting tint,
                // and a zero must not replace the known one.
                if((data.flags&320u)==320u) {
                    ComPtr<ID3D11Resource> drawn;
                    bands_->GetResource(&drawn);
                    const D3D11_BOX tint{0,3,0,1,4,1};
                    ctx->CopySubresourceRegion(dome_.lastTint.Get(),0,0,0,0,drawn.Get(),0,&tint);
                    dome_.tintAt=dome_.clock;dome_.tinted=true;
                }
                dome_.bands=(data.flags&2368u)==2368u;
                dome_.bandsAt=dome_.clock;
                reference_.bandFlags=share?bandFlags:~0u;
#ifdef GW2VR_TEST_MIRROR_INPUTS
                ++bandDraws;
#endif
            }
            ctx->PSSetShaderResources(3,1,bands_.GetAddressOf());
            ctx->OMSetBlendState(edgeBlend_.Get(),nullptr,~0u);
        }
        ctx->RSSetViewports(1,&viewport);
        // With the memory of this eye, and once per scene its next one.
        ID3D11RenderTargetView* lit[2]{rt,nullptr};
        bool leave=false;
        if(memory) {
            Memory::Constants kept;
            leave=leaves(f,eyeIndex);
            const bool known=recall(f,eyeIndex,kept);
            if(!known) {kept={};leave=true;}
            kept.reuse=leave?0.f:1.f;
            kept.spare[0]=switches::plainLight.on()?0.f:1.f;
            kept.spare[1]=1;
            ctx->UpdateSubresource(memory_.constants.Get(),0,nullptr,&kept,0,0);
            ctx->PSSetConstantBuffers(1,1,memory_.constants.GetAddressOf());
            const auto& side=memory_.side[eyeIndex];
            ID3D11ShaderResourceView* before[]{side.kept[side.now].light.Get(),side.kept[side.now].depth.Get()};
            if(known) ctx->PSSetShaderResources(38,2,before);
            if(leave) {
                constexpr float nothing[4]{};
                lit[1]=memory_.leftTarget.Get();
                ctx->ClearRenderTargetView(lit[1],nothing);
                ctx->OMSetBlendState(memory_.blend.Get(),nullptr,~0u);
            }
        }
        const UINT litCount=leave?2:1;
        ctx->OMSetRenderTargets(litCount,lit,nullptr);
        bool before=opaquePS_ && (data.flags&4096u)!=0;
#ifdef GW2VR_COMPARE_LIGHTING
        usedOpaqueLighting=before=before && !useGeneralLighting;
#endif
        ctx->PSSetShader(before?opaquePS_.Get():ps_.Get(),nullptr,0);
#ifdef GW2VR_TEST_COPY_TIME
        using StagePath=audit::StageEye;
        auto* const stageEye=StereoGpuTime::traceEye(eyeIndex);
        if(stageEye) {
            stageEye->note(StagePath::Lit);
            stageEye->note(StagePath::Opaque,before);
            stageEye->note(StagePath::Carry,carryLight);
            stageEye->note(StagePath::Planes,planes);
            stageEye->note(StagePath::Memory,memory);
            stageEye->note(StagePath::Scatter,scatter);
            stageEye->note(StagePath::Recover,recover!=nullptr);
        }
#endif
        lab::passMark(7,eyeIndex);
        if(carryLight && scatter) ctx->PSSetShaderResources(4,1,candidateView_.GetAddressOf());
        if(carryLight) ctx->PSSetShaderResources(13,4,prior);
        if(decoded) ctx->PSSetShaderResources(25,1,reference_.decoded.GetAddressOf());
        if(steady) ctx->PSSetShaderResources(41,1,reference_.steady.GetAddressOf());
        if(marks) ctx->PSSetShaderResources(47,1,reference_.mixed.GetAddressOf());
        const bool lamps=planes && reference_.trueLight;
        if(lamps) {
            bindTrueLight(ctx,true);
            ctx->PSSetShaderResources(49,1,&directions);
        }
        // A scene without a draw that reads the picture behind it (no water,
        // no glass) is lit by the general program: two passes there as well.
        // Only where the leading pass can leave a pixel on purpose (flag 512).
        // Without it the program throws away every pixel the eye drew itself,
        // no depth mark is written there, and the second pass would shade
        // nearly the whole eye a second time.
        auto* const leading=!carryLight?nullptr:before?opaqueFirstPS_.Get():firstPS_.Get();
        const bool halves=!memory && carryLight && planes && eyeIndex<2 && prepareHalves(w,h);
#ifdef GW2VR_TEST_COPY_TIME
        if(stageEye) {
            stageEye->note(StagePath::Lamps,lamps);
            stageEye->note(StagePath::Halves,halves);
            if(halves) {stageEye->halfW=halves_.across();stageEye->halfH=halves_.down();}
        }
#endif
#if defined(GW2VR_TEST_SIBLING_AUDIT) || defined(GW2VR_TEST_SPARSE_LIGHT)
        bool newHalf=false,readHalf=false,twoPass=false;
#endif
        if(halves) {
            auto& side=halves_.side[eyeIndex];
            Memory::Constants kept{};
            // Anew for every scene, and when the head has turned by about two
            // degrees since: what comes into view at the side has no estimate.
            // With lasting-estimates such a place makes its own, so only a wide
            // turn or a long way is worth all of them again.
            const bool lasting=switches::lastingEstimates.on();
            const auto* a=eye.orientation;const auto* b=side.eye.orientation;
            const float alike=std::abs(a[0]*b[0]+a[1]*b[1]+a[2]*b[2]+a[3]*b[3]);
            bool fresh=side.known && side.layer==layer && sameCapture(side.info,f) &&
                       alike>(lasting?.9945f:.99985f) && std::hypot(eye.position[0]-side.eye.position[0],eye.position[1]-side.eye.position[1],
                                                   eye.position[2]-side.eye.position[2])<(lasting?1.f:.03f) &&
                       side.eye.left==eye.left && side.eye.right==eye.right && side.eye.up==eye.up && side.eye.down==eye.down;
            if(!eyeIndex) {
                const bool scene=halves_.scene!=f.sequence;
                if(scene) {halves_.scene=f.sequence;halves_.first=eye;}
                const auto* c=halves_.first.orientation;
                const float turned=std::min(1.f,std::abs(a[0]*c[0]+a[1]*c[1]+a[2]*c[2]+a[3]*c[3]));
                estimateUse.count(scene,!fresh,2*57.29578f*std::acos(turned));
            }
            if(!fresh) {
#if defined(GW2VR_TEST_SIBLING_AUDIT) || defined(GW2VR_TEST_SPARSE_LIGHT)
                newHalf=true;
#endif
                auto& old=halves_.spare;
                const bool guide=switches::surfaceGuide.on() && old.depth && side.prior && side.layer==layer &&
                                   side.eye.left==eye.left && side.eye.right==eye.right &&
                                   side.eye.down==eye.down && side.eye.up==eye.up;
                side.prior=false;
                if(guide) {
                    std::swap(side,old);
                    side.known=side.prior=false;
                    old.known=true;
                    if(recall(f,old,halves_.across(),halves_.down(),kept)) {
                        const float ms=float(f.capturedMs-old.info.capturedMs);
                        kept.glide=std::exp(-ms/95.f);
                        kept.reuse=1;
                        ID3D11ShaderResourceView* previous[]{old.light.Get(),old.depth.Get()};
                        ctx->PSSetShaderResources(38,2,previous);
                    }
                }
                kept.spare[2]=float(halves_.step);
                ctx->UpdateSubresource(halves_.constants.Get(),0,nullptr,&kept,0,0);
                ctx->PSSetConstantBuffers(1,1,halves_.constants.GetAddressOf());
                constexpr float nothing[4]{};
                ID3D11RenderTargetView* to[]{side.lightTarget.Get(),side.depthTarget.Get()};
                ctx->ClearRenderTargetView(to[0],nothing);
                const D3D11_VIEWPORT half{0,0,float(halves_.across()),float(halves_.down()),0,1};
                ctx->OMSetRenderTargets(2,to,nullptr);
                ctx->OMSetBlendState(nullptr,nullptr,~0u);
                ctx->RSSetViewports(1,&half);
                ctx->PSSetShader(before?halves_.opaque.Get():halves_.general.Get(),nullptr,0);
                shadeEye(ctx);
                lab::lightMark(101); // half-size estimates
#ifdef GW2VR_TEST_COPY_TIME
                if(stageEye)stageEye->note(StagePath::NewHalf);
#endif
                ctx->RSSetViewports(1,&viewport);
                ctx->OMSetRenderTargets(litCount,lit,nullptr);
                if(soften || atmosphere) ctx->OMSetBlendState(edgeBlend_.Get(),nullptr,~0u);
                ctx->PSSetShader(before?opaquePS_.Get():ps_.Get(),nullptr,0);
                side.layer=layer;side.eye=eye;side.info=f;side.known=true;
            }
            if(recall(f,side,halves_.across(),halves_.down(),kept)) {
#ifdef GW2VR_TEST_COPY_TIME
                if(stageEye)stageEye->note(StagePath::ReadHalf);
#endif
#if defined(GW2VR_TEST_SIBLING_AUDIT) || defined(GW2VR_TEST_SPARSE_LIGHT)
                readHalf=true;
#endif
                kept.reuse=1;kept.spare[2]=float(halves_.step);
                ctx->UpdateSubresource(halves_.constants.Get(),0,nullptr,&kept,0,0);
                ctx->PSSetConstantBuffers(1,1,halves_.constants.GetAddressOf());
                ID3D11ShaderResourceView* estimates[]{side.light.Get(),side.depth.Get()};
                ctx->PSSetShaderResources(38,2,estimates);
            } else {
                ID3D11Buffer* noBuffer=nullptr;
                ctx->PSSetConstantBuffers(1,1,&noBuffer);
            }
        }
        scenery::SceneryLight::Work sceneryWork;
#if defined(GW2VR_MOTION_AUDIT) && defined(GW2VR_TEST_LIGHT_CARRY)
        bool carried=false;
#endif
        if(auto* rest=restFor(rt,leading)) {
#ifdef GW2VR_TEST_COPY_TIME
            if(stageEye)stageEye->note(StagePath::Split);
#endif
#if defined(GW2VR_TEST_SIBLING_AUDIT) || defined(GW2VR_TEST_SPARSE_LIGHT)
            twoPass=true;
#endif
            if(cadence.rate!=scenery::LightingRate::EveryFrame && !memory && planes && !recover && linear_ &&
               !steady && !mask && !borrowed && !shadeUnmatched && eyeIndex<2) {
                const unsigned path=(before?1u:0u)|(scatter?2u:0u)|(soften?4u:0u)|(lamps?8u:0u)|
                                    (activeCover_<2?16u:0u)|(marks?32u:0u);
                sceneryWork=sceneryLight_.plan(device_.Get(),ctx,f,eye,eyeIndex,cadence,w,h,target.Format,
                                                path,data.worldUp,scatter);
            } else sceneryLight_.invalidate();
            // Depth 0 everywhere. The first pass writes 1 where it finishes a
            // pixel; both vertex programs draw at depth 0, so the second pass
            // ("equal") reaches only what the first left.
            ctx->ClearDepthStencilView(rest,D3D11_CLEAR_DEPTH,0,0);
            ctx->OMSetRenderTargets(litCount,lit,rest);
            ctx->OMSetDepthStencilState(restMark_.Get(),0);
#ifdef GW2VR_TEST_MIRROR_INPUTS
            ++restDraws;
#endif
#if defined(GW2VR_MOTION_AUDIT) && defined(GW2VR_TEST_LIGHT_CARRY)
            // Both normal shaders and the D16 state must already be
            // available. Only this arm consumes the transient footprint.
            // Tagged pose transport still runs in its own later phase.
            constexpr UINT required=16u|256u|512u|1024u|8192u;
            if(trial && eyeIndex<2 && carryLight && planes && scatter && dense_ && soften &&
               !memory && !leave && litCount==1 && activeCover_>=2 && !shadeUnmatched &&
               !sceneryWork.plan.read() && !sceneryWork.record() &&
               (data.flags&required)==required && !(data.flags&8u) && before==((data.flags&4096u)!=0))
                carried=lightCarry_.draw(device_.Get(),ctx,viewport,edgeBlend_.Get(),restOnly_.Get(),
                                         before?opaquePS_.Get():ps_.Get(),w,h,eyeIndex,before);
            if(!carried) {
#endif
            const auto& family=surfaces_[before];
            const bool surface=surface_light::available() && family && surface_light::fits(data.flags,before) &&
                !memory && !leave && !sceneryWork.plan.read() && !sceneryWork.record() && activeCover_>=2;
            surface_light::count(before,surface);
#ifdef GW2VR_TEST_COPY_TIME
            if(stageEye) {
                stageEye->note(StagePath::Surface,surface);
                stageEye->note(StagePath::Reading,sceneryWork.plan.read());
            }
#endif
            if(sceneryWork.plan.read()) {
                sceneryLight_.read(ctx,sceneryWork,[&]{shadeEye(ctx);});
            } else {
                ctx->PSSetShader(surface?family.first.Get():leading,nullptr,0);
                shadeEye(ctx);
            }
            lab::lightMark(102); // leading pass
            ctx->OMSetDepthStencilState(restOnly_.Get(),0);
            ctx->PSSetShader(surface?family.rest.Get():(before?opaquePS_.Get():ps_.Get()),nullptr,0);
            shadeEye(ctx);
            lab::lightMark(103); // what it left
#if defined(GW2VR_MOTION_AUDIT) && defined(GW2VR_TEST_LIGHT_CARRY)
            }
#endif
            ctx->OMSetDepthStencilState(nullptr,0);
            ctx->OMSetRenderTargets(1,&rt,nullptr);
        } else {sceneryLight_.invalidate();shadeEye(ctx);}
#if defined(GW2VR_MOTION_AUDIT) && defined(GW2VR_TEST_LIGHT_CARRY)
        if(trial && !carried)audit::motion::carryFallback.fetch_add(1,std::memory_order_relaxed);
#ifdef GW2VR_TEST_COPY_TIME
        if(stageEye)stageEye->note(StagePath::Carried,carried);
#endif
#endif
#ifdef GW2VR_FRAME_AUDIT
        lastLightAction=unsigned(sceneryWork.plan.action);
#endif
#ifdef GW2VR_TEST_SIBLING_AUDIT
        if(sibling) {
            const UINT path=(before?1u:0u)|(lamps?2u:0u)|(halves?4u:0u)|(tagged?8u:0u)|
                            (steady?16u:0u)|(marks?32u:0u)|(readHalf?64u:0u)|(twoPass?128u:0u);
            sibling->lit(ctx,targetResource.Get(),data,path,
                         carryLight && scatter && planes && !memory && activeCover_>=2 &&
                         !sceneryWork.plan.read() && !sceneryWork.record(),newHalf);
        }
#endif
#ifdef GW2VR_TEST_SPARSE_LIGHT
        if(sparseProbe) {
            const UINT path=(before?1u:0u)|(lamps?2u:0u)|(halves?4u:0u)|(tagged?8u:0u)|
                            (steady?16u:0u)|(marks?32u:0u)|(readHalf?64u:0u)|(twoPass?128u:0u);
            sparseProbe->lit(ctx,twoPass?restDepth_.Get():nullptr,path,
                             carryLight && scatter && planes && !memory && !newHalf && !tagged &&
                             activeCover_>=2 && !sceneryWork.plan.read() && !sceneryWork.record());
        }
#endif
        if(sceneryWork.record()) {
#ifdef GW2VR_TEST_COPY_TIME
            if(stageEye)stageEye->note(StagePath::Saving);
#endif
            // Before pose lighting, sky repair, refraction, effects, UI,
            // cursor and colour grading. Their results are never cached.
            sceneryLight_.record(ctx,sceneryWork,targetResource.Get(),materialCopy_,materialSRV_,materialRT_,
                                  activeCover_<2,[&]{shadeEye(ctx);});
            ctx->OMSetRenderTargets(1,&rt,nullptr);
            if(soften || atmosphere) ctx->OMSetBlendState(edgeBlend_.Get(),nullptr,~0u);
        }
        if(halves) {
            ID3D11Buffer* noBuffer=nullptr;
            ctx->PSSetShaderResources(38,2,none);
            ctx->PSSetConstantBuffers(1,1,&noBuffer);
        }
        if(memory) {
            ID3D11Buffer* noBuffer=nullptr;
            ctx->PSSetShaderResources(38,2,none);
            ctx->PSSetConstantBuffers(1,1,&noBuffer);
            if(leave) {
                auto& side=memory_.side[eyeIndex];
                auto& next=side.kept[side.now^=1];
                ID3D11RenderTargetView* to[]{next.lightTarget.Get(),next.depthTarget.Get()};
                const D3D11_VIEWPORT half{0,0,float((w+1)/2),float((h+1)/2),0,1};
                ctx->OMSetRenderTargets(2,to,nullptr);
                ctx->OMSetBlendState(nullptr,nullptr,~0u);
                ctx->RSSetViewports(1,&half);
                ctx->PSSetShader(memory_.keep.Get(),nullptr,0);
                ctx->PSSetShaderResources(40,1,memory_.left.GetAddressOf());
                ctx->Draw(3,0);
                ctx->PSSetShaderResources(40,1,none);
                ctx->RSSetViewports(1,&viewport);
                side.eye=eye;side.info=f;side.known=true;
                if(soften || atmosphere) ctx->OMSetBlendState(edgeBlend_.Get(),nullptr,~0u);
            }
            ctx->OMSetRenderTargets(1,&rt,nullptr);
        }
#ifdef GW2VR_FRAME_AUDIT
        if(actors.beforeTransport) actors.beforeTransport();
        if(actors.directOnly) {
            // Write the old direct result first. Transport writes opaque
            // pixels and reads only immutable inputs, so the following
            // draw has exactly the same inputs, pose, UV and depth.
            if(moved && carryLight && actors.streams && actors.streams->pairs() && prepareRecovery()) {
                auto direct=data;
                direct.flags&=~65536u;
                ctx->UpdateSubresource(constants_.Get(),0,nullptr,&direct,0,0);
                actors.streams->render(ctx,poseVS_.Get(),posePS_.Get(),surfaceRaster_.Get(),
                                         [&](uint8_t tag){return actors.moved.has(tag);});
                ctx->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
            }
            actors.directOnly();
        }
#endif
        if(neighbours) ctx->PSSetShaderResources(33,1,reference_.neutral.GetAddressOf());
        if(moved && carryLight && actors.streams && actors.streams->pairs() && prepareRecovery())
            poseLight_=actors.streams->render(ctx,poseVS_.Get(),posePS_.Get(),surfaceRaster_.Get(),
                                              [&](uint8_t tag){return actors.moved.has(tag);});
        if(neighbours) ctx->PSSetShaderResources(33,1,none);
#ifdef GW2VR_TEST_COPY_TIME
        if(stageEye)stageEye->note(StagePath::Pose,poseLight_);
#endif
        lab::eyeMark(7+7*eyeIndex);
        if(planes || angular) {
            ID3D11SamplerState* blank=nullptr;
            ctx->PSSetSamplers(0,1,&blank);
        }
        if(angular) {
            ctx->PSSetShaderResources(19,1,none);
            ctx->PSSetShaderResources(26,1,none);
        }
        if(decoded) ctx->PSSetShaderResources(25,1,none);
        if(steady) ctx->PSSetShaderResources(41,1,none);
        if(marks) ctx->PSSetShaderResources(47,1,none);
        if(lamps) {
            bindTrueLight(ctx,false);
            ctx->PSSetShaderResources(49,1,none);
        }
        if(carryLight) ctx->PSSetShaderResources(13,4,none);
        if(carryLight && scatter) ctx->PSSetShaderResources(4,1,none);
        if(dome_.active) {
            ctx->PSSetShaderResources(6,1,none);
            ctx->PSSetShaderResources(18,1,none);
        }
        if(carryLight) {
            ctx->PSSetShaderResources(10,3,none);
            ctx->PSSetShaderResources(21,4,none);
        }
        ctx->PSSetShaderResources(0,4,none);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        if(soften || atmosphere) ctx->OMSetBlendState(nullptr,nullptr,~0u);
        if(recover) {
            ctx->RSSetState(recoveryRaster_.Get());
            ctx->OMSetRenderTargets(1,&rt,recover);
            ctx->OMSetDepthStencilState(surfaceDepth_.Get(),0);
            ctx->VSSetShader(surfaceVS_.Get(),nullptr,0);
            ctx->VSSetConstantBuffers(0,1,constants_.GetAddressOf());
            ctx->VSSetShaderResources(1,1,&input[1]);
            ctx->PSSetShader(surfacePS_.Get(),nullptr,0);
            ctx->PSSetShaderResources(0,2,input);
            ctx->Draw(6*((f.width-2)/step+1)*((f.height-2)/step+1),0);
            ctx->VSSetShaderResources(1,1,none);
            ctx->PSSetShaderResources(0,2,none);
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ctx->OMSetDepthStencilState(nullptr,0);
            ctx->RSSetState(nullptr);
        }
        if(mask) ctx->PSSetShaderResources(7,1,none);
        if(tagged) ctx->PSSetShaderResources(28,2,none);
        return true;
    }
};
} // namespace vr
