#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vr {
// These limits apply to the eye targets. The desktop source has a separate
// 24-bit address budget in the repair shaders and never inherits this cap.
inline constexpr unsigned maxEyeSide = 8192;
inline constexpr unsigned minCustomSide = 256;
inline constexpr int minEyeStep = 10, maxEyeStep = 40, eyeStepPercent = 5;

struct EyeExtent {
    unsigned width{}, height{};
    bool valid() const { return width && height; }
    bool operator==(const EyeExtent& b) const { return width==b.width && height==b.height; }
    bool operator!=(const EyeExtent& b) const { return !(*this==b); }
};
struct EyeSizePair {
    EyeExtent eye[2]{};
    bool limited{};
    bool sameSize(const EyeSizePair& b) const { return eye[0]==b.eye[0] && eye[1]==b.eye[1]; }
};
struct EyeLimits {
    EyeExtent recommended[2]{}, maximum[2]{};
    bool known() const { return recommended[0].valid() && recommended[1].valid(); }

    // A manual side is an absolute square for both eyes. Percentage mode
    // preserves independent OpenXR recommendations on asymmetric headsets.
    EyeSizePair resolve(float scale, unsigned side = 0) const {
        EyeSizePair result{};
        if (!known()) return result;
        if (side) {
            const unsigned n=std::min({side, maxEyeSide, maximum[0].width, maximum[0].height,
                                      maximum[1].width, maximum[1].height});
            result.eye[0]=result.eye[1]={n,n};
            result.limited=n!=side;
            return result;
        }
        // Decimal settings such as 0.7f should produce 700 on a 1000px panel.
        // Keep historic truncation on the fractional remainder, e.g. 1973.4.
        const auto factor=std::isfinite(scale) ? std::clamp(scale,.42f,2.f) : .8f;
        const auto units=static_cast<unsigned>(std::lround(factor*100000.f));
        const auto scaled=[units](unsigned px) {
            return std::max(uint64_t{1},uint64_t(px)*units/100000);
        };
        for (unsigned i=0;i<2;++i) {
            const auto w=scaled(recommended[i].width),h=scaled(recommended[i].height);
            const auto x=std::min<uint64_t>({w,maximum[i].width,maxEyeSide});
            const auto y=std::min<uint64_t>({h,maximum[i].height,maxEyeSide});
            result.eye[i]={unsigned(x),unsigned(y)};
            result.limited |= x!=w || y!=h;
        }
        return result;
    }
};
}
