#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

namespace rig {
// The compositor receives a full eye, but the world pass may shade fewer
// pixels. Match pixel centres in the full eye before applying the crop.
// Integer arithmetic keeps the first and last sample in the copied box.
struct CropAxis {
    unsigned colour{},depth{},first{},length{},begin{},size{};
    unsigned sample(unsigned local) const noexcept {
        return unsigned(((2ull*(first+local)+1)*depth)/(2ull*colour));
    }
    bool set(unsigned c,unsigned d,unsigned a,unsigned n) noexcept {
        if(!c || !d || c>16384 || d>16384 || !n || a>=c || n>c-a) return false;
        colour=c;depth=d;first=a;length=n;
        begin=sample(0);size=1+sample(n-1)-begin;
        return begin<d && size<=d-begin;
    }
};
struct DepthCrop {
    CropAxis x,y;
    // On the file worker. Preserve one actual reversed-Z value at a
    // silhouette. Filtering depth would invent a point between two objects.
    void copy(void* destination,const void* source,unsigned pitch) const {
        auto* out=static_cast<uint8_t*>(destination);
        const auto* data=static_cast<const uint8_t*>(source);
        std::vector<unsigned> columns;
        if(x.colour!=x.depth) {
            columns.resize(x.length);
            for(unsigned i=0;i<x.length;++i) columns[i]=(x.sample(i)-x.begin)*4;
        }
        for(unsigned j=0;j<y.length;++j) {
            const auto* row=data+size_t(y.sample(j)-y.begin)*pitch;
            if(columns.empty()) std::memcpy(out,row,size_t(x.length)*4);
            else for(unsigned i=0;i<x.length;++i) std::memcpy(out+i*4,row+columns[i],4);
            out+=size_t(x.length)*4;
        }
    }
};
}
