#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <emmintrin.h>

namespace vr::pose_constants {
// The pose buffer includes ordinary floats and opaque shader words. A word
// outside the animation range in either sample always takes the newest bits.
// Preserve the original 64-byte equality boundary, including signed zero.
// Input rows need no alignment and the output can replace the older sample.
inline void interpolate(uint8_t* out,const uint8_t* a,const uint8_t* b,size_t bytes,float t) noexcept {
    const auto weight=_mm_set1_ps(t);
    const auto numeric=[](__m128 v) {
        const auto x=_mm_andnot_ps(_mm_set1_ps(-0.f),v);
        return _mm_and_ps(_mm_cmplt_ps(x,_mm_set1_ps(1.e9f)),
                          _mm_or_ps(_mm_cmpeq_ps(x,_mm_setzero_ps()),_mm_cmpgt_ps(x,_mm_set1_ps(1.e-20f))));
    };
    const auto lanes=[&](size_t i) {
        const auto x=_mm_castsi128_ps(_mm_loadu_si128(reinterpret_cast<const __m128i*>(a+i)));
        const auto y=_mm_castsi128_ps(_mm_loadu_si128(reinterpret_cast<const __m128i*>(b+i)));
        const auto mask=_mm_and_ps(numeric(x),numeric(y));
        // Keep flags and non-finite payloads out of the arithmetic.
        const auto left=_mm_and_ps(x,mask),right=_mm_and_ps(y,mask);
        const auto value=_mm_add_ps(left,_mm_mul_ps(_mm_sub_ps(right,left),weight));
        const auto bits=_mm_or_ps(_mm_and_ps(mask,value),_mm_andnot_ps(mask,y));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(out+i),_mm_castps_si128(bits));
    };
    size_t i=0;
    for(;bytes-i>=64;i+=64) {
        if(!std::memcmp(a+i,b+i,64)) {
            if(out!=b)std::memcpy(out+i,b+i,64);
            continue;
        }
        lanes(i);lanes(i+16);lanes(i+32);lanes(i+48);
    }
    if(i==bytes)return;
    if(!std::memcmp(a+i,b+i,bytes-i)) {
        if(out!=b)std::memcpy(out+i,b+i,bytes-i);
        return;
    }
    for(;bytes-i>=16;i+=16)lanes(i);
    for(;bytes-i>=4;i+=4) {
        float x,y;
        std::memcpy(&x,a+i,4);std::memcpy(&y,b+i,4);
        const float p=std::abs(x),q=std::abs(y);
        if((p==0 || p>1.e-20f) && (q==0 || q>1.e-20f) && p<1.e9f && q<1.e9f) {
            const float value=x+(y-x)*t;
            std::memcpy(out+i,&value,4);
        } else if(out!=b)std::memcpy(out+i,b+i,4);
    }
    if(i<bytes && out!=b)std::memcpy(out+i,b+i,bytes-i);
}
} // namespace vr::pose_constants
