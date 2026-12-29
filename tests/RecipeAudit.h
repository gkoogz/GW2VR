#pragma once
#ifndef GW2VR_MOTION_AUDIT
#error "Only in the storage-guarded motion experiment"
#endif
#include "Snapshot.h"
#include "NormalMatch.h"
#include "SurfaceMesh.h"
#ifdef GW2VR_TEST_SOURCE_VERSIONS
#include "ResidentFeed.h"
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <type_traits>

namespace vr::audit {
// Lifetime totals from the decode workers. No object identifiers or
// packet bytes leave the lane. Take differences just as for UpdateCost.
struct RecipeCounts {
    enum Field {Frames,Resident,Ready,Capped,Shape,Bytes,Known,Versions,Camera,Exact,Strict,Us,
                AllRows,LinkedRows,DirtyRows,Patches,DirtyWords,Count};
    using Value=unsigned long long;
    using Sample=std::array<Value,Count>;
    std::atomic<bool> enabled{};
    std::array<std::atomic<Value>,Count> totals{};
    static void header(FILE* f) noexcept {
        std::fputs(" raFrames raResident raReady raCapped raShape raBytes raKnown"
                   " raVersions raCamera raExact raStrict raUs"
                   " raAllRows raLinkedRows raDirtyRows raPatches raDirtyWords",f);
    }
    void record(FILE* f) const noexcept {
        for(const auto& n:totals)std::fprintf(f," %llu",n.load(std::memory_order_relaxed));
    }
};
inline RecipeCounts recipeAudit;

// Call once per published capture, before publishBatch. This single writer
// still owns the packet. BlockReader can clear ticket.bindings after that
// handoff. Never run this observer on a queued or already imported packet.
//
// Resident is the settled reuseMesh population, after failed inputs have
// dropped out. Ready counts distinct calibrated members that fit this
// audit. Look only in the preceding capture of THIS lane. A prior template
// may serve several current draws; nothing from this capture trains a hit
// in the same capture. Missing evidence is always a miss.
//
// Shape gives optimistic coverage for this particular template key, with
// arbitrary changes to constant values and texture contents. Instance rows
// are part of Shape. Bytes also requires the same constant contents outside
// proven projection rows. Neither is evidence that a draw can be skipped.
// Known requires source revisions for every local map. Versions needs Shape
// and a matching set of those revisions. Camera and Exact require that SAME
// predecessor plus matching constants excluding / including projection.
// Strict further excludes view lights, animation and riders. Even Strict is
// a packet comparison, not proof of live D3D bindings, visibility, pose,
// admission budget, or the time any future implementation could save.
class RecipeAudit {
    using C=RecipeCounts;
    static constexpr unsigned limit=1200;
    // MeshResidency publishes a new MeshRange and VerifiedIndices together.
    // The program directories publish immutable shader generations, including
    // replacement diffuse programs. Compare ownership, not get() or a hash.
    // Weak references never keep the vertex page or any COM object alive.
    using Generation=std::weak_ptr<const void>;
    struct Row {
        Generation mesh,topology,vs,ps,normalVS,normalPS;
        unsigned start{},shape{},bytes{},projection{},end{};
        bool known{},live{};
        static bool same(const Generation& a,const Generation& b) noexcept {
            return !a.owner_before(b) && !b.owner_before(a);
        }
        bool programs(const Row& b) const noexcept {
            return same(topology,b.topology) && same(vs,b.vs) && same(ps,b.ps) &&
                   same(normalVS,b.normalVS) && same(normalPS,b.normalPS);
        }
    };
    struct Bank {
        unsigned sequence{},count{},used{};
        Row rows[limit];
        unsigned order[limit];
        unsigned char data[3584u<<10];
        void clear() noexcept {
            for(unsigned i=0;i<count;++i)rows[i]={};
            sequence=count=used=0;
        }
        void index() {
            for(unsigned i=0;i<count;++i)order[i]=i;
            std::sort(order,order+count,[&](unsigned a,unsigned b) {
                return rows[a].mesh.owner_before(rows[b].mesh);
            });
        }
        void compare(const Bank& now,const Row& row,C::Sample& out) const noexcept {
            auto it=std::lower_bound(order,order+count,row.mesh,[&](unsigned i,const Generation& g) {
                return rows[i].mesh.owner_before(g);
            });
            bool shape=false,bytes=false,versions=false,camera=false,exact=false;
            for(;it!=order+count;++it) {
                const auto& old=rows[*it];
                if(row.mesh.owner_before(old.mesh))break;
                if(!old.programs(row))continue;
                auto equal=[&](unsigned a,unsigned b,unsigned x,unsigned y) {
                    return b-a==y-x && !std::memcmp(data+a,now.data+x,b-a);
                };
                if(!equal(old.start,old.shape,row.start,row.shape))continue;
                // Use the first eligible predecessor, never search for a
                // cheaper delta after seeing the actual bytes. Only count
                // the non-projection region. Commands with no match pay
                // for that entire region in the model.
                if(!shape && old.bytes-old.shape==row.bytes-row.shape) {
                    bool previousDirty=false;
                    out[C::LinkedRows]+=(row.bytes-row.shape)/16;
                    for(unsigned at=0;at+16<=row.bytes-row.shape;at+=16) {
                        const auto a=data+old.shape+at,b=now.data+row.shape+at;
                        const bool dirty=std::memcmp(a,b,16)!=0;
                        if(dirty) {
                            ++out[C::DirtyRows];
                            out[C::Patches]+=!previousDirty;
                            for(unsigned j=0;j<16;j+=4)
                                out[C::DirtyWords]+=std::memcmp(a+j,b+j,4)!=0;
                        }
                        previousDirty=dirty;
                    }
                }
                shape=true;
                const bool uniform=equal(old.shape,old.bytes,row.shape,row.bytes);
                bytes|=uniform;
                if(!row.known || !old.known || !equal(old.projection,old.end,row.projection,row.end))continue;
                versions=true;
                if(!uniform)continue;
                camera=true;
                if(equal(old.bytes,old.projection,row.bytes,row.projection)) {exact=true;break;}
            }
            out[C::Shape]+=shape;out[C::Bytes]+=bytes;out[C::Versions]+=versions;
            out[C::Camera]+=camera;out[C::Exact]+=exact;out[C::Strict]+=exact && !row.live;
        }
    };
    struct History {Bank bank[2];};
    static_assert(sizeof(History)<=8u*1024*1024);
    std::unique_ptr<History> history_;
    unsigned last_{};

    struct Writer {
        Bank& bank;
        Row& row;
        bool overflow{};
        struct Version {uint64_t epoch,resource,write;UINT level;};
        Version keys[16+NormalDraw::slots];
        unsigned wanted{},known{};
        void put(const void* src,size_t size) noexcept {
            if(size>sizeof(bank.data)-bank.used) {overflow=true;return;}
            if(size)std::memcpy(bank.data+bank.used,src,size);
            bank.used+=unsigned(size);
        }
        template<class... A> void fields(const A&... values) noexcept {
            static_assert(((std::is_arithmetic_v<A> || std::is_enum_v<A>) && ...));
            (put(&values,sizeof(values)),...);
        }
        bool layout(const std::vector<Attribute>& elements) noexcept {
            if(elements.empty() || elements.size()>32)return false;
            fields(unsigned(elements.size()));
            for(const auto& a:elements) {
                if(a.semantic.empty() || a.semantic.size()>128)return false;
                fields(unsigned(a.semantic.size()),a.index,a.format,a.offset,a.slot,a.step);
                put(a.semantic.data(),a.semantic.size());
            }
            return true;
        }
        void sampler(const D3D11_SAMPLER_DESC& s) noexcept {
            fields(s.Filter,s.AddressU,s.AddressV,s.AddressW,s.MipLODBias,s.MaxAnisotropy,s.ComparisonFunc);
            put(s.BorderColor,sizeof(s.BorderColor));
            fields(s.MinLOD,s.MaxLOD);
        }
        bool image(const TransientImage& t,bool light) noexcept {
            if(!t.w || !t.h || t.pendingCopy || t.tailCount>t.blockTail.size())return false;
            fields(t.w,t.h,t.pitch,t.level,t.format,t.cubeMips,t.tailCount,
                   bool(t.blocks),bool(t.light),bool(t.normals),!t.pixels.empty());
            if(light) {row.live=true;return true;} // always bind from the current scene
            ++wanted;
#ifdef GW2VR_TEST_SOURCE_VERSIONS
            // Coordinates locate metadata within THIS ticket. Only the
            // numeric generation, source mip and view shape survive it.
            if(t.blocks && !t.light && !t.normals && !t.cubeMips && t.pixels.empty() &&
               t.blocks->state.load(std::memory_order_acquire)==BlockTicket::ready) {
                const auto& table=t.blocks->bindings;
                if(table) {
                    const auto it=table->slots.find(BlockMarks::origin(t));
                    if(it!=table->slots.end()) {
                        const auto& k=it->second.key;
                        if(k.source && k.source.epoch==table->requestEpoch && k.width==t.w &&
                           k.height==t.h && k.format==t.format && k.tails==t.tailCount)
                            keys[known++]={k.source.epoch,k.source.resource,k.source.write,k.level};
                    }
                }
            }
#endif
            return true;
        }
        // Program inspection alone is insufficient. Require the packet's
        // own calibrated projection test as well. Preserve every other
        // byte, including object rows, unused padding and every PS block.
        static unsigned omit(const Program& p,const std::vector<uint8_t>& cb,const ClipSource& src) noexcept {
            const auto& r=p.projection;
            if(r.count<4 || r.count>64 || r.first>r.count-4 || cb.size()<16u*r.count)return 0;
            std::array<float,16> m;
            std::memcpy(m.data(),cb.data()+16u*r.first,sizeof(m));
            return ProjectionPage::pointProjection(m,src)?1u+16u*r.first:0u;
        }
        void constants(const std::vector<uint8_t>& cb,unsigned offset=0) noexcept {
            if(!offset) {put(cb.data(),cb.size());return;}
            const auto first=offset-1;
            put(cb.data(),first);
            put(cb.data()+first+64,cb.size()-first-64);
        }
        static bool valid(const std::vector<uint8_t>& cb) noexcept {
            return !cb.empty() && cb.size()<=65536 && !(cb.size()&15u);
        }
        bool write(const Snapshot& s,const ClipSource& src) noexcept {
            // GeometryPages has already validated the published range,
            // normalized topology, strides and the copied instance rows.
            if(!s.reuseMesh || !s.meshRange || !s.borrowed || s.borrowed->stride!=s.stride ||
               s.borrowed->values.empty() || s.borrowed->values.size()%3 || !s.indices.empty() ||
               s.streamedVB || s.splitVertices || s.singlePlacement || s.transientGeometry ||
               s.vertexSample || s.surfaceOnly || s.overlay!=OverlayBlend::None || s.particle.group ||
               s.animatedVertices || s.cascade || s.extendedShadow || !s.vs || s.vs->code.empty() ||
               !s.material || !s.material->program || !src.valid() || !valid(s.cb) ||
               !layout(s.layout) || !s.validInputRows())return false;
            const auto& m=*s.material;
            const auto& p=*m.program;
            if(p.needsDiffuse || p.code.empty() || !p.textures || (p.textures|p.samplers)>>16 ||
               p.constants>>4 || m.surfaceLight || m.refractive || m.screenInputs || m.mirror ||
               m.backgroundVersion || m.sourceW || m.sourceH)return false;
            row.mesh=s.meshRange;row.topology=s.borrowed;row.vs=s.vs;row.ps=m.program;
            row.live=s.animationSlot || s.rider || m.viewLight13 || m.viewLight14;
            const unsigned camera=s.sourceDepthBias?0:omit(*s.vs,s.cb,src);
            fields(src.lens.tanX,src.lens.tanY,src.unitsPerMeter,src.zScale,src.zBias,
                   s.vbOffset,s.vbBytes,s.stride,s.instanceStride,s.instanceCount,s.cull,s.frontCCW,
                   s.displayEncoded,s.strictDepth,s.sourceDepthBias,s.rider,bool(s.animationSlot),
                   p.textures,p.samplers,p.constants,p.cubes,p.screenSamples,m.viewLight13,m.viewLight14,
                   camera,s.cb.size(),s.instances.size(),bool(s.authored));
            put(s.instances.data(),s.instances.size());
            for(unsigned i=0;i<4;++i)if(p.constants&(1u<<i)) {
                if(!valid(m.constant(i)))return false;
                fields(m.constant(i).size());
            }
            for(unsigned i=0;i<16;++i) {
                if(p.samplers&(1u<<i))sampler(m.samplers[i]);
                if(!(p.textures&(1u<<i)))continue;
                const bool light=(i==14 && m.viewLight14) || (i==13 && m.viewLight13);
                if(!m.textures[i] || !image(*m.textures[i],light))return false;
            }
            unsigned normalCamera=0;
            if(s.authored) {
                const auto& n=*s.authored;
                if(!n.vertex || !n.pixel || !n.layout || !layout(*n.layout) ||
                   !valid(n.vs) || (!n.ps.empty() && !valid(n.ps)))return false;
                row.normalVS=n.vertex;row.normalPS=n.pixel;
                if(camera)normalCamera=omit(*n.vertex,n.vs,src);
                fields(n.ordinary,normalCamera,n.vs.size(),n.ps.size(),bool(n.extra));
                if(n.extra) {
                    fields(n.extra->samplers);
                    for(unsigned i=0;i<NormalDraw::slots;++i) {
                        if(n.extra->samplers&(1u<<i))sampler(n.extra->states[i]);
                        const auto& map=n.extra->maps[i];
                        fields(bool(map));
                        if(map && !image(*map,false))return false;
                    }
                }
            }
            row.shape=bank.used;
            constants(s.cb,camera);
            for(unsigned i=0;i<4;++i)if(p.constants&(1u<<i))constants(m.constant(i));
            if(s.authored) {constants(s.authored->vs,normalCamera);constants(s.authored->ps);}
            row.bytes=bank.used;
            if(camera)put(s.cb.data()+camera-1,64);
            if(normalCamera)put(s.authored->vs.data()+normalCamera-1,64);
            row.projection=bank.used;
            row.known=wanted && wanted==known;
            if(row.known)for(unsigned i=0;i<known;++i) {
                const auto& k=keys[i];
                fields(k.epoch,k.resource,k.write,k.level);
            }
            row.end=bank.used;
            return !overflow;
        }
    };
public:
    void observe(unsigned sequence,const std::vector<Snapshot>& draws,const SurfaceMesh& mesh) noexcept {
        if(!recipeAudit.enabled.load(std::memory_order_relaxed)) {history_.reset();return;}
        using Clock=std::chrono::steady_clock;
        const auto start=Clock::now();
        C::Sample sample{};
        sample[C::Frames]=1;
        for(const auto& draw:draws)sample[C::Resident]+=draw.reuseMesh;
        if(!history_)history_.reset(new(std::nothrow) History);
        if(!history_)sample[C::Capped]=sample[C::Resident];
        else {
            auto& old=history_->bank[last_];
            auto& now=history_->bank[last_^1u];
            now.clear();now.sequence=sequence;
            const bool compare=old.sequence && sequence>old.sequence && sequence-old.sequence<=2;
            std::array<bool,4096> seen{};
            for(const auto& part:mesh.parts) {
                if(part.draw>=draws.size() || !draws[part.draw].reuseMesh)continue;
                if(part.draw>=seen.size()) {++sample[C::Capped];continue;}
                if(seen[part.draw])continue;
                seen[part.draw]=true;
                if(now.count==limit) {++sample[C::Capped];continue;}
                auto& row=now.rows[now.count];
                row.start=now.used;
                Writer record{now,row};
                if(!record.write(draws[part.draw],part.source)) {
                    sample[C::Capped]+=record.overflow;
                    now.used=row.start;row={};continue;
                }
                ++now.count;++sample[C::Ready];
                sample[C::AllRows]+=(row.bytes-row.shape)/16;
                sample[C::Known]+=row.known;
                if(compare)old.compare(now,row,sample);
            }
            now.index();
            last_^=1u;
        }
        sample[C::Us]=C::Value(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-start).count());
        for(unsigned i=0;i<C::Count;++i)recipeAudit.totals[i].fetch_add(sample[i],std::memory_order_relaxed);
    }
};
} // namespace vr::audit
