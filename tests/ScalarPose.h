#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace vr::pose_constants {
// The previous scalar loop, kept independent as a byte-level oracle.
inline void original(uint8_t* out,const uint8_t* a,const uint8_t* b,size_t bytes,float t) noexcept {
    for(size_t i=0;i<bytes;i+=64) {
        const size_t n=std::min<size_t>(64,bytes-i);
        if(!std::memcmp(a+i,b+i,n)) {std::memcpy(out+i,b+i,n);continue;}
        float x[16],y[16],z[16];
        std::memcpy(x,a+i,n);std::memcpy(y,b+i,n);
        for(size_t j=0;j<n/4;++j) {
            const float p=std::abs(x[j]),q=std::abs(y[j]);
            const bool number=(p==0 || p>1.e-20f) && (q==0 || q>1.e-20f) && p<1.e9f && q<1.e9f;
            z[j]=number ? x[j]+(y[j]-x[j])*t : y[j];
        }
        std::memcpy(out+i,z,n-n%4);
        if(n%4)std::memcpy(out+i+n-n%4,b+i+n-n%4,n%4);
    }
}
} // namespace vr::pose_constants
