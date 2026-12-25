// Forward the scalar value the material sees, with no filtering,
// resampling or stereo transforms. The original stencil is invisible
// to the source R24_UNORM_X8 shader view.
Texture2D<float> samples : register(t0);
RWTexture2D<float> outDepth : register(u0);
RWTexture2D<unorm float> sunMap : register(u0);
[numthreads(16,16,1)]
void shadowDepth(uint3 p:SV_DispatchThreadID) {
    uint w,h;
    outDepth.GetDimensions(w,h);
    if(p.x<w && p.y<h) outDepth[p.xy]=samples.Load(int3(p.xy,0));
}
// The whole atlas of the sun's shadow maps at half the bits. The step of
// 1/65535 is a twentieth of the smallest bias the game subtracts.
// An atlas of 4096 texels or more is kept at half its width and height: a texel
// then covers 6 to 35 cm of the world. On a frame from the game that made 0.24 %
// of the places wrong by more than a quarter, for a third of the memory. One of
// four texels, not their mean or an extreme: that moves no edge to one side.
// Below it, 1024 texels a side: the mean depth and the spread of the one
// coarse map the game uses for everything farther away.
Texture2D<float2> farMap : register(t1);
[numthreads(16,16,1)]
void sunShadow(uint3 p:SV_DispatchThreadID) {
    uint w,h,aw,ah,fw,fh;
    sunMap.GetDimensions(w,h);
    samples.GetDimensions(aw,ah);
    if(any(p.xy>=uint2(w,h))) return;
    uint part=w<aw?2:1; // SunShadow::convert decides
    ah/=part;
    if(p.y<ah) {sunMap[p.xy]=samples.Load(int3(p.xy*part+part-1,0));return;}
    farMap.GetDimensions(fw,fh);
    uint2 at=uint2(p.x&1023,p.y-ah);
    if(p.x>=2048 || fw<1024) {sunMap[p.xy]=1;return;}
    uint n=fw/1024;
    float2 m=0;
    for(uint y=0;y<n;++y) for(uint x=0;x<n;++x) m+=farMap.Load(int3(at*n+uint2(x,y),0));
    m/=n*n;
    sunMap[p.xy]=p.x<1024 ? m.x : sqrt(max(m.y-m.x*m.x,0));
}
