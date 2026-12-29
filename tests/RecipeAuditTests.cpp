// CPU fixture. No graphics device, captures, shader compilation or files.
#ifndef GW2VR_MOTION_AUDIT
#define GW2VR_MOTION_AUDIT
#endif
#ifndef GW2VR_TEST_SOURCE_VERSIONS
#define GW2VR_TEST_SOURCE_VERSIONS
#endif
#ifndef GW2VR_TEST_BLOCK_DELTA
#define GW2VR_TEST_BLOCK_DELTA
#endif
#include "RecipeAudit.h"
#include "MeshResidency.h"
#include <stdexcept>

namespace {
using namespace vr;
using namespace vr::audit;
using C=RecipeCounts;
void checkCase(bool pass,const char* message) {
    if(!pass)throw std::runtime_error(message);
}
const auto camera=ClipSource::perspective({1.2f,.7f},40,4,40000);
std::shared_ptr<TransientImage> tile(uint64_t revision,UINT x=0) {
    auto t=std::make_shared<TransientImage>();
    t->format=DXGI_FORMAT_BC1_UNORM;t->w=t->h=128;t->pitch=256;
    t->blockX=x;t->blocks=std::make_shared<BlockTicket>();t->blocks->stride=8;
    if(revision)ResidentFeed::send(nullptr,{1,9,revision},3,*t,true);
    t->blocks->state=BlockTicket::ready;
    return t;
}
Snapshot makeDraw() {
    Snapshot s;
    s.vs=std::make_shared<Program>();s.vs->code={1};s.vs->projection={1,8};
    s.layout={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,0}};
    s.stride=12;s.vbBytes=36;s.reuseMesh=true;
    auto list=std::make_shared<VerifiedIndices>();
    list->values={0,1,2};list->last=2;list->stride=12;
    s.meshRange=std::make_shared<MeshRange>();
    s.borrowed=s.meshRange->topology=list;
    s.meshRange->bytes=s.meshRange->pageBytes=36;s.meshRange->ready=true;
    s.cb.resize(128);
    const float projection[16]{36,0,8,95, 2,75,0,14, 0,0,40*camera.zScale,15*camera.zScale+camera.zBias,
                               0,0,40,15};
    std::memcpy(s.cb.data()+16,projection,sizeof projection);
    s.material=std::make_shared<Material>();
    auto& m=*s.material;
    m.program=std::make_shared<PixelProgram>();m.program->code={2};
    m.program->textures=m.program->samplers=m.program->constants=1;
    m.textures[0]=tile(1);m.constants[0].resize(64);
    return s;
}
C::Sample sample(RecipeAudit& lane,unsigned sequence,const std::vector<Snapshot>& draws) {
    SurfaceMesh mesh;
    for(unsigned i=0;i<draws.size();++i)mesh.parts.push_back({i,camera});
    if(!draws.empty())mesh.parts.push_back({0,camera}); // one original draw
    C::Sample delta{};
    for(unsigned i=0;i<C::Count;++i)delta[i]=recipeAudit.totals[i].load();
    lane.observe(sequence,draws,mesh);
    for(unsigned i=0;i<C::Count;++i)delta[i]=recipeAudit.totals[i].load()-delta[i];
    return delta;
}
void recurrence() {
    RecipeAudit lane;
    auto d=makeDraw();
    recipeAudit.enabled=false;
    checkCase(!sample(lane,1,{d})[C::Frames],"inactive observer counted a frame");
    recipeAudit.enabled=true;
    auto hit=sample(lane,3,{d});
    checkCase(hit[C::Ready]==1 && hit[C::Known]==1 && !hit[C::Shape],"seed or duplicate part");
    std::weak_ptr<BlockTicket> ticket=d.material->textures[0]->blocks;
    d.material->textures[0]=tile(1,42);
    checkCase(ticket.expired(),"held transfer ticket");
    hit=sample(lane,5,{d});
    checkCase(hit[C::Strict]==1 && hit[C::Exact]==1 && hit[C::Shape]==1,"atlas position used as identity");
    checkCase(hit[C::AllRows]==8 && hit[C::LinkedRows]==8 && !hit[C::DirtyRows],"constant row accounting");
    const float shift=108;
    std::memcpy(d.cb.data()+28,&shift,sizeof shift);
    hit=sample(lane,7,{d});
    checkCase(hit[C::Camera] && hit[C::Bytes] && !hit[C::Exact],"projection-only change");
    checkCase(!hit[C::DirtyRows],"camera counted in non-projection rows");
    ++d.cb[0];
    hit=sample(lane,9,{d});
    checkCase(hit[C::Versions] && !hit[C::Camera] && !hit[C::Bytes],"object row was ignored");
    checkCase(hit[C::DirtyRows]==1 && hit[C::Patches]==1 && hit[C::DirtyWords]==1,"one changed word");
    ++d.material->constants[0].back();
    hit=sample(lane,11,{d});
    checkCase(hit[C::Versions] && !hit[C::Bytes],"PS bytes were ignored");
    d.material->textures[0]=tile(2);
    hit=sample(lane,13,{d});
    checkCase(hit[C::Known] && hit[C::Bytes] && !hit[C::Versions],"new write matched");
    d.material->textures[0]=tile(0);
    hit=sample(lane,15,{d});
    checkCase(hit[C::Bytes] && !hit[C::Known] && !hit[C::Versions],"untracked map looked proven");
    d.material->samplers[0].MaxAnisotropy=2;
    checkCase(!sample(lane,17,{d})[C::Shape],"changed sampler");
    checkCase(!sample(lane,20,{d})[C::Shape],"missing lane capture");
    checkCase(!sample(lane,1,{d})[C::Shape],"sequence reset");
    recipeAudit.enabled=false;
    sample(lane,2,{d});
    recipeAudit.enabled=true;
    checkCase(!sample(lane,3,{d})[C::Shape],"toggle resurrected a previous entry");
    std::weak_ptr<MeshRange> mesh=d.meshRange;
    std::weak_ptr<Program> program=d.vs;
    d={};
    checkCase(mesh.expired() && program.expired(),"retained object generation");
}
void independentTerms() {
    RecipeAudit lane;
    auto d=makeDraw();
    auto other=d;
    other.material=std::make_shared<Material>(*d.material);
    other.material->textures[0]=tile(2);
    d.cb[1]=1;
    auto first=sample(lane,1,{d,other});
    checkCase(first[C::Ready]==2 && !first[C::Shape],"same-frame training");
    d.cb[1]=0;
    auto hit=sample(lane,2,{d});
    checkCase(hit[C::Versions] && hit[C::Bytes] && !hit[C::Camera] && !hit[C::Exact],
              "different predecessors manufactured a whole match");
    d.instanceStride=16;d.instanceCount=1;d.instances.resize(16);
    d.layout.push_back({"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,1,1});
    sample(lane,3,{d});
    ++d.instances.back();
    checkCase(!sample(lane,4,{d})[C::Shape],"different instance stream");
    d.authored=std::make_shared<NormalDraw>();
    auto& n=*d.authored;
    n.layout=std::make_shared<const std::vector<Attribute>>(d.layout);
    n.vertex=d.vs;n.pixel=d.material->program;n.vs=d.cb;n.ps.resize(16);
    n.extra=std::make_shared<NormalDraw::Inputs>();n.extra->maps[2]=tile(3);
    sample(lane,5,{d});
    n.extra->maps[2]=tile(4);
    hit=sample(lane,6,{d});
    checkCase(hit[C::Bytes] && !hit[C::Versions],"changed authored normal map");
    ++n.vs.back();
    checkCase(!sample(lane,7,{d})[C::Camera],"changed normal constants");
    d.material->program=std::make_shared<PixelProgram>(*d.material->program);
    d.material->program->textures|=1u<<14;
    d.material->viewLight14=true;d.material->textures[14]=tile(0);
    sample(lane,8,{d});
    hit=sample(lane,9,{d});
    checkCase(hit[C::Exact] && !hit[C::Strict],"light was treated as static");
}
void generationsAndLimits() {
    RecipeAudit lane;
    auto d=makeDraw();
    MeshRange sameAddress;
    d.meshRange=std::shared_ptr<MeshRange>(&sameAddress,[](MeshRange*){});
    sample(lane,1,{d});
    d.meshRange=std::shared_ptr<MeshRange>(&sameAddress,[](MeshRange*){});
    checkCase(!sample(lane,2,{d})[C::Shape],"same address, distinct owner");
    d.vs=std::make_shared<Program>(*d.vs);
    checkCase(!sample(lane,3,{d})[C::Shape],"different registered shader generation");
    d.vs=std::make_shared<Program>(*d.vs);
    d.vs->projection={};
    sample(lane,4,{d});
    ++d.cb[28];
    checkCase(!sample(lane,5,{d})[C::Bytes],"unproven projection rows were omitted");
    const auto report=sample(lane,9,std::vector<Snapshot>(1201,d));
    checkCase(report[C::Resident]==1201 && report[C::Ready]==1200 && report[C::Capped]==1,
              "unreported capacity loss");
}
}
int main() {
    try {
        recurrence();independentTerms();generationsAndLimits();
        std::puts("PASS settled recipe coverage, provenance, lifetimes and bounds");
        return 0;
    } catch(const std::exception& e) {
        std::fprintf(stderr,"%s\n",e.what());return 1;
    }
}
