// Continue from the original centre-depth gradient and solve the current
// receiver. The half lookup has already failed. An unmatched independent
// footprint either never ran (missing 0), rejected all taps (alpha <=0),
// or rejected a rim (alpha <=.06). Both spans are >=1, so the last two
// cases have missing 1. Matched footprints keep all 32 bits per channel.
R"hlsl(
            }
        }
    }
    // The sampleWhole fast path returns the product of the two
    // footprint spans, hence has zero missing fraction. In the other
    // matched cases reproduce the original operation on unrounded alpha.
    float missing=0;
    if(independent) {
        float2 span=clamp(sqrt(dx*dx+dy*dy),1.,3.);
        missing=matched ? 1-smoothstep(.08,.96,samples.a/(span.x*span.y)) : float(tag&1u);
        coarse=max(coarse,missing);
    }
    {
        plain=plainAt(r,at);
        {
#ifndef LIGHT_FIRST
)hlsl"
