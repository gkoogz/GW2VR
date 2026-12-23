#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace vr {
// The source camera observes a subset of a 3 x 2 atlas of cube faces.
// A tile can be skipped only if no ray in it can be observed now AND
// it never held history or we have already processed its last expiry.
// The eye cameras are deliberately absent from these decisions.
class SkyTiles {
public:
    static constexpr unsigned edge=1024, block=32, side=edge/block;
    static constexpr unsigned capacity=6*side*side;
    static constexpr unsigned expiryTicks=120; // 100 ms, same as paintSky
    static constexpr uint32_t historyBit=0x80000000u;
    using Commands=std::array<uint32_t,capacity>;
private:
    // One past the absolute tick. Keep zero as the pristine marker.
    std::array<uint64_t,capacity> last_{};
    Commands commands_{};
    unsigned count_{};
    struct Plane { float normal[3]; };
public:
    const Commands& commands() const noexcept {return commands_;}
    unsigned count() const noexcept {return count_;}
    void clear() noexcept {last_.fill(0);count_=0;}

    // On each face an unnormalized ray is affine in u,v. A side of
    // the pinhole frustum is a half-space in the same coordinates.
    // At a tile centre add the maximum excursion on both tangent axes.
    // Reject only if a single plane excludes the whole tile. This also
    // covers a sliver touching two edges or lying between the corners.
    void plan(const float* x,const float* y,const float* z,const float* lens,
              uint64_t capturedMs) noexcept {
        const auto tick=capturedMs/100+1;
        Plane planes[4]{};
        for(unsigned i=0;i<3;++i) {
            planes[0].normal[i]=z[i]*lens[0]+x[i];
            planes[1].normal[i]=z[i]*lens[0]-x[i];
            planes[2].normal[i]=z[i]*lens[1]+y[i];
            planes[3].normal[i]=z[i]*lens[1]-y[i];
        }
        count_=0;
        constexpr float step=2.f/side;
        for(unsigned face=0;face<6;++face) {
            const unsigned axis=face/2,u=axis==0?1:0,v=axis==2?1:2;
            float base[4],dx[4],dy[4];
            for(unsigned k=0;k<4;++k) {
                const auto* n=planes[k].normal;
                dx[k]=n[u]*step;
                dy[k]=n[v]*step;
                // Expand beyond the analytical boundary to include
                // rounding of both the dot products and the lens test.
                const float guard=.00002f*(1.f+std::abs(lens[k/2]));
                base[k]=(face%2?-n[axis]:n[axis])-n[u]-n[v]+
                    std::max(dx[k],0.f)+std::max(dy[k],0.f)+guard;
            }
            for(unsigned j=0;j<side;++j) {
                float row[4];
                for(unsigned k=0;k<4;++k) row[k]=base[k]+dy[k]*j;
                for(unsigned i=0;i<side;++i) {
                    const bool outside=row[0]+dx[0]*i<0 || row[1]+dx[1]*i<0 ||
                                       row[2]+dx[2]*i<0 || row[3]+dx[3]*i<0;
                    auto& seen=last_[(face*side+j)*side+i];
                    if(outside && !seen)continue;
                    const auto px=axis*edge+i*block,py=(face%2)*edge+j*block;
                    commands_[count_++]=px|(py<<16)|(outside?historyBit:0u);
                    if(!outside) seen=tick;
                    else if(tick>=seen && tick-seen>=expiryTicks)
                        seen=0; // Include the final clearing pass.
                }
            }
        }
    }
};
static_assert(sizeof(SkyTiles::Commands)==1536*16);
}
