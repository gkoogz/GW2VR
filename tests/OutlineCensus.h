#pragma once
// Rig only: writes down once how the game makes the outline of the selected
// target. "flag outline-census 0" records the next whole frame and switches
// itself back on. Everything goes to D:/GW2VR/Claude/swarm/scratch/outline/<n>:
//   frame.txt   one line per draw and dispatch up to the finished world, with
//               its targets, stencil, blending, inputs, and whether the same
//               mesh was drawn before in this frame ("again=")
//   *.dxbc      the programs of the draws that matter (see `wanted`)
//   *.cb        their pixel constants
//   *.raw       what each such run of draws left in its target, and the
//               stencil of the scene
// It reads back on the game's thread and holds the game for about a second.
// No interface has been drawn at that point, so no names or chat are in it.
#ifdef GW2VR_RIG
#include "LightDump.h"
#include "../src/LiveSwitch.h"
#include "../third_party/good_render/good_render.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <windows.h>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace vr {
namespace switches { inline LiveSwitch outlineCensus{"outline-census"}; } // off: one frame
class OutlineCensus {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    static constexpr const char* root="D:/GW2VR/Claude/swarm/scratch/outline/";
    std::string folder_; // a new number for every record
    static constexpr unsigned mostPictures=32,mostDraws=6000;
    FILE* out_{};
    unsigned draws_{},moment_{},pictures_{};
    std::vector<Ptr<ID3D11Resource>> resources_; // held for one frame, so that a number is one thing
    std::map<std::tuple<void*,UINT,void*,UINT,UINT,INT>,unsigned> meshes_;
    std::set<ID3D11DeviceChild*> programs_;
    Ptr<ID3D11Resource> scene_,depth_,open_;
    std::string openName_;
    LightDump* code_{};
    unsigned number(ID3D11View* view) {
        if(!view) return 0;
        Ptr<ID3D11Resource> r;view->GetResource(&r);
        for(size_t i=0;i<resources_.size();++i) if(resources_[i]==r) return unsigned(i+1);
        resources_.push_back(r);
        return unsigned(resources_.size());
    }
    void describe(const char* name,ID3D11View* view,DXGI_FORMAT format) {
        Ptr<ID3D11Resource> r;view->GetResource(&r);
        Ptr<ID3D11Texture2D> t;
        if(FAILED(r.As(&t))) {std::fprintf(out_," %s=#%u:other",name,number(view));return;}
        D3D11_TEXTURE2D_DESC d{};t->GetDesc(&d);
        std::fprintf(out_," %s=#%u:%ux%uf%d/%dm%u",name,number(view),d.Width,d.Height,int(d.Format),int(format),d.MipLevels);
    }
    bool save(const std::string& name,const void* data,size_t size) {
        FILE* f=nullptr;
        if(fopen_s(&f,(folder_+name).c_str(),"wb") || !f) return false;
        std::fwrite(data,1,size,f);std::fclose(f);
        return true;
    }
    void picture(ID3D11DeviceContext* c,ID3D11Resource* r,const std::string& name) {
        Ptr<ID3D11Texture2D> t,copy;
        if(!r || pictures_>=mostPictures || FAILED(r->QueryInterface(IID_PPV_ARGS(&t)))) return;
        D3D11_TEXTURE2D_DESC d{};t->GetDesc(&d);
        if(d.SampleDesc.Count!=1 || d.Width>4096 || d.Height>4096 || d.Width<16) return;
        Ptr<ID3D11Device> device;c->GetDevice(&device);
        d.Usage=D3D11_USAGE_STAGING;d.BindFlags=d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        d.MipLevels=d.ArraySize=1;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&copy))) return;
        c->CopySubresourceRegion(copy.Get(),0,0,0,0,t.Get(),0,nullptr);
        D3D11_MAPPED_SUBRESOURCE m{};
        if(FAILED(c->Map(copy.Get(),0,D3D11_MAP_READ,0,&m))) return;
        save(name+".f"+std::to_string(int(d.Format))+"."+std::to_string(d.Width)+"x"+std::to_string(d.Height)+
             ".p"+std::to_string(m.RowPitch)+".raw",m.pData,size_t(m.RowPitch)*d.Height);
        c->Unmap(copy.Get(),0);
        ++pictures_;
    }
    void constants(ID3D11DeviceContext* c,ID3D11Buffer* b,const std::string& name) {
        D3D11_BUFFER_DESC d{};b->GetDesc(&d);
        if(d.ByteWidth>65536) return;
        Ptr<ID3D11Device> device;c->GetDevice(&device);
        d.Usage=D3D11_USAGE_STAGING;d.BindFlags=d.MiscFlags=d.StructureByteStride=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        Ptr<ID3D11Buffer> copy;
        D3D11_MAPPED_SUBRESOURCE m{};
        if(FAILED(device->CreateBuffer(&d,nullptr,&copy))) return;
        c->CopyResource(copy.Get(),b);
        if(FAILED(c->Map(copy.Get(),0,D3D11_MAP_READ,0,&m))) return;
        save(name,m.pData,d.ByteWidth);
        c->Unmap(copy.Get(),0);
    }
    void program(ID3D11DeviceChild* p,const char* stage) {
        if(!p || !programs_.insert(p).second) return;
        const auto code=code_?code_->code(p):std::vector<uint8_t>{};
        char name[64];
        std::snprintf(name,sizeof name,"%s-%p.dxbc",stage,static_cast<void*>(p));
        if(!code.empty()) save(name,code.data(),code.size());
    }
    // What the run of draws into one target left there.
    void closeTarget(ID3D11DeviceContext* c) {
        if(open_) picture(c,open_.Get(),openName_);
        open_.Reset();
    }
    void finish(ID3D11DeviceContext* c) {
        closeTarget(c);
        picture(c,depth_.Get(),"stencil-world-finished");
        std::fprintf(out_,"draws %u, pictures %u\n",draws_,pictures_);
        std::fclose(out_);out_=nullptr;
        resources_.clear();meshes_.clear();programs_.clear();
        scene_.Reset();depth_.Reset();
        LiveSwitch::set("outline-census",true);
    }
public:
    void frame(ID3D11DeviceContext* c,LightDump& code) {
        if(out_) {std::fprintf(out_,"the world was not finished in this frame\n");finish(c);return;}
        if(switches::outlineCensus.on()) return;
        CreateDirectoryA(root,nullptr);
        bool made=false;
        for(int i=1;i<100 && !made;++i) {
            folder_=std::string(root)+std::to_string(i)+"/";
            made=CreateDirectoryA(folder_.c_str(),nullptr)!=FALSE;
        }
        if(!made || fopen_s(&out_,(folder_+"frame.txt").c_str(),"w") || !out_) {
            out_=nullptr;LiveSwitch::set("outline-census",true);return;
        }
        code_=&code;draws_=moment_=pictures_=0;
        std::fprintf(out_,"One frame. #n numbers a resource, f texture format/view format, z=test/write/comparison, "
            "s=stencil on/read mask/write mask/reference front function,fail,depth fail,pass, "
            "blend=on source>destination operation (alpha) write mask. Direct3D 11 values.\n");
    }
    void moment(const good_render::Moment& m) {
        if(!out_ || !m.context) return;
        std::fprintf(out_,"== moment %u ==\n",m.moment);
        closeTarget(m.context);
        if(m.moment==good_render::MOMENT_AFTER_OPAQUE || (!scene_ && m.moment<=good_render::MOMENT_SURFACE_END)) {
            Ptr<ID3D11RenderTargetView> rt;Ptr<ID3D11DepthStencilView> z;
            m.context->OMGetRenderTargets(1,&rt,&z);
            if(rt) rt->GetResource(&scene_);
            if(z) z->GetResource(&depth_);
            std::fprintf(out_,"scene target #%u depth #%u\n",number(rt.Get()),number(z.Get()));
        }
        if(m.moment==good_render::MOMENT_SURFACE_END) {
            picture(m.context,scene_.Get(),"scene-surface-end");
            picture(m.context,depth_.Get(),"stencil-surface-end");
        }
        moment_=m.moment+1;
        if(m.moment>=good_render::MOMENT_WORLD_FINISHED) finish(m.context);
    }
    void dispatch(ID3D11DeviceContext* c,UINT x,UINT y,UINT z) {
        if(!out_) return;
        std::fprintf(out_,"%u DISPATCH %u %u %u after moment %u",draws_++,x,y,z,moment_);
        ID3D11ShaderResourceView* v[8]{};ID3D11UnorderedAccessView* u[4]{};
        c->CSGetShaderResources(0,8,v);c->CSGetUnorderedAccessViews(0,4,u);
        char name[8];
        for(int i=0;i<8;++i) if(v[i]) {
            D3D11_SHADER_RESOURCE_VIEW_DESC d{};v[i]->GetDesc(&d);
            std::snprintf(name,sizeof name,"t%d",i);describe(name,v[i],d.Format);v[i]->Release();
        }
        for(int i=0;i<4;++i) if(u[i]) {
            D3D11_UNORDERED_ACCESS_VIEW_DESC d{};u[i]->GetDesc(&d);
            std::snprintf(name,sizeof name,"u%d",i);describe(name,u[i],d.Format);u[i]->Release();
        }
        std::fputc('\n',out_);
    }
    void draw(ID3D11DeviceContext* c,UINT n,UINT first,INT base,UINT copies,bool direct) {
        if(!out_ || draws_>=mostDraws) return;
        const unsigned id=draws_++;
        ID3D11RenderTargetView* rts[4]{};Ptr<ID3D11DepthStencilView> dsv;
        c->OMGetRenderTargets(4,rts,&dsv);
        Ptr<ID3D11Resource> to;
        if(rts[0]) rts[0]->GetResource(&to);
        // Everything after the see-through pass, and whatever is drawn after
        // the solid world into another picture than the scene's.
        const bool wanted=moment_>good_render::MOMENT_SURFACE_END || (moment_ && scene_ && to && to!=scene_);
        if(open_ && open_!=to) closeTarget(c);
        Ptr<ID3D11Buffer> vb,ib;UINT stride{},offset{},at{};DXGI_FORMAT index{};
        c->IAGetVertexBuffers(0,1,&vb,&stride,&offset);c->IAGetIndexBuffer(&ib,&index,&at);
        D3D11_PRIMITIVE_TOPOLOGY top{};c->IAGetPrimitiveTopology(&top);
        const auto mesh=std::make_tuple(static_cast<void*>(vb.Get()),offset,static_cast<void*>(direct?nullptr:ib.Get()),n,first,base);
        const auto [seen,fresh]=meshes_.emplace(mesh,id);
        UINT count=1;D3D11_VIEWPORT vp{};c->RSGetViewports(&count,&vp);
        Ptr<ID3D11DepthStencilState> zs;UINT ref{};c->OMGetDepthStencilState(&zs,&ref);
        D3D11_DEPTH_STENCIL_DESC z{};z.DepthEnable=TRUE;z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;z.DepthFunc=D3D11_COMPARISON_LESS;
        if(zs) zs->GetDesc(&z);
        Ptr<ID3D11BlendState> bs;FLOAT factor[4];UINT mask;c->OMGetBlendState(&bs,factor,&mask);
        D3D11_BLEND_DESC b{};b.RenderTarget[0].RenderTargetWriteMask=15;
        if(bs) bs->GetDesc(&b);
        const auto& t=b.RenderTarget[0];
        Ptr<ID3D11VertexShader> vs;Ptr<ID3D11PixelShader> ps;c->VSGetShader(&vs,nullptr,nullptr);c->PSGetShader(&ps,nullptr,nullptr);
        std::fprintf(out_,"%u n=%u first=%u base=%d copies=%u direct=%u top=%d stride=%u vp=%.0f,%.0f,%.0fx%.0f",
            id,n,first,base,copies,unsigned(direct),int(top),stride,vp.TopLeftX,vp.TopLeftY,vp.Width,vp.Height);
        if(!fresh) std::fprintf(out_," again=%u",seen->second);
        std::fprintf(out_," z=%d/%d/%d s=%d/%x/%x/%u %d,%d,%d,%d blend=%d %d>%d op%d (%d>%d op%d) mask=%x vs=%p ps=%p",
            z.DepthEnable,int(z.DepthWriteMask),int(z.DepthFunc),z.StencilEnable,z.StencilReadMask,z.StencilWriteMask,ref,
            int(z.FrontFace.StencilFunc),int(z.FrontFace.StencilFailOp),int(z.FrontFace.StencilDepthFailOp),int(z.FrontFace.StencilPassOp),
            t.BlendEnable,int(t.SrcBlend),int(t.DestBlend),int(t.BlendOp),int(t.SrcBlendAlpha),int(t.DestBlendAlpha),int(t.BlendOpAlpha),
            unsigned(t.RenderTargetWriteMask),static_cast<void*>(vs.Get()),static_cast<void*>(ps.Get()));
        char name[8];
        for(int i=0;i<4;++i) if(rts[i]) {
            D3D11_RENDER_TARGET_VIEW_DESC d{};rts[i]->GetDesc(&d);
            std::snprintf(name,sizeof name,"rt%d",i);describe(name,rts[i],d.Format);rts[i]->Release();
        }
        if(dsv) {D3D11_DEPTH_STENCIL_VIEW_DESC d{};dsv->GetDesc(&d);describe("ds",dsv.Get(),d.Format);}
        ID3D11ShaderResourceView* v[16]{};
        c->PSGetShaderResources(0,16,v);
        for(int i=0;i<16;++i) if(v[i]) {
            D3D11_SHADER_RESOURCE_VIEW_DESC d{};v[i]->GetDesc(&d);
            std::snprintf(name,sizeof name,"t%d",i);
            if(wanted) describe(name,v[i],d.Format);
            v[i]->Release();
        }
        std::fputc('\n',out_);
        if(!wanted) return;
        program(vs.Get(),"vs");program(ps.Get(),"ps");
        ID3D11Buffer* pb[4]{};c->PSGetConstantBuffers(0,4,pb);
        for(int i=0;i<4;++i) if(pb[i]) {
            if(moment_>good_render::MOMENT_SURFACE_END)
                constants(c,pb[i],"d"+std::to_string(id)+"-ps"+std::to_string(i)+".cb");
            pb[i]->Release();
        }
        open_=to;
        openName_="d"+std::to_string(id)+"-target";
    }
};
} // namespace vr
#endif
