R"hlsl(
// Secondary support only for a surface that lacks nearby measurements.
// Index the *measured illumination ratio*, never RGB or an old eye image.
// A foreground card crossing an infinite tangent plane has a different
// normal and cannot train that plane. Quantise position in world space
// so a moving camera does not slide the bins along stationary geometry.
// Keep fixed storage for 26 directions, the unused centre, 160 offsets
// and ten stops of reference luminance. One frame shared by both eyes.
RWStructuredBuffer<int4> planeSums:register(u6);
StructuredBuffer<int4> planeLight:register(t22);
float3 lightToWorld(float3 d) {
    return d.x*axisX.xyz+d.y*axisY.xyz-d.z*axisZ.xyz;
}
float2 planeCoords(float3 hit,float3 n,float luma,out uint first,out float alignment) {
    float3 normal=lightToWorld(n);
    float3 a=abs(normal);
    int3 face=round(normal/max(.001,max(a.x,max(a.y,a.z))));
    first=(13+face.x+3*face.y+9*face.z)*1600;
    float3 axis=face*rsqrt(max(1,dot(face,face)));
    alignment=dot(normal,axis);
    float offset=dot(lightToWorld(hit),axis)*.8+frac(dot(sceneOrigin.xyz,axis)*.8);
    return float2(offset+80,clamp(8+log2(.002+max(0,luma)),0,8.99));
}
[numthreads(8,8,1)]
void reducePlanes(uint3 i:SV_DispatchThreadID) {
    if(any(i.xy>=uint2(fieldSize()))) return;
    float4 light=gainTiles.Load(int3(i.xy,0));
    if(light.w<=0) return;
    float4 surface=receiverTiles.Load(int3(i.xy,0));
    uint base;float alignment;
    float2 cell=planeCoords(light.w*fieldRay(i.xy),surface.xyz,surface.w,base,alignment);
    if(alignment<.94 || cell.x<0 || cell.x>=159) return;
    uint index=base+uint(cell.x+.5)*10+uint(cell.y+.5);
    // For an 8192 square neutral view, the worst single bin gets
    // 1024^2 tiles * (3.5 stops * 256) = 939524096, below 2^31.
    int3 energy=int3(round(light.rgb*256));
    InterlockedAdd(planeSums[index].x,energy.x);
    InterlockedAdd(planeSums[index].y,energy.y);
    InterlockedAdd(planeSums[index].z,energy.z);
    InterlockedAdd(planeSums[index].w,1);
}
float4 planeEstimate(float3 hit,float3 normal,float3 raw) {
    uint base;float alignment;
    float2 cell=planeCoords(hit,normal,dot(raw,float3(.2126,.7152,.0722)),base,alignment);
    if(alignment<.94 || cell.x<0 || cell.x>=159) return 0;
    uint index=base+uint(cell.x)*10+uint(cell.y);
    float2 w=frac(cell);
    float4 a=lerp(float4(planeLight[index]),float4(planeLight[index+1]),w.y);
    float4 b=lerp(float4(planeLight[index+10]),float4(planeLight[index+11]),w.y);
    float4 result=lerp(a,b,w.x);
    float support=smoothstep(.94,.99,alignment)*smoothstep(2,20,result.w);
    return float4(result.rgb*(1./256)/max(1,result.w),support);
}

Texture2DArray<float4> oldGains:register(t23);
Texture2DArray<float4> oldReceivers:register(t24);
float4 archiveEstimate(float3 hit,float3 n,float3 raw) {
    float3 light=0;
    float remain=1;
    float luma=dot(raw,float3(.2126,.7152,.0722));
    // Read a previous *measurement* only with support in depth, normal
    // and material intensity. No old silhouette or texture is transferred.
    [loop] for(uint j=0;j<min(4u,uint(sceneOrigin.w));++j) {
        Observation view=archive[j];
        float4 p=float4(hit.xy,-hit.z,1);
        float3 old=float3(dot(view.x,p),dot(view.y,p),-dot(view.z,p));
        if(old.z>=-.08) continue;
        float2 uv=.5+view.projection.xy*old.xy/(-old.z);
        if(!inside(uv)) continue;
        float3 m=float3(n.xy,-n.z);
        float3 expected=float3(dot(view.x.xyz,m),dot(view.y.xyz,m),-dot(view.z.xyz,m));
        float2 cell=uv*fieldSize()-.5;
        float2 f=frac(cell);
        // This is a bilinear lookup at the original hit, with no coarse
        // grid extrapolation. Allow up to 8x anisotropy at full weight.
        float quality=smoothstep(.08,.125,abs(dot(normalize(old),expected)));
        if(quality==0) continue;
        float4 sum=0;
        [unroll] for(int i=0;i<4;i++) {
            int2 delta=int2(i&1,i>>1);
            int2 at=int2(floor(cell))+delta;
            int4 which=int4(at,int(view.projection.z),0);
            float4 t=oldGains.Load(which);
            if(!(t.w>0)) continue;
            float4 d=oldReceivers.Load(which);
            float facing=dot(expected,d.xyz);
            if(facing<.95) continue;
            float2 xy=((at+.5)/fieldSize()-.5)/view.projection.xy;
            float3 diff=float3(xy,-1)*t.w-old;
            float error=max(abs(dot(diff,expected)),abs(dot(diff,d.xyz)));
            float epsilon=.016+.0025*t.w;
            float2 w=lerp(1-f,f,float2(delta));
            float material=abs(luma-d.w)/(.015+luma+d.w);
            float weight=w.x*w.y*smoothstep(.95,.995,facing)*
                         (1-smoothstep(.4*epsilon,epsilon,error))*
                         (1-smoothstep(.16,.5,material));
            sum+=float4(t.rgb,1)*weight;
        }
        float support=quality*smoothstep(.04,.72,sum.w)*(1-smoothstep(1450,3200,view.projection.w));
        light+=sum.rgb*(remain*support/max(sum.w,1e-6));
        remain*=1-support;
        if(remain<.01) break;
    }
    return float4(light,1-remain);
}
)hlsl"
