#pragma once
#include "Snapshot.h"
#include "LiveSwitch.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <windows.h>
#include <vector>
#include <string>
#include <cstdio>
#include <cstring>

namespace vr {
namespace switches {
// For the test rig only, to find one effect that comes out wrong in the eyes.
// It stays on. "flag effect-census 0" writes, for six scenes (every fourth
// captured one), what the game had bound for every draw of the see-through
// pass and what the add-on took of it, to gw2vr-effect-census.txt in the
// user's temporary folder. "flag effect-census 1" makes it ready again.
// Numbers only: states, sizes and formats, no picture and no program.
inline LiveSwitch effectCensus{"effect-census"};
}
// One line per draw between the frozen solid picture and the end of the
// see-through pass. Kept in memory while the scene is drawn and written
// once at its end, on the game's thread: a rig tool, never on for a player.
class EffectCensus {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
public:
    static constexpr unsigned scenes=6,spacing=4,slots=8;
    struct Image {UINT w{},h{},format{},levels{};};
    struct Row {
        UINT n{},topology{};
        bool direct{},mark{},restart{};
        // As the game bound it.
        bool depthOn{},depthWrite{},stencil{},blendOn{},scissor{},sceneTarget{};
        UINT depthFunc{},src{},dst{},op{},srcAlpha{},dstAlpha{},opAlpha{},writeMask{},sampleMask{};
        UINT cull{};
        INT bias{};
        float slope{},factor[4]{};
        uintptr_t vs{},ps{};
        Image game[slots];
        UINT higher{}; // textures bound in slots 8 to 15, one bit each
        UINT gameConstants[4]{};
        // What the add-on took.
        bool staged{},surfaceOnly{},strict{},material{},diffuseOnly{};
        UINT overlay{},keptSrc{},keptDst{},instances{};
        UINT refusal{},screenInputs{},programBytes{},programHash{},programTextures{},programConstants{};
        Image copy[slots];
        UINT copyConstants[4]{};
        std::vector<float> values;  // the first constant buffer, of large effect meshes
    };
private:
    std::vector<Row> rows_;
    // The pixel programs of blended sheets that write depth, kept until the
    // scene is written: their listing says what each texture slot is for.
    struct Listing {UINT hash{};std::vector<uint8_t> code;};
    std::vector<Listing> listings_;
    bool active_{},idle_{true},open_{},fresh_{};
    unsigned left_{},gap_{},series_{},sequence_{},restarts_{};
    size_t work_{};
    static Image describe(ID3D11ShaderResourceView* view) {
        Image image;
        if(!view) return image;
        Ptr<ID3D11Resource> res;
        Ptr<ID3D11Texture2D> tex;
        view->GetResource(&res);
        if(!res || FAILED(res.As(&tex))) {image.format=~0u;return image;}
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        image={d.Width,d.Height,UINT(d.Format),d.MipLevels};
        return image;
    }
public:
    bool active() const noexcept {return active_;}
    bool fresh() const noexcept {return fresh_;}
    const std::vector<Row>& rows() const noexcept {return rows_;}
    // Where a scene's solid picture is frozen. The same scene can begin
    // again when the game goes back to solid scenery.
    void begin(unsigned sequence) {
        if(active_ && sequence==sequence_) {
            Row row;
            row.restart=true;
            rows_.push_back(row);
            open_=false;fresh_=true;++restarts_;
            return;
        }
        active_=open_=fresh_=false;
        if(switches::effectCensus.on()) {idle_=true;return;}
        if(idle_) {idle_=false;left_=scenes;gap_=0;++series_;}
        if(!left_) return;
        if(gap_) {--gap_;return;}
        gap_=spacing-1;--left_;
        rows_.clear();rows_.reserve(2048);listings_.clear();
        sequence_=sequence;restarts_=0;
        active_=fresh_=true;
    }
    // Ahead of a draw: what the game has bound. `work` is the number of draws
    // the add-on has taken so far.
    void draw(ID3D11DeviceContext* c,UINT n,bool direct,bool mark,uintptr_t sceneColor,size_t work) {
        fresh_=false;
        if(!active_ || rows_.size()>=8192) return;
        Row row;
        row.n=n;row.direct=direct;row.mark=mark;
        D3D11_PRIMITIVE_TOPOLOGY topology{};
        c->IAGetPrimitiveTopology(&topology);
        row.topology=UINT(topology);
        Ptr<ID3D11DepthStencilState> depth;
        c->OMGetDepthStencilState(&depth,nullptr);
        D3D11_DEPTH_STENCIL_DESC z{};
        z.DepthEnable=TRUE;z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;z.DepthFunc=D3D11_COMPARISON_LESS;
        if(depth) depth->GetDesc(&z);
        row.depthOn=z.DepthEnable;row.depthWrite=z.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ZERO;
        row.depthFunc=UINT(z.DepthFunc);row.stencil=z.StencilEnable;
        Ptr<ID3D11BlendState> blend;
        c->OMGetBlendState(&blend,row.factor,&row.sampleMask);
        D3D11_BLEND_DESC b{};
        b.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        if(blend) blend->GetDesc(&b);
        const auto& t=b.RenderTarget[0];
        row.blendOn=t.BlendEnable;row.src=UINT(t.SrcBlend);row.dst=UINT(t.DestBlend);row.op=UINT(t.BlendOp);
        row.srcAlpha=UINT(t.SrcBlendAlpha);row.dstAlpha=UINT(t.DestBlendAlpha);row.opAlpha=UINT(t.BlendOpAlpha);
        row.writeMask=t.RenderTargetWriteMask;
        Ptr<ID3D11RasterizerState> raster;
        c->RSGetState(&raster);
        D3D11_RASTERIZER_DESC r{};
        r.CullMode=D3D11_CULL_BACK;
        if(raster) raster->GetDesc(&r);
        row.cull=UINT(r.CullMode);row.bias=r.DepthBias;row.slope=r.SlopeScaledDepthBias;row.scissor=r.ScissorEnable;
        Ptr<ID3D11RenderTargetView> rt;
        c->OMGetRenderTargets(1,&rt,nullptr);
        row.sceneTarget=rt && reinterpret_cast<uintptr_t>(rt.Get())==sceneColor;
        Ptr<ID3D11VertexShader> vs;
        Ptr<ID3D11PixelShader> ps;
        c->VSGetShader(&vs,nullptr,nullptr);
        c->PSGetShader(&ps,nullptr,nullptr);
        row.vs=reinterpret_cast<uintptr_t>(vs.Get());row.ps=reinterpret_cast<uintptr_t>(ps.Get());
        Ptr<ID3D11ShaderResourceView> views[16];
        c->PSGetShaderResources(0,16,views[0].GetAddressOf());
        for(unsigned i=0;i<16;++i) {
            if(i<slots) row.game[i]=describe(views[i].Get());
            else if(views[i]) row.higher|=1u<<i;
        }
        Ptr<ID3D11Buffer> buffers[4];
        c->PSGetConstantBuffers(0,4,buffers[0].GetAddressOf());
        for(unsigned i=0;i<4;++i) if(buffers[i]) {
            D3D11_BUFFER_DESC d{};
            buffers[i]->GetDesc(&d);
            row.gameConstants[i]=d.ByteWidth;
        }
        // Waits for the graphics card. For the rig only, like all of this.
        if((n>=5000 || (n==36 && !row.depthOn)) && !row.depthWrite && buffers[0]) {
            D3D11_BUFFER_DESC d{};
            buffers[0]->GetDesc(&d);
            d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            Ptr<ID3D11Device> device;Ptr<ID3D11Buffer> copy;
            c->GetDevice(&device);
            D3D11_MAPPED_SUBRESOURCE m{};
            if(SUCCEEDED(device->CreateBuffer(&d,nullptr,&copy))) {
                c->CopyResource(copy.Get(),buffers[0].Get());
                if(SUCCEEDED(c->Map(copy.Get(),0,D3D11_MAP_READ,0,&m))) {
                    const auto* f=static_cast<const float*>(m.pData);
                    row.values.assign(f,f+d.ByteWidth/4);
                    c->Unmap(copy.Get(),0);
                }
            }
        }
        rows_.push_back(row);
        open_=true;work_=work;
    }
    // After the add-on has looked at that draw: `last` is the newest draw it
    // holds, taken for this one only if the count grew by exactly one.
    void close(size_t work,const Snapshot* last,const Material* material) {
        if(!active_ || !open_ || rows_.empty()) return;
        open_=false;
        if(work!=work_+1 || !last) return;
        auto& row=rows_.back();
        row.staged=true;row.surfaceOnly=last->surfaceOnly;row.strict=last->strictDepth;
        row.overlay=UINT(last->overlay);row.keptSrc=UINT(last->factors.src);row.keptDst=UINT(last->factors.dst);
        row.instances=last->instanceCount;
        if(!material) return;
        row.material=true;row.screenInputs=material->screenInputs;
        if(const auto* p=material->program.get()) {
            const auto& code=p->code.empty()?p->diffuseSource:p->code;
            UINT hash=2166136261u;
            for(const auto byte:code) hash=(hash^byte)*16777619u;
            row.programBytes=UINT(code.size());row.programHash=hash;
            row.programTextures=p->textures;row.programConstants=p->constants;
            row.diffuseOnly=p->needsDiffuse;row.refusal=p->refusal;
            if(((row.depthWrite && row.blendOn) || row.n>=5000) && !code.empty() && listings_.size()<12) {
                bool known=false;
                for(const auto& l:listings_) known|=l.hash==hash;
                if(!known) listings_.push_back({hash,std::vector<uint8_t>(code.begin(),code.end())});
            }
        }
        for(unsigned i=0;i<slots;++i) if(const auto* image=material->textures[i].get())
            row.copy[i]={image->w,image->h,UINT(image->format),image->level+1000u};
        for(unsigned i=0;i<4;++i) row.copyConstants[i]=UINT(material->constants[i].size());
    }
    static std::string defaultPath() {
        char folder[MAX_PATH]{};
        const auto length=GetTempPathA(MAX_PATH,folder);
        if(!length || length>=MAX_PATH) return {};
        return std::string(folder)+"gw2vr-effect-census.txt";
    }
    // At the end of the scene's see-through pass.
    bool write(const std::string& path=defaultPath()) {
        if(!active_) return false;
        active_=open_=false;
        FILE* file=nullptr;
        if(path.empty() || fopen_s(&file,path.c_str(),"a") || !file) return false;
        std::fprintf(file,"scene %u of series %u: %zu draws after the solid picture, begun again %u times. "
            "Numbers are Direct3D 11 values. z=test/write/comparison, blend=on source>destination operation "
            "(alpha source>destination operation), tex=width x height f format m levels (L level of the copy), cb=bytes, "
            "way: 0 left as the game painted it, 1 to 5 drawn again (alpha, premultiplied, additive with alpha, additive, own factors).\n",
            sequence_,series_,rows_.size()-restarts_,restarts_);
        unsigned number=0;
        for(const auto& r:rows_) {
            if(r.restart) {std::fprintf(file,"-- solid scenery again, the pass begins anew --\n");continue;}
            std::fprintf(file,"%u n=%u direct=%u top=%u z=%u/%u/%u stencil=%u blend=%u %u>%u op%u (%u>%u op%u) write=%u samples=%x "
                "factor=%.2f,%.2f,%.2f,%.2f cull=%u bias=%d slope=%.3f scissor=%u scene=%u vs=%06x ps=%06x tex=",
                number++,r.n,unsigned(r.direct),r.topology,unsigned(r.depthOn),unsigned(r.depthWrite),r.depthFunc,
                unsigned(r.stencil),unsigned(r.blendOn),r.src,r.dst,r.op,r.srcAlpha,r.dstAlpha,r.opAlpha,r.writeMask,r.sampleMask,
                r.factor[0],r.factor[1],r.factor[2],r.factor[3],r.cull,r.bias,r.slope,unsigned(r.scissor),unsigned(r.sceneTarget),
                unsigned(r.vs&0xffffff),unsigned(r.ps&0xffffff));
            for(unsigned i=0;i<slots;++i) {
                const auto& g=r.game[i];
                if(g.format==~0u) std::fprintf(file,"other,");
                else if(g.w) std::fprintf(file,"%ux%uf%um%u,",g.w,g.h,g.format,g.levels);
                else std::fprintf(file,"-,");
            }
            std::fprintf(file," high=%x cb=%u,%u,%u,%u | mark=%u taken=%u",r.higher,r.gameConstants[0],r.gameConstants[1],
                r.gameConstants[2],r.gameConstants[3],unsigned(r.mark),unsigned(r.staged));
            if(r.staged) {
                std::fprintf(file," see-through=%u strict=%u way=%u kept=%u>%u instances=%u material=%u",
                    unsigned(r.surfaceOnly),unsigned(r.strict),r.overlay,r.keptSrc,r.keptDst,r.instances,unsigned(r.material));
                if(r.material) {
                    std::fprintf(file," program=%u:%08x reads=%x constants=%x plain=%u refused=%u screen=%x tex=",
                        r.programBytes,r.programHash,r.programTextures,r.programConstants,unsigned(r.diffuseOnly),r.refusal,r.screenInputs);
                    for(unsigned i=0;i<slots;++i) {
                        const auto& g=r.copy[i];
                        if(g.levels) std::fprintf(file,"%ux%uf%uL%u,",g.w,g.h,g.format,g.levels-1000u);
                        else std::fprintf(file,"-,");
                    }
                    std::fprintf(file," cb=%u,%u,%u,%u",r.copyConstants[0],r.copyConstants[1],r.copyConstants[2],r.copyConstants[3]);
                }
            }
            std::fputc('\n',file);
            for(size_t i=0;i+3<r.values.size();i+=4)
                std::fprintf(file,"    cb0[%zu] = %.4g, %.4g, %.4g, %.4g\n",i/4,r.values[i],r.values[i+1],r.values[i+2],r.values[i+3]);
        }
        std::fclose(file);
        // Beside the census: gw2vr-effect-census.txt.program-<hash>.txt, the
        // listing of each such program, written anew each time.
        for(const auto& l:listings_) {
            Ptr<ID3DBlob> text;
            if(FAILED(D3DDisassemble(l.code.data(),l.code.size(),0,nullptr,&text)) || !text) continue;
            char name[32];
            std::snprintf(name,sizeof name,".program-%08x.txt",l.hash);
            FILE* out=nullptr;
            if(fopen_s(&out,(path+name).c_str(),"w") || !out) continue;
            std::fwrite(text->GetBufferPointer(),1,strnlen(static_cast<const char*>(text->GetBufferPointer()),text->GetBufferSize()),out);
            std::fclose(out);
        }
        listings_.clear();
        return true;
    }
};
}
