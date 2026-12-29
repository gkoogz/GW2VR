#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace vr {
// One validated lamp in a 32 x 32 x 16 volume. Each squared distance
// depends on only one cell coordinate. Keep the original bounds, x/y/z
// addition order and strict sphere test, including tangencies.
template<class Shape>
inline void insertLamp(std::array<uint32_t,4>* masks,const float* grid,const Shape& lamp,unsigned l) noexcept {
    constexpr int sides[]{32,32,16};
    const float size=grid[3];
    int lo[3],hi[3];
    for(int i=0;i<3;++i) {
        lo[i]=int(std::clamp(std::floor((lamp.position[i]-lamp.reach-grid[i])/size),0.f,float(sides[i])));
        hi[i]=int(std::clamp(std::floor((lamp.position[i]+lamp.reach-grid[i])/size),-1.f,float(sides[i]-1)));
        if(hi[i]<lo[i])return;
    }
    float squared[3][32];
    for(int i=0;i<3;++i)for(int j=lo[i];j<=hi[i];++j) {
        const float a=grid[i]+j*size,d=std::max({a-lamp.position[i],lamp.position[i]-a-size,0.f});
        squared[i][j]=d*d;
    }
    const float radius2=lamp.reach*lamp.reach;
    for(int z=lo[2];z<=hi[2];++z)for(int y=lo[1];y<=hi[1];++y) {
        auto* row=masks+32*(y+32*z);
        for(int x=lo[0];x<=hi[0];++x) {
            const float away=(squared[0][x]+squared[1][y])+squared[2][z];
            if(away<radius2)row[x][l>>5]|=1u<<(l&31);
        }
    }
}
} // namespace vr
