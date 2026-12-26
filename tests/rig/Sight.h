#pragma once
#include <cstdint>
#include <cstring>
#include <cstddef>

// The rig can compare a turn with the same view approached slowly. Record
// only native eye depth in this mode. On the GPU gather complete scan lines.
// On the worker sample pixel centres, with no averaging across silhouettes.
namespace rig {
struct Sight {
    static constexpr unsigned columns=224, rows=24;
    static constexpr std::size_t bytes=2u*columns*rows*sizeof(float);
    unsigned w{},h{};
    float right[11]{};
    explicit operator bool() const noexcept {return w && h;}
    static constexpr unsigned sourceY(unsigned height,unsigned i) noexcept {
        // Centres of 24 bins spanning one eighth to three quarters of the eye.
        return unsigned((uint64_t(height)*(2*rows+5*(2*i+1)))/(16*rows));
    }
    static constexpr unsigned sourceX(unsigned width,unsigned i) noexcept {
        return unsigned(uint64_t(width)*(2*i+1)/(2*columns));
    }
    void sample(void* target,const void* source,unsigned stride) const noexcept {
        auto* out=static_cast<std::uint8_t*>(target);
        const auto* in=static_cast<const std::uint8_t*>(source);
        for(unsigned row=0;row<2*rows;++row) for(unsigned x=0;x<columns;++x)
            std::memcpy(out+(row*columns+x)*4,in+std::size_t(stride)*row+sourceX(w,x)*4,4);
    }
};
} // namespace rig
