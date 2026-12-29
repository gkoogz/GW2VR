#pragma once
#include "LampInsert.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include <xmmintrin.h>

namespace vr::audit {
// Offline experiment for LitStereo::loadTrueLight. Only cell membership
// depends on these four floats. The caller always updates lighting constants,
// lamp records and patterns independently. No reordering of shader bits.
class LampGrid {
public:
    using Mask=std::array<uint32_t,4>;
    static constexpr unsigned cells=32*32*16, limit=128;
    enum class Mode { Rebuild, Whole, Slots };
private:
    struct Sphere {float position[3],reach;};
    static_assert(sizeof(Sphere)==16 && sizeof(Mask)==16);
    std::vector<Mask> masks_;
    Sphere old_[limit]{};
    float origins_[2][4]{};
    unsigned count_{},mode_{};
    bool valid_{};

public:
    void prepare() {reset();masks_.resize(2*cells);}
    void reset() noexcept {valid_=false;}
    const Mask* data() const noexcept {return masks_.data();}

    // Return -1 on rejected input, otherwise a bit per grid requiring
    // upload. CPU history and destination must have one owner. Invalidate
    // on any change of destination or uncertain upload before next use.
    template<Mode method=Mode::Slots,class Lamps>
    int update(const float* camera,const Lamps& lamps,float (&grid)[2][4]) noexcept {
        const bool previous=valid_;
        reset();
        if(!camera || masks_.size()!=2*cells || lamps.size()>limit)return -1;
        for(int i=0;i<3;++i)if(!std::isfinite(camera[i]))return -1;
        for(int g=0;g<2;++g) {
            const float size=g?640.f:160.f,half[]{16*size,16*size,8*size};
            for(int i=0;i<3;++i) {
                grid[g][i]=std::floor(camera[i]/size)*size-half[i];
                if(!std::isfinite(grid[g][i]))return -1;
            }
            grid[g][3]=size;
        }
        // Rounding control, denormals-are-zero and flush-to-zero are
        // inputs to the arithmetic. Ignore the sticky exception flags.
        const unsigned mode=_mm_getcsr()&0xe040u;
        const bool compatible=previous && mode==mode_;
        const auto n=static_cast<unsigned>(lamps.size());
        Sphere next[limit];
        Mask keep{};
        unsigned retained=0;
        for(unsigned i=0;i<n;++i) {
            const auto& p=lamps[i];
            if(!(p.reach>0 && p.reach<1e5f))return -1;
            next[i].reach=p.reach;
            for(int j=0;j<3;++j) {
                if(!(std::abs(p.position[j])<1e6f))return -1;
                next[i].position[j]=p.position[j];
            }
            if constexpr(method!=Mode::Rebuild) {
                if(compatible && i<count_ && !std::memcmp(&next[i],&old_[i],sizeof(Sphere))) {
                    keep[i>>5]|=1u<<(i&31);
                    ++retained;
                }
            }
        }
        int changed=0;
        for(int g=0;g<2;++g) {
            bool same=false;
            if constexpr(method!=Mode::Rebuild) {
                same=compatible && !std::memcmp(grid[g],origins_[g],sizeof grid[g]);
                if(same && retained==n && count_==n)continue;
            }
            changed|=1<<g;
            auto* dest=masks_.data()+g*cells;
            if constexpr(method==Mode::Slots) {
                if(same && retained) {
                    for(unsigned j=0;j<cells;++j)for(unsigned w=0;w<4;++w)dest[j][w]&=keep[w];
                    for(unsigned i=0;i<n;++i)if(!(keep[i>>5]&(1u<<(i&31))))insertLamp(dest,grid[g],lamps[i],i);
                    continue;
                }
            }
            std::memset(dest,0,cells*sizeof(Mask));
            for(unsigned i=0;i<n;++i)insertLamp(dest,grid[g],lamps[i],i);
        }
        if constexpr(method!=Mode::Rebuild) {
            if(changed) {
                std::memcpy(old_,next,n*sizeof(Sphere));
                std::memcpy(origins_,grid,sizeof grid);
                count_=n;mode_=mode;
            }
            valid_=true;
        }
        return changed;
    }
};
} // namespace vr::audit
