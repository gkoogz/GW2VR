#pragma once
#include "HudFrame.h"
#include <emmintrin.h>
#include <intrin.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace vr::hud {
// One summary per horizontal run of 16 extraction cells (64 HUD pixels).
// Only reject empty candidates here. Claiming an isolated name or a bar
// can still change ownership before the component scan reaches that row.
class Cells {
public:
    struct Candidates {uint16_t pigment{},loose{},card{};};
    using Selector=uint16_t Candidates::*;
private:
    unsigned stride_{},width_{};
    std::vector<Candidates> rows_;
    static __m128i load(const uint32_t* p) noexcept {
        return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
    }
    static __m128i upper(__m128i a,__m128i b) noexcept {
        return _mm_packs_epi32(_mm_srai_epi32(a,16),_mm_srai_epi32(b,16));
    }
    static __m128i flags(__m128i a,__m128i b,int mask) noexcept {
        const auto m=_mm_set1_epi16(short(mask));
        const auto z=_mm_setzero_si128();
        return _mm_packs_epi16(_mm_cmpgt_epi16(_mm_and_si128(a,m),z),
                               _mm_cmpgt_epi16(_mm_and_si128(b,m),z));
    }
    static __m128i noInk(__m128i a,__m128i b) noexcept {
        const auto z=_mm_setzero_si128(),m=_mm_set1_epi32(65535);
        return _mm_packs_epi32(_mm_cmpeq_epi32(_mm_and_si128(a,m),z),
                               _mm_cmpeq_epi32(_mm_and_si128(b,m),z));
    }
    static unsigned sum32(__m128i a) noexcept {
        a=_mm_add_epi32(a,_mm_srli_si128(a,8));
        return unsigned(_mm_cvtsi128_si32(_mm_add_epi32(a,_mm_srli_si128(a,4))));
    }
    static void extend(HudFrame& f,unsigned first,unsigned last,unsigned y) noexcept {
        f.lowerWindow=true;
        f.window.l=std::min(f.window.l,first*4);
        f.window.r=std::max(f.window.r,std::min(f.width,last*4+4));
        f.window.t=std::min(f.window.t,std::max(f.height-f.extraRows,y*4));
        f.window.b=std::max(f.window.b,std::min(f.height,y*4+4));
    }
public:
    // Returns width for end of row. Tail summary never sets padding bits.
    int next(int x,int y,Selector use) const noexcept {
        if(unsigned(x)>=width_)return int(width_);
        const auto* row=rows_.data()+size_t(y)*stride_;
        unsigned b=unsigned(x)/16;
        unsigned bits=(row[b].*use)&(0xffffu<<(x&15));
        while(!bits) {
            if(++b==stride_)return int(width_);
            bits=row[b].*use;
        }
        unsigned long lane;
        _BitScanForward(&lane,bits);
        return int(b*16+lane);
    }
    // Input validation and clearing the new layout happen in separate().
    // pitch counts 32-bit cells rather than bytes. Both grids may be padded.
    unsigned scan(HudFrame& f,const uint32_t* cells,unsigned pitch,const uint32_t* names) {
        width_=(f.width+3)/4;
        const unsigned height=(f.height+3)/4;
        stride_=(width_+15)/16;
        rows_.resize(size_t(height)*stride_);
        const auto z=_mm_setzero_si128(),one=_mm_set1_epi8(1),sixteen=_mm_set1_epi8(16);
        const auto amount=_mm_set1_epi16(31),sealed=_mm_set1_epi8(64);
        auto changed=z,compass=z,dark=z;
        unsigned tail=0;
        for(unsigned y=0;y<height;++y) {
            const auto* row=cells+size_t(y)*pitch;
            const auto* labels=names?names+size_t(y)*pitch:nullptr;
            auto* cover=f.coverage.data()+size_t(y)*width_;
            auto* out=rows_.data()+size_t(y)*stride_;
            const bool lower=f.extraRows && (y*4+4>f.height-f.extraRows);
            unsigned x=0;
            for(;x+16<=width_;x+=16) {
                const auto a=upper(load(row+x),load(row+x+4));
                const auto b=upper(load(row+x+8),load(row+x+12));
                const auto n=_mm_packs_epi16(_mm_and_si128(a,amount),_mm_and_si128(b,amount));
                const auto map=_mm_cmpgt_epi8(n,sixteen);
                const auto panel=flags(a,b,0x4000);
                const auto count=_mm_min_epu8(n,sixteen);
                const auto hit=_mm_and_si128(_mm_or_si128(map,panel),sealed);
                _mm_storeu_si128(reinterpret_cast<__m128i*>(cover+x),_mm_or_si128(count,hit));
                changed=_mm_add_epi32(changed,_mm_sad_epu8(count,z));
                compass=_mm_add_epi32(compass,_mm_sad_epu8(_mm_and_si128(map,one),z));
                const auto darkMap=_mm_cmpeq_epi8(n,_mm_set1_epi8(18));
                dark=_mm_add_epi32(dark,_mm_sad_epu8(_mm_and_si128(darkMap,one),z));
                if(lower) {
                    const auto bits=unsigned(_mm_movemask_epi8(_mm_andnot_si128(map,panel)));
                    if(bits) {
                        unsigned long first,last;
                        _BitScanForward(&first,bits);_BitScanReverse(&last,bits);
                        extend(f,x+first,x+last,y);
                    }
                }
                Candidates group{};
                group.pigment=uint16_t(_mm_movemask_epi8(_mm_andnot_si128(panel,flags(a,b,0x3e0))));
                group.card=uint16_t(_mm_movemask_epi8(_mm_andnot_si128(map,_mm_cmpgt_epi8(n,one))));
                if(labels) {
                    const auto u=load(labels+x),v=load(labels+x+4),p=load(labels+x+8),q=load(labels+x+12);
                    if(f.namePass)
                        group.loose=uint16_t(~_mm_movemask_epi8(_mm_packs_epi16(noInk(u,v),noInk(p,q))));
                    if(f.sparse) {
                        const auto lo=upper(u,v),hi=upper(p,q);
                        if(_mm_movemask_epi8(_mm_or_si128(map,flags(lo,hi,31))))f.artwork.mark(x,y);
                        if(_mm_movemask_epi8(_mm_andnot_si128(map,flags(lo,hi,0x3e0))))f.windows.mark(x,y);
                    }
                }
                out[x/16]=group;
            }
            if(x==width_)continue;
            auto& group=out[x/16];
            group={};
            for(;x<width_;++x) {
                const unsigned n=(row[x]>>16)&31u;
                const bool map=n>16,panel=(row[x]&(1u<<30))!=0;
                const uint16_t bit=uint16_t(1u<<(x&15));
                if(!panel && ((row[x]>>21)&31u))group.pigment|=bit;
                if(n>=2 && !map)group.card|=bit;
                if(labels && f.namePass && (labels[x]&65535))group.loose|=bit;
                if(f.sparse) {
                    if(map || ((labels[x]>>16)&31u))f.artwork.mark(x,y);
                    if(!map && ((labels[x]>>21)&31u))f.windows.mark(x,y);
                }
                f.compassTiles+=map;f.darkTiles+=n==18;
                tail+=std::min(n,16u);
                if(lower && !map && panel)extend(f,x,x,y);
                cover[x]=uint8_t(std::min(n,16u)|((map || panel)?0x40:0));
            }
        }
        f.compassTiles+=sum32(compass);f.darkTiles+=sum32(dark);
        return tail+sum32(changed);
    }
};
} // namespace vr::hud
