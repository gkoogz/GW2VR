// Independent reference inputs for the private eye composite. Synthetic DSV
// samples use the exact 0.08 / eye-axial-metres convention of NativeStereo.
#define GW2VR_TEST_MIRROR_INPUTS
#include "LitStereo.h"
#include "GoldContactCheck.h"
#include "PanelSurface.h"
#include "CaptureStorage.h"
#include "HudDraw.h"
#include "WorldSurface.h"
#include "AvatarTrace.h"
#include "NativeStereo.h"
#include <DirectXMath.h>
#include <cstdlib>
#include "SurfaceReplay.h"
#include "Heading.h"
#include "PanoramaStereo.h"
#include "SceneAngles.h"
#include "ViewReserve.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <string>
#include <sstream>
#include <filesystem>
#include <limits>
#include <vector>

namespace {
using namespace vr;
constexpr UINT W=500,H=300;
constexpr uint32_t red=0xff0000ff,blue=0xffff0000,green=0xff00ff00,gray=0xff808080,
                   yellow=0xff00ffff,cyan=0xffffff00;
void expect(bool condition,const char* why) {
    if(!condition) throw std::runtime_error(why);
}
// All bulk exports use the same lease and accounting as the live recorder.
// A normal synthetic test with no export never touches the data drive.
void startExport(const std::filesystem::path& path) {
    const auto output=std::filesystem::absolute(path).lexically_normal().string();
    if(auto error=audit::storage::beginReplay(GW2VR_CAPTURE_ROOT,output.c_str()))
        throw std::runtime_error(error);
}
void reserveExport(std::uint64_t bytes) {
    expect(audit::storage::reserve(bytes),"Replay would exceed the recording or free-space limit");
}
struct Image {
    UINT w,h;
    std::vector<uint32_t> rgb;
    uint32_t at(UINT x,UINT y=H/2) const { return rgb.at(y*w+x); }
};
Eye pose(float x=0) {
    Eye eye;
    eye.position[0]=x;
    eye.up=.6f; eye.down=-.6f;
    return eye;
}
void playerCrop() {
    using Trace=audit::AvatarTrace;
    good_render::Camera c{};
    c.up[1]=c.front[2]=1;
    float feet[]={0,-Trace::pivot,8};
    Trace::Center p{};
    expect(Trace::center(c,feet,nullptr,{1,.6f},p) && p.u==.5f && p.v==.5f && p.z==8,
           "Desktop character reference misplaced");
    for(float x:{-.04f,.04f}) {
        auto e=pose(x);e.left=-1.4f;e.right=.6f;
        expect(Trace::center(c,feet,&e,{},p) && std::abs(p.u-(.7f-x/16))<1e-5f &&
               p.v==.5f && p.z==8,"Player crop missed an asymmetric eye");
    }
    feet[1]+=1;
    expect(Trace::center(c,feet,nullptr,{1,.5f},p) && p.v==.375f,"Incorrect vertical crop");
    feet[2]=-1;
    expect(!Trace::center(c,feet,nullptr,{1,1},p),"Recorded behind the desktop");
    auto eye=pose();
    expect(!Trace::center(c,feet,&eye,{},p),"Recorded behind the player");
}
struct EffectResult;
struct Fixture {
    EffectResult* effectStudy{};
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    LitStereo lit;
    Sample frame;
    const Sample* pointer{};
    const HudPlacement* control{};
    std::vector<float>* inspectDepth{};
    float baseline{};
    std::vector<uint32_t> rgb=std::vector<uint32_t>(W*H,blue);
    std::vector<float> depth=std::vector<float>(W*H,.08f);
    explicit Fixture(bool hardware=false,bool singleWorker=false) {
        HRESULT hr=D3D11CreateDevice(nullptr,hardware?D3D_DRIVER_TYPE_HARDWARE:D3D_DRIVER_TYPE_WARP,
              nullptr,singleWorker && !hardware ? UINT(D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS):0u,
              nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&ctx);
        if(hardware && FAILED(hr)) {std::puts("No hardware D3D11 adapter.");std::exit(77);}
        check(hr,"Create stereo test device");
        lit.init(device.Get());
        frame.info.width=W;
        frame.info.height=H;
        frame.info.lens={1,.6f};
        frame.info.zFar=100;
        std::vector<uint32_t> hud(W*H,yellow);
        frame.color=input(DXGI_FORMAT_R8G8B8A8_UNORM,hud.data());
    }
    ComPtr<ID3D11Texture2D> texture(UINT w,UINT h,DXGI_FORMAT format,UINT bind,const void* pixels=nullptr) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.Format=format;d.BindFlags=bind;
        d.ArraySize=d.SampleDesc.Count=d.MipLevels=1;
        if(!bind) {d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;}
        D3D11_SUBRESOURCE_DATA data{pixels,w*(format==DXGI_FORMAT_R32G32B32A32_FLOAT?16u:
                                               format==DXGI_FORMAT_R16G16B16A16_FLOAT?8u:4u),0};
        ComPtr<ID3D11Texture2D> t;
        check(device->CreateTexture2D(&d,pixels?&data:nullptr,&t),"Lighting test texture");
        return t;
    }
    ComPtr<ID3D11ShaderResourceView> input(DXGI_FORMAT format,const void* pixels,UINT w=W,UINT h=H) {
        auto t=texture(w,h,format,D3D11_BIND_SHADER_RESOURCE,pixels);
        ComPtr<ID3D11ShaderResourceView> view;
        check(device->CreateShaderResourceView(t.Get(),nullptr,&view),"Lighting test input");
        return view;
    }
    void upload(DXGI_FORMAT format=DXGI_FORMAT_R8G8B8A8_UNORM) {
        frame.world=input(format,rgb.data());
        frame.depth=input(DXGI_FORMAT_R32_FLOAT,depth.data());
    }
    Image render(const Eye& eye,const std::vector<float>& eyeZ,bool fill=false,
                 bool accepted=true,UINT w=W,UINT h=H,bool shade=false,bool soften=false,
                 PanoramaStereo* panorama=nullptr,bool keepPrimary=false,SceneAngles* history=nullptr,
                 bool aerial=false,bool holesOnly=false,bool recover=false,bool dense=true,unsigned eyeIndex=2,bool skyOnly=false,
                 const uint32_t* initialPixels=nullptr,const std::string& depthOutput={},
                 LitStereo::Layer layer=LitStereo::Layer::Combined,ID3D11ShaderResourceView* directions=nullptr) {
        expect(eyeZ.size()==size_t(w)*h,"Incorrect test eye size");
        ComPtr<ID3D11ShaderResourceView> z;
        ComPtr<ID3D11DepthStencilView> dsv;
        if(recover) {
            auto t=texture(w,h,DXGI_FORMAT_R32_TYPELESS,D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_DEPTH_STENCIL,eyeZ.data());
            D3D11_DEPTH_STENCIL_VIEW_DESC d{};
            d.Format=DXGI_FORMAT_D32_FLOAT;
            d.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
            check(device->CreateDepthStencilView(t.Get(),&d,&dsv),"Recovery depth view");
            D3D11_SHADER_RESOURCE_VIEW_DESC s{};
            s.Format=DXGI_FORMAT_R32_FLOAT;
            s.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
            s.Texture2D.MipLevels=1;
            check(device->CreateShaderResourceView(t.Get(),&s,&z),"Recovery depth input");
        } else z=input(DXGI_FORMAT_R32_FLOAT,eyeZ.data(),w,h);
        constexpr auto fmt=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        auto image=texture(w,h,fmt,D3D11_BIND_RENDER_TARGET,initialPixels);
        auto staging=texture(w,h,fmt,0);
        ComPtr<ID3D11RenderTargetView> target;
        check(device->CreateRenderTargetView(image.Get(),nullptr,&target),"Lighting eye target");
        // Cyan stands in for a raw material that must survive invalid evidence.
        constexpr float initial[]{0,1,1,1};
        if(!initialPixels) ctx->ClearRenderTargetView(target.Get(),initial);
        bool drawn;
        if(history) drawn=history->draw(ctx.Get(),target.Get(),w,h,eye,z.Get(),fill,soften);
        else if(panorama) drawn=panorama->draw(ctx.Get(),target.Get(),w,h,eye,z.Get(),fill,soften,keepPrimary,skyOnly);
        else drawn=lit.draw(ctx.Get(),target.Get(),w,h,eye,frame,z.Get(),fill,shade,soften,aerial,holesOnly,dsv.Get(),dense,eyeIndex,layer,{},{},directions);
        expect(drawn==accepted,"Lighting view validation");
        if(!depthOutput.empty() || inspectDepth) {
            // Reject any point the coverage pass replaced with nearer
            // geometry when comparing hidden-surface lighting offline.
            auto read=texture(w,h,DXGI_FORMAT_R32_TYPELESS,0);
            ComPtr<ID3D11Resource> actual;
            z->GetResource(&actual);
            ctx->CopyResource(read.Get(),actual.Get());
            D3D11_MAPPED_SUBRESOURCE data{};
            std::ofstream file;
            if(!depthOutput.empty()) file.open(depthOutput,std::ios::binary);
            if(inspectDepth) inspectDepth->resize(size_t(w)*h);
            check(ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&data),"Read recovered depth");
            for(UINT row=0;row<h;++row) {
                auto* from=static_cast<const char*>(data.pData)+size_t(data.RowPitch)*row;
                if(inspectDepth) std::memcpy(inspectDepth->data()+size_t(w)*row,from,w*sizeof(float));
                if(!depthOutput.empty()) file.write(from,w*sizeof(float));
            }
            ctx->Unmap(read.Get(),0);
            if(!depthOutput.empty()) {
                file.close();
                expect(bool(file),"Could not save recovered depth");
            }
        }
        if(frame.effectColor)
            expect(lit.effects(ctx.Get(),target.Get(),w,h,eye,frame,z.Get()),"Effect dispatch failed");
        if(frame.displayCurve && drawn)
            expect(lit.finishEye(ctx.Get(),target.Get(),w,h,frame,eye),"Display response failed");
        if(pointer) {
            const bool drawnPointer=lit.pointer(ctx.Get(),target.Get(),w,h,eye,frame.info.camera,*pointer,baseline,control);
            expect(drawnPointer==(pointer->info.cursorX>=0),"Wrong mouse visibility");
            ComPtr<ID3D11ShaderResourceView> bound;
            ctx->VSGetShaderResources(1,1,&bound);
            expect(!bound,"Cursor retained desktop depth");
        }
        ComPtr<ID3D11RenderTargetView> output;
        ctx->OMGetRenderTargets(1,&output,nullptr);
        expect(!output,"Eye target left bound");
        if(recover) {
            ComPtr<ID3D11UnorderedAccessView> uav;
            ComPtr<ID3D11ShaderResourceView> src,native,extra,ownership;
            ctx->CSGetUnorderedAccessViews(0,1,&uav);
            ctx->CSGetShaderResources(1,1,&src);
            ctx->CSGetShaderResources(2,1,&native);
            ctx->CSGetShaderResources(47,1,&ownership);
            ctx->PSGetShaderResources(4,1,&extra);
            expect(!uav && !src && !native && !extra && !ownership,"Coverage resources left bound");
        }
        for(UINT i=0;i<20u;++i) {
            ComPtr<ID3D11ShaderResourceView> resource;
            ctx->PSGetShaderResources(i,1,&resource);
            expect(!resource,"Input left bound");
        }
        return readback(image.Get(),staging.Get(),w,h);
    }
    Image readback(ID3D11Texture2D* image,ID3D11Texture2D* staging,UINT w,UINT h) {
        ctx->CopyResource(staging,image);
        Image result{w,h,std::vector<uint32_t>(size_t(w)*h)};
        D3D11_MAPPED_SUBRESOURCE map{};
        check(ctx->Map(staging,0,D3D11_MAP_READ,0,&map),"Lighting test readback");
        for(UINT y=0;y<h;++y)
            std::memcpy(result.rgb.data()+size_t(y)*w,static_cast<const BYTE*>(map.pData)+y*map.RowPitch,w*4);
        ctx->Unmap(staging,0);
        return result;
    }
};

#include "ReflectionMotionTests.inl"
#include "HudSweep.inl"
#ifdef GW2VR_TEST_EFFECT_ROUTE
#include "EffectRouteTests.inl"
#endif

void screenInputs(Fixture& f) {
    constexpr auto color=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    constexpr auto linear=DXGI_FORMAT_R32_FLOAT;
    auto read=[&](ID3D11ShaderResourceView* view,DXGI_FORMAT format,void* dest) {
        expect(view!=nullptr,"Missing eye input");
        D3D11_SHADER_RESOURCE_VIEW_DESC desc{};view->GetDesc(&desc);
        expect(desc.Format==format,"Incorrect scene sample encoding");
        ComPtr<ID3D11Resource> resource;view->GetResource(&resource);
        auto staging=f.texture(3,1,format,0);
        f.ctx->CopyResource(staging.Get(),resource.Get());
        D3D11_MAPPED_SUBRESOURCE row{};
        check(f.ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&row),"Read eye input");
        std::memcpy(dest,row.pData,12);
        f.ctx->Unmap(staging.Get(),0);
    };
    {
        Eye mirroredEye;
        mirroredEye.left=-1;mirroredEye.right=1;mirroredEye.down=-1;mirroredEye.up=1;
        auto info=f.frame.info;
        info.width=info.height=3;info.lens={1,1};
        const uint32_t sky[]={0xff020202,0xff030303,0xff040404,0xff112233,0xff224466,0xff335577,0xff555555,0xff666666,0xff777777};
        auto src=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,sky,3,3);
        auto checkRow=[&](UINT first,UINT second,UINT third) {
            uint32_t actual[3]{};
            read(f.lit.reflection(f.ctx.Get(),3,1,mirroredEye,info,src.Get()),DXGI_FORMAT_R8G8B8A8_UNORM,actual);
            expect(actual[0]==first && actual[1]==second && actual[2]==third,"Reflection failed the asymmetric eye projection");
        };
        checkRow(0xff332211,0xff664422,0xff775533);
        mirroredEye.left+=2.f/3;mirroredEye.right+=2.f/3;
        checkRow(0xff664422,0xff775533,0);
        mirroredEye.down-=2.f/3;mirroredEye.up-=2.f/3;
        checkRow(0xff030303,0xff040404,0);
        std::puts("PASS: per-eye planar image axes, asymmetric frusta and missing reflection coverage.");
    }
    for(unsigned i:{1u,2u}) {
        const uint32_t rgb[]={0xff121212u+i,0xffae4567u,0xff5566bbu};
        auto image=f.texture(3,1,color,D3D11_BIND_RENDER_TARGET,rgb);
        ComPtr<ID3D11RenderTargetView> rt;
        check(f.device->CreateRenderTargetView(image.Get(),nullptr,&rt),"Eye test output");
        auto ctx=f.ctx.Get();
        auto* frozen=f.lit.background(ctx,rt.Get(),3,1);
        const float clear[4]{};
        ctx->ClearRenderTargetView(rt.Get(),clear);
        uint32_t actual[3]{};
        read(frozen,DXGI_FORMAT_R8G8B8A8_UNORM,actual);
        expect(!std::memcmp(rgb,actual,sizeof rgb),"Scene changed or used previous eye");
        const float raw[]={.08f/i,.004f,0};
        auto z=f.input(linear,raw,3,1);
        float result[3]{};
        read(f.lit.linearDepth(ctx,z.Get(),3,1,100),linear,result);
        expect(std::abs(result[0]-.01f*i)<1.e-6f && std::abs(result[1]-.2f)<1.e-6f &&
               result[2]==1,"Particle depth has wrong units or stale eye");
        Eye offset{};
        offset.position[2]=-13.7f;
        read(f.lit.linearDepth(ctx,z.Get(),3,1,100,offset),linear,result);
        expect(std::abs(result[0]-(13.7f+i)/100)<1.e-6f && std::abs(result[1]-.337f)<1.e-6f &&
               result[2]==1,"Eye translation erased a soft effect in front of a wall");
        // Quarter turn about +Y. The source distance along -Z
        // increases with local X. The middle of this lens is x/z=.5.
        offset.orientation[1]=offset.orientation[3]=std::sqrt(.5f);
        offset.left=-.25f;offset.right=1.25f;
        read(f.lit.linearDepth(ctx,z.Get(),3,1,100,offset),linear,result);
        expect(std::abs(result[0]-.137f)<1.e-6f && std::abs(result[1]-.237f)<1.e-6f &&
               result[2]==1,"Depth followed the lens centre instead of each eye ray");
        offset.orientation[1]=0;offset.orientation[0]=std::sqrt(.5f);
        offset.up=.5f;offset.down=-1.5f;
        read(f.lit.linearDepth(ctx,z.Get(),3,1,100,offset),linear,result);
        expect(std::abs(result[1]-.237f)<1.e-6f && result[2]==1,"Pitch inverted the source forward axis");
        offset.position[2]=std::numeric_limits<float>::quiet_NaN();
        expect(!f.lit.linearDepth(ctx,z.Get(),3,1,100,offset),"Invalid pose reused the previous depth");
        expect(!f.lit.linearDepth(ctx,z.Get(),3,1,0) && !f.lit.background(ctx,rt.Get(),4,1),
               "Invalid input exposed a prior eye");
    }
    std::puts("PASS: per-eye background encoding and linear soft-particle depth.");
}
void effectDepth(Fixture& f) {
    std::vector<float> eye(W*H,.08f/6);
    std::fill(f.depth.begin(),f.depth.end(),.06f);f.upload();
    std::vector<float> depth(W*H,1);
    std::vector<uint32_t> color(W*H,0);
    for(unsigned y=110;y<190;++y) for(unsigned x=241;x<259;++x) {
        color[y*W+x]=0x80000080;depth[y*W+x]=.95f;
    }
    f.frame.effectColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,color.data());
    f.frame.effectDepth=f.input(DXGI_FORMAT_R32_FLOAT,depth.data());
    f.frame.effectSlope=1;f.frame.effectOffset=-.1f;
    auto view=[&](float x){return f.render(pose(x),eye,true,true,W,H,false,true,nullptr,false,nullptr,false,true);};
    const auto l=view(-.032f),r=view(.032f);
    expect((l.at(261)&255)>165 && r.at(261)==cyan && (r.at(238)&255)>165 && l.at(238)==cyan,
           "Effect did not follow its own stereo depth");
    std::fill(eye.begin(),eye.end(),.08f);
    expect(view(0).at(250)==cyan,"Effect came through an eye occluder");
    std::fill(eye.begin(),eye.end(),.08f/6);
    std::fill(f.depth.begin(),f.depth.end(),.01f);f.upload();
    expect(view(0).at(250)==cyan,"Effect came through a source occluder");
    // Simulate a bright wing in the finished desktop image. Its real
    // depth is 2 m, while Good Render reports the 6 m wall behind it.
    // A displaced observer with positive/negative source pitch must see
    // one copy at the wing, with no stretched decal on the wall.
    std::fill(eye.begin(),eye.end(),0.f);
    std::fill(f.depth.begin(),f.depth.end(),.06f);
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    std::fill(depth.begin(),depth.end(),1.f);
    std::fill(color.begin(),color.end(),0u);
    for(unsigned y=144;y<156;++y) for(unsigned x=231;x<269;++x) {
        f.rgb[y*W+x]=red;color[y*W+x]=0xff0000ff;depth[y*W+x]=.95f;
    }
    f.upload();
    f.frame.effectColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,color.data());
    f.frame.effectDepth=f.input(DXGI_FORMAT_R32_FLOAT,depth.data());
    for(float sign:{-1.f,1.f}) for(float x:{-.032f,.032f}) for(int path:{0,1,2}) {
        auto e=pose(x);
        e.position[1]=sign*.5f;
        const float a=sign*.08f;
        e.orientation[0]=std::sin(a*.5f);e.orientation[3]=std::cos(a*.5f);
        auto row=[&](float z) {
            return unsigned(std::lround(H*.5f+250.f*std::tan(a+std::atan(e.position[1]/z))));
        };
        const auto image=f.render(e,eye,true,true,W,H,false,false,nullptr,false,nullptr,false,
                                  path!=0,path!=0,path==2);
        expect((image.at(250,row(2))&255)>220,"Pitched wing lost its independent stereo depth");
        expect((image.at(250,row(6))&255)<20,"Pitched wing duplicated onto the wall");
        ComPtr<ID3D11ShaderResourceView> mask;
        f.ctx->PSGetShaderResources(7,1,&mask);
        expect(!mask,"Particle mask left bound to PS");
        f.ctx->CSGetShaderResources(7,1,&mask);
        expect(!mask,"Particle mask left bound to CS");
    }
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    f.frame.effectColor.Reset();f.frame.effectDepth.Reset();
}
// Confirm the sparse dispatch against the complete surface on the
// same device. Read all pixels and mip levels, including the parts of
// the cube that neither eye happens to see during this frame.
void skyTiles(Fixture& f) {
    auto dense=std::make_unique<LitStereo>();
    dense->init(f.device.Get());
    auto* c=f.ctx.Get();
    uint64_t compared=0;
    auto same=[&](ID3D11ShaderResourceView* a,ID3D11ShaderResourceView* b) {
        expect(a && b,"Missing sky view");
        ComPtr<ID3D11Resource> original[2];
        a->GetResource(&original[0]);b->GetResource(&original[1]);
        D3D11_TEXTURE2D_DESC desc{};
        ComPtr<ID3D11Texture2D> scratch[2];
        for(unsigned i=0;i<2;++i) {
            ComPtr<ID3D11Texture2D> texture;
            check(original[i].As(&texture),"Sky must be a 2D resource");
            D3D11_TEXTURE2D_DESC d{};
            texture->GetDesc(&d);
            expect(!i || (d.Width==desc.Width && d.Height==desc.Height && d.MipLevels==desc.MipLevels &&
                           d.ArraySize==desc.ArraySize && d.Format==desc.Format),"Mismatched sky faces");
            desc=d;
            d.BindFlags=d.MiscFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            check(f.device->CreateTexture2D(&d,nullptr,&scratch[i]),"Create sky comparison");
            c->CopyResource(scratch[i].Get(),texture.Get());
        }
        const bool wide=desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT || desc.Format==DXGI_FORMAT_R32G32_FLOAT;
        const unsigned stride=wide ? 8u : 4u;
        for(unsigned index=0;index<desc.ArraySize*desc.MipLevels;++index) {
            const unsigned mip=index%desc.MipLevels;
            const unsigned rows=std::max(1u,desc.Height>>mip),w=std::max(1u,desc.Width>>mip);
            D3D11_MAPPED_SUBRESOURCE left{},right{};
            check(c->Map(scratch[0].Get(),index,D3D11_MAP_READ,0,&left),"Read sparse sky");
            check(c->Map(scratch[1].Get(),index,D3D11_MAP_READ,0,&right),"Read dense sky");
            unsigned different=rows;
            for(unsigned j=0;j<rows;++j) {
                auto* p=static_cast<const unsigned char*>(left.pData)+size_t(j)*left.RowPitch;
                auto* q=static_cast<const unsigned char*>(right.pData)+size_t(j)*right.RowPitch;
                if(std::memcmp(p,q,size_t(w)*stride)) {different=j;break;}
            }
            c->Unmap(scratch[1].Get(),index);c->Unmap(scratch[0].Get(),index);
            if(different!=rows)
                std::fprintf(stderr,"Sky disagreement in capture %u, format %u, subresource %u, row %u.\n",
                             unsigned(f.frame.info.sequence),unsigned(desc.Format),index,different);
            expect(different==rows,"Sky tile changed a texel");
            compared+=uint64_t(w)*rows;
        }
    };
    auto read=[&](ID3D11Buffer* buffer) {
        D3D11_BUFFER_DESC desc{};
        desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        desc.ByteWidth=sizeof(LitStereo::SkyEvidence);
        ComPtr<ID3D11Buffer> scratch;
        check(f.device->CreateBuffer(&desc,nullptr,&scratch),"Create sky counter comparison");
        c->CopyResource(scratch.Get(),buffer);
        D3D11_MAPPED_SUBRESOURCE data{};
        check(c->Map(scratch.Get(),0,D3D11_MAP_READ,0,&data),"Read sky counters");
        LitStereo::SkyEvidence result{};
        std::memcpy(&result,data.pData,sizeof result);
        c->Unmap(scratch.Get(),0);
        return result;
    };
    struct Look {unsigned time;float yaw,pitch;bool filtered;};
    const Look views[]={
        {24600,0.f,0.f,true},{24900,1.571f,.19f,true},{25490,3.14159f,-.54f,true},
        {25510,-1.571f,0.f,true},{25730,.34f,1.53f,true},{25900,.85f,-1.52f,true},
        {35700,0,0,false},{36599,.03f,.14f,true},{37400,.03f,.14f,true},
        {38201,.72f,.82f,false},{48000,-.15f,.11f,true},{48800,-.15f,.11f,true},
        {49600,-1.5f,-.09f,true},{62000,2.3f,-.2f,true},{62800,2.7f,.73f,true}
    };
    // After these the camera rests until every other direction has expired.
    constexpr unsigned turns=unsigned(std::size(views)),rest=112;
    auto& v=f.frame.info;
    v.sequence=0;v.generation=1;
    unsigned previous=0;
    for(unsigned at=0;at<turns+rest;++at) {
        auto test=views[std::min(at,turns-1)];
        if(at>=turns) test.time+=(at-turns+1)*2400;
        v.capturedMs=test.time;++v.sequence;
        if(v.sequence==13) ++v.generation;
        auto& cam=v.camera;
        const float s=std::sin(test.yaw),co=std::cos(test.yaw),u=std::sin(test.pitch),t=std::cos(test.pitch);
        cam.front[0]=s*t;cam.front[1]=u;cam.front[2]=co*t;
        cam.up[0]=-s*u;cam.up[1]=t;cam.up[2]=-co*u;
        const unsigned zoom=at<turns?v.sequence%3:0;
        v.lens={zoom==1 ? .763f : 1.34f,zoom==2 ? .93f : .51f};
        f.frame.separated=test.filtered;
        for(unsigned j=0;j<H;++j)for(unsigned i=0;i<W;++i) {
            const unsigned k=i+j*W;
            f.rgb[k]=0xff000000u|((i*139+j*533+v.sequence*257)&0x00ffffffu);
            f.depth[k]=((i+j*2+v.sequence)%97)<17 || v.sequence==11 ? .17f : 1.f;
        }
        f.upload();
        const auto a=f.lit.inspectDome(c,f.frame,false),b=dense->inspectDome(c,f.frame,true);
        expect(a.blocks && a.blocks<=SkyTiles::capacity && !b.blocks,"Wrong sky scheduling path");
        if(v.sequence==1 || v.sequence==13)
            expect(a.blocks<SkyTiles::capacity/2,"Fresh sky unnecessarily touched the other faces");
        if(at==turns)previous=a.blocks;
        // Directions out of view are visited in turns, but each of them in
        // the 2.4 s between these captures.
        if(at>turns && at<turns+90)expect(a.blocks==previous,"A direction was dropped too early");
        if(at==turns+rest-1)expect(a.blocks<previous,"Unused faces survived their last clearing pass");
        if(at>=turns && at%8 && at+16<turns+rest)continue;
        same(a.atlas,b.atlas);
        if(test.filtered) {same(a.radiance,b.radiance);same(a.moments,b.moments);}
        const auto sa=read(a.stats),sb=read(b.stats);
        expect(sa.sampled && !std::memcmp(&sa,&sb,sizeof sa),"Sky coverage or history counts differ");
        if(v.sequence==1 || v.sequence==13)expect(!sa.remembered,"Stale map history");
        if(v.sequence==4 || v.sequence==14)expect(sa.remembered,"Lost remembered sky at timestamp wrap");
    }
    std::printf("PASS: %llu identical sky texels including mips, turns, empty view, wrap, expiry and new map.\n",
                static_cast<unsigned long long>(compared));
}
void paintedSky(Fixture& f) {
    const auto original=f.frame.info;
    std::vector<float> eye(W*H);
    auto render=[&](const Eye& e){
        return f.render(e,eye,true,true,W,H,false,true,nullptr,false,nullptr,false,true);
    };
    auto& v=f.frame.info;
    v.sequence=10;v.capturedMs=2000;v.map=15;
    v.camera={};v.camera.front[2]=v.camera.up[1]=1;
    // Two painted patches against blue, plus a real foreground object.
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        const bool object=x>235 && x<265;
        f.rgb[y*W+x]=object?red:y>30 && y<98 && x>165 && x<220?yellow:
                          y>30 && y<98 && x>285 && x<345?green:blue;
        f.depth[y*W+x]=object?.02f:1.f;
    }
    f.upload();
    const auto forward=render(pose());
    expect(f.lit.domeActive(),"Directional sky unavailable");
    expect(forward.at(190,60)==yellow && forward.at(310,60)==green,"Lost original painted sky");
    // Turn the source camera 90 degrees left. Neither paint patch remains
    // in the game view. Both eyes look back at the original world heading.
    ++v.sequence;v.capturedMs+=100;
    v.camera.front[2]=0;v.camera.front[0]=-1;
    v.camera.position[0]=4;
    std::fill(f.depth.begin(),f.depth.end(),.07f);
    std::fill(f.rgb.begin(),f.rgb.end(),red);
    f.upload();
    auto right=pose();
    right.orientation[1]=-.70710678f;right.orientation[3]=.70710678f;
    for(float offset:{-.032f,.032f}) {
        right.position[0]=offset;
        auto observed=render(right);
        expect(observed.at(190,60)==yellow && observed.at(310,60)==green && observed.at(190,130)==blue,
               "Sky paint lost color, parallax or heading");
        expect(observed.at(250,60)==cyan,"Foreground leaked into sky map");
    }
    const auto evidence=f.lit.skyEvidence();
    expect(evidence.sampled && evidence.clear && evidence.varied && evidence.clear<evidence.sampled,
           "Sky source diagnostic did not distinguish paint from a flat tint");
    eye[60*W+190]=.08f/2;
    expect(render(right).at(190,60)==cyan,"Previous sky overwrote a near object");
    eye[60*W+190]=0;
    // The game camera looks at a wall for minutes. The fine and the
    // coarse time label both wrap on the way.
    auto wait=[&](unsigned captures) {
        for(unsigned i=0;i<captures;++i) {
            ++v.sequence;v.capturedMs+=2400;
            render(right);
        }
        return render(right);
    };
    for(unsigned captures:{6u,20u,50u}) {
        const auto later=wait(captures);
        expect(later.at(190,60)==yellow && later.at(310,60)==green && later.at(190,130)==blue,
               "Remembered sky was lost while the game camera looked at a wall");
    }
    expect(wait(30).at(190,60)==cyan,"Cloud remained for longer than four minutes");
    // Walking on keeps the sky, a teleport and another map do not.
    auto paint=[&](float x) {
        v.camera.front[2]=1;v.camera.front[0]=0;v.camera.position[0]=x;
        std::fill(f.depth.begin(),f.depth.end(),1.f);
        std::fill(f.rgb.begin(),f.rgb.end(),yellow);
        f.upload();++v.sequence;v.capturedMs+=100;
        expect(render(pose()).at(190,60)==yellow,"Lost current sky");
        v.camera.front[2]=0;v.camera.front[0]=-1;
        std::fill(f.depth.begin(),f.depth.end(),.07f);
        std::fill(f.rgb.begin(),f.rgb.end(),red);
        f.upload();++v.sequence;v.capturedMs+=100;
    };
    right.position[0]=0;
    paint(4);v.camera.position[0]=30;v.map=0;
    expect(render(right).at(190,60)==yellow,"A short walk or an unknown map number cleared the sky");
    v.map=15;
    paint(30);v.camera.position[0]=90;
    expect(render(right).at(190,60)==cyan,"Sky survived a teleport");
    paint(90);++v.map;
    expect(render(right).at(190,60)==cyan,"Sky of another map remained");
    v=original;
    std::puts("PASS: source sky evidence, world-locked cloud colors, foreground masking, minutes of memory and expiry.");
}
// The sky is never black where any colour for it is known.
void lastingSky(Fixture& f) {
    const auto saved=f.frame;
    auto& v=f.frame.info;
    f.frame.separated=true;
    v.sequence=5000;v.capturedMs=40000000;++v.generation;v.map=15;
    v.lens={1,.6f};
    std::vector<float> eye(W*H);
    auto face=[&](float degrees) {
        const float a=degrees*.0174532925f;
        v.camera={};v.camera.up[1]=1;
        v.camera.front[0]=std::sin(a);v.camera.front[2]=std::cos(a);
    };
    auto turned=[](float degrees,float up=1.2f) {
        auto view=pose();view.up=up;
        view.orientation[1]=std::sin(-degrees*.0087266463f);
        view.orientation[3]=std::cos(degrees*.0087266463f);
        return view;
    };
    auto show=[&](uint32_t colour,float depth) {
        std::fill(f.rgb.begin(),f.rgb.end(),colour);
        std::fill(f.depth.begin(),f.depth.end(),depth);
        f.upload();
    };
    auto step=[&](unsigned ms){++v.sequence;v.capturedMs+=ms;};
    auto render=[&](const Eye& view) {
        return f.render(view,eye,true,true,W,H,false,true,nullptr,false,nullptr,false,true);
    };
    auto off=[](uint32_t a,uint32_t b) {
        int d=0;
        for(int s:{0,8,16}) d=std::max(d,std::abs(int((a>>s)&255)-int((b>>s)&255)));
        return d;
    };
    // No sky was ever seen on this map. Its farthest scenery is grey blue.
    constexpr uint32_t haze=0xff907860u,evening=0xffb58a61u;
    face(0);show(red,.05f);
    for(UINT y=0;y<60;++y) for(UINT x=0;x<W;++x) {f.depth[y*W+x]=.6f;f.rgb[y*W+x]=haze;}
    f.upload();step(100);
    auto above=render(turned(0)).at(250,20);
    std::printf("Sky never seen %06x, farthest scenery %06x.\n",above&0xffffffu,haze&0xffffffu);
    expect(off(above,haze)<=12,"Sky without any observation did not take the colour of the horizon");
    // Observed once, then only walls for longer than the directions last.
    show(evening,1);step(100);render(turned(0));
    show(red,.05f);face(180);
    for(unsigned i=0;i<104;++i) {step(2400);render(turned(0));}
    for(float side:{0.f,90.f,180.f}) {
        above=render(turned(side)).at(250,20);
        expect(off(above,evening)<=6,"The last tint of the sky was forgotten");
    }
    // One capture without a separated scene while no sky is in memory.
    f.frame.separated=false;step(100);
    above=render(turned(0)).at(250,20);
    std::printf("Unseparated capture %06x, last tint %06x.\n",above&0xffffffu,evening&0xffffffu);
    expect(off(above,evening)<=6,"An unseparated capture left the known tint out");
    f.frame.separated=true;step(100);
    expect(off(render(turned(0)).at(250,20),evening)<=6,"An unseparated capture erased the last tint of the sky");
    // A new map must not show the evening sky of the last one.
    v.map=50;step(100);
    above=render(turned(0)).at(250,20);
    expect(off(above,evening)>40 && above!=cyan,"Sky tint crossed to another map");
    // Night falls while one side of the sky is out of view.
    constexpr uint32_t day=0xffe0b080u,night=0xff382c20u;
    ++v.map;
    for(float side:{-60.f,0.f,60.f}) {face(side);show(day,1);step(200);render(turned(side));}
    const auto noon=render(turned(-60,.6f)).at(190,100);
    face(60);
    for(unsigned i=0;i<=40;++i) {
        uint32_t mixed=0xff000000u;
        for(int s:{0,8,16}) {
            const float a=float((day>>s)&255),b=float((night>>s)&255);
            mixed|=uint32_t(std::lround(a*std::pow(b/a,i/40.f)))<<s;
        }
        show(mixed,1);step(2000);render(turned(60));
    }
    for(unsigned i=0;i<3;++i) {step(1600);render(turned(60));}
    const auto late=render(turned(-60,.6f)).at(190,100);
    std::printf("Unwatched sky at day %06x, after nightfall elsewhere %06x, night %06x.\n",
                noon&0xffffffu,late&0xffffffu,night&0xffffffu);
    expect(off(noon,day)<=2 && off(late,night)<=30,"A bright patch of day was left in the night sky");
    // Real sky wins at once over everything remembered, in the game picture
    // and beside it: only pictures of the same turn are mixed softly. The
    // half known rim of the memory is averaged over seconds and may hold it
    // back by a few steps.
    face(-60);show(day,1);step(100);
    {const auto inside=render(turned(-20,.6f)).at(250,100),first=render(turned(-60,.6f)).at(250,100);
    for(unsigned i=0;i<30;++i) {step(100);render(turned(-60,.6f));}
    const auto fresh=render(turned(-60,.6f)).at(250,100);
    std::printf("New sky over the old: %06x in the picture, beside it %06x at once and %06x after three seconds.\n",
                inside&0xffffffu,first&0xffffffu,fresh&0xffffffu);
    expect(off(inside,day)<=2 && off(first,day)<=8 && off(fresh,day)<=8,"New sky did not replace the old");}
    // Above the game picture the colour of its upper edge goes on.
    ++v.map;face(0);v.lens={1,.6f};
    std::fill(f.depth.begin(),f.depth.end(),1.f);
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        const uint32_t c=40+uint32_t(180.f*y/(H-1));
        f.rgb[y*W+x]=0xff000000u|c*0x010101u;
    }
    f.upload();step(100);
    auto up=pose();
    up.orientation[0]=std::sin(.6f);up.orientation[3]=std::cos(.6f);
    up.left=-1;up.right=1;up.up=1;up.down=-1;
    const auto zenith=render(up);
    int low=255,high=0;
    for(UINT y=80;y<=262;++y) for(UINT x=150;x<350;x+=4) {
        const int c=zenith.at(x,y)&255;
        low=std::min(low,c);high=std::max(high,c);
    }
    std::printf("Sky from the upper edge of the picture to the zenith %d to %d, edge 40.\n",low,high);
    expect(low>=36 && high<=60,"The upper edge of the known sky does not go on");
    // A dark cloud at the top centre is the highest known sky.
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        const float a=std::clamp(std::hypot((x-250.f)/240,y/150.f),.5f,1.f);
        f.rgb[y*W+x]=0xff000000u|(uint32_t(300*a-110)*0x010101u);
    }
    f.upload();++v.map;step(100);
    const auto dark=render(up);
    int ring=0;
    for(UINT y=80;y<=262;++y) {
        const int c=dark.at(250,y)&255;
        if(y<=247)ring=std::max(ring,std::abs(c-int(dark.at(250,y+15)&255)));
    }
    std::printf("Largest change over 15 rows towards the zenith %d.\n",ring);
    expect(ring<=14,"A disc of another colour overhead");
    f.frame=saved;
    std::puts("PASS: sky without observation, lasting tint, new map, nightfall behind the camera and the zenith.");
}
#include "SkySteadyTests.inl"
void transparentGeometry(Fixture& f) {
    const auto saved=f.frame;
    constexpr char vs[]=R"(
        cbuffer Object : register(b0) { float4 params; };
        float4 main(float2 pos:POSITION):SV_POSITION {
            [loop] for(int i=0;i<int(params.x);++i) pos.x+=params.y;
            return float4(pos,params.z,1);
        }
    )";
    ComPtr<ID3DBlob> bytecode;
    check(D3DCompile(vs,sizeof(vs),nullptr,nullptr,nullptr,"main","vs_5_0",0,0,&bytecode,nullptr),"Position program");
    Snapshot s;
    s.surfaceOnly=true;
    s.vs=std::make_shared<Program>();
    auto* data=static_cast<const uint8_t*>(bytecode->GetBufferPointer());
    s.vs->code.assign(data,data+bytecode->GetBufferSize());
    expect(classifyVertex(data,s.vs->code.size())==VertexUse::ExactOnly,"Looping program reached calibration");
    s.layout.push_back({"POSITION",0,DXGI_FORMAT_R32G32_FLOAT});
    s.stride=8;
    const float positions[]={-.16f,-.4f,0.f,-.4f,-.16f,.4f,0.f,.4f};
    const float constants[]={2,.04f,.96f,0};
    s.vb.resize(sizeof positions);std::memcpy(s.vb.data(),positions,sizeof positions);
    s.cb.resize(sizeof constants);std::memcpy(s.cb.data(),constants,sizeof constants);
    s.indices={0,1,2,1,3,2};
    SurfaceReplay replay;
    auto background=s;
    const float back[]={1,.42f,.995f,0};
    std::memcpy(background.cb.data(),back,sizeof back);
    auto z=replay.render(f.device.Get(),f.ctx.Get(),W,H,{background,s});
    expect(z && replay.submitted==2,"Source geometry was not replayed");
    SurfaceMesh calibration;
    calibration.parts={{0,{{1,.6f},1,1,-.08f}},{1,{{1,.6f},10,1,-.8f}},
                       {2,{{1,.6f},1,1,-.3f}},{3,{{1,.6f},1,1,-.08f}}};
    const auto projection=SourceProjection::from(calibration);
    expect(projection && std::abs(projection.offset+.08f)<1e-6f,"Projection vote used an outlier");
    expect(!projection.clip.valid(),"A depth vote alone selected a lens");
    auto dominant=calibration;
    dominant.parts[0].source.lens.tanX=2;
    dominant.parts[1].source=dominant.parts[2].source=dominant.parts[3].source;
    const auto winning=SourceProjection::from(dominant);
    expect(winning.clip.valid() && winning.clip.lens.tanX==1,"First draw overruled the majority lens");
    calibration.parts.pop_back();
    expect(!SourceProjection::from(calibration),"Weak depth convention accepted");
    std::vector<float> eye(W*H,0);
    std::fill(f.depth.begin(),f.depth.end(),1.f);
    std::fill(f.rgb.begin(),f.rgb.end(),gray);
    f.frame.opaqueColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    for(UINT y=90;y<210;++y) for(UINT x=230;x<270;++x) f.rgb[y*W+x]=0xffe2a450;
    f.upload();f.frame.surfaceColor=f.frame.world;
    const auto originalPane=f.frame;
    expect(f.lit.separate(f.ctx.Get(),f.frame,z,projection.slope,projection.offset,nullptr,nullptr,SurfaceDepth::end),"Separation failed");
    auto view=[&](float dx){return f.render(pose(dx),eye,true,true,W,H,false,true,nullptr,false,nullptr,false,true);};
    auto l=view(-.08f),r=view(.08f);
    expect((l.at(274)&255)<100 && (r.at(225)&255)<100,"Freestanding pane did not acquire binocular disparity");
    expect(l.at(225)==gray && r.at(274)==gray,"Transparency contaminated an uncovered sky ray");
    for(bool nearest:{true,false}) {
        f.frame=originalPane;
        auto raw=replay.render(f.device.Get(),f.ctx.Get(),W,H,{background,s},nullptr,nullptr,
                               {uint8_t(!nearest),uint8_t(nearest)});
        expect(raw && replay.nativeDepth() && replay.submitted==2,"Missing split glass depths");
        expect(f.lit.separate(f.ctx.Get(),f.frame,raw,projection.slope,projection.offset,replay.nativeDepth(),nullptr,SurfaceDepth::end),
               "Unable to separate source and native contributions");
        const auto eyeResult=view(-.08f);
        expect(nearest ? eyeResult.at(274)==gray : (eyeResult.at(274)&255)<100,
               "Native glass doubled or nearer unsupported glass lost");
    }
    // Exercise the actual D32 viewport and LESS test. A z=w plane
    // and a cleared pixel must stay distinguishable even when both
    // have the same pre/post colour change and opaque sky depth.
    for(const float zc:{1.f,std::nextafter(1.f,0.f),.999f}) {
        auto plane=s;
        std::memcpy(plane.cb.data()+2*sizeof(float),&zc,sizeof zc);
        auto* depth=replay.render(f.device.Get(),f.ctx.Get(),W,H,{plane},nullptr,nullptr,{1});
        expect(depth && replay.nativeDepth(),"Missing sky witness");
        for(const bool aligned:{true,false}) {
            f.frame=originalPane;
            const float shift=aligned?.08f/f.frame.info.zFar:0.f;
            expect(f.lit.separate(f.ctx.Get(),f.frame,depth,1.f+shift,-.08f,
                                  replay.nativeDepth(),nullptr,SurfaceDepth::end),"Sky coverage failed");
            const auto pair=view(0);
            const bool directional=aligned && zc>.9999f;
            expect((pair.at(250)!=gray)==directional,"Far, uncertain or finite eye material misclassified");
            expect(pair.at(300)==gray,"Clear depth incorrectly became a sky witness");
        }
    }
    std::puts("PASS: exact far plane, adjacent D32 value, finite glass, missing depth and mismatched lens.");
    // A dense surface packet must still reach the split depth pass.
    std::vector<Snapshot> crowded(SurfaceLimits::draws,background);
    crowded.back()=s;
    std::vector<uint8_t> native(crowded.size(),0);
    native.back()=1;
    expect(replay.render(f.device.Get(),f.ctx.Get(),32,32,crowded,nullptr,nullptr,native) &&
           replay.nativeDepth() && replay.submitted==crowded.size(),"Dense surface packet lost its tail");
    crowded.push_back(s);
    expect(!replay.render(f.device.Get(),f.ctx.Get(),32,32,crowded) &&
           !replay.submitted && !replay.nativeDepth(),"Oversized packet retained old coverage");
    s.indices[1]=999;
    expect(!replay.render(f.device.Get(),f.ctx.Get(),W,H,{s}),"Invalid geometry reused old coverage");
    f.frame=saved;
    std::puts("PASS: looping position shader locates a freestanding pane over clear sky with no nearby opaque depth.");
}
void measuredLighting(Fixture& f) {
    const auto saved=f.frame;
    auto& v=f.frame.info;
    v.camera={};v.camera.front[2]=v.camera.up[1]=1;
    v.camera.position[1]=30;v.camera.position[0]=.4f;
    v.sequence=100;v.capturedMs=20000;v.generation=71;
    f.frame.separated=true;
    std::fill(f.depth.begin(),f.depth.end(),.1f);
    std::fill(f.rgb.begin(),f.rgb.end(),gray);
    std::vector<float> eye(W*H,.008f);
    std::vector<uint32_t> raw(W*H,gray);
    auto render=[&](float dx) {
        return f.render(pose(dx),eye,true,true,W,H,false,true,nullptr,false,nullptr,
                        false,true,false,true,0,false,raw.data());
    };
    // A five-pixel-wide feature moves ten pixels as the source moves
    // 0.4 m. A nearby red occluder in both frames must never transfer.
    for(UINT y=80;y<220;++y) for(UINT x=238;x<=256;++x) {
        if(x<243) f.rgb[y*W+x]=0xff70502au;
        if(x>249) {f.rgb[y*W+x]=red;f.depth[y*W+x]=.02f;}
    }
    f.upload();render(0);
    ++v.sequence;v.capturedMs+=60;v.camera.position[0]=0;
    for(UINT y=80;y<220;++y) for(UINT x=212;x<290;++x) {
        f.rgb[y*W+x]=red;f.depth[y*W+x]=.02f;
    }
    f.upload();
    for(int sign:{1,-1,1}) {
        auto image=render(.12f*sign);
        expect(image.at(250-3*sign)==0xff70502au,"Earlier observation did not follow the world in both eyes");
        expect(image.at(263-3*sign)!=red,"Stale foreground projected onto receiver");
    }
    ++v.generation;++v.sequence;v.capturedMs+=60;
    expect(render(0).at(250)==gray,"Lighting survived a generation change");
    f.frame=saved;
    std::puts("PASS: translated world observation survives binocular reveal and rejects unrelated depth and map changes.");
}
// When the camera is slightly higher, the pixels of a sloping floor
// sample different distances even if the floor has not moved. Comparing
// all four taps with a single depth used to leave a comb of missing rows.
void historySlope(Fixture& f) {
    const auto saved=f.frame;
    auto& v=f.frame.info;
    v.camera={};v.camera.front[2]=v.camera.up[1]=1;
    v.camera.position[1]=30.61f;
    v.sequence=71;v.generation=198;v.capturedMs=25000;
    v.lens={1,.6f};v.zFar=100;
    f.frame.separated=true;
    constexpr uint32_t floor=0xff725339u;
    const float focal=.5f*W;
    std::vector<float> eye(W*H);
    std::vector<uint32_t> raw(W*H,gray);
    auto render=[&](float x) {
        return f.render(pose(x),eye,true,true,W,H,false,true,nullptr,false,nullptr,
                        false,true,false,true,0,false,raw.data());
    };
    for(unsigned y=0;y<H;++y) for(unsigned x=0;x<W;++x) {
        const unsigned i=y*W+x;
        const float t=(y+.5f-.5f*H)/focal;
        eye[i]=t>.04f?.08f*t/3.f:0;
        f.depth[i]=t>.04f?3.61f/(t*v.zFar):1;
        f.rgb[i]=floor;
        if(x>278 && x<308) {f.depth[i]=.03f;f.rgb[i]=red;}
    }
    f.upload();render(0);
    ++v.sequence;v.capturedMs+=55;v.camera.position[1]=30;
    std::fill(f.depth.begin(),f.depth.end(),.02f);
    std::fill(f.rgb.begin(),f.rgb.end(),red);
    f.upload();
    for(float offset:{-.032f,.032f}) {
        auto view=render(offset);
        // Start above the one-sided slope limit. At row 167 both
        // neighbours are 5.7% away in reciprocal depth. At row 222
        // the gradient is only 1.4%. Both belong to the same plane.
        for(int y=167;y<=222;++y) {
            auto pixel=view.at(250,y);
            for(int shift:{0,8,16})
                expect(std::abs(int((pixel>>shift)&255)-int((floor>>shift)&255))<=2,
                       "Stored rays accepted only some rows of the floor");
            expect(view.at(293,y)==gray,"Stored foreground material spread over the floor");
        }
    }
    f.frame=saved;
    std::puts("PASS: each history ray tests the surface in its own perspective.");
}
void directionalReference(Fixture& f) {
    LightField::Source src{};
    src[0]={.25f,4,1.f/128,128};
    src[7]={1.f/W,1.f/H,0,0};
    src[8][0]=1;src[9][1]=.6f;src[10][3]=1;
    src[11]={0,0,-.099f,.1f};
    src[53]=src[55]={0,0,-1,0};
    src[54]={1,1,1,1};
    // The neighbouring pose is stale. The light uses the inverse at 8.
    src[39][1]=1;
    LightField field;
    expect(field.decode(src,W,H) && field.fits(1,.6f) &&
           field.right[0]==1 && field.forward[2]==1,"Directional basis was not reconstructed");
    expect(!field.fits(.94f,.6f),"Mismatched source lens");
    for(unsigned i:{0u,7u,8u,10u,11u,13u,50u,53u,54u,55u}) {
        auto bad=src;
        bad[i][0]=std::numeric_limits<float>::quiet_NaN();
        LightField rejected;
        expect(!rejected.decode(bad,W,H),"Nonfinite light calibration");
    }
    auto changed=src;
    changed[13][2]=40;
    LightField rejected;
    expect(!rejected.decode(changed,W,H) && !rejected.decode(src,H,W),"Displaced camera or dimensions accepted");
    for(int i:{0,9,10,53,54,55}) {
        changed=src;changed[i]={};
        expect(!rejected.decode(changed,W,H),"Unsupported directional light layout");
    }
    // A dark sun is no broken record, as long as other light is there. It
    // gives lamps their place, but never a correction for the sun's gloss.
    changed=src;changed[54]={};changed[50][3]=changed[51][3]=changed[52][3]=.3f;
    expect(rejected.decode(changed,W,H) && rejected.sunless() && rejected.fits(1,.6f),"A record without a sun was refused");
    {
        ShineInput dark;
        dark.light=dark.normals=f.frame.depth.Get();dark.field=rejected;dark.center={1,0,0,.15f};
        expect(!dark.valid(1,.6f),"Gloss of a sun that does not shine");
        dark.field=field;
        expect(dark.valid(1,.6f),"Gloss of the sun refused");
    }
    const auto saved=f.frame;
    const auto rgb=f.rgb;
    const auto depths=f.depth;
    std::fill(f.depth.begin(),f.depth.end(),.1f);
    std::fill(f.rgb.begin(),f.rgb.end(),0xc8848484);
    constexpr unsigned mid=W*H/2+W/2;
    std::vector<float> depth(W*H,.008f);
    std::vector<uint32_t> raw(W*H,0xff3c3c3c),normal(W*H,0xff808000),light(W*H,0x20404040);
    depth[mid+1]=.016f;        // Different receiver.
    light[mid+2]=0x95404040;  // Independent illumination.
    light[mid+3]=0x00404040;  // No measured highlight.
    normal[mid+4]=0;           // Background.
    f.rgb[mid+5]=0xc8646464;  // No positive material response.
    f.depth[mid+6]=1;         // Far clear.
    auto& s=f.frame;
    s.info.sequence=99;s.info.capturedMs=4000;s.info.generation=5;
    s.separated=true;s.observerLight=false;
    f.upload();
    auto initial=s.world;
    auto z=f.input(DXGI_FORMAT_R32_FLOAT,depth.data());
    auto a=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,normal.data());
    auto b=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,light.data());
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Directional reference target");
    auto measure=[&](const ShineInput& input) {
        expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,s,[&](auto* rt,const Eye&) {
            ComPtr<ID3D11Resource> out;rt->GetResource(&out);
            f.ctx->UpdateSubresource(out.Get(),0,nullptr,raw.data(),W*4,0);
            return z.Get();
        },input),"Measuring the directional reference");
    };
    auto evidence=[&](float origin,float side) {
        return ShineInput::from(field,b.Get(),a.Get(),pose(origin+side),side,38.f/255);
    };
    auto left=evidence(6,-.03f),right=evidence(6,.03f);
    expect(left.center==right.center,"Each eye saw a different reference origin");
    auto skip=[&](ShineInput in) {
        ++s.info.sequence;
        measure(in);
        expect(!s.observerLight && s.world==initial,"Unverified light modified the source");
    };
    skip(evidence(0,-.03f));
    auto mismatch=left;
    mismatch.field.right[3]=.5f;
    skip(mismatch);
    mismatch=left;mismatch.normals=nullptr;skip(mismatch);
    ++s.info.sequence;
    measure(left);
    expect(s.observerLight && s.world!=initial,"No view-dependent correction");
    auto read=[&](ID3D11ShaderResourceView* input) {
        ComPtr<ID3D11Resource> source;input->GetResource(&source);
        auto out=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM,0);
        f.ctx->CopyResource(out.Get(),source.Get());
        D3D11_MAPPED_SUBRESOURCE view{};
        check(f.ctx->Map(out.Get(),0,D3D11_MAP_READ,0,&view),"Read corrected material");
        std::array<uint32_t,7> result{};
        auto p=static_cast<const uint8_t*>(view.pData)+view.RowPitch*(H/2);
        std::memcpy(result.data(),p+W/2*4,sizeof(result));
        f.ctx->Unmap(out.Get(),0);
        return result;
    };
    const auto result=read(s.world.Get());
    expect((result[0]>>24)==0xc8 && (result[0]&255)>=99 && (result[0]&255)<=104,
           "Wrong incident colour after moving off the specular peak");
    for(unsigned i=1;i<result.size();++i)
        expect(result[i]==f.rgb[mid+i],"Invalid light evidence altered a receiver");
    expect(read(initial.Get())[0]==f.rgb[mid],"Desktop light was modified");
    auto paired=s.world;
    measure(right);
    expect(s.world==paired && read(paired.Get())==result,"Duplicate correction on second eye");
    f.frame=saved;f.rgb=rgb;f.depth=depths;
}
// Where a place has more lamps than the shader takes, the choice between them
// must not show. Walk through a hall of 300: the light on the way changes
// only as fast as the lamps themselves would make it.
void lampLimit() {
    std::vector<vr::Lamp> all;
    for(int i=0;i<300;++i) all.push_back({{float(i%20)*150.f,float(i/20)*150.f,120},700,{1,1,1},1/500.f});
    const auto shine=[](const std::vector<vr::Lamp>& lamps,const float* p) {
        double sum=0;
        for(const auto& l:lamps) {
            const float x=l.position[0]-p[0],y=l.position[1]-p[1],z=l.position[2]-p[2],r=std::sqrt(x*x+y*y+z*z);
            sum+=l.color[0]*std::clamp((l.reach-r)*l.fall,0.f,1.f)*(z/r);
        }
        return sum;
    };
    double most=0,hard=0,last[3]{},whole=0;
    for(int i=0;i<=1000;++i) {
        const float camera[]{200+2.f*i,300+1.3f*i,60},place[]{camera[0]+600,camera[1]+300,0};
        auto kept=all;
        vr::nearestLamps(kept,camera,128);
        expect(kept.size()<=128,"More lamps than the shader takes");
        // For comparison: the nearest ones without the fade.
        auto cut=all;
        std::sort(cut.begin(),cut.end(),[&](const auto& a,const auto& b) {
            const auto d=[&](const vr::Lamp& l) {return std::hypot(l.position[0]-camera[0],l.position[1]-camera[1],l.position[2]-camera[2]);};
            return d(a)<d(b);
        });
        cut.resize(128);
        const double now[]{shine(kept,place),shine(cut,place),shine(all,place)};
        if(i) {most=std::max(most,std::abs(now[0]-last[0]));hard=std::max(hard,std::abs(now[1]-last[1]));whole=std::max(whole,std::abs(now[2]-last[2]));}
        std::copy(now,now+3,last);
    }
    std::vector<vr::Lamp> few(all.begin(),all.begin()+128);
    const float camera[]{0,0,0};
    vr::nearestLamps(few,camera,128);
    expect(few.size()==128 && few[5].color[0]==1,"Lamps within the limit were changed");
    std::printf("Walk of 60 m among 300 lamps, largest step of the light in 6 cm: %.4f with the fade, %.4f without, %.4f with all lamps.\n",most,hard,whole);
    expect(most<.5*hard && most<4*whole+.02,"The choice of lamps shows while walking");
}
// The sun's shadow maps leave the game's device at half their size when they are
// large, whole when they are small, with the coarse far map below them.
// A one-texel scroll on the shadow map must not change which world
// texels survive the half-size transfer. No history is involved.
void shadowGrid(Fixture& f) {
    constexpr UINT n=1024,w=4*n;
    const auto level=[](UINT x,UINT y) {return 0x150000u+(x&1u)*0x320000u+(y&1u)*0x880000u;};
    std::vector<uint32_t> source(w*n);
    for(UINT y=0;y<n;++y) for(UINT x=0;x<w;++x) source[y*w+x]=level(x,y);
    D3D11_TEXTURE2D_DESC d{};
    d.Width=w;d.Height=n;d.SampleDesc.Count=d.MipLevels=d.ArraySize=1;
    d.Format=DXGI_FORMAT_R24G8_TYPELESS;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA input{source.data(),4*w,0};
    ComPtr<ID3D11Texture2D> atlas;
    ComPtr<ID3D11ShaderResourceView> view;
    check(f.device->CreateTexture2D(&d,&input,&atlas),"Moving shadow map");
    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;sd.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
    sd.Texture2D.MipLevels=1;
    check(f.device->CreateShaderResourceView(atlas.Get(),&sd,&view),"Moving shadow view");
    ComPtr<ID3D11Buffer> cb;
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth=sizeof(LightField::Source);bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    check(f.device->CreateBuffer(&bd,nullptr,&cb),"Moving shadow projections");
    SunShadow sun;
    ComPtr<ID3D11Texture2D> read;
    for(int frame=0;frame<4;++frame) {
        LightField::Source map{};
        map[14][1]=4;
        for(unsigned j=0;j<4;++j) {
            map[16+4*j][3]=float(-6102+int(j)+(frame&1))/w;
            map[17+4*j][3]=float(4213+int(j>>1)-(frame>>1))/n;
        }
        f.ctx->UpdateSubresource(cb.Get(),0,nullptr,&map,0,0);
        expect(sun.snapshot(f.ctx.Get(),cb.Get()),"Projection was not captured");
        // The game is free to overwrite its buffer after the light draw.
        LightField::Source blank{};
        f.ctx->UpdateSubresource(cb.Get(),0,nullptr,&blank,0,0);
        f.ctx->CSSetConstantBuffers(1,1,cb.GetAddressOf());
        bool aligned=false;
        const bool have=frame!=3;
        auto* out=sun.convert(f.ctx.Get(),view.Get(),nullptr,have,&aligned);
        expect(out && aligned==have,"Alignment leaked across a missing projection");
        ComPtr<ID3D11Buffer> after;
        f.ctx->CSGetConstantBuffers(1,1,&after);
        expect(after==cb,"Conversion left its private projection bound");
        if(!read) {
            out->GetDesc(&d);
            d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            check(f.device->CreateTexture2D(&d,nullptr,&read),"Read moving atlas");
        }
        f.ctx->CopyResource(read.Get(),out);
        D3D11_MAPPED_SUBRESOURCE m{};
        check(f.ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&m),"Map moving atlas");
        int worst=0;
        for(UINT j=0;j<4;++j) {
            const float u=map[16+4*j][3],v=map[17+4*j][3];
            UINT x=have?(int(u*w)&1):1,y=have?(int(v*n)&1):1;
            for(UINT p:{0u,13u,511u}) {
                const auto* row=reinterpret_cast<const uint16_t*>(static_cast<const uint8_t*>(m.pData)+m.RowPitch*p);
                const int expected=int(std::lround(level(x,y)/16777215.*65535));
                worst=std::max(worst,std::abs(int(row[j*n/2+p])-expected));
            }
            if(have) {
                const float ex=(SunShadow::projectedOffset(u,w)-u)*w+x;
                const float ey=(SunShadow::projectedOffset(v,n)-v)*n+y;
                if(std::abs(ex-.5f)>.002f || std::abs(ey-.5f)>.002f) worst=9999;
            }
        }
        f.ctx->Unmap(read.Get(),0);
        expect(worst<=1,"Shadow samples or projected centres changed parity when the map scrolled");
    }
    ID3D11Buffer* empty=nullptr;
    f.ctx->CSSetConstantBuffers(1,1,&empty);
    expect(SunShadow::projectedOffset(.25f/w,w)==.25f/w,"Fractional projection was snapped");
    std::puts("PASS: world-locked sample centres on all four cascades, signed scroll and missing-buffer fallback.");
}
void smallerShadow(Fixture& f) {
    for(const UINT width:{4096u,2048u,1024u}) {
        constexpr UINT height=64;
        const auto depth=[](UINT x,UINT y) {return (x*37+y*101)%65536*256u;}; // of 24 bits, exact in 16
        std::vector<uint32_t> texels(width*height);
        for(UINT y=0;y<height;++y) for(UINT x=0;x<width;++x) texels[y*width+x]=depth(x,y);
        D3D11_TEXTURE2D_DESC d{};
        d.Width=width;d.Height=height;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R24G8_TYPELESS;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{texels.data(),width*4,0};
        ComPtr<ID3D11Texture2D> atlas,coarse;
        ComPtr<ID3D11ShaderResourceView> nearView,farView;
        check(f.device->CreateTexture2D(&d,&data,&atlas),"Shadow atlas");
        D3D11_SHADER_RESOURCE_VIEW_DESC v{};
        v.Format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;v.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;v.Texture2D.MipLevels=1;
        check(f.device->CreateShaderResourceView(atlas.Get(),&v,&nearView),"Shadow atlas view");
        std::vector<float> moments(1024*1024*2);
        for(size_t i=0;i<moments.size();i+=2) {moments[i]=.25f;moments[i+1]=.25f*.25f+.01f;}
        d.Width=d.Height=1024;d.Format=DXGI_FORMAT_R32G32_FLOAT;
        data={moments.data(),1024*8,0};
        check(f.device->CreateTexture2D(&d,&data,&coarse),"Far shadow");
        check(f.device->CreateShaderResourceView(coarse.Get(),nullptr,&farView),"Far shadow view");
        vr::SunShadow shadow;
        auto* out=shadow.convert(f.ctx.Get(),nearView.Get(),farView.Get());
        expect(out,"The shadow maps were not converted");
        D3D11_TEXTURE2D_DESC o{};out->GetDesc(&o);
        const UINT part=width>=4096?2:1;
        expect(o.Width==(std::max)(width/part,2*vr::SunShadow::farSide) &&
               shadow.nearColumns()==width/part && o.Height==height/part+vr::SunShadow::farSide,"Wrong size of the shadow maps");
        o.Usage=D3D11_USAGE_STAGING;o.BindFlags=o.MiscFlags=0;o.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> read;
        check(f.device->CreateTexture2D(&o,nullptr,&read),"Read shadow maps");
        f.ctx->CopyResource(read.Get(),out);
        D3D11_MAPPED_SUBRESOURCE m{};
        check(f.ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&m),"Read shadow maps");
        const auto at=[&](UINT x,UINT y) {return int(reinterpret_cast<const uint16_t*>(static_cast<const uint8_t*>(m.pData)+size_t(m.RowPitch)*y)[x]);};
        int worst=0;
        for(UINT y=0;y<height/part;++y) for(UINT x=0;x<width/part;++x)
            worst=std::max(worst,std::abs(at(x,y)-int(std::lround(depth(x*part+part-1,y*part+part-1)/16777215.*65535))));
        const int mean=at(500,height/part+500),spread=at(1524,height/part+500);
        f.ctx->Unmap(read.Get(),0);
        std::printf("Shadow maps %u wide: kept at %u, largest error %d of 65535, far mean %d, spread %d.\n",width,width/part,worst,mean,spread);
        expect(worst<=1 && std::abs(mean-16384)<=1 && std::abs(spread-6554)<=2,"The shadow maps were changed on the way");
        if(width==1024) {
            expect(!shadow.convert(f.ctx.Get(),nullptr,nullptr),"Absent inputs returned a stale map");
            out=shadow.convert(f.ctx.Get(),nullptr,farView.Get());
            expect(out && !shadow.nearColumns(),"No world map without a close atlas");
            out->GetDesc(&o);
            expect(o.Width==2048 && o.Height==1024,"World map has stale rows");
            o.Usage=D3D11_USAGE_STAGING;o.BindFlags=o.MiscFlags=0;o.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            check(f.device->CreateTexture2D(&o,nullptr,read.ReleaseAndGetAddressOf()),"Read world map");
            f.ctx->CopyResource(read.Get(),out);
            check(f.ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&m),"Read world map");
            const bool stored=std::abs(at(0,0)-16384)<=1 && std::abs(at(2047,1023)-6554)<=2;
            f.ctx->Unmap(read.Get(),0);
            expect(stored,"World map alone has wrong moments or offset");
        }
    }
}
// A lamp beside a wall, and a figure in front of the wall that only the game's
// camera is looking at. The eye sees the wall behind the figure. What the lamp
// does there must come from the lamp, not from the wall beside the figure.
void lampBehind(Fixture& f) {
    const auto saved=f.frame;
    const auto rgb=f.rgb;
    const auto depths=f.depth;
    const bool before=vr::switches::trueLight.on();
    LightField::Source src{};
    src[0]={.25f,4,1.f/128,128};
    src[7]={1.f/W,1.f/H,0,0};
    src[8][0]=1;src[9][1]=.6f;src[10][3]=1;
    src[11]={0,0,-.099f,.1f};
    src[50][3]=src[51][3]=src[52][3]=.5f;
    src[53]=src[55]={0,0,-1,0}; // straight at the wall
    src[54]={1.2f,1.2f,1.2f,1};
    LightField field;
    expect(field.decode(src,W,H),"Lamp test camera");
    // The wall is 10 m away. The lamp hangs 1 m in front of it.
    constexpr float unit=39.3700787f;
    auto ticket=std::make_shared<NormalTicket>();
    ticket->field=field;ticket->sun=src;ticket->sunKnown=ticket->lampsKnown=true;
    ticket->lamps.push_back({{0,0,9*unit},3*unit,{2.4f,1.6f,.8f},1/(2*unit)});
    // The sun's shadow map: the left half of the wall lies in shadow.
    auto shaded=*ticket;
    shaded.sun[14]={0,1,1.f/64,1.f/64};
    shaded.sun[15][0]=1000*unit;
    shaded.sun[16]={.5f/(12*unit),0,0,.5f};
    shaded.sun[17]={0,.5f/(12*unit),0,.5f};
    shaded.sun[18]={0,0,0,.5f};
    shaded.sun[32]={0,0,10*unit,0};
    shaded.shadowWidth=64;shaded.shadowHeight=64+1024;
    std::vector<uint16_t> map(64*(64+1024),65535);
    for(int y=0;y<64;++y) for(int x=0;x<32;++x) map[y*64+x]=0;
    D3D11_TEXTURE2D_DESC d{};
    d.Width=64;d.Height=64+1024;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_R16_UNORM;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{map.data(),64*2,0};
    ComPtr<ID3D11Texture2D> image;
    ComPtr<ID3D11ShaderResourceView> shadow;
    check(f.device->CreateTexture2D(&d,&data,&image),"Shadow map");
    check(f.device->CreateShaderResourceView(image.Get(),nullptr,&shadow),"Shadow map");
    float sunlight=1.2f;
    bool sunOnly=false;
    bool contact=false,readCentre=false;
    UINT readX=W/2;
    bool cone=false; // the lamp shines aside, only a part of the wall lies in its cone
    bool shutter=false;
    ID3D11ShaderResourceView* patterns=nullptr;
    auto light=[&](float x,float y,bool shadows,int channel) {
        const float wx=x*10,wy=y*10; // metres on the wall
        float sum=.5f+sunlight*(shadows && wx<0?0.f:1.f);
        const float dist=std::sqrt(wx*wx+wy*wy+1);
        if(!sunOnly) sum+=std::array<float,3>{2.4f,1.6f,.8f}[channel]*std::clamp((3-dist)/2,0.f,1.f)/dist*
            (cone?std::clamp((.6f*wx+.8f)/dist*4-2.8f,0.f,1.f):1.f)*(shutter && wx<0?0.f:1.f);
        return std::clamp(sum*.25f,0.f,1.f);
    };
    constexpr float neutral=38.f/255;
    constexpr int plain=0x50;
    float follows=1; // the share of the colour that is not haze
    float exposure=1,edge=1;
    bool widerEye=false,nearEdge=false,tilted=false;
    ComPtr<ID3D11ShaderResourceView> directions,replayNormals;
    uint32_t sourceNormal=0xff808000;
    float captureZ=10;
    auto finished=[&](float l) {return int(std::lround(std::clamp(plain*(1+follows*(exposure*l/neutral-1)),0.f,255.f)));};
    auto test=[&](const std::shared_ptr<const NormalTicket>& records,ID3D11ShaderResourceView* maps,bool on) {
        vr::LiveSwitch::set("true-light",on);
        auto& info=f.frame.info;
        info.camera={};info.camera.front[2]=info.camera.up[1]=1;
        ++info.sequence;++info.generation;info.capturedMs+=100;
        f.frame.separated=true;
        std::vector<uint32_t> seen(W*H),raw(W*H,0xff000000u|plain*0x10101u),normal(W*H,sourceNormal);
        std::vector<float> reference(W*H,.008f),eyeZ(W*H,.008f);
        auto figure=[](UINT x,UINT y){return x>=W/2-30 && x<W/2+30 && y>=H/2-60 && y<H/2+60;};
        // Small local shadows right at the measurement rays. The
        // shadow atlas shows sun on the revealed wall itself.
        auto speck=[](UINT v,UINT extent) {
            const auto n=(extent+7)/8;
            for(unsigned j:{2u,5u}) {
                unsigned cell=v*n/extent;
                if(v==unsigned((cell+(j+.5f)/8)*extent/n)) return true;
            }
            return false;
        };
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
            const auto i=y*W+x;
            const float tx=2*(x+.5f)/W-1,ty=.6f*(1-2*(y+.5f)/H);
            uint32_t l=0,c=0;
            for(int k=0;k<3;++k) {
                const bool inShade=contact && tx>0 && speck(x,W) && speck(y,H);
                const float v=inShade?.125f:light(tx,ty,maps!=nullptr,k);
                l|=uint32_t(std::lround(v*255))<<(16-8*k); // BGRA
                int code=finished(v);
                if(widerEye && tx<-.89f) code=int(std::lround(edge*code));
                c|=uint32_t(code)<<(8*k);
            }
            f.rgb[i]=c|0xff000000;seen[i]=l;f.depth[i]=.1f;
            if(figure(x,y)) {f.rgb[i]=0xff000000;f.depth[i]=.025f;reference[i]=.032f;seen[i]=0;}
        }
        f.upload();
        auto z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
        auto a=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,normal.data()),b=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,seen.data());
        auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
        ComPtr<ID3D11RenderTargetView> target;
        check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Lamp test target");
        expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
            ComPtr<ID3D11Resource> out;rt->GetResource(&out);
            f.ctx->UpdateSubresource(out.Get(),0,nullptr,raw.data(),W*4,0);
            return LitStereo::ReferenceBuffers(z.Get(),replayNormals.Get());
        },ShineInput::from(field,b.Get(),a.Get(),pose(0),0,neutral).with(records,maps,patterns)),"Lamp test reference");
        auto camera=pose(0);
        if(widerEye) {
            camera.left=-1.75f;camera.right=1.25f;
            // The eye sees a plane ten metres away. Walk that plane
            // through the game camera without changing the illumination.
            camera.position[2]=10-captureZ;
        }
        const auto view=f.render(camera,eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                                 false,true,false,true,0,false,raw.data(),{},LitStereo::Layer::Combined,directions.Get());
        if(readCentre) return double((view.at(readX,H/2)>>8)&255);
        double sum=0;int n=0;
        if(widerEye) {
            // An unrelated local change at the desktop border is visible
            // *there*. It must not stretch over the unseen continuation.
            // x=125 is the left edge in this eye. Test the adjacent
            // unobserved strip separately from the distant continuation.
            const UINT first=nearEdge?113u:6u,last=nearEdge?123u:65u;
            for(UINT y=50;y<H-50;y+=3) for(UINT x=first;x<last;x+=2) {
                const auto c=view.at(x,y);
                const float tx=camera.left+(camera.right-camera.left)*(x+.5f)/W;
                const float ty=.6f*(1-2*(y+.5f)/H);
                for(int k=0;k<3;++k) {
                    const auto expected=tilted && y<H/2?.5f*.25f:light(tx,ty,maps!=nullptr,k);
                    sum+=std::abs(int((c>>(8*k))&255)-finished(expected));++n;
                }
            }
            return sum/n;
        }
        for(UINT y=H/2-54;y<H/2+54;y+=3) for(UINT x=W/2-27;x<W/2+27;x+=3) {
            const float tx=2*(x+.5f)/W-1,ty=.6f*(1-2*(y+.5f)/H);
            if(maps && std::abs(tx*10)<.6f) continue; // the soft edge of the shadow
            const auto c=view.at(x,y);
            for(int k=0;k<3;++k) {sum+=std::abs(int((c>>(8*k))&255)-finished(light(tx,ty,maps!=nullptr,k)));++n;}
        }
        return sum/n;
    };
    const std::shared_ptr<const NormalTicket> shadowed=std::make_shared<NormalTicket>(shaded);
    const double guess=test(ticket,nullptr,false),known=test(ticket,nullptr,true);
    const double guessShade=test(shadowed,shadow.Get(),false),knownShade=test(shadowed,shadow.Get(),true);
    // Close shadows off. The game still supplies a wrapping world map.
    // A move across a tile boundary changes the integer part of both UVs.
    // The lighting on the wall behind the foreground figure must stay put.
    auto world=std::make_shared<NormalTicket>(*ticket);
    world->sun[1]=shaded.sun[16];world->sun[2]=shaded.sun[17];world->sun[3]=shaded.sun[18];
    world->worldAddress=SunShadow::Address::Wrap;
    world->shadowWidth=2048;world->shadowHeight=1024;
    d.Width=2048;d.Height=1024;
    map.assign(d.Width*d.Height,0);
    for(UINT y=0;y<d.Height;++y) for(UINT x=512;x<1024;++x) map[y*d.Width+x]=65535;
    data={map.data(),d.Width*2,0};
    ComPtr<ID3D11Texture2D> worldImage;
    ComPtr<ID3D11ShaderResourceView> worldMap;
    check(f.device->CreateTexture2D(&d,&data,&worldImage),"World moments");
    check(f.device->CreateShaderResourceView(worldImage.Get(),nullptr,&worldMap),"World moments view");
    const double mid=test(world,worldMap.Get(),true);
    world->sun[1][3]+=1;world->sun[2][3]-=2;
    const double tiled=test(world,worldMap.Get(),true);
    world->worldAddress=SunShadow::Address::LitOutside;
    const double untiled=test(world,worldMap.Get(),true);
    std::printf("Occluded wall, world map alone: %.2f in tile, %.2f across tiles, %.2f ignoring repeat. ",mid,tiled,untiled);
    expect(mid<6 && tiled<6 && std::abs(mid-tiled)<1 && tiled<untiled*.5,
           "World shadows changed across whole tiles with no close shadows");
    // The lamp projects a half-mask on the wall hidden from the game.
    // Other tiles are bright green so an incorrect offset is conspicuous.
    auto projected=std::make_shared<NormalTicket>(*ticket);
    projected->patternHeight=LightPatterns::side;
    projected->projections.resize(1);
    const float projection[12]{.5f/(12*unit),0,0,.5f,0,0,0,.5f,0,0,0,1};
    expect(LightPatterns::describe(projected->projections[0],2,LightPatterns::side,projection),"Lamp projection");
    d.Width=LightPatterns::width;d.Height=LightPatterns::side;d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    std::vector<UINT> colors(d.Width*d.Height,0xff00ff00u);
    for(UINT y=0;y<d.Height;++y) for(UINT x=0;x<LightPatterns::side;++x)
        colors[y*d.Width+2*LightPatterns::side+x]=x<LightPatterns::side/2?0xff000000u:0xffffffffu;
    data={colors.data(),d.Width*4,0};
    ComPtr<ID3D11Texture2D> sheet;
    ComPtr<ID3D11ShaderResourceView> view;
    check(f.device->CreateTexture2D(&d,&data,&sheet),"Lamp mask");
    check(f.device->CreateShaderResourceView(sheet.Get(),nullptr,&view),"Lamp mask view");
    shutter=true;
    const double bare=test(projected,nullptr,true);
    patterns=view.Get();
    const double pattern=test(projected,nullptr,true);
    patterns=nullptr;
    const double gone=test(projected,nullptr,true);
    shutter=false;
    const double plainAgain=test(ticket,nullptr,true);
    std::printf("Lamp mask behind figure: uniform %.2f, projection %.2f, missing %.2f, plain %.2f. ",bare,pattern,gone,plainAgain);
    expect(pattern<4 && pattern<bare*.5 && std::abs(gone-bare)<1 && plainAgain<4,
           "Missing, stale or misplaced projection behind the foreground silhouette");
    cone=true;
    auto aimed=*ticket;
    aimed.lamps[0].axis[0]=.6f*4;aimed.lamps[0].axis[2]=.8f*4;aimed.lamps[0].open=-2.8f;
    auto missing=*ticket;
    missing.lamps.clear();
    const double coneKnown=test(std::make_shared<NormalTicket>(aimed),nullptr,true),coneLeft=test(std::make_shared<NormalTicket>(missing),nullptr,true);
    cone=false;
    // The same picture, and nothing is known of the lamp: a kind of light we
    // cannot read. Its light must come from the places beside the figure, as
    // it did before anything was worked out.
    const auto without=std::make_shared<NormalTicket>(missing);
    vr::LiveSwitch::set("light-rest",false);
    const double dark=test(without,nullptr,true);
    vr::LiveSwitch::set("light-rest",true);
    const double carried=test(without,nullptr,true),still=test(ticket,nullptr,true),shadeStill=test(shadowed,shadow.Get(),true);
    std::printf("Unknown lamp: %.1f without the rest, %.1f with it, guessed %.1f; known lamp %.1f, shadow %.1f. ",dark,carried,guess,still,shadeStill);
    // A blade rasterised in the reference grid can own the same subpixel
    // address as a sunlit surface in another grid. Its direction must not
    // teach a bright, missing lamp to the lit wall between the two eyes.
    sunOnly=true;
    const double noFill=test(without,nullptr,true);
    std::vector<uint32_t> wrongFace(W*H,0xff8080ff); // +X in RGBA8
    replayNormals=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,wrongFace.data());
    const double spur=test(without,nullptr,true);
    sunOnly=false;
    const double crossed=test(ticket,nullptr,true);
    const double crossedLamp=test(without,nullptr,true);
    replayNormals.Reset();
    sourceNormal=0; // cleared source buffer
    const double invalid=test(ticket,nullptr,true);
    sourceNormal=0xff808000;
    std::printf("Misregistered reference normal, known %.2f / unknown %.2f / clear %.2f. ",crossed,crossedLamp,invalid);
    std::printf("Sunlit background, correct %.2f / neighbour %.2f. ",noFill,spur);
    expect(noFill<4 && std::abs(noFill-spur)<1 && std::abs(crossed-still)<1 && std::abs(crossedLamp-carried)<1 && invalid<4,
           "A neighbouring direction changed the recovered lamp or a clear normal defeated the fallback");
    auto day=std::make_shared<NormalTicket>(shaded);
    day->lamps.clear();
    sunOnly=true;
    const double open=test(day,shadow.Get(),true);
    contact=true;
    const double leaves=test(day,shadow.Get(),true);
    contact=sunOnly=false;
    std::printf("Local shadow on a revealed wall, clear %.2f / leaves %.2f. ",open,leaves);
    expect(open<6 && leaves<open+4,"A few local contact shadows darkened the exposed wall");
    // Behind the occluder a single lit blade crosses the columns
    // of the sparse lighting pass. Even when the two estimate rays see
    // different shading normals, the blade's own normal is known.
    readCentre=sunOnly=true;
    vr::LiveSwitch::set("light-rest",false);
    readX=W/2+1;
    const bool oldHalf=vr::switches::halfEstimates.on();
    auto stripe=[&](bool narrow,bool half,bool lit) {
        vr::LiveSwitch::set("half-estimates",half);
        std::vector<uint32_t> faces(W*H,0xff008080u); // -Z
        for(UINT y=0;y<H;++y) for(UINT x=W/2-8;x<W/2+8;++x)
            if(!lit || (narrow && x!=readX)) faces[y*W+x]=0xff8080ffu; // +X
        directions=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,faces.data());
        return test(day,nullptr,true);
    };
    const double narrowFull=stripe(true,false,true),broad=stripe(false,true,true);
    const double narrowHalf=stripe(true,true,true),darkBlade=stripe(true,true,false);
    directions.Reset();
    readX=W/2;
    vr::LiveSwitch::set("half-estimates",oldHalf);
    vr::LiveSwitch::set("light-rest",true);
    readCentre=sunOnly=false;
    std::printf("Narrow sunlit blade full %.0f, sparse %.0f, wide %.0f and dark %.0f. ",
                narrowFull,narrowHalf,broad,darkBlade);
    expect(narrowFull-darkBlade>60 && std::abs(narrowFull-narrowHalf)<5 && std::abs(narrowHalf-broad)<5,
           "The sparse light estimate replaced a blade's shading normal with that of its neighbours");
    // The side of a cascade has a second seam. The first depth
    // map puts this receiver in shade and the next has full sun.
    // A millimetre of sway must not switch the entire radial blend on
    // and off. Two decimetres either way must retain each map's weight.
    auto seam=std::make_shared<NormalTicket>(*day);
    seam->sun[14][1]=2;
    seam->sun[15][0]=3.3f*unit;
    seam->sun[15][1]=100*unit;
    for(int i=0;i<2;++i) {
        seam->sun[16+4*i]={0,0,0,.25f+.5f*i};
        seam->sun[17+4*i]={0,0,0,.5f};
        seam->sun[18+4*i]={0,0,0,.5f};
    }
    readCentre=sunOnly=true;
    vr::LiveSwitch::set("light-rest",false);
    const auto crossing=[&](float offset) {
        // The camera is at zero. Centre c such that (c-hit) dot c is zero.
        const float z=5+std::sqrt(25-9+3*10.f/W);
        seam->sun[32]={3*unit,0,(z+offset)*unit,0};
        return test(seam,shadow.Get(),true);
    };
    const double start=crossing(-.2f),enter=crossing(-.001f);
    const double leave=crossing(.001f),end=crossing(.2f);
    readCentre=sunOnly=false;
    vr::LiveSwitch::set("light-rest",true);
    std::printf("Shadow handoff %.0f / %.0f / %.0f / %.0f. ",start,enter,leave,end);
    expect(start-end>50 && std::abs(enter-leave)<10 && enter>leave-2 &&
           enter<start-10 && leave>end+10,"A moving cascade cut through a stationary surface");
    // The back of the near cascade can be visible only to the eye.
    // Cross its outer radius on the shadowed side, perpendicular to
    // the sun ray. A hard transition would exchange both entire maps.
    readCentre=sunOnly=true;
    vr::LiveSwitch::set("light-rest",false);
    const auto rear=[&](float offset) {
        seam->sun[32]={(3.3f+offset+10.f/W)*unit,-6.f/H*unit,10*unit,0};
        return test(seam,shadow.Get(),true);
    };
    const double inside=rear(-.6f),part=rear(-.165f),nearEdgeIn=rear(-.001f);
    const double nearEdgeOut=rear(.001f),outside=rear(.6f);
    // Rightmost centre of cascade 0, then half a pixel on. The
    // comparison including linear filtering must not fetch the adjacent
    // sunlit tile. At the bottom it must not fetch the far map.
    seam->sun[16][3]=31.5f/64;
    const double atRight=rear(-.6f);
    seam->sun[16][3]=.5f;
    seam->sun[17][3]=1;
    const double atCorner=rear(-.6f);
    readCentre=sunOnly=false;
    vr::LiveSwitch::set("light-rest",true);
    std::printf("Rear radius %.0f / %.0f / %.0f / %.0f / %.0f, border %.0f / %.0f. ",
                inside,part,nearEdgeIn,nearEdgeOut,outside,atRight,atCorner);
    expect(std::abs(atRight-inside)<4 && std::abs(atCorner-inside)<4,
           "The shadow filter sampled a neighbouring shadow map");
    expect(part>inside+20 && part<outside-20 && outside-inside>60 && std::abs(nearEdgeOut-nearEdgeIn)<8 &&
           std::abs(nearEdgeOut-outside)<5,"The back rim of a shadow map switched between light and dark");
    // A cave: the game's record of the sun is there, but the sun is dark.
    src[54]={0,0,0,1};src[53]=src[55]={};
    LightField below;
    expect(below.decode(src,W,H) && below.sunless(),"Without a sun the lamps are not read either");
    auto cave=std::make_shared<NormalTicket>(*ticket);
    cave->sun=src;cave->field=below;
    sunlight=0;field=below;
    const double caveGuess=test(cave,nullptr,false),caveKnown=test(cave,nullptr,true);
    sunlight=1.2f;field=ticket->field;
    std::printf("Without a sun: guessed %.1f, worked out %.1f. ",caveGuess,caveKnown);
    std::printf("Lamp with a cone: left out %.1f, worked out %.1f. ",coneLeft,coneKnown);
    follows=.4f;
    const double misty=test(shadowed,shadow.Get(),false),mistyKnown=test(shadowed,shadow.Get(),true);
    std::printf("In haze guessed %.1f, worked out %.1f. ",misty,mistyKnown);
    // The game can brighten a material as well as put haze in front of
    // it. Exercise both independently, with and without a stray dark
    // strip appearing and disappearing at the edge of the source.
    widerEye=true;exposure=1.22f;follows=.68f;
    const double bright=test(shadowed,shadow.Get(),true);
    edge=.4f;
    const double marked=test(shadowed,shadow.Get(),true);
    nearEdge=true;
    const double darkRim=test(shadowed,shadow.Get(),true);
    edge=1.9f;
    const double brightRim=test(shadowed,shadow.Get(),true);
    std::printf("Beyond a dark / bright border: %.2f / %.2f. ",darkRim,brightRim);
    expect(darkRim<20 && brightRim<20,
           "A dark or bright border lit the unobserved wall directly beside it");
    nearEdge=false;
    edge=1;exposure=.78f;follows=1;
    const double dimmed=test(shadowed,shadow.Get(),true);
    std::printf("Outside the camera: %.2f brighter with haze, %.2f beside a dark strip, %.2f dimmed. ",bright,marked,dimmed);
    expect(bright<4 && marked<5 && dimmed<4 && std::abs(bright-marked)<3,
           "A change at the edge of the camera projected over the wall in the wider eye");
    // A side-lit wall remains visible in the eye even behind the reference.
    // The near clip, exact zero and negative depth must never turn it grey.
    double worst=0;
    for(float z:{.1f,.025f,.005f,0.f,-.1f,-6.f}) {
        captureZ=z;
        const double error=test(shadowed,shadow.Get(),true);
        std::printf("z %.3f: %.2f. ",z,error);
        worst=std::max(worst,error);
    }
    expect(worst<4,"The game-camera plane turned off the light on a surface in front of the eye");
    // The wall's top half has an authored direction at right angles
    // to its visible depth plane. Leave the bottom half without evidence.
    // Beyond the desktop silhouette, both must keep their own lighting.
    captureZ=10;exposure=1;tilted=true;
    const double geometric=test(ticket,nullptr,true);
    std::vector<uint32_t> card(W*H,0);
    std::fill_n(card.begin(),W*(H/2),0x008080ff); // +X in RGBA8
    directions=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,card.data());
    const double authored=test(ticket,nullptr,true);
    directions.Reset();tilted=false;
    const double cleared=test(ticket,nullptr,true);
    std::printf("Bent normals, geometry / authored / reset: %.2f / %.2f / %.2f. ",geometric,authored,cleared);
    expect(geometric>36 && authored<4 && cleared<4,"Per-eye shading normal or missing-evidence fallback");
    std::printf("Wall behind a figure, mean error of 255: beside a lamp guessed %.1f, worked out %.1f. "
                "Across a shadow's edge %.1f and %.1f.\n",guess,known,guessShade,knownShade);
    vr::LiveSwitch::set("true-light",before);
    f.frame=saved;f.rgb=rgb;f.depth=depths;
    expect(known<4 && known<.4*guess,"The lamp does not light the wall behind the figure");
    expect(caveKnown<4 && caveKnown<.4*caveGuess,"Without a sun the lamp does not light the wall behind the figure");
    expect(carried<1.15*guess && carried<.85*dark,"Light of an unknown kind is missing behind the figure");
    expect(still<1.5*known+1 && shadeStill<1.5*knownShade+1,"Carrying the rest spoils light that is known");
    expect(coneKnown<4 && coneKnown<.5*coneLeft,"The cone of a lamp does not reach the wall behind the figure");
    expect(mistyKnown<4 && mistyKnown<.5*misty,"The haze in front of the wall was lit as if it were wall");
    expect(knownShade<6 && knownShade<.5*guessShade,"The sun's shadow does not reach behind the figure");
}
void stationaryReference(Fixture& f) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=20;
    info.sequence=33;info.capturedMs=50000;info.generation=8;
    f.frame.separated=true;
    // A coloured, uniformly lit wall 10 metres away. The game camera
    // alone sees a red foreground object. A moving pair of eyes can see
    // the wall behind it. Neither eye may determine the exposure.
    constexpr uint32_t light=0xffa4917d;
    std::fill(f.rgb.begin(),f.rgb.end(),light);
    std::fill(f.depth.begin(),f.depth.end(),.1f);
    std::vector<float> reference(W*H,.008f),eyeZ(W*H);
    std::vector<uint32_t> raw(W*H,0xff505050);
    for(UINT y=75;y<225;++y) for(UINT x=225;x<275;++x) {
        const auto i=y*W+x;
        f.rgb[i]=red;f.depth[i]=.025f;reference[i]=.032f;
    }
    f.upload();
    auto z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Reference test target");
    int calls=0;
    auto prepare=[&] {
        return f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye& camera) {
            ++calls;
            expect(camera.position[0]==0 && camera.left==-1 && camera.right==1 &&
                   camera.up==.6f && camera.down==-.6f,"Reference camera inherited headset pose");
            ComPtr<ID3D11Resource> out;rt->GetResource(&out);
            f.ctx->UpdateSubresource(out.Get(),0,nullptr,raw.data(),W*4,0);
            return z.Get();
        });
    };
    const auto bands=f.lit.bandDraws;
    int worst=0;
    for(float yaw:{-.35f,.15f,0.f,.35f,-.15f}) for(float dx:{-.032f,.032f}) {
        expect(prepare() && calls==1,"Lighting was measured again during a stereo turn");
        Eye eye=pose(dx);
        const float c=std::cos(yaw),s=std::sin(yaw);
        eye.orientation[1]=std::sin(.5f*yaw);eye.orientation[3]=std::cos(.5f*yaw);
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x)
            eyeZ[y*W+x]=.008f*(c+s*(2*(float(x)+.5f)/W-1));
        const auto view=f.render(eye,eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                                 false,true,false,true,0,false,raw.data());
        for(float x:{-.45f,0.f,.45f}) {
            const float tangent=(x-dx)/10;
            const float sx=(s+tangent*c)/(c-tangent*s);
            const auto color=view.at(UINT((sx+1)*W/2));
            for(int bit:{0,8,16})
                worst=std::max(worst,std::abs(int((color>>bit)&255)-int((light>>bit)&255)));
        }
    }
    std::printf("Neutral reference, 30 hidden samples, max channel error %d/255.\n",worst);
    expect(worst<=3,"Head rotation changed the light on a hidden receiver");
    expect(f.lit.bandDraws==bands+1,"Repeated the sky and water survey during a head turn");
    // The time stamp alone cannot name the lighting. A new neutral
    // reference, or glass separated from a combined surface, has its
    // own set of sparse light samples. Reuse the unchanged view once.
    const auto survey=[&](LitStereo::Layer layer,unsigned n,bool reuse=false) {
        const auto recalls=vr::estimateUse.read.load();
        const auto builds=vr::estimateUse.again.load();
        f.render(pose(0),eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                 false,true,false,true,0,false,raw.data(),{},layer);
        expect(f.lit.bandDraws==bands+n,"Sky survey ignored a change of surface or refraction layer");
        expect(vr::estimateUse.read==recalls+unsigned(reuse) &&
               vr::estimateUse.again==builds+unsigned(!reuse),
               "Lighting grid reused across a change of reference or layer");
    };
    survey(LitStereo::Layer::OpaqueBeforeRefraction,2);
    survey(LitStereo::Layer::OpaqueBeforeRefraction,2,true);
    survey(LitStereo::Layer::Combined,3);
    f.frame.depth=f.input(DXGI_FORMAT_R32_FLOAT,f.depth.data());
    expect(!f.lit.hasReference(f.frame) && prepare() && calls==2,"Reused lighting for another depth surface");
    survey(LitStereo::Layer::Combined,4);
    ++info.generation;
    expect(!f.lit.hasReference(f.frame) && prepare() && calls==3,"Reference survived a new session");
    survey(LitStereo::Layer::Combined,5);
    // Hold the receiver fixed. One half of a narrow strip under it
    // projects to a closer blade. The other half projects through a gap
    // to a farther hillside. Their colours and depth order are unrelated
    // to the lighting of the receiver in the two eyes.
    int orderError=0;
    for(bool reverse:{false,true}) {
        ++info.generation;++info.sequence;info.capturedMs+=40;
        std::fill(f.rgb.begin(),f.rgb.end(),light);
        std::fill(f.depth.begin(),f.depth.end(),.1f);
        std::fill(reference.begin(),reference.end(),.008f);
        std::fill(eyeZ.begin(),eyeZ.end(),.008f);
        for(UINT y=75;y<225;++y) for(UINT x=225;x<275;++x) {
            const auto i=y*W+x;
            const bool closer=(x<250)!=reverse;
            f.rgb[i]=closer?red:green;
            f.depth[i]=closer?.025f:.2f;
            reference[i]=closer?.032f:.004f;
        }
        f.upload();
        z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
        expect(prepare(),"Missing reference around alternate occluders");
        for(float side:{-.032f,.032f}) {
            const auto view=f.render(pose(side),eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                                     false,true,false,true,0,false,raw.data());
            for(int x=229;x<271;++x) for(int bit:{0,8,16}) {
                const int error=int((view.at(x)>>bit)&255)-int((light>>bit)&255);
                orderError=std::max(orderError,std::abs(error));
            }
        }
    }
    std::printf("Reverse depth order, 168 stereo samples, maximum receiver error %d/255.\n",orderError);
    expect(orderError<=4,"An unrelated foreground silhouette changed the lighting of the receiver");
    // Wind-blown twigs cover the centre of each eight-pixel cell in
    // turn. Most of the receiver stays visible in the same footprint.
    // The eye can always see it through a gap between the twigs.
    int peak=0;
    for(bool present:{false,true}) for(int phase:{-2,0,2}) {
        ++info.sequence;info.capturedMs+=40;info.generation++;
        constexpr int cols=(W+7)/8;
        std::fill(f.rgb.begin(),f.rgb.end(),light);
        std::fill(f.depth.begin(),f.depth.end(),.1f);
        std::fill(reference.begin(),reference.end(),.008f);
        for(UINT y=0;y<H;++y) for(int col=0;col<cols;++col) {
            int x=int((col+.5f)*W/cols)+phase;
            auto i=y*W+unsigned(x);
            f.rgb[i]=red;f.depth[i]=.025f;
            if(present) reference[i]=.032f;
        }
        f.upload();
        z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
        expect(prepare(),"Thin foreground reference unavailable");
        std::fill(eyeZ.begin(),eyeZ.end(),.008f);
        const auto image=f.render(pose(),eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                                  false,true,false,true,0,false,raw.data());
        for(int col=4;col<cols-4;++col) {
            const int x=int((col+.5f)*W/cols)+phase;
            auto color=image.at(x,138);
            for(int bit:{0,8,16}) peak=std::max(peak,std::abs(int((color>>bit)&255)-int((light>>bit)&255)));
        }
    }
    std::printf("Thin foreground, 330 exposed wall samples, maximum receiver error %d/255.\n",peak);
    expect(peak<=4,"A foreground twig switched the lighting of a mostly visible receiver");
    info.lens.tanX=.94f;
    expect(!f.lit.hasReference(f.frame),"Reference survived a projection change");
    f.frame=saved;
}
void grazingReceiver(Fixture& f) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=20;
    info.sequence=52;info.capturedMs=60000;info.generation=9;
    f.frame.separated=true;
    // The eye is three times higher above a plane than the source.
    // Its fine texture is no longer resolved by the source. Placing a
    // blocker in front of the source must not cut out a sharper patch.
    std::vector<float> reference(W*H),eyeDepth(W*H);
    std::vector<uint32_t> neutral(W*H,0xff505050),material(W*H,0xff505050);
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Grazing reference");
    int maxJump=0;
    for(int shift:{-28,0,28}) {
        ++info.sequence;info.capturedMs+=50;
        std::fill(f.depth.begin(),f.depth.end(),1.f);
        std::fill(f.rgb.begin(),f.rgb.end(),0xffa09080);
        for(UINT y=H/2+6;y<H;++y) for(UINT x=0;x<W;++x) {
            const auto i=y*W+x;
            const float down=(y+.5f-H/2)*2/W;
            eyeDepth[i]=.08f*down/6;
            material[i]=(y&1)?0xff404040:0xff606060;
            const bool blocked=std::abs(int(x)-int(W/2)-shift)<27 && y<215;
            const float metres=blocked?2.f:2.f/down;
            if(blocked) f.rgb[i]=red;
            f.depth[i]=metres/info.zFar;
            reference[i]=.08f/metres;
        }
        f.upload();
        auto z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
        expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
            ComPtr<ID3D11Resource> out;rt->GetResource(&out);
            f.ctx->UpdateSubresource(out.Get(),0,nullptr,neutral.data(),W*4,0);
            return z.Get();
        }),"No grazing reference");
        for(float dx:{-.032f,.032f}) {
            auto eye=pose(dx);eye.position[1]=4;
            auto im=f.render(eye,eyeDepth,true,true,W,H,false,true,nullptr,false,nullptr,
                             false,true,false,true,0,false,material.data());
            for(UINT y=232;y<264;++y) {
                const auto control=im.at(145,y);
                expect((y&1)?(control&255)<119:(control&255)>140,"Lost resolved eye detail on visible ground");
                for(UINT x=172;x<329;++x) for(int bit:{0,8,16})
                    maxJump=std::max(maxJump,std::abs(int((control>>bit)&255)-int((im.at(x,y)>>bit)&255)));
            }
        }
    }
    std::printf("Grazing ground, moving obstruction, maximum error %d/255.\n",maxJump);
    expect(maxJump<=4,"Source silhouette changed illumination on a uniform grazing receiver");
    // The neutral pass and the real game agree on a blue-grey floor.
    // The eye resolves a different diffuse blend with an almost missing
    // blue channel. Retain the observed hue AND eye-local texture.
    for(UINT y=170;y<H;++y) for(UINT x=80;x<190;++x)
        material[y*W+x]=(y&1)?0xff034040:0xff036060;
    for(float shift:{-.032f,.032f}) {
        auto gaze=pose(shift);gaze.position[1]=4;
        const auto corrected=f.render(gaze,eyeDepth,true,true,W,H,false,true,nullptr,false,nullptr,
                                      false,true,false,true,0,false,material.data());
        int accumulated=0;
        for(UINT y=232;y<264;++y) {
            auto value=corrected.at(145,y);
            int r=value&255,b=(value>>16)&255;
            expect(b>r+16 && (y&1?r<124:r>131),"Lost reference light or fine texture at a grazing angle");
            accumulated+=b;
        }
        expect(std::abs(accumulated/32-160)<=8,"Corrected texture lost average light");
    }
    // Lowering the eye makes the bottom of the floor fall beyond the
    // original lens. The floor can bend gently between triangles. Keep
    // its light, but do not extend it onto an unrelated raised surface.
    auto eye=pose();
    eye.position[1]=-1;
    for(UINT y=H/2+6;y<H;++y) for(UINT x=0;x<W;++x) {
        float down=(y+.5f-H/2)*2/W;
        const auto i=y*W+x;
        float bend=std::max(0.f,down-.36f)*.065f;
        eyeDepth[i]=.08f*(down+bend);
        material[i]=neutral[i];
    }
    auto lower=f.render(eye,eyeDepth,true,true,W,H,false,true,nullptr,false,nullptr,
                        false,true,false,true,0,false,material.data());
    for(UINT y=221;y<296;++y) {
        auto p=lower.at(145,y);
        expect(std::abs(int(p&255)-128)<=4 && std::abs(int((p>>16)&255)-160)<=5,
               "Illumination stopped at the source lens on a continuing surface");
    }
    std::fill(eyeDepth.begin(),eyeDepth.end(),.08f);
    auto nearer=f.render(eye,eyeDepth,true,true,W,H,false,true,nullptr,false,nullptr,
                         false,true,false,true,0,false,material.data());
    // Only the red blocker was measured this close. The ground is blue-grey.
    expect(((nearer.at(145,289)>>16)&255)<0x68 && ((nearer.at(145,289)>>8)&255)<0x68,
           "Unrelated near wall inherited the ground light");
    // At a low source height a narrow highlight is almost edge-on.
    // The eye sees the floor head-on. A near object hides the part of
    // the floor under test from the desktop. A single knot on either
    // side of that object cannot describe the entire hidden stripe.
    unsigned largest=0;
    for(int centre:{178,250,322}) {
        ++info.sequence;info.capturedMs+=50;++info.generation;
        std::fill(reference.begin(),reference.end(),0.f);
        std::fill(f.depth.begin(),f.depth.end(),1.f);
        std::fill(f.rgb.begin(),f.rgb.end(),0xff898989);
        for(UINT y=H/2;y<H;++y) for(UINT x=0;x<W;++x) {
            const auto i=y*W+x;
            const float down=(y+.5f-H/2)*2/W;
            const float z=.6f/down;
            const bool screen=std::abs(int(x)-centre)<9 && y<184;
            const bool glint=std::abs(int(x)-centre)<30 && y>=158 && y<=165;
            f.depth[i]=(screen?1.f:z)/info.zFar;
            reference[i]=.08f/(screen?1.f:z);
            f.rgb[i]=screen?red:glint?0xfffafafa:0xff898989;
            eyeDepth[i]=.08f*down/6;
        }
        f.upload();
        auto z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
        expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
            ComPtr<ID3D11Resource> out;rt->GetResource(&out);
            f.ctx->UpdateSubresource(out.Get(),0,nullptr,neutral.data(),W*4,0);
            return z.Get();
        }),"No grazing highlight reference");
        for(float side:{-.032f,.032f}) {
            auto gaze=pose(side);gaze.position[1]=5.4f;
            auto im=f.render(gaze,eyeDepth,true,true,W,H,false,true,nullptr,false,nullptr,
                             false,true,false,true,0,false,neutral.data());
            for(UINT y=225;y<286;++y) {
                auto control=im.at(100,y);
                expect(std::abs(int(control&255)-137)<8,"Lost measured light on the grazing floor");
                for(int x=centre-4;x<=centre+4;++x)
                    largest=std::max(largest,unsigned(std::abs(int(im.at(x,y)&255)-int(control&255))));
            }
        }
    }
    std::printf("Edge-on highlight, 3294 hidden eye samples, worst projection error %u/255.\n",largest);
    expect(largest<=5,"A grazing highlight stretched across a hidden receiver");
    f.frame=saved;
}
// A stationary band of shade on a wall, then a shaft of light on a
// floor. Only the desktop camera moves. A wider/offset headset can see
// well past that camera's last pixel. The unobserved continuation has
// no shadow, while the actual stripe must survive in both eyes.
void edgeProjection(Fixture& f) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.sequence=401;info.capturedMs=50000;info.generation=73;info.zFar=700;
    f.frame.separated=true;
    const std::vector<uint32_t> neutral(W*H,gray);
    std::vector<float> reference(W*H),eyeDepth(W*H);
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Moving lens reference");
    int worstError=0,worstStep=0,worstObserved=0;
    for(bool floor:{false,true}) {
        ++info.generation;
        const int plain=floor?97:181,band=floor?218:53;
        Image last[2];
        int error=0,step=0,observed=0;
        for(int j=-5;j<=6;++j) {
            ++info.sequence;info.capturedMs+=50;
            const float travel=j*(floor?.15f:.25f);
            info.camera.position[0]=floor?0:travel;
            // Keep the synthetic floor well above the horizontal water plane.
            info.camera.position[1]=floor?22.f:20.f;
            info.camera.position[2]=floor?travel:0;
            for(unsigned y=0;y<H;++y) for(unsigned x=0;x<W;++x) {
                const auto i=y*W+x;
                const float down=(y+.5f-H/2)*2/W,right=(x+.5f-W/2)*2/W;
                const float z=floor ? 2/std::max(.002f,down) : 10.f;
                const bool stripe=floor ? std::abs(z+travel-3.95f)<.36f : std::abs(z*right+travel-9.6f)<.45f;
                f.depth[i]=std::min(1.f,z/info.zFar);
                reference[i]=z>=info.zFar?0:.08f/z;
                eyeDepth[i]=floor?.08f*std::max(0.f,down)/.85f:.008f;
                f.rgb[i]=0xff000000u+0x010101u*unsigned(stripe?band:plain);
            }
            f.upload();
            auto ref=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
            expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
                ComPtr<ID3D11Resource> out;rt->GetResource(&out);
                f.ctx->UpdateSubresource(out.Get(),0,nullptr,neutral.data(),W*4,0);
                return ref.Get();
            }),"Missing swept lighting reference");
            for(unsigned side=0;side<2;++side) {
                auto eye=pose((side?.032f:-.032f)-info.camera.position[0]);
                eye.left=-1.66f;eye.right=1.66f;
                eye.position[1]=floor?-1.15f:0;
                eye.position[2]=info.camera.position[2];
                auto im=f.render(eye,eyeDepth,true,true,W,H,false,true,nullptr,false,nullptr,
                                 false,true,false,true,side,false,neutral.data());
                const auto& prev=last[side];
                for(UINT y=floor?263:110;y<(floor?291u:195u);y+=2)
                    for(UINT x=floor?160:450;x<(floor?340u:486u);x+=2) {
                        const int value=im.at(x,y)&255;
                        error=std::max(error,std::abs(value-plain));
                        if(!prev.rgb.empty()) step=std::max(step,std::abs(int(prev.at(x,y)&255)-value));
                    }
                if(floor ? j<=-3 : j>=4) {
                    const int value=im.at(floor?250:394,floor?203:150)&255;
                    observed=std::max(observed,std::abs(value-band));
                }
                last[side]=std::move(im);
            }
        }
        std::printf("Moving lens %s, max off-axis error %d, temporal step %d, measured stripe error %d /255.\n",
                    floor?"floor":"wall",error,step,observed);
        worstError=std::max(error,worstError);worstStep=std::max(step,worstStep);
        worstObserved=std::max(observed,worstObserved);
    }
    f.frame=saved;
    expect(worstObserved<=8,"Real measured stripe lost during camera movement");
    expect(worstError<=16 && worstStep<=12,"A moving lens projected an edge stripe onto an unobserved surface");
}
// The exposed patch of a floor is in the opposite corner of the source.
// A red wall covers its entire local footprint. The measured exposure can
// travel along the floor, but never to another storey or another frame.
// The eye stands three times closer to a wall than the game camera. The
// game's pixels own the light at their own size. Inside one of them only
// the eye's texture knows more. Neither may be lost, and nothing beside
// the wall may bleed into it.
void gamePixelDetail(Fixture& f) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=20;
    info.sequence=41;info.capturedMs=50000;info.generation=15;
    f.frame.separated=true;
    auto eye=pose();eye.position[2]=-6;
    auto linear=[](unsigned c) {
        const double x=(c&255)/255.;
        return x<=.04045?x/12.92:std::pow((x+.055)/1.055,2.4);
    };
    // Eye column 250+3x sees source column 250+x. A faint shadow two game pixels
    // wide falls on fine stripes. To the right a bright post stands closer.
    // Below, the material is almost black under a glow the game measured.
    std::vector<float> reference(W*H),eyeZ(W*H);
    std::vector<uint32_t> neutral(W*H,0xff525252),material(W*H);
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        const auto i=y*W+x;
        const bool post=x>=290 && x<303,shadow=x==244 || x==245,glow=y>=170;
        const float z=post?8.f:9.f;
        f.depth[i]=z/info.zFar;reference[i]=.08f/z;
        f.rgb[i]=glow?0xff909090:post?0xfff0f0f0:shadow?0xff747474:0xff909090;
        if(post) neutral[i]=0xfff8f8f8;
        else if(glow) neutral[i]=0xff020202;
        const bool nearPost=x>=410 && x<462;
        eyeZ[i]=.08f/(nearPost?2.f:3.f);
        material[i]=nearPost?0xfff8f8f8:y>=170+40?((x&1)?0xff000000:0xff040404):(x&1)?0xff404040:0xff606060;
    }
    f.upload();
    auto z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Close wall target");
    expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
        ComPtr<ID3D11Resource> out;rt->GetResource(&out);
        f.ctx->UpdateSubresource(out.Get(),0,nullptr,neutral.data(),W*4,0);
        return z.Get();
    }),"No close wall reference");
    const auto image=f.render(eye,eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                              false,true,false,true,0,false,material.data());
    auto mean=[&](UINT from,UINT to,UINT y) {
        double sum=0;
        for(UINT x=from;x<to;++x) sum+=linear(image.at(x,y));
        return sum/(to-from);
    };
    const double lit=linear(0x90),shade=linear(0x74);
    // Columns 233 to 236 lie between the centres of the two dark pixels.
    const double open=mean(260,300,140),dark=mean(233,237,140),stripe=linear(image.at(270,140))/linear(image.at(271,140));
    const double beside=mean(462,466,140),glow=mean(260,300,240);
    std::printf("Close wall. Light %.3f of %.3f, shadow %.3f of %.3f, stripes %.2f, beside the post %.3f, glow %.3f.\n",
                open,lit,dark,shade,stripe,beside,glow);
    expect(std::abs(open-lit)<.04*lit,"The eye's texture changed the measured brightness");
    expect(dark<1.1*shade,"A sharp shadow was lost inside a lighting tile");
    expect(stripe>1.6 && stripe<3,"The eye's fine texture was lost or exaggerated");
    expect(std::abs(beside-lit)<.06*lit,"A bright neighbour bled into the wall");
    expect(std::abs(glow-lit)<.10*lit,"A black material blew up or lost a measured glow");
    f.frame=saved;
}
// A leaf, almost edge-on in the desktop, spans a large area in the
// raised eye. Minute motion changes which single desktop row describes
// it. This glare on the neighbouring surface must not project over it.
// The separate front-on test below checks that we do keep a real shadow.
void obliqueFootprint(Fixture& f) {
    const auto saved=f.frame;
    const auto rgb=f.rgb;
    const auto depths=f.depth;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=20;
    info.sequence=430;info.capturedMs=52000;info.generation=116;
    info.zFar=100;f.frame.separated=true;
    std::vector<float> reference(W*H),eyeZ(W*H);
    std::vector<uint32_t> raw(W*H,0xff606060u);
    std::vector<uint32_t> seen(W*H,0xff262626u),normal(W*H,0xff80ff80u);
    LightField::Source src{};
    src[0]={.25f,4,1.f/128,128};
    src[7]={1.f/W,1.f/H,0,0};
    src[8][0]=1;src[9][1]=.6f;src[10][3]=1;
    src[11]={0,0,-.099f,.1f};
    constexpr float neutral=38.f/255;
    src[50][3]=src[51][3]=src[52][3]=neutral*4;
    LightField field;
    expect(field.decode(src,W,H),"Grazing camera constants");
    auto records=std::make_shared<NormalTicket>();
    records->field=field;records->sun=src;records->sunKnown=records->lampsKnown=true;
    auto a=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,normal.data()),b=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,seen.data());
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Oblique target");
    constexpr float observer=2.98f;
    int peak=0,worst=0;
    for(float side:{-.032f,.032f}) {
        int last=-1;
        for(float height:{.057f,.060f,.063f,.060f}) {
            ++info.sequence;info.capturedMs+=50;
            for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
                auto i=y*W+x;
                float down=(y+.5f-H/2)*2/W;
                reference[i]=.08f*std::max(0.f,down)/height;
                eyeZ[i]=.08f*std::max(0.f,down)/observer;
                f.depth[i]=down>0?height/(down*info.zFar):1.f;
                f.rgb[i]=y==H/2+1 && x>=202 && x<298?0xffbcbcbcu:raw[i];
            }
            f.upload();
            auto z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
            expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
                ComPtr<ID3D11Resource> out;rt->GetResource(&out);
                f.ctx->UpdateSubresource(out.Get(),0,nullptr,raw.data(),W*4,0);
                return z.Get();
            },ShineInput::from(field,b.Get(),a.Get(),pose(0),0,neutral).with(records,nullptr)),
                "Oblique light field");
            auto eye=pose(side);eye.position[1]=observer-height;
            const auto v=f.render(eye,eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                                  false,true,false,true,0,false,raw.data());
            int value=int(v.at(W/2,H/2+74)&255);
            if(last>=0) peak=std::max(peak,std::abs(value-last));
            worst=std::max(worst,std::abs(value-96));
            last=value;
        }
    }
    std::printf("Edge-on row, maximum flicker %d/255, error %d/255.\n",peak,worst);
    f.frame=saved;f.rgb=rgb;f.depth=depths;
    expect(peak<8 && worst<12,"A single tangent sample replaced the resolved lighting of the eye");
}
// From very near one game pixel covers thirty of the eye's. The coarse
// light takes over there and must not replace what the game measured, or
// a flat triangle stands out from its steeper neighbour.
void stretchedPixel(Fixture& f) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=20;
    info.sequence=43;info.capturedMs=52000;info.generation=16;
    f.frame.separated=true;
    auto eye=pose();eye.position[2]=-8.7f;
    // Eye column 250+30x sees source column 250+x.
    // Left of it a bright post ends, and the wall's first pixel is half post.
    std::vector<float> reference(W*H),eyeZ(W*H,.08f/.3f);
    std::vector<uint32_t> neutral(W*H,0xff505050);
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        const float z=x<242?8.f:9.f;
        reference[y*W+x]=.08f/z;f.depth[y*W+x]=z/info.zFar;
        f.rgb[y*W+x]=x<242?0xfff0f0f0:x==242?0xffd0d0d0:x>=248 && x<251?0xff484848:0xff909090;
    }
    f.upload();
    auto z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Nearest wall target");
    expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
        ComPtr<ID3D11Resource> out;rt->GetResource(&out);
        f.ctx->UpdateSubresource(out.Get(),0,nullptr,neutral.data(),W*4,0);
        return z.Get();
    }),"No nearest wall reference");
    const auto image=f.render(eye,eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                              false,true,false,true,0,false,neutral.data());
    const int dark=image.at(220,150)&255,open=image.at(400,150)&255;
    const int outline=image.at(12,150)&255;
    std::printf("Stretched pixel. Shadow %d of 72, light %d of 144, outline %d.\n",dark,open,outline);
    // The coarse light may stay where it is within eight percent.
    expect(std::abs(dark-72)<8 && std::abs(open-144)<16,"The coarse light replaced a measured shadow");
    expect(outline<175,"A pixel on an outline was taken for the wall");
    f.frame=saved;
}
// A folded hillside behind a near post and a turned facet of a round body.
// The game camera saw neither, so no measurement describes them.
void unseenFacets(Fixture& f) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=20;
    info.sequence=44;info.capturedMs=55000;info.generation=16;
    // Far below the range at which the distant air profile takes over.
    info.zFar=1000;
    f.frame.separated=true;
    auto linear=[](unsigned c) {
        const double x=(c&255)/255.;
        return x<=.04045?x/12.92:std::pow((x+.055)/1.055,2.4);
    };
    auto code=[](double x) {
        return unsigned(std::lround(255*(x<=.0031308?12.92*x:1.055*std::pow(x,1/2.4)-.055)));
    };
    // The hillside is olive with darker spots, seen through blue air.
    const uint32_t olive=0xff206070,spot=0xff103038,grey=0xff606060,gold=0xff206898;
    auto hazy=[&](uint32_t c) {
        return 0xff000000|code(linear(c)*.7+.02)|code(linear(c>>8)*.7+.04)<<8|code(linear(c>>16)*.7+.10)<<16;
    };
    std::vector<float> reference(W*H),eyeZ(W*H);
    std::vector<uint32_t> neutral(W*H),material(W*H);
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        const auto i=y*W+x;
        const bool body=x>=60 && x<120,post=x>=220;
        const uint32_t hill=(x/6+y/6)%3?olive:spot;
        const float z=body?2.f:post?1.2f:80.f;
        f.depth[i]=z/info.zFar;reference[i]=.08f/z;
        neutral[i]=body||post?grey:hill;
        f.rgb[i]=body?gold:post?grey:hazy(hill);
        // Folds of 40 columns alternate between two directions.
        const int fold=int(x)%80;
        const float slope=.32f*(fold<40?fold-20:60-fold);
        const bool facet=x>=86 && x<94;
        eyeZ[i]=.08f/(facet?2.08f+.012f*(x-86):body?2.f:post?80+slope:80.f);
        material[i]=body?grey:post?olive:hill;
    }
    f.upload();
    auto z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Hillside target");
    expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
        ComPtr<ID3D11Resource> out;rt->GetResource(&out);
        f.ctx->UpdateSubresource(out.Get(),0,nullptr,neutral.data(),W*4,0);
        return z.Get();
    }),"No hillside reference");
    const auto image=f.render(pose(),eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                              false,true,false,true,0,false,material.data());
    const uint32_t want=hazy(olive);
    auto channel=[](uint32_t p,int k) {return int((p>>8*k)&255);};
    auto spread=[&](uint32_t p) {
        return std::max({channel(p,0),channel(p,1),channel(p,2)})-std::min({channel(p,0),channel(p,1),channel(p,2)});
    };
    int off=0,step=0;
    uint32_t before=0;
    for(UINT x=270;x<470;x+=40) {
        // The middle of a fold.
        const auto p=image.at(x,140);
        std::printf("%s%06x",x==270?"Hidden folds ":" ",p&0xffffff);
        for(int k=0;k<3;++k) {
            off=std::max(off,std::abs(channel(p,k)-channel(want,k)));
            if(before) step=std::max(step,std::abs(channel(p,k)-channel(before,k)));
            expect(channel(p,k)<=channel(want,k)+12,"An unseen fold is brighter than the measured hillside");
        }
        expect(spread(p)<=std::max(spread(want),spread(hazy(spot))),"An unseen fold is more colourful than the measured hillside");
        before=p;
    }
    const auto turned=image.at(90,140);
    std::printf(" of %06x, turned facet %06x of %06x.\n",want&0xffffff,turned&0xffffff,gold&0xffffff);
    expect(off<=20,"An unseen fold has neither light nor haze");
    expect(step<=8,"Neighbouring folds switch between lit and unlit");
    expect(channel(turned,0)-channel(turned,2)>50,"A turned facet of a lit body stayed unlit");
    f.frame=saved;
}
// Fine texture on a wall, seen with the eye's pixels on the game's texels and
// half a texel beside them. It must keep its contrast in both places, or it
// shimmers with every small movement of the head.
// A switch for the length of one test, whatever the add-on ships with.
struct SwitchFor {
    const char* name;bool was{};
    SwitchFor(const char* n,bool on):name(n) {
        LiveSwitch::each([&](const char* other,bool now){if(!std::strcmp(other,n))was=now;});
        expect(LiveSwitch::set(n,on),"No live switch of that name");
    }
    ~SwitchFor() {LiveSwitch::set(name,was);}
};
void surfaceGuide(Fixture& f) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=20;
    info.sequence=220;info.capturedMs=90000;info.map=101;info.generation=20;
    f.frame.separated=true;
    auto texture=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(texture.Get(),nullptr,&target),"Guide target");
    std::vector<uint32_t> raw(W*H);
    std::vector<float> eyeZ(W*H),reference(W*H);
    // The two eyes look past an obstruction in the original camera.
    // Only the evidence on the surrounding wall can change. Direct
    // observations at the edge must follow the current scene exactly.
    auto scene=[&](uint32_t value,unsigned material=80,float distance=10.f,unsigned dt=32) {
        ++info.sequence;info.capturedMs+=dt;
        std::fill(f.rgb.begin(),f.rgb.end(),0xff000000u+0x010101u*value);
        std::fill(f.depth.begin(),f.depth.end(),distance/info.zFar);
        std::fill(raw.begin(),raw.end(),0xff000000u+0x010101u*material);
        std::fill(reference.begin(),reference.end(),.08f/distance);
        std::fill(eyeZ.begin(),eyeZ.end(),.08f/distance);
        for(UINT y=82;y<218;++y) for(UINT x=225;x<275;++x) {
            const auto i=y*W+x;
            f.rgb[i]=red;f.depth[i]=.025f;reference[i]=.032f;
        }
        f.upload();
        auto z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
        expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
            ComPtr<ID3D11Resource> out;rt->GetResource(&out);
            f.ctx->UpdateSubresource(out.Get(),0,nullptr,raw.data(),W*4,0);
            return z.Get();
        }),"No reference for the lighting transition");
    };
    auto eye=[&](int value,unsigned side=0,float dx=.018f,LitStereo::Layer layer=LitStereo::Layer::Combined) {
        const auto view=f.render(pose(side?dx:-dx),eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                                 false,true,false,true,side,false,raw.data(),{},layer);
        expect(std::abs(int(view.at(182)&255)-value)<=2,"History delayed an actual measurement");
        return int(view.at(250)&255);
    };
    const SwitchFor on("surface-guide",true);
    const SwitchFor grid("half-estimates",true);
    int previous=0,pulse=0,returned=0,current=0;
    for(bool guide:{false,true}) {
        ++info.generation;
        const SwitchFor test("surface-guide",guide);
        scene(120);
        previous=eye(120);
        scene(150);
        pulse=eye(150,0,.024f);
        if(!guide)current=pulse;
        int other=eye(150,1);
        int again=eye(150,0,.024f);
        scene(120);
        returned=eye(120);
        std::printf("Guide %d at covered wall %d %d %d, other %d, repeat %d.\n",
                    guide,previous,pulse,returned,other,again);
        expect(again==pulse && std::abs(other-current)<=2,"A repeat aged the light or one eye guided the other");
    }
    expect(current-previous>24 && pulse>previous && pulse<=previous+15 && returned<pulse,
           "Changing neighbours still switch the whole hidden surface");
    auto fresh=[&](const char* label,unsigned material=80,float distance=10.f,unsigned dt=32,
                   LitStereo::Layer layer=LitStereo::Layer::Combined) {
        scene(150,material,distance,dt);
        int value=eye(150,0,.018f,layer);
        std::printf("New %s %d.\n",label,value);
        expect(std::abs(value-150)<=3,"Reused the estimate of an unrelated surface");
        scene(120);
        eye(120);
    };
    ++info.map;
    fresh("map");
    ++info.generation;
    fresh("session");
    ++info.sequence;
    fresh("skipped scene");
    fresh("timeout",80,10,250);
    fresh("layer",80,10,32,LitStereo::Layer::OpaqueBeforeRefraction);
    fresh("material",159);
    fresh("depth",80,11.f);
    ++info.map;
    expect(!f.lit.hasReference(f.frame),"Reused the same sequence and time across a map boundary");
    f.frame=saved;
}
// The hardware shortcut and the weighted receiver must integrate the
// same footprint. Sweep its size with the same source texel exactly
// under the eye ray. A fine stripe in front of a bright field is the
// limiting case for a blade and its shadow.
void footprintJoin(Fixture& f) {
    const SwitchFor fast("whole-samples",true);
    const SwitchFor direct("steady-picture",false);
    const auto saved=f.frame;
    const auto rgb=f.rgb;
    const auto depths=f.depth;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=20;
    info.sequence=210;info.capturedMs=71100;info.generation=305;
    info.zFar=100;f.frame.separated=true;
    const std::vector<float> depth(W*H,.08f/5);
    const std::vector<uint32_t> neutral(W*H,0xff808080);
    for(UINT i=0;i<W*H;++i) {
        f.depth[i]=5.f/info.zFar;
        f.rgb[i]=i%W==W/2?0xff101010:0xfff0f0f0;
    }
    // Match the game's dual UNORM and sRGB views. A typed test
    // resource silently disables the sampling path under test.
    auto world=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_TYPELESS,D3D11_BIND_SHADER_RESOURCE,f.rgb.data());
    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;sd.Texture2D.MipLevels=1;
    sd.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    check(f.device->CreateShaderResourceView(world.Get(),&sd,f.frame.world.ReleaseAndGetAddressOf()),"Footprint world");
    f.frame.depth=f.input(DXGI_FORMAT_R32_FLOAT,f.depth.data());
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Footprint target");
    auto look=[&](float width,float phase) {
        ++info.sequence;info.capturedMs+=40;
        auto z=f.input(DXGI_FORMAT_R32_FLOAT,depth.data());
        expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
            ComPtr<ID3D11Resource> out;rt->GetResource(&out);
            f.ctx->UpdateSubresource(out.Get(),0,nullptr,neutral.data(),W*4,0);
            return z.Get();
        }),"No stripe reference");
        auto eye=pose();
        eye.left=info.lens.tanX*(-width+(1-width+2*phase)/W);
        eye.right=eye.left+2*width*info.lens.tanX;
        eye.down=-info.lens.tanY;eye.up=info.lens.tanY;
        const auto image=f.render(eye,depth,true,true,W,H,false,true,nullptr,false,nullptr,
                                  false,true,false,true,0,false,neutral.data());
        return int(image.at(W/2,H/2)&255);
    };
    const auto full=look(1,0),low=look(1.138f,0),high=look(1.142f,0);
    const auto left=look(1.4f,.198f),right=look(1.4f,.202f);
    const auto edge=look(1.08f,.10f);
    int reference=0;
    {
        const SwitchFor slow("whole-samples",false);
        reference=look(1.08f,.10f);
    }
    std::printf("Footprint %d | %d %d; side %d %d, fast/explicit %d %d.\n",
                full,low,high,left,right,edge,reference);
    expect(full<22 && low>full+40 && std::abs(high-low)<4 && std::abs(left-right)<4 &&
           std::abs(edge-reference)<3,"A narrow stripe changed brightness when the footprint crossed the sampling shortcut");
    f.frame=saved;f.rgb=rgb;f.depth=depths;
}
void steadyTexture(Fixture& f) {
    const SwitchFor filter("steady-picture",true);
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=20;
    info.sequence=90;info.capturedMs=90000;info.generation=23;
    f.frame.separated=true;
    const std::vector<float> reference(W*H,.08f/5);
    const std::vector<uint32_t> neutral(W*H,0xff808080);
    uint32_t seed=1;
    for(UINT i=0;i<W*H;++i) {
        seed=seed*1664525+1013904223;
        f.depth[i]=5.f/info.zFar;
        f.rgb[i]=0xff000000|(0x60+(seed>>26))*0x010101;
    }
    f.upload();
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Fine texture target");
    auto look=[&](float shift) {
        ++info.sequence;info.capturedMs+=40;
        auto z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
        expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
            ComPtr<ID3D11Resource> out;rt->GetResource(&out);
            f.ctx->UpdateSubresource(out.Get(),0,nullptr,neutral.data(),W*4,0);
            return z.Get();
        }),"No fine texture reference");
        auto eye=pose();
        eye.left=-info.lens.tanX+2*shift*info.lens.tanX/W;eye.right=eye.left+2*info.lens.tanX;
        eye.down=-info.lens.tanY-2*shift*info.lens.tanY/H;eye.up=eye.down+2*info.lens.tanY;
        const auto image=f.render(eye,reference,true,true,W,H,false,true,nullptr,false,nullptr,
                                  false,true,false,true,0,false,neutral.data());
        double sum=0,mean=0;
        unsigned n=0;
        for(UINT y=60;y<240;++y) for(UINT x=100;x<400;++x,++n) {
            const double v=image.at(x,y)&255;
            sum+=v*v;mean+=v;
        }
        return std::sqrt(sum/n-mean*mean/n/n);
    };
    const double on=look(0),between=look(.5f);
    LiveSwitch::set("steady-picture",false);
    const double before=look(0),beforeBetween=look(.5f);
    LiveSwitch::set("steady-picture",true);
    std::printf("Fine texture has contrast %.1f on the texels and %.1f between them, bilinear %.1f and %.1f.\n",
                on,between,before,beforeBetween);
    expect(between>.85*on && between<1.15*on,"Fine texture is sharp in one place and soft in the next");
    expect(between>beforeBetween,"The steady filter blurs");
    f.frame=saved;
}
// An earlier view knew a shadow on a wall, up to a post standing at a slant.
// Now the wall is hidden. The remembered shadow must end in a soft line.
void rememberedEdge(Fixture& f) {
    const SwitchFor memory("light-memory",true);
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=20;
    info.sequence=47;info.capturedMs=58000;info.generation=17;
    f.frame.separated=true;
    std::vector<float> reference(W*H),eyeZ(W*H,.08f/3);
    std::vector<uint32_t> neutral(W*H,0xff505050);
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Remembered wall target");
    auto eye=pose();eye.position[2]=-6;
    auto view=[&](bool now) {
        ++info.sequence;info.capturedMs+=1100;
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
            const auto i=y*W+x;
            const bool post=now?x<400:x<250+(int(y)-150)*.5f;
            const float z=post?1.f:9.f;
            f.depth[i]=z/info.zFar;reference[i]=.08f/z;
            f.rgb[i]=post?0xff505050:now?0xffa0a0a0:0xff303030;
        }
        f.upload();
        auto z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
        expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
            ComPtr<ID3D11Resource> out;rt->GetResource(&out);
            f.ctx->UpdateSubresource(out.Get(),0,nullptr,neutral.data(),W*4,0);
            return z.Get();
        }),"No remembered wall reference");
        return f.render(eye,eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                        false,true,false,true,0,false,neutral.data());
    };
    view(false);
    const auto image=view(true);
    // Find where each row passes the middle tone and compare with a line.
    std::vector<double> at;
    int step=0;
    for(UINT y=60;y<240;++y) {
        UINT x=60;
        while(x<440 && (image.at(x,y)&255)>0x68) ++x;
        at.push_back(x-.5*y);
        for(UINT k=60;k<440;++k) step=std::max(step,std::abs(int(image.at(k+1,y)&255)-int(image.at(k,y)&255)));
    }
    double mean=0,wave=0;
    for(double x:at) mean+=x/at.size();
    for(double x:at) wave=std::max(wave,std::abs(x-mean));
    std::printf("Remembered shadow %u beside %u, edge at %.0f strays %.1f px from a line, largest step %d.\n",
                image.at(430,150)&255,image.at(60,150)&255,mean+75,wave,step);
    expect((image.at(430,150)&255)<0x3c && (image.at(60,150)&255)>0x90,"The remembered shadow or the light beside it was lost");
    expect(wave<4 && step<8,"A remembered shadow ends in a staircase");
    if(switches::lightMemory.on()) {
        LiveSwitch::set("light-memory",false);
        view(false);
        const auto plain=view(true);
        LiveSwitch::set("light-memory",true);
        int apart=0;
        for(UINT y=60;y<240;++y) for(UINT x=60;x<440;++x)
            apart=std::max(apart,std::abs(int(image.at(x,y)&255)-int(plain.at(x,y)&255)));
        std::printf("The eye's own memory changes it by up to %d.\n",apart);
        expect(apart>=3,"The eye did not use what it saw before");
    }
    f.frame=saved;
}
// A figure stands in a narrow dark band on a bright wall and hides its
// middle from the game. The eye sees past it. The figure's outline must
// not show on the wall as a jump to the brighter light of the tiles.
// A nose or sleeve does the same from close by to its own body.
void hiddenOutline(Fixture& f,float figureZ) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=20;
    info.sequence=50;info.capturedMs=62000;info.generation=figureZ<5?18:180;
    f.frame.separated=true;
    auto eye=pose();eye.position[2]=-6;
    // Eye column 250+3x sees source column 250+x.
    std::vector<float> reference(W*H),eyeZ(W*H,.08f/3);
    std::vector<uint32_t> neutral(W*H,0xff505050),material(W*H);
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        const auto i=y*W+x;
        const bool figure=x>=242 && x<258,band=x>=236 && x<264;
        const float z=figure?figureZ:9.f;
        f.depth[i]=z/info.zFar;reference[i]=.08f/z;
        f.rgb[i]=figure?0xff40c0f0:band?0xff484848:0xffb0b0b0;
        material[i]=(x&1)?0xff484848:0xff585858;
    }
    f.upload();
    auto z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Hidden wall target");
    expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
        ComPtr<ID3D11Resource> out;rt->GetResource(&out);
        f.ctx->UpdateSubresource(out.Get(),0,nullptr,neutral.data(),W*4,0);
        return z.Get();
    }),"No hidden wall reference");
    const auto image=f.render(eye,eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                              false,true,false,true,0,false,material.data());
    auto mean=[&](UINT from) {
        double sum=0;
        for(UINT x=from;x<from+6;++x) sum+=image.at(x,150)&255;
        return sum/6;
    };
    // The outline falls at eye columns 226 and 274.
    const double left=mean(217),right=mean(278),inLeft=mean(229),inRight=mean(266),middle=mean(247);
    std::printf("Hidden wall %.1f m behind, %.0f | %.0f %.0f %.0f | %.0f.\n",9-figureZ,left,inLeft,middle,inRight,right);
    // The tiles alone give a jump of 70. The deep middle may approach
    // the bright wall, but nothing may leave the range of the two.
    expect(std::abs(left-inLeft)<25 && std::abs(right-inRight)<25,"A figure left its outline on the wall behind it");
    expect(std::max({inLeft,middle,inRight})<=0xb0 && std::min({inLeft,middle,inRight})>=0x44,"The hidden wall took a foreign colour");
    f.frame=saved;
}
// The game smooths its outlines: the first pixel of the wall beside a bright
// figure is part figure, on some rows more than on others, and has the depth of
// the wall. The eye sees past the figure and must not find his outline as
// bright dashes on the wall. Then leaves with narrow gaps, where every pixel of
// the wall may be mixed. Check the exposed wall, then cover it again
// so a stale source image could bring the same false outline back.
void mixedOutline(Fixture& f) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=20;
    info.sequence=300;info.capturedMs=99000;info.generation=41;
    f.frame.separated=true;
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Mixed outline target");
    const std::vector<uint32_t> neutral(W*H,0xff505050);
    struct Look {double worst{},off{};Image image;};
    // gap 0: one figure. Otherwise leaves two pixels wide with such gaps.
    auto look=[&](int gap,bool close,float shift,bool clean,bool next=false,bool stain=true) {
        LiveSwitch::set("clean-edges",clean);
        ++info.sequence;info.capturedMs+=40;
        if(!next) ++info.generation;
        std::vector<float> reference(W*H),eyeZ(W*H,close?.08f/3:.08f/9);
        auto leaf=[&](int x){return gap?x>=200 && x<300 && (x-200)%(gap+2)<2:x>=242 && x<258;};
        for(int y=0;y<int(H);++y) for(int x=0;x<int(W);++x) {
            const auto i=size_t(y)*W+x;
            const bool figure=leaf(x),beside=!figure && (leaf(x-1) || leaf(x+1));
            const float z=figure?2.f:9.f;
            f.depth[i]=z/info.zFar;reference[i]=.08f/z;
            const uint32_t v=figure?0xf0:beside && stain?(y%12<5?0x90:0x50):0x48;
            f.rgb[i]=0xff000000|v*0x10101;
        }
        f.upload();
        auto z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
        expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
            ComPtr<ID3D11Resource> out;rt->GetResource(&out);
            f.ctx->UpdateSubresource(out.Get(),0,nullptr,neutral.data(),W*4,0);
            return z.Get();
        }),"No mixed outline reference");
        auto eye=pose();
        if(close) eye.position[2]=-6; // three pixels of the eye for one of the game
        else {
            eye.left=-info.lens.tanX+2*shift*info.lens.tanX/W;eye.right=eye.left+2*info.lens.tanX;
        }
        Look r;
        r.image=f.render(eye,eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                         false,true,false,true,next?2:0,false,neutral.data());
        int n=0;
        for(UINT y=100;y<200;++y) for(UINT x=close?190:210;x<(close?310u:290u);++x) {
            const double v=std::abs(int(r.image.at(x,y)&255)-0x48);
            // Behind the figure the light is an estimate, another matter.
            const float from=close?250+(x+.5f-250)/3:x+.5f+shift;
            if(gap || from<242 || from>=258) r.worst=std::max(r.worst,v);
            r.off+=v;++n;
        }
        r.off/=n;
        if(std::getenv("GW2VR_MIXED_ROWS")) for(UINT y:{102u,110u}) {
            std::printf("\ngap %d close %d shift %g clean %d row %u:",gap,close,shift,clean,y);
            for(UINT x=close?214:234;x<(close?286u:266u);++x) std::printf(" %02x",r.image.at(x,y)&255);
        }
        return r;
    };
    const bool before=vr::switches::cleanEdges.on(),filter=vr::switches::steadyPicture.on();
    // With the plain filter and with the steady one.
    for(const bool smooth:{false,true}) {
    LiveSwitch::set("steady-picture",smooth);
    std::printf(smooth?"Steady filter. ":"Plain filter. ");
    double old=1e9,now=0;
    for(bool close:{false,true}) for(float shift:{0.f,.5f}) {
        const double a=look(0,close,shift,false).worst,b=look(0,close,shift,true).worst;
        std::printf("%s, half a pixel %g: %.0f, before %.0f. ",close?"Close":"As the game",shift,b,a);
        old=std::min(old,a);now=std::max(now,b);
    }
    std::printf("Outline of a bright figure on the dark wall behind him: stray light up to %.0f, before at least %.0f.\n",now,old);
    double off[2][4]{},moves[2][4]{};
    for(int gap=1;gap<4;++gap) for(int clean=0;clean<2;++clean) {
        const auto a=look(gap,false,0,clean!=0),b=look(gap,false,.5f,clean!=0);
        off[clean][gap]=(a.off+b.off)/2;
        for(UINT y=100;y<200;++y) for(UINT x=210;x<290;++x)
            moves[clean][gap]+=std::abs(int(a.image.at(x,y)&255)-int(b.image.at(x,y)&255))/8000.;
    }
    std::printf("Wall between leaves, gaps of 1, 2 and 3 pixels: error %.1f %.1f %.1f, before %.1f %.1f %.1f. "
                "Change over half a pixel %.1f %.1f %.1f, before %.1f %.1f %.1f.\n",
                off[1][1],off[1][2],off[1][3],off[0][1],off[0][2],off[0][3],
                moves[1][1],moves[1][2],moves[1][3],moves[0][1],moves[0][2],moves[0][3]);
    auto retained=[&](bool stain) {
        look(2,false,0,true,false,stain);
        return look(0,false,0,true,true).image;
    };
    const auto original=retained(false),mixed=retained(true);
    int bleed=0;
    for(int y=100;y<200;++y) for(int x=243;x<257;++x)
        bleed=std::max(bleed,std::abs(int(original.at(x,y)&255)-int(mixed.at(x,y)&255)));
    std::printf("Old view behind a moving figure, largest imprint from a previous leaf %d/255.\n",bleed);
    LiveSwitch::set("clean-edges",before);LiveSwitch::set("steady-picture",filter);
    expect(old>30,"The test does not show the dashes without the change");
    expect(now<=12,"A figure's outline lies on the wall behind him as bright dashes");
    for(int gap=1;gap<4;++gap) {
        expect(off[0][gap]>15,"Test missed the mixed wall colour behind the leaves");
        expect(off[1][gap]<2 && moves[1][gap]<2,"A narrow gap retained the leaf's colour or moved with the camera");
    }
    expect(bleed<=2,"The previous source view restored a mixed outline");
    }
    f.frame=saved;
}
// The same from an eye beside the game camera, as in a headset: a near
// figure hides 28 columns of a wall from the game and none of them from
// the eye, which stands 0.3 m to the right. The figure stands in a dark
// band that ends 8 columns to its right. The whole hidden part must take
// the light of the band beside the outline, not that of the bright wall
// further out. Returns the worst distance from the band, in steps.
double hiddenBeside(Fixture& f,bool toward) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=20;
    info.sequence=57;info.capturedMs=66000;info.generation=toward?190:19;
    f.frame.separated=true;
    const float side=.3f,shift=250*side/9;
    auto eye=pose(side);
    std::vector<float> reference(W*H),eyeZ(W*H);
    std::vector<uint32_t> neutral(W*H,0xff505050),material(W*H);
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        const auto i=y*W+x;
        const bool figure=x>=230 && x<258,band=x>=224 && x<266;
        const float z=figure?2.f:9.f;
        f.depth[i]=z/info.zFar;reference[i]=.08f/z;
        f.rgb[i]=figure?0xff40c0f0:band?0xff484848:0xffb0b0b0;
        material[i]=(x&1)?0xff484848:0xff585858;
        // The figure's edges at 2 m, seen from the eye.
        const float left=250+125*(-.16f-side),right=250+125*(.064f-side);
        eyeZ[i]=.08f/(x+.5f>=left && x+.5f<right?2.f:9.f);
    }
    f.upload();
    auto z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Wall beside target");
    expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
        ComPtr<ID3D11Resource> out;rt->GetResource(&out);
        f.ctx->UpdateSubresource(out.Get(),0,nullptr,neutral.data(),W*4,0);
        return z.Get();
    }),"No wall beside reference");
    expect(vr::LiveSwitch::set("fixed-join",!toward),"The switch of the hidden join is missing");
    const auto image=f.render(eye,eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                              false,true,false,true,0,false,material.data());
    vr::LiveSwitch::set("fixed-join",true);
    auto mean=[&](float gameColumn) {
        const UINT from=UINT(gameColumn-shift+.5f);
        double sum=0;
        for(UINT x=from;x<from+4;++x) sum+=image.at(x,150)&255;
        return sum/4;
    };
    // Game columns 230..257 are hidden, 258..265 are the band beside them.
    const double beside=mean(260),bright=mean(275);
    double worst=0;
    std::printf("Wall beside a near figure, search %s: hidden",toward?"towards the outline":"at fixed distances");
    for(float c:{232.f,236.f,240.f,244.f,248.f,252.f}) {
        const double v=mean(c);
        worst=std::max(worst,std::abs(v-beside));
        std::printf(" %.0f",v);
    }
    std::printf(" | band beside %.0f | wall beyond %.0f, worst %.0f steps off the band.\n",beside,bright,worst);
    f.frame=saved;
    return worst;
}
void remoteSupport(Fixture& f) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=20;
    info.sequence=63;info.capturedMs=70000;info.generation=10;
    f.frame.separated=true;
    constexpr uint32_t base=0xff505050,lit=0xffa09080;
    std::vector<float> reference(W*H),eyeDepth(W*H);
    std::vector<uint32_t> neutral(W*H,base);
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Remote reference");
    auto setup=[&](UINT width,bool shade=false) {
        ++info.sequence;info.capturedMs+=1100;
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
            const auto i=y*W+x;
            const float down=(y+.5f-H/2)*2/W;
            const bool floor=x<width && y>=H/2+36;
            const float metres=floor?2.f/down:1.f;
            f.depth[i]=metres/info.zFar;
            reference[i]=.08f/metres;
            f.rgb[i]=floor?(shade && x>390?0xff303030:lit):red;
        }
        f.upload();
        auto z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
        expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
            ComPtr<ID3D11Resource> out;rt->GetResource(&out);
            f.ctx->UpdateSubresource(out.Get(),0,nullptr,neutral.data(),W*4,0);
            return z.Get();
        }),"No remote reference");
    };
    auto view=[&](float dx,float layer) {
        auto eye=pose(dx);eye.position[1]=4;
        for(UINT y=H/2+1;y<H;++y) for(UINT x=0;x<W;++x)
            eyeDepth[y*W+x]=.08f*((y+.5f-H/2)*2/W)/(6+layer);
        return f.render(eye,eyeDepth,true,true,W,H,false,true,nullptr,false,nullptr,
                        false,true,false,true,0,false,neutral.data());
    };
    // Without evidence of its own a surface gets the typical light around
    // it. That is weaker and less coloured than what the game measured.
    auto typical=[&](uint32_t p) {
        const int b=(p>>16)&255,g=(p>>8)&255,r=p&255;
        return b<=0xa0-6 && g<=0x90 && r<=0x80+6 && r>=0x50 && b-r<=0xa0-0x80-6;
    };
    int worst=0;
    for(UINT size:{128u,100u}) {
        setup(size);
        for(float dx:{-.032f,.032f}) {
            auto color=view(dx,0);
            for(UINT y=214;y<275;y+=3) for(UINT x=425;x<480;x+=3)
                for(int bit:{0,8,16}) worst=std::max(worst,std::abs(
                    int((color.at(x,y)>>bit)&255)-int((lit>>bit)&255)));
            expect(typical(view(dx,5).at(450,251)),"Light transferred to a lower storey");
        }
    }
    setup(0);
    for(int bit:{0,8,16})
        expect(std::abs(int((view(0,0).at(450,251)>>bit)&255)-0x50)<=6,"Plane illumination survived its evidence");
    std::printf("Remote floor, either eye, maximum receiver error %d/255.\n",worst);
    expect(worst<=5,"Foreground silhouettes darkened a remote continuing surface");
    // A locally observed shadow takes precedence over the average light
    // from the other side of the floor. After a map change the old
    // measurement is unavailable, even at identical coordinates.
    ++info.generation;
    setup(W,true);
    view(0,0);
    setup(128);
    for(float dx:{-.032f,.032f}) {
        auto im=view(dx,0);
        // A remembered view fades in its last tile before a depth break.
        // Look just past that.
        auto p=im.at(450,297);
        std::printf("Covered shadow behind moving wall, observed red channel %u/255.\n",p&255);
        expect(std::abs(int(p&255)-48)<=9,"A known real shadow vanished behind a moving blocker");
        expect(typical(view(dx,5).at(450,283)),"Shadow crossed floors during a pan");
    }
    // The earlier shadow reaches the right edge of its observing lens.
    // Pan across that edge on a single unobstructed piece of floor. The
    // lighting measurement can end there, but the floor has no such edge.
    int maxStep=0;
    for(float dx:{.368f,.432f}) {
        auto im=view(dx,0);
        for(int x=450;x<499;++x)
            maxStep=std::max(maxStep,std::abs(int(im.at(x+1,283)&255)-int(im.at(x,283)&255)));
    }
    std::printf("Largest single-pixel step at an archived lens edge %d/255.\n",maxStep);
    expect(maxStep<9,"Archived lens imprinted a hard line across the floor");
    ++info.generation;
    setup(128);
    expect(std::abs(int(view(0,0).at(450,283)&255)-128)<=5,"Shadow survived a generation change");
    setup(W,true); view(0,0);
    info.capturedMs+=4000;
    setup(128);
    expect(std::abs(int(view(0,0).at(450,283)&255)-128)<=5,"Shadow survived past its validity");
    f.frame=saved;
}
// The centre ray across a one-pixel silhouette crossing is unstable
// under a 32 mm IPD change. The correct colour is still measured one
// texel away. A farther fragment does not own that measurement.
void stereoSilhouette(Fixture& f) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=24;
    info.sequence=78;info.capturedMs=81900;info.generation=19;
    f.frame.separated=true;
    constexpr unsigned raw=0xff35291e,lit=0xff987650;
    std::vector<uint32_t> base(W*H,raw);
    std::vector<float> eyeDepth(W*H,.008f);
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        bool wall=x<W/2;
        f.rgb[y*W+x]=wall?lit:blue;
        f.depth[y*W+x]=wall?10.f/info.zFar:1.f;
    }
    f.upload();
    auto view=[&](float dx) {
        return f.render(pose(dx),eyeDepth,true,true,W,H,false,true,nullptr,false,nullptr,
                        false,true,false,true,0,false,base.data());
    };
    auto left=view(-.016f),right=view(.016f);
    std::printf("One-texel stereo edge %08X %08X.\n",left.at(250),right.at(250));
    for(auto* image:{&left,&right}) {
        expect(image->at(250)==lit,"Flat background cut out lighting in one eye");
        expect(image->at(254)==raw,"Rim recovery crossed the local footprint");
    }
    std::fill(eyeDepth.begin(),eyeDepth.end(),.01f);
    expect(view(.016f).at(250)==raw,"A different depth borrowed silhouette colour");
    f.frame=saved;
}
void receiverLight(Fixture& f) {
    const auto saved=f.frame;
    auto& cam=f.frame.info.camera;
    cam={};cam.position[1]=20;cam.front[2]=cam.up[1]=1;
    f.frame.separated=true;
    // The source sees a red object at 2.5 m. The eye sees a textured
    // receiver 10 m away. Its real dark stripe must remain stationary.
    std::vector<float> eyeZ(W*H,.08f/10);
    std::vector<uint32_t> raw(W*H,0xff505050);
    std::fill(f.depth.begin(),f.depth.end(),.1f);
    std::fill(f.rgb.begin(),f.rgb.end(),0xffa0a0a0);
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        const UINT i=y*W+x;
        if(x>93 && x<103) f.rgb[i]=0xff232323;
        if(x>=228 && x<=272 && y>=95 && y<=210) {
            f.rgb[i]=red;f.depth[i]=.025f;
        }
        if(x>=355 && x<=371) {
            f.rgb[i]=green;f.depth[i]=.1014f;
        }
        if(y==H/2+1) raw[i]=0xff353535;
    }
    f.upload();
    auto render=[&](float dx) {
        return f.render(pose(dx),eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                        false,true,false,true,0,false,raw.data());
    };
    for(int offset:{-15,0,15}) {
        const auto eye=render(offset/25.f);
        for(int x=230;x<271;++x) {
            auto p=eye.at(x-offset);
            if((p&255)<=140 || (p&255)>=181 || (p&255)!=((p>>8)&255) || (p&255)!=((p>>16)&255))
                std::fprintf(stderr,"Receiver at %d offset %d: %08X\n",x,offset,p);
            expect((p&255)>140 && (p&255)<181 && (p&255)==((p>>8)&255) && (p&255)==((p>>16)&255),
                   "Hidden pavement darkened or inherited foreground colour");
            auto q=eye.at(x-offset,H/2+1);
            expect((q&255)>80 && (q&255)<130,"Relighting erased the underlying texture");
        }
        expect(eye.at(98-offset)==0xff232323,"Real source shadow moved or faded");
        auto stripe=eye.at(363-offset);
        expect((stripe&255)>140 && (stripe&255)==((stripe>>8)&255),
               "Small positive depth error left a stripe or copied mismatched colour");
    }
    // A new frame with no support cannot inherit the last eye's gain.
    std::fill(f.depth.begin(),f.depth.end(),.025f);
    f.upload();
    const auto dark=render(.6f);
    expect(dark.at(235)==raw[235],"Illumination survived a frame with no supporting surface");
    f.frame=saved;
    std::puts("PASS: disoccluded receiver retains texture and shadow through translated views and loses stale gain.");
}
// A regular row of foreground objects can hide every fourth or eighth
// lighting measurement at once. Their movement should have no effect on
// a uniformly lit wall that continues beyond the game camera's lens.
void lightAtBoundary(Fixture& f) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    auto& camera=info.camera;
    camera={};camera.position[1]=20;camera.front[2]=camera.up[1]=1;
    info.generation=77;info.sequence=99;info.capturedMs=90000;
    f.frame.separated=true;
    std::vector<float> ref(W*H),wall(W*H,.08f/10);
    std::vector<uint32_t> raw(W*H,0xff505050);
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Wall reference");
    auto measure=[&](const std::vector<float>& distances) {
        f.upload();
        auto z=f.input(DXGI_FORMAT_R32_FLOAT,distances.data());
        expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
            ComPtr<ID3D11Resource> out;rt->GetResource(&out);
            f.ctx->UpdateSubresource(out.Get(),0,nullptr,raw.data(),W*4,0);
            return z.Get();
        }),"No wall reference");
    };
    auto view=[&](const Eye& eye) {
        return f.render(eye,wall,true,true,W,H,false,true,nullptr,false,nullptr,
                        false,true,false,true,0,false,raw.data());
    };
    // Hold the eye views fixed while the occluders cross the grid.
    for(int spacing:{61,65,72,58}) {
        int worst=0,missed=0,seen=0;
        for(int step=-24;step<=24;step+=4) {
            ++info.sequence;info.capturedMs+=50;
            for(int y=0;y<int(H);++y) for(int x=0;x<int(W);++x) {
                const auto i=y*W+x;
                const bool occluded=(x+step+2*spacing)%spacing<16;
                const float d=occluded?2.5f:10.f;
                ref[i]=.08f/d;
                f.rgb[i]=occluded?red:0xffa0a0a0;
                f.depth[i]=d/info.zFar;
            }
            measure(ref);
            for(float side:{-.032f,.032f}) {
                Eye eye=pose(side);
                if(side<0) eye.left=-2.6f;
                else eye.right=2.6f;
                auto image=view(eye);
                for(int y=40;y<int(H)-40;y+=3) for(int x=5;x<155;x+=3) {
                    const auto color=image.at(side<0?x:W-1-x,y);
                    int delta=0;
                    for(int ch:{0,8,16}) delta=std::max(delta,std::abs(int((color>>ch)&255)-160));
                    if(delta>5) ++missed;
                    worst=std::max(delta,worst);++seen;
                }
            }
        }
        std::printf("Posts every %d. %d errors in %d samples. Largest change %d/255.\n",spacing,missed,seen,worst);
        expect(seen>90000 && missed==0,"Foreground objects cast a moving band beyond the game view");
    }
    // A constant wall cannot expose a jump when the set of taps changes.
    // A smooth ramp should have no seam where the coarse filter moves.
    ++info.sequence;info.capturedMs+=50;
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        const unsigned c=55+130*y/H;
        f.rgb[y*W+x]=0xff000000|c*0x010101;
        f.depth[y*W+x]=10.f/info.zFar;
    }
    measure(wall);
    auto g=pose();g.right=2.6f;g.left=-2.6f;
    auto gradient=view(g);
    int step=0;
    for(UINT y=2;y+2<H;y++) for(UINT x=2;x+2<W;x++) {
        auto lum=[&](UINT a,UINT b){return int(gradient.at(a,b)&255);};
        step=std::max({step,std::abs(lum(x,y)-lum(x,y-1)),std::abs(lum(x,y)-lum(x-1,y))});
    }
    std::printf("Largest step on an illuminated gradient %d/255.\n",step);
    expect(step<=2,"Lighting filter introduced a seam in a smooth gradient");
    // Both dimensions exceed the source in a wide headset. Crossing
    // a corner must not snap between the horizontal and vertical fit.
    g.up=1.56f;g.down=-1.56f;
    auto wide=view(g);
    int corner=0;
    for(UINT y=2;y+2<H;y++) for(UINT x=2;x+2<W;x++) {
        auto lum=[&](UINT a,UINT b){return int(wide.at(a,b)&255);};
        int peak=std::max(std::abs(lum(x,y)-lum(x,y-1)),std::abs(lum(x,y)-lum(x-1,y)));
        corner=std::max(corner,peak);
    }
    std::printf("Largest step across the four corners of a lit gradient %d/255.\n",corner);
    expect(corner<=6,"A view corner cut a diagonal into a smooth gradient");
    f.frame=saved;
}
// An eye can look past the desktop's horizon even with matching
// centres. Clear sky at fixed elevation has no opacity gradient.
// A bright, localized patch must stay distinct inside the camera
// without turning into a long stripe where that camera ends.
void widerSky(Fixture& f) {
    const auto saved=f.frame;
    auto& v=f.frame.info;
    f.frame.separated=true;
    v.sequence=1;v.capturedMs=82000;
    v.camera={};v.camera.front[2]=v.camera.up[1]=1;
    v.lens={1.f,.6f};
    constexpr uint32_t dusk=0xffb58a61u;
    std::fill(f.depth.begin(),f.depth.end(),1.f);
    std::fill(f.rgb.begin(),f.rgb.end(),dusk);
    for(UINT y=0;y<24;++y) for(UINT x=230;x<270;++x)
        f.rgb[y*W+x]=0xffffffffu;
    f.upload();
    std::vector<float> eye(W*H);
    auto view=pose();
    view.up=1.35f;
    auto render=[&]() {
        return f.render(view,eye,true,true,W,H,false,true,nullptr,false,nullptr,false,true);
    };
    const auto light=render();
    int peak=0;
    for(unsigned y=20;y<45;++y)
        peak=std::max(peak,int(light.at(250,y)&255)-int(light.at(145,y)&255));
    const int inside=int(light.at(250,129)&255);
    view.left=-1.8f;view.right=1.8f;view.up=.6f;
    const auto clear=render();
    int fringe=0;
    for(unsigned y=115;y<=154;++y) for(unsigned x:{24u,475u}) {
        const auto pixel=clear.at(x,y);
        for(int s:{0,8,16})
            fringe=std::max(fringe,std::abs(int((pixel>>s)&255)-int((dusk>>s)&255)));
    }
    std::printf("Unseen horizon deviation %d, off-camera cloud extension %d, measured cloud %d.\n",fringe,peak,inside);
    expect(inside>230,"Lost directly measured detail at the top of the game image");
    expect(fringe<=6,"Clear outdoor horizon faded to the empty eye target");
    expect(peak<=35,"Bright patch stretched into a ray above the source lens");
    // Opaque geometry and interiors must not be painted. A steeply downward
    // ray beside the game picture shows the haze of the horizon, not a hole.
    eye[145*W+24]=.04f;
    const auto protectedView=render();
    expect(protectedView.at(24,145)==cyan,"Horizon crossed a native surface");
    expect(protectedView.at(24,268)!=cyan,"A downward view beside the game picture stayed empty");
    // Indoors on another map. The walls give the only known colour.
    ++v.sequence;++v.generation;v.capturedMs+=16000;
    std::fill(f.depth.begin(),f.depth.end(),.05f);
    std::fill(f.rgb.begin(),f.rgb.end(),red);
    f.upload();
    expect(render().at(475,145)==red,"An indoor opening inherited the sky of another map");
    // A tiny fraction of visible sky at the very top can lie between
    // every point of the coarse survey. A raised eye still sees the sky
    // beyond this obstruction. A thin depth edge alone is insufficient.
    view.up=1.35f;
    std::fill(f.rgb.begin(),f.rgb.end(),red);
    for(unsigned rows:{2u,7u}) {
        ++v.sequence;++v.generation;v.capturedMs+=16000;
        for(unsigned y=0;y<rows;++y) for(unsigned x=288;x<306;++x) {
            f.depth[y*W+x]=1;
            f.rgb[y*W+x]=dusk;
        }
        f.upload();
        eye[20*W+27]=.04f;
        const auto over=render();
        expect(over.at(27,20)==cyan && over.at(27,288)==cyan,
               "Sparse sky painted a foreground object or crossed the horizon");
        const auto color=over.at(23,20);
        if(rows==2) expect(color==red,"Contaminated edge was taken for sky");
        else for(auto s:{0,8,16})
            expect(std::abs(int((color>>s)&255)-int((dusk>>s)&255))<=2,
                   "Lost upper-hemisphere sky between survey points");
    }
    f.frame=saved;
}

void cloudBoundary(Fixture& f) {
    const auto original=f.frame;
    auto& v=f.frame.info;
    v.sequence=1;v.capturedMs=60000;
    v.camera={};v.camera.front[2]=v.camera.up[1]=1;
    f.frame.separated=true;
    std::fill(f.depth.begin(),f.depth.end(),1.f);
    // A bright detail touches the top edge. The low-pass band used beyond
    // the lens is intentionally different from that last measured texel.
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x)
        f.rgb[y*W+x]=x>=246 && x<=254 && y<=36 ? 0xffffbbaau : 0xffffaa99u;
    f.upload();
    auto wide=pose();
    wide.up=.9f;
    std::vector<float> eye(W*H);
    auto render=[&]() {return f.render(wide,eye,true,true,W,H,false,true,nullptr,false,nullptr,false,true);};
    // Preserve a fine directly observed star between cloud banks.
    f.rgb[100*W+117]=0xffffffffu;
    f.upload();
    const auto left=render();
    expect((left.at(117,140)&255)>=243,"Star lost in sky reconstruction");
    wide.position[0]=.064f;
    const auto right=render();
    // The source edge is y=60. Protect continuity without discarding
    // the actual cloud beneath it or giving it stereo depth.
    for(int y=57;y<=63;y++) {
        const int r=left.at(250,y)&255;
        expect(std::abs(r-int(left.at(250,y-1)&255))<=5,"Sky jumps at the source border");
        expect(left.at(250,y)==right.at(250,y),"Cloud transition has parallax");
    }
    expect(left.at(250,80)==0xffffbbaau,"Cloud erased inside measured sky");
    // A narrow, tall earlier view leaves a vertical edge in the region
    // above today's wider horizontal lens. This reproduces a head turn
    // from looking up into a bright cloud to looking across the hillside.
    ++v.sequence;++v.generation;
    v.capturedMs+=15000;
    v.lens={.45f,1.1f};
    std::fill(f.rgb.begin(),f.rgb.end(),0xffffffffu);
    f.upload();render();
    ++v.sequence;
    v.capturedMs+=100;
    v.lens={1,.6f};
    std::fill(f.rgb.begin(),f.rgb.end(),0xffffaa88u);
    f.upload();
    wide.up=1.2f;
    const auto partial=render();
    std::printf("Prior sky and wider lens %u and %u\n",partial.at(320,65)&255,partial.at(380,65)&255);
    // Never seen, so a little of the cloud beside it may show (136 without).
    expect((partial.at(320,65)&255)>245 && (partial.at(380,65)&255)<170,"Lost sky or crossed the previous lens");
    for(unsigned x=333;x<380;x++)
        expect(std::abs(int(partial.at(x+1,65)&255)-int(partial.at(x,65)&255))<=24,
               "Vertical discontinuity at the side of a remembered cloud");
    // An outdoor tower hides the desktop's upper edge. The raised eye
    // sees open sky above the roof and native stone just beneath it.
    ++v.sequence;++v.generation;
    v.capturedMs+=15000;
    wide.up=.9f;
    for(UINT y=0;y<H;++y) for(UINT x=126;x<374;++x) {
        f.depth[y*W+x]=.4f;
        f.rgb[y*W+x]=red;
    }
    f.upload();
    eye[52*W+250]=.08f/15;
    const auto roof=render();
    expect(roof.at(250,27)==0xffffaa88u && roof.at(250,52)==cyan,
           "Missing sky above a tower or painted over its roof");
    // The old view has real bars in front of the clouds. After a tilt
    // the same directions are above the current monitor, clear in the
    // eye. Gaps in the recorded sky must not reproduce the old bars.
    ++v.sequence;++v.generation;v.capturedMs+=15000;
    v.lens={1,1.1f};wide.up=1.2f;
    std::fill(eye.begin(),eye.end(),0.f);
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        bool bar=x>=190 && x<=310 && (x%11)<4;
        f.depth[y*W+x]=bar?.35f:1.f;
        f.rgb[y*W+x]=bar?green:0xffffc6b4u;
    }
    f.upload();render();
    ++v.sequence;v.capturedMs+=100;
    v.lens={1,.6f};
    std::fill(f.depth.begin(),f.depth.end(),1.f);
    std::fill(f.rgb.begin(),f.rgb.end(),0xffda8655u);
    f.upload();
    const auto gap=render();
    for(int x=180;x<320;++x) {
        int a=gap.at(x,70)&255,b=gap.at(x+1,70)&255;
        if(a<80 || std::abs(a-b)>=20)
            std::fprintf(stderr,"Cache edge at %d, samples %d and %d.\n",x,a,b);
        expect(a>=80 && std::abs(a-b)<20,"Old foreground mask appeared in the clouds");
    }
    // Look over a wall that covers the entire monitor. The new eye ray
    // was never observed directly, but other outdoor directions were.
    ++v.sequence;++v.generation;v.capturedMs+=15000;
    std::fill(f.rgb.begin(),f.rgb.end(),0xffefac85u);
    f.upload();render();
    ++v.sequence;v.capturedMs+=200;
    std::fill(f.depth.begin(),f.depth.end(),.2f);
    std::fill(f.rgb.begin(),f.rgb.end(),red);
    f.upload();
    expect(render().at(250,12)==0xffefac85u,"Black gap above an entirely occluded outdoor view");
    ++v.sequence;++v.generation;v.capturedMs+=15000;
    expect(render().at(250,12)==red,"Outdoor sky colour of another map filled an unobserved direction");
    // Two valid, different cloud observations meet across a moving tree.
    // Reusing the previous full-resolution patch in its silhouette leaves
    // a duplicate tree in open sky, even though neither input contains it.
    ++v.sequence;++v.generation;v.capturedMs+=15000;
    std::fill(f.depth.begin(),f.depth.end(),1.f);
    std::fill(f.rgb.begin(),f.rgb.end(),0xff562717u);
    f.upload();render();
    ++v.sequence;v.capturedMs+=2300;
    wide.position[0]=3;
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        bool trunk=std::abs(int(x)-235-int(y/6))<8;
        f.rgb[y*W+x]=trunk?red:0xffdaa671u;
        f.depth[y*W+x]=trunk?.015f:1.f;
    }
    f.upload();
    auto turn=render();
    int worst=0;
    // From the upper edge of the game picture, where a picture is mixed
    // softly with others of the same turn only, down to its middle.
    for(UINT y=94;y<182;y++) for(UINT x=213;x<290;x++) {
        int a=turn.at(x,y)&255,b=turn.at(x+1,y)&255;
        worst=std::max(worst,std::abs(a-b));
    }
    std::printf("Moving occluder across different sky ages, largest step %d/255.\n",worst);
    expect(worst<=8,"Mixed-age sky observations reproduced a moving silhouette");
    // A rapid look down leaves two fully observed skies on either side
    // of the top of the game lens. No missing texels means a coverage
    // pyramid alone cannot distinguish them. The two captures differ by
    // part of a cloud bank. Their rectangular boundary must not survive.
    ++v.sequence;++v.generation;v.capturedMs+=15000;
    v.lens={1,1.1f};
    std::fill(f.depth.begin(),f.depth.end(),1.f);
    std::fill(f.rgb.begin(),f.rgb.end(),0xff1c2437u);
    f.upload();render();
    ++v.sequence;v.capturedMs+=200;
    v.lens={1,.6f};
    std::fill(f.rgb.begin(),f.rgb.end(),0xff9aa4bfu);
    f.upload();
    const auto bank=render();
    int jump=0,px=0,py=0;
    for(int x=135;x<=365;++x)
        for(int y=76;y<127;++y) {
            int delta=std::abs(int(bank.at(x,y)&255)-int(bank.at(x,y-1)&255));
            if(delta>jump) {jump=delta;px=x;py=y;}
        }
    // The join is a slope over the four degrees in which the game picture
    // itself fades in: 136 steps of brightness at 15 a pixel at most here.
    if(jump>15) {
        std::printf("Cloud join at %d %d",px,py);
        for(int y=py-6;y<=py+6;y++) std::printf(" %u",bank.at(px,y)&255);
        std::puts("");
    }
    std::printf("Two fully measured cloud banks, step %d/255, centres %d -> %d.\n",
                jump,bank.at(250,67)&255,bank.at(250,128)&255);
    expect(jump<=15 && (bank.at(250,67)&255)<64 && (bank.at(250,128)&255)>149,
           "A field-of-view boundary is visible between sky observations");
    // A high-pitch view places the bottom of the game image above
    // the horizon. Left and right sky differ, but the lower edge is
    // continuous. Neither side is a substitute for its middle.
    ++v.sequence;++v.generation;v.capturedMs+=15000;
    v.camera.front[1]=.8f;
    v.camera.up[2]=-.8f;
    v.camera.front[2]=v.camera.up[1]=.6f;
    wide.up=.6f;wide.down=-.9f;
    std::fill(f.depth.begin(),f.depth.end(),1.f);
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        uint32_t light=33+unsigned(180.f*x/(W-1));
        f.rgb[y*W+x]=0xff000000u+light*0x010101u;
    }
    f.upload();
    const auto below=render();
    int seam=0;
    for(unsigned y=225;y<262;++y) for(unsigned x=210;x<290;++x) {
        int pixel=below.at(x,y)&255;
        int dx=std::abs(pixel-int(below.at(x+1,y)&255));
        int dy=std::abs(pixel-int(below.at(x,y+1)&255));
        seam=std::max({seam,dx,dy});
    }
    std::printf("Sky below a raised view, largest step %d/255.\n",seam);
    expect(seam<=6,"Side strips met in the centre of the lower sky");
    expect((below.at(290,242)&255)>(below.at(210,242)&255)+12,
           "The measured colour gradient vanished under the source lens");
    f.frame=original;
    std::puts("PASS: off-axis cloud transition, outdoor roofs, stereo continuity and retained detail.");
}
void splitPass(Fixture& f) {
    const auto saved=f.frame;
    std::vector<float> eye(W*H,.08f/6);
    std::fill(f.depth.begin(),f.depth.end(),.06f);
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    f.frame.opaqueColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    for(unsigned y=141;y<159;++y) for(unsigned x=247;x<253;++x) f.rgb[y*W+x]=0xffff00ff;
    f.upload();
    std::vector<float> coverage(W*H,1);
    for(unsigned y=141;y<159;++y) for(unsigned x=247;x<253;++x) coverage[y*W+x]=.96f;
    auto z=f.input(DXGI_FORMAT_R32_FLOAT,coverage.data());
    expect(!f.lit.separate(f.ctx.Get(),f.frame,z.Get(),1,-.08f),"Incomplete surface packet accepted");
    f.frame.surfaceColor=f.frame.world;
    expect(f.lit.separate(f.ctx.Get(),f.frame,z.Get(),1,-.08f) && f.frame.separated &&
           !f.lit.separate(f.ctx.Get(),f.frame,z.Get(),1,-.08f),"A surface pair was not consumed exactly once");
    const auto view=[&](float x){return f.render(pose(x),eye,true,true,W,H,false,false,nullptr,false,nullptr,false,true);};
    const auto l=view(-.12f),r=view(.12f);
    expect((l.at(266)&255)>230 && (r.at(234)&255)>230 && (l.at(255)&255)<5 && (r.at(245)&255)<5,
           "Surface delta detached from the emitter or copied to the floor");
    expect(l.at(100)==blue && r.at(100)==blue,"Source lighting lost at a confirmed surface");
    std::fill(eye.begin(),eye.end(),.08f);
    expect(view(0).at(250)==cyan,"Late surface passed through an occluder");
    f.frame=saved;
    std::puts("PASS: paired surfaces, depth checked lighting, isolated actor glow and foreground occlusion.");
}
void displayResponse(Fixture& f) {
    const auto saved=f.frame;
    // A lit wall at 6 m, an additive surface at 2 m and a distant sky.
    std::fill(f.rgb.begin(),f.rgb.end(),gray);
    std::fill(f.depth.begin(),f.depth.end(),.06f);
    std::fill_n(f.depth.begin(),W*85,1.f);
    f.frame.opaqueColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    std::vector<float> cover(W*H,1);
    for(unsigned y=100;y<201;++y) for(unsigned x=165;x<335;++x) {
        f.rgb[y*W+x]=0xff909090;
        cover[y*W+x]=.96f;
    }
    f.frame.surfaceColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    // A post-process brightens the plane, dims part of it, and lights
    // a narrow region of sky. Untouched material retains the final image.
    for(unsigned y=100;y<201;++y) for(unsigned x=30;x<445;++x)
        f.rgb[y*W+x]=x<270 ? 0xffcccccc : 0xff555555;
    for(unsigned y=23;y<52;++y) for(unsigned x=232;x<246;++x)
        f.rgb[y*W+x]=0xffeeeeee;
    f.upload();
    auto coverage=f.input(DXGI_FORMAT_R32_FLOAT,cover.data());
    expect(f.lit.separate(f.ctx.Get(),f.frame,coverage.Get(),1,-.08f) && f.frame.displayCurve,
           "Missing post response");
    std::vector<float> depth(W*H,.08f/6);
    std::fill_n(depth.begin(),85*W,0.f);
    auto checkLevel=[](uint32_t pixel,int expected) {
        for(unsigned shift:{0u,8u,16u}) if(std::abs(int((pixel>>shift)&255)-expected)>3) return false;
        return (pixel>>24)==255;
    };
    auto render=[&](float x) {return f.render(pose(x),depth,true,true,W,H,false,false,nullptr,false,nullptr,false,true);};
    const auto centre=render(0);
    expect(checkLevel(centre.at(214),204) && checkLevel(centre.at(302),85),
           "Display operation missing, duplicated or applied before the layer");
    expect(checkLevel(centre.at(80),204) && checkLevel(centre.at(390),85),
           "Finished opaque colour changed twice");
    for(float x:{-.12f,.12f}) {
        const auto eye=render(x);
        expect(checkLevel(eye.at(239,38),238) && checkLevel(eye.at(249,38),128),
               "Eye translation moved a sky response");
    }
    std::fill(depth.begin(),depth.end(),.08f);
    auto hidden=render(0);
    expect(hidden.at(239,38)==cyan && hidden.at(215)==cyan,"Display effect crossed an occluder");
    // A constant display change over clear sky must continue into
    // the wider eye and the derived sky bands with no horizontal step.
    f.frame=saved;
    f.frame.info.camera={};
    f.frame.info.camera.front[2]=f.frame.info.camera.up[1]=1;
    f.frame.info.sequence=1;f.frame.info.capturedMs=51000;
    std::fill(f.depth.begin(),f.depth.end(),1.f);
    std::fill(f.rgb.begin(),f.rgb.end(),gray);
    f.frame.opaqueColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    f.frame.surfaceColor=f.frame.opaqueColor;
    std::fill(f.rgb.begin(),f.rgb.end(),0xffc0c0c0u);
    f.upload();
    expect(f.lit.separate(f.ctx.Get(),f.frame),"Clear sky separation failed");
    std::fill(depth.begin(),depth.end(),0.f);
    auto wide=pose();wide.up=.9f;
    auto sky=f.render(wide,depth,true,true,W,H,false,true,nullptr,false,nullptr,false,true);
    for(UINT y=48;y<80;++y)
        expect(checkLevel(sky.at(250,y),192),"Display lighting ended at the desktop sky edge");
    f.frame=saved;
    std::puts("PASS: final colour, stereo sky rays, depth rejection and single application.");
}
// In the original camera the pane and its background share a pixel. In
// stereo they move apart. Native coverage reserves the pane for the late
// renderer. Omitting that draw here exposes exactly what is left behind.
void displayOwnership(Fixture& f) {
    const auto saved=f.frame;
    constexpr uint32_t warm=0xff604020, cool=0xff806048, glow=0xffe0a0b0;
    auto grade=[](uint32_t c) {
        // Channel coupling and a black offset, as in the in-game grade.
        const int r=c&255,g=(c>>8)&255,b=(c>>16)&255;
        return 0xff000000u | ((r*4+g)/5+13) | (((g*4+b)/5+7)<<8) | (((b*4+r)/5+18)<<16);
    };
    auto closeColor=[](uint32_t p,uint32_t q,int tol) {
        for(int s:{0,8,16}) if(std::abs(int((p>>s)&255)-int((q>>s)&255))>tol) return false;
        return true;
    };
    std::vector<float> depth(W*H,.08f/12), pane(W*H,1);
    std::fill(f.depth.begin(),f.depth.end(),.12f);
    for(unsigned y=0;y<H;++y) for(unsigned x=0;x<W;++x) {
        unsigned i=y*W+x;
        if(y<112) {f.depth[i]=1;depth[i]=0;}
        // Independent material samples away from the measured strip.
        f.rgb[i]=x<180 || x>=320 ?
            0xff000000u | ((x*17)%190) | (((y*7)%210)<<8) | (((x+13*y)%210)<<16) :
            (y<112 ? cool:warm);
    }
    f.frame.opaqueColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    for(unsigned y=30;y<250;++y) for(unsigned x=246;x<255;++x) {
        const auto i=y*W+x;
        f.rgb[i]=glow;pane[i]=.96f;
    }
    f.frame.surfaceColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    for(auto& c:f.rgb) c=grade(c);
    f.upload();
    const auto input=f.frame;
    auto z=f.input(DXGI_FORMAT_R32_FLOAT,pane.data());
    for(bool native:{true,false}) {
        f.frame=input;
        expect(f.lit.separate(f.ctx.Get(),f.frame,z.Get(),1,-.08f,native?z.Get():nullptr),"Lost pane");
        for(float x:{-.24f,.24f}) {
            const auto img=f.render(pose(x),depth,true,true,W,H,false,false,nullptr,false,nullptr,false,true);
            const int sign=x>0?1:-1;
            for(int y:{60,150}) {
                const auto background=grade(y==60?cool:warm);
                const auto oldPos=250-(y==60?0:5*sign);
                expect(closeColor(img.at(oldPos,y),background,2),"A foreground display operation printed on the sky or wall");
                expect(closeColor(img.at(oldPos-13,y),background,2),"Clean background changed with head translation");
                expect(closeColor(img.at(250-30*sign,y),native?background:grade(glow),2),
                       "Unresolved display response lost its true depth or native response doubled");
            }
        }
    }
    f.frame=saved;
    std::puts("PASS: native and fallback glass under a cross-channel grade leave no response on the wall or sky.");
}
#include "EyeBloomTests.inl"
#include "OpticalEdgeTests.inl"
#include "Photometry.inl"
// A two metre spark blooms onto an otherwise unchanged twelve metre
// wall. Its core will be drawn by the native renderer, omitted here to
// expose the wall. In the old path only the ring moved with the wall.
void haloOwnership(Fixture& f) {
    const auto saved=f.frame;
    constexpr uint32_t wall=0xff505050u,haze=0xff787878u;
    std::vector<float> eye(W*H,.08f/12),coverage(W*H,1);
    std::fill(f.depth.begin(),f.depth.end(),.12f);
    std::fill(f.rgb.begin(),f.rgb.end(),wall);
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) if(x<120 || x>=380) {
        const uint32_t light=(x*31+y*7)%220;
        f.rgb[y*W+x]=0xff000000u|light*0x010101u;
    }
    f.frame.opaqueColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    for(UINT y=64;y<248;++y) for(UINT x=240;x<256;++x) {
        unsigned i=y*W+x;
        f.rgb[i]=y>=213 ? 0xff121212u:0xfff0f0f0u;
        coverage[i]=y<110 && x%2==0 ? .99f:.96f; // two unrelated depths above
    }
    f.frame.surfaceColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    for(UINT y=68;y<244;++y) for(UINT x=256;x<264;++x) {
        f.rgb[y*W+x]=(y>=157 && y<181) ? 0xff585858u:haze;
        f.rgb[y*W+x+64]=haze; // equally bright, no measured origin
        f.rgb[y*W+x-24]=0xff363636u; // unrelated darkening
    }
    f.upload();
    const auto source=f.frame;
    auto z=f.input(DXGI_FORMAT_R32_FLOAT,coverage.data());
    auto render=[&](float x) {return f.render(pose(x),eye,true,true,W,H,false,false,nullptr,false,nullptr,false,true);};
    auto level=[](uint32_t pixel,int expected) {
        for(unsigned s:{0u,8u,16u}) if(std::abs(int(pixel>>s&255)-expected)>3) return false;
        return true;
    };
    expect(f.lit.separate(f.ctx.Get(),f.frame,z.Get(),1,-.08f,z.Get()),"Halo measurement failed");
    expect(level(render(0).at(258),120),"Additive halo did not reconstruct the original ray");
    for(float x:{-.24f,.24f}) {
        int sign=x>0?1:-1;
        auto view=render(x);
        expect(level(view.at(258-5*sign),80),"Halo still rides on the distant wall");
        expect(level(view.at(258-5*sign,169),80),"Faint spread retained a hollow outline");
        expect(level(view.at(258-30*sign,169),x>0?66:88),"Faint spread disappeared from the eye");
        // In the right eye the halo lands on the darker stripe: add only
        // its light (sRGB 120 minus 80 in linear space) to sRGB 54.
        expect(level(view.at(258-30*sign),x>0?106:120),"Halo no longer follows the emitter");
        expect(level(view.at(322-5*sign),120) && level(view.at(239-5*sign),54),"Unrelated light or shadow moved");
        expect(level(view.at(258-5*sign,80),120) && level(view.at(258-5*sign,230),120),
               "Ambiguous depth or dark material seeded a halo");
    }
    std::fill(eye.begin(),eye.end(),.08f);
    expect(render(0).at(258)==cyan,"Light behind a nearer receiver leaked through");
    std::fill(eye.begin(),eye.end(),.08f/12);
    f.frame=source;
    std::fill(coverage.begin(),coverage.end(),1.f);
    auto empty=f.input(DXGI_FORMAT_R32_FLOAT,coverage.data());
    expect(f.lit.separate(f.ctx.Get(),f.frame,z.Get(),1,-.08f,empty.Get()),"Lost fallback layer");
    expect(level(render(.24f).at(253),120),"A preceding frame or unverified emitter moved the wall");
    f.frame=saved;
    std::puts("PASS: optical spread follows a coherent emitter, preserving native cores, shadows and occlusion.");
}
// The fitted final response must remain invertible. A strong tone curve
// therefore also leaves part of its response in the lit receiver. Crossing
// the footprint of a pane must never toggle that part of the exposure.
void exposureOwnership(Fixture& f) {
    const auto saved=f.frame;
    constexpr uint32_t night=0xff40170du, wall=0xff25402fu, spark=0xff693d34u;
    auto grade=[](uint32_t c) {
        uint32_t out=0xff000000u;
        for(unsigned shift:{0u,8u,16u}) {
            const unsigned v=(c>>shift)&255u;
            out|=std::min(255u,2*v)<<shift;
        }
        return out;
    };
    std::vector<float> eye(W*H,.08f/12), cover(W*H,1.f);
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        auto i=y*W+x;
        f.depth[i]=y<112?1.f:.12f;
        if(y<112) eye[i]=0;
        f.rgb[i]=x<155 || x>=340 ? 0xff000000u|(x*7%114)|((y*9%118)<<8)|(((x*5+y*3)%110)<<16)
                                : y<112 ? night : wall;
    }
    f.frame.opaqueColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    for(UINT y=25;y<250;++y) for(UINT x=246;x<255;++x) {
        f.rgb[y*W+x]=spark;
        cover[y*W+x]=.96f;
    }
    f.frame.surfaceColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    for(auto& v:f.rgb) v=grade(v);
    f.upload();
    const auto input=f.frame;
    const auto z=f.input(DXGI_FORMAT_R32_FLOAT,cover.data());
    int worst=0;
    auto error=[&](uint32_t p,uint32_t q){
        for(int s:{0,8,16})
            worst=std::max(worst,std::abs(int(p>>s&255)-int(q>>s&255)));
    };
    for(int native:{0,1,2}) {
        f.frame=input;
        expect(f.lit.separate(f.ctx.Get(),f.frame,native==2?nullptr:z.Get(),1,-.08f,
                              native==1?z.Get():nullptr),"Exposure separation");
        for(int sign:{-1,1}) {
            const auto img=f.render(pose(sign*.24f),eye,true,true,W,H,false,false,nullptr,false,nullptr,false,true);
            for(int y:{60,150}) {
                if(native==2 && y==150) continue; // no depth witness on this solid
                const auto bg=grade(y==60?night:wall);
                const int original=250-(y==60?0:sign*5);
                error(img.at(original,y),bg);
                error(img.at(original+sign*14,y),bg);
                error(img.at(250-sign*30,y),native?bg:grade(spark));
            }
        }
    }
    f.frame=saved;
    std::printf("Exposure separation: max error %d/255.\n",worst);
    expect(worst<=3,"Brightness changed at the old footprint of a native, moved or unplaced layer");
}
void mountedGlass(Fixture& f) {
    const auto saved=f.frame;
    std::fill(f.depth.begin(),f.depth.end(),.12f);
    std::fill(f.rgb.begin(),f.rgb.end(),gray);
    f.frame.opaqueColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    std::fill(f.rgb.begin(),f.rgb.end(),green);
    f.upload();
    f.frame.surfaceColor=f.frame.world;
    const auto sources=f.frame;
    std::vector<float> depth(W*H,.08f/12),raw(W*H);
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        const float metres=x<160 ? 11.996f : x<320 ? 12.f : 12.04f;
        raw[y*W+x]=1-.3f/metres;
    }
    const auto z=f.input(DXGI_FORMAT_R32_FLOAT,raw.data());
    for(bool native:{false,true}) {
        f.frame=sources;
        expect(f.lit.separate(f.ctx.Get(),f.frame,z.Get(),1,-.3f,native?z.Get():nullptr),"Layer attachment failed");
        auto im=f.render(pose(),depth,true,true,W,H,false,false,nullptr,false,nullptr,false,true);
        expect(im.at(75)==(native?gray:green) && im.at(225)==(native?gray:green),
               "Near-coplanar native glass was also left on the receiver or a decal was lost");
        expect(im.at(400)==green,"An occluded pane erased colour from the wall in front");
    }
    // A ring painted on the wall during the transparent pass must survive a
    // native particle in front of it, without the particle's own colour.
    {
        std::vector<uint32_t> painted(W*H,gray);
        for(UINT y=0;y<H;++y) for(UINT x=60;x<90;++x) painted[y*W+x]=blue;
        f.frame=sources;
        f.frame.markBefore[0]=sources.opaqueColor;
        f.frame.markAfter[0]=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,painted.data());
        f.frame.marks=1;
        expect(f.lit.separate(f.ctx.Get(),f.frame,z.Get(),1,-.3f,z.Get()),"Ground mark separation failed");
        for(float x:{-.03f,.03f}) {
            const auto im=f.render(pose(x),depth,true,true,W,H,false,false,nullptr,false,nullptr,false,true);
            expect(im.at(75)==blue && im.at(130)==gray,"A mark on the ground vanished behind a particle, or spread");
        }
        // A second and third field can overwrite parts of the first.
        // Source images include the lower layers. Only the signed change
        // of each layer belongs on the wall. Keep the ring after they end.
        const auto ring=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,painted.data());
        for(UINT y=0;y<H;++y) for(UINT x=80;x<115;++x) painted[y*W+x]=red;
        const auto field=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,painted.data());
        for(UINT y=0;y<H;++y) for(UINT x=95;x<105;++x) painted[y*W+x]=yellow;
        const auto slam=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,painted.data());
        for(unsigned runs : {3u,2u,1u,0u}) {
            f.frame=sources;
            f.frame.markBefore={sources.opaqueColor,ring,field};
            f.frame.markAfter={ring,field,slam};
            f.frame.marks=runs;
            expect(f.lit.separate(f.ctx.Get(),f.frame,z.Get(),1,-.3f,z.Get()),"Overlapping fields");
            for(float x:{-.03f,.03f}) {
                const auto im=f.render(pose(x),depth,true,true,W,H,false,false,nullptr,false,nullptr,false,true);
                expect(im.at(70)==(runs ? blue : gray) && im.at(85)==(runs>=2 ? red : runs ? blue : gray) &&
                       im.at(100)==(runs==3 ? yellow : runs>=2 ? red : gray) && im.at(130)==gray,
                       "Overlapping ground marks leaked between layers, eyes or scene updates");
            }
        }
        // A rig can switch the marks off to show what they add in the game:
        // then the ring goes with the particle over it, as before.
        expect(LiveSwitch::set("ground-marks",false),"Ground marks have no switch");
        f.frame=sources;
        f.frame.markBefore[0]=sources.opaqueColor;
        f.frame.markAfter[0]=ring;
        f.frame.marks=1;
        expect(f.lit.separate(f.ctx.Get(),f.frame,z.Get(),1,-.3f,z.Get()),"Separation without marks failed");
        expect(f.render(pose(),depth,true,true,W,H,false,false,nullptr,false,nullptr,false,true).at(75)==gray,
               "Switched off, a mark still reached the eyes");
        LiveSwitch::set("ground-marks",true);
    }
    // A scene reader sits in front of the exported opaque depth. A
    // different reader behind the wall cannot erase the true wall decal.
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x)
        raw[y*W+x]=x<160?.08f/4:x<320?.08f/13:0;
    auto readers=f.input(DXGI_FORMAT_R32_FLOAT,raw.data());
    f.frame=sources;
    expect(f.lit.separate(f.ctx.Get(),f.frame,nullptr,0,0,nullptr,readers.Get()),"Reader attachment");
    auto sample=f.render(pose(),depth,true,true,W,H,false,false,nullptr,false,nullptr,false,true);
    expect(sample.at(75)==gray && sample.at(225)==green && sample.at(400)==green,
           "Scene reader duplicated onto the receiver, or removed an unrelated decal");
    // Reuse the allocated depth witness. Frame B must never see frame A.
    for(float value:{.08f/4,0.f}) {
        f.frame=sources;
        auto* witness=f.lit.measureReaders(f.ctx.Get(),f.frame.info,[&](auto* ds,const Eye& lens){
            expect(lens.right==f.frame.info.lens.tanX && lens.down==-f.frame.info.lens.tanY &&
                   !lens.position[0] && lens.orientation[3]==1,"wrong witness lens");
            if(value>0) f.ctx->ClearDepthStencilView(ds,D3D11_CLEAR_DEPTH,value,0);
        });
        expect(witness && f.lit.separate(f.ctx.Get(),f.frame,nullptr,0,0,nullptr,witness),"Reader measurement");
        for(float x:{-.22f,.22f}) {
            auto moved=f.render(pose(x),depth,true,true,W,H,false,false,nullptr,false,nullptr,false,true);
            expect(moved.at(250)==(value?gray:green),"Stale or moving screen-reader projection");
        }
        ComPtr<ID3D11ShaderResourceView> leaked;
        f.ctx->CSGetShaderResources(20,1,&leaked);
        expect(!leaked,"Source depth witness retained a CS slot");
    }
    f.frame=saved;
    std::puts("PASS: native pane and scene reader own foreground once. Hidden glass, decaling and re-use preserved.");
}
void silhouetteDisplay(Fixture& f) {
    const auto saved=f.frame;
    // The outer line falls on a 12 m wall in desktop depth. Only the
    // selected 2 m panel has a matching interior highlight. The other
    // edge gets a colour change on the wall that belongs to the wall.
    for(uint32_t colour:{0xff48c040u,0xff3050d0u,0xff68c088u}) {
        const bool cool=colour==0xff68c088u;
        f.frame=saved;
        std::fill(f.depth.begin(),f.depth.end(),.12f);
        std::fill(f.rgb.begin(),f.rgb.end(),gray);
        for(UINT y=70;y<230;++y) for(UINT x=180;x<210;++x) {
            f.depth[y*W+x]=.02f;
            f.rgb[y*W+x]=0xff303030u;
        }
        // A second piece of the foreground blocks every straight sample
        // two texels past the line. The far surface is still visible
        // between the pieces and beyond the thin obstruction.
        if(cool) for(UINT y=105;y<115;++y) f.depth[y*W+212]=.02f;
        f.frame.opaqueColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
        f.frame.surfaceColor=f.frame.opaqueColor;
        // The same night grade adds more blue to the wall than to the
        // highlighted object. A plain edge gets only the ambient grade.
        if(cool) std::fill(f.rgb.begin(),f.rgb.end(),0xff948f8cu);
        for(UINT y=70;y<230;++y) {
            for(UINT x=180;x<210;++x) {
                if(y<160) f.rgb[y*W+x]=cool?0xff40494au:0xff535353u;
                else if(cool) f.rgb[y*W+x]=0xff443f3cu;
            }
            f.rgb[y*W+210]=colour;
        }
        f.upload();
        expect(f.lit.separate(f.ctx.Get(),f.frame),"Could not separate an exterior contour");
        std::vector<float> depth(W*H,.08f/12);
        // A newly exposed wall still has its own material. Clear the
        // nearer occluder case with the fixture's normal cyan marker.
        std::vector<uint32_t> wall(W*H,gray);
        auto view=[&](float x){return f.render(pose(x),depth,true,true,W,H,false,false,nullptr,false,nullptr,
                                              false,true,false,true,2,false,depth[0]==.08f?nullptr:wall.data());};
        auto nearColour=[&](uint32_t pixel) {
            for(unsigned shift:{0u,8u,16u})
                if(std::abs(int((pixel>>shift)&255)-int((colour>>shift)&255))>3) return false;
            return true;
        };
        for(int sign:{-1,1}) {
            // 96 mm at 250 px focal length moves the wall by two
            // pixels and the nearer edge by twelve pixels.
            auto eye=view(sign*.096f);
            int nearX=210-sign*12,farX=210-sign*2;
            expect(nearColour(eye.at(nearX,110)) && !nearColour(eye.at(farX,110)),
                   "Exterior contour did not travel at the highlighted surface depth");
            expect(!nearColour(eye.at(nearX,185)) && nearColour(eye.at(farX,185)),
                   "Moved a background change without an interior highlight");
        }
        std::fill(depth.begin(),depth.end(),.08f);
        expect(view(-.096f).at(222,110)==cyan,"A selection contour crossed an occluder");
    }
    f.frame=saved;
    std::puts("PASS: exterior contour parallax, cool grading, control edge and nearer occluder.");
}
void translucentRim(Fixture& f) {
    const auto saved=f.frame;
    std::vector<float> eye(W*H,.08f/12);
    std::fill(f.depth.begin(),f.depth.end(),.12f);
    std::fill(f.rgb.begin(),f.rgb.end(),gray);
    for(UINT y=80;y<200;++y) for(UINT x=180;x<210;++x) {
        f.depth[y*W+x]=.02f;
        f.rgb[y*W+x]=blue;
    }
    f.frame.opaqueColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    for(UINT y=90;y<190;++y) for(UINT x=210;x<222;++x) f.rgb[y*W+x]=0xffbf4040u;
    f.upload();
    f.frame.surfaceColor=f.frame.world;
    std::vector<float> coverage(W*H,1);
    for(UINT y=90;y<190;++y) for(UINT x=210;x<222;++x) coverage[y*W+x]=.96f;
    auto z=f.input(DXGI_FORMAT_R32_FLOAT,coverage.data());
    expect(f.lit.separate(f.ctx.Get(),f.frame,z.Get(),1,-.08f),"Could not separate translucent rim");
    auto view=[&](float x){return f.render(pose(x),eye,true,true,W,H,false,false,nullptr,false,nullptr,false,true);};
    const auto l=view(-.08f),r=view(.08f);
    expect((l.at(225)&255)<74 && (r.at(205)&255)<74,"Near transparency did not move in stereo");
    expect(l.at(216)==gray && r.at(216)==gray,"Near transparency printed onto background");
    std::fill(eye.begin(),eye.end(),.08f);
    expect(view(-.08f).at(225)==cyan,"Near transparency crossed a closer opaque surface");
    f.frame=saved;
    std::puts("PASS: close translucent rim moves in stereo without staining distant terrain.");
}
void clearGlassSky(Fixture& f) {
    const auto saved=f.frame;
    auto& v=f.frame.info;
    v.camera={};v.camera.front[2]=v.camera.up[1]=1;
    v.sequence=1;v.capturedMs=71000;
    std::fill(f.depth.begin(),f.depth.end(),1.f);
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    for(UINT y=20;y<80;++y) for(UINT x=50;x<155;++x) f.rgb[y*W+x]=gray;
    for(UINT y=20;y<80;++y) for(UINT x=80;x<90;++x) f.depth[y*W+x]=.1f;
    f.frame.opaqueColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    for(UINT y=20;y<80;++y) for(UINT x=60;x<178;++x) f.rgb[y*W+x]=green;
    f.upload();
    f.frame.surfaceColor=f.frame.world;
    expect(f.lit.separate(f.ctx.Get(),f.frame),"Could not isolate sky");
    std::vector<float> eye(W*H,0);
    for(UINT y=20;y<80;++y) for(UINT x=80;x<90;++x) eye[y*W+x]=.08f/10;
    auto view=[&](float x){return f.render(pose(x),eye,true,true,W,H,false,true,nullptr,false,nullptr,false,true);};
    const auto l=view(-.03f),r=view(.03f);
    for(auto* image:{&l,&r}) {
        expect(image->at(70,50)==gray && image->at(165,50)==blue,"Glass baked into the sky or erased a cloud");
        expect(image->at(85,50)==green,"Lost actual foreground lattice");
    }
    ++v.sequence;v.capturedMs+=100;
    std::fill(f.depth.begin(),f.depth.end(),.2f);
    std::fill(f.rgb.begin(),f.rgb.end(),red);
    f.upload();
    // Rotate the source 90 degrees right and the eye 90 degrees left.
    // Both probes are now outside the new desktop field of view.
    v.camera.front[2]=0;v.camera.front[0]=1;
    auto back=pose();
    back.orientation[1]=.70710678f;back.orientation[3]=.70710678f;
    const auto remembered=f.render(back,eye,true,true,W,H,false,true,nullptr,false,nullptr,false,true);
    if(remembered.at(70,50)!=gray || remembered.at(165,50)!=blue)
        std::fprintf(stderr,"Cached cloud %08X and clear sky %08X.\n",remembered.at(70,50),remembered.at(165,50));
    // The cloud lies within ten degrees of the border of the remembered piece,
    // where its detail begins to fade into the sky around it.
    int cloudOff=0;
    for(int c:{0,8,16}) cloudOff=std::max(cloudOff,std::abs(int(remembered.at(70,50)>>c&255)-int(gray>>c&255)));
    expect(cloudOff<=8 && remembered.at(165,50)==blue,"Glass persisted in the sky cube");
    f.frame=saved;
    std::puts("PASS: foreground lattice stays in both eyes without a duplicate in direct or retained sky.");
}
// Simulate the same physical scene in three different game scales.
// The emitter and ring must agree pixel for pixel in each eye, including
// when depth comes from a tilted control instead of a world surface.
void pointerScale(Fixture& f) {
    auto mouse=f.frame;
    auto& m=mouse.info;
    const auto skill=HudPlacement::fit(16.f/9,100,HudPlacement::defaultDrop);
    constexpr auto fmt=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    const float clear[]{0,0,1,1};
    const auto image=f.texture(W,H,fmt,D3D11_BIND_RENDER_TARGET);
    const auto staging=f.texture(W,H,fmt,0);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(image.Get(),nullptr,&target),"Pointer scale target");
    unsigned cases=0;
    for(float side:{-.032f,.032f})for(float depth:{0.f,1.f,2.f,12.f,28.f})
        for(float u:{.32f,.5f,.69f}) {
        Image expected{};
        for(float scale:{1.f,.5f,2.f}) {
            const float offset=side/scale;
            auto eye=pose(offset);
            eye.left+=side<0?-.15f:.15f;
            eye.right+=side<0?-.15f:.15f;
            m.cursorX=u;
            m.cursorY=depth?.43f:HudPlacement::skillCenter;
            m.camera.position[0]=.08f/scale;
            if(depth){
                std::vector<float> scene(W*H,depth/(scale*m.zFar));
                mouse.depth=f.input(DXGI_FORMAT_R32_FLOAT,scene.data());
            } else {
                const float angle=.5f*std::atan2(skill.point(.5f,HudPlacement::skillCenter).y,skill.point(.5f,HudPlacement::skillCenter).z);
                eye.orientation[0]=std::sin(angle);
                eye.orientation[3]=std::cos(angle);
                mouse.depth.Reset();
            }
            f.ctx->ClearRenderTargetView(target.Get(),clear);
            expect(f.lit.pointer(f.ctx.Get(),target.Get(),W,H,eye,f.frame.info.camera,
                                 mouse,offset,depth?nullptr:&skill,scale),"Lost scaled beam");
            auto view=f.readback(image.Get(),staging.Get(),W,H);
            if(scale==1) {
                expected=std::move(view);
                auto ink=[&](float x,float y) {
                    for(int j=-1;j<=1;++j)for(int i=-1;i<=1;++i)
                        if(expected.at(UINT(int(x)+i),UINT(int(y)+j))!=blue)return true;
                    return false;
                };
                const float cx=-eye.left*250,cy=eye.up*250;
                expect(ink(cx-250*side/.76f,cy+250*.34f/.76f),"Missing emitter apex");
                const auto panel=skill.point(u,HudPlacement::skillCenter);
                const auto center=skill.point(.5f,HudPlacement::skillCenter);
                const float a=std::atan2(center.y,center.z);
                const float z=panel.y*std::sin(a)+panel.z*std::cos(a);
                const float y=panel.y*std::cos(a)-panel.z*std::sin(a);
                const float x=depth ? 2*u-1+(.08f-side)/depth : (panel.x-side)/z;
                expect(ink(cx+250*x,depth?H*m.cursorY:cy-250*y/z),"Missing beam contact");
            } else {
                expect(view.rgb==expected.rgb,"Changing world scale displaced a physical pointer");
                ++cases;
            }
        }
    }
    std::printf("PASS: %u per-eye world and panel emitter comparisons across 0.5x, 1x and 2x.\n",cases);
}

void visibleLens(Fixture& f) {
    struct Corner {float x,y;};
    const Corner corners[]{{-.94f,-.18f},{-.3f,-.564f},{.3f,-.564f},{.94f,-.18f},
                           {.94f,.18f},{.3f,.564f},{-.3f,.564f},{-.94f,.18f}};
    constexpr uint32_t tris[]{0,1,2,0,2,3,0,3,4,0,4,5,0,5,6,0,6,7};
    const auto area=LensBands::project(corners,8,tris,18,-1,1,-.6f,.6f);
    expect(area.active(),"No conservative lens cover");
    f.upload();
    const std::vector<float> depth(W*H,.01f);
    const auto full=f.render(pose(),depth);
    for(unsigned i=0;i<2;i++){
        expect(f.lit.selectCover(i,&area)<.94f,"Missing lens shader");
        const auto cut=f.render(pose(),depth);
        unsigned skipped=0,tested=0;
        for(unsigned y=0;y<H;y++)for(unsigned x=0;x<W;x++){
            const float u=std::abs(2*(x+.5f)/W-1),v=std::abs(2*(y+.5f)/H-1);
            if(u<=.94f && v<=.94f && u+v<=1.24f) {
                expect(full.at(x,y)==blue && full.at(x,y)==cut.at(x,y),"Cut a visible pixel");
                ++tested;
            } else skipped+=cut.at(x,y)!=full.at(x,y);
        }
        std::printf("Optical cover eye %u. Verified %u content pixels, skipped %u hidden.\n",i,tested,skipped);
        expect(tested>90000 && skipped>15000,"Missing savings or missing visible lens");
        expect(f.lit.selectCover(i,nullptr)==1 && f.render(pose(),depth).rgb==full.rgb,"Eye cover stuck");
    }
}
// Every masked pass on a detailed scene. Inside the lens each pixel must
// be the one the full pass draws. Outside, the final picture is black.
void lensPasses(Fixture& f) {
    struct Corner {float x,y;};
    Corner ring[24];
    std::vector<uint32_t> tris;
    for(unsigned i=0;i<24;++i) {
        const float a=6.2831853f*i/24;
        ring[i]={.98f*std::cos(a),.6f*.98f*std::sin(a)};
        if(i>1) tris.insert(tris.end(),{0u,i-1,i});
    }
    const auto area=LensBands::project(ring,24,tris.data(),unsigned(tris.size()),-1,1,-.6f,.6f);
    expect(area.active(),"No lens cover");
    const auto visible=[](unsigned x,unsigned y,unsigned w,unsigned h) {
        // The polygon itself, a little inside the circle.
        const float u=(2*(x+.5f)/w-1)/.98f,v=(2*(y+.5f)/h-1)/.98f;
        return u*u+v*v<std::pow(std::cos(3.1415927f/24),2.f);
    };
    unsigned seed=7;
    const auto random=[&]{seed=seed*1664525u+1013904223u;return seed>>8;};
    // Blocks of colour at several depths, with holes in the eye's own
    // geometry that only recovery can fill.
    std::vector<float> native(W*H);
    for(UINT y=0;y<H;y+=10) for(UINT x=0;x<W;x+=10) {
        const uint32_t ink=0xff000000|(random()&0xffffff);
        const float metres=float(3+random()%20);
        const bool hole=random()%4==0;
        for(UINT j=y;j<std::min(H,y+10);++j) for(UINT i=x;i<std::min(W,x+10);++i) {
            f.rgb[j*W+i]=ink;
            f.depth[j*W+i]=metres/100;
            native[j*W+i]=hole?0:.08f/metres;
        }
    }
    f.upload();
    unsigned tested=0,filled=0;
    for(unsigned i=0;i<2;++i) for(bool soften:{false,true}) {
        const auto eye=pose(i?.032f:-.032f);
        const auto draw=[&]{return f.render(eye,native,true,true,W,H,true,soften,nullptr,false,nullptr,false,false,true,true,i);};
        f.lit.selectCover(i,nullptr);
        const auto full=draw();
        const auto bare=f.render(eye,native,false,true,W,H,true,soften);
        expect(f.lit.selectCover(i,&area)<1,"Cover not used");
        const auto cut=draw();
        unsigned wrong=0;
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) if(visible(x,y,W,H)) {
            wrong+=full.at(x,y)!=cut.at(x,y);
            filled+=full.at(x,y)!=bare.at(x,y);
            ++tested;
        }
        if(wrong) std::printf("Eye %u, soft %d: %u pixels differ.\n",i,soften,wrong);
        expect(!wrong,"Masked recovery or lighting changed a visible pixel");
    }
    expect(filled>5000,"The scene has nothing to recover");
    // A world picture smaller than the headset image and one of equal size.
    constexpr auto format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    const UINT n=480;
    for(UINT size:{320u,480u}) {
        std::vector<uint32_t> noise(size_t(size)*size),old(size_t(n)*n,0xffff00ff);
        for(auto& c:noise) c=0xff000000|(random()&0xffffff);
        const auto image=f.input(format,noise.data(),size,size);
        const auto resolve=[&](const LensBands* mask) {
            f.lit.selectCover(0,mask);
            auto output=f.texture(n,n,format,D3D11_BIND_RENDER_TARGET,old.data());
            auto staging=f.texture(n,n,format,0);
            ComPtr<ID3D11RenderTargetView> target;
            check(f.device->CreateRenderTargetView(output.Get(),nullptr,&target),"Resolve output");
            f.lit.resolveWorld(f.ctx.Get(),target.Get(),n,n,image.Get(),size,size,nullptr);
            return f.readback(output.Get(),staging.Get(),n,n);
        };
        const auto full=resolve(nullptr),cut=resolve(&area);
        unsigned skipped=0;
        for(UINT y=0;y<n;++y) for(UINT x=0;x<n;++x) {
            if(visible(x,y,n,n)) expect(full.at(x,y)==cut.at(x,y),"Masked resolve changed a visible pixel");
            else if(cut.at(x,y)!=full.at(x,y)) {
                expect(cut.at(x,y)==0xff000000,"An older picture is left outside the lens");
                ++skipped;
            }
        }
        expect(skipped>n*n/20,"Resolve did not use the cover");
    }
    f.lit.selectCover(0,nullptr);
    std::printf("PASS: recovery, lighting and resolve inside the lens, %u pixels identical, %u recovered.\n",tested,filled);
}
// Test the actual transfer at each side of the curve, independently of
// lighting and the shape of the sky. In particular, interpolation must not
// disappear when the display or input can represent fractions of a code.
void displayCodes(Fixture& f) {
    constexpr UINT n=256;
    auto decode=[](double c){return c<=.04045 ? c/12.92 : std::pow((c+.055)/1.055,2.4);};
    auto encode=[](double c){return c<=.0031308 ? c*12.92 : 1.055*std::pow(c,1/2.4)-.055;};
    float table[28]{};
    table[24]=table[25]=table[26]=.39f/255.f;
    auto curve=f.input(DXGI_FORMAT_R32G32B32A32_FLOAT,table,7,1);
    const auto floating=DXGI_FORMAT_R32G32B32A32_FLOAT;
    auto resolve=[&](ID3D11ShaderResourceView* input,UINT count,DXGI_FORMAT fmt,UINT output) {
        auto image=f.texture(output,1,fmt,D3D11_BIND_RENDER_TARGET);
        ComPtr<ID3D11RenderTargetView> rt;
        check(f.device->CreateRenderTargetView(image.Get(),nullptr,&rt),"Code output");
        // The resolve owns RGB only. Give alpha a known value to keep.
        constexpr float clear[]{0.f,1.f,1.f,64.f/255.f};
        f.ctx->ClearRenderTargetView(rt.Get(),clear);
        f.lit.resolveWorld(f.ctx.Get(),rt.Get(),output,1,input,count,1,curve.Get());
        return image;
    };
    auto redCodes=[&](ID3D11ShaderResourceView* input,UINT count,UINT w) {
        auto image=resolve(input,count,floating,w);
        auto staging=f.texture(w,1,floating,0);
        f.ctx->CopyResource(staging.Get(),image.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        check(f.ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m),"Display sample");
        std::vector<double> result(w);
        for(UINT i=0;i<w;++i)
            result[i]=255*encode(static_cast<const float*>(m.pData)[4*i]);
        f.ctx->Unmap(staging.Get(),0);
        return result;
    };
    std::vector<uint32_t> ramp;
    for(UINT i=0;i<n;++i) ramp.push_back(0xff000000u|i*0x010101u);
    for(auto fmt:{DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB}) {
        auto input=f.input(fmt,ramp.data(),n,1);
        auto linear=redCodes(input.Get(),n,n);
        double worst=0;
        for(UINT i=0;i<n-1;++i) worst=std::max(worst,std::abs(linear[i]-(i+.39)));
        std::printf("sRGB format %u, maximum code error before final rounding %.5f.\n",unsigned(fmt),worst);
        expect(worst<.01,"sRGB codes did not reach the fitted curve intact");
        auto image=resolve(input.Get(),n,fmt,n);
        auto read=f.texture(n,1,fmt,0);
        const auto finished=f.readback(image.Get(),read.Get(),n,1);
        for(UINT i=0;i<n;++i) {
            expect((finished.rgb[i]>>24)==64,"Display response overwrote target alpha");
            expect((finished.rgb[i]&0xffffff)==(ramp[i]&0xffffff),"A fractional change toggled an 8-bit display step");
        }
        const uint32_t pair[]{ramp[110],ramp[111]};
        auto line=f.input(fmt,pair,2,1);
        const auto scaled=redCodes(line.Get(),2,3);
        expect(scaled[1]>scaled[0]+.15 && scaled[1]<scaled[2]-.15,"The resampled image lost a fractional colour");
    }
    const float noon=float(decode(152.44/255.));
    float fine[]{noon,noon,noon,1};
    auto source=f.input(floating,fine,1,1);
    const auto where=redCodes(source.Get(),1,1)[0];
    expect(std::abs(where-152.83)<.01,"Float colour was rounded in the display response");
}

void worldResolve(Fixture& f) {
    WorldSurface scratch;
    const auto format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    const EyeSizePair sizes{{{1214,1214},{1214,1214}}};
    const UINT n=1821;
    auto output=f.texture(n,n,format,D3D11_BIND_RENDER_TARGET);
    auto staging=f.texture(n,n,format,0);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(output.Get(),nullptr,&target),"Stereo output");
    expect(f.lit.canResolve() && scratch.prepare(f.device.Get(),format,sizes),"World target unavailable");
    expect(scratch.get(0).color==scratch.get(1).color,"Wasted a second scratch surface");
    auto old=scratch.get(0);
    expect(scratch.prepare(f.device.Get(),format,sizes) && old.color==scratch.get(0).color,"Reallocated per pair");
    float neutral[28]{};
    auto curve=f.input(DXGI_FORMAT_R32G32B32A32_FLOAT,neutral,7,1);
    for(unsigned i=0;i<2;i++){
        auto scene=scratch.get(i);
        const unsigned w=scene.size.width,h=scene.size.height;
        const uint32_t ink=i ? 0xffc08060 : 0xff406090;
        std::vector<uint32_t> pixels(size_t(w)*h,ink);
        for(unsigned j=0;j<h;++j)
            std::fill_n(pixels.data()+w*j,w/2,blue);
        ComPtr<ID3D11Resource> image;
        scene.color->GetResource(&image);
        f.ctx->UpdateSubresource(image.Get(),0,nullptr,pixels.data(),4*w,0);
        f.lit.resolveWorld(f.ctx.Get(),target.Get(),n,n,scene.view,w,h,i ? curve.Get():nullptr);
        f.ctx->CopyResource(staging.Get(),output.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        check(f.ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m),"Resolve readback");
        for(UINT row:{0u,n/2,n-1}) {
            auto* p=reinterpret_cast<const uint32_t*>(static_cast<const char*>(m.pData)+row*m.RowPitch);
            for(unsigned shift:{0u,8u,16u}){
                auto diff=[&](unsigned k,unsigned c){return std::abs(int((p[k]>>shift)&255)-int((c>>shift)&255));};
                expect(diff(0,blue)<=1 && diff(n/2-1,blue)<=1,"World edge or center shifted");
                expect(diff(n/2+1,ink)<=1 && diff(n-1,ink)<=1,"Cross-eye leak or incorrect gamma");
            }
            expect((p[n/2]&255)>20 && (p[n/2]&255)<(ink&255),"Asymmetric reconstruction");
        }
        f.ctx->Unmap(staging.Get(),0);
        ComPtr<ID3D11ShaderResourceView> a,b;
        f.ctx->PSGetShaderResources(10,1,&a);f.ctx->PSGetShaderResources(18,1,&b);
        expect(!a && !b,"Resolve retained its input");
    }
    expect(scratch.prepare(f.device.Get(),format,{{{64,36},{72,40}}}) &&
           scratch.get(0).color!=scratch.get(1).color,"Aliased asymmetric eyes");
    expect(!scratch.prepare(f.device.Get(),format,{{{64,40},{0,0}}}) &&
           !scratch.get(0).color && !scratch.get(1).color,"Accepted a single eye");
}

// An eye of full size can be finished in two ways: in the headset picture
// itself, which needs a copy of the whole eye to read from, or from a world
// picture of the add-on's own straight into the headset picture. Both must
// show the same colours, whatever the headset picture held before.
void finishRoutes(Fixture& f) {
    constexpr UINT n=96;
    const auto format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    std::vector<uint32_t> eye(size_t(n)*n),stale(size_t(n)*n,0x40c020f0);
    for(UINT y=0;y<n;++y) for(UINT x=0;x<n;++x)
        eye[size_t(y)*n+x]=0xff000000u|((x*255/(n-1))<<16)|((y*255/(n-1))<<8)|((x*7+y*13)&255);
    float bend[28]{};
    for(unsigned i=0;i<28;++i) bend[i]=.01f*float(int(i%5)-2);
    float neutral[28]{};
    auto staging=f.texture(n,n,format,0);
    auto read=[&](ID3D11Texture2D* from) {
        f.ctx->CopyResource(staging.Get(),from);
        D3D11_MAPPED_SUBRESOURCE m{};
        check(f.ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m),"Finished eye readback");
        std::vector<uint32_t> out(size_t(n)*n);
        for(UINT y=0;y<n;++y) std::memcpy(out.data()+size_t(y)*n,static_cast<const char*>(m.pData)+y*m.RowPitch,n*4);
        f.ctx->Unmap(staging.Get(),0);
        return out;
    };
    WorldSurface own;
    expect(own.prepare(f.device.Get(),format,{{{n,n},{n,n}}}),"Own world picture unavailable");
    unsigned changed=0;
    for(const float* values:{neutral,bend}) {
        Sample frame=f.frame;
        frame.separated=true;
        frame.displayCurve=f.input(DXGI_FORMAT_R32G32B32A32_FLOAT,values,7,1);
        // In place, as an eye of full size is finished today.
        auto direct=f.texture(n,n,format,D3D11_BIND_RENDER_TARGET);
        ComPtr<ID3D11RenderTargetView> target;
        check(f.device->CreateRenderTargetView(direct.Get(),nullptr,&target),"Headset picture");
        f.ctx->UpdateSubresource(direct.Get(),0,nullptr,eye.data(),4*n,0);
        expect(f.lit.finishEye(f.ctx.Get(),target.Get(),n,n,frame),"Display response failed");
        const auto a=read(direct.Get());
        // From the own picture into a headset picture with old content.
        auto shown=f.texture(n,n,format,D3D11_BIND_RENDER_TARGET);
        ComPtr<ID3D11RenderTargetView> display;
        check(f.device->CreateRenderTargetView(shown.Get(),nullptr,&display),"Headset picture");
        f.ctx->UpdateSubresource(shown.Get(),0,nullptr,stale.data(),4*n,0);
        const auto scene=own.get(0);
        ComPtr<ID3D11Resource> image;
        scene.color->GetResource(&image);
        f.ctx->UpdateSubresource(image.Get(),0,nullptr,eye.data(),4*n,0);
        f.lit.resolveWorld(f.ctx.Get(),display.Get(),n,n,scene.view,n,n,frame.displayCurve.Get());
        const auto b=read(shown.Get());
        for(size_t i=0;i<a.size();++i) {
            expect((a[i]&0xffffff)==(b[i]&0xffffff),"The two ways to finish an eye show different colours");
            changed+=(a[i]&0xffffff)!=(eye[i]&0xffffff);
        }
    }
    std::printf("PASS: an eye finished in place and from its own picture, %u x %u, two curves, same colours (%u changed by the curve).\n",
                n,n,changed);
}

// What the last pass of one eye costs on the real GPU either way, at the
// size of the headset. A B interleaved, since another program uses the card.
void finishCost() {
    Fixture f(true);
    constexpr UINT n=3036;
    constexpr unsigned passes=20,rounds=6;
    const auto format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    float bend[28]{};
    for(unsigned i=0;i<28;++i) bend[i]=.01f*float(int(i%5)-2);
    Sample frame=f.frame;
    frame.separated=true;
    frame.displayCurve=f.input(DXGI_FORMAT_R32G32B32A32_FLOAT,bend,7,1);
    auto shown=f.texture(n,n,format,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> display;
    check(f.device->CreateRenderTargetView(shown.Get(),nullptr,&display),"Headset picture");
    WorldSurface own;
    expect(own.prepare(f.device.Get(),format,{{{n,n},{n,n}}}),"Own world picture unavailable");
    const auto scene=own.get(0);
    const float grey[4]{.3f,.5f,.7f,1};
    f.ctx->ClearRenderTargetView(display.Get(),grey);
    f.ctx->ClearRenderTargetView(scene.color,grey);
    ComPtr<ID3D11Query> clock,from,to;
    D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP_DISJOINT};
    check(f.device->CreateQuery(&q,&clock),"GPU clock");
    q.Query=D3D11_QUERY_TIMESTAMP;
    check(f.device->CreateQuery(&q,&from),"GPU stamp");
    check(f.device->CreateQuery(&q,&to),"GPU stamp");
    auto timed=[&](bool ownPicture) {
        f.ctx->Begin(clock.Get());
        f.ctx->End(from.Get());
        for(unsigned i=0;i<passes;++i) {
            if(ownPicture) f.lit.resolveWorld(f.ctx.Get(),display.Get(),n,n,scene.view,n,n,frame.displayCurve.Get());
            else expect(f.lit.finishEye(f.ctx.Get(),display.Get(),n,n,frame),"Display response failed");
        }
        f.ctx->End(to.Get());
        f.ctx->End(clock.Get());
        f.ctx->Flush();
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d{};
        UINT64 a{},b{};
        bool ready=false;
        for(unsigned i=0;i<4000 && !ready;++i) {
            ready=f.ctx->GetData(clock.Get(),&d,sizeof d,0)==S_OK && f.ctx->GetData(from.Get(),&a,sizeof a,0)==S_OK &&
                  f.ctx->GetData(to.Get(),&b,sizeof b,0)==S_OK;
            if(!ready) Sleep(1);
        }
        expect(ready && d.Frequency,"GPU time of the last pass");
        return d.Disjoint ? -1. : 1000.*double(b-a)/double(d.Frequency)/passes;
    };
    timed(false);timed(true);
    std::vector<double> a,b;
    for(unsigned i=0;i<rounds;++i) {
        const double x=timed(false),y=timed(true);
        if(x>0 && y>0) {a.push_back(x);b.push_back(y);}
    }
    expect(a.size()>=3,"The GPU clock was interrupted too often");
    std::sort(a.begin(),a.end());std::sort(b.begin(),b.end());
    std::printf("Last pass of one eye at %u px, GPU ms, median / cheapest of %u rounds. In the headset picture (copy and response) "
                "%.3f / %.3f, from the own picture (response) %.3f / %.3f.\n",n,unsigned(a.size()),a[a.size()/2],a[0],b[b.size()/2],b[0]);
}

// Real card: what the reflection on water costs one eye at the owner's eye
// size and at half of it. In a session it is the stage "mirror" of "GPU
// parts": reflection() and linearDepth(), three compute passes over the
// whole eye picture (1.28 to 1.45 ms per pair of 3036 px eyes in the owner's
// logs of 24 December whenever water is in view). The guide is made up: a
// mirrored shore below the horizon of a game picture of 1920 x 1200.
void mirrorCost() {
    Fixture f(true);
    constexpr unsigned passes=10,rounds=6;
    auto info=f.frame.info;
    info.width=1920;info.height=1200;info.lens={.9f,.5625f};info.zFar=1000;
    info.sequence=7;info.capturedMs=1000;
    info.camera={};
    info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=1.8f;
    std::vector<uint32_t> picture(size_t(info.width)*info.height);
    for(size_t i=0;i<picture.size();++i) {
        const unsigned x=unsigned(i%info.width),y=unsigned(i/info.width);
        picture[i]=0xff000000u|((x*7+y*3)&255u)|(((x/5+y)&255u)<<8)|(((x^y)&255u)<<16);
    }
    const auto source=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,picture.data(),info.width,info.height);
    Eye eye;
    eye.left=-1.70f;eye.right=1.19f;eye.down=-1.74f;eye.up=1.16f;
    eye.position[0]=.03f;
    LitStereo halved;
    halved.init(f.device.Get());
    struct Size {LitStereo* lit;UINT n;ComPtr<ID3D11ShaderResourceView> guide,depth;std::vector<double> ms;};
    Size sizes[2]{{&f.lit,3036},{&halved,1518}};
    for(auto& size:sizes) {
        const UINT n=size.n;
        std::vector<float> z(size_t(n)*n),eyeDepth(size_t(n)*n,.01f);
        for(UINT y=0;y<n;++y) for(UINT x=0;x<n;++x) {
            // Tangent of the game picture's row, up positive. The mirrored
            // scene lies below the horizon: water to 400 m with nearer things.
            const float t=(1-2*(y+.5f)/n)*info.lens.tanY;
            if(t>=-.004f) continue;
            float reach=std::min(400.f,1.8f/-t*2);
            if((x*20/n)%4==1) reach=std::max(2.f,reach*.5f);
            z[size_t(y)*n+x]=reach;
        }
        size.guide=f.input(DXGI_FORMAT_R32_FLOAT,z.data(),n,n);
        size.depth=f.input(DXGI_FORMAT_R32_FLOAT,eyeDepth.data(),n,n);
        expect(size.lit->restoreGuide(info,source.Get(),size.guide.Get(),n,n),"No guide for the reflection");
    }
    ComPtr<ID3D11Query> clock,from,to;
    D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP_DISJOINT};
    check(f.device->CreateQuery(&q,&clock),"GPU clock");
    q.Query=D3D11_QUERY_TIMESTAMP;
    check(f.device->CreateQuery(&q,&from),"GPU stamp");
    check(f.device->CreateQuery(&q,&to),"GPU stamp");
    auto timed=[&](Size& size,unsigned parts) {
        f.ctx->Begin(clock.Get());
        f.ctx->End(from.Get());
        for(unsigned i=0;i<passes;++i) {
            if(parts&1) expect(size.lit->reflection(f.ctx.Get(),size.n,size.n,eye,info,source.Get()) &&
                               size.lit->reflectedOwners(),"No reflection from the measured guide");
            if(parts&2) expect(size.lit->linearDepth(f.ctx.Get(),size.depth.Get(),size.n,size.n,info.zFar,eye),"No linear depth");
        }
        f.ctx->End(to.Get());
        f.ctx->End(clock.Get());
        f.ctx->Flush();
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d{};
        UINT64 a{},b{};
        bool ready=false;
        for(unsigned i=0;i<8000 && !ready;++i) {
            ready=f.ctx->GetData(clock.Get(),&d,sizeof d,0)==S_OK && f.ctx->GetData(from.Get(),&a,sizeof a,0)==S_OK &&
                  f.ctx->GetData(to.Get(),&b,sizeof b,0)==S_OK;
            if(!ready) Sleep(1);
        }
        expect(ready && d.Frequency,"GPU time of the reflection");
        return d.Disjoint ? -1. : 1000.*double(b-a)/double(d.Frequency)/passes;
    };
    for(auto& size:sizes) timed(size,3);
    std::vector<double> alone[2];
    for(unsigned i=0;i<rounds;++i) for(unsigned k=0;k<2;++k) {
        const double both=timed(sizes[k],3),first=timed(sizes[k],1);
        if(both>0) sizes[k].ms.push_back(both);
        if(first>0) alone[k].push_back(first);
    }
    for(unsigned k=0;k<2;++k) {
        expect(sizes[k].ms.size()>=3 && alone[k].size()>=3,"The GPU clock was interrupted too often");
        std::sort(sizes[k].ms.begin(),sizes[k].ms.end());std::sort(alone[k].begin(),alone[k].end());
    }
    std::printf("Reflection on water for one eye, GPU ms, median / cheapest of %u rounds. At %u px %.3f / %.3f (of that the reflection "
                "without the linear depth %.3f / %.3f), at %u px %.3f / %.3f (%.3f / %.3f).\n",unsigned(sizes[0].ms.size()),
                sizes[0].n,sizes[0].ms[sizes[0].ms.size()/2],sizes[0].ms[0],alone[0][alone[0].size()/2],alone[0][0],
                sizes[1].n,sizes[1].ms[sizes[1].ms.size()/2],sizes[1].ms[0],alone[1][alone[1].size()/2],alone[1][0]);
}

void contactSizes(Fixture& f) {
    namespace g=goldTest;
    constexpr auto fmt=DXGI_FORMAT_R8G8B8A8_UNORM;
    const auto image=f.texture(g::width,g::height,fmt,D3D11_BIND_RENDER_TARGET);
    const auto stage=f.texture(g::width,g::height,fmt,0);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(image.Get(),nullptr,&target),"Contact size output");
    auto s=f.frame;
    s.info.cursorX=s.info.cursorY=.5f;
    const auto panel=HudPlacement::shape(1,.15f,0,0,0,g::menu,false);
    for(float side:{-.032f,.032f}) {
        double radii[4]{};
        unsigned k=0;
        const auto eye=g::optics<Eye>(side);
        for(float z:g::ranges) {
            const float empty[4]{},raw=z==g::menu?.24f:z/s.info.zFar;
            s.depth=f.input(DXGI_FORMAT_R32_FLOAT,&raw,1,1);
            f.ctx->ClearRenderTargetView(target.Get(),empty);
            expect(f.lit.pointer(f.ctx.Get(),target.Get(),g::width,g::height,eye,f.frame.info.camera,
                        s,side,z==g::menu?&panel:nullptr),"Missing distance test pointer");
            const auto view=f.readback(image.Get(),stage.Get(),g::width,g::height);
            const float x=g::width*.5f-(z>0?side*g::focus/z:0);
            radii[k++]=g::sample(x,[&](int i,int j){return view.at(i,j)&255;}).measure();
        }
        g::check("True VR",side,radii);
    }
    const float clear[4]{},six=6.f/s.info.zFar;
    s.depth=f.input(DXGI_FORMAT_R32_FLOAT,&six,1,1);
    for(bool pane:{false,true}) {
        f.ctx->ClearRenderTargetView(target.Get(),clear);
        const auto eye=g::sideways<Eye>();
        const bool ok=pane?
            f.lit.surfacePointer(f.ctx.Get(),target.Get(),g::width,g::height,eye,0,1,{},6,0,0):
            f.lit.pointer(f.ctx.Get(),target.Get(),g::width,g::height,eye,f.frame.info.camera,s);
        expect(ok,"Side contact unavailable");
        const auto view=f.readback(image.Get(),stage.Get(),g::width,g::height);
        const double r=g::sample(g::width/2,[&](int i,int j){return view.at(i,j)&255;}).measure();
        expect(std::abs(r-5.8)<.22,"Turning changed the size at constant range");
    }
}
void pointerStereo(bool hardware=false) {
    Fixture f(hardware);
    f.frame.info.camera.front[2]=f.frame.info.camera.up[1]=1;
    f.upload();
    pointerScale(f);
    contactSizes(f);
    Sample mouse=f.frame;
    f.pointer=&mouse;
    auto& m=mouse.info;
    m.cursorX=.501f;m.cursorY=150.5f/H;
    // A newer camera moved 80 mm right. The cursor hits a 2 m surface.
    m.camera.position[0]=.08f;
    auto depths=f.depth;
    depths[150*W+250]=.02f;
    mouse.depth=f.input(DXGI_FORMAT_R32_FLOAT,depths.data());
    const std::vector<float> eyeDepth(W*H,.01f);
    auto tipAt=[](const Image& i,UINT x) {
        const auto c=i.at(x);
        return (c&255)>248 && ((c>>8)&255)>226 && ((c>>16)&255)>143 &&
               i.at(x+1)!=c && i.at(x-1)!=c;
    };
    const auto left=f.render(pose(-.032f),eyeDepth),right=f.render(pose(.032f),eyeDepth);
    std::printf("Stereo cursor samples %08x %08x\n",left.at(264),right.at(256));
    expect(tipAt(left,264) && tipAt(right,256),"Pointer missed stereo click ray");
    f.baseline=-.032f;
    const auto high=f.render(pose(-.032f),eyeDepth);
    f.baseline=.032f;
    const auto low=f.render(pose(-.032f),eyeDepth);
    expect(tipAt(high,264) && tipAt(low,264) && high.rgb!=low.rgb,"Missing raised ridge or displaced tip");
    unsigned differing=0;
    const auto parked=low;
    m.pointerPhase=1.57f;
    const auto rocking=f.render(pose(-.032f),eyeDepth);
    for(size_t k=0;k<parked.rgb.size();++k)
        differing+=parked.rgb[k]!=rocking.rgb[k];
    expect(tipAt(rocking,264) && differing>16,"The solid must rotate around a stationary tip");
    m.pointerPhase=0;
    auto off=pose(.032f);off.left=-1.2f;off.right=.8f;
    expect(tipAt(f.render(off,eyeDepth),306),"Pointer ignored asymmetric lens");
    m.height=H+40;
    expect(tipAt(f.render(off,eyeDepth),306),"Pointer indexed depth with the final desktop dimensions");
    m.height=H;
    depths[150*W+250]=1;
    mouse.depth=f.input(DXGI_FORMAT_R32_FLOAT,depths.data());
    auto sky=f.render(pose(.032f),eyeDepth);
    expect(tipAt(sky,250) && sky.at(255)==blue,"Sky tip should stay on the ray at infinity");
    // Keep the gold heel behind the fixed apex. The beam must emerge
    // there and become invisible before the contact ring.
    auto beam=[&](const Image& view,float x,float aimX,float aimY){
        const float baseX=W*.5f-250*x/.76f,baseY=H*.5f+250*.34f/.76f;
        const float dx=aimX-baseX,dy=aimY-baseY,d=std::hypot(dx,dy);
        auto ink=[&](float u,float v){
            if(u<1 || u>=W-1 || v<1 || v>=H-1)return false;
            return view.at(unsigned(u),unsigned(v))!=blue;
        };
        unsigned pixels=0,glint=0;
        double along=0,side=0;
        for(int i=-20;i<=20;++i)for(int j=-20;j<=20;++j){
            const float u=baseX+i,v=baseY+j;
            if(i*dx+j*dy>0 || !ink(u,v))continue;
            ++pixels;
            glint+=(view.at(unsigned(u),unsigned(v))&255)>150;
            along-=i*dx+j*dy;side+=i*dy-j*dx;
        }
        unsigned core=0,gap=0,clearSamples=0;
        const int length=int(d);
        for(int i=0;i<length-6;++i){
            const float u=baseX+i*dx/d,v=baseY+i*dy/d;
            const bool visible=ink(u,v) || ink(u+.8f,v) || ink(u-.8f,v) || ink(u,v+.8f) || ink(u,v-.8f);
            if(i<length*3/4)core+=visible;
            if(i>length*.923f){gap+=visible;++clearSamples;}
        }
        std::printf("Rear gold wedge %u px, glints %u, aim deviation %.1f deg, core %u/%d, gap ink %u.\n",
                    pixels,glint,57.2958*std::atan2(side,along),core,length*3/4,gap);
        expect(pixels>30 && glint && glint<pixels && along>0 && std::abs(side)<.45*along,
               "Lost the gold wedge or its aim");
        expect(core==unsigned(length*3/4) && clearSamples && !gap,"Detached or overly long beam");
    };
    beam(sky,.032f,250.5f,150.5f);
    depths[150*W+250]=0;
    mouse.depth=f.input(DXGI_FORMAT_R32_FLOAT,depths.data());
    expect(f.render(pose(.032f),eyeDepth).rgb==sky.rgb,"Cleared sky depth made the marker blink");
    m.cursorContact={m.cursorX,m.cursorY,2};
    const auto behind=f.render(pose(.032f),eyeDepth);
    expect(tipAt(behind,256) && !tipAt(behind,250),"Uncovered sky displaced a held contact");
    depths[150*W+250]=.009f;
    mouse.depth=f.input(DXGI_FORMAT_R32_FLOAT,depths.data());
    const auto obstruction=f.render(pose(.032f),eyeDepth);
    expect(tipAt(obstruction,256) && obstruction.rgb==behind.rgb,"New foreground moved aim");
    expect(tipAt(f.render(pose(-.032f),eyeDepth),264),"Obstruction split the tip between eyes");
    // The frame arrived with a crop around an earlier click. Only the
    // texel for the NEW direction should restore the gold finish.
    depths[150*W+250]=.02f;
    mouse.depth=f.input(DXGI_FORMAT_R32_FLOAT,depths.data());
    const auto targetRight=f.render(pose(.032f),eyeDepth);
    // A silhouette crossing the source ray should change the small
    // silver heel alone. Check the rasterized tip, not just the matrix.
    auto checkFinish=[&](const Image& gold,const Image& unsure,UINT x) {
        unsigned ink=0,tinted=0;
        double lumaChange=0;
        auto luma=[](uint32_t c) {
            return .2126*(c&255)+.7152*((c>>8)&255)+.0722*((c>>16)&255);
        };
        for(UINT i=0;i<W*H;++i) {
            const int dx=int(i%W)-int(x),dy=int(i/W)-262;
            if(gold.rgb[i]!=blue && dx*dx+dy*dy<=18*18) ++ink;
            if(gold.rgb[i]==unsure.rgb[i]) continue;
            ++tinted;
            lumaChange+=std::abs(luma(gold.rgb[i])-luma(unsure.rgb[i]));
            expect(dx*dx+dy*dy<=18*18,"Confidence changed the reticle or beam");
        }
        std::printf("Stereo heel: %u of %u cursor pixels changed, mean brightness change %.3f / 255.\n",
                    tinted,ink,lumaChange/std::max(ink,1u));
        expect(tinted && 2*tinted<ink && lumaChange<3*ink,"Cursor confidence flashed or disappeared");
    };
    checkFinish(targetRight,behind,239);
    beam(targetRight,.032f,256.5f,150.5f);
    f.baseline=-.032f;
    const auto targetLeft=f.render(pose(-.032f),eyeDepth);
    depths[150*W+250]=.009f;
    mouse.depth=f.input(DXGI_FORMAT_R32_FLOAT,depths.data());
    checkFinish(targetLeft,f.render(pose(-.032f),eyeDepth),261);
    beam(targetLeft,-.032f,264.5f,150.5f);
    depths[150*W+250]=.02f;
    // The previous estimate was 2 m, but the visible ground is
    // now 1 m away. The same client pixel must move by the correct
    // parallax in both eyes, without waiting for a CPU depth read.
    for(unsigned y=149;y<=151;++y)for(unsigned x=249;x<=251;++x)
        depths[y*W+x]=.01f;
    mouse.depth=f.input(DXGI_FORMAT_R32_FLOAT,depths.data());
    expect(tipAt(f.render(pose(-.032f),eyeDepth),278) && tipAt(f.render(pose(.032f),eyeDepth),262),
           "Ray did not meet the new ground under the pick");
    m.cameraOnly=true;
    m.pointerTile=PointerRect::tile(W,H,216,177);
    std::vector<float> tile(128*128,1);
    tile[(150-m.pointerTile.top)*128+250-m.pointerTile.left]=.02f;
    mouse.depth=f.input(DXGI_FORMAT_R32_FLOAT,tile.data(),128,128);
    const auto tileLeft=f.render(pose(-.032f),eyeDepth);
    f.baseline=.032f;
    expect(f.render(pose(.032f),eyeDepth).rgb==targetRight.rgb &&
           tileLeft.rgb==targetLeft.rgb && targetRight.rgb!=behind.rgb,
           "A late pick sampled the old location or the wrong patch");
    m.pointerTile=PointerRect::tile(W,H,0,0);
    std::fill(tile.begin(),tile.end(),.02f);
    mouse.depth=f.input(DXGI_FORMAT_R32_FLOAT,tile.data(),128,128);
    expect(f.render(pose(.032f),eyeDepth).rgb==behind.rgb,
           "A late pick borrowed depth from the edge of an unrelated crop");
    m.pointerTile={};m.cameraOnly=false;
    depths[150*W+250]=.009f;
    mouse.depth=f.input(DXGI_FORMAT_R32_FLOAT,depths.data());
    m.cursorContact={m.cursorX,m.cursorY,-1};
    expect(f.render(pose(.032f),eyeDepth).rgb==sky.rgb,"An occluder pulled a sky ray forward");
    m.cursorContact={m.cursorX,m.cursorY,0};
    depths[150*W+250]=0;
    mouse.depth=f.input(DXGI_FORMAT_R32_FLOAT,depths.data());
    // Both triangles of each projected strip must be present, in both
    // eye projections. Only the impact neighbourhood should flare.
    m.camera.position[0]=.032f;
    m.edge={1,.5f,1};
    const auto ring=f.render(pose(.032f),eyeDepth);
    auto redAt=[&](unsigned x,unsigned y) {return int(ring.at(x,y)&255);};
    std::printf("Boundary contact, opposite, top, bottom, inside: %d %d %d %d %d\n",redAt(W-1,H/2),redAt(0,H/2),redAt(73,0),redAt(290,H-1),redAt(300,110));
    expect(redAt(W-1,H/2)>redAt(0,H/2)+30 && redAt(0,H/2)>30 &&
           redAt(73,0)>30 && redAt(290,H-1)>30 && redAt(300,110)==0,
           "Incomplete or unbounded cursor glow");
    m.edge={};
    expect(f.render(pose(.032f),eyeDepth).rgb==sky.rgb,"Cursor boundary remained visible after fade");
    // The last hit was sky. Two pixels back the real click hits a 2 m
    // wall, with the game camera 36 cm left. Reusing the old sky depth
    // here projects the right edge 45 pixels away from the pointer.
    m.camera.position[0]=-.36f;
    m.cursorX=497.5f/W;
    depths[150*W+497]=.02f;
    depths[150*W+499]=1;
    mouse.depth=f.input(DXGI_FORMAT_R32_FLOAT,depths.data());
    m.edge={1,.5f,1};
    for(float offset:{-.032f,.032f}) {
        const auto clipped=f.render(pose(offset),eyeDepth);
        unsigned tip=offset<0 ? 456u:448u;
        expect(tipAt(clipped,tip),"Edge contact shifted the true marker");
        m.edge={};
        const auto plain=f.render(pose(offset),eyeDepth);
        expect(tipAt(plain,tip) && (clipped.at(tip+2,140)&255)>50 &&
               (clipped.at(W-1,150)&255)==0 && clipped.at(tip+2,140)!=plain.at(tip+2,140),
               "Ray and border projected at different depths");
        expect(plain.at(tip+7,150)==blue,"Ring extended beyond the physical stop");
        m.edge={1,.5f,1};
    }
    // A right-hand stop maps into the interior of the GW2 client.
    // It must not illuminate the desktop's right border, in either eye.
    m.camera.position[0]=0;
    m.cursorX=400.5f/W;
    m.cursorContact={m.cursorX,m.cursorY,2};
    m.grid={499.5f/W,150.5f/H,{1.2f,0,0},{0,-1.6f,0},W,H};
    for(float offset:{-.032f,.032f}) {
        // A supported 8 m terrain hit supersedes the 2 m estimate.
        const unsigned tip=offset<0 ? 401u:399u;
        const auto grid=f.render(pose(offset),eyeDepth);
        m.edge={};
        const auto plain=f.render(pose(offset),eyeDepth);
        // The right eye sees clear colour beyond the background plane.
        // Compare against that same eye with just the glow removed.
        expect((grid.at(tip,141)&255)>55 && grid.at(tip,141)!=plain.at(tip,141) &&
               grid.at(W-1,150)==plain.at(W-1,150) && grid.at(tip+4,150)==plain.at(tip+4,150),
               "Projected mouse boundary missed the stereo contact");
        expect(tipAt(plain,tip) && plain.at(tip+7,150)==blue,"Misplaced ring at physical stop");
        m.edge={1,.5f,1};
    }
    m.grid={};m.cursorContact={};
    m.edge={};
    m.cursorX=-1;
    const auto hidden=f.render(pose(),eyeDepth);
    expect(hidden.at(250)==blue && hidden.at(254,146)==blue,"Hidden drag cursor retained");
    // The game camera is 1.8 metres to the right of the observer.
    // A coherent foreground patch under the desktop pixel can still
    // lie 180 eye pixels away from the ray that chose the pick.
    // Swap the patch without changing the binocular solution or hand.
    {
        const auto saved=m;
        const auto oldDepth=mouse.depth;
        m.grid={.61f,.4f,{2,0,0},{0,-2,0},W,H};
        m.cursorX=250.5f/W; m.cursorY=150.5f/H;
        m.mapped=true;m.cameraOnly=true;
        m.pointerTile=PointerRect::tile(W,H,250,150);
        m.camera.position[0]=1.8f;
        m.cursorContact={m.cursorX,m.cursorY,10};
        int worst=0;
        for(const float depth:{10.f,2.f,4.f,0.f,m.zFar,10.f}) {
            if(depth==2)++m.grid.presses;
            std::vector<float> ink(128*128,depth/m.zFar);
            mouse.depth=f.input(DXGI_FORMAT_R32_FLOAT,ink.data(),128,128);
            for(const float side:{-.032f,.032f}){
                f.baseline=side;
                const auto im=f.render(pose(side),eyeDepth);
                const int expected=int(std::round(250.f+250.f*(1.8f-side)/10.f));
                unsigned peak=0;int at=-1;
                for(int i=0;i<int(W);++i){
                    const auto p=im.at(i);
                    const unsigned brightness=(p&255)+((p>>8)&255)+((p>>16)&255);
                    if(brightness>peak){at=i;peak=brightness;}
                }
                expect(peak>=515,"Missing contact at a depth change");
                worst=std::max(worst,std::abs(at-expected));
            }
        }
        std::printf("Depth switch with a stationary registered hand, max ring shift %d px.\n",worst);
        expect(worst<=1,"Desktop depth pulled the registered ray off its target");
        // A registered sky direction uses negative depth. Even a
        // whole patch of terrain cannot supply a different aim point.
        m.cursorContact.z=-1;
        for(const float side:{-.032f,.032f}) {
            f.baseline=side;
            for(const float depth:{0.f,2.f,10.f}) {
                std::vector<float> ink(128*128,depth/m.zFar);
                mouse.depth=f.input(DXGI_FORMAT_R32_FLOAT,ink.data(),128,128);
                const auto im=f.render(pose(side),eyeDepth);
                expect(tipAt(im,250),"Nearby surface moved a registered sky direction");
            }
        }
        m=saved;mouse.depth=oldDepth;
    }
    // Look down at a bar button, then change both the underlying camera
    // and the depth underneath it. Neither is allowed to move this pick.
    const auto skill=HudPlacement::fit(16.f/9,100,HudPlacement::defaultDrop);
    f.control=&skill;
    m.cursorX=.5f;m.cursorY=HudPlacement::skillCenter;
    m.cursorContact={.67f,.1f,8.f};
    const float angle=.5f*std::atan2(skill.point(.5f,HudPlacement::skillCenter).y,skill.point(.5f,HudPlacement::skillCenter).z);
    for(float x:{-.032f,.032f}){
        auto eye=pose(x);
        eye.orientation[0]=std::sin(angle);eye.orientation[3]=std::cos(angle);
        f.baseline=x;
        f.pointer=nullptr;
        const auto empty=f.render(eye,eyeDepth);
        f.pointer=&mouse;
        const auto button=f.render(eye,eyeDepth);
        const auto px=unsigned(W*.5f*(1-x/HudPlacement::distance));
        bool found=false;
        for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j)
            found|=empty.at(px+i,H/2+j)!=button.at(px+i,H/2+j);
        expect(found,"3D ray missed the button in a downward glance");
        mouse.depth.Reset();
        expect(button.rgb==f.render(eye,eyeDepth).rgb,"Missing world depth hid an active button");
        m.camera.position[0]+=5.f;
        m.cursorContact={.18f,.6f,1.f};
        std::fill(depths.begin(),depths.end(),x<0?1.f:.01f);
        mouse.depth=f.input(DXGI_FORMAT_R32_FLOAT,depths.data());
        expect(button.rgb==f.render(eye,eyeDepth).rgb,"Terrain under the skill moved the cursor");
    }
}
void receiverRegressions() {
    Fixture f;
    f.frame.info.camera.front[2]=f.frame.info.camera.up[1]=1;
    f.frame.info.lens={.5f,.3f};
    f.frame.separated=true;
    for(UINT i=0;i<W*H;i++) f.rgb[i]=(i&1)?0xffffffff:0xff000000;
    f.upload();
    std::vector<float> eye(W*H,.08f/8);
    auto sample=[&](float x) {
        return f.render(pose(x),eye,true,true,W,H,false,true,nullptr,false,nullptr,false,true).at(250);
    };
    // Two source texels span one eye pixel. Moving the centre between
    // the two texels must not invert the entire pattern at full contrast.
    int a=sample(-.008f)&255,b=sample(.008f)&255;
    std::printf("Minification phases %d, %d\n",a,b);
    expect(std::min(a,b)>165 && std::abs(a-b)<=2,"Subpixel movement flashed a minified texture");
    // Cross both axes at once, including the discontinuity of floor().
    // A full two-period footprint integrates to exactly half light.
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x)
        f.rgb[y*W+x]=((x+y)&1)?0xffffffff:0xff000000;
    f.upload();
    int lo=255,hi=0;
    for(int j=-4;j<=4;++j) {
        Eye e=pose(j*.003f);
        e.position[1]=j*.002f;
        const int value=f.render(e,eye,true,true,W,H,false,true,nullptr,false,nullptr,false,true).at(250)&255;
        lo=std::min(lo,value);hi=std::max(hi,value);
    }
    std::printf("Diagonal two-period footprint %d..%d\n",lo,hi);
    expect(lo>=185 && hi<=190 && hi-lo<=2,"Two-axis minification phase alias");
    // A green foreground sliver fully inside the expanded footprint
    // must still be excluded by its own depth before integration.
    std::fill(f.rgb.begin(),f.rgb.end(),red);
    for(UINT y=0;y<H;++y) {
        f.rgb[y*W+249]=green;f.depth[y*W+249]=.016f;
    }
    f.upload();
    expect(sample(-.006f)==red,"Expanded footprint borrowed foreground colour");
    f.frame.info.lens={1,.6f};
    f.frame.separated=false;
    std::fill(f.depth.begin(),f.depth.end(),.12f);
    std::fill(f.rgb.begin(),f.rgb.end(),0xff404040);
    for(UINT y=110;y<190;y++) for(UINT x=230;x<271;x++) if(x!=250) {
        f.depth[y*W+x]=.02f;f.rgb[y*W+x]=0xff303030;
    }
    // Two fence pieces between the target and the far wall. The
    // second sample is exactly where the background probe lands.
    for(UINT y:{150u,153u}) f.depth[y*W+271]=.10f;
    f.frame.opaqueColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    f.frame.surfaceColor=f.frame.opaqueColor;
    for(UINT y=110;y<190;y++) for(UINT x=230;x<271;x++)
        f.rgb[y*W+x]=x==250?0xff60b0b0:0xff535353;
    for(UINT y=110;y<190;y++) f.rgb[y*W+271]=0xff60b0b0;
    f.upload();
    expect(f.lit.separate(f.ctx.Get(),f.frame),"Could not separate a concave outline");
    std::fill(eye.begin(),eye.end(),.08f/12);
    std::vector<uint32_t> wall(W*H,0xff404040);
    auto result=f.render(pose(.24f),eye,true,true,W,H,false,false,nullptr,false,nullptr,
                         false,true,false,true,2,false,wall.data());
    auto chroma=[](uint32_t c) {return int(c&255)-int((c>>16)&255);};
    expect(std::abs(chroma(result.at(245)))<10,"Positive contour left a duplicate on the distant wall");
    expect(chroma(result.at(220))>25,"Positive contour did not stay with the selected surface");
    std::fill(eye.begin(),eye.end(),.08f/10);
    auto fence=f.render(pose(.24f),eye,true,true,W,H,false,false,nullptr,false,nullptr,
                        false,true,false,true,2,false,wall.data());
    expect(std::abs(chroma(fence.at(265)))<10 && chroma(fence.at(241))>25,
           "A depth break split the outline away from the selected object");
}
// A wide headset sees the bank below the monitor. The source shows blue
// water over a deeper bed. The eye has a checker on the bank, followed by a
// separate refractive draw. The opaque pass must keep the bank underneath.
void shoreline(Fixture& f) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.position[1]=2.5f;
    info.camera.front[2]=info.camera.up[1]=1;
    info.lens={1,.6f};
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    std::fill(f.depth.begin(),f.depth.end(),.40f);
    f.upload();
    f.frame.separated=true;
    std::vector<float> eyeZ(W*H);
    std::vector<uint32_t> bank(W*H);
    unsigned tested=0,errors=0;
    for(float level:{.44f,.8f,.02f,-.44f}) for(float side:{-.032f,.032f}) {
        Eye eye=pose(side);
        eye.left=-1.01f+2*side;eye.right=1.01f+2*side;
        eye.down=-1.f;eye.up=.93f;
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
            float slope=eye.up+(eye.down-eye.up)*(y+.5f)/H;
            eyeZ[y*W+x]=std::max(0.f,-.08f*slope/(info.camera.position[1]-level));
            bank[y*W+x]=((x/17+y/8)&1)?red:yellow;
        }
        const auto view=f.render(eye,eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                                 false,true,false,true,2,false,bank.data(),{},LitStereo::Layer::OpaqueBeforeRefraction);
        for(UINT y=H-54;y<H-1;++y) for(UINT x=3;x<W-3;++x) {
            const auto c=view.at(x,y);
            ++tested;
            if((c&255)<160 || ((c>>16)&255)>50) ++errors;
        }
    }
    std::printf("Shoreline beyond source image: %u / %u overwritten.\n",errors,tested);
    expect(!errors,"A separate refraction pass painted the opaque bank before drawing water");
    f.frame=saved;
}
// The eye's light in two passes (src/TwoPassLight.h) and in one: the same
// picture, pixel for pixel, for eyes beside the camera whose own depth does
// not match the game's along an outline. The two passes are really drawn,
// and the switch gives the one pass back.
void twoPassLight(Fixture& f) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.position[1]=2.5f;
    info.camera.front[2]=info.camera.up[1]=1;
    info.lens={1,.6f};
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        const bool wall=x>W/3 && x<W/2 && y>H/4;
        f.rgb[y*W+x]=wall?red:((x/9+y/7)&1)?blue:yellow;
        f.depth[y*W+x]=wall?.03f:.40f;
    }
    f.upload();
    f.frame.separated=true;
    std::vector<float> eyeZ(W*H);
    std::vector<uint32_t> ground(W*H);
    unsigned compared=0,differing=0;
    // Both programs that light an eye: the one before water and glass, and
    // the general one of a scene that holds neither.
    for(auto layer:{LitStereo::Layer::OpaqueBeforeRefraction,LitStereo::Layer::Combined})
    for(float side:{-.06f,.032f,.2f}) for(unsigned shift:{0u,7u,31u}) {
        Eye eye=pose(side);
        eye.left=-1.01f+2*side;eye.right=1.01f+2*side;
        eye.down=-1.f;eye.up=.93f;
        const float zFar=info.zFar;
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
            // The eye's own wall stands a few pixels beside the game's and ends lower.
            const bool wall=x>W/3+shift && x<W/2+shift+5 && y>H/4+shift/2;
            eyeZ[y*W+x]=.08f/((wall?.03f:.40f)*zFar);
            ground[y*W+x]=((x/17+y/8)&1)?red:yellow;
        }
        auto draw=[&]{return f.render(eye,eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                                      false,true,false,true,2,false,ground.data(),{},layer);};
        const auto before=f.lit.restDraws;
        const auto two=draw();
        expect(f.lit.restDraws==before+1,"The eye's light was not drawn in two passes");
        expect(vr::LiveSwitch::set("light-two-pass",false),"Switch light-two-pass missing");
        const auto one=draw();
        vr::LiveSwitch::set("light-two-pass",true);
        expect(f.lit.restDraws==before+1,"Switched off, the eye's light was still drawn in two passes");
        for(size_t i=0;i<two.rgb.size();++i) {++compared;differing+=two.rgb[i]!=one.rgb[i];}
    }
    std::printf("Light in two passes against one: %u of %u pixels differ.\n",differing,compared);
    expect(!differing,"The light drawn in two passes differs from the light drawn in one");
    // A scene whose see-through pass was not captured: the leading pass could
    // leave nothing on purpose there and the second would shade the eye's own
    // pixels all over again, so such a scene is lit in one pass.
    f.frame.separated=false;
    for(auto layer:{LitStereo::Layer::OpaqueBeforeRefraction,LitStereo::Layer::Combined}) {
        Eye eye=pose(.032f);
        eye.left=-1.01f+.064f;eye.right=1.01f+.064f;
        eye.down=-1.f;eye.up=.93f;
        const auto before=f.lit.restDraws;
        f.render(eye,eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                 false,true,false,true,2,false,ground.data(),{},layer);
        expect(f.lit.restDraws==before,"A scene without a see-through pass was lit in two passes");
    }
    f.frame=saved;
}
#ifdef GW2VR_TEST_DENSE_LIGHT
// A moving thin foreground against both a wall and a clear sky. Require
// that changing the shader does not change either the colour or recovery.
void surfaceLight(Fixture& f) {
    using namespace vr::surface_light;
    for(bool before:{false,true}) {
        const unsigned flags=vr::surface_light::set|(before?4096u:0u);
        expect(fits(flags,before),"Surface flags rejected");
        for(unsigned bit=1;bit;bit<<=1)
            expect(fits(flags^bit,before)==!(bit&(10005u|138u|4096u)),"Surface flags admitted or rejected the wrong bit");
    }
    SwitchFor direct("light-memory",false),two("light-two-pass",true);
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=2.5f;
    info.sequence=31;info.capturedMs=101000;info.generation=15;
    f.frame.separated=true;
    std::vector<float> ref(W*H),eyeZ(W*H),za,zb;
    std::vector<uint32_t> base(W*H),eyeColor(W*H);
    for(UINT y=0;y<H;++y)for(UINT x=0;x<W;++x) {
        const UINT i=y*W+x;
        const bool post=x>W/2 && x<W/2+7 && y>12;
        const bool air=y<H/3 && !post;
        f.rgb[i]=air?blue:post?red:((x/9+y/7)&1)?0xff916542:0xff423631;
        f.depth[i]=air?1.f:post?.035f:.11f;
        ref[i]=air?0.f:.08f/(f.depth[i]*info.zFar);
        base[i]=post?red:0xff797977;
    }
    f.upload();
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Surface input");
    auto reference=f.input(DXGI_FORMAT_R32_FLOAT,ref.data());
    expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
        ComPtr<ID3D11Resource> out;rt->GetResource(&out);
        f.ctx->UpdateSubresource(out.Get(),0,nullptr,base.data(),W*4,0);
        return reference.Get();
    }),"Missing surface measurement");
    unsigned pixels=0;
    for(bool before:{false,true}) for(int shift:{-27,0,3,37}) {
        auto view=pose(shift*.007f);
        view.left=-1.29f;view.right=1.04f;view.down=-.99f;view.up=1.03f;
        const auto layer=before?LitStereo::Layer::OpaqueBeforeRefraction:LitStereo::Layer::Combined;
        for(UINT y=0;y<H;++y)for(UINT x=0;x<W;++x) {
            const UINT i=y*W+x;
            const int dx=int(x)-int(W/2)-shift;
            const bool post=dx>0 && dx<7 && y>12;
            eyeZ[i]=post?.08f/3.5f:y<H/3?0.f:.08f/11.f;
            eyeColor[i]=post?red:((x+y)&1)?0xff907070:0xff686868;
        }
        auto draw=[&](bool trial,bool dense=true) {
            enabled=trial;
            f.inspectDepth=trial?&zb:&za;
            auto image=f.render(view,eyeZ,true,true,W,H,false,true,nullptr,false,nullptr,
                                false,true,true,dense,unsigned(shift>0),false,eyeColor.data(),{},layer);
            f.inspectDepth=nullptr;
            enabled=false;
            return image;
        };
        // Prime the half estimate exactly once before the two timed paths.
        draw(false);
        const auto count=hits[before];
        const auto a=draw(false);
        expect(hits[before]==count,"Ordinary draw routed to trial");
        const auto b=draw(true);
        expect(hits[before]==count+1,"Surface trial used fallback");
        expect(a.rgb==b.rgb && za==zb,"Surface colours or recovery changed");
        pixels+=UINT(a.rgb.size());
        if(!shift) {
            const auto x=draw(false,false),y=draw(true,false);
            expect(hits[before]==count+1 && x.rgb==y.rgb && za==zb,"Sparse recovery used dense lighting");
        }
    }
    std::printf("Surface path: %u pixels with cleared regions and depth edges matched.\n",pixels);
}
#endif
void waterOcclusion(Fixture& f) {
    const auto saved=f.frame;
    auto& cam=f.frame.info.camera;
    cam={};cam.position[1]=2.5f;cam.front[2]=cam.up[1]=1;
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    std::fill(f.depth.begin(),f.depth.end(),.40f);
    // The screen camera only sees foreground red in this band, but
    // the eye sees water at y=0 with measured blue available farther out.
    for(int y=172;y<242;++y) for(int x=0;x<int(W);++x) {
        f.rgb[y*W+x]=red;f.depth[y*W+x]=.03f;
    }
    f.upload();
    f.frame.separated=true;
    std::vector<float> eye(W*H,.08f/10);
    auto render=[&]{return f.render(pose(),eye,true,true,W,H,false,true,nullptr,false,nullptr,false,true);};
    const auto result=render();
    expect(result.at(250,212)==blue,"Hidden water picked up the foreground colour");
    expect(result.at(250,196)==cyan,"Water estimate painted an elevated surface");
    expect(result.at(250,209)==cyan,"Water climbed onto a beach 12 cm above the lake");
    std::fill(eye.begin(),eye.end(),.08f/80);
    cam.position[1]=20.f;
    std::fill(f.depth.begin(),f.depth.end(),.95f);
    for(int y=172;y<242;++y) for(int x=0;x<int(W);++x) f.depth[y*W+x]=.03f;
    f.upload();
    const auto distant=render();
    expect(distant.at(250,212)==blue && distant.at(250,211)==cyan,"Lost distant water or flooded the opposite bank");
    cam.position[1]=2.5f;
    std::fill(eye.begin(),eye.end(),.08f/3);
    expect(render().at(250,212)==red,"Water estimate covered a visible shore");
    // A crest 40 cm above the mean level is visible over the bottom.
    // Its depth varies across rows, unlike the vertical beach guard.
    std::fill(f.depth.begin(),f.depth.end(),.40f);
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    f.upload();
    for(UINT y=151;y<H;y++) for(UINT x=0;x<W;x++)
        eye[y*W+x]=.08f*(float(y)+.5f-H/2)/(250*2.1f);
    expect(render().at(250,212)==blue,"Displaced water showed a raw material instead of the measured reflection");
    cam.position[1]=2.1f;
    std::fill(f.depth.begin(),f.depth.end(),.385f);
    f.upload();
    auto back=pose();
    back.position[2]=-30;
    auto shallow=f.render(back,eye,true,true,W,H,false,true,nullptr,false,nullptr,false,true);
    expect(shallow.at(250,212)==blue,"Magnified shore exposed a material under the reflection");
    std::fill(f.depth.begin(),f.depth.end(),.03f);
    std::fill(f.depth.begin(),f.depth.begin()+W*(H/2),1.f);
    f.upload();
    auto beyond=f.render(pose(10),eye,true,true,W,H,false,true,nullptr,false,nullptr,false,true);
    auto external=beyond.at(250,212);
    expect((external&0xffff)==0 && (external&0xff0000)>0,
           "Water beyond the source lens retained its raw input under a visible sky");
    f.frame=saved;
    std::puts("PASS: hidden water uses lake samples, respects shoreline and above-water geometry.");
}
// A fixed horizon test rejects confirmed sky on the far side of a
// foreground edge. The outer rays also verify that lack of coverage
// alone cannot license a backdrop behind geometry.
void lowerSky(Fixture& f) {
    const auto saved=f.frame;
    auto& v=f.frame.info;
    v.camera={};v.camera.front[2]=v.camera.up[1]=1;
    v.sequence=900;v.capturedMs=600000;
    f.frame.separated=true;
    std::fill(f.depth.begin(),f.depth.end(),1.f);
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    std::vector<float> native(W*H);
    for(UINT y=0;y<H;y++) for(UINT x=0;x<W;x++) {
        if((y>=170 || (y>=155 && (x%23)<9)) || x<85) {
            f.depth[y*W+x]=.10f;
            f.rgb[y*W+x]=red;
        }
    }
    f.upload();
    for(float ipd:{-.032f,.032f}) {
        auto view=pose(ipd);
        view.position[1]=2.5f;
        native[188*W+230]=.016f;
        const auto frame=f.render(view,native,true,true,W,H,false,true,nullptr,false,nullptr,false,true);
        for(UINT y=158;y<204;y+=2) for(UINT x=150;x<380;x+=3)
            expect(frame.at(x,y)==blue,"A below-horizon opening retained the original railing");
        expect(frame.at(230,188)==cyan,"Backdrop overwrote a solid");
        expect(frame.at(50,182)!=blue && frame.at(252,248)!=blue,
               "A wall or floor without far depth received sky");
    }
    // An atmospheric layer can be drawn between the opaque and surface
    // signals depending on command order. Only source coverage at the
    // projected far plane is positive evidence, never the clear sentinel.
    f.frame=saved;
    std::fill(f.depth.begin(),f.depth.end(),1.f);
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    f.frame.opaqueColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    std::vector<float> coverage(W*H,1.f),linked(W*H,1.f);
    for(UINT y=45;y<=82;y++) for(UINT x=100;x<=400;x++) {
        const auto p=y*W+x;
        f.rgb[p]=green;
        if(x<300) coverage[p]=1.f-.08f/v.zFar;
        if(x>200 && x<300) linked[p]=coverage[p];
    }
    f.frame.surfaceColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,f.rgb.data());
    f.upload();
    auto src=f.input(DXGI_FORMAT_R32_FLOAT,coverage.data());
    auto eye=f.input(DXGI_FORMAT_R32_FLOAT,linked.data());
    expect(f.lit.separate(f.ctx.Get(),f.frame,src.Get(),1.f,-.08f,eye.Get()),"Backdrop separation");
    std::fill(native.begin(),native.end(),0.f);
    auto output=f.render(pose(),native,true,true,W,H,false,false,nullptr,false,nullptr,false,true);
    expect(output.at(140,62)==green && output.at(245,62)==blue && output.at(345,62)==blue,
           "Far layer lost or native or unknown effects assigned to the sky");
    f.frame=saved;
    std::puts("PASS: below-horizon sky behind a foreground edge and measured far-layer ownership.");
}
// A projected finite occluder sits behind the translated eye. The only
// opening is visible between the halfway point of the projected ray and
// the eye. Require this to work in both eyes without using the point
// where every ray meets or borrowing old sky from another capture.
void nearSky(Fixture& f) {
    const auto saved=f.frame;
    auto& v=f.frame.info;
    f.frame.separated=true;
    v.sequence=1800;v.capturedMs=950000;
    v.camera={};v.camera.up[1]=v.camera.front[2]=1;
    std::vector<float> native(W*H);
    auto run=[&](bool nearOpening,bool convergence) {
        ++v.sequence;++v.generation;v.capturedMs+=16000;
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
            const bool clear=y<66 || (nearOpening && x>=290 && x<319 && y>=157 && y<174)
                || (convergence && x>=247 && x<=253 && y>=147 && y<=153);
            f.rgb[y*W+x]=clear?blue:red;
            f.depth[y*W+x]=clear?1.f:.04f;
        }
        f.upload();
        unsigned count=0;
        for(float x:{-.032f,.032f}) {
            auto view=pose(x);
            view.position[2]=-10;
            const auto eye=f.render(view,native,true,true,W,H,false,true,nullptr,false,nullptr,false,true);
            for(unsigned row=185;row<=196;++row) for(unsigned col=410;col<=430;++col) {
                if(eye.at(col,row)==blue) ++count;
                else expect(eye.at(col,row)==cyan,"Source wall contaminated an empty eye");
            }
            expect(eye.at(65,191)==cyan && eye.at(420,272)==cyan,
                   "A wall or floor was painted through an unrelated opening");
        }
        return count;
    };
    constexpr unsigned both=2u*12u*21u;
    const unsigned restored=run(true,false);
    native[191*W+420]=.016f;
    const unsigned protectedCount=run(true,false);
    native[191*W+420]=0;
    const unsigned closed=run(false,false);
    const unsigned shared=run(false,true);
    std::printf("Sky behind closer objects: %u/%u clear, %u after stereo obstruction, %u closed, %u at convergence.\n",
                restored,both,protectedCount,closed,shared);
    expect(restored==both && protectedCount==both-2 && !closed && !shared,
           "Wrong background support at an occlusion boundary");
    f.frame=saved;
}
void skySilhouette(Fixture& f) {
    std::fill(f.depth.begin(),f.depth.end(),1.f);
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    for(UINT y=0;y<H;++y) for(UINT x=245;x<=255;++x) {
        f.depth[y*W+x]=.01f; f.rgb[y*W+x]=red;
    }
    f.upload();
    std::vector<float> eye(W*H);
    auto view=[&](float x){return f.render(pose(x),eye,true,true,W,H,false,true,nullptr,false,nullptr,false,true);};
    expect(view(.09f).at(250,55)==blue && view(-.09f).at(250,55)==blue,"Black displaced sky silhouette");
    eye[55*W+250]=.08f;
    expect(view(.09f).at(250,55)==cyan,"Sky replaced native foreground");
}
void stereo(Fixture& f) {
    // A near red panel hides the center of a blue wall. Only the source
    // renderer has final colors. Eye depth reveals a strip of the hidden wall.
    for(UINT y=110;y<190;++y) for(UINT x=230;x<270;++x) {
        f.rgb[y*W+x]=red;
        f.depth[y*W+x]=.02f;
    }
    f.upload();
    for(int side:{-1,1}) {
        auto eye=pose(side*.032f);
        std::vector<float> d(W*H,.08f/8);
        for(UINT y=110;y<190;++y)
            for(int x=230-side*4;x<270-side*4;++x) d[y*W+x]=.08f/2;
        std::fill_n(d.begin(),W*30,0.f); // deliberate missing geometry
        const auto verified=f.render(eye,d);
        const auto hybrid=f.render(eye,d,true);
        expect(verified.at(200,10)==cyan && hybrid.at(200,10)==blue,"Reconstruction toggle");
        for(int x=220;x<280;++x) {
            const bool nearPanel=x>=230-side*4 && x<270-side*4;
            const bool hidden=x>=230-side && x<270-side;
            const auto expected=nearPanel?red:(hidden?cyan:blue);
            expect(verified.at(x)==expected && hybrid.at(x)==expected,"Occlusion, disparity or material fallback");
        }
    }
    // A validated edge sample must not blend the neighboring panel's light.
    std::vector<float> d(W*H,.08f/2);
    expect(f.render(pose(-.035f),d).at(234)==red,"Foreground picked up background at a subpixel edge");
    const std::vector<float> half((W/2)*(H/2),.08f/2);
    expect(f.render(pose(),half,false,true,W/2,H/2).at(125,75)==red,"Scaled eye depth");
    std::puts("PASS: 8 px stereo shift, native disocclusions, optional hole fill, depth edges and resize.");
}
void turns(Fixture& f) {
    // A stationary plane four metres from the source. Eye axial depths under
    // yaw must transform back to four metres before scene-depth comparison.
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        f.depth[y*W+x]=.04f;
        f.rgb[y*W+x]=0xff000000u | (x/2) | ((y/2)<<8);
    }
    f.upload();
    auto eye=pose(.12f);
    constexpr float angle=.24f;
    eye.orientation[1]=std::sin(angle*.5f);
    eye.orientation[3]=std::cos(angle*.5f);
    eye.position[1]=.04f;
    eye.position[2]=-.06f;
    eye.left=-.92f;eye.right=1.03f;
    std::vector<float> d(W*H);
    for(UINT x=0;x<W;++x) {
        const double sx=eye.left+(eye.right-eye.left)*(x+.5)/W;
        const double fwd=std::cos(angle)+sx*std::sin(angle);
        for(UINT y=0;y<H;++y) d[y*W+x]=float(.08*fwd/3.94);
    }
    const auto result=f.render(eye,d);
    for(UINT x:{160u,260u,360u}) for(UINT y:{80u,120u,190u}) {
        const double sx=eye.left+(eye.right-eye.left)*(x+.5)/W;
        const double sy=eye.up+(eye.down-eye.up)*(y+.5)/H;
        const double t=3.94/(std::cos(angle)+sx*std::sin(angle));
        const double u=250+250*(.12+t*(sx*std::cos(angle)-std::sin(angle)))/4;
        const double v=150-250*(.04+t*sy)/4;
        const auto c=result.at(x,y);
        expect(std::abs(double(c&255)-u/2)<2 && std::abs(double((c>>8)&255)-v/2)<2,
               "Rotated asymmetric eye disagreed with source ray");
    }
    auto rear=pose();
    rear.orientation[1]=1;rear.orientation[3]=0;
    expect(f.render(rear,d,true).at(250)==cyan,"Rear borrowed forward light");
    auto shaded=f.render(rear,d,true,true,W,H,true).at(250);
    expect(shaded!=cyan && shaded!=0 && (shaded&255)>10 && (shaded&255)<180,"Missing neutral shading");
    std::fill(d.begin(),d.end(),0.f);
    expect(f.render(rear,d,true).at(250)==cyan,"Rear hole received forward imagery");
    std::puts("PASS: asymmetric lens, translation, eye-depth rotation and unsupported rear directions.");
}
void missingForeground(Fixture& f) {
    // The replay contains only an 8 m wall. A green panel at 2 m exists
    // exclusively in the completed scene. Its edges must move by four px
    // in opposite directions, without painting the newly exposed strip.
    std::fill(f.depth.begin(),f.depth.end(),.08f);
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    for(UINT y=110;y<190;++y) for(UINT x=230;x<270;++x) {
        f.depth[y*W+x]=.02f;
        f.rgb[y*W+x]=green;
    }
    f.upload();
    std::vector<float> native(W*H,.08f/8);
    for(int side:{-1,1}) {
        const auto e=pose(side*.032f);
        const auto verified=f.render(e,native);
        const auto hybrid=f.render(e,native,true);
        expect(verified.at(250)==cyan,"Verification mode borrowed a missing object");
        for(int x=220;x<280;++x) {
            const bool foreground=x>=230-side*4 && x<270-side*4;
            const bool hidden=x>=230-side && x<270-side;
            expect(hybrid.at(x)==(foreground?green:hidden?cyan:blue),
                   "Missing foreground failed stereo shift or obscured a disocclusion");
        }
    }
    std::fill(native.begin(),native.end(),.08f);
    expect(f.render(pose(),native,true).at(250)==cyan,"Scene overrode a closer native fragment");
    std::fill(native.begin(),native.end(),.08f/2.03f);
    expect(f.render(pose(),native,true).at(250)==cyan,"Near tie incorrectly replaced native geometry");
    // Translating toward the plane by 0.5 m brings the green panel to 1.5 m.
    auto closer=pose();
    closer.position[2]=-.5f;
    std::fill(native.begin(),native.end(),.08f/1.8f);
    expect(f.render(closer,native,true).at(250)==green,"Compared source depth directly with eye depth");
    std::puts("PASS: missing foreground, native occluder, guarded near tie and axial translation.");
}
// Surfaces which only the finished game picture knows, seen from another
// place and with four times its pixels.
void closedSurfaces(Fixture& f) {
    constexpr UINT w=4*W,h=4*H;
    const std::vector<float> native(size_t(w)*h);
    auto clear=[&] {
        std::fill(f.depth.begin(),f.depth.end(),1.f);
        std::fill(f.rgb.begin(),f.rgb.end(),blue);
    };
    auto view=[&](float x,float zoom=1) {
        auto e=pose(x);
        e.left/=zoom;e.right/=zoom;e.up/=zoom;e.down/=zoom;
        f.upload();
        return f.render(e,native,true,true,w,h,false,false,nullptr,false,nullptr,false,true,true);
    };
    auto painted=[](uint32_t c,uint32_t want){return ((c^want)&0xffffffu)==0;};
    // A wall from 2 m to 6 m deep, leaning away from the game camera.
    clear();
    for(UINT y=80;y<220;++y) for(UINT x=200;x<300;++x) {
        const float t=(x+.5f-250)/250;
        f.depth[y*W+x]=3.f/(1+2.5f*t)/f.frame.info.zFar;
        f.rgb[y*W+x]=red;
    }
    for(float side:{-1.2f,.4f}) {
        const auto image=view(side);
        unsigned holes=0,solid=0;
        for(UINT y=100*4;y<200*4;++y) {
            UINT first=w,last=0;
            for(UINT x=0;x<w;++x) if(painted(image.at(x,y),red)) {first=std::min(first,x);last=x;}
            for(UINT x=first;x<=last && first<w;++x) painted(image.at(x,y),red)?++solid:++holes;
        }
        std::printf("Leaning wall from %.1f m aside, %u of %u pixels open.\n",side,holes,holes+solid);
        expect(solid>50000 && holes<=solid/1000,"A continuous surface is striped or dotted");
    }
    // Twigs of one pixel, and leaves of two sizes at two distances.
    clear();
    for(UINT y=100;y<200;++y) {
        for(UINT x=100;x<200;x+=5) {f.depth[y*W+x]=.03f;f.rgb[y*W+x]=red;}
        for(UINT x=280;x<320;++x) {
            const bool nearer=x<300;
            f.depth[y*W+x]=nearer?.02f:.05f;
            f.rgb[y*W+x]=nearer?green:yellow;
        }
    }
    const auto twigs=view(-.3f);
    unsigned width=0,thickest=0,run=0;
    for(UINT x=0;x<w;++x) {
        if(painted(twigs.at(x,600),red)) {++width;thickest=std::max(thickest,++run);}
        else run=0;
    }
    std::printf("Twenty twigs of one source pixel (4) are %u pixels wide, the thickest %u.\n",width,thickest);
    expect(width>=20 && width<=80 && thickest<=4,"Twigs vanished or became thicker than their source pixel");
    // From the other side a gap opens between the leaves. The near one
    // moves by 37.5 source pixels, the far one by 15.
    const auto leaves=view(.3f);
    unsigned nearEnd=0,farStart=w,mixed=0;
    for(UINT x=0;x<w;++x) {
        const auto c=leaves.at(x,600);
        if(painted(c,green)) nearEnd=std::max(nearEnd,x);
        else if(painted(c,yellow)) farStart=std::min(farStart,x);
        else if(!painted(c,red) && !painted(c,blue) && !painted(c,cyan)) ++mixed;
    }
    std::printf("Leaves at 2 m and 5 m: near one ends at %u, far one starts at %u, %u mixed.\n",nearEnd,farStart,mixed);
    expect(nearEnd>=1047 && nearEnd<=1051 && farStart>=1138 && farStart<=1141 && !mixed,
           "Two leaves at different depth were joined or mixed");
    // Colour runs smoothly over a wall instead of in squares of 4 pixels.
    clear();
    for(UINT y=100;y<200;++y) for(UINT x=235;x<265;++x) {
        f.depth[y*W+x]=.04f;f.rgb[y*W+x]=0xff000000u|((x-234)*8*0x010101u);
    }
    const auto ramp=view(0);
    int largest=0;
    for(UINT x=945;x<1055;++x)
        largest=std::max(largest,std::abs(int(ramp.at(x+1,600)&255)-int(ramp.at(x,600)&255)));
    std::printf("Steps of 8 between source pixels are at most %d in the eye.\n",largest);
    expect(largest>0 && largest<=4,"Source pixels are visible as squares");
    // The edge of a flat square may grow by half a source pixel at most.
    clear();
    for(UINT y=120;y<180;++y) for(UINT x=220;x<280;++x) {f.depth[y*W+x]=.04f;f.rgb[y*W+x]=red;}
    const auto square=view(0);
    UINT left=w,right=0,top=h,bottom=0;
    for(UINT y=0;y<h;++y) for(UINT x=0;x<w;++x) if(painted(square.at(x,y),red)) {
        left=std::min(left,x);right=std::max(right,x);top=std::min(top,y);bottom=std::max(bottom,y);
    }
    std::printf("Square 880..1119, 480..719 is drawn at %u..%u, %u..%u.\n",left,right,top,bottom);
    expect(left>=878 && left<=881 && right<=1121 && right>=1118 && top>=478 && top<=481 && bottom<=721 && bottom>=718,
           "The outline of a surface moved by more than half a source pixel");
    std::puts("PASS: closed leaning surfaces, twigs, separate leaves and outlines in the gap fill.");
}
void protectNativeFloor(Fixture& f) {
    // The floor is 1.608 m below the eyes, exactly 4 m ahead at row 250.
    // A yellow particle leaves opaque depth untouched. A false nearer
    // occluder has its own 2 m depth. Neither belongs on the native floor.
    std::vector<float> native(W*H,.08f/8);
    std::fill(f.depth.begin(),f.depth.end(),1.f);
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    for(UINT y=160;y<H;++y) {
        const float z=1.608f*250.f/(y+.5f-150.f);
        for(UINT x=0;x<W;++x) {
            const auto i=y*W+x;
            native[i]=.08f/z;
            f.depth[i]=z/f.frame.info.zFar;
            if(x>=150 && x<190) f.rgb[i]=yellow;
            if(x>=250 && x<320) {
                f.depth[i]=2.f/f.frame.info.zFar;
                f.rgb[i]=green;
            }
            if(x>=390) f.rgb[i]=red;
            if(x>=350 && x<420) native[i]=0; // Real hole across a color boundary.
        }
    }
    f.upload();
    for(int lean:{0,10}) for(int side:{-1,1}) {
        // 64 mm IPD and a 16 cm head translation, expressed in floor pixels.
        const int shift=lean+side*2;
        const auto eye=pose(shift*.016f);
        const auto hybrid=f.render(eye,native,true);
        expect(hybrid.at(168,250)==yellow && hybrid.at(280,250)==green,
               "Control failed to reproduce particle and foreground contamination");
        const auto gaps=f.render(eye,native,true,true,W,H,false,true,nullptr,false,nullptr,true,true);
        for(size_t i=0;i<native.size();++i)
            expect(native[i]==0 || gaps.rgb[i]==cyan,"Gap fill changed a native surface");
        expect(gaps.at(388-shift,250)==blue && gaps.at(391-shift,250)==red,
               "Gap fill lost floor color, head translation or stereo disparity");
    }
    std::puts("PASS: gap fill protects native floor from particles and nearer color in both moving eyes.");
}
void recoverMissingObject(Fixture& f) {
    std::vector<float> native(W*H,.08f/10);
    std::fill(f.depth.begin(),f.depth.end(),.10f);
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    for(UINT y=100;y<200;++y) for(UINT x=160;x<340;++x) {
        f.rgb[y*W+x]=red;
        f.depth[y*W+x]=.04f;
        if(x>270 && x<290) native[y*W+x]=.08f/2;
        if(x>300 && x<320) f.depth[y*W+x]=1.f;
    }
    f.upload();
    expect(f.render(pose(),native,true,true,W,H,false,false,nullptr,false,nullptr,false,true).at(250)==cyan,
           "Original hole fill cannot see missing foreground over a wall");
    for(int side:{-1,1}) {
        auto eye=pose(side*.032f);
        const auto recovered=f.render(eye,native,true,true,W,H,false,false,nullptr,false,nullptr,false,true,true);
        expect(f.lit.denseActive(),"Full source depth scan unavailable");
        expect(recovered.at(250)==red && recovered.at(125)==cyan && recovered.at(280)==cyan &&
               recovered.at(310)==cyan,"Missing object, matched wall, nearer occluder or sky failed");
        expect(recovered.at(159-2*side)==cyan && recovered.at(161-2*side)==red,
               "Missing foreground lost stereo disparity");
        eye.position[2]=-2;
        std::vector<float> closer(W*H,.08f/8);
        const auto moved=f.render(eye,closer,true,true,W,H,false,false,nullptr,false,nullptr,false,true,true);
        expect(moved.at(68-4*side)==cyan && moved.at(72-4*side)==red,
               "Recovered surface did not move with the eye");
    }
    std::puts("PASS: foreground over a wall recovered in both eyes with head translation, occlusion and sky rejection.");
}
// A thin moving foreground may be present in the eye one sample to the
// side of the source projection. Distinguish this from an unsubmitted
// object, a clear eye pixel, and something in front of the proposed hit.
void contourCoverage(Fixture& f) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=20;
    info.sequence=602;info.capturedMs=107000;info.generation=46;
    f.frame.separated=true;
    auto tex=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&target),"Contour reference target");
    std::vector<uint32_t> neutral(W*H,0xff505050);
    constexpr float front=.08f/4,wall=.08f/10;
    std::vector<float> reference(W*H,wall);
    std::fill(f.depth.begin(),f.depth.end(),.10f);
    std::fill(f.rgb.begin(),f.rgb.end(),gray);
    // Replayed blade, unobserved blade, missed blade with a nearby native
    // sample, blade over empty sky, hidden blade, and a wide unobserved post.
    for(UINT y=64;y<236;++y) for(UINT x=0;x<W;++x) {
        if(x!=120 && x!=155 && x!=190 && x!=225 && x!=260 && x!=366 && (x<295 || x>=335)) continue;
        f.rgb[y*W+x]=green;
        f.depth[y*W+x]=.04f;
        if(x==120 || x==225) reference[y*W+x]=front;
    }
    // The source sees a one-texel diagonal, three isolated coverage
    // samples, and a staircase. No corresponding neutral-view depth
    // exists. Test the actual projected winners, including a clear gap.
    auto put=[&](UINT x,UINT y) {
        f.depth[y*W+x]=.04f;
        f.rgb[y*W+x]=green;
    };
    for(UINT i=0;i<=54;++i) {
        put(400+i,90+i);
        put(455-i,156+i);
    }
    put(414,133);
    put(420,141);
    put(408,186);
    for(UINT i=0;i<30;++i) put(402+i,212+i/2);
    f.upload();
    auto z=f.input(DXGI_FORMAT_R32_FLOAT,reference.data());
    expect(f.lit.measureReference(f.ctx.Get(),target.Get(),W,H,f.frame,[&](auto* rt,const Eye&) {
        ComPtr<ID3D11Resource> out;rt->GetResource(&out);
        f.ctx->UpdateSubresource(out.Get(),0,nullptr,neutral.data(),W*4,0);
        return z.Get();
    }),"No contour reference");
    for(int sign:{-1,1}) {
        const int shift=-2*sign;
        const auto view=pose(sign*.032f);
        std::vector<float> eye(W*H,wall),actual;
        for(UINT y=64;y<236;++y) {
            eye[y*W+120+shift+sign]=front;
            eye[y*W+190+shift-sign]=front;
            eye[y*W+225+shift]=0;
            eye[y*W+260+shift]=.08f/2;
            // A one-sample wire immediately in front of a *flat* panel.
            // Proximity alone cannot prove the wire was rendered.
            for(int x=355;x<=377;++x) eye[y*W+x]=.08f/4.35f;
        }
        eye[141*W+420+shift]=0;
        for(int y=175;y<195;++y)
            for(int x=398;x<418;++x) eye[y*W+x]=.08f/4.35f;
        f.inspectDepth=&actual;
        f.render(view,eye,true,true,W,H,false,true,nullptr,false,nullptr,
                 false,true,true,true,sign<0?0:1,false,neutral.data());
        f.inspectDepth=nullptr;
        expect(f.lit.denseActive(),"No dense recovery for contour test");
        for(UINT y=70;y<230;++y) {
            auto is=[&](int x,float d){return std::abs(actual[y*W+x+shift]-d)<1.e-6f;};
            expect(is(120,wall) && is(120+sign,front),"Replayed blade doubled over the native background");
            expect(is(155,front),"A genuinely missing thin object was rejected");
            expect(is(190,wall) && is(190-sign,front),"A shifted eye edge was duplicated");
            expect(is(225,front),"A mark blocked filling an empty eye pixel");
            expect(is(260,.08f/2),"Contour crossed an occluder");
            expect(is(366,front),"Depth proximity alone removed an unobserved wire");
            expect(is(295,front) && is(315,front) && is(334,front),"Unobserved post lost its edges or interior");
        }
        auto surface=[&](int x,int y,float d) {
            return std::abs(actual[y*W+x+shift]-d)<1.e-6f;
        };
        for(int i=1;i<54;++i) {
            expect(surface(400+i,90+i,front),"Unobserved diagonal strand lost its middle");
            expect(surface(455-i,156+i,front),"Unobserved reverse diagonal was rejected");
        }
        for(int i=1;i<29;++i)
            expect(surface(402+i,212+i/2,front),"A rasterized shallow wire lost its continuity");
        expect(surface(414,133,wall),"A lone foreground sample overwrote intact eye geometry");
        expect(surface(408,186,.08f/4.35f),"An unconfirmed speck jumped onto a close wall");
        expect(surface(420,141,front),"An isolated sample failed to repair an actual gap");
    }
    f.frame=saved;
    std::puts("PASS: both eyes distinguish displaced cutouts, unobserved geometry, clear gaps and occluders.");
}
void recoverVisibleSide(Fixture& f) {
    std::vector<float> native(W*H,.08f/8);
    std::fill(f.rgb.begin(),f.rgb.end(),red);
    // Steep X and Y planes include an edge too oblique to bridge pixels.
    // For example 1/Z = 1 + 4 X/Z crosses the observer's X axis at .25 m.
    // The third case looks back through a flat sheet from a metre beyond it.
    for(int axis=0;axis<3;++axis) {
        std::fill(f.depth.begin(),f.depth.end(),1.f);
        for(unsigned j=0;j<140;++j) for(unsigned i=0;i<90;++i) {
            const unsigned x=axis==1?180+j:194+i;
            const unsigned y=axis==1?94+i:80+j;
            const float ray=axis==2?0:(float(i)-55.5f)/250;
            f.depth[y*W+x]=1/((1+4*ray)*f.frame.info.zFar);
        }
        f.upload();
        for(float ipd:{-.032f,.032f}) for(bool dense:{false,true}) {
            auto paint=[&](const Eye& eye) {
                return f.render(eye,native,true,true,W,H,false,false,nullptr,false,
                                nullptr,false,true,true,dense);
            };
            Eye eye=pose(ipd);
            const auto front=paint(eye);
            expect(std::count(front.rgb.begin(),front.rgb.end(),red)>6800,
                   "Lost front-facing source sheet or half its triangles");
            if(axis==0) eye.position[0]+=.5f;
            if(axis==1) eye.position[1]=-.5f;
            if(axis==2) {
                eye.position[2]=-2;
                eye.orientation[1]=1;
                eye.orientation[3]=0;
            }
            const auto rear=paint(eye);
            expect(std::count(rear.rgb.begin(),rear.rgb.end(),cyan)==W*H,
                   "Recovered the monitor's colour on the back of a plane");
        }
    }
    std::puts("PASS: both eyes recover horizontal, vertical and tilted surfaces only on the observed side.");
}
void thinGeometry(Fixture& f) {
    // A row of one-pixel-wide slats falls between every grid sample.
    // No actual material, shader, object type or mesh is registered.
    std::fill(f.depth.begin(),f.depth.end(),.10f);
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    std::vector<float> native(W*H,.08f/10);
    for(UINT y=100;y<200;++y) for(UINT x=151;x<351;x+=2) {
        f.rgb[y*W+x]=red; f.depth[y*W+x]=.04f;
    }
    f.upload();
    for(unsigned i=0;i<2;++i) {
        const int shift=i?-2:2;
        const auto eye=pose(i?.032f:-.032f);
        auto scan=[&](bool dense){return f.render(eye,native,true,true,W,H,false,false,
            nullptr,false,nullptr,false,true,true,dense,i);};
        const auto sparse=scan(false);
        expect(!std::count(sparse.rgb.begin(),sparse.rgb.end(),red),"Grid control caught a slat");
        const auto result=scan(true);
        expect(f.lit.denseActive(),"Full depth scan fell back");
        unsigned redPixels=0;
        for(int y=0;y<int(H);++y) for(int x=0;x<int(W);++x) {
            const int sx=x-shift;
            const bool hit=sx>=151 && sx<351 && (sx&1) && y>=100 && y<200;
            if(result.at(x,y)==red) ++redPixels;
            expect(result.at(x,y)==(hit?red:cyan),"Lost thin surface or disturbed native wall");
        }
        // The readback in render has completed the GPU query by now.
        scan(true);
        expect(f.lit.repairedPerMille(i)==67,"Incorrect repaired eye area");
        std::printf("PASS: eye %u. Sparse 0, dense %u of 10000 slat pixels, native wall preserved.\n",i,redPixels);
    }
    std::fill(f.depth.begin(),f.depth.end(),.1f); f.upload();
    const auto cleared=f.render(pose(),native,true,true,W,H,false,false,nullptr,false,nullptr,false,true,true);
    expect(std::count(cleared.rgb.begin(),cleared.rgb.end(),cyan)==W*H,"Prior geometry leaked into next frame");
}
void farPlane(Fixture& f) {
    std::fill(f.depth.begin(),f.depth.end(),1.0002f);
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    const float probes[]{.998f,1.f,1.01f,1.02f,0,-1,std::numeric_limits<float>::infinity(),
                         std::numeric_limits<float>::quiet_NaN()};
    for(UINT y=0;y<H;++y)
        for(UINT i=0;i<8;++i) f.depth[y*W+20+40*i]=probes[i];
    f.upload();
    std::vector<float> native(W*H,0);
    const auto sky=f.render(pose(),native,true);
    for(UINT i=0;i<8;++i)
        expect(sky.at(20+40*i)==(i<3?blue:cyan),"Far depth tolerance or invalid sky sample");
    expect(sky.at(400)==blue && f.render(pose(),native).at(400)==cyan,"Sky requires hybrid mode");
    auto wide=pose();
    wide.left=-2;wide.right=2;
    auto edges=f.render(wide,native,true);
    expect(edges.at(10)==cyan && edges.at(250)==blue && edges.at(490)==cyan,"Sky wrapped beyond source lens");
    std::fill(native.begin(),native.end(),.08f/7);
    expect(f.render(pose(),native,true).at(400)==cyan,"Sky obscured valid native geometry");
    std::puts("PASS: bounded far-plane sky, invalid depths, source limits and foreground protection.");
}
void softenedEdges(Fixture& f) {
    auto wide=pose();
    wide.up=1;wide.down=-1;wide.left=-1.5f;wide.right=1.5f;
    std::vector<float> native(W*H,0);
    auto render=[&](const Eye& eye) {return f.render(eye,native,true,true,W,H,false,true);};
    std::fill(f.depth.begin(),f.depth.end(),1.000078f);
    std::fill(f.rgb.begin(),f.rgb.end(),blue);
    // A foreground object on the upper edge has no place in a sky estimate.
    // A separate wide obstruction blocks all evidence along the right side.
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        if((x>=246 && x<=254 && y<30) || x>W*3/4) {
            f.depth[y*W+x]=.02f;
            f.rgb[y*W+x]=red;
        }
    }
    f.upload();
    expect(f.render(wide,native,true).at(250,10)==cyan,"Default sky escaped the lens");
    expect(f.render(wide,native,false,true,W,H,false,true).at(250,10)==cyan,"Sky requires hybrid mode");
    auto sky=render(wide);
    expect(sky.at(250,10)==blue && sky.at(10,100)==blue,"Missing supported top or side sky");
    expect(sky.at(250,65)==red,"Replaced in-lens edge occluder");
    expect(sky.at(490,100)==cyan && sky.at(10,200)==cyan && sky.at(250,290)==cyan,
           "Invented sky beyond a wall, below the midline or underfoot");
    for(int side:{-1,1}) {
        auto translated=wide;
        translated.position[0]=side*.032f;
        translated.position[1]=.1f;
        expect(render(translated).at(250,10)==blue,"Sky moved with a translated eye");
    }
    auto pitched=pose();
    pitched.orientation[0]=std::sin(.4f);
    pitched.orientation[3]=std::cos(.4f);
    expect(render(pitched).at(250)==blue,"Pitch did not sample sky in camera space");
    auto high=wide;
    high.up=3;
    auto highSky=render(high);
    for(UINT y=0;y<100;++y)
        expect(highSky.at(250,y)==blue,"Hard cutoff above the local sky band");
    auto back=wide;
    back.orientation[1]=1;back.orientation[3]=0;
    auto rearSky=render(back);
    expect(rearSky.at(250,10)==blue && rearSky.at(250,200)==cyan,"Backdrop crossed the horizon");
    auto transition=(rearSky.at(250,138)>>8)&255;
    expect(transition>20 && transition<245,"Backdrop stopped abruptly at the horizon");
    std::fill(native.begin(),native.end(),.08f/4);
    expect(render(wide).at(250,10)==cyan && render(back).at(250,10)==cyan,"Sky overwrote native geometry");
    // A single narrow skylight provides enough evidence nearby, but cannot
    // establish an outdoor backdrop. The ceiling must remain opaque.
    std::fill(native.begin(),native.end(),0.f);
    std::fill(f.depth.begin(),f.depth.end(),.04f);
    std::fill(f.rgb.begin(),f.rgb.end(),red);
    for(UINT y=0;y<30;++y) for(UINT x=235;x<265;++x) {
        f.depth[y*W+x]=1.f;
        f.rgb[y*W+x]=blue;
    }
    f.upload();
    expect(render(back).at(250,10)==cyan && render(high).at(250,10)==cyan,
           "Narrow skylight incorrectly opened a broad backdrop");
    expect(render(wide).at(250,10)==blue,"Skylight lost local sky color");
    // Invalidate the entire sky except a one-pixel strip. Reusing the same
    // private device must not reuse any previous frame's sky evidence.
    std::fill(native.begin(),native.end(),0.f);
    std::fill(f.depth.begin(),f.depth.end(),std::numeric_limits<float>::quiet_NaN());
    std::fill_n(f.depth.begin(),W,1.f);
    f.upload();
    expect(render(wide).at(250,10)==cyan,"Thin or stale evidence created sky");
    std::fill(f.depth.begin(),f.depth.end(),.04f);
    std::fill(f.rgb.begin(),f.rgb.end(),red);
    f.upload();
    expect(render(pose()).at(0)==red,"Missing foreground became transparent at the lens boundary");
    std::fill(native.begin(),native.end(),.08f/4);
    const auto lit=render(pose());
    auto pixel=lit.at(8);
    expect((lit.at(0)&255)<20 && (pixel&255)>130 && (pixel&255)<230 && ((pixel>>8)&255)>130 &&
           (pixel>>24)==255 && lit.at(30)==red,"Lighting did not fade into the native material");
    std::puts("PASS: local far-only sky, stereo translation, pitch, occlusion, bounds and lighting feather.");
}
void aerialPerspective(Fixture& f) {
    std::fill(f.depth.begin(),f.depth.end(),1.000078f);
    std::fill(f.rgb.begin(),f.rgb.end(),red);
    for(UINT y=100;y<200;++y) for(UINT x=220;x<280;++x) {
        f.depth[y*W+x]=.6f;
        f.rgb[y*W+x]=green;
    }
    f.upload();
    auto rear=pose();
    rear.orientation[1]=1;rear.orientation[3]=0;
    std::vector<float> d(W*H,0);
    auto render=[&](const Eye& eye) {
        return f.render(eye,d,false,true,W,H,false,false,nullptr,false,nullptr,true);
    };
    auto empty=render(rear);
    expect(std::all_of(empty.rgb.begin(),empty.rgb.end(),[](uint32_t c){return c==cyan;}),
           "Aerial perspective painted clear eye pixels");
    std::fill(d.begin(),d.end(),.08f/3);
    expect(render(rear).at(250)==cyan,"Haze altered a nearby surface");
    std::fill(d.begin(),d.end(),.08f/24);
    expect(f.render(rear,d).at(250)==cyan,"Haze enabled by default");
    const auto mid=render(rear).at(250);
    std::fill(d.begin(),d.end(),.08f/60);
    const auto front=render(pose());
    expect(front.at(250)==green && front.at(180)==cyan,"Haze modified in-lens lighting or disocclusion");
    std::fill(d.begin(),d.end(),.08f/250);
    const auto farTint=render(rear).at(250);
    expect((mid&255)>20 && (farTint&255)>(mid&255) && (farTint&255)<135 &&
           ((farTint>>8)&255)>220 && ((farTint>>16)&255)>220 && (farTint>>24)==255,
           "Distant haze lost its measured tint, distance dependence or material detail");
    std::fill(f.depth.begin(),f.depth.end(),.1f);
    f.upload();
    expect(render(rear).at(250)==cyan,"Interior reused stale outdoor haze");
    std::puts("PASS: measured aerial tint, depth response, occlusion, clear pixels and interior fallback.");
}
void panoramaLighting(Fixture& f) {
    PanoramaStereo views;
    views.init(f.device.Get());
    const CameraDelta identity{{1,0,0,0,1,0,0,0,1},{}};
    // Source axes in the original LH observer frame: facing +X, right -Z.
    const CameraDelta right{{0,0,-1,0,1,0,1,0,0},{}};
    const CameraDelta diagonal{{.5f,0,-.8660254f,0,1,0,.8660254f,0,.5f},{}};
    auto turned=pose();
    turned.orientation[1]=-.70710678f;
    turned.orientation[3]=.70710678f;
    auto back=pose();
    back.orientation[1]=1;back.orientation[3]=0;
    auto plane=[&](uint32_t color,float z) {
        std::fill(f.depth.begin(),f.depth.end(),z);
        std::fill(f.rgb.begin(),f.rgb.end(),color);
        f.upload();
        return f.frame;
    };
    const auto primary=plane(red,.04f);
    const auto side=plane(green,.04f);
    const auto oblique=plane(blue,.04f*.8660254f);
    const auto nearer=plane(red,.02f*.8660254f);
    const auto sky=plane(yellow,1.000078f);
    const auto invalid=plane(yellow,std::numeric_limits<float>::quiet_NaN());
    std::vector<float> native(W*H,0);
    auto render=[&](const Eye& eye,bool fill=true,bool soften=false,bool accepted=true) {
        return f.render(eye,native,fill,accepted,W,H,false,soften,&views);
    };
    auto preserve=[&](const Eye& eye) {
        return f.render(eye,native,true,true,W,H,false,true,&views,true);
    };
    expect(render(pose(),true,false,false).at(250)==cyan,"Empty panorama altered target");
    expect(views.add(primary) && views.add(side,right) && views.add(nearer,identity),"Panorama views rejected");
    expect(render(pose()).at(250)==red,"Secondary overwrote valid primary");
    expect(render(turned).at(250)==green,"Off-axis capture missing");
    expect(preserve(pose()).at(250)==cyan && preserve(turned).at(250)==green,
           "Preserving primary interfered with an unrelated side capture");
    expect(render(turned,false).at(250)==cyan && render(back).at(250)==cyan,
           "Unobserved or disabled panorama hole received color");
    std::fill(native.begin(),native.end(),.08f/4);
    expect(render(turned,false).at(250)==green,"Off-axis mesh lost measured lighting");
    const auto softened=render(turned,true,true);
    expect((softened.at(0)>>16&255)>230 && softened.at(250)==green,"Panorama edge feather");
    std::fill(native.begin(),native.end(),.08f/2);
    expect(render(turned).at(250)==cyan,"Far capture overrode near geometry");
    std::fill(native.begin(),native.end(),.08f/8);
    expect(render(turned).at(250)==cyan,"Old foreground overrode a native mesh");
    expect(render(pose()).at(250)==red,"Primary missing foreground was lost");
    views.reset();
    // At a panel edge the 8 m wall agrees with its own reprojection, but
    // part of it is occluded by the 2 m object after the IPD shift.
    plane(blue,.08f);
    for(UINT y=0;y<H;++y) for(UINT x=230;x<270;++x) {
        f.depth[y*W+x]=.02f;
        f.rgb[y*W+x]=red;
    }
    f.upload();
    expect(views.add(f.frame) && views.add(side,right),"Primary occlusion setup");
    for(int sign:{-1,1}) {
        const auto e=pose(sign*.032f);
        const UINT edge=sign>0?227:272;
        expect(render(e,false).at(edge)==blue && render(e,true).at(edge)==red,
               "Valid background hid closer primary foreground at a stereo edge");
    }
    views.reset();
    std::fill(native.begin(),native.end(),0.f);
    expect(views.add(invalid) && views.add(side,identity) && preserve(pose()).at(250)==green,
           "Rejected primary fragment prevented recovery");
    views.reset();
    expect(views.add(invalid) && views.add(oblique,diagonal) && views.add(side,right),"Add overlap");
    expect(render(turned).at(250)==green,"Lower-angle quality won overlap");
    expect(views.add(nearer,diagonal) && render(turned).at(250)==red,"Occluded view won depth test");
    views.reset();
    auto skyOnly=[&](const Eye& eye) {
        return f.render(eye,native,true,true,W,H,false,true,&views,true,nullptr,false,false,false,true,2,true);
    };
    expect(views.add(primary) && views.add(sky,right),"Sky history setup");
    const auto rotatedSky=skyOnly(turned);
    expect(rotatedSky.at(250,65)==yellow && rotatedSky.at(250,225)==cyan && skyOnly(pose()).at(250,65)==cyan,
           "Sky history did not respect horizon or current cone");
    std::fill(native.begin(),native.end(),.08f/2);
    expect(skyOnly(turned).at(250,65)==cyan,"Sky history covered solid geometry");
    std::fill(native.begin(),native.end(),0.f);
    views.reset();
    expect(views.add(primary) && views.add(side,right) && skyOnly(turned).at(250,65)==cyan,"History wall became sky");
    views.reset();
    expect(views.add(sky,right) && render(turned).at(250)==yellow,"Lost observed secondary sky");
    expect(views.add(side,right) && render(turned).at(250)==green,"Sky won over measured geometry");
    std::fill(native.begin(),native.end(),.08f/2);
    expect(render(turned).at(250)==cyan,"Measured sky overrode native geometry");
    // A camera 40 cm right in its own frame. At 4 m, its red stripe
    // projects 25 pixels right, plus or minus 2 pixels of eye disparity.
    views.reset();
    auto translated=right;
    translated.translation[2]=-.4f;
    plane(green,.04f);
    for(UINT y=0;y<H;++y) for(UINT x=230;x<270;++x) f.rgb[y*W+x]=red;
    f.upload();
    expect(views.add(primary) && views.add(f.frame,translated),"Translated secondary rejected");
    for(int sign:{-1,1}) {
        auto eye=turned;
        eye.position[2]=sign*.032f;
        for(float depth:{0.f,.08f/4}) {
            std::fill(native.begin(),native.end(),depth);
            auto out=render(eye);
            for(int x=245;x<305;++x) {
                const bool stripe=x>=255-sign*2 && x<295-sign*2;
                expect(out.at(x)==(stripe?red:green),"Translated side stereo disparity or occlusion");
            }
        }
    }
    // Independent ray reference: turn slightly past the right camera,
    // use asymmetric tangents and move both cameras along all three axes.
    // The old camera sees a grid on z=4. Its right axis is -Z in the LH
    // anchor, hence positive Z in the headset's RH frame.
    views.reset();
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x)
        f.rgb[y*W+x]=0xff000000u | (x/2) | ((y/2)<<8);
    f.upload();
    translated.translation[0]=.7f;
    translated.translation[1]=.23f;
    translated.translation[2]=-.31f;
    expect(views.add(primary) && views.add(f.frame,translated),"Offset asymmetric view rejected");
    constexpr double angle=.14;
    auto e=pose(.1f);
    e.position[1]=.04f;
    e.position[2]=.02f;
    e.orientation[1]=float(-std::sin(.7853981633974483+.5*angle));
    e.orientation[3]=float( std::cos(.7853981633974483+.5*angle));
    e.left=-.92f;e.right=1.01f;e.down=-.56f;e.up=.58f;
    auto slope=[&](UINT x){return e.left+(e.right-e.left)*(x+.5)/W;};
    auto axial=[&](UINT x){return 4.6/(std::cos(angle)-slope(x)*std::sin(angle));};
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) native[y*W+x]=float(.08/axial(x));
    const auto grid=render(e,false);
    for(UINT x:{160u,250u,340u}) for(UINT y:{90u,140u,190u}) {
        const double dx=slope(x)*std::cos(angle)+std::sin(angle);
        const double dy=e.up+(e.down-e.up)*(y+.5)/H;
        const double u=250+250*(-.29+axial(x)*dx)/4;
        const double v=150-250*(-.19+axial(x)*dy)/4;
        const auto c=grid.at(x,y);
        expect(std::abs(double(c&255)-u/2)<2 && std::abs(double((c>>8)&255)-v/2)<2,
               "Panorama disagreed with independent asymmetric XYZ projection");
    }
    auto tooFar=right;
    tooFar.translation[0]=42.1f;
    expect(!views.add(side,tooFar) && !views.add(side,CameraDelta{}) && !views.add(side),
           "Invalid transform or duplicate primary accepted");
    auto missing=side;
    missing.depth.Reset();
    expect(!views.add(missing,right) && views.count()==2,"Invalid pair changed panorama");
    expect(views.add(side,right) && views.add(side,right) && views.add(side,right) &&
           !views.add(side,right) && views.count()==5,"Panorama retention limit");
    auto bad=turned;
    bad.orientation[3]=0;
    expect(render(bad,true,false,false).at(250)==cyan,"Invalid panorama pose altered target");
    views.reset();
    expect(!views.count(),"Panorama reset");
    std::puts("PASS: primary priority, measured side sky, angular overlap, native occlusion, translated stereo and caps.");
}
void viewReserve(Fixture& f,PanoramaStereo& views) {
    std::vector<float> native(W*H,.08f/4);
    auto save=[&](const Sample& input,Sample& output) {
        return ViewReserve::save(f.device.Get(),f.ctx.Get(),input,output);
    };
    auto resource=[](ID3D11ShaderResourceView* srv) {
        ComPtr<ID3D11Resource> r;
        srv->GetResource(&r);
        return r;
    };
    Sample reserved;
    for(auto format:{DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
                     DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB}) {
        const bool bgra=format==DXGI_FORMAT_B8G8R8A8_UNORM || format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        std::fill(f.rgb.begin(),f.rgb.end(),bgra?0xff802020u:0xff202080u);
        std::fill(f.depth.begin(),f.depth.end(),.04f);
        f.upload(format);
        Sample input=f.frame;
        input.info.sequence=42;
        input.info.generation=3;
        input.info.capturedMs=1492;
        input.info.camera.position[0]=2.3f;
        expect(input.color && save(input,reserved),"Reserve rejected valid bridge sample");
        expect(!reserved.color && reserved.info.sequence==42 && reserved.info.generation==3 &&
               reserved.info.capturedMs==1492 && reserved.info.camera.position[0]==2.3f,
               "Reserve retained HUD or lost frame metadata");
        auto color=resource(input.world.Get()),depth=resource(input.depth.Get());
        expect(color.Get()!=resource(reserved.world.Get()).Get() && depth.Get()!=resource(reserved.depth.Get()).Get(),
               "Reserve retained a mutable reader surface");
        // Simulate Bridge::Reader overwriting both surfaces before rendering.
        std::fill(f.rgb.begin(),f.rgb.end(),yellow);
        std::fill(f.depth.begin(),f.depth.end(),.01f);
        f.ctx->UpdateSubresource(color.Get(),0,nullptr,f.rgb.data(),W*4,0);
        f.ctx->UpdateSubresource(depth.Get(),0,nullptr,f.depth.data(),W*4,0);
        views.reset();
        expect(views.add(reserved),"Reserve incompatible with scene lighting");
        auto c=f.render(pose(),native,false,true,W,H,false,false,&views).at(250);
        expect(std::abs(int(c&255)-128)<=1 && std::abs(int((c>>8)&255)-32)<=1 &&
               std::abs(int((c>>16)&255)-32)<=1,"Reserve changed depth, channel order or transfer");
    }
    views.reset();
    expect(save(reserved,reserved) && reserved.world && reserved.depth && !reserved.color,
           "Replacing an in-place reserve failed");
    Sample invalid=f.frame;
    invalid.depth.Reset();
    expect(!save(invalid,reserved) && !reserved.world && !reserved.depth,"Reserve exposed stale depth");
    invalid=f.frame;
    invalid.info.width++;
    expect(!save(invalid,reserved),"Reserve accepted mismatched dimensions");
    invalid=f.frame;
    invalid.world=f.input(DXGI_FORMAT_R10G10B10A2_UNORM,f.rgb.data());
    expect(!save(invalid,reserved),"Reserve accepted ambiguous packed color");
    invalid=f.frame;
    invalid.info.zFar=std::numeric_limits<float>::infinity();
    expect(!save(invalid,reserved),"Reserve accepted invalid far distance");
    std::puts("PASS: independent world/depth reserve, HUD exclusion, SDR channels, alias safety and rejection.");
}
void orbitAndSeams(Fixture& f) {
    PanoramaStereo views;
    views.init(f.device.Get());
    std::vector<float> native(W*H,0);
    auto render=[&](const Eye& e,bool soften=true,bool preserve=false) {
        return f.render(e,native,true,true,W,H,false,soften,&views,preserve);
    };
    auto capture=[&](uint32_t color,float depth) {
        std::fill(f.rgb.begin(),f.rgb.end(),color);
        std::fill(f.depth.begin(),f.depth.end(),depth);
        f.upload();
        return f.frame;
    };
    const CameraDelta identity{{1,0,0,0,1,0,0,0,1},{}};
    auto shifted=identity;
    shifted.translation[0]=2;
    auto wide=pose();
    wide.left=-1.8f;wide.right=1.8f;
    // An old camera two metres right sees a four metre wall. Its finite
    // right border appears at eye slope 1.5 even though its infinity ray
    // stops at slope 1.0. Only the true foreground should extend beyond it.
    const auto wall=capture(green,.04f);
    expect(views.add(wall,shifted),"Orbit wall rejected");
    auto observed=render(wide);
    expect(observed.at(425)==green && observed.at(495)==cyan,"Orbit lost finite wall or stretched its edge");
    std::fill(native.begin(),native.end(),.08f/2);
    expect(render(wide).at(425)==cyan,"Orbit search overwrote native foreground");
    std::fill(native.begin(),native.end(),0.f);
    views.reset();
    // Axial reciprocal depth on a tilted plane is affine in image u.
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x)
        f.depth[y*W+x]=.01f/(.25f+.2f*((x+.5f)/W-.88f));
    f.upload();
    expect(views.add(f.frame,shifted) && render(wide).at(425)==green,"Orbit missed a sloping surface");
    views.reset();
    // Sky at infinity is a poor seed for an off-centre finite panel.
    const auto blueSky=capture(blue,1.000078f);
    for(UINT y=0;y<H;++y) for(UINT x=110;x<145;++x) {
        f.rgb[y*W+x]=red;
        f.depth[y*W+x]=.04f;
    }
    f.upload();
    expect(views.add(f.frame,shifted),"Translated panel rejected");
    const auto panel=render(pose());
    expect(panel.at(250)==red && panel.at(450)==blue,"Orbit panel lost against sky or escaped its silhouette");
    views.reset();
    const CameraDelta diagonal{{.5f,0,-.8660254f,0,1,0,.8660254f,0,.5f},{}};
    const auto redSky=capture(red,1.000078f);
    const auto redWall=capture(red,.04f);
    const auto blueWall=capture(blue,.04f);
    auto mixed=[](uint32_t c) {
        const UINT r=c&255,b=(c>>16)&255;
        return r>160 && r<210 && b>160 && b<210 && ((c>>8)&255)==0;
    };
    auto middle=pose();
    middle.orientation[1]=-.25881905f;
    middle.orientation[3]=.96592583f;
    expect(views.add(redSky,identity) && views.add(blueSky,diagonal),"Sky pair rejected");
    auto seam=render(middle);
    expect(seam.at(135)==red && seam.at(365)==blue && mixed(seam.at(249)) && mixed(seam.at(250)),
           "Misaligned observed sky seam");
    views.reset();
    expect(views.add(redSky) && views.add(blueSky,diagonal),"Primary sky pair rejected");
    const auto anchor=render(pose());
    expect(anchor.at(250)==red && mixed(anchor.at(486)) && render(pose(),false).at(486)==red,
           "Primary sky center or edge policy");
    const auto kept=render(pose(),true,true);
    const auto g=(kept.at(486)>>8)&255;
    expect(kept.at(250)==cyan && (kept.at(486)&255)==0 && g>160 && g<210,
           "Edge blend redrew preserved primary");
    views.reset();
    expect(views.add(redSky) && views.add(blueWall,diagonal) && render(pose()).at(486)==red,
           "Unrelated foreground contaminated primary sky");
    views.reset();
    std::fill(native.begin(),native.end(),.08f/4);
    expect(views.add(redWall,identity) && views.add(blueWall,identity) && mixed(render(pose()).at(250)),
           "Verified common surface did not blend lighting");
    views.reset();
    expect(views.add(redWall,identity) && views.add(capture(blue,.02f),identity) && render(pose()).at(250)==red,
           "Depth disagreement mixed unrelated lighting");
    std::puts("PASS: translated frustum, sloped depth, panel against sky, measured seams and occlusion.");
    viewReserve(f,views);

    // In a leveled rear view, pitching the game camera must not move the
    // horizon. Test both measured tint paths and the fade at +.082 slope.
    std::fill(native.begin(),native.end(),0.f);
    auto blocked=capture(red,.04f);
    auto clear=capture(blue,1.000078f);
    auto checkSky=[](const Image& eye) {
        expect(eye.at(250,90)==blue,"Rear sky ended above world horizon");
        expect(eye.at(250,175)==cyan,"Rear sky leaked under world horizon");
        unsigned mid=(eye.at(250,129)>>8)&255;
        expect(mid>=178 && mid<=192,"Rear sky fade moved with the source camera");
    };
    for(float pitch:{0.f,-.32f,.32f}) {
        good_render::Camera camera{};
        camera.front[1]=std::sin(pitch); camera.front[2]=std::cos(pitch);
        camera.up[1]=std::cos(pitch); camera.up[2]=-std::sin(pitch);
        blocked.info.camera=clear.info.camera=camera;
        auto rear=pose();
        rear.orientation[1]=1; rear.orientation[3]=0;
        expect(Heading::level(camera,rear),"Rear camera could not be leveled");
        f.frame=clear;
        checkSky(f.render(rear,native,true,true,W,H,false,true));
        views.reset();
        expect(views.add(blocked) && views.add(clear,identity),"Sky history pair rejected");
        views.skyBackup(1);
        checkSky(render(rear));
    }
    f.frame.info.camera={};
    std::puts("PASS: pitched and level camera world horizon for live and historical sky.");
}
void walkingHistory(Fixture& f,SceneAngles& history) {
    history.clear();
    // The old camera sees a green floor two metres down, with open sky
    // above. Move 10 m forward without turning and look back at the floor.
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        float down=(float(y)+.5f-150)/250;
        bool floor=down>.021f;
        f.depth[y*W+x]=floor?.02f/down:1.000078f;
        f.rgb[y*W+x]=floor?green:blue;
    }
    f.upload();
    auto frame=[&](float distance) {
        auto s=f.frame;
        s.info.camera={};
        s.info.camera.front[2]=1;
        s.info.camera.up[1]=1;
        s.info.camera.position[2]=distance;
        return s;
    };
    auto remember=[&](const Sample& s,uint64_t time,bool move=true) {
        history.update(f.device.Get(),s,time,move);
    };
    const auto ground=frame(0);
    std::fill(f.rgb.begin(),f.rgb.end(),red);
    std::fill(f.depth.begin(),f.depth.end(),.04f);
    f.upload();
    auto wall=frame(0),front=frame(10);
    remember(ground,100);
    remember(front,600);
    expect(history.movementCount()==1 && history.count()==2,"Forward walk lost old surroundings");
    auto rear=pose();
    rear.orientation[1]=1;rear.orientation[3]=0;
    auto side=pose();
    side.orientation[1]=-.70710678f;side.orientation[3]=.70710678f;
    std::vector<float> native(W*H,0);
    auto render=[&](const Eye& e,bool soften=false,bool fill=true) {
        return f.render(e,native,fill,true,W,H,false,soften,nullptr,false,&history);
    };
    const auto view=render(rear);
    expect(view.at(250,289)==green && view.at(250,10)==cyan,"Reverse walk lost floor or invented sky");
    expect(render(side).at(250,289)==green,"Parallel eye ray missed a measured floor");
    expect(render(pose()).at(250)==red,"Walking geometry overrode current camera");
    expect(render(rear,false,false).at(250,289)==cyan,"Disabled walk fill changed empty depth");
    expect(render(rear,true).at(250,10)==blue,"Brief outdoor sky history unavailable");
    std::fill(native.begin(),native.end(),.08f/2);
    expect(render(rear,true).at(250,289)==cyan && render(rear,true).at(250,10)==cyan,
           "Old floor or sky painted over nearer geometry");
    std::fill(native.begin(),native.end(),.08f/(2.f/.558f));
    expect(render(rear,false,false).at(250,289)==green,"Matching rear mesh lost its measured color");
    // A nonempty background can sit behind a missing section of road.
    // This sightline hits the measured floor at about 3.58 m.
    std::fill(native.begin(),native.end(),.08f/80.f);
    for(float ipd : {-.032f,.032f}) {
        auto back=rear;back.position[0]=ipd;
        auto recovered=render(back);
        expect(recovered.at(250,289)==green,"Distant depth hid a recorded rear floor");
        expect(recovered.at(250,10)==cyan,"Ground repair painted an unobserved direction");
        expect(render(back,false,false).at(250,289)==cyan,"Disabled depth fill changed a far mesh");
    }
    expect(render(side,true).at(250,289)==green,"Distant side fragment hid the floor");
    std::fill(native.begin(),native.end(),.08f/4.f);
    expect(render(rear).at(250,289)==cyan,"Uncertain small depth difference changed native color");
    std::fill(native.begin(),native.end(),.08f/80.f);
    history.clear();
    remember(wall,100);
    remember(front,600);
    expect(render(rear).at(250,200)==cyan,"Far geometry received color from the back of a wall");
    // A front-facing vertical surface 3.58 m to the side is measured
    // below the eye too. Verify the ray actually hits it before testing
    // that the ground-only exception rejects it over occupied depth.
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        const float lateral=std::abs((float(x)+.5f-250)/250);
        f.depth[y*W+x]=std::min(1.f,.0358f/lateral);
    }
    f.upload();
    history.clear();
    remember(frame(0),100);
    remember(front,600);
    std::fill(native.begin(),native.end(),0.f);
    expect(render(side).at(250,289)==red,"Side wall control missed the visible surface");
    std::fill(native.begin(),native.end(),.08f/80.f);
    expect(render(side).at(250,289)==cyan,"Vertical panel passed the ground check");
    history.clear();
    remember(ground,100);
    remember(front,600);
    std::fill(native.begin(),native.end(),0.f);
    remember(front,2300);
    expect(render(rear,true).at(250,10)==cyan,"Expired sky measurement reused");
    history.clear();
    remember(wall,100);
    remember(front,600);
    expect(render(rear).at(250,200)==cyan,"Old wall was projected through its back face");
    history.clear();
    remember(ground,100);
    for(unsigned i=1;i<=160;++i) {
        remember(frame(.25f*i),100+50*i);
        if(i<4) expect(history.movementCount()==0,"Submetre camera jitter opened movement history");
        if(i==4) expect(history.movementCount()==1,"Small steps did not accumulate");
        expect(history.count()<=5,"Walking history grew beyond five views");
    }
    expect(history.movementCount()>=3,"Long walk did not retain spatially distinct observations");
    remember(frame(55),8150);
    expect(!history.movementCount() && history.count()<=1,"Short-range teleport retained unrelated views");
    remember(frame(57),8350);
    auto differentMap=frame(59);
    differentMap.info.generation++;
    remember(differentMap,8550);
    expect(!history.count(),"Map generation change retained old walking views");
    history.clear();
    remember(ground,100,false);
    remember(front,600,false);
    expect(!history.movementCount() && history.count()<=1,"Turn-only mode retained walking frames");
    history.clear();
    std::puts("PASS: no-turn walk, observed side and rear ground, sky age, back faces, bounds and teleports.");
}
void walkingHandoff(Fixture& f,SceneAngles& history) {
    const auto dev=f.device.Get();
    constexpr uint64_t now=120100;
    // The front looks along +Z. The swept camera is 30 m ahead and
    // looks back at a wall at Z=-10. Its middle strip is green.
    auto capture=[&](int direction,float z,float distance,uint32_t color) {
        std::fill(f.rgb.begin(),f.rgb.end(),color);
        if(direction<0 && color==yellow)
            for(UINT y=0;y<H;++y) std::fill_n(f.rgb.begin()+y*W+238,24,green);
        std::fill(f.depth.begin(),f.depth.end(),distance/f.frame.info.zFar);
        f.upload();
        auto s=f.frame;
        auto& c=s.info.camera;
        c={};c.front[2]=float(direction);c.front[0]=direction?0.f:1.f;c.up[1]=1;
        c.position[2]=z;
        s.info.capturedMs=100;
        return s;
    };
    const auto front=capture(1,0,4,red),rear=capture(-1,30,40,yellow),side=capture(0,0,4,blue);
    auto append=[&](const Sample& v) {
        CameraDelta d;
        expect(relativeCamera(v.info.camera,front.info.camera,d) && history.append(dev,v,d),
               "Unable to set up swept lighting");
    };
    auto sweep=[&](const Sample& source) {
        history.start(dev,front);
        append(side);append(source);
    };
    auto back=pose();back.orientation[1]=1;back.orientation[3]=0;
    auto sample=[&](Eye e,float depth) {
        std::vector<float> native(W*H,depth>0?.08f/depth:0.f);
        return f.render(e,native,true,true,W,H,false,false,nullptr,false,&history).at(250);
    };
    const WalkAvatar centre{{0,0,15},true};
    history.clear();
    history.update(dev,front,now);
    history.update(dev,rear,now+100);
    expect(!history.count(),"Camera jump retained lighting without character tracking");
    history.clear();
    history.update(dev,front,now,true,centre);
    history.update(dev,rear,now+100,true,centre);
    expect(history.count()==2,"Character-locked lighting lost on 30 m orbit");
    history.update(dev,rear,now+150,true,centre);
    expect(history.count()==2,"Stored lighting expired from camera distance after the orbit");
    history.update(dev,front,now+200,true,WalkAvatar{{0,0,30},true});
    expect(!history.count(),"Character teleport retained old lighting");
    sweep(rear);
    expect(history.seedWalk(dev,front,now) && history.count()==2 && !history.movementCount(),
           "Rear transfer did not keep just one eligible view");
    for(float ipd:{-.032f,.032f}) {
        auto e=back;e.position[0]=ipd;
        expect(sample(e,10)==green,"Rear handoff missed the wall");
        expect(sample(e,2)==cyan,"Old wall covered a closer actor");
        expect(sample(e,0)==cyan,"Manual capture filled missing geometry");
    }
    expect(sample(pose(),4)==red,"Manual rear replaced the new primary");
    auto walk=front;
    walk.info.camera.position[2]=2;
    history.update(dev,walk,now+600);
    expect(history.count()==3 && history.movementCount()==1 && sample(back,12)==green &&
           sample(back,10)==cyan,"Rear observation lost axial translation while walking");
    walk.info.camera.position[0]=5;
    history.update(dev,walk,now+1100);
    expect(sample(back,12)==yellow,"Rear light was glued to the head instead of the world");
    walk.info.camera.front[0]=1;walk.info.camera.front[2]=0;
    history.update(dev,walk,now+1500);
    auto quarter=pose();
    quarter.orientation[1]=-.70710678f;quarter.orientation[3]=.70710678f;
    expect(sample(quarter,12)==yellow,"Seeded rear lighting failed after a yaw change");
    sweep(rear);
    expect(history.seedWalk(dev,front,now),"Rear seed for expiry failed");
    history.update(dev,front,now+12000);
    expect(history.count()==2 && sample(back,10)==green,"Rear lighting expired too soon");
    history.update(dev,front,now+12001);
    expect(!history.count(),"Rear light survived the handoff lifetime");
    sweep(rear);
    expect(history.seedWalk(dev,front,now),"Rear seed for motion failed");
    auto moved=front;
    moved.info.camera.position[2]=25;
    history.update(dev,moved,now+1000);
    expect(history.count()==3 && sample(back,35)==green,"Rear light lost inside travel limit");
    moved.info.camera.position[2]=25.1f;
    history.update(dev,moved,now+1100);
    expect(!history.count(),"Rear light survived 25 m travel");
    sweep(rear);
    expect(history.seedWalk(dev,front,now),"Rear seed for jump failed");
    moved.info.camera.position[2]=9;
    history.update(dev,moved,now+20);
    expect(!history.count(),"Camera jump retained old manual lighting");
    sweep(rear);
    expect(!history.seedWalk(dev,front,now+1) && !history.count(),"Stale manual observation retained");
    sweep(rear);
    expect(!history.seedWalk(dev,front,99) && !history.count(),"Clock rollback retained a future view");
    sweep(rear);
    expect(!history.seedWalk(dev,side,now) && !history.count(),"Handoff allowed away from start");
    sweep(side);
    expect(!history.seedWalk(dev,front,now) && !history.count(),"Side view treated as rear");
    auto actor=capture(-1,30,32,blue);
    sweep(actor);
    expect(history.seedWalk(dev,front,now) && sample(back,10)==cyan && sample(back,0)==cyan,
           "Old actor was painted onto the background");
    auto otherMap=front;
    otherMap.info.generation++;
    history.update(dev,otherMap,now+50);
    expect(!history.count(),"Map generation retained old manual lighting");
    history.clear();
    std::puts("PASS: swept rear lighting handoff, stereo motion, age, displacement, jumps and actor safety.");
}
void automaticHistory(Fixture& f) {
    SceneAngles history;
    auto capture=[&](float yaw,uint32_t tint,float x=0.f) {
        std::fill(f.depth.begin(),f.depth.end(),.04f);
        std::fill(f.rgb.begin(),f.rgb.end(),tint);
        f.upload();
        Sample result=f.frame;
        auto& cam=result.info.camera;
        cam={};
        cam.front[0]=std::sin(yaw);
        cam.front[2]=std::cos(yaw);
        cam.up[1]=1;
        cam.position[0]=x;
        return result;
    };
    constexpr float quarter=1.570796327f;
    const auto forward=capture(0,red);
    const auto refreshed=capture(0,blue);
    const auto right=capture(quarter,green);
    const auto rear=capture(2*quarter,yellow);
    const auto similar=capture(.35f,yellow);
    auto remember=[&](const Sample& v,uint64_t time) {history.update(f.device.Get(),v,time);};
    std::vector<float> native(W*H,0);
    auto seen=[&](float yaw) {
        auto eye=pose();
        eye.orientation[1]=-std::sin(.5f*yaw);
        eye.orientation[3]=std::cos(.5f*yaw);
        return f.render(eye,native,true,true,W,H,false,false,nullptr,false,&history).at(250);
    };
    remember(forward,100);
    remember(similar,200);
    expect(history.count()<=1,"Small turn opened multi-view path");
    remember(refreshed,300);
    remember(right,400);
    expect(history.count()==2 && seen(0)==green && seen(-quarter)==blue,
           "A turn did not preserve the latest forward pair");
    remember(rear,500);
    expect(history.count()==3 && seen(0)==yellow && seen(-quarter)==green && seen(-2*quarter)==blue,
           "History did not rebase cameras to new primary");
    std::fill(native.begin(),native.end(),.08f/2);
    expect(seen(-quarter)==cyan,"Old view replaced current near geometry");
    std::fill(native.begin(),native.end(),0.f);
    remember(forward,13000);
    expect(history.count()<=1,"Expired history retained");
    remember(right,13100);
    expect(history.count()==2,"Expired slots not reusable");
    remember(capture(2*quarter,red,25.1f),13200);
    expect(history.count()<=1,"Distant history retained");
    remember(forward,50);
    expect(history.count()<=1,"Clock rollback reused future views");
    remember(right,60);
    expect(history.count()==2,"Failed to restart history");
    remember(Sample{},70);
    expect(!history.count(),"Missing matched pair left stale history");
    remember(forward,80);
    expect(history.count()<=1,"History reused views from before reset");
    history.clear();
    history.start(f.device.Get(),forward);
    CameraDelta orbit{{1,0,0,0,1,0,0,0,1},{42.f,0,0}};
    expect(history.append(f.device.Get(),right,orbit),"Frozen orbit rejected 42 m limit");
    orbit.translation[0]=42.1f;
    expect(!history.append(f.device.Get(),right,orbit) && history.count()==2,"Frozen orbit exceeded 42 m");
    history.clear();
    history.start(f.device.Get(),forward);
    auto append=[&](const Sample& frame,const Sample& anchor) {
        CameraDelta d;
        return relativeCamera(frame.info.camera,anchor.info.camera,d) && history.append(f.device.Get(),frame,d);
    };
    auto rebase=[&](const Sample& primary) {return history.rebase(f.device.Get(),primary);};
    expect(append(right,forward) && append(rear,forward),"Manual refresh setup failed");
    const auto moved=capture(.35f,blue,.5f);
    for(unsigned i=0;i<32;++i)
        expect(rebase(i%2?moved:refreshed) && history.count()==3,"Manual refresh accumulated or dropped views");
    expect(seen(0)==blue && seen(quarter-.35f)==green && seen(2*quarter-.35f)==yellow,
           "Manual refresh lost front or off-axis lighting");
    // Moving half a metre along +X puts the old right camera's wall
    // at 3.5 m on the rebased eye ray. Stale transforms would miss it.
    std::fill(native.begin(),native.end(),.08f/3.5f);
    expect(seen(quarter-.35f)==green,"Manual refresh lost orbital translation");
    std::fill(native.begin(),native.end(),0.f);
    auto badCamera=moved;
    badCamera.info.camera.up[1]=0;
    expect(!rebase(Sample{}) && !rebase(badCamera) && !rebase(capture(0,red,42.1f)) &&
           history.count()==3 && seen(0)==blue && seen(quarter-.35f)==green,
           "Rejected manual refresh replaced or damaged the previous panorama");
    const auto left=capture(-quarter,red);
    expect(append(left,moved) && rebase(refreshed) && history.count()==4 &&
           seen(-quarter)==red && seen(quarter)==green && seen(2*quarter)==yellow,
           "Appended view was not retained after another front refresh");
    remember(forward,20000);
    expect(!rebase(refreshed) && history.count()<=1,"Automatic history reused manual captures");
    history.clear();
    expect(!rebase(moved) && history.count()==0,"Cleared panorama revived old views");
    std::puts("PASS: fixed-size manual refresh, yaw, orbital translation, failed refresh and mode changes.");
    std::puts("PASS: automatic view selection, refresh, camera rebasing, foreground, lifetime and displacement.");
    walkingHistory(f,history);
    walkingHandoff(f,history);
}
void colorsAndRejection(Fixture& f) {
    std::fill(f.depth.begin(),f.depth.end(),.04f);
    std::fill(f.rgb.begin(),f.rgb.end(),gray);
    const float nan=std::numeric_limits<float>::quiet_NaN();
    for(UINT y=0;y<H;++y) {
        f.depth[y*W+100]=nan;
        f.depth[y*W+120]=0;
        f.depth[y*W+140]=1;
    }
    std::vector<float> d(W*H,.08f/4);
    for(auto format:{DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB}) {
        f.upload(format);
        auto image=f.render(pose(),d,true);
        expect(std::abs(int(image.at(250)&255)-128)<=1,"Wrong SDR transfer");
        expect(image.at(100)==cyan && image.at(120)==cyan && image.at(140)==cyan,"Unsupported scene depth");
    }
    // FP16 channels = (2,1,0,1), expected red near 245, green near 180 after
    // a common highlight scale and the eye's hardware sRGB conversion.
    using HalfPixel=std::array<uint16_t,4>;
    std::vector<HalfPixel> hdr(W*H,HalfPixel{0x4000,0x3c00,0,0x3c00});
    f.frame.world=f.input(DXGI_FORMAT_R16G16B16A16_FLOAT,hdr.data());
    const auto pixel=f.render(pose(),d).at(250);
    expect((pixel&255)>240 && (pixel&255)<254 && ((pixel>>8)&255)>170 && ((pixel>>8)&255)<195 &&
           ((pixel>>16)&255)==0,"Float highlights clipped or hue changed");
    f.upload(DXGI_FORMAT_R10G10B10A2_UNORM);
    expect(f.render(pose(),d,true,false).at(250)==cyan,"Ambiguous packed color accepted");
    f.upload();
    f.frame.depth.Reset();
    expect(f.render(pose(),d,true,false).at(250)==cyan,"Missing depth altered material");
    f.upload();
    auto invalid=pose();
    invalid.orientation[0]=nan;
    expect(f.render(invalid,d,true,false).at(250)==cyan,"Invalid eye transformed the scene");
    std::puts("PASS: SDR, hardware sRGB, FP16, ambiguous HDR10 refusal and invalid inputs.");
}
// A compact take may omit material colour and desktop depth. Reuse its
// exact eye depth, lens and pose with deliberately distinct test inputs.
// Only test opaque points outside the source image that were unchanged by
// the recorded refractive draw. This measures pass ownership, not colour
// accuracy or how the game would shade the bank.
std::pair<size_t,size_t> bankDepth(Fixture& f,const Eye& eye,UINT w,UINT h,
                                  const std::vector<float>& before,const std::vector<float>& after) {
    using namespace DirectX;
    auto& frame=f.frame;
    auto& info=frame.info;
    const auto sw=info.width,sh=info.height;
    std::vector<uint32_t> testColor(size_t(sw)*sh,blue);
    std::vector<float> testDepth(size_t(sw)*sh,.40f);
    frame.world=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,testColor.data(),sw,sh);
    frame.depth=f.input(DXGI_FORMAT_R32_FLOAT,testDepth.data(),sw,sh);
    std::vector<uint32_t> bank(size_t(w)*h);
    for(UINT y=0;y<h;++y) for(UINT x=0;x<w;++x)
        bank[y*w+x]=((x/17+y/8)&1)?red:yellow;
    const auto view=f.render(eye,before,true,true,w,h,false,true,nullptr,false,nullptr,
                             false,true,false,true,2,false,bank.data(),{},LitStereo::Layer::OpaqueBeforeRefraction);
    const auto& q=eye.orientation;
    const auto rotation=XMVectorSet(q[0],q[1],q[2],q[3]);
    const auto translation=XMVectorSet(eye.position[0],eye.position[1],eye.position[2],0);
    size_t checked=0,wrong=0;
    for(UINT y=2;y+2<h;++y) for(UINT x=2;x+2<w;++x) {
        const UINT i=y*w+x;
        if(!(before[i]>0 && before[i]<=1) || before[i]!=after[i]) continue;
        const float a=eye.left+(eye.right-eye.left)*(x+.5f)/w;
        const float b=eye.up+(eye.down-eye.up)*(y+.5f)/h;
        const auto v=XMVector3Rotate(XMVectorSet(a,b,-1,0),rotation);
        XMFLOAT3 p;
        XMStoreFloat3(&p,XMVectorAdd(translation,XMVectorScale(v,.08f/before[i])));
        if(p.z>=-.08f || -p.z>=info.zFar) continue;
        if(std::abs(p.x)<=-1.002f*p.z*info.lens.tanX &&
           std::abs(p.y)<=-1.002f*p.z*info.lens.tanY) continue;
        ++checked;
        const auto c=view.at(x,y);
        if((c&255)<160 || ((c>>16)&255)>50) ++wrong;
    }
    return {checked,wrong};
}
#include "SkyRays.inl"

// Replay the saved native eye, world and both depth buffers through the
// actual baked lighting shader. This isolates the reconstruction pass. It
// does not apply the subsequent particle pass or invent unsaved sky history.
// --study OUT TAG 2 8 10 reads the current directory without editing
// any capture. The independent WARP controls run on one host worker.
void recheck(Fixture& f,const std::string& tag,const std::string& id,bool resplit,bool retain,
             bool opaqueOnly=false,bool arc=false,std::pair<size_t,size_t>* bank=nullptr,
             std::filesystem::path destination={},bool withReaders=false,bool pair=false,bool reflection=false,
             bool responseOnly=false,bool withLight=false,bool rays=false,bool incident=false,bool repairs=false) {
    auto* study=f.effectStudy;
    expect(!tag.empty() && tag.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")==std::string::npos,
           "Use an alphanumeric replay tag");
    expect(!id.empty() && id.size()<=2 && id.find_first_not_of("0123456789")==std::string::npos,"Bad pose number");
    const unsigned index=std::stoul(id);
    const std::string prefix=(index<10?"0":"")+std::to_string(index)+"-0-";
    auto eyeFile=[&](unsigned which) {
        return prefix.substr(0,3)+(which?"1-":"0-");
    };
    const auto product=(destination/(prefix+"recheck-"+tag)).string();
    for(unsigned which=0;which<=(pair?1u:0u);++which) {
        auto path=(destination/(eyeFile(which)+"recheck-"+tag)).string();
        expect(bank || (!std::filesystem::exists(path+".ppm") && !std::filesystem::exists(path+".f32")),
               "Replay output already exists");
    }
    auto row=[&](const char* name,bool paired,unsigned side=0) {
        std::ifstream file(name);
        for(std::string line;std::getline(file,line);) {
            std::istringstream data(line);
            unsigned pose=0,eye=0;
            if(data>>pose && pose==index && (!paired || ((data>>eye) && eye==side))) return data;
        }
        throw std::runtime_error("Missing replay metadata");
    };
    auto& v=f.frame.info;
    auto readEye=[&](unsigned side,FrameInfo& info,float& slope,float& offset,int& path) {
        auto a=row("eyes.tsv",true,side);
        Eye e;
        a>>info.sequence>>info.width>>info.height>>info.zFar>>info.lens.tanX>>info.lens.tanY>>slope>>offset;
        for(auto& q:e.orientation) a>>q;
        for(auto& p:e.position) a>>p;
        a>>e.left>>e.right>>e.down>>e.up>>path;
        expect(bool(a),"Invalid eye row");
        return e;
    };
    int path=0;
    Eye eye=readEye(0,v,f.frame.effectSlope,f.frame.effectOffset,path);
    Eye right{};
    if(pair) {
        FrameInfo other{};
        float slope=0,offset=0;
        int mode=0;
        right=readEye(1,other,slope,offset,mode);
        expect(other.sequence==v.sequence && other.width==v.width && other.height==v.height &&
               other.lens.tanX==v.lens.tanX && other.lens.tanY==v.lens.tanY && other.zFar==v.zFar &&
               slope==f.frame.effectSlope && offset==f.frame.effectOffset && mode==path,
               "Eyes do not share a captured scene");
    }
    expect(v.width && v.height && v.width<=8192 && v.height<=8192 && path>=4 && path<=6,"Invalid capture or unsupported path");
    // The illumination transfer has no camera transform. Older captures
    // that lack camera.tsv can exercise this stage alone. Never fabricate
    // a camera for a geometric replay.
    if(!responseOnly && !study) {
        auto b=row("camera.tsv",false);
        b>>v.camera.position[1];
        for(unsigned i=0;i<3;++i) b>>v.camera.front[i];
        for(unsigned i=0;i<3;++i) b>>v.camera.up[i];
        expect(bool(b),"Invalid camera row");
        // Independent replays start cold. Sequences retain real capture
        // timing except for older recordings without timestamps.
        if(!(b>>v.camera.position[0]>>v.camera.position[2]>>v.capturedMs))
            v.capturedMs+=retain ? 2000 : 15000;
    }
    f.frame.separated=true;
    if(rays) {
        for(int side=0;side<2;++side)
            expect(!std::filesystem::exists(product+"-"+std::to_string(side)+".pgm"),"Sky mask already exists");
        skyRays(f,prefix,product+"-",eye,right,pair);
        return;
    }
    auto header=[&](std::string name,unsigned& w,unsigned& h,unsigned side) {
        std::ifstream file(eyeFile(side)+name+".ppm",std::ios::binary);
        std::string magic;
        unsigned max=0;
        file>>magic>>w>>h>>max;
        expect(file && file.get()=='\n' && magic=="P6" && max==255 && w && h && w<=8192 && h<=8192,"Invalid RGB input");
        return file;
    };
    auto pixels=[&](std::string name,unsigned& w,unsigned& h,unsigned side=0) {
        auto file=header(name,w,h,side);
        std::vector<unsigned char> raw(size_t(w)*h*3);
        expect(bool(file.read(reinterpret_cast<char*>(raw.data()),raw.size())),"Short RGB input");
        std::vector<uint32_t> rgba(size_t(w)*h);
        for(size_t i=0;i<rgba.size();++i) rgba[i]=0xff000000u|raw[i*3]|(raw[i*3+1]<<8)|(raw[i*3+2]<<16);
        return rgba;
    };
    auto depth=[&](std::string name,unsigned w,unsigned h,unsigned side=0) {
        std::ifstream file(eyeFile(side)+name+".f32",std::ios::binary);
        std::vector<float> d(size_t(w)*h);
        expect(bool(file.read(reinterpret_cast<char*>(d.data()),d.size()*sizeof(float))),"Missing or short Z input");
        return d;
    };
    unsigned w=0,h=0;
    if(reflection) {
        // Use the saved guide unchanged. These recordings do not contain
        // the prior sky cube. Score measured geometry separately from it.
        auto bgra=pixels("mirror-source",w,h);
        expect(w==v.width && h==v.height,"Reflection source dimensions");
        for(auto& c:bgra) c=(c&0xff00ff00u)|((c&255u)<<16)|((c>>16)&255u);
        auto source=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,bgra.data(),w,h);
        (void)pixels("mirror",w,h);
        auto guide=f.input(DXGI_FORMAT_R32_FLOAT,depth("mirror-depth",w,h).data(),w,h);
        expect(f.lit.restoreGuide(v,source.Get(),guide.Get(),w,h),"Unsupported measured reflection");
        auto view=f.lit.reflection(f.ctx.Get(),w,h,eye,v,source.Get());
        auto owners=f.lit.reflectedOwners();
        expect(view && owners,"No reflected view or ownership");
        auto savePlane=[&](ID3D11ShaderResourceView* srv,DXGI_FORMAT fmt,const char* suffix,bool color) {
            std::string file=product+suffix;
            expect(!std::filesystem::exists(file),"Reflection output already exists");
            reserveExport(4096+4ULL*w*h);
            auto buffer=f.texture(w,h,fmt,0);
            ComPtr<ID3D11Resource> texture;srv->GetResource(&texture);
            f.ctx->CopyResource(buffer.Get(),texture.Get());
            D3D11_MAPPED_SUBRESOURCE pixels{};
            check(f.ctx->Map(buffer.Get(),0,D3D11_MAP_READ,0,&pixels),"Reflection readback");
            std::ofstream out(file,std::ios::binary);
            if(color) out<<"P6\n"<<w<<' '<<h<<"\n255\n";
            std::vector<char> row(w*3);
            for(unsigned y=0;y<h;++y) {
                auto src=static_cast<const char*>(pixels.pData)+size_t(y)*pixels.RowPitch;
                if(color) {
                    for(unsigned x=0;x<w;++x) std::memcpy(row.data()+x*3,src+x*4,3);
                    out.write(row.data(),row.size());
                } else out.write(src,w*4);
            }
            f.ctx->Unmap(buffer.Get(),0);
            out.close();
            expect(bool(out),"Failed saving reflection evidence");
        };
        savePlane(view,DXGI_FORMAT_R8G8B8A8_UNORM,".ppm",true);
        savePlane(owners,DXGI_FORMAT_R32_UINT,"-owner.u32",false);
        return;
    }
    if(bank) {
        std::ifstream file(prefix+"recovered.ppm",std::ios::binary);
        std::string magic;
        file>>magic>>w>>h;
        expect(file && magic=="P6" && w>4 && h>4 && w<=4096 && h<=4096,"Missing bank dimensions");
        auto result=bankDepth(f,eye,w,h,depth("native-depth",w,h),depth("refracted-depth",w,h));
        std::printf("Pose %02u: %zu / %zu off-screen opaque samples overwritten.\n",index,result.second,result.first);
        std::fflush(stdout);
        bank->first+=result.first;
        bank->second+=result.second;
        return;
    }
    const bool clean=std::filesystem::exists(prefix+"clean.ppm");
    if(!clean) std::printf("WARNING: %s has no isolated colour. The original image may include particles.\n",prefix.c_str());
    auto rgb=pixels(clean && !resplit?"clean":"world",w,h);
    expect(w==v.width && h==v.height,"World size mismatch");
    if(clean && !resplit) {
        ComPtr<ID3D11UnorderedAccessView> output;
        expect(LitStereo::incidentTexture(f.device.Get(),w,h,f.frame.world,output,rgb.data()),"Clean input");
    } else f.frame.world=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,rgb.data(),w,h);
    f.frame.depth=f.input(DXGI_FORMAT_R32_FLOAT,depth("depth",w,h).data(),w,h);
    f.frame.displayCurve.Reset();
    f.frame.displayBloom.Reset();
    if(clean && !resplit && !incident && std::filesystem::exists(prefix+"display.f32")) {
        const auto data=depth("display",7,4);
        f.frame.displayCurve=f.input(DXGI_FORMAT_R32G32B32A32_FLOAT,data.data(),7,1);
        if(std::filesystem::exists(prefix+"display-spread.f32")) {
            const auto spread=depth("display-spread",1,4);
            expect(spread.size()==4 && std::isfinite(spread[0]) && spread[0]>=0 && spread[0]<=.36f,
                   "Invalid recorded optical response");
            f.frame.displayBloom=f.input(DXGI_FORMAT_R32G32B32A32_FLOAT,spread.data(),1,1);
        }
    }
    if(resplit) {
        // Start with the actual pre-HUD world. A prior clean image has
        // already lost any separated effects. New recordings retain both
        // ownership planes, but cannot rerun private material shaders.
        auto input=[&](const char* name) {
            auto color=pixels(name,w,h);
            expect(w==v.width && h==v.height,"Surface size mismatch");
            return f.input(DXGI_FORMAT_R8G8B8A8_UNORM,color.data(),w,h);
        };
        f.frame.opaqueColor=input("before");
        f.frame.surfaceColor=input("after");
        f.frame.separated=false;
        ComPtr<ID3D11ShaderResourceView> coverage,accepted;
        float slope=0,offset=0,coverageEnd=1;
        if(std::filesystem::exists(prefix+"coverage.f32")) {
            auto meta=row("coverage.tsv",false);
            unsigned eligible,staged,ready,submitted;
            expect(bool(meta>>eligible>>staged>>ready>>submitted>>slope>>offset),"Missing coverage projection");
            meta>>std::ws;
            if(!meta.eof()) expect(bool(meta>>coverageEnd),"Invalid captured coverage range");
            coverage=f.input(DXGI_FORMAT_R32_FLOAT,depth("coverage",w,h).data(),w,h);
            if(std::filesystem::exists(prefix+"accepted.f32"))
                accepted=f.input(DXGI_FORMAT_R32_FLOAT,depth("accepted",w,h).data(),w,h);
        }
        ComPtr<ID3D11ShaderResourceView> readers;
        if(withReaders) {
            // The source draw lists were not retained by old recordings.
            // An explicit offline study may supply only independently
            // matched fragments of the recorded eye's actual reader pass.
            std::ifstream data(product+"-witness.f32",std::ios::binary);
            std::vector<float> measured(size_t(w)*h);
            expect(data && data.read(reinterpret_cast<char*>(measured.data()),w*h*sizeof(float)) &&
                   data.peek()==std::char_traits<char>::eof(),"Invalid archived reader witness");
            readers=f.input(DXGI_FORMAT_R32_FLOAT,measured.data(),w,h);
        }
        expect(f.lit.separate(f.ctx.Get(),f.frame,coverage.Get(),slope,offset,accepted.Get(),readers.Get(),coverageEnd),
               "Could not resplit this frame");
#ifdef GW2VR_TEST_EFFECT_ROUTE
        if(study) {
            // The old capture format has no post-glass depth in its right
            // eye. Use a real pre-glass depth for both sides in that case.
            // Avoid borrowing depth or orientation from the other eye.
            const bool refracted=std::filesystem::exists(prefix+"refracted-depth.f32") &&
                (!pair || std::filesystem::exists(eyeFile(1)+"refracted-depth.f32"));
            for(unsigned side=0;side<=(pair?1u:0u);++side) {
                header("native",w,h,side);
                expect(w && h && w<=4096 && h<=4096,"Bad recorded effect target");
                auto values=depth(refracted?"refracted-depth":"native-depth",w,h,side);
                auto view=f.input(DXGI_FORMAT_R32_FLOAT,values.data(),w,h);
                study->compare(f,w,h,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,view.Get(),side?right:eye,index,
                               side?1.f:-1.f,-1,study->timeOnGPU);
            }
            std::printf("Pose %02u used %u %s depth images.\n",index,pair?2u:1u,refracted?"post-glass":"native");
            return;
        }
#endif
        // Keep ownership evidence separate from the subsequent stereo
        // splat. A clean-looking eye image can still hide a second copy
        // on a more distant receiver when the viewer starts moving.
        auto saveSplit=[&](ID3D11ShaderResourceView* view,const char* suffix,bool color) {
            std::string name=product+suffix;
            expect(view && !std::filesystem::exists(name),"Missing split evidence or output already exists");
            reserveExport(4096+4ULL*w*h);
            ComPtr<ID3D11Resource> resource;
            view->GetResource(&resource);
            auto staging=f.texture(w,h,color?DXGI_FORMAT_R8G8B8A8_UNORM:DXGI_FORMAT_R32_FLOAT,0);
            f.ctx->CopyResource(staging.Get(),resource.Get());
            std::ofstream file(name,std::ios::binary);
            if(color) file<<"P6\n"<<w<<' '<<h<<"\n255\n";
            D3D11_MAPPED_SUBRESOURCE data{};
            check(f.ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&data),"Read separated surface");
            std::vector<char> rgbRow(3*w);
            for(UINT y=0;y<h;++y) {
                auto row=static_cast<const char*>(data.pData)+size_t(y)*data.RowPitch;
                if(color) {
                    for(UINT x=0;x<w;x++) std::memcpy(rgbRow.data()+3*x,row+4*x,3);
                    file.write(rgbRow.data(),rgbRow.size());
                } else file.write(row,4*w);
            }
            f.ctx->Unmap(staging.Get(),0);
            file.close();
            expect(bool(file),"Could not save split evidence");
        };
        saveSplit(f.frame.world.Get(),"-clean.ppm",true);
        if(responseOnly) {
            const auto name=product+"-display.f32";
            expect(!std::filesystem::exists(name),"Display output exists");
            reserveExport(4096);
            ComPtr<ID3D11Resource> source;
            f.frame.displayCurve->GetResource(&source);
            auto staging=f.texture(7,1,DXGI_FORMAT_R32G32B32A32_FLOAT,0);
            f.ctx->CopyResource(staging.Get(),source.Get());
            std::ofstream out(name,std::ios::binary);
            D3D11_MAPPED_SUBRESOURCE mapped{};
            check(f.ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped),"Read display response");
            out.write(static_cast<const char*>(mapped.pData),7*4*sizeof(float));
            f.ctx->Unmap(staging.Get(),0);
            out.close();
            expect(bool(out),"Failed to save the measured display response");
            if(f.frame.displayBloom) {
                const auto light=product+"-display-spread.f32";
                expect(!std::filesystem::exists(light),"Optical output exists");
                reserveExport(4096);
                ComPtr<ID3D11Resource> gain;
                f.frame.displayBloom->GetResource(&gain);
                auto cell=f.texture(1,1,DXGI_FORMAT_R32G32B32A32_FLOAT,0);
                f.ctx->CopyResource(cell.Get(),gain.Get());
                std::ofstream trace(light,std::ios::binary);
                check(f.ctx->Map(cell.Get(),0,D3D11_MAP_READ,0,&mapped),"Read optical response");
                trace.write(static_cast<const char*>(mapped.pData),4*sizeof(float));
                f.ctx->Unmap(cell.Get(),0);
                trace.close();
                expect(bool(trace),"Failed to save the optical response");
            }
            return;
        }
        saveSplit(f.frame.effectDepth.Get(),"-particle-depth.f32",false);
        if(opaqueOnly) {
            f.frame.effectColor.Reset();
            f.frame.effectDepth.Reset();
        }
    }
    auto native=pixels("native",w,h);
    ShineInput shine{};
    if(incident) {
        const auto normals=prefix+"normal-bgra.bgra";
        expect(f.lit.replayInputs.load(f.device.Get(),v,prefix+"incident.bin",shine,
               std::filesystem::exists(normals)?normals:""),"Mismatched light inputs");
        if(shine.normals) f.frame.observerLight=true;
        // Raw lamp/normal observations are unchanged. Past colour,
        // measured fog and archived ratios contain the old separation.
        // Never combine them with a newly measured display pipeline.
        if(resplit)f.lit.replayInputs.useLiveHistory(true);
    }
    if(withLight && !resplit) {
        expect(clean && std::filesystem::exists(prefix+"reference.ppm") &&
               f.lit.replayLights.load(f.device.Get(),v,w,h,prefix+"lights.bin"),
               "Missing or mismatched lighting history");
    }
    if(std::filesystem::exists(prefix+"reference.ppm")) {
        unsigned rw{},rh{};
        auto raw=pixels("reference",rw,rh);
        expect(w==rw && h==rh,"Reference size mismatch");
        ComPtr<ID3D11ShaderResourceView> normals;
        if(incident && std::filesystem::exists(prefix+"reference-directions.ppm")) {
            auto directions=pixels("reference-directions",rw,rh);
            expect(w==rw && h==rh,"Reference direction size mismatch");
            normals=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,directions.data(),rw,rh);
        }
        auto input=f.input(DXGI_FORMAT_R32_FLOAT,depth("reference-depth",w,h).data(),w,h);
        auto tex=f.texture(w,h,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
        ComPtr<ID3D11RenderTargetView> rt;
        check(f.device->CreateRenderTargetView(tex.Get(),nullptr,&rt),"Reference target");
        expect(f.lit.measureReference(f.ctx.Get(),rt.Get(),w,h,f.frame,[&](auto* target,const Eye&) {
            ComPtr<ID3D11Resource> output;target->GetResource(&output);
            f.ctx->UpdateSubresource(output.Get(),0,nullptr,raw.data(),w*4,0);
            return LitStereo::ReferenceBuffers(input.Get(),normals.Get());
        },shine),"Failed to replay lighting reference");
        if(incident && shine.light && switches::trueLight.on())
            expect(f.lit.usesTrueLight(),"Failed to load captured lamps");
    }
    // A refracted depth attachment is only recorded when the geometry
    // renderer actually ran its second, scene-reading material pass.
    const auto layer=(incident?f.lit.replayInputs.glass():std::filesystem::exists(prefix+"refracted-depth.f32"))
        ? LitStereo::Layer::OpaqueBeforeRefraction : LitStereo::Layer::Combined;
    for(unsigned which=0;which<=(pair?1u:0u);++which) {
        if(which) {
            unsigned rw=0,rh=0;
            native=pixels("native",rw,rh,which);
            expect(w==rw && h==rh && f.lit.hasReference(f.frame) &&
                   std::filesystem::exists(eyeFile(1)+"refracted-depth.f32")==
                   std::filesystem::exists(prefix+"refracted-depth.f32"),"Mismatched stereo inputs");
        }
        ComPtr<ID3D11ShaderResourceView> directions;
        if(incident && std::filesystem::exists(eyeFile(which)+"eye-directions.ppm")) {
            unsigned dw{},dh{};
            const auto data=pixels("eye-directions",dw,dh,which);
            expect(w==dw && h==dh,"Inconsistent eye normals");
            directions=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,data.data(),dw,dh);
        }
        const auto stem=(destination/(eyeFile(which)+"recheck-"+tag)).string();
        if(repairs) expect(!std::filesystem::exists(stem+".u32"),"Repair output exists");
        reserveExport(8192+(repairs?11ULL:7ULL)*w*h); // Float depth, RGB, optional source key.
        const Image result=f.render(which?right:eye,depth("native-depth",w,h,which),true,true,w,h,
                                    false,true,nullptr,false,nullptr,false,true,true,true,which,
                                     false,native.data(),stem+".f32",layer,directions.Get());
        expect(f.lit.denseActive() && f.lit.domeActive(),"Lighting replay did not enable depth and sky");
        if(repairs) {
            auto* view=f.lit.repairSources();
            expect(view!=nullptr,"No recorded repair decisions");
            ComPtr<ID3D11Resource> source;
            ComPtr<ID3D11Texture2D> image;
            view->GetResource(&source);
            check(source.As(&image),"Missing coverage texture");
            auto stage=f.texture(w,h,DXGI_FORMAT_R32_UINT,0);
            auto keys=f.readback(image.Get(),stage.Get(),w,h);
            std::ofstream out(stem+".u32",std::ios::binary);
            out.write(reinterpret_cast<const char*>(keys.rgb.data()),keys.rgb.size()*sizeof(uint32_t));
            out.close();
            expect(bool(out),"Could not save repair sources");
        }
        std::ofstream file(stem+".ppm",std::ios::binary);
        file<<"P6\n"<<w<<' '<<h<<"\n255\n";
        for(auto& pixel:result.rgb) file.write(reinterpret_cast<const char*>(&pixel),3);
        file.close();
        expect(bool(file),"Could not save recheck");
        std::printf("%s.ppm\n",stem.c_str());
    }
    if(arc) {
        unsigned sw=0,sh=0;
        auto source=pixels("mirror-source",sw,sh);
        expect(sw==v.width && sh==v.height,"mirror source size");
        mirrorArc(f,prefix+tag,eye,w,h,source,depth("mirror-depth",w,h));
    }

}
// The pointer on a window or in empty space, any heading around the seat.
void panePointer(bool hardware=false) {
    Fixture f(hardware);
    constexpr unsigned n=1000;
    constexpr float rad=HudPlacement::rad;
    constexpr auto fmt=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    const auto image=f.texture(n,n,fmt,D3D11_BIND_RENDER_TARGET),staging=f.texture(n,n,fmt,0);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(image.Get(),nullptr,&target),"Pane pointer target");
    const float open[4]{};
    const auto turned=[&](float yaw,float pitch,float side) {
        const float y=-.5f*yaw*rad,p=.5f*pitch*rad;
        Eye e;
        e.orientation[0]=std::sin(p)*std::cos(y);e.orientation[1]=std::cos(p)*std::sin(y);
        e.orientation[2]=-std::sin(p)*std::sin(y);e.orientation[3]=std::cos(p)*std::cos(y);
        e.position[0]=side*std::cos(yaw*rad);e.position[2]=side*std::sin(yaw*rad);
        e.left=-1.3f;e.right=1.2f;e.up=1.1f;e.down=-1.25f;
        return e;
    };
    float worst=0;
    for(float yaw:{0.f,90.f,180.f})for(float scale:{1.f,2.f})for(float side:{-.032f,.032f})for(float ruddy:{0.f,1.f}) {
        const auto e=turned(yaw,-5,side);
        auto game=e;
        for(auto& p:game.position)p/=scale;                  // as Session hands it over
        const pane::Sight sight{{},(yaw+6)*rad,-11*rad};
        f.ctx->ClearRenderTargetView(target.Get(),open);
        expect(f.lit.surfacePointer(f.ctx.Get(),target.Get(),n,n,game,side/scale,scale,sight,1.9f,.4f,ruddy),"Pane pointer refused");
        const auto view=f.readback(image.Get(),staging.Get(),n,n);
        // Seat to eye by the ordinary matrix.
        float m[16];
        expect(eyePointMatrix({{1,1},1,0,.08f},e,m),"Eye matrix");
        const auto p=pane::along(sight,1.9f);
        const auto at=[&](int i) {return p.x*m[i]+p.y*m[i+4]+p.z*m[i+12]+m[i+8];};
        const float u=(.5f+.5f*at(0)/at(3))*n,v=(.5f-.5f*at(1)/at(3))*n;
        double x=0,y=0,sum=0;
        for(int j=int(v)-4;j<=int(v)+4;++j)for(int i=int(u)-4;i<=int(u)+4;++i) {
            const auto c=view.at(i,j);
            const double k=std::max(0,int((c>>16)&255)-130);   // only the dot in the middle is that light
            x+=k*(i+.5);y+=k*(j+.5);sum+=k;
        }
        expect(sum>0,"The ring is not where the pane was hit");
        worst=std::max(worst,float(std::hypot(x/sum-u,y/sum-v)));
        const auto middle=view.at(int(u),int(v));
        expect((middle>>24)>250 && (middle&255)>240,"The pointer leaves an opening behind it");
        unsigned gold=0,ruby=0;
        for(auto c:view.rgb)if((c&255)>150)(((c>>8)&255)*100>(c&255)*65?gold:ruby)++;
        expect(ruddy>0?ruby>3*gold:gold>3*ruby,"The colour does not tell where the pointer is");
    }
    std::printf("Pane pointer: at most %.3f px beside its contact at 0, 90 and 180 degrees.\n",worst);
    expect(worst<.5f,"The ring misses its contact");
    // The last Map slice already contains labels. A native opaque button
    // added after it appears on pass 2. Follow its pixel as the head leans.
    {
        constexpr auto map=PanelLayers::Map;
        const auto sheet=PanelSurface::flat(16.f/9,2.2f,2.2f,0);
        const auto labels=PanelSurface::hand(sheet,map,false);
        const auto buttons=PanelSurface::plane(sheet,map,2);
        constexpr UINT side=8;
        constexpr auto codes=DXGI_FORMAT_B8G8R8A8_UNORM;
        std::array<uint32_t,side*side> tiles{},pins{},last{};
        tiles.fill(0xffffffffu);pins.fill(0xff404040u);last=pins;
        // Ordinary at (4,4). The other probes distinguish row selection,
        // RGB vs alpha, the exact threshold and a dark change.
        last[5*side+2]=0xff404051u;
        last[2*side+5]=0xff404050u;
        last[1*side+3]=0xff004040u;
        last[6*side+1]=0x00404040u;
        const auto finalMap=f.input(codes,last.data(),side,side);
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=side;d.ArraySize=2;d.MipLevels=d.SampleDesc.Count=1;
        d.Format=codes;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.Usage=D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA slices[]{{tiles.data(),side*4,0},{pins.data(),side*4,0}};
        ComPtr<ID3D11Texture2D> atlas;
        ComPtr<ID3D11ShaderResourceView> book;
        check(f.device->CreateTexture2D(&d,slices,&atlas),"Map ray atlas");
        check(f.device->CreateShaderResourceView(atlas.Get(),nullptr,&book),"Map ray slices");
        const float ratio=PanelSurface::ratio(sheet,map,2)/PanelSurface::ratio(sheet,map,1);
        const auto probe=[&](bool front,float lean,float scale,float u,float v,bool available=true) {
            Eye eye{};
            eye.position[0]=lean/scale;
            const auto hit=labels.placed(u,v);
            pane::Sight aim{{lean,0,0},0,0};
            pane::direction({hit.x-lean,hit.y,hit.z},aim.yaw,aim.pitch);
            const float range=std::hypot(hit.x-lean,hit.y,hit.z);
            const LitStereo::MapContact tap{finalMap.Get(),available?book.Get():nullptr,side,side,u,v,ratio};
            f.ctx->ClearRenderTargetView(target.Get(),open);
            expect(f.lit.surfacePointer(f.ctx.Get(),target.Get(),n,n,eye,0,scale,aim,range,.4f,0,
                                        HudPlacement::neutralEmitter,&tap),
                   "Map pointer refused");
            ID3D11ShaderResourceView* bound[2]{};
            f.ctx->VSGetShaderResources(53,2,bound);
            const bool leaked=bound[0] || bound[1];
            for(auto* p:bound)if(p)p->Release();
            expect(!leaked,"Map contact kept a picture bound");
            const auto view=f.readback(image.Get(),staging.Get(),n,n);
            const auto a=(front?buttons:labels).placed(u,v);
            const float col=(.5f+.5f*(a.x-lean)/a.z)*n,row=(.5f-.5f*a.y/a.z)*n;
            double sum=0,x=0,y=0;
            for(int j=int(row)-5;j<=int(row)+5;++j)for(int i=int(col)-5;i<=int(col)+5;++i) {
                const double k=std::max(0,int((view.at(i,j)>>16)&255)-130);
                x+=k*(i+.5);y+=k*(j+.5);sum+=k;
            }
            expect(sum>0,"Map contact outside the search region");
            const double error=std::hypot(x/sum-col,y/sum-row);
            std::printf("Map %s at lean %.3f and scale %.1f, contact error %.3f px\n",
                        front?"button":"label",lean,scale,error);
            expect(error<.5,front?"Ray misses the native Map button":"Ray leaves its Map label");
        };
        probe(false,.24f,1,.5f,.5f);
        probe(true,.24f,1,2.5f/side,5.5f/side);
        probe(true,-.24f,2,2.5f/side,5.5f/side);
        probe(false,.24f,1,5.5f/side,2.5f/side);
        probe(true,-.24f,1,3.5f/side,1.5f/side);
        probe(false,-.24f,2,1.5f/side,6.5f/side);
        probe(false,.24f,1,2.5f/side,5.5f/side,false);
    }
    // The ordinary pointer still leaves alpha alone.
    Sample mouse=f.frame;
    mouse.info.cursorX=mouse.info.cursorY=.5f;
    const auto hud=HudPlacement::fit(16.f/9,100,HudPlacement::defaultDrop);
    f.ctx->ClearRenderTargetView(target.Get(),open);
    expect(f.lit.pointer(f.ctx.Get(),target.Get(),n,n,turned(0,-15,.032f),{},mouse,.032f,&hud),"Panel pointer refused");
    unsigned ink=0;
    for(auto c:f.readback(image.Get(),staging.Get(),n,n).rgb) {
        expect(!(c>>24),"The ordinary pointer writes alpha now");
        ink+=c!=0;
    }
    expect(ink>50,"The ordinary pointer is missing");
    // The wedge goes on without a jump where the hand leaves the sheet.
    for(float slide:{0.f,-.4f,1.f}) {
        const auto sheet=HudPlacement::fit(21.f/9,110,55,60,slide);
        const auto l=turned(17,-12,-.032f),r=turned(17,-12,.032f);
        const auto whole=pane::Pane::hud(sheet);
        for(float u:{0.f,.4f,1.f})for(float v:{0.f,1.f}) {
            const auto p=whole.point(u,v);
            pane::Sight s;
            pane::direction(p,s.yaw,s.pitch);
            const auto a=sheet.emitter(u,v,l,r);
            const auto b=LitStereo::surfaceEmitter(sheet,pane::View::from(l,r,1,n),s,std::hypot(p.x,p.y,p.z));
            expect(std::hypot(a.x-b.x,a.y-b.y,a.z-b.z)<1e-4f,"The wedge jumps at the edge of the sheet");
        }
    }
    std::puts("PASS: gold and red pointer on panes, closed openings and a steady wedge.");
}
} // namespace

int main(int argc,char** argv) try {
    std::string command=argc>1?argv[1]:"";
    // GW2VR_SWITCH_OFF=name: a redraw of a recording with one live switch off.
    // Several names with commas between them.
    // GW2VR_SWITCH_ON=name: one that starts off, for all tests.
    if(const char* on=std::getenv("GW2VR_SWITCH_ON")) {
        if(!LiveSwitch::set(on,true)) {std::fprintf(stderr,"No live switch %s\n",on);return 2;}
        std::printf("Live switch %s is on.\n",on);
    }
    if(const char* off=std::getenv("GW2VR_SWITCH_OFF")) {
        std::string names=off;
        for(size_t at=0;at<=names.size();) {
            const size_t end=std::min(names.find(',',at),names.size());
            expect(vr::LiveSwitch::set(names.substr(at,end-at).c_str(),false),"No live switch of that name");
            at=end+1;
        }
    }
    const bool gpu=command.rfind("--gpu-",0)==0;
    if(gpu) command.erase(2,4);
#ifdef GW2VR_TEST_DENSE_LIGHT
    if(command=="--surface-light") {Fixture f(gpu);surfaceLight(f);return 0;}
#endif
#ifdef GW2VR_TEST_EFFECT_ROUTE
    if(command=="--effect-route") {effectRoute(gpu);return 0;}
    if(command=="--effect-recording" || command=="--effect-cost") {
        const bool timing=command=="--effect-cost";
        expect(argc>=3 && (!timing || gpu),"Supply saved pose numbers. GPU timing requires --gpu-effect-cost");
        Fixture f(gpu);
        EffectResult results;
        f.effectStudy=&results;
        results.timeOnGPU=timing;
        for(int i=2;i<argc;++i) {
            const std::string id=argv[i];
            expect(!id.empty() && id.size()<=2 && id.find_first_not_of("0123456789")==std::string::npos,"Bad pose number");
            const bool both=std::filesystem::exists((id.size()==1?"0":"")+id+"-1-native-depth.f32");
            recheck(f,"effectcheck",id,true,false,false,false,nullptr,{},false,both);
        }
        expect(results.pictures && results.changed,"No effects in the saved poses");
        results.show();
        return 0;
    }
#endif
    if(command=="--check-storage") {
        expect(argc==4,"--check-storage output-folder bytes");
        startExport(argv[2]);
        const std::string bytes=argv[3];
        expect(!bytes.empty() && bytes.find_first_not_of("0123456789")==std::string::npos,"Invalid byte count");
        reserveExport(std::stoull(bytes));
        return 0;
    }
    if(command=="--recheck" || command=="--mirror-arc" || command=="--resplit" ||
       command=="--opaque" || command=="--sequence" || command=="--resplit-sequence" ||
       command=="--opaque-sequence" || command=="--wedge") startExport(std::filesystem::current_path());
    if(command=="--pointer") {pointerStereo(gpu);panePointer(gpu);return 0;}
    if(gpu && command=="--finish") {finishCost();return 0;}
    if(gpu && command=="--mirror") {mirrorCost();return 0;}
    if(command=="--client-sweep" || command=="--client-1080" || command=="--client-4k") {
        const unsigned h=command=="--client-1080"?1080:command=="--client-4k"?2160:1440;
        for(unsigned n=1;n<ClientAspect::count;++n)hudSweep(gpu,{},n,h);
        return 0;
    }
    if(command=="--hud-sweep") {
        expect(argc==2 || (argc==3 && std::filesystem::is_directory(argv[2])),"--hud-sweep [output directory]");
        if(argc==3) startExport(argv[2]);
        hudSweep(gpu,argc==3?argv[2]:"");
        panePointer(gpu);return 0;
    }
    // Repeat the new split, recovered incident light and finish on the
    // same recorded input. Old recordings may retain raw left-eye data
    // only; never substitute a copy for the other eye.
    const bool litStudy=command=="--study-illuminated";
    const bool withReaders=command=="--study-witness";
    const bool rays=command=="--study-sky";
    const bool pair=command=="--study-pair" || rays;
    const bool reflection=command=="--study-mirror";
    const bool response=command=="--study-response";
    const bool repairs=command=="--study-repairs";
    const bool incident=command=="--study-incident" || repairs || litStudy;
    const bool withLight=command=="--study-light" || incident;
    if(command=="--study" || withLight || command=="--study-split" || command=="--study-sequence" || pair || withReaders || reflection || response) {
        expect(argc>=5,"Usage: --study|--study-split|--study-sequence|--study-response|--study-sky OUT TAG pose [pose ...]");
        DWORD_PTR process{},system{};
        if(!gpu) expect(GetProcessAffinityMask(GetCurrentProcess(),&process,&system) && process &&
                        SetProcessAffinityMask(GetCurrentProcess(),process&(~process+1)),"Limit software replay");
        const auto out=std::filesystem::absolute(argv[2]);
        expect(std::filesystem::is_directory(out) && !std::filesystem::equivalent(out,std::filesystem::current_path()),
               "Choose a separate existing output directory");
        startExport(out);
        const bool sequence=command=="--study-sequence";
        std::unique_ptr<Fixture> sample;
        for(int i=4;i<argc;++i) {
            if(!sample || !sequence) sample=std::make_unique<Fixture>(gpu,!gpu);
            bool stereo=pair;
            if(litStudy) {
                std::string p=argv[i];
                if(p.size()==1)p="0"+p;
                expect(p.size()==2 && p.find_first_not_of("0123456789")==std::string::npos,"Bad illuminated pose");
                stereo=std::filesystem::exists(p+"-1-native.ppm");
            }
            recheck(*sample,argv[3],argv[i],command=="--study-split" || withReaders || response || litStudy,sequence,false,false,
                    nullptr,out,withReaders,stereo,reflection,response,withLight,rays,incident,repairs);
        }
        return 0;
    }
    Fixture f(gpu,command=="--shore" || command=="--bank-depth");
    if(command=="--bank-depth") {
        expect(argc>=3,"Usage: --bank-depth pose [pose ...]");
        std::pair<size_t,size_t> total{};
        for(int i=2;i<argc;++i) recheck(f,"bank",argv[i],false,false,false,false,&total);
        std::printf("Bank depth replay: %zu / %zu overwritten across %d poses.\n",total.second,total.first,argc-2);
        expect(total.first>0 && total.second==0,"Off-screen material failed to survive opaque lighting");
        return 0;
    }
    if(command=="--display-codes") {displayCodes(f);return 0;}
    if(command=="--halo") {haloOwnership(f);return 0;}
    if(command=="--ground-marks") {mountedGlass(f);return 0;}
    if(command=="--eye-bloom") {eyeBloom(f);return 0;}
    if(command=="--optical-edge") {edgeColours(f);return 0;}
    if(command=="--photometry" || command=="--optical-motion") {
        expect(argc>=3,"Usage: --photometry pose [pose ...]");
        for(int i=2;i<argc;++i)measureOptics(f,argv[i],command=="--optical-motion");
        return 0;
    }
    if(command=="--history-slope") {historySlope(f);return 0;}
    if(command=="--contours") {contourCoverage(f);return 0;}
    if(command=="--lower-sky") {lowerSky(f);nearSky(f);return 0;}
    if(command=="--lens") {visibleLens(f);lensPasses(f);return 0;}
    if(command=="--exposure") {exposureOwnership(f);return 0;}
    if(command=="--edge-projection") {edgeProjection(f);return 0;}
    if(command=="--sky-tiles"){skyTiles(f);return 0;}
    if(command=="--visibility" || command=="--gpu-visibility") {
        waterSurfaceMotion(f,true,gpu);
        return 0;
    }
    if(command=="--shore") {
        shoreline(f);
        twoPassLight(f);
        waterOcclusion(f);
        waterSurfaceMotion(f);
        return 0;
    }
    if(command=="--pattern") {reflectedPattern(f);return 0;}
    if(command=="--shadow-grid") {shadowGrid(f);return 0;}
    if(command=="--true-light") {lampLimit();smallerShadow(f);shadowGrid(f);lampBehind(f);return 0;}
    if(command=="--stationary") {stationaryReference(f);return 0;}
    if(command=="--surface-guide") {surfaceGuide(f);return 0;}
    if(command=="--oblique") {obliqueFootprint(f);footprintJoin(f);return 0;}
    if(command=="--near-light") {gamePixelDetail(f);obliqueFootprint(f);footprintJoin(f);stretchedPixel(f);unseenFacets(f);rememberedEdge(f);
        steadyTexture(f);hiddenOutline(f,2);hiddenOutline(f,8.7f);
        const double fixed=hiddenBeside(f,false),toward=hiddenBeside(f,true);
        expect(toward<20,"A near figure left a patch of foreign light on the wall behind it");
        expect(fixed>2*toward+20,"The search towards the outline no longer decides the light behind a near figure");
        return 0;}
    if(command=="--mixed-outline") {mixedOutline(f);return 0;}
    if(command=="--slopes") {
        mirrorCoverage(f);
        mirrorCoverage(f,1.25f,.42f);
        mirrorCoverage(f,-1.25f,.42f);
        mirrorCoverage(f,0,2.5f);
        mirrorCoverage(f,0,-3.25f);
        mirrorCoverage(f,2.15f,-.35f);
        mirrorCoverage(f,-2.15f,.35f);
        mirrorCoverage(f,1,-2.75f);
        mirrorOcclusion(f,-1.25f);
        mirrorOcclusion(f,1.25f);
        return 0;
    }
    if(gpu && command=="--benchmark") {timeReflections(f);return 0;}
    if(command=="--gap-fill") {
        missingForeground(f);
        closedSurfaces(f);
        protectNativeFloor(f);
        recoverMissingObject(f);
        recoverVisibleSide(f);
        thinGeometry(f);
        return 0;
    }
    if(command=="--sky-memory") {
        paintedSky(f);
        lastingSky(f);
        return 0;
    }
    if(command=="--sky-steady") {steadySky(f,gpu);return 0;}
    if(gpu && command=="--sky-motion") {steadySky(f,true,SkyGroup::Motion);return 0;}
    if(command=="--sky-curve") {steadySky(f,true,SkyGroup::Curve);return 0;}
    if(gpu && command=="--sky-edges") {steadySky(f,true,SkyGroup::Edges);return 0;}
    if(gpu && command=="--sky-occlusion") {steadySky(f,true,SkyGroup::Occlusion);return 0;}
    if(command=="--sky-gate") {SteadySky s(f);skyUnderACurve(s,80,false);skyUnderACurve(s,80,true);skyThroughAGate(s,90);return 0;}
    if(command=="--sky-coverage") {
        widerSky(f);
        cloudBoundary(f);
        expect(f.device->GetDeviceRemovedReason()==S_OK,"Device removed");
        return 0;
    }
    if(command=="--motion") {
        mirrorMotion(f);
        mirrorCoverage(f);
        mirrorOcclusion(f);
        waterSurfaceMotion(f);
        mirrorGap(f);
        lightAtBoundary(f);
        edgeProjection(f);
        cloudBoundary(f);
        expect(f.device->GetDeviceRemovedReason()==S_OK,"Device removed");
        return 0;
    }
    if(argc==2 && std::string(argv[1])=="--wedge") {
        reserveExport(64ULL*(4096+3ULL*W*H));
        f.frame.info.camera.front[2]=f.frame.info.camera.up[1]=1;
        std::fill(f.depth.begin(),f.depth.end(),.02f);
        f.upload();
        auto& m=f.frame.info;
        f.pointer=&f.frame;
        for(unsigned i=0;i<64;i++) {
            auto view=pose();
            // An asymmetric close view keeps the low physical emitter
            // and its moving target inside this small diagnostic image.
            const float focus=460.f;
            const float t=6.2831853f*i/64;
            view.left=-(view.right=W/(2.f*focus));
            view.up=.096f;view.down=view.up-H/focus;
            m.lens={view.right,.5f};
            m.cursorX=(250.5f-153*std::cos(t))/W;
            m.cursorY=.5f+(95.5f+62*std::sin(t))/focus-view.up;
            m.pointerPhase=6.2831853f*(i%32)/32;
            for(UINT y=0;y<H;y++) for(UINT x=0;x<W;x++) {
                unsigned value=34u+unsigned(std::clamp((int(x)+int(y)-400)*1.57f,0.f,176.f));
                f.rgb[y*W+x]=0xff000000u+value*0x010101u;
            }
            f.upload();
            const auto result=f.render(view,f.depth,false,true,W,H,false,false,nullptr,false,nullptr,
                                       false,false,false,true,2,false,f.rgb.data());
            std::string name="wedge-"+std::to_string(100+i)+".ppm";
            expect(!std::filesystem::exists(name),"Wedge output already exists");
            std::ofstream out(name,std::ios::binary);
            out<<"P6\n"<<W<<" "<<H<<"\n255\n";
            for(UINT y=0;y<H;y++) for(UINT x=0;x<W;x++) {
                auto c=result.at(x,y);
                out.write(reinterpret_cast<char*>(&c),3);
            }
            expect(bool(out),"Writing wedge sample failed");
        }
        return 0;
    }
    if(argc>1) {
        if(command=="--mirror-arc") {
            expect(argc==4,"Usage: --mirror-arc TAG pose");
            recheck(f,argv[2],argv[3],false,false,false,true);
            return 0;
        }
        const bool opaque=command=="--opaque" || command=="--opaque-sequence";
        const bool resplit=opaque || command=="--resplit" || command=="--resplit-sequence";
        const bool retain=command=="--sequence" || command=="--resplit-sequence" || command=="--opaque-sequence";
        expect(argc>=4 && (resplit || retain || command=="--recheck"),"Usage: --recheck|--resplit|--opaque|--sequence TAG pose [pose ...]");
        for(int i=3;i<argc;++i) {
            if(i>3 && !retain) {
                Fixture independent(gpu);
                recheck(independent,argv[2],argv[i],resplit,false,opaque);
            } else recheck(f,argv[2],argv[i],resplit,retain,opaque);
        }
        return 0;
    }
    worldResolve(f);finishRoutes(f);visibleLens(f);
    stereo(f);
    screenInputs(f);
    reflectedPattern(f);
    mirrorMotion(f);
    mirrorCoverage(f);
    waterSurfaceMotion(f);
    mirrorGap(f);
    mirrorOcclusion(f);
    effectDepth(f);
    splitPass(f);
    displayResponse(f);
    displayOwnership(f);
    haloOwnership(f);
    exposureOwnership(f);
    mountedGlass(f);
    silhouetteDisplay(f);
    clearGlassSky(f);
    translucentRim(f);
    receiverLight(f);
    measuredLighting(f);
    historySlope(f);
    directionalReference(f);
    stationaryReference(f);
    lampLimit();smallerShadow(f);shadowGrid(f);lampBehind(f);
    grazingReceiver(f);
    gamePixelDetail(f);obliqueFootprint(f);footprintJoin(f);stretchedPixel(f);
    unseenFacets(f);
    rememberedEdge(f);
    steadyTexture(f);
    mixedOutline(f);
    contourCoverage(f);
    hiddenOutline(f,2);hiddenOutline(f,8.7f);
    edgeProjection(f);
    remoteSupport(f);
    stereoSilhouette(f);
    transparentGeometry(f);
    playerCrop();pointerStereo();shoreline(f);twoPassLight(f);waterOcclusion(f);receiverRegressions();
    skySilhouette(f);
    lowerSky(f);
    paintedSky(f);
    lastingSky(f);
    widerSky(f);
    cloudBoundary(f);
    turns(f);
    missingForeground(f);
    closedSurfaces(f);
    protectNativeFloor(f);
    recoverMissingObject(f);
    recoverVisibleSide(f);
    thinGeometry(f);
    farPlane(f);
    softenedEdges(f);
    aerialPerspective(f);
    panoramaLighting(f);
    orbitAndSeams(f);
    automaticHistory(f);
    colorsAndRejection(f);
    expect(f.device->GetDeviceRemovedReason()==S_OK,"Device removed");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Lit stereo failed. %s\n",e.what());
    return 1;
}
