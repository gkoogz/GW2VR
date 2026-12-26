R"hlsl(
// A private cache of opaque lighting. z is the reversed .08 / axial
// metres of this eye. Neither the game's z nor a previous eye supplies
// the depth of the displayed picture.
cbuffer Scenery : register(b12) {
    float4 earlierX, earlierY, earlierZ;
    float4 currentLens;   // left, up, right-left, down-up
    float4 earlierUV;     // scales and offsets for the earlier eye
    float4 extent;        // size and reciprocal size
    float4 rotation;      // current XR quaternion
    float4 eye;           // current XR position and far distance
    float4 source;        // game width, height and signed inverse lens
    float4 water;         // world up in the game's LH camera and height
    float nearest;
    uint recovery, changed, identical;
};
Texture2D<float4> game : register(t0);
Texture2D<float> gameZ : register(t1);
Texture2D<float> z : register(t2);
Texture2D<uint> recovered : register(t4);
Texture2D<float4> material : register(t10);
Texture2D<float4> litThen : register(t48);
Texture2D<float> rangeThen : register(t49);
Texture2D<float4> plainThen : register(t50);
SamplerState linearClamp : register(s0);

float2 tangents(float2 uv) {return currentLens.xy+uv*currentLens.zw;}
float3 atGame(float2 xy,float d) {
    float3 ray=float3(xy,-1);
    ray+=2*cross(rotation.xyz,cross(rotation.xyz,ray)+rotation.w*ray);
    return (eye.xyz+ray*(.08/d))*float3(1,1,-1);
}
bool fresh(int3 at) {return recovery && recovered.Load(at)!=0;}

// 0 is excluded, -1 is open sky, positive numbers are opaque scenery.
// The close-up, reflected and transparent passes have not run yet.
float recordScenery(float4 p:SV_Position):SV_Target {
    int3 at=int3(p.xy,0);
    float d=z.Load(at);
    if(!(d>=0 && d<=1) || fresh(at)) return 0;
    if(d==0) return -1;
    if(material.Load(at).a<.999) return 0;
    // The lighting pass can substitute a measured water reflection even
    // before refraction, including at the shallow edge of a bank.
    float3 hit=atGame(tangents(p.xy*extent.zw),d);
    if(abs(dot(water.xyz,hit)+water.w)<=1.25) return 0;
    return d;
}
struct Cached {float4 colour:SV_Target;float done:SV_Depth;};
Cached readScenery(float4 p:SV_Position) {
    int3 at=int3(p.xy,0);
    float d=z.Load(at);
    float variation=abs(ddx_fine(d))+abs(ddy_fine(d));
    float4 raw=material.Load(at);
    if(!(d>=0 && d<=1) || fresh(at) || (d>0 && (raw.a<.999 || d*nearest>.08))) discard;
    Cached o;
    o.done=1;
    // A fixed view can still contain changing animation. Require the
    // current fragment to match both its earlier depth and material.
    [branch] if(identical) {
        float was=rangeThen.Load(at);
        if(d==0 ? was!=-1 : (was!=d || any(plainThen.Load(at).rgb!=raw.rgb))) discard;
        o.colour=float4(litThen.Load(at).rgb,1);
        return o;
    }
    // Project today's actual surface backwards. Nothing is splatted
    // forwards. At a disocclusion the ordinary lighting program owns the
    // pixel in this very frame.
    float2 xy=tangents(p.xy*extent.zw);
    float4 place=float4(xy,1,d*12.5);
    float3 v=float3(dot(earlierX,place),dot(earlierY,place),dot(earlierZ,place));
    if(!(v.z>.001)) discard;
    float2 uv=v.xy/v.z*earlierUV.xy+earlierUV.zw;
    float2 corner=floor(uv*extent.xy-.5)+1;
    if(!all(corner>=1 && corner<extent.xy)) discard;
    float4 prev=rangeThen.GatherRed(linearClamp,corner*extent.zw);
    [branch] if(d==0) {
        if(changed || any(prev!=-1)) discard;
        o.colour=float4(litThen.SampleLevel(linearClamp,uv,0).rgb,1);
        return o;
    }
    float expected=d/v.z;
    // Reject mixed surfaces across the entire bilinear footprint. Clamp
    // the tolerance on grazing ground even when ddx hits a silhouette.
    float tolerance=min(.012*expected,.0008*expected+2*variation);
    if(any(abs(prev-expected)>tolerance)) discard;
    float3 old=plainThen.SampleLevel(linearClamp,uv,0).rgb;
    float3 colour=litThen.SampleLevel(linearClamp,uv,0).rgb;
    float3 difference=raw.rgb-old;
    if(any(abs(difference)>.012+.22*min(raw.rgb,old))) discard;
    // Leave the current texture at its native frequency. Only the light
    // is resampled. Limit how much detail a bright reflection can lend.
    colour=saturate(colour+difference*min(2,(colour+.02)/(old+.02)));
    [branch] if(changed) {
        float3 hit=atGame(xy,d);
        if(!(hit.z>.08)) discard;
        float2 ref=.5+(hit.xy/hit.z)*source.zw;
        if(!all(ref>=.01 && ref<=.99)) discard;
        int3 q=int3(ref*source.xy,0);
        float m=gameZ.Load(q);
        if(!(m>0 && m<.998 && abs(m*eye.w-hit.z)<.003*hit.z)) discard;
        float3 srgb=game.Load(q).rgb;
        float3 now=lerp(srgb/12.92,pow((srgb+.055)/1.055,2.4),step(.04045,srgb));
        if(any(abs(now-colour)>.004+.036*min(now,colour))) discard;
    }
    o.colour=float4(colour,1);
    return o;
}
)hlsl"
