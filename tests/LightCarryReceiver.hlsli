// Only the writer's D16 mark can reach this shader. The defer lies in
// carry, hence d>0, no reconstruction, recovery, reflection or cached
// estimate, and either a valid z or a receiver behind the capture lens.
// Plane lighting is required, so beyond .08 only water is non-independent.
R"hlsl(
    int2 at=int2(p.xy);
    uint4 saved=savedTap.Load(int3(at,0));
    uint tag=saved.w&0x7fffffffu;
    bool matched=tag<0x7f800000u;
    bool independent=(saved.w&0x80000000u)==0;
    float4 samples=float4(asfloat(saved.xyz),matched?asfloat(tag):0);
    float3 surfacePos=origin+(.08/d)*ray;
    float z=-surfacePos.z;
    float2 uv=-1;
    if(z>.01) uv=.5+map*surfacePos.xy/z;
    float margin=.5-max(abs(uv.x-.5),abs(uv.y-.5));
    float sourceZ=readZ(uv);
    const bool carry=true,reconstructed=false,measuredSheet=false;
    bool displacedWater=!independent && z>.08;
    float3 extension=0;
    float3 plain=0;
    float coarse=0;
    float2 dx=0,dy=0;
    Receiver r=(Receiver)0;
#ifndef LIGHT_HALF
)hlsl"
