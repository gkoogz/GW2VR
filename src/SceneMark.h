#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace vr {
// GW2 keeps a mark in the alpha of its scene picture: where the fraction of
// alpha*127.81 is above a half, an effect laid on the scene leaves the pixel
// out. An eye picture has alpha 1 everywhere, and the fraction of 127.81 is
// .81: every pixel of such an effect was thrown away in the eyes. That is
// how the rim of the combo fields was lost. In the add-on's own copy of the
// program the factor becomes 0, so that no pixel carries the mark.
struct SceneMark {
    static constexpr uint32_t literal=0x00004001u; // one 32-bit value in the instruction

    static uint32_t word(const uint8_t* p) noexcept {uint32_t v;std::memcpy(&v,p,4);return v;}
    static void put(uint8_t* p,uint32_t v) noexcept {std::memcpy(p,&v,4);}

    // The digest in bytes 4 to 19 of a compiled program: MD5 over everything
    // behind it, with the length placed differently at the end.
    static std::array<uint32_t,4> digest(const uint8_t* data,size_t size) noexcept {
        std::array<uint32_t,4> h{0x67452301u,0xefcdab89u,0x98badcfeu,0x10325476u};
        const auto block=[&](const uint8_t* p) {
            static constexpr uint8_t turn[4][4]{{7,12,17,22},{5,9,14,20},{4,11,16,23},{6,10,15,21}};
            static const auto table=[] {
                std::array<uint32_t,64> t{};
                for(int i=0;i<64;++i)t[i]=uint32_t(std::floor(std::abs(std::sin(double(i+1)))*4294967296.));
                return t;
            }();
            auto [a,b,c,d]=h;
            for(int i=0;i<64;++i) {
                uint32_t f;int g;
                switch(i/16) {
                case 0:f=(b&c)|(~b&d);g=i;break;
                case 1:f=(d&b)|(~d&c);g=(5*i+1)&15;break;
                case 2:f=b^c^d;g=(3*i+5)&15;break;
                default:f=c^(b|~d);g=(7*i)&15;break;
                }
                const uint32_t x=a+f+table[i]+word(p+4*g);
                const int r=turn[i/16][i&3];
                a=d;d=c;c=b;b+=(x<<r)|(x>>(32-r));
            }
            h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;
        };
        const size_t whole=size/64*64,rest=size-whole;
        for(size_t i=0;i<whole;i+=64)block(data+i);
        uint8_t last[64]{};
        const uint32_t bits=uint32_t(size*8),ends=(bits>>2)|1u;
        if(rest>=56) {
            std::memcpy(last,data+whole,rest);last[rest]=0x80;
            block(last);
            std::memset(last,0,sizeof last);
            put(last,bits);
        } else {
            put(last,bits);
            std::memcpy(last+4,data+whole,rest);last[4+rest]=0x80;
        }
        put(last+60,ends);
        block(last);
        return h;
    }
    static bool sound(const std::vector<uint8_t>& code) noexcept {
        if(code.size()<32 || std::memcmp(code.data(),"DXBC",4))return false;
        const auto h=digest(code.data()+20,code.size()-20);
        return !std::memcmp(h.data(),code.data()+4,16);
    }
    // True where the program tested the mark and no longer does. Anything
    // unexpected leaves it as it was.
    static bool ignore(std::vector<uint8_t>& code) {
        if(!sound(code))return false;
        const uint32_t chunks=word(code.data()+28);
        unsigned found=0;
        auto changed=code;
        for(uint32_t i=0;i<chunks && 32+4*size_t(i)+4<=code.size();++i) {
            const size_t at=word(code.data()+32+4*size_t(i));
            if(at+8>code.size() || (std::memcmp(code.data()+at,"SHEX",4) && std::memcmp(code.data()+at,"SHDR",4)))continue;
            const size_t end=at+8+word(code.data()+at+4);
            if(end>code.size())return false;
            for(size_t p=at+16;p+8<=end;p+=4) {
                float value;
                std::memcpy(&value,code.data()+p+4,4);
                if(word(code.data()+p)!=literal || !(std::abs(value-127.811859f)<.0001f))continue;
                put(changed.data()+p+4,0);
                ++found;p+=4;
            }
        }
        if(found!=1)return false; // one test per program is all that was seen
        const auto h=digest(changed.data()+20,changed.size()-20);
        std::memcpy(changed.data()+4,h.data(),16);
        code=std::move(changed);
        return true;
    }
};
} // namespace vr
