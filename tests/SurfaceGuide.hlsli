R"hlsl(
#ifdef LIGHT_HALF

// A previous ratio can supply evidence only to the half-density light
// solver, never to the material or visibility buffers. Carry a compact
// description of its receiver in the otherwise unused alpha. Use the positive
// normal half-float range (0x0800..0x631f) for a 9x9x9 normal and 32 levels
// of material brightness. This is a point-sampled key, never interpolated
// before decoding. A cleared sample has alpha 0.
float4 guideSurface(Receiver r,int2 at) {
    float luminance=dot(max(eyeMaterial.Load(int3(at,0)).rgb,0),float3(.2126,.7152,.0722));
    return float4(lightToWorld(r.normal),saturate(sqrt(luminance)));
}
float4 settleEstimate(Receiver r,int2 at,float3 now) {
    float4 key=guideSurface(r,at);
    uint3 q=uint3(round(saturate(key.xyz*.5+.5)*8));
    uint packed=(((q.x*9u+q.y)*9u+q.z)<<5)|uint(round(31*key.w));
    float4 result=float4(now,f16tof32(0x0800u+packed));
    [branch] if(keepReuse<=0) return result;
    float4 p=float4(r.hit.xy,-r.hit.z,1);
    float3 past=float3(dot(keepX,p),dot(keepY,p),dot(keepZ,p));
    if(past.z<=.08) return result;
    float2 uv=(past.xy/past.z-keepTangents.xz)/(keepTangents.yw-keepTangents.xz);
    uv.y=1-uv.y;
    if(!inside(uv)) return result;
    float3 n=float3(r.normal.xy,-r.normal.z);
    float3 oldNormal=float3(dot(keepX.xyz,n),dot(keepY.xyz,n),dot(keepZ.xyz,n));
    float stepSize=keepSpare.z;
    float2 grid=(uv*targetSize-.5-floor((stepSize-1)*.5))/stepSize;
    float2 f=frac(grid);
    int2 base=int2(floor(grid));
    float3 sum=0;
    float coverage=0;
    [unroll] for(int i=0;i<4;i++) {
        int2 part=int2(i&1,i>>1);
        int2 cell=clamp(base+part,0,int2(keepSize)-1);
        float4 prev=keptLight.Load(int3(cell,0));
        // Only the colour target is cleared. Depth of an empty cell is undefined.
        if(prev.a<=0) continue;
        float z=.08/max(keptDepth.Load(int3(cell,0)).x,1.e-6);
        float2 here=(cell*stepSize+.5+floor((stepSize-1)*.5))/targetSize;
        here.y=1-here.y;
        float3 footprint=float3(lerp(keepTangents.xz,keepTangents.yw,here),1)*z;
        float3 delta=footprint-past;
        float gap=abs(dot(delta,oldNormal))/(.01+.0015*past.z);
        float depth=abs(delta.z)/(.02+.016*past.z);
        float2 w=lerp(1-f,f,float2(part));
        float fraction=w.x*w.y*(1-smoothstep(.35,1,max(gap,depth)));
        uint code=f32tof16(prev.a)-0x0800u;
        uint id=code>>5;
        float3 normal=float3(id/81u,(id/9u)%9u,id%9u)*.25-1;
        float same=dot(normal,key.xyz)*rsqrt(max(dot(normal,normal),1.e-6));
        float agree=smoothstep(.85,.965,same)*(1-smoothstep(.035,.18,abs(key.w-float(code&31u)/31)));
        sum+=prev.rgb*(fraction*agree);
        coverage+=fraction*agree;
    }
    // The present sun and shadow are evaluated separately. A large change
    // in the residual itself also takes precedence over any older estimate.
    float3 observed=sum/max(coverage,1.e-6);
    float3 change=observed-now;
    float consistent=1-smoothstep(.7,2.5,dot(change,change)/3);
    result.rgb+=change*(keepGlide*consistent*smoothstep(.08,.68,coverage));
    return result;
}
#endif
)hlsl"
