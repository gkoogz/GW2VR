#pragma once
#include <algorithm>
#include <cstdint>
#include <limits>
#include <vector>

namespace vr {
// Normalize only the captured, private copy. The same triangle stream goes
// to calibration, source coverage and both eyes. Vertex programs that use
// generated vertex/instance IDs are excluded upstream by classifyVertex.
struct DrawShape {
    bool direct{},strip{};
    uint32_t shift{};  // -BaseVertexLocation when negative, validated per index
    constexpr bool valid(uint32_t n) const noexcept {
        return n>=3 && n<=192000 && (strip || n%3==0) && !(direct && shift);
    }
    constexpr uint64_t elements(uint32_t n,uint32_t copies) const noexcept {
        return valid(n) ? uint64_t(strip?3*(n-2):n)*std::max(1u,copies) : UINT64_MAX;
    }
    // A normal list uses GeometryPages' vectorized bounds scan. Expand
    // direct lists and strips here, rejecting incomplete or out-of-range
    // inputs. Preserve winding, the leading flat-shaded vertex and order.
    template<class T>
    bool normalize(const T* ib,uint32_t n,uint32_t limit,std::vector<uint32_t>& out,
                   uint32_t& low,uint32_t& high) const {
        low=UINT32_MAX; high=0; out.clear();
        if(!valid(n) || (!direct && !ib) || limit<3) return false;
        out.reserve(size_t(elements(n,1)));
        uint32_t a=0,b=0,stripLength=0;
        for(uint32_t i=0;i<n;++i) {
            uint32_t c=direct?i:ib[i];
            if(strip && !direct && c==std::numeric_limits<T>::max()) {stripLength=0;continue;}
            if(c<shift || c-shift>=limit) {out.clear();return false;}
            c-=shift;
            low=std::min(low,c);high=std::max(high,c);
            if(!strip) out.push_back(c);
            else {
                if(stripLength>=2 && a!=b && b!=c && a!=c) {
                    out.push_back(a);
                    out.push_back(stripLength%2?c:b);
                    out.push_back(stripLength%2?b:c);
                }
                // Degenerate triangles still change winding for the next one.
                a=b;b=c;++stripLength;
            }
        }
        return !out.empty() && low<high;
    }
};
} // namespace vr
