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
// An attachment or a different limb can hide the original triangle in
// the desktop image. Estimate illumination only in that gap. Require
// the original draw, its verified depth and a matching neutral material
// at each donor. Preserve the new eye's albedo, cutouts and silhouette.
Texture2D<float4> neutralPose:register(t33);
float4 poseGap(int2 pixel,uint owner,float2 st,float z) {
    float3 raw=max(0,eyeMaterial.Load(int3(pixel,0)).rgb);
    float3 albedo=sqrt(raw);
    float2 scale=2*lens*z/sourceSize;
    float3 sum=0;
    float support=0;
    float limit=max(.03,min(.16,.013*z));
    [loop] for(int k=0;k<5;++k) {
        int radius=k<3?(1<<k):(k==3?7:11);
        [loop] for(int j=0;j<8;++j) {
            int2 step=int2(j&1?1:-1,j&2?1:-1);
            if(j<4) step=int2(j&1?0:step.y,j&1?step.y:0);
            int2 at=int2(floor(st+.5))+radius*step;
            if(any(at<0) || any(at>=int2(sourceSize))) continue;
            float2 offset=(at-st)*scale;
            float dist2=dot(offset,offset);
            if(dist2>.026) continue;
            int2 ref=int2((at+.5)*targetSize/sourceSize);
            if(poseTags.Load(int3(ref,0)).y!=owner) continue;
            float d=sourceDepth.Load(int3(at,0));
            float dz=abs(d*zFar-z);
            if(!(d>0 && d<.998 && dz<limit) || !poseDepthAgrees(ref,d*zFar) || coveredByEffect(at,d)) continue;
            float3 neutral=max(0,neutralPose.Load(int3(ref,0)).rgb);
            float3 delta=sqrt(neutral)-albedo;
            float match=saturate(1-dot(delta,delta)*55);
            if(match<=0) continue;
            float3 lit=(flags&16384u)!=0 ? decodedWorld.Load(int3(at,0)).rgb :
                       linearColor(world.Load(int3(at,0)).rgb);
            float weight=match*match*(1-dz/limit)/(1+dot(at-st,at-st));
            sum+=lit*clamp((raw+.015)/(neutral+.015),.66,1.5)*weight;
            support+=weight;
        }
        if(support>.12) break;
    }
    if(support<.004) discard;
    return float4(sum/support,1);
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
    [branch] if(total<.025) {
        if((flags&65536u)==0) discard;
        return poseGap(pixel,p.owner,st,z);
    }
    return float4(color/total,1);
}
)hlsl"
