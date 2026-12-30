#pragma once
#include "Snapshot.h"
#include "ConstantReadback.h"
#ifdef GW2VR_MOTION_AUDIT
#include "CollectionCost.h"
#endif
#include "../src/LightMemory.h"
#include <d3d11_1.h>
#include <utility>
#include <array>
#include <algorithm>
#include <wrl/client.h>

namespace vr {
// The game writes the artist's normals before lighting. A later material
// often uses the same geometry, but its shader no longer computes a
// normal. Keep the first pair of programs and their constants only if the
// game itself joins them to this geometry and to this light buffer.
// Some passes sample a normal map that the later colour program never
// binds. Its data uses the same one-shot GPU blocks as other textures.
// Nothing in a published draw may reference the game's device.
struct NormalDraw {
    // This is the local material table. Screen inputs, scene lighting
    // at slot 14 and global bindings are never taken as a material.
    static constexpr UINT baseSlots=3,slots=8;
    bool layered() const noexcept {
        return pixel && ((pixel->textures|pixel->samplers)>>baseSlots)!=0;
    }
    bool ordinary{}; // DrawIndexed with a single vertex stream, no instance rows
    struct Inputs {
        std::array<std::shared_ptr<TransientImage>,slots> maps;
        std::array<D3D11_SAMPLER_DESC,slots> states{};
        UINT samplers{};
    };
    std::shared_ptr<Program> vertex;
    std::shared_ptr<const std::vector<Attribute>> layout;
    std::shared_ptr<PixelProgram> pixel;
    std::vector<uint8_t> vs,ps;
    std::shared_ptr<Inputs> extra;
};

class NormalMatch {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
public:
    struct Shape {
        UINT count{},first{};
        INT base{};
        UINT copies{},start{};
        bool operator==(const Shape& b) const noexcept {
            return count==b.count && first==b.first && base==b.base && copies==b.copies && start==b.start;
        }
    };
    struct Pending {
        std::shared_ptr<NormalDraw> programs;
        ConstantReadback::Range vertex,pixel;
        UINT number{},maps{},states{};
        struct Binding {ConstantReadback::Range vertex,pixel;};
        // Repeated DrawIndexed calls can paint many trees from a single
        // mesh. Decide which one this is only after the existing staging
        // pages are ready. Never block the producer or assume draw order.
        std::shared_ptr<std::vector<Binding>> alternatives;
        template<class R>
        bool choose(R& vertices,const ProjectionRows& normal,const ProjectionRows& color,
                    const std::vector<uint8_t>& cb,Binding& selected,HRESULT& status) const noexcept {
            if(!normal.placed() || !color.placed()) return !alternatives;
            if(cb.size()<16ull*color.count) return false;
            Binding match{};
            auto check=[&](Binding b) {
                const uint8_t* data=nullptr;
                if(b.vertex.bytes<16ull*normal.count) return false;
                status=vertices.get(b.vertex,data);
                if(status!=S_OK || !data) return false;
                if(std::memcmp(data+16*normal.object,cb.data()+16*color.object,48)) return true;
                if(std::memcmp(data+16*normal.first,cb.data()+16*color.first,64)) return true;
                if(match.vertex.page) return false; // two exact fits
                match=b;
                return true;
            };
            if(!check({vertex,pixel})) return false;
            if(alternatives) for(const auto& b:*alternatives) if(!check(b)) return false;
            if(!match.vertex.page) return false;
            selected=match;
            return true;
        }
        enum class Wait { None,Vertex,Pixel };
        // Only a busy staging page can retry the row. Selection is local:
        // replacing the original binding would duplicate the winner in
        // alternatives on the next poll. A bad or ambiguous match remains
        // optional and must never hold up the colour draw.
        template<class R>
        std::shared_ptr<NormalDraw> resolve(R& vertices,R& pixels,ProjectionRows color={},
                                            const std::vector<uint8_t>& cb={},Wait* wait=nullptr) noexcept {
            if(wait)*wait=Wait::None;
            auto p=std::move(programs);
            if(!p || maps || states) return {};
            const auto failed=[&](HRESULT status,Wait stage)->std::shared_ptr<NormalDraw> {
                if(status==DXGI_ERROR_WAS_STILL_DRAWING) {
                    programs=std::move(p);
                    if(wait)*wait=stage;
                }
                return {};
            };
            try {
                Binding selected{vertex,pixel};
                HRESULT status=S_OK;
                if(p->ordinary) {
                    if(!p->vertex || !choose(vertices,p->vertex->projection,color,cb,selected,status))
                        return failed(status,Wait::Vertex);
                    // Two colour calls can select different ranges from
                    // the same set of matches. Never mutate a shared copy.
                    if(alternatives) p=std::make_shared<NormalDraw>(*p);
                }
                status=vertices.read(selected.vertex,p->vs);
                if(status!=S_OK)return failed(status,Wait::Vertex);
                if(selected.pixel.page) {
                    status=pixels.read(selected.pixel,p->ps);
                    if(status!=S_OK)return failed(status,Wait::Pixel);
                }
                return p;
            } catch(...) {return {};}
        }
    };
private:
    struct Mesh {
        Ptr<ID3D11Buffer> vertex,index,instance;
        UINT stride{},offset{},step{},row{},start{};
        DXGI_FORMAT format{};
        bool bind(ID3D11DeviceContext* c,bool placed) {
            c->IAGetIndexBuffer(&index,&format,&start);
            c->IAGetVertexBuffers(0,1,&vertex,&stride,&offset);
            if(!vertex || !index || !stride) return false;
            if(placed) {
                c->IAGetVertexBuffers(1,1,&instance,&step,&row);
                return instance && step;
            }
            // No placement stream. D3D may still have the previous
            // draw's slot 1 bound. It is not an input to this layout.
            // A mutable character stream could have changed in between.
            D3D11_BUFFER_DESC v{},i{};
            vertex->GetDesc(&v);index->GetDesc(&i);
            return v.Usage<D3D11_USAGE_DYNAMIC && i.Usage<D3D11_USAGE_DYNAMIC &&
                   !(v.CPUAccessFlags|i.CPUAccessFlags);
        }
        // Each pass appends its own placement rows to the same stream.
        // They need not be at the same offset. Never borrow the earlier
        // placements: we shade the visible colour draw's own instances.
        bool same(const Mesh& b) const {
            return vertex==b.vertex && index==b.index && instance==b.instance &&
                   stride==b.stride && offset==b.offset && step==b.step &&
                   start==b.start && format==b.format;
        }
    };
    static constexpr UINT slots=NormalDraw::slots;
    struct Reads {
        std::array<Ptr<ID3D11ShaderResourceView>,slots> textures;
        std::array<Ptr<ID3D11SamplerState>,slots> samples;
        Ptr<ID3D11ShaderResourceView> position;
        Ptr<ID3D11SamplerState> sampler;
        bool bind(ID3D11DeviceContext* c,const VertexRead& read,const PixelProgram& p,
                  const PixelProgram* colour=nullptr) {
            if(read.active()) {
                if(!read.valid()) return false;
                c->VSGetShaderResources(read.resource-1,1,&position);
                if(read.sampler) c->VSGetSamplers(read.sampler-1,1,&sampler);
                if(!position || (read.sampler && !sampler)) return false;
            }
            for(UINT i=0;i<slots;++i) {
                if((p.textures&(1u<<i)) && (!colour || (colour->textures&(1u<<i)))) {
                    c->PSGetShaderResources(i,1,&textures[i]);
                    if(!textures[i]) return false;
                }
                if((p.samplers&(1u<<i)) && (!colour || (colour->samplers&(1u<<i)))) {
                    c->PSGetSamplers(i,1,&samples[i]);
                    if(!samples[i]) return false;
                }
            }
            return true;
        }
        bool agrees(const Reads& b,const PixelProgram& colour) const {
            for(UINT i=0;i<slots;++i) {
                if((colour.textures&(1u<<i)) && textures[i]!=b.textures[i]) return false;
                if((colour.samplers&(1u<<i)) && samples[i]!=b.samples[i]) return false;
            }
            return position==b.position && sampler==b.sampler;
        }
    };
    struct Candidate {
        Shape shape;
        Ptr<ID3D11Resource> destination;
        Mesh mesh;
        Reads reads;
        Pending inputs;
        UINT next{};
    };
    std::vector<Candidate> choices_;
    unsigned ordinary_{};
    // Chaining by shape keeps the colour pass from walking the whole
    // list for every draw. A collision still needs all the checks below.
    static constexpr UINT buckets=512;
    std::array<UINT,buckets> chains_{};
    static UINT bucket(Shape s) noexcept {
        return (s.count/3 + 31*s.copies + 17*s.first + 7*s.start + UINT(s.base))%buckets;
    }
    Ptr<ID3D11Resource> selected_;
public:
    // The early pass includes candidates that will never be lit, or
    // that feed another target. Limit replay independently of discovery.
    // Ordinary surfaces have their own allowance. They arrive before
    // most instances and must not evict an existing grass or tree draw.
    static constexpr size_t candidates=512,ordinaryCandidates=224;
    static constexpr size_t instances=384,ordinaryLimit=160,limit=instances+ordinaryLimit;
    bool empty() const noexcept {return choices_.empty() && !selected_;}
private:
    static bool constants(ID3D11DeviceContext* c,bool vertex,ConstantReadback& page,ConstantReadback::Range& range) {
        Ptr<ID3D11DeviceContext1> d;
        if(FAILED(c->QueryInterface(IID_PPV_ARGS(&d)))) return false;
        Ptr<ID3D11Buffer> buffer;
        UINT first=0,length=0;
        if(vertex) d->VSGetConstantBuffers1(0,1,&buffer,&first,&length);
        else d->PSGetConstantBuffers1(0,1,&buffer,&first,&length);
        if(!buffer || first) return false;
        D3D11_BUFFER_DESC b{};buffer->GetDesc(&b);
        if(!b.ByteWidth || b.ByteWidth>1024 || b.MiscFlags || b.BindFlags!=D3D11_BIND_CONSTANT_BUFFER ||
           (length && 16ull*length<b.ByteWidth)) return false;
        Ptr<ID3D11Device> device;
        c->GetDevice(&device);
        const bool ok=page.copy(device.Get(),c,buffer.Get(),b.ByteWidth,range);
#ifdef GW2VR_TEST_COPY_TIME
        if(ok)audit::copyBindings.note(buffer.Get(),b.ByteWidth,b.Usage==D3D11_USAGE_IMMUTABLE);
#endif
        return ok;
    }
public:
    void reset() noexcept {selected_.Reset();choices_.clear();chains_.fill(0);ordinary_=0;}
    void select(ID3D11Resource* normal) noexcept {
        // Only the input to the game's actual deferred light pass qualifies.
        if(normal && !selected_) selected_=normal;
    }
    static bool pairable(const NormalDraw& p,const Program& v,const PixelProgram& color) noexcept {
        if(!p.vertex || !p.pixel || color.needsDiffuse || !(color.textures&(1u<<14))) return false;
        const auto& f=*p.pixel;
        const auto& r=p.vertex->vertex;
        return !f.needsDiffuse && !f.screenSamples && !f.cubes && !(f.constants&~1u) &&
               ((f.textures|f.samplers)>>slots)==0 &&
               (!r.active() || (v.vertex.resource==r.resource && v.vertex.sampler==r.sampler));
    }
    static bool compatible(const NormalDraw& p,const Program& v,const PixelProgram& color) noexcept {
        if(!pairable(p,v,color)) return false;
        const UINT missing=p.pixel->textures&~color.textures;
        const UINT states=p.pixel->samplers&~color.samplers;
        if(!p.extra) return !(missing|states);
        if(p.extra->samplers!=states) return false;
        for(UINT i=0;i<slots;++i) if(bool(missing&(1u<<i))!=bool(p.extra->maps[i])) return false;
        return true;
    }
    template<class V,class P>
    void observe(ID3D11DeviceContext* c,Shape shape,UINT width,UINT height,V vertex,P pixel,
                 ConstantReadback& vertices,ConstantReadback& pixels
#ifdef GW2VR_MOTION_AUDIT
                 ,audit::CollectionCost::Timer* timing=nullptr
#endif
                 ) noexcept try {
        if(!c || shape.count<3 || selected_) return;
        if(shape.copies) {
            if(choices_.size()-ordinary_>=candidates) return;
        } else if(shape.start || ordinary_>=ordinaryCandidates) return;
        // Most draws before the depth marker target off-screen maps.
        // Do not look up their programs or touch their input bindings.
        D3D11_VIEWPORT viewport{};UINT count=1;
        c->RSGetViewports(&count,&viewport);
        if(count!=1 || viewport.TopLeftX || viewport.TopLeftY || viewport.Width!=width || viewport.Height!=height ||
           viewport.MinDepth!=0 || viewport.MaxDepth!=1) {
#ifdef GW2VR_MOTION_AUDIT
            if(timing)timing->outcome(audit::CollectionCost::Viewport);
#endif
            return;
        }
        if(!shape.copies) {
            D3D11_PRIMITIVE_TOPOLOGY topology{};
            c->IAGetPrimitiveTopology(&topology);
            if(topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST) return;
        }
        Ptr<ID3D11PixelShader> ps;
        c->PSGetShader(&ps,nullptr,nullptr);
        auto p=pixel(ps.Get());
        const UINT limitSlots=switches::layeredNormals.on()?slots:NormalDraw::baseSlots;
        const UINT mask=(1u<<limitSlots)-1;
        if(!p || p->needsDiffuse || p->screenSamples || p->cubes || (p->textures&~mask) ||
           (p->samplers&~mask) || (p->constants&~1u)) return;
        Ptr<ID3D11RenderTargetView> target;Ptr<ID3D11DepthStencilView> depth;
        c->OMGetRenderTargets(1,&target,&depth);
        if(!target || !depth) return;
        D3D11_RENDER_TARGET_VIEW_DESC rt{};
        target->GetDesc(&rt);
        if(rt.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D || rt.Texture2D.MipSlice ||
           rt.Format!=DXGI_FORMAT_B8G8R8A8_UNORM) return;
        Ptr<ID3D11GeometryShader> gs;
        c->GSGetShader(&gs,nullptr,nullptr);
        if(gs) return;
        Ptr<ID3D11VertexShader> vs;
        c->VSGetShader(&vs,nullptr,nullptr);
        Ptr<ID3D11InputLayout> layout;
        c->IAGetInputLayout(&layout);
        Candidate sample{};
        sample.shape=shape;
        target->GetResource(&sample.destination);
        if(!sample.mesh.bind(c,shape.copies!=0)) return;
        // A common vertex buffer does not imply a common declaration.
        // Tangents and atlas coordinates can be pre-lighting inputs only.
        // Keep the declaration alongside the shader that consumes it.
        auto data=std::make_shared<NormalDraw>();
        data->ordinary=shape.copies==0;
        vertex(vs.Get(),layout.Get(),sample.mesh.step,*data);
        if(data->ordinary && data->vertex && data->vertex->vertex.active()) return;
        if(!data->vertex || !data->layout || !sample.reads.bind(c,data->vertex->vertex,*p) ||
           !constants(c,true,vertices,sample.inputs.vertex) ||
           (p->constants && !constants(c,false,pixels,sample.inputs.pixel))) return;
        data->pixel=std::move(p);
        sample.inputs.programs=std::move(data);
        const UINT b=bucket(shape);
        sample.inputs.number=UINT(choices_.size())+1;
        sample.next=chains_[b];
        choices_.push_back(std::move(sample));
        if(!shape.copies) ++ordinary_;
        chains_[b]=UINT(choices_.size());
    } catch(...) {} // never lose the colour draw to an optional normal
    Pending find(ID3D11DeviceContext* c,Shape shape,const Program& vertex,const PixelProgram& color) const noexcept {
        if(!selected_ || !c || (!shape.copies && (!ordinary_ || shape.start))) return {};
        Mesh mesh{};
        const Candidate* matched=nullptr;
        Pending result;
        for(UINT n=chains_[bucket(shape)];n;n=choices_[n-1].next) {
            const auto& item=choices_[n-1];
            if(item.destination!=selected_ || !(shape==item.shape) ||
               !pairable(*item.inputs.programs,vertex,color)) continue;
            if(!mesh.vertex && !mesh.bind(c,shape.copies!=0)) return {};
            if(!item.mesh.same(mesh)) continue;
            Reads bound;
            const auto& data=*item.inputs.programs;
            if(!bound.bind(c,data.vertex->vertex,*data.pixel,&color) || !item.reads.agrees(bound,color)) continue;
            if(!matched) {
                matched=&item;
                result=matched->inputs;
                result.maps=data.pixel->textures&~color.textures;
                result.states=data.pixel->samplers&~color.samplers;
                continue;
            }
            // Only the per-object constants may differ. A material that
            // needs extra inputs, instanced transforms, or a shader whose
            // position does not prove the object rows stays ambiguous.
            if(shape.copies || result.maps || result.states || !vertex.projection.placed() ||
               !data.vertex->projection.placed() || data.vertex!=result.programs->vertex ||
               data.layout!=result.programs->layout || data.pixel!=result.programs->pixel) return {};
            try {
                if(!result.alternatives)
                    result.alternatives=std::make_shared<std::vector<Pending::Binding>>();
                if(result.alternatives->size()>=15) return {};
                result.alternatives->push_back({item.inputs.vertex,item.inputs.pixel});
            } catch(...) {return {};}
        }
        return result;
    }
    // Run on the game context when all colour draws are accounted for.
    // A missing input declines the entire optional pass, never the colour.
    template<class Read>
    void complete(Pending& p,Read read) const noexcept try {
        if(!p.programs || !(p.maps|p.states) || !p.number || p.number>choices_.size()) return;
        const auto& item=choices_[p.number-1];
        if(item.inputs.programs!=p.programs || item.destination!=selected_) return;
        auto extra=std::make_shared<NormalDraw::Inputs>();
        for(UINT i=0;i<slots;++i) {
            if(p.maps&(1u<<i)) {
                auto& map=extra->maps[i];
                map=read(item.reads.textures[i].Get());
                if(!map) return;
            }
            if(p.states&(1u<<i)) {
                if(!item.reads.samples[i]) return;
                item.reads.samples[i]->GetDesc(&extra->states[i]);
                extra->samplers|=1u<<i;
            }
        }
        // A normal draw can serve several colour calls. Its constants
        // and the set of shared slots must remain local to each match.
        p.programs=std::make_shared<NormalDraw>(*p.programs);
        p.programs->extra=std::move(extra);
        p.maps=p.states=0;
    } catch(...) {
        // resolve() refuses a draw with outstanding inputs.
    }
};
// A capture slot can open at the linear depth draw, after a game frame
// has already emitted every normal. Stage both early and ordinary starts
// on the game context, without touching any outstanding slot's pages.
// Transfer the ranges AND the pages to the accepted slot exactly once.
// PostRender forgets unclaimed inputs, even when the game skips its world.
struct NormalPrelude {
    NormalMatch matches;
    ConstantReadback vertices,pixels;

    void endFrame() noexcept {
        matches.reset();
        if(vertices.count()) vertices.reset();
        if(pixels.count()) pixels.reset();
    }
    void clear() noexcept {matches.reset();vertices.clear();pixels.clear();}

    bool transfer(NormalMatch& dst,ConstantReadback& vs,ConstantReadback& ps) noexcept {
        if(matches.empty() || !dst.empty() || vs.count() || ps.count()) return false;
        std::swap(dst,matches);
        std::swap(vs,vertices);
        std::swap(ps,pixels);
        return true;
    }
};
} // namespace vr
