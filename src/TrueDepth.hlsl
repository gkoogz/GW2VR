// Both paths give the same whole angular rectangle to the current GW2
// image. Only the lens decides ownership. In particular a hole in Z is
// never a request for an older picture of the character.
#include "EyeWarp.hlsl"

cbuffer LiveCamera:register(b1) {
    float4 deskX,deskY,deskZ; // current eye right, up, forward in GW2 space
    float4 film;              // .5/tanX, -.5/tanY, zFar, reserved
};
Texture2D<float4> gameImage:register(t4);
Texture2D<float> gameZ:register(t5);

struct Surface {
    float3 color; // linear
    float cover;  // 1 inside the original camera, 0 outside
    float z;      // reversed eye depth, like reached. 0 is sky
};
float sourceZ(float2 p,int2 extent) {
    float v=gameZ.Load(int3(clamp(int2(p),0,extent-1),0));
    // A color with missing Z is a candidate at infinity. Treating
    // it as failure and snapping to base would pin a foreground actor
    // to the middle eye as soon as it crossed sky or a depth hole.
    return v>0 && v<=1.00001 && v*film.z>=.08?v*film.z:film.z;
}
float3 decode(float3 rgb) {
    // Same transfer function as the theater. The replay SRV already
    // decodes sRGB, but the paired pre-HUD image is ordinary UNORM.
    return lerp(rgb/12.92,pow(max(0,(rgb+.055)/1.055),2.4),step(.04045,rgb));
}
float2 eyeSlope(float2 uv) {
    return float2(lerp(fresh.x,fresh.y,uv.x),lerp(fresh.w,fresh.z,uv.y));
}
// Inverse depth makes a straight line of every epipolar search. At
// the side of a shifted camera, part of that line can leave the image.
// Contract its travel toward the frame boundary. Keeping half of the
// local margin prevents a strip of clamped border texels or a jump back
// to the unshifted image. Ordinary rays retain their exact parallax.
float2 contact(float2 base,float2 shift,float limit,float z) {
    return z>=.99999*film.z?base:base+shift/max(z,limit);
}
Surface liveSurface(float2 uv) {
    float2 xy=eyeSlope(uv);
    float3 ray=deskX.xyz*xy.x+deskY.xyz*xy.y+deskZ.xyz;
    Surface result=(Surface)0;
    if(!(ray.z>0))return result;
    float2 slope=ray.xy/ray.z;
    float2 frame=.5+slope*film.xy;
    if(!all(frame>=0 && frame<1))return result;

    // From this point onwards *every* color sample is from the matching
    // pre-HUD packet. Missing Z contributes color at infinite depth.
    result.cover=1;
    uint w,h;
    gameZ.GetDimensions(w,h);
    int2 extent=int2(w,h);
    float2 dims=float2(w,h);
    float2 base=frame*dims;
    float3 origin=float3(deskX.w,deskY.w,deskZ.w);
    float2 shift=(origin.xy-slope*origin.z)*film.xy*dims;
    float2 margin=max(min(base,dims-base),.001);
    float2 guard=2*abs(shift)/margin;
    float limit=max(.08,max(guard.x,guard.y));
    float first=sourceZ(base,extent);
    float2 at=base;
    float hit=first;

    // As in Depth, seed the inverse lookup toward the near surface.
    // A near and a far surface can both project to the same eye pixel.
    [branch] if(max(abs(shift.x),abs(shift.y))>.001) {
        float seed=first;
        [branch] if(max(abs(shift.x),abs(shift.y))>1) {
            float a=sourceZ(contact(base,shift,limit,4),extent);
            float b=sourceZ(contact(base,shift,limit,2),extent);
            float c=sourceZ(contact(base,shift,limit,1),extent);
            seed=min(min(first,a),min(b,c));
        }
        at=contact(base,shift,limit,seed);
        hit=sourceZ(at,extent);
        // A foreground/background cycle is an unobserved sliver in the
        // new eye. Depth fills it from the farther current color. Take
        // color AND occlusion from that sample, never its opposite edge.
        float previous=seed;
        [unroll] for(int i=0;i<3;++i) {
            float2 next=contact(base,shift,limit,hit);
            if(all(int2(next)==int2(at))) {at=next;break;}
            float z=sourceZ(next,extent);
            // Nearest Z is deterministic. A repeated input Z returns to
            // exactly the previous lookup, even for a subpixel motion
            // straddling a texel edge. Keep the far side of this cycle.
            if(z==previous) {
                if(z>hit) {hit=z;at=next;}
                break;
            }
            previous=hit;
            at=next;
            hit=z;
        }
    }
    if(!(hit>=.08 && hit-origin.z>.08*ray.z)) {
        // Unusable Z is still a perfectly good pixel of the current
        // color image. Never let a bad denominator affect either eye.
        at=base;
        hit=0;
    }
    float3 rgb;
    [branch] if(hit>0) {
        // Snap to the selected surface at a silhouette. Bilinear color
        // across unlike depths can draw a second, translucent contour.
        float4 z=gameZ.GatherRed(smooth,(floor(at-.5)+1)/dims)*film.z;
        bool empty=hit>=.99999*film.z && !any(z>=.08 && z<.99999*film.z);
        [branch] if(empty || all(abs(z-hit)<=max(.035,.035*hit)))
            rgb=gameImage.SampleLevel(smooth,at/dims,0).rgb;
        else rgb=gameImage.Load(int3(clamp(int2(at),0,extent-1),0)).rgb;
        result.z=hit>=.99999*film.z?0:.08*ray.z/(hit-origin.z);
    } else rgb=gameImage.SampleLevel(smooth,frame,0).rgb;
    result.color=decode(rgb);
    return result;
}
// Preserve the existing transparent-label exception. Consult only the
// replay depth buffers, and only at a registered water/glass surface.
// No color or motion from that older view enters the game rectangle.
float labelDepth(float2 uv,float z) {
    if(clear.x==0 || !(z>0))return z;
    float2 xy=eyeSlope(uv);
    float3 dir=xy.x*across.xyz+xy.y*up.xyz-back.xyz;
    float3 origin=float3(across.w,up.w,back.w)+clear.yzw;
    float3 p=dir+origin*(z/.08);
    if(-p.z<=.01)return z;
    float2 at=(p.xy/(-p.z)-drawn.xw)*size.zw/float2(drawn.y-drawn.x,drawn.z-drawn.w);
    if(any(at<0) || any(at>=size.zw))return z;
    int3 loc=int3(at,0);
    float top=depth.Load(loc);
    if(abs(top*(-p.z)-z)>=.08*z)return z;
    float behind=solid.Load(loc);
    float divisor=1+origin.z*behind/.08;
    return behind<top && divisor>0 ? max(0,-dir.z*behind/divisor):z;
}
float4 trueDepth(float4 pos:SV_Position,out float reached:SV_Target1):SV_Target0 {
    float2 uv=pos.xy/size.xy;
    Surface live=liveSurface(uv);
    [branch] if(live.cover>0) {
        reached=labelDepth(uv,live.z);
        return float4(live.color,1);
    }
    return warp(pos,reached);
}

// Direct rendering has already filled the target. Target zero uses
// binary coverage. Target one always receives the visible label depth.
float4 liveOver(float4 pos:SV_Position,out float reached:SV_Target1):SV_Target0 {
    float2 uv=pos.xy/size.xy;
    Surface live=liveSurface(uv);
    reached=live.cover>0?live.z:-1;
    [branch] if(clear.y>0 && (live.cover==0 || clear.x>0)) {
        uint w,h;depth.GetDimensions(w,h);
        int3 loc=int3(uv*float2(w,h),0);
        float top=depth.Load(loc);
        float behind=clear.x>0?solid.Load(loc):top;
        if(live.cover==0 || (behind<top && abs(top-live.z)<.08*top))reached=behind;
    }
    return float4(live.color,live.cover);
}
