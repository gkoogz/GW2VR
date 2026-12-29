#pragma once
#include <algorithm>
#include <array>
#include <bitset>

namespace vr {
// Occupied blocks in native HUD pixels. Each bit contains sixteen
// neighbouring 4x4 extraction cells across and eight vertically.
// Never derive these from the (much stricter) clickable-area mask.
class HudTiles {
    static constexpr unsigned blockX=64,blockY=32,maxSide=8192;
    using Row=std::bitset<maxSide/blockX>;
    std::array<Row,maxSide/blockY> blocks_{};
public:
    bool operator==(const HudTiles& other) const noexcept {return blocks_==other.blocks_;}
    void mark(unsigned cellX,unsigned cellY) noexcept {
        if(cellX<maxSide/4 && cellY<maxSide/4)
            blocks_[cellY/(blockY/4)][cellX/(blockX/4)]=true;
    }
    // Keep the original triangle seams. Expand enough for every
    // bilinear tap, then round outward to the original longitude grid.
    template<unsigned columns,class Emit>
    void runs(unsigned width,unsigned top,unsigned bottom,Emit&& emit) const {
        if(!width || bottom<=top)return;
        if(width>maxSide || bottom>maxSide){emit(0u,columns);return;}
        Row occupied;
        const unsigned y0=(top?top-1:0)/blockY,y1=std::min(maxSide-1,bottom)/blockY;
        for(unsigned y=y0;y<=y1;y++)occupied|=blocks_[y];
        if(occupied.none())return;
        const unsigned total=(width+blockX-1)/blockX;
        unsigned start=0,end=0;
        for(unsigned i=0;i<total;) {
            if(!occupied[i]){++i;continue;}
            const unsigned x=i*blockX;
            do {++i;}while(i<total && occupied[i]);
            const unsigned a=(x?x-1:0)*columns/width;
            const unsigned b=(std::min(width,i*blockX+1)*columns+width-1)/width;
            if(!end || a>end) {
                if(end)emit(start,end);
                start=a;
            }
            end=b;
        }
        if(end)emit(start,end);
    }
};
} // namespace vr
