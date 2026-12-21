R"hlsl(
// Each corner was emitted by the same draw, in the same order, through
// the game's own skinning shader. Interpolating the old homogeneous clip
// vector (not its UV) preserves perspective on a moving triangle.
Buffer<float4> sourceCorners:register(t30);
Buffer<float4> liveCorners:register(t31);
cbuffer PoseRuns:register(b2) { uint4 runs[2048]; }
struct Correspondence {
    float4 screen:SV_Position;
    float4 source:TEXCOORD0;
    nointerpolation uint owner:TEXCOORD1;
};
Correspondence poseVS(uint id:SV_VertexID) {
    uint chunk=id/192, corner=id%192;
    uint4 run=runs[chunk];
    Correspondence p;
    p.owner=run.w;
    p.source=sourceCorners.Load(run.x+corner);
    p.screen=corner<run.z ? liveCorners.Load(run.y+corner) : float4(0,0,-1,1);
    return p;
}
float4 posePS(Correspondence p):SV_Target {
    // A cutout, railing, another actor, or the back of the same mesh
    // must never be covered by a second, untested triangle.
    int2 pixel=int2(p.screen.xy);
    float eyeZ=nativeDepth.Load(int3(pixel,0));
    if(!(eyeZ>0 && abs(eyeZ-p.screen.z)<=eyeZ*.000015)) discard;
    if(!(p.source.w>0 && p.source.z>0)) discard;
    float2 uv=.5+float2(.5,-.5)*p.source.xy/p.source.w;
    if(!inside(uv)) discard;
    float z=.08*p.source.w/p.source.z;
    if(!(z>.08 && z<zFar)) discard;
    float2 st=uv*sourceSize-.5;
    int2 base=int2(floor(st));
    float2 phase=frac(st);
    float3 color=0;
    float total=0;
    [unroll] for(int i=0;i<4;i++) {
        int2 offset=int2(i&1,i>>1);
        int2 at=base+offset;
        float2 tap=(at+.5)/sourceSize;
        int2 ref=int2(tap*targetSize);
        if(!inside(tap) || poseTags.Load(int3(ref,0)).y!=p.owner) continue;
        float d=sourceDepth.Load(int3(at,0));
        if(!agrees(d,z) || !poseDepthAgrees(ref,d*zFar) || coveredByEffect(at,d)) continue;
        float2 part=lerp(1-phase,phase,float2(offset));
        float w=part.x*part.y;
        float3 lit=(flags&16384u)!=0 ? decodedWorld.Load(int3(at,0)).rgb :
                   linearColor(world.Load(int3(at,0)).rgb);
        color+=lit*w;
        total+=w;
    }
    if(total<.025) discard;
    return float4(color/total,1);
}
)hlsl"
