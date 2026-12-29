#pragma once
#ifdef GW2VR_FRAME_AUDIT
#include "CapturedBatch.h"
#include "InstanceAudit.h"
#include <cstdio>
#include <map>
#include <tuple>
#include <unordered_map>

namespace vr::scenery {

// Probe only numeric structure on the local simulator. Values used to
// compare adjacent uniforms remain in memory and expire with this run.
struct MotionSurvey {
    struct Observation {
        unsigned id{},sequence{};
        std::vector<uint64_t> rows;
    };
    std::unordered_map<uint64_t,Observation> prior;
    unsigned serial{};
    static uint64_t block(const uint8_t* data) {
        uint64_t a,b;
        std::memcpy(&a,data,8);std::memcpy(&b,data+8,8);
        return (a*0x9e3779b97f4a7c15ull)^(b*0xaab6bb29805a739bull);
    }
    void observe(const CapturedBatch& scene) {
        if(!scene.sequence || scene.sequence>450 ||
           GetFileAttributesA(GW2VR_AUDIT_DIR "motion-survey")==INVALID_FILE_ATTRIBUTES) return;
        if(scene.sequence==1){prior.clear();serial=0;}
        std::unordered_map<uint64_t,unsigned> common,shapes;
        for(auto& part:scene.mesh.parts) if(part.draw<scene.draws.size()) {
            const auto& s=scene.draws[part.draw];
            if(!s.vs || s.overlay!=OverlayBlend::None) continue;
            ++shapes[signature(s)];
            for(size_t j=0;j+16<=std::min<size_t>(s.cb.size(),1024);j+=16)
                ++common[block(s.cb.data()+j)];
        }
        const auto camera=Rigid::from(scene.camera);
        const auto feet=Point::read(scene.avatar.position);
        FILE* f=nullptr;
        if(fopen_s(&f,GW2VR_AUDIT_DIR "structure.tsv","a") || !f) return;
        try {
            for(const auto& part:scene.mesh.parts) {
                if(part.draw>=scene.draws.size()) continue;
                const auto& s=scene.draws[part.draw];
                if(!s.vs || s.overlay!=OverlayBlend::None) continue;
                const auto k=signature(s);
                if(prior.size()>=8192 && !prior.count(k)) continue;
                auto& item=prior[k];if(!item.id) item.id=++serial;
                const size_t n=std::min<size_t>(64,s.cb.size()/16);
                const auto& clip=part.source;
                const auto valid=item.sequence+1==scene.sequence && item.rows.size()==n;
                item.rows.resize(n);
                item.sequence=scene.sequence;
                unsigned long long shared=0,changed=0,rigid=0,local=0,body=0,projection=0;
                Placement basis;
                const bool have=Placement::read(s.cb,clip,basis);
                Rigid model=have?basis.model.then(camera):Rigid{{1,0,0},{0,1,0},{0,0,1},{}};
                for(size_t j=0;j<n;++j) {
                    const auto* blockStart=s.cb.data()+j*16;
                    const auto key=block(blockStart);
                    const auto bit=1ull<<j;
                    if(common[key]>3) shared|=bit;
                    if(valid && item.rows[j]!=key) changed|=bit;
                    item.rows[j]=key;
                    if(j+3>n) continue;
                    float a[16]{};
                    std::memcpy(a,blockStart,j+4<=n?64:48);
                    Placement check;
                    if(j+4<=n && (Placement::extract(a,false,clip,check) ||
                                 Placement::extract(a,true,clip,check))) projection|=bit;
                    const auto test=[&](Point x,Point y,Point z,Point p) {
                        float xx=x.norm2(),yy=y.norm2(),zz=z.norm2();
                        if(!(xx>.00000001f && xx<1.e7f && yy>.00000001f && yy<1.e7f &&
                           zz>.00000001f && zz<1.e7f && std::abs(x.dot(y))<.001f*std::sqrt(xx*yy) &&
                           std::abs(x.dot(z))<.001f*std::sqrt(xx*zz) &&
                           std::abs(y.dot(z))<.001f*std::sqrt(yy*zz))) return;
                        rigid|=bit;
                        Point unit{p.x*basis.scale.x,p.y*basis.scale.y,p.z*basis.scale.z};
                        auto center=model.world(unit*(1.f/clip.unitsPerMeter));
                        if(nearPoint(center,feet,125)) local|=bit;
                        if(nearPoint(center,feet,3.25f)) body|=bit;
                    };
                    Point x=Point::read(a),y=Point::read(a+4),z=Point::read(a+8);
                    test(x,y,z,{a[3],a[7],a[11]});
                    if(j+4<=n) test(x,y,z,Point::read(a+12));
                }
                const unsigned flags=(s.transientGeometry?1:0) | (s.streamedVB?2:0) |
                    (s.material && s.material->program && s.material->program->fixedCoverage?4:0) |
                    (skinned(s)?8:0) | (scene.fringe.motion.tag(part.draw)?16:0);
                std::fprintf(f,"%u %u %u %u %zu %u %u %zu %zu %u %llu %llu %llu %llu %llu %llu\n",
                    scene.sequence,part.draw,item.id,shapes[k],s.triangles().size(),s.stride,s.instanceCount,
                    s.vs->code.size(),s.cb.size(),flags,shared,changed,rigid,local,body,projection);
            }
        } catch(...) {}
        std::fclose(f);
    }
};

// Local simulator only. Summarize rejection paths, with no bytecode,
// raw uniforms, mesh samples, addresses, object keys or world locations.
inline void auditScenery(const CapturedBatch& scene,const CameraFit& fit) noexcept {
    const auto id=scene.sequence;
    try {static MotionSurvey tmp;tmp.observe(scene);} catch(...) {}
    try {static InstanceAudit groups;groups.sample(scene);} catch(...) {}
    if(!id || id>600 || (id>5 && id%12)) return;
    try {
        using Group=std::tuple<unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned>;
        struct Total {unsigned draws{},indices{},observed{},stable{};};
        std::map<Group,Total> rows;
        const auto camera=Rigid::from(scene.camera);
        const auto feet=Point::read(scene.avatar.position);
        for(auto& part:scene.mesh.parts) {
            if(part.draw>=scene.draws.size()) continue;
            const auto& s=scene.draws[part.draw];
            const unsigned kind=s.surfaceOnly?1:s.overlay!=OverlayBlend::None?2:skinned(s)?3:
                s.instanceCount>1?4:s.instanceStride?5:!s.material?6:s.material->refractive?7:
                s.material->screenInputs?8:9;
            unsigned flags=(s.transientGeometry?1:0) | (s.streamedVB?2:0) |
                (s.material && s.material->program && s.material->program->fixedCoverage?4:0) |
                (s.triangles().size()>=36?8:0);
            unsigned matches=0,seen=0,position=0;
            for(const auto& a:s.layout) if(!a.slot && !_stricmp(a.semantic.c_str(),"POSITION"))
                position=unsigned(a.format);
            // Probe for alternate blocks as well as the candidate selected
            // by the runtime. A large common frame block can precede it.
            for(size_t j=0;j+64<=std::min<size_t>(s.cb.size(),8192);j+=16) {
                float m[16];
                std::memcpy(m,s.cb.data()+j,64);
                Placement p;
                if(!Placement::extract(m,false,part.source,p) && !Placement::extract(m,true,part.source,p))
                    continue;
                Point w=camera.world(p.model.p);
                unsigned where=w.norm2()<.0625f?1:!nearPoint(w,feet,96)?2:nearPoint(w,feet,3.25f)?3:4;
                if(!seen) seen=where+(j+64>1024?4:0);
                matches|=1u<<(where-1);
            }
            auto& row=rows[{kind,flags,s.stride,s.instanceStride,unsigned(s.cb.size()),position,seen,matches}];
            ++row.draws;
            row.indices+=unsigned(s.triangles().size());
            row.observed+=scene.fringe.tag(part.draw)!=unlocated;
            row.stable+=scene.fringe.tag(part.draw)>liveOnly;
        }
        FILE* f=nullptr;
        if(!fopen_s(&f,GW2VR_AUDIT_DIR "scenery.tsv","a") && f) {
            for(auto& [key,row]:rows) {
                const auto& [kind,flags,stride,inst,cb,pos,seen,matches]=key;
                std::fprintf(f,"%u %u %u %u %u %u %u %u %u %u %u %u %u %u\n",
                    id,kind,flags,stride,inst,cb,pos,seen,matches,row.draws,row.indices,row.observed,
                    row.stable,unsigned(fit.actors().size()));
            }
            std::fclose(f);
        }
    } catch(...) {}
}
} // namespace vr::scenery
#endif
