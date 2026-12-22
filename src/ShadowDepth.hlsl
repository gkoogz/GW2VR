// Forward the scalar value the material sees, with no filtering,
// resampling or stereo transforms. The original stencil is invisible
// to the source R24_UNORM_X8 shader view.
Texture2D<float> samples : register(t0);
RWTexture2D<float> outDepth : register(u0);
[numthreads(16,16,1)]
void shadowDepth(uint3 p:SV_DispatchThreadID) {
    uint w,h;
    outDepth.GetDimensions(w,h);
    if(p.x<w && p.y<h) outDepth[p.xy]=samples.Load(int3(p.xy,0));
}
