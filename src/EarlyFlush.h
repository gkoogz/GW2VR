#pragma once
#include <d3d11.h>
#include "CardTime.h"
#include <chrono>

namespace vr {
// A pair is recorded for about 3 ms, and the driver keeps the commands until
// it is told to hand them over. In the session of 24 December (11:53) the one
// flush at the end took 2.07 ms and xrEndFrame then waited 13.89 ms for a pair
// that takes the GPU 11.51 ms. Handing the left eye over as soon as it is
// recorded lets the GPU draw it while the right eye is recorded. The pair is
// then finished earlier by about the right eye's recording time. A flush
// starts work. It never waits for the GPU.
struct EarlyFlush {
    // The time the call took in ms, for the "flush" figure of the log.
    static float left(ID3D11DeviceContext* ctx) noexcept {
        using Clock=std::chrono::steady_clock;
        if(!switches::earlyFlush.on() || !ctx) return 0;
        const auto start=Clock::now();
        ctx->Flush();
        CardStamps::handed();
        return std::chrono::duration<float,std::milli>(Clock::now()-start).count();
    }
};
} // namespace vr
