#pragma once
#include <cstdint>

namespace vr {
// b1 of GoldRay.hlsli, shared by the two renderers.
struct GoldPointerParams {
    float transform[16],uv[2],renderSize[2];
    uint32_t width,height;
    float farPlane,radius;
    float eyeOffset,phase,focal[2];
    float optical[2],tipUV[2];
    float contact,unitsToMetres,registeredRay,spare,pulse[4];
    float across[3],handX,down[3],handY;
    float emitter[4];
};
static_assert(sizeof(GoldPointerParams)==208);
}
