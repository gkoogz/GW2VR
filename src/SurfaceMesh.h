#pragma once
#include <cstdint>
#include <vector>
#include "Observer.h"

namespace vr {
// The recorder, source depth pass and eye material pass must accept the
// same packet. Many small particle draws can fit in the existing byte cap.
struct SurfaceLimits {
    static constexpr unsigned draws=1024, elements=2000000, bytes=48u<<20;
    // The source stores indices once. Instancing expands GPU work but
    // does not turn every copy into another CPU index array.
    static constexpr unsigned expanded=3000000;
    static constexpr bool accepts(unsigned count,unsigned used,std::uint64_t incoming) {
        return count<draws && used<=elements && incoming<=elements-used;
    }
    static constexpr bool accepts(unsigned count,unsigned stored,unsigned invoked,
                                  uint64_t indexCount,uint64_t vertexCount) {
        return accepts(count,stored,indexCount) && invoked<=expanded && vertexCount<=expanded-invoked;
    }
};
// A transient, non-indexed triangle list, LH source-camera space in metres.
struct SurfacePoint { float x, y, z; };
struct SurfacePart { unsigned draw; ClipSource source; };
struct SurfaceMesh { std::vector<SurfacePoint> vertices; std::vector<SurfacePart> parts; };
}
