#pragma once
// Simulator-only census. Count indexed stream slices by target, including
// depth-only cascades and offscreen colour passes, without staging resources.
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <cmath>
#include <cstdint>
#include <sstream>

namespace passcensus {
class AuxiliaryPasses {
    static constexpr UINT capacity=32768, slots=capacity*2, maxFrames=10, maxTargets=48;
    static_assert(maxFrames<=16);
    static_assert(maxTargets<=64);
    enum Kind { scene, depth, offscreen, other, kinds };
    static constexpr const char* names[kinds]={"full-color","depth-only","other-color","other"};
    struct Target {
        UINT rt,z,w,h,width,height,flags;
        UINT calls,instanced,b0,pixel,texture,immutable;
        Kind kind;
    };
    struct Frame {
        ULONGLONG ms;
        float yaw,dist;
        UINT draws,dropped,unbound,used,missingDepth;
        bool world,partial;
        std::array<Target,maxTargets> targets;
    };
    struct Slice {
        uint64_t vertex,index,byteV,byteI;
        UINT stride,n,format,primitive,sizeV,sizeI;
        bool operator==(const Slice& s) const noexcept {
            return vertex==s.vertex && index==s.index && byteV==s.byteV && byteI==s.byteI &&
                   stride==s.stride && n==s.n && format==s.format && primitive==s.primitive &&
                   sizeV==s.sizeV && sizeI==s.sizeI;
        }
    };
    struct Entry {
        Slice key;
        unsigned short frames[kinds],b0[kinds],texture[kinds],instances[kinds];
        // One bit per target row (includes write policy and depth binding).
        // Merge rows by RT resource during reporting, outside draw hooks.
        uint64_t immutableTargets[maxFrames];
        bool writable;
    };
    std::array<Frame,maxFrames> frames_{};
    std::array<Entry,capacity> entries_{};
    std::array<UINT,slots> map_{};
    UINT used_{},count_{};
    ULONGLONG start_{};
    uint64_t salt_{};
    bool haveOrigin_{};
    float origin_[3]{},heading_{};
    static uint64_t mix(uint64_t x) noexcept {
        x=(x^(x>>30))*0xbf58476d1ce4e5b9ULL;
        x=(x^(x>>27))*0x94d049bb133111ebULL;
        return x^(x>>31);
    }
    uint64_t token(ID3D11Buffer* b) const noexcept {
        return mix(uint64_t(reinterpret_cast<uintptr_t>(b))^salt_);
    }
    Entry* find(const Slice& s) noexcept {
        const auto hash=mix(s.vertex ^ mix(s.index) ^ mix(s.byteV) ^ mix(s.byteI+7) ^
                            mix((uint64_t(s.stride)<<32)|s.n));
        for(UINT i=0;i<96;++i) {
            auto& idx=map_[(hash+i)&(slots-1)];
            if(!idx) {
                if(used_==capacity) return nullptr;
                idx=++used_;
                entries_[idx-1]={};
                entries_[idx-1].key=s;
            }
            auto& row=entries_[idx-1];
            if(row.key==s) return &row;
        }
        return nullptr;
    }
    static bool textures(ID3D11DeviceContext* c) noexcept {
        ID3D11ShaderResourceView* bindings[16]{};
        c->PSGetShaderResources(0,16,bindings);
        bool bound=false;
        for(auto view:bindings) if(view) {
            D3D11_SHADER_RESOURCE_VIEW_DESC d{};
            view->GetDesc(&d);
            if(d.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D) bound=true;
            view->Release();
        }
        return bound;
    }
    static void dimensions(ID3D11DeviceContext* c,Target& t) noexcept {
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView> z;
        Microsoft::WRL::ComPtr<ID3D11Resource> resource;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        c->OMGetRenderTargets(0,nullptr,&z);
        if(!z) return;
        z->GetResource(&resource);
        if(FAILED(resource.As(&texture))) return;
        D3D11_TEXTURE2D_DESC d{};
        texture->GetDesc(&d);
        t.width=d.Width;
        t.height=d.Height;
    }
    void reportOverlap(std::ostringstream& out,UINT frame) const {
        const auto& f=frames_[frame];
        struct Color {UINT rt;uint64_t all,writes;};
        std::array<Color,maxTargets> color{};
        UINT count=0;
        uint64_t depthMask=0,sceneMask=0;
        for(UINT j=0;j<f.used;++j) {
            const auto& t=f.targets[j];
            const auto bit=uint64_t(1)<<j;
            if(t.kind==depth) depthMask|=bit;
            if(t.kind!=scene) continue;
            sceneMask|=bit;
            UINT pos=0;
            while(pos<count && color[pos].rt!=t.rt) ++pos;
            if(pos==count) color[count++].rt=t.rt;
            color[pos].all|=bit;
            if(t.flags&1) color[pos].writes|=bit;
        }
        if(!count) return;
        // Counts suggest areas to investigate. Neither count nor shared IA
        // identity proves that a mesh has the same transform in both views.
        static constexpr UINT hints[]={6144,1440,5184,1302,16734,2394,25170,2055,
                                      28446,14268,4176,2064,3732,4206,33375};
        uint64_t later=sceneMask;
        for(UINT k=0;k<count;++k) {
            const auto& target=color[k];
            later&=~target.all;
            const auto last=color[count-1].all;
            UINT seen=0,unique=0,absent=0,only=0,write=0,noLater=0;
            std::array<UINT,maxTargets> shared{};
            struct Hint { UINT count{},absent{},only{}; };
            std::array<Hint,std::size(hints)> hits{};
            for(UINT j=0;j<used_;++j) {
                const auto& r=entries_[j];
                const auto bits=r.immutableTargets[frame];
                if(!(bits&target.all)) continue;
                ++seen;
                unique+=!(bits&(sceneMask&~target.all));
                const bool missing=!(bits&last);
                absent+=missing;
                only+=missing && !(bits&depthMask);
                write+=missing && (bits&target.writes);
                noLater+=!(bits&later);
                for(UINT p=k+1;p<count;++p) shared[p]+=bool(bits&color[p].all);
                for(UINT p=0;p<std::size(hints);++p) if(r.key.n==hints[p]) {
                    ++hits[p].count;
                    hits[p].absent+=missing;
                    hits[p].only+=missing && !(bits&depthMask);
                    break;
                }
            }
            out<<"\nAuxiliary overlap "<<frame<<" | RT "<<target.rt<<" | immutable "<<seen
               <<" | unique among color "<<unique;
            if(k+1<count) {
                for(UINT p=k+1;p<count;++p) out<<" | shared RT "<<color[p].rt<<" "<<shared[p];
                out<<" | absent later "<<noLater<<" | absent last "<<absent
                   <<" | of absent writing "<<write<<" | of absent without depth pass "<<only;
            }
            out<<" | hints seen/absent-last/also-no-depth";
            for(UINT p=0;p<std::size(hints);++p) if(hits[p].count)
                out<<" "<<hints[p]<<"="<<hits[p].count<<"/"<<hits[p].absent<<"/"<<hits[p].only;
        }
    }
public:
    void reset() noexcept {
        count_=used_=0;
        map_.fill(0);
        haveOrigin_=false;
        LARGE_INTEGER q{};
        QueryPerformanceCounter(&q);
        salt_=mix(uint64_t(q.QuadPart));
        start_=GetTickCount64();
    }
    bool begin() noexcept {
        if(count_==maxFrames) return false;
        auto& f=frames_[count_++];
        f={}; f.ms=GetTickCount64()-start_;
        f.yaw=f.dist=-1;
        return true;
    }
    void markPartial() noexcept { if(count_) frames_[count_-1].partial=true; }
    void world(const float* pos,const float* dir) noexcept {
        if(!count_) return;
        auto& f=frames_[count_-1];
        f.world=true;
        if(!dir || !pos || !(std::hypot(dir[0],dir[2])>.1f)) return;
        const auto heading=std::atan2(dir[0],dir[2]);
        if(!haveOrigin_) {
            haveOrigin_=true;
            heading_=heading;
            for(unsigned i=0;i<3;++i) origin_[i]=pos[i];
        }
        f.yaw=std::fmod((heading-heading_)*57.295779513f+360.f,360.f);
        f.dist=std::hypot(pos[0]-origin_[0],pos[1]-origin_[1],pos[2]-origin_[2]);
    }
    // Keep no references to game resources. A draw can repeat in several
    // cascades. Count it once per stream family in the intersection totals.
    void observe(ID3D11DeviceContext* c,UINT n,UINT first,INT base,bool instanced,UINT primitive,
                 UINT rt,UINT z,UINT w,UINT h,bool full,bool pixel,bool b0,bool writes,bool preUI) noexcept {
        if(!count_) return;
        auto& f=frames_[count_-1];
        ++f.draws;
        if(!z) ++f.missingDepth;
        const Kind kind=!preUI || !z?other:!rt?depth:full?scene:offscreen;
        const UINT flags=UINT(writes) | (UINT(full)<<1);
        UINT j=0;
        for(;j<f.used;++j) {
            const auto& t=f.targets[j];
            if(t.kind==kind && t.rt==rt && t.z==z && t.w==w && t.h==h && t.flags==flags) break;
        }
        if(j==maxTargets) { ++f.dropped; return; }
        auto& t=f.targets[j];
        if(j==f.used) {
            ++f.used;
            t.kind=kind; t.rt=rt; t.z=z; t.w=w; t.h=h; t.flags=flags;
            if(z) dimensions(c,t);
        }
        ++t.calls;
        t.instanced+=instanced; t.b0+=b0; t.pixel+=pixel;
        const bool texture=pixel && textures(c);
        t.texture+=texture;
        Microsoft::WRL::ComPtr<ID3D11Buffer> vb,ib;
        UINT stride{},vo{},io{};
        DXGI_FORMAT fmt{};
        c->IAGetVertexBuffers(0,1,&vb,&stride,&vo);
        c->IAGetIndexBuffer(&ib,&fmt,&io);
        if(!vb || !ib || !stride || (fmt!=DXGI_FORMAT_R16_UINT && fmt!=DXGI_FORMAT_R32_UINT)) {
            ++f.unbound;
            return;
        }
        D3D11_BUFFER_DESC v{},i{};
        vb->GetDesc(&v); ib->GetDesc(&i);
        const bool immutable=v.Usage==D3D11_USAGE_IMMUTABLE && i.Usage==D3D11_USAGE_IMMUTABLE;
        t.immutable+=immutable;
        const auto byteV=uint64_t(int64_t(vo)+int64_t(base)*stride);
        const auto byteI=io+uint64_t(first)*(fmt==DXGI_FORMAT_R16_UINT?2:4);
        auto row=find({token(vb.Get()),token(ib.Get()),byteV,byteI,stride,n,UINT(fmt),primitive,
                       v.ByteWidth,i.ByteWidth});
        if(!row) { ++f.dropped;return; }
        const auto bit=static_cast<unsigned short>(1u<<(count_-1));
        row->frames[kind]|=bit;
        if(texture) row->texture[kind]|=bit;
        if(b0) row->b0[kind]|=bit;
        if(instanced) row->instances[kind]|=bit;
        if(!immutable) row->writable=true;
        else row->immutableTargets[count_-1]|=uint64_t(1)<<j;
    }
    std::string report() const {
        std::ostringstream out;
        out<<"Auxiliary summary | intervals "<<count_<<" | indexed stream families "<<used_
           <<" | bindings only, no placement identity. Full-color = full viewport + RT0 + DSV, pre-UI."
           <<" Other-color = other viewport + RT0 + DSV, pre-UI. Texture = 2D SRV in PS t0-15 with PS.";
        for(UINT i=0;i<count_;++i) {
            const auto& f=frames_[i];
            out<<"\nAuxiliary frame "<<i<<" | ms "<<f.ms<<" | yaw "<<f.yaw<<" | distance m "<<f.dist
               <<" | world "<<f.world<<" | indexed "<<f.draws<<" | missing depth "<<f.missingDepth
               <<" | unbound "<<f.unbound<<" | dropped "<<f.dropped<<" | partial "<<f.partial;
            for(UINT j=0;j<f.used;++j) {
                const auto& t=f.targets[j];
                if(t.kind==other) continue;
                out<<"\nAuxiliary target "<<i<<" | "<<names[t.kind]<<" | RT "<<t.rt<<" | Z "<<t.z
                   <<" | VP "<<t.w<<"x"<<t.h<<" | depth resource "<<t.width<<"x"<<t.height
                   <<" | writes "<<(t.flags&1)<<" | draws "<<t.calls<<" | instanced "<<t.instanced
                   <<" | immutable "<<t.immutable<<" | b0 "<<t.b0<<" | pixel "<<t.pixel<<" | texture "<<t.texture;
            }
            reportOverlap(out,i);
            for(UINT k=0;k<other;++k) {
                UINT seen=0,novel=0,immutable=0,b0=0,texture=0,overlap=0,shadowOnly=0;
                const UINT bit=1u<<i;
                for(UINT j=0;j<used_;++j) {
                    const auto& r=entries_[j];
                    if(!(r.frames[k]&bit)) continue;
                    ++seen;
                    if(r.frames[scene]&bit) continue;
                    ++novel;
                    immutable+=!r.writable;
                    b0+=bool(r.b0[k]&bit);
                    texture+=bool(r.texture[k]&bit);
                    overlap+=bool(r.frames[scene]);
                    shadowOnly+=k==depth && !(r.frames[offscreen]&bit);
                }
                out<<"\nAuxiliary families "<<i<<" | "<<names[k]<<" | seen "<<seen
                   <<" | absent full-color "<<novel<<" | of those immutable "<<immutable
                   <<" | b0 "<<b0<<" | texture "<<texture<<" | in another full-color frame "<<overlap
                   <<" | depth alone "<<shadowOnly;
            }
        }
        // These are search hints from the prior Lion's Arch run. Two different
        // immutable slices had 4206 indices. Never identify a mesh by count.
        out<<"\nAuxiliary candidates | counts only, decimal masks by frame, no asset identification";
        for(UINT j=0;j<used_;++j) {
            const auto& r=entries_[j];
            if(r.key.n!=4206 && r.key.n!=33375) continue;
            for(UINT k=0;k<kinds;++k) if(r.frames[k]) {
                out<<"\nAuxiliary hint "<<j+1<<" | indices "<<r.key.n<<" | stride "<<r.key.stride
                   <<" | immutable "<<!r.writable<<" | "<<names[k]<<" "<<r.frames[k]
                   <<" | b0 "<<r.b0[k]<<" | texture "<<r.texture[k]<<" | instanced "<<r.instances[k];
            }
        }
        return out.str();
    }
};
} // namespace passcensus
