#pragma once
#include "Snapshot.h"
#include "CaptureProjection.h"
#include "SurfaceMesh.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vr {
// Reuse the initial depth fit only while the original VS object and source
// camera settings still match. No frame, geometry or depth image is retained.
class CalibrationCache {
    // The same program can be bound with different input declarations and
    // constant ranges. Retain only their descriptions, never the data.
    struct Shape {
        UINT stride{},instanceStride{};
        size_t constantBytes{};
        std::vector<Attribute> layout;
        bool matches(const Snapshot& d,size_t bytes) const {
            if(d.stride!=stride || d.instanceStride!=instanceStride ||
               bytes!=constantBytes || d.layout.size()!=layout.size()) return false;
            for(size_t i=0;i<layout.size();++i) {
                const auto& a=layout[i];
                const auto& b=d.layout[i];
                if(a.format!=b.format || a.offset!=b.offset || a.index!=b.index || a.semantic!=b.semantic ||
                   a.slot!=b.slot || a.step!=b.step)
                    return false;
            }
            return true;
        }
    };
    struct Entry {
        ClipSource source{};
        UINT width{}, height{}, count{};
        float farZ{};
        bool conflict{};
        std::vector<Shape> shapes;
        bool knownShape(const Snapshot& d,size_t bytes) const {
            return std::any_of(shapes.begin(),shapes.end(),[&](const auto& shape){return shape.matches(d,bytes);});
        }
        bool knownShape(const Snapshot& d) const {return knownShape(d,d.cb.size());}
    };
    std::unordered_map<std::shared_ptr<Program>, Entry> entries_;

    static bool sameLens(Lens a,Lens b) {return CaptureProjection::sameLens(a,b);}
    static bool matches(const Calibration& c, const Entry& e) {
        return CaptureProjection{c.width,c.height,c.lens,c.zFar}.matches(
            {e.width,e.height,e.source.lens,e.farZ});
    }
    static bool sameProjection(const ClipSource& s, const ClipSource& original) {
        return CaptureProjection::close(s.unitsPerMeter,original.unitsPerMeter,.001f) &&
               std::abs(s.zScale-original.zScale)<=.000001f && CaptureProjection::close(s.zBias,original.zBias,.005f);
    }
public:
    // The recorder and the depth-fit cache must accept the same population
    // of vertex programs across graphics preset changes.
    static constexpr size_t programCapacity=8192;
    // Instance count may vary between frames. A valid declaration always
    // addresses the full set of rebased, densely packed instance records.
    static bool validStreams(const Snapshot& d) {
        if(d.vs && d.vs->vertex.active() &&
           (!d.vs->vertex.valid() || !d.vertexSample || !d.vertexSample->map || !d.vertexSample->map->valid()))
            return false;
        bool vertex=false,instance=false;
        for(const auto& a:d.layout) {
            if(a.slot>1 || a.step!=a.slot) return false;
            const auto stride=a.slot ? d.instanceStride : d.stride;
            if(a.offset!=D3D11_APPEND_ALIGNED_ELEMENT && a.offset>=stride) return false;
            if(a.slot) instance=true;
            else vertex=true;
        }
        if(!vertex || !d.instanceCount) return false;
        if(!instance) return d.instances.empty() && !d.instanceStride && d.instanceCount==1;
        return d.instanceStride && d.instanceStride<=256 && d.instances.size()<=8*1024*1024 &&
               d.instances.size()==size_t(d.instanceCount)*d.instanceStride;
    }

    bool knows(const std::shared_ptr<Program>& vs) const {
        return vs && entries_.find(vs)!=entries_.end();
    }
    bool knownBinding(const Snapshot& d,size_t constantBytes) const {
        const auto it=entries_.find(d.vs);
        return it!=entries_.end() && it->second.knownShape(d,constantBytes);
    }

    std::size_t learn(const std::vector<Snapshot>& draws,const SurfaceMesh& mesh,ClipSource reference={}) {
        const auto programs=collect(draws,mesh,3);
        setReference(reference);
        return programs;
    }
    // Called on a private, bounded batch with the original capture size
    // and a reduced depth grid. All samples must share one camera.
    size_t survey(std::vector<Snapshot>& draws,UINT width,UINT height);
    bool hasReference() const {return reference_.valid();}
    ClipSource reference() const noexcept {return reference_;}

private:
    // Frozen when a full capture establishes a common camera with at
    // least three independent depth-supported fits. Small surveys never
    // vote on this projection, even after their layouts have been learned.
    ClipSource reference_{};
    CaptureProjection original_{};
    void setReference(const ClipSource& reference) {
        reference_={};
        original_={};
        if(entries_.empty() || !reference.valid()) return;
        const auto& first=entries_.begin()->second;
        const CaptureProjection original{first.width,first.height,reference.lens,first.farZ};
        size_t count=0;
        for(const auto& [program,e]:entries_) {
            if(!original.matches({e.width,e.height,e.source.lens,e.farZ})) return;
            if(sameProjection(reference,e.source)) count+=e.count;
        }
        if(count>=3) {reference_=reference;original_=original;}
    }

    std::size_t collect(const std::vector<Snapshot>& draws,const SurfaceMesh& mesh,size_t minimum) {
        entries_.clear();
        std::vector<bool> seen(draws.size());
        for (const auto& part : mesh.parts) {
            if (part.draw>=draws.size()) continue;
            const auto& d = draws[part.draw];
            if (!d.vs || !validStreams(d)) continue;
            auto& e = entries_[d.vs];
            const auto& s = part.source;
            const auto& c = d.camera;
            if (!c || !c->width || !c->height || !(c->zFar>0) || !std::isfinite(c->zFar) ||
                !s.valid() || !sameLens(c->lens,s.lens)) e.conflict=true;
            if (e.conflict) continue;
            if (!e.count) e={s,c->width,c->height,0,c->zFar,false,{}};
            if (!matches(*c,e) || !sameProjection(s,e.source))
                e.conflict=true;
            if(!e.knownShape(d)) e.shapes.push_back({d.stride,d.instanceStride,d.cb.size(),d.layout});
            if (!seen[part.draw]) ++e.count;
            seen[part.draw]=true;
        }
        std::size_t validated=0;
        for (auto it=entries_.begin(); it!=entries_.end();) {
            if (it->second.conflict) it=entries_.erase(it);
            else { validated+=it->second.count; ++it; }
        }
        if (validated<minimum) entries_.clear();
        return entries_.size();
    }

public:
    // A new depth fit must stand on its own. Existing shapes and projection
    // coefficients stay fixed, even across many nearly identical fits.
    std::size_t extend(const std::vector<Snapshot>& draws, const SurfaceMesh& mesh) {
        return merge(draws,mesh,3);
    }

private:
    std::size_t merge(const std::vector<Snapshot>& draws,const SurfaceMesh& mesh,size_t minimum) {
        constexpr size_t maxPrograms=programCapacity, maxShapes=programCapacity*2;
        CalibrationCache fit;
        if(entries_.empty() || !fit.collect(draws,mesh,minimum)) return 0;
        auto merged=entries_;
        size_t total=0, added=0;
        for(const auto& item:entries_) total+=item.second.shapes.size();
        const Calibration* checked=nullptr;
        for(const auto& part:mesh.parts) {
            if(part.draw>=draws.size()) continue;
            const auto& d=draws[part.draw];
            const auto it=fit.entries_.find(d.vs);
            if(it==fit.entries_.end() || !validStreams(d)) continue;
            // A capture normally shares one camera. Check every distinct
            // camera against the primary fits before committing any changes.
            if(checked!=d.camera.get()) {
                if(!d.camera) return 0;
                for(const auto& item:entries_)
                    if(!matches(*d.camera,item.second)) return 0;
                checked=d.camera.get();
            }
            auto& target=merged[d.vs];
            if(!target.count) {
                target=it->second;
                added+=target.shapes.size();
            } else {
                if(!sameProjection(part.source,target.source) ||
                   !sameLens(part.source.lens,target.source.lens)) return 0;
                if(!target.knownShape(d)) {
                    target.shapes.push_back({d.stride,d.instanceStride,d.cb.size(),d.layout});
                    ++added;
                }
            }
            if(merged.size()>maxPrograms || total+added>maxShapes) return 0;
        }
        if(added) entries_.swap(merged);
        return added;
    }

public:
    // Fallback for a camera that lacks a common projection. Admit only
    // independent depth fits consistent with an earlier calibrated source.
    std::size_t admitProbe(const std::vector<Snapshot>& draws, SurfaceMesh& mesh) {
        auto& parts=mesh.parts;
        parts.erase(std::remove_if(parts.begin(),parts.end(),[&](const auto& part) {
            if(part.draw>=draws.size()) return true;
            const auto& d=draws[part.draw];
            return d.overlay!=OverlayBlend::None || !d.camera ||
                   std::none_of(entries_.begin(),entries_.end(),[&](const auto& item) {
                       return matches(*d.camera,item.second) && sameProjection(part.source,item.second.source);
                   });
        }),parts.end());
        return extend(draws,mesh);
    }

    std::size_t apply(const std::vector<Snapshot>& draws, SurfaceMesh& mesh,unsigned* unfamiliar=nullptr,
                      unsigned* changedLens=nullptr) const {
        mesh={};
        if(changedLens) *changedLens=0;
        if(unfamiliar) *unfamiliar=0;
        for (std::size_t i=0; i<draws.size(); ++i) {
            const auto& d=draws[i];
            if (!d.material || !d.camera || !d.vs || !validStreams(d)) continue;
            const auto it=entries_.find(d.vs);
            if(it==entries_.end()) continue;
            if(!matches(*d.camera,it->second)) {
                if(changedLens && it->second.knownShape(d)) ++*changedLens;
                continue;
            }
            if(it->second.knownShape(d)) mesh.parts.push_back({unsigned(i),it->second.source});
            else if(unfamiliar && d.overlay==OverlayBlend::None) ++*unfamiliar;
        }
        return mesh.parts.size();
    }
};
} // namespace vr
