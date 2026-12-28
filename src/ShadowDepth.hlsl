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
// four texels. When the original atlas scrolls one texel, always choosing
// the same quadrant switches the whole world to a different set of samples.
// Instead use the parity of the translation of each snapped cascade. The
// original CPU copy supplies the matching centre correction to both eyes.
// Below it, 1024 texels a side: the mean depth and the spread of the one
// coarse map the game uses for everything farther away.
Texture2D<float2> farMap : register(t1);
cbuffer ShadowProjection : register(b1) {float4 projection[56];}
uint phaseOf(float offset) {
    // Match SunShadow::projectedOffset. Ambiguous origins, absent or
    // incompatible constants leave this component at its previous phase.
    float nearest=round(offset);
    if(!(abs(offset)<8388608. && abs(nearest-offset)<=.0625)) return 1;
    return uint(int(nearest)) & 1u;
}
[numthreads(16,16,1)]
void sunShadow(uint3 p:SV_DispatchThreadID) {
    uint w,h,aw,ah,fw,fh;
    sunMap.GetDimensions(w,h);
    if(any(p.xy>=uint2(w,h))) return;
    // The game can supply the world map even with no close-range atlas.
    // Derive storage from the destination so a missing SRV is never queried.
    uint rows=h-1024;
    if(p.y<rows) {
        samples.GetDimensions(aw,ah);
        uint part=w<aw?2:1; // SunShadow::convert decides
        if(p.x>=aw/part) {sunMap[p.xy]=1;return;}
        uint2 phase=part-1;
        if(part==2 && projection[14].y*ah==aw && aw<=4*ah) {
            uint base=16u+4u*(uint(p.x>=rows)+uint(p.x>=rows*2)+uint(p.x>=rows*3));
            phase=uint2(phaseOf(projection[base].w*aw),phaseOf(projection[base+1].w*ah));
        }
        sunMap[p.xy]=samples.Load(int3(p.xy*part+phase,0));return;
    }
    if(w<2048 || p.x>=2048) {sunMap[p.xy]=1;return;}
    farMap.GetDimensions(fw,fh);
    uint2 at=uint2(p.x&1023,p.y-rows);
    if(fw<1024) {sunMap[p.xy]=1;return;}
    uint n=fw/1024;
    float2 m=0;
    for(uint y=0;y<n;++y) for(uint x=0;x<n;++x) m+=farMap.Load(int3(at*n+uint2(x,y),0));
    m/=n*n;
    sunMap[p.xy]=p.x<1024 ? m.x : sqrt(max(m.y-m.x*m.x,0));
}

// Unpack the exact view the game sampled (including its colour format).
// The atlas is private on both devices, with a single transfer per scene.
Texture2D<float4> lampImage : register(t0);
SamplerState lampLinear : register(s0);
cbuffer Tile : register(b0) { uint2 origin; uint side; uint reserved; };
RWTexture2D<unorm float4> patterns : register(u0);
[numthreads(16,16,1)]
void lampPattern(uint3 p:SV_DispatchThreadID) {
    if(any(p.xy>=side)) return;
    float3 value=lampImage.SampleLevel(lampLinear,(float2(p.xy)+.5)/side,0).rgb;
    patterns[origin+p.xy]=float4(value,1);
}
