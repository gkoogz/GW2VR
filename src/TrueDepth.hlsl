// One eye, one display pose. The live game camera need not coincide with
// either eye. Leave the complete stereo picture behind the live surface.
#include "EyeWarp.hlsl"

cbuffer LiveCamera:register(b1) {
    float4 deskX,deskY,deskZ; // current eye right, up, forward in GW2 space
    float4 film;              // .5/tanX, -.5/tanY, zFar, freshness
};
Texture2D<float4> gameImage:register(t4);
Texture2D<float> gameZ:register(t5);

struct Surface {
    float3 color; // linear
    float cover;
    float z;      // reversed eye depth, like reached. 0 is sky
};
float sourceZ(float2 p,int2 extent) {
    float v=gameZ.Load(int3(clamp(int2(p),0,extent-1),0));
    return v>0 && v<=1.00001?v*film.z:0;
}
float3 decode(float3 rgb) {
    // Same transfer function as the theater. The replay SRV already
    // decodes sRGB, but the paired pre-HUD image is ordinary UNORM.
    return lerp(rgb/12.92,pow((rgb+.055)/1.055,2.4),step(.04045,rgb));
}
float2 eyeSlope(float2 uv) {
    return float2(lerp(fresh.x,fresh.y,uv.x),lerp(fresh.w,fresh.z,uv.y));
}
Surface liveSurface(float2 uv) {
    Surface empty=(Surface)0;
    float2 xy=eyeSlope(uv);
    float3 ray=deskX.xyz*xy.x+deskY.xyz*xy.y+deskZ.xyz;
    if(!(ray.z>.05))return empty;
    uint w,h;
    gameZ.GetDimensions(w,h);
    int2 extent=int2(w,h);
    float2 dims=float2(w,h);
    float3 origin=float3(deskX.w,deskY.w,deskZ.w);
    float2 slope=ray.xy/ray.z;
    // A ray intersects a source depth plane d at base + stepPx/d.
    // Work in source texels even if UI and render resolutions differ.
    float2 base=(.5+slope*film.xy)*dims;
    float2 stepPx=(origin.xy-slope*origin.z)*film.xy*dims;
    if(any(base<0) || any(base>=dims))return empty;
    float first=sourceZ(base,extent);
    if(first<.08)return empty;
    float seed=first;
    // A foreground surface can cover a perfectly valid background root.
    // Check intermediate positions, as in Depth. The final point still
    // has to project onto its own ray, in front of the viewer.
    [branch] if(max(abs(stepPx.x),abs(stepPx.y))>1) {
        float a=sourceZ(base+stepPx*.25,extent);
        float b=sourceZ(base+stepPx*.5,extent);
        float c=sourceZ(base+stepPx,extent);
        if(a>=.08)seed=min(seed,a);
        if(b>=.08)seed=min(seed,b);
        if(c>=.08)seed=min(seed,c);
    }
    float2 at=base+stepPx/seed;
    float z=sourceZ(at,extent);
    if(z<.08)return empty;
    float2 next=base+stepPx/z;
    [branch] if(any(abs(next-at)>.25)) {
        at=next;
        z=sourceZ(at,extent);
        if(z<.08)return empty;
        next=base+stepPx/z;
    }
    float measured=sourceZ(next,extent);
    if(measured<.08 || measured-origin.z<=.08*ray.z)return empty;
    // No clamped edge, invented backdrop or stretched foreground over
    // a hole. Require a forward round trip at *this* texel's depth.
    float2 error=abs(stepPx*(rcp(measured)-rcp(z)));
    if(any(error>.85))return empty;
    // Two projection tests bound the valid footprint. In a fixed seat the
    // infinite ray can leave the source while the finite contact remains
    // well inside it. Fade toward whichever boundary is closer.
    float2 edge=min(min(base,dims-base),min(next,dims-next));
    if(any(edge<1.5))return empty;
    float2 inset=smoothstep(1.5,1.5+.085*min(w,h),edge);
    float confidence=inset.x*inset.y*film.w;
    // Recover colour only from the same surface. Reject a crossing if
    // most of the colour footprint comes from a different depth layer.
    float4 samples=gameZ.GatherRed(smooth,(floor(next-.5)+1)/dims)*film.z;
    float4 same=step(abs(samples-measured),max(.035,.035*measured));
    float share=dot(same,footprint(frac(next-.5)));
    if(!(share>=.55))return empty;
    float3 rgb;
    [branch] if(share>.999)rgb=gameImage.SampleLevel(smooth,next/dims,0).rgb;
    else rgb=gameImage.Load(int3(int2(next),0)).rgb;
    Surface result;
    result.color=decode(rgb);
    result.cover=confidence;
    result.z=(measured>=.99999*film.z)?0:.08*ray.z/(measured-origin.z);
    return result;
}
// Do not mix separate silhouettes or a moving character with old sky.
// Feather only where both images can represent the same surface.
float chooseCover(Surface live,float other) {
    if(live.cover<=0)return 0;
    if(other<0)return 1;
    float error=abs(other-live.z);
    float tolerance=max(2.e-6,.075*max(other,live.z));
    return error<=tolerance?live.cover:step(.5,live.cover);
}
// Check water and glass only near the reprojected sample. Keep names
// visible through clear material without paying for a second ray walk.
bool seeThrough(float2 uv,float z) {
    if(clear.x==0 || !(z>0))return false;
    float2 xy=eyeSlope(uv);
    float3 dir=xy.x*across.xyz+xy.y*up.xyz-back.xyz;
    float3 p=dir+float3(across.w,up.w,back.w)*(z/.08);
    if(-p.z<=.01)return false;
    float2 at=(p.xy/(-p.z)-drawn.xw)*size.zw/float2(drawn.y-drawn.x,drawn.z-drawn.w);
    if(any(at<0) || any(at>=size.zw))return false;
    int3 loc=int3(at,0);
    float top=depth.Load(loc);
    return solid.Load(loc)<top && abs(top*(-p.z)-z)<.08*z;
}
float4 trueDepth(float4 pos:SV_Position,out float reached:SV_Target1):SV_Target0 {
    float2 uv=pos.xy/size.xy;
    Surface live=liveSurface(uv);
    bool glass=live.cover>0 && seeThrough(uv,live.z);
    [branch] if(live.cover>=1 && !glass) {
        reached=live.z;
        return float4(live.color,1);
    }
    float4 old=warp(pos,reached);
    float alpha=chooseCover(live,reached);
    if(alpha>=.5 && !glass)reached=live.z;
    return float4(lerp(old.rgb,live.color,alpha),1);
}

// When the game and headset share the display thread, geometry is
// already in the target. Blend *only* target 0. Target 1 receives the
// visibility depth of the winning sample including untouched margins.
float4 liveOver(float4 pos:SV_Position,out float reached:SV_Target1):SV_Target0 {
    float2 uv=pos.xy/size.xy;
    Surface live=liveSurface(uv);
    float top=-1;
    reached=-1;
    if(clear.y>0) {
        uint w,h;depth.GetDimensions(w,h);
        int3 loc=int3(uv*float2(w,h),0);
        top=depth.Load(loc);
        reached=clear.x>0?solid.Load(loc):top;
    }
    float alpha=chooseCover(live,top);
    if(alpha>=.5 && !(reached<top && abs(top-live.z)<.08*top))reached=live.z;
    return float4(live.color,alpha);
}
