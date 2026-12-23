#pragma once
#include "SceneryMotion.h"
#include <array>
#include <cstring>
#include <vector>

namespace vr {
// The game can skin one piece of an actor in a vertex shader and stream
// the next piece through a rewritten vertex and index buffer. The shared
// texture and the measured player position sort work. Neither alone is
// an identity. Never extrapolate, copy from another actor or add a draw.
struct PlayerGeometry {
    static constexpr unsigned maxPieces=16;
    static constexpr unsigned maxIndices=12288;
    static constexpr unsigned maxPrefix=640u<<10;
    static constexpr unsigned maxPiece=256u<<10;
    static constexpr unsigned maxBytes=768u<<10;
    static constexpr unsigned maxInputs=48;

    // A small indexed draw can address the last vertex of a private
    // buffer. Only extend its prefix for a complete binding, within
    // both the normal inspection budget and the remaining scene space.
    // Sharing one allowance across the entire scene bounds extra copies
    // even if none of the candidates turn out to be the player.
    struct Inspection {
        static constexpr UINT limit=12u<<20;
        UINT count{},bytes{},extra{};
        constexpr bool reserve(UINT& prefix,UINT whole,size_t spare) noexcept {
            if(!prefix || count>=maxInputs || prefix>limit-bytes)return false;
            if(whole>prefix && whole<=maxPiece && whole<=limit-bytes &&
               whole-prefix<=spare && whole-prefix<=maxBytes-extra) {
                extra+=whole-prefix;
                prefix=whole;
            }
            ++count;
            bytes+=prefix;
            return true;
        }
    };

    using Point=scenery::Point;
    struct Local {
        scenery::Rigid model;
        Point scale;
        bool read(const uint8_t* data,UINT bytes,ClipSource clip,const good_render::Camera& camera,
                  const WalkAvatar& player) noexcept {
            scenery::Placement view;
            if(!player.valid || !scenery::Placement::read(data,bytes,clip,view)) return false;
            model=view.model.then(scenery::Rigid::from(camera));
            model.p=model.p-Point::read(player.position);
            scale=view.scale*(1.f/clip.unitsPerMeter);
            return true;
        }
        Point point(Point p) const noexcept {
            return model.world({p.x*scale.x,p.y*scale.y,p.z*scale.z});
        }
        // Priority can include a companion or another player standing
        // immediately next to the avatar. No motion is transferred.
        static bool nearby(Point d) noexcept {
            return d.y>=-1.f && d.y<=4.5f && d.x*d.x+d.z*d.z<=1.6f*1.6f;
        }
    };
    static bool nearBody(const Snapshot& s,ClipSource clip,const good_render::Camera& camera,
                         const WalkAvatar& player) noexcept {
        Local local;
        if(!s.animationSlot || s.transientGeometry || s.cb.size()>65536 ||
           !local.read(s.cb.data(),UINT(s.cb.size()),clip,camera,player)) return false;
        const auto n=std::min<size_t>(s.cb.size()/16,64);
        for(size_t i=0;i+3<=n;++i) {
            scenery::RigidBlock b;
            if(b.read(s.cb.data()+16*i) && Local::nearby(local.point(b.translation()))) return true;
        }
        return false;
    }
    static unsigned position(const Snapshot& s) noexcept {
        if(s.stride<12 || s.stride>256 || s.stride%4) return UINT_MAX;
        for(const auto& a:s.layout)
            if(!a.slot && !_stricmp(a.semantic.c_str(),"POSITION") &&
               (a.format==DXGI_FORMAT_R32G32B32_FLOAT || a.format==DXGI_FORMAT_R32G32B32A32_FLOAT) &&
               a.offset<=s.stride-12 && !(a.offset%4)) return a.offset;
        return UINT_MAX;
    }
    // Views exist only between mapping and releasing the scene's original
    // staging page. A packet stores private copies of the exact ranges.
    struct Input {
        unsigned slot{};
        const uint8_t* indices{};
        const uint8_t* vertices{};
        UINT indexBytes{},indexSize{},available{};
    };
    struct Inputs {
        std::array<Input,maxInputs> items{};
        unsigned count{};
        void add(Input input) noexcept {
            if(input.slot && input.indices && input.vertices && count<items.size()) items[count++]=input;
        }
        const Input* find(unsigned slot) const noexcept {
            for(unsigned i=0;i<count;++i) if(items[i].slot==slot) return &items[i];
            return nullptr;
        }
    };
    struct Piece {
        unsigned slot{},stride{},offset{},vertexBytes{};
        std::vector<uint8_t> indices;
        Point center{};
        bool layout(const Snapshot& draw,const Input& input) {
            const unsigned size=input.indexSize;
            if(!input.slot || !input.indices || !input.vertices || (size!=2 && size!=4) ||
               !input.indexBytes || input.indexBytes%(3*size) || input.indexBytes>maxIndices*size ||
               !draw.stride || draw.animationSlot!=input.slot || (offset=position(draw))==UINT_MAX) return false;
            unsigned low=UINT_MAX,high=0;
            for(unsigned i=0;i<input.indexBytes;i+=size) {
                uint32_t v=0;
                std::memcpy(&v,input.indices+i,size);
                low=std::min(low,v);
                high=std::max(high,v);
            }
            // Zero-based lists keep the same starting vertex on every
            // update. Gaps, shifts and rebasing stay on the scene path.
            if(low || high>=std::min(input.available,maxPiece)/draw.stride) return false;
            vertexBytes=(high+1)*draw.stride;
            stride=draw.stride;slot=input.slot;
            indices.assign(input.indices,input.indices+input.indexBytes);
            return true;
        }
        bool locate(const uint8_t* cb,UINT cbBytes,const uint8_t* vb,UINT size,ClipSource clip,
                    const good_render::Camera& camera,const WalkAvatar& player,Point& location) const noexcept {
            Local local;
            if(!vb || !stride || offset+12>stride || !vertexBytes || size<vertexBytes ||
               !local.read(cb,cbBytes,clip,camera,player)) return false;
            Point lo{10,10,10},hi{-10,-10,-10};
            for(unsigned at=offset;at+12<=vertexBytes;at+=stride) {
                float p[3];std::memcpy(p,vb+at,12);
                const auto d=local.point(Point::read(p));
                if(!(d.y>=-1.25f && d.y<=5.f && d.x*d.x+d.z*d.z<=9.f)) return false;
                lo={std::min(lo.x,d.x),std::min(lo.y,d.y),std::min(lo.z,d.z)};
                hi={std::max(hi.x,d.x),std::max(hi.y,d.y),std::max(hi.z,d.z)};
            }
            location=(lo+hi)*.5f;
            return Local::nearby(location) && (hi-lo).norm2()>.000001f;
        }
        bool same(const Piece& other) const noexcept {
            return stride==other.stride && offset==other.offset && vertexBytes==other.vertexBytes &&
                   indices==other.indices && scenery::nearPoint(center,other.center,1.f);
        }
        bool matches(const uint8_t* cb,UINT cbBytes,const uint8_t* ix,UINT ibBytes,const uint8_t* vb,
                     UINT size,ClipSource clip,const good_render::Camera& camera,const WalkAvatar& player) const noexcept {
            Point fresh;
            return ix && ibBytes==indices.size() && !std::memcmp(ix,indices.data(),ibBytes) &&
                   locate(cb,cbBytes,vb,size,clip,camera,player,fresh) && scenery::nearPoint(center,fresh,1.f);
        }
    };
};
} // namespace vr
