#pragma once
#if !defined(GW2VR_MOTION_AUDIT) || !defined(GW2VR_TEST_SIBLING_AUDIT)
#error "Sibling coverage is for the motion simulator only"
#endif
#include "Bridge.h"
#include "View.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace vr::audit::motion {
// One sampled source in seven. The first raster of each eye is its own
// parent. The ordinary animation, depth, recovery and lighting still run
// in full on each child. Only counters ever leave the private GPU.
struct SiblingRow {
    enum Result : UINT {Skip,Parent,Compared,Unavailable,Camera,Failed,Busy,Missing,Directions};
    UINT take{},pair{},sequence{},side{},width{},height{},repeat{},natural{},forced{},selected{},result{};
    uint64_t clock{},capture{};
    UINT pose{},parentPose{},refreshed{},skin{},group{},normals{},flags{},path{},samePath{},sameParams{},sameMask{};
    UINT counts[21]{};
};

struct SiblingLog {
    static constexpr size_t budget=6u<<20;
    std::atomic<UINT> take{};
    std::atomic<bool> freeze{};
    std::mutex guard;
    FILE* stream{};
    unsigned rows{};
    bool begin(const char* path,UINT id,bool fixed) noexcept {
        std::lock_guard lock(guard);
        if(!path || !id || stream || fopen_s(&stream,path,"wx") || !stream) return false;
        std::fputs("pair scene side width height repeat natural forced selected result clock capture pose parentPose "
                   "refreshed skin group normals flags path samePath sameParams sameMask "
                   "material nativeZ directions native owners recoveredZ recoveredRGB lit "
                   "dirtyTiles commitPx shadePx outsideZ outsideLit outsideOwners outsideRecovery stripPx "
                   "postTiles postPx postRingTiles postRingPx postOutsideLit\n",stream);
        rows=0;freeze=fixed;take=id;
        return true;
    }
    void close() noexcept {
        std::lock_guard lock(guard);
        take=0;
        if(stream){std::fclose(stream);stream=nullptr;}
    }
    void write(const SiblingRow& r) noexcept {
        std::lock_guard lock(guard);
        if(!stream || !r.take || take!=r.take || rows>=8192) return;
        ++rows;
        std::fprintf(stream,"%u %u %u %u %u %u %u %u %u %u %llu %llu %u %u %u %u %u %u %u %u %u %u %u",
            r.pair,r.sequence,r.side,r.width,r.height,r.repeat,r.natural,r.forced,r.selected,r.result,
            static_cast<unsigned long long>(r.clock),static_cast<unsigned long long>(r.capture),
            r.pose,r.parentPose,r.refreshed,r.skin,r.group,r.normals,r.flags,r.path,r.samePath,r.sameParams,r.sameMask);
        for(auto n:r.counts) std::fprintf(stream," %u",n);
        std::fputc('\n',stream);
    }
};
inline SiblingLog siblingLog;

class SiblingGPU {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    // All color views are plain UNORM, an injective decoding of each
    // stored byte. Depth is compared as R32_UINT, including signed zero.
    static constexpr char code[]=R"hlsl(
Texture2D<float4> aColor:register(t80),aNormal:register(t82),aFill:register(t85),aLit:register(t86);
Texture2D<uint> aZ:register(t81),aOwner:register(t83),aDepth:register(t84);
Texture2D<float4> bColor:register(t87),bNormal:register(t89),bFill:register(t92),bLit:register(t93);
Texture2D<uint> bZ:register(t88),bOwner:register(t90),bDepth:register(t91);
RWBuffer<uint> outputData:register(u7);
groupshared uint total[9];
[numthreads(16,16,1)]
void compare(uint3 at:SV_DispatchThreadID,uint lane:SV_GroupIndex,uint3 tile:SV_GroupID) {
    if(lane<9)total[lane]=0;
    GroupMemoryBarrierWithGroupSync();
    uint w,h;aColor.GetDimensions(w,h);
    if(at.x<w && at.y<h) {
        int3 p=int3(at.xy,0);
        bool color=any(aColor.Load(p)!=bColor.Load(p));
        bool z=aZ.Load(p)!=bZ.Load(p);
        bool normal=any(aNormal.Load(p)!=bNormal.Load(p));
        if(color)InterlockedAdd(total[0],1);
        if(z)InterlockedAdd(total[1],1);
        if(normal)InterlockedAdd(total[2],1);
        if(color||z||normal)InterlockedAdd(total[3],1);
        uint oldKey=aOwner.Load(p),newKey=bOwner.Load(p);
        bool depth=aDepth.Load(p)!=bDepth.Load(p);
        bool fill=any(aFill.Load(p)!=bFill.Load(p));
        if(oldKey!=newKey)InterlockedAdd(total[4],1);
        if(depth)InterlockedAdd(total[5],1);
        if(fill)InterlockedAdd(total[6],1);
        if(any(aLit.Load(p)!=bLit.Load(p)))InterlockedAdd(total[7],1);
        // After full dense recovery the light program tests only key!=0.
        // The original Z is replaced by resolved Z. Keep BOTH colors.
        if(color || normal || depth || fill || ((oldKey!=0)!=(newKey!=0)))InterlockedAdd(total[8],1);
    }
    GroupMemoryBarrierWithGroupSync();
    if(lane<8)InterlockedAdd(outputData[lane],total[lane&7]);
    if(lane==0) {
        uint i=148+6*(tile.y*((w+15)/16)+tile.x);
        [unroll] for(uint k=0;k<6;++k)outputData[i+k]=total[k+3];
        if(total[3])InterlockedAdd(outputData[8],1);
    }
}
// The same 16-pixel tiles and 64/32 guard and halo as SparseLight.
// Compute the exact commit mask and the additional cost of 64 X spans.
[numthreads(8,8,1)]
void expand(uint3 at:SV_DispatchThreadID) {
    uint w,h;aColor.GetDimensions(w,h);
    int2 dims=int2((w+15)/16,(h+15)/16),p=int2(at.xy);
    if(any(p>=dims)) return;
    uint i=148+6*(p.y*dims.x+p.x);
    bool commit=false,shade=false;
    [loop] for(int y=max(0,p.y-6);y<=min(p.y+6,dims.y-1) && !commit;++y) {
        [loop] for(int x=max(0,p.x-6);x<=min(p.x+6,dims.x-1);++x) {
            if(outputData[148+6*(y*dims.x+x)]==0)continue;
            shade=true;
            if(abs(y-p.y)<=4 && abs(x-p.x)<=4){commit=true;break;}
        }
    }
    uint area=min(16u,w-16*at.x)*min(16u,h-16*at.y);
    if(commit)InterlockedAdd(outputData[9],area);
    else {
        if(outputData[i+2])InterlockedAdd(outputData[11],outputData[i+2]);
        if(outputData[i+4])InterlockedAdd(outputData[12],outputData[i+4]);
        if(outputData[i+1])InterlockedAdd(outputData[13],outputData[i+1]);
        if(outputData[i+3])InterlockedAdd(outputData[14],outputData[i+3]);
    }
    if(shade) {
        InterlockedAdd(outputData[10],area);
        uint strip=((at.y+1)*64-1)/dims.y;
        InterlockedMax(outputData[20+2*strip],w-at.x*16);
        InterlockedMax(outputData[21+2*strip],min(w,16*(at.x+1)));
    }
    bool ring=outputData[i+5]!=0;
    if(ring) {
        InterlockedAdd(outputData[15],1);
        InterlockedAdd(outputData[16],area);
    }
    [loop] for(int yy=max(0,p.y-1);yy<=min(p.y+1,dims.y-1) && !ring;++yy)
        [loop] for(int xx=max(0,p.x-1);xx<=min(p.x+1,dims.x-1);++xx)
            if(outputData[148+6*(yy*dims.x+xx)+5]) {ring=true;break;}
    if(ring) {
        InterlockedAdd(outputData[17],1);
        InterlockedAdd(outputData[18],area);
    } else if(outputData[i+4])InterlockedAdd(outputData[19],outputData[i+4]);
}
)hlsl";
    struct Image {
        Ptr<ID3D11Texture2D> tex;
        Ptr<ID3D11ShaderResourceView> view;
        bool make(ID3D11Device* device,UINT w,UINT h,DXGI_FORMAT format) noexcept {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w;d.Height=h;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.Format=format;
            return SUCCEEDED(device->CreateTexture2D(&d,nullptr,&tex)) &&
                   SUCCEEDED(device->CreateShaderResourceView(tex.Get(),nullptr,&view));
        }
        bool copy(ID3D11DeviceContext* ctx,ID3D11Resource* source) const noexcept {
            if(!source || !tex) return false;
            Ptr<ID3D11Texture2D> src;
            if(FAILED(source->QueryInterface(IID_PPV_ARGS(&src))))return false;
            D3D11_TEXTURE2D_DESC a{},b{};src->GetDesc(&a);tex->GetDesc(&b);
            if(a.Width!=b.Width || a.Height!=b.Height || a.MipLevels!=1 || a.ArraySize!=1 || a.SampleDesc.Count!=1 ||
               (a.Format!=b.Format && !(
                 (b.Format==DXGI_FORMAT_R32_UINT && (a.Format==DXGI_FORMAT_R32_TYPELESS || a.Format==DXGI_FORMAT_R32_FLOAT)) ||
                 (b.Format==DXGI_FORMAT_R8G8B8A8_UNORM && (a.Format==DXGI_FORMAT_R8G8B8A8_TYPELESS || a.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)) ||
                 (b.Format==DXGI_FORMAT_B8G8R8A8_UNORM && (a.Format==DXGI_FORMAT_B8G8R8A8_TYPELESS || a.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB)))))return false;
            ctx->CopyResource(tex.Get(),source);
            return true;
        }
        bool copy(ID3D11DeviceContext* ctx,ID3D11View* src) const noexcept {
            Ptr<ID3D11Resource> resource;
            if(src) src->GetResource(&resource);
            return copy(ctx,resource.Get());
        }
    };
    Ptr<ID3D11ComputeShader> compare_,expand_;
    Ptr<ID3D11Buffer> grid_;
    Ptr<ID3D11UnorderedAccessView> writes_;
    static constexpr UINT prefix=148*4;
    struct Pending {
        Ptr<ID3D11Buffer> read;
        SiblingRow row;
        bool busy{};
    } pending_[4];
    UINT width_{},height_{};
    DXGI_FORMAT format_{};
public:
    enum Channel {Material,NativeZ,Normal,Owner,RecoveredZ,Recovered,Lit,Channels};
    struct Bank {Image map[Channels];};
    Bank parent[2],child;
    bool prepare(ID3D11Device* device,UINT w,UINT h,DXGI_FORMAT format) noexcept {
        if(!device || !w || !h || w>4096 || h>4096 || uint64_t(w)*h>4000000 ||
           (format!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB && format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB))return false;
        if(w==width_ && h==height_ && format==format_) return bool(writes_);
        for(const auto& p:pending_) if(p.busy) return false;
        width_=w;height_=h;format_=format;
        parent[0]={};parent[1]={};child={};writes_.Reset();grid_.Reset();
        auto compile=[&](const char* entry,Ptr<ID3D11ComputeShader>& shader) {
            if(shader)return true;
            Ptr<ID3DBlob> blob,error;
            if(FAILED(D3DCompile(code,sizeof(code)-1,"SiblingAudit",nullptr,nullptr,entry,"cs_5_0",
                    D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&blob,&error))) {
                if(error)std::fprintf(stderr,"%s\n",static_cast<const char*>(error->GetBufferPointer()));
                return false;
            }
            return SUCCEEDED(device->CreateComputeShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&shader));
        };
        if(!compile("compare",compare_) || !compile("expand",expand_))return false;
        D3D11_BUFFER_DESC b{};b.ByteWidth=prefix;b.Usage=D3D11_USAGE_STAGING;b.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        for(auto& p:pending_) if(!p.read && FAILED(device->CreateBuffer(&b,nullptr,&p.read)))return false;
        const auto color=format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB?DXGI_FORMAT_R8G8B8A8_UNORM:DXGI_FORMAT_B8G8R8A8_UNORM;
        for(auto* set:{&parent[0],&parent[1],&child}) for(unsigned j=0;j<Channels;++j) {
            const auto f=j==Normal?DXGI_FORMAT_R8G8B8A8_UNORM:
                (j==NativeZ || j==RecoveredZ || j==Owner)?DXGI_FORMAT_R32_UINT:color;
            if(!set->map[j].make(device,w,h,f))return false;
        }
        b={};b.ByteWidth=prefix+24*((w+15)/16)*((h+15)/16);b.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        D3D11_UNORDERED_ACCESS_VIEW_DESC u{};u.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
        u.Format=DXGI_FORMAT_R32_UINT;u.Buffer.NumElements=b.ByteWidth/4;
        return SUCCEEDED(device->CreateBuffer(&b,nullptr,&grid_)) &&
               SUCCEEDED(device->CreateUnorderedAccessView(grid_.Get(),&u,&writes_));
    }
    bool submit(ID3D11DeviceContext* c,const SiblingRow& row) noexcept {
        if(!c || row.side>1 || !writes_ || row.width!=width_ || row.height!=height_)return false;
        Pending* free=nullptr;
        for(auto& p:pending_)if(!p.busy){free=&p;break;}
        if(!free)return false;
        Ptr<ID3D11Predicate> pred;BOOL state{};c->GetPredication(&pred,&state);
        if(pred)return false;
        constexpr UINT n=2*Channels;
        ID3D11ShaderResourceView* input[n]{};
        for(UINT i=0;i<Channels;++i) {
            input[i]=parent[row.side].map[i].view.Get();
            input[i+Channels]=child.map[i].view.Get();
        }
        if(!row.normals)input[Normal]=input[Normal+Channels]=input[Material];
        Ptr<ID3D11ComputeShader> old;
        ID3D11ClassInstance* classes[256]{};
        UINT count=256;
        ID3D11ShaderResourceView* views[n]{};
        Ptr<ID3D11UnorderedAccessView> output;
        c->CSGetShader(&old,classes,&count);c->CSGetShaderResources(80,n,views);
        c->CSGetUnorderedAccessViews(7,1,&output);
        constexpr UINT zero[4]{};
        c->ClearUnorderedAccessViewUint(writes_.Get(),zero);
        c->CSSetShaderResources(80,n,input);
        c->CSSetUnorderedAccessViews(7,1,writes_.GetAddressOf(),nullptr);
        c->CSSetShader(compare_.Get(),nullptr,0);
        c->Dispatch((width_+15)/16,(height_+15)/16,1);
        c->CSSetShader(expand_.Get(),nullptr,0);
        c->Dispatch((width_+127)/128,(height_+127)/128,1);
        c->CSSetUnorderedAccessViews(7,1,output.GetAddressOf(),nullptr);
        c->CSSetShaderResources(80,n,views);
        c->CSSetShader(old.Get(),count?classes:nullptr,old?count:0);
        for(UINT i=0;i<count;++i)if(classes[i])classes[i]->Release();
        for(auto* view:views)if(view)view->Release();
        D3D11_BOX box{0,0,0,prefix,1,1};
        c->CopySubresourceRegion(free->read.Get(),0,0,0,0,grid_.Get(),0,&box);
        free->row=row;free->busy=true;
        return true;
    }
    template<class Emit> void poll(ID3D11DeviceContext* c,Emit emit) noexcept {
        for(auto& p:pending_) if(p.busy) {
            D3D11_MAPPED_SUBRESOURCE m{};
            const auto hr=c->Map(p.read.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
            if(hr==DXGI_ERROR_WAS_STILL_DRAWING)continue;
            auto& r=p.row;
            if(hr==S_OK) {
                const auto* u=static_cast<const UINT*>(m.pData);
                std::memcpy(r.counts,u,15*sizeof(UINT));
                std::memcpy(r.counts+16,u+15,5*sizeof(UINT));
                const UINT ny=(r.height+15)/16;
                for(UINT i=0;i<64;++i)if(u[20+2*i]) {
                    const UINT y0=16*(i*ny/64),y1=std::min(r.height,16*((i+1)*ny/64));
                    r.counts[15]+=(y1-y0)*(u[21+2*i]-(r.width-u[20+2*i]));
                }
                c->Unmap(p.read.Get(),0);
                r.result=SiblingRow::Compared;
            } else r.result=SiblingRow::Failed;
            p.busy=false;emit(r);
        }
    }
    void abandon() noexcept {
        for(auto& p:pending_)if(p.busy) {
            p.row.result=SiblingRow::Missing;
            siblingLog.write(p.row);
        }
    }
};
// Owned only by the world worker. An identity check on private source
// views is useful alongside the sequence, never a substitute for it.
class SiblingAudit {
    struct Source {
        unsigned sequence{},width{},height{},path{},pose{};
        uint64_t generation{};
        Eye eye;
        FrameInfo info;
        ComPtr<ID3D11ShaderResourceView> world,depth;
        bool ready{},normals{};
        std::array<unsigned char,576> constants{};
        bool matches(unsigned scene,uint64_t gen,const Sample& sample) const noexcept {
            const auto& a=sample.info;
            return sequence==scene && generation==gen && info.sequence==a.sequence &&
                info.capturedMs==a.capturedMs && info.generation==a.generation && info.map==a.map &&
                info.width==a.width && info.height==a.height && info.zFar==a.zFar &&
                !std::memcmp(&info.lens,&a.lens,sizeof(a.lens)) &&
                !std::memcmp(&info.camera,&a.camera,sizeof(a.camera)) &&
                world.Get()==sample.world.Get() && depth.Get()==sample.depth.Get();
        }
    } source_[2];
    SiblingGPU gpu_;
    SiblingGPU::Bank* images_{};
    SiblingRow row_;
    UINT take_{},pair_{},w_{},h_{};
    DXGI_FORMAT format_{};
    bool complete_{};
public:
    void retire() noexcept {
        if(!take_)return;
        gpu_.abandon();
        const auto pair=pair_,take=take_;
        *this={};
        pair_=pair;take_=take;
    }
    // Begin only on the worker with the marker armed. A held image, an
    // unpaired map panel, or a changed viewport breaks the experiment.
    void begin(ID3D11DeviceContext* ctx,Eye& eye,UINT side,UINT w,UINT h,UINT scene,
               uint64_t generation,uint64_t now,const Sample& frame,bool eligible) noexcept {
        const UINT current=siblingLog.take.load();
        if(current!=take_){*this={};take_=current;}
        if(!current || side>1)return;
        gpu_.poll(ctx,[](auto& r){siblingLog.write(r);});
        if(!side)++pair_;
        row_={current,pair_,scene,side,w,h};
        auto& r=row_;
        r.clock=now;r.capture=frame.info.capturedMs;
        images_=nullptr;complete_=false;
        auto& p=source_[side];
        if(!eligible || !scene || !frame.info.sequence || !frame.depth || !frame.world) {
            p={};r.result=SiblingRow::Unavailable;return;
        }
        r.repeat=p.matches(scene,generation,frame) && p.width==w && p.height==h;
        r.selected=scene%7==current%7;
        if(!r.repeat) {
            p={};p.sequence=scene;p.generation=generation;p.info=frame.info;
            p.width=w;p.height=h;p.eye=eye;p.world=frame.world;p.depth=frame.depth;
            if(r.selected)r.result=SiblingRow::Failed;
            return;
        }
        r.parentPose=p.pose;
        r.natural=!std::memcmp(&p.eye,&eye,sizeof(eye));
        if(!r.selected)return;
        if(!p.ready){r.result=SiblingRow::Missing;return;}
        if(!r.natural) {
            // Stationary control leaves the true transformed eye untouched.
            // The separate forced arm locks only a sampled scene's siblings.
            if(!siblingLog.freeze || eye.left!=p.eye.left || eye.right!=p.eye.right ||
               eye.down!=p.eye.down || eye.up!=p.eye.up) {r.result=SiblingRow::Camera;return;}
            eye=p.eye;r.forced=1;
        }
        r.result=SiblingRow::Failed;
    }
    // The first neutral measurement can replace the private source SRV
    // with the observer-light correction. The first eye must remember
    // the same corrected view later seen by the second and both children.
    void adapted(const Sample& frame) noexcept {
        auto& p=source_[0];
        if(!row_.side && !row_.repeat && row_.sequence && p.sequence==row_.sequence &&
           frame.observerLight && p.depth.Get()==frame.depth.Get())p.world=frame.world;
    }
    void native(ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,ID3D11ShaderResourceView* z,
                ID3D11ShaderResourceView* normal,UINT pose,UINT refreshed,UINT skin,UINT group) noexcept {
        auto& r=row_;
        r.pose=pose;r.refreshed=refreshed;r.skin=skin;r.group=group;r.normals=normal!=nullptr;
        auto& p=source_[r.side];
        if(!r.repeat) {p.pose=r.parentPose=pose;p.normals=r.normals!=0;}
        if(r.result!=SiblingRow::Failed || !rt)return;
        if(p.normals!=bool(normal)){r.result=SiblingRow::Directions;return;}
        ComPtr<ID3D11Predicate> predicate;BOOL value{};
        c->GetPredication(&predicate,&value);
        if(predicate)return;
        D3D11_RENDER_TARGET_VIEW_DESC desc{};rt->GetDesc(&desc);
        if(w_ && (w_!=r.width || h_!=r.height || format_!=desc.Format)) {
            if(r.side || r.repeat)return;
            source_[0].ready=source_[1].ready=false;
        }
        ComPtr<ID3D11Device> device;c->GetDevice(&device);
        if(!gpu_.prepare(device.Get(),r.width,r.height,desc.Format))return;
        w_=r.width;h_=r.height;format_=desc.Format;
        auto& bank=r.repeat?gpu_.child:gpu_.parent[r.side];
        if(bank.map[SiblingGPU::Material].copy(c,rt) && bank.map[SiblingGPU::NativeZ].copy(c,z) &&
           (!normal || bank.map[SiblingGPU::Normal].copy(c,normal)))images_=&bank;
    }
    void resolved(ID3D11DeviceContext* c,ID3D11Resource* rt,ID3D11ShaderResourceView* z,
                  ID3D11ShaderResourceView* owners) noexcept {
        if(!images_)return;
        auto& m=images_->map;
        if(!m[SiblingGPU::Owner].copy(c,owners) || !m[SiblingGPU::RecoveredZ].copy(c,z) ||
           !m[SiblingGPU::Recovered].copy(c,rt))images_=nullptr;
    }
    template<class Constants>
    void lit(ID3D11DeviceContext* c,ID3D11Resource* rt,const Constants& data,
             UINT path,bool eligible,bool newHalf) noexcept {
        static_assert(sizeof(data)==576 && sizeof(data.moved)==32);
        auto& r=row_;r.flags=data.flags;r.path=path;
        if(!images_ || !eligible || !images_->map[SiblingGPU::Lit].copy(c,rt))return;
        auto& p=source_[r.side];
        if(!r.repeat) {
            p.path=path;
            std::memcpy(p.constants.data(),&data,sizeof(data));
        } else {
            // These are observations, not a proof that all arbitrary
            // lighting resources were unchanged. Show each rejection.
            r.samePath=path==p.path && !newHalf;
            r.sameParams=!std::memcmp(p.constants.data(),&data,sizeof(data)-sizeof(data.moved));
            r.sameMask=!std::memcmp(p.constants.data()+sizeof(data)-sizeof(data.moved),&data.moved,sizeof(data.moved));
        }
        complete_=true;
    }
    void finish(ID3D11DeviceContext* c,bool drawn) noexcept {
        if(!row_.take)return;
        auto& r=row_;
        if(drawn && complete_) {
            if(!r.repeat) {source_[r.side].ready=true;r.result=SiblingRow::Parent;}
            else if(gpu_.submit(c,r))return;
            else r.result=SiblingRow::Busy;
        }
        siblingLog.write(r);
    }
};
} // namespace vr::audit::motion
