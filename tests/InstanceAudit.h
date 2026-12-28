#pragma once
#include "CaptureStorage.h"
#ifdef GW2VR_FRAME_AUDIT
#include "CapturedBatch.h"
#include <cstdio>
#include <unordered_map>

namespace vr::scenery {
// Local simulator analysis only. Measure a group across reorderings
// without recording any meshes, shader bytecode or instance streams.
class InstanceAudit {
    struct Row {
        unsigned sequence,draw,shape,count,index,stride,placement,bytes,layout,flags;
        float norm,shift,ratio,cameraX,cameraY,cameraZ;
    };
    static_assert(sizeof(Row)==64);
    std::vector<Row> rows_;
    std::unordered_map<uint64_t,unsigned> ids_;
    static constexpr size_t cap=524288;
    size_t total_{};
    unsigned id(uint64_t key) {
        if(ids_.size()>=65536) return 0;
        return ids_.try_emplace(key,unsigned(ids_.size()+1)).first->second;
    }
    static uint64_t digest(const uint8_t* p,unsigned n) {
        uint64_t h=1469598103934665603ull;
        for(unsigned i=0;i<n;++i) h=(h^p[i])*1099511628211ull;
        return h;
    }
public:
    void sample(const CapturedBatch& scene) {
        if(!scene.sequence || scene.sequence>400 || total_>=cap ||
           GetFileAttributesA(GW2VR_AUDIT_DIR "instance-study")==INVALID_FILE_ATTRIBUTES) return;
        if(scene.sequence==1){total_=0;ids_.clear();}
        rows_.clear();
        const auto view=Rigid::from(scene.camera);
        for(const auto& part:scene.mesh.parts) {
            if(part.draw>=scene.draws.size()) continue;
            const auto& s=scene.draws[part.draw];
            if(!s.vs || s.instanceStride<48 || s.instances.size()!=size_t(s.instanceStride)*s.instanceCount ||
               s.surfaceOnly || s.overlay!=OverlayBlend::None) continue;
            Placement basis;
            const bool have=Placement::read(s.cb,part.source,basis);
            unsigned layout=0,step=0;
            for(const auto& a:s.layout) if(a.slot) {
                if(a.offset%16==0 && a.offset<=48) layout|=(a.format&255u)<<(8*(a.offset/16));
                step|=a.step;
            }
            const auto shape=id(signature(s,false));
            unsigned flags=(s.transientGeometry?1:0) | (s.streamedVB?2:0) |
                    (s.material && s.material->program && s.material->program->fixedCoverage?4:0) |
                    (skinned(s)?8:0) | (have?16:0) | (s.material && s.material->refractive?32:0) |
                    (s.material && s.material->screenInputs?64:0) | (step<<16);
            for(unsigned i=0;i<s.instanceCount && rows_.size()<8192 && total_+rows_.size()<cap;++i) {
                const auto* p=s.instances.data()+i*s.instanceStride;
                RigidBlock block;
                bool rigid=block.read(p);
                const Point t=block.translation();
                auto at=basis.model.world(Point{t.x*basis.scale.x,t.y*basis.scale.y,t.z*basis.scale.z}*
                                           (1.f/part.source.unitsPerMeter));
                const auto a=std::sqrt(block.row(0).norm2());
                const auto b=std::sqrt(block.row(1).norm2());
                const auto c=std::sqrt(block.row(2).norm2());
                const unsigned handed=block.row(0).cross(block.row(1)).dot(block.row(2))>0?512:0;
                rows_.push_back({scene.sequence,part.draw,shape,s.instanceCount,i,s.instanceStride,
                    id(digest(p,48)),id(digest(p,s.instanceStride)),layout,flags|(rigid?256:0)|handed,
                    a,std::sqrt(view.world(basis.model.p).norm2()),
                    std::min({a,b,c})/std::max({a,b,c,1.e-8f}),at.x,at.y,at.z});
            }
        }
        FILE* fp=nullptr;
        if(!fopen_s(&fp,GW2VR_AUDIT_DIR "placements.tsv","a") && fp) {
            const auto& plan=scene.fringe.instances;
            std::fprintf(fp,"%u %zu %u %u %zu\n",scene.sequence,rows_.size(),plan.placements,
                         plan.indices,plan.groups.size());
            for(const auto& group:plan.groups) {
                for(size_t k=0;k<group.bytes.size();k+=group.stride)
                    std::fprintf(fp,"%u %u %u\n",scene.sequence,group.draw,
                                 id(digest(group.bytes.data()+k,group.stride)));
            }
            std::fclose(fp);
        }
        if(rows_.empty()) return;
        fp=nullptr;
        if(vr::audit::storage::reserve(sizeof(Row)*rows_.size()) &&
           !fopen_s(&fp,GW2VR_AUDIT_DIR "groups.bin","ab") && fp) {
            total_+=std::fwrite(rows_.data(),sizeof(Row),rows_.size(),fp);
            std::fclose(fp);
        }
    }
};
} // namespace vr::scenery
#endif
