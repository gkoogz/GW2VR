cbuffer Warp:register(b0) {
    float4 across,up,back; // new eye axes in the old eye, w: new position
    float4 fresh,drawn;    // left, right, down, up tangents
    float4 size;           // output, source
    float4 limits;         // longest path, edge fade, near distance, scale
    float4 clear;          // x: solid. Hybrid yzw: real minus bounded origin. Direct y: scene Z.
};
Texture2D<float4> picture:register(t0);
Texture2D<float> depth:register(t1);
Texture2D<float> nearest:register(t2);
Texture2D<float> solid:register(t3);
SamplerState smooth:register(s0);

float4 screen(uint i:SV_VertexID):SV_Position {
    float2 uv=float2((i<<1)&2,i&2);
    return float4(uv.x*2-1,1-uv.y*2,0,1);
}
float keep(float4 pos:SV_Position):SV_Target {return depth.Load(int3(pos.xy,0));}
// Largest value of a tile. Larger is nearer.
float summary(float4 pos:SV_Position):SV_Target {
    // Gather neighbouring texels at the exact meeting point of four
    // pixels. No averaging. The clamp sampler covers partial edge tiles.
    float2 first=floor(pos.xy)*16+1;
    float4 most=0;
    [loop] for(int y=0;y<16;y+=2) {
        [unroll] for(int x=0;x<16;x+=2)
            most=max(most,depth.GatherRed(smooth,(first+float2(x,y))/size.zw));
    }
    return max(max(most.x,most.y),max(most.z,most.w));
}
// Each 16x16 destination tile is addressed in the original angular
// image, before adding the new eye's translation. Follow its edges toward
// nearer depths. They travel on straight lines, even with axial motion.
// This also covers thin objects moving much farther than six tiles.
float spread(float4 pos:SV_Position):SV_Target {
    int2 tiles;
    nearest.GetDimensions(tiles.x,tiles.y);
    float3 o=float3(across.w,up.w,back.w);
    float2 grid=size.zw/(16*float2(drawn.y-drawn.x,drawn.z-drawn.w));
    float2 a=floor(pos.xy),b=a+1;
    float2 drift=(o.xy+drawn.xw*o.z)*grid;
    float2 da=drift+a*o.z,db=drift+b*o.z;
    float2 speed=max(abs(da),abs(db));
    float limit=rcp(max(-o.z,limits.z));
    // At most 96 intervals out to 25 cm. Increase their width nearer
    // still. The bounding box includes both ends, with no skipped tiles.
    float ds=max(4./96,rcp(max(max(speed.x,speed.y),.25)));
    float most=0;
    [loop] for(float s=0;s<limit;) {
        float t=min(s+ds*max(1,s*.25),limit);
        float2 lo=a+min(s*da,t*da);
        float2 hi=b+max(s*db,t*db);
        if(any(lo>=tiles)||any(hi<=0))break;
        int2 from=int2(clamp(lo,0,tiles-1)),to=int2(clamp(hi,0,tiles-1));
        float4 local=0;
        [loop] for(int y=from.y;y<=to.y;y+=2)
            [loop] for(int x=from.x;x<=to.x;x+=2)
                local=max(local,nearest.GatherRed(smooth,float2(x+1,y+1)/tiles));
        float d=max(max(local.x,local.y),max(local.z,local.w));
        if(d*limits.w>=s)most=max(most,min(d,t/limits.w));
        s=t;
    }
    return most;
}

// Parameterize the new ray by the old eye's inverse axial depth d.
// Its position in the source image is linear in d, including an axial
// translation. That lets us verify a sample right at its true projection.
float readDepth(float2 at) {
    int2 p=clamp(int2(floor(at)),0,int2(size.zw)-1);
    return depth.Load(int3(p,0))*limits.w;
}
// Catmull-Rom through five bilinear reads. Keeps the picture equally sharp
// at every fraction of a pixel, so a slow head turn does not make it breathe.
float3 crisp(float2 at) {
    float2 centre=floor(at-.5)+.5,f=at-centre;
    [branch] if(all(abs(f-round(f))<.03))
        return picture.Load(int3(clamp(int2(floor(centre+round(f))),0,int2(size.zw)-1),0)).rgb;
    float2 w0=f*(-.5+f*(1-.5*f)),w1=1+f*f*(1.5*f-2.5),w2=f*(.5+f*(2-1.5*f)),w3=f*f*(.5*f-.5);
    float2 w12=w1+w2;
    float2 a=(centre-1)/size.zw,b=(centre+w2/w12)/size.zw,c=(centre+2)/size.zw;
    float4 sum=float4(picture.SampleLevel(smooth,b,0).rgb,1)*(w12.x*w12.y);
    sum+=float4(picture.SampleLevel(smooth,float2(b.x,a.y),0).rgb,1)*(w12.x*w0.y);
    sum+=float4(picture.SampleLevel(smooth,float2(a.x,b.y),0).rgb,1)*(w0.x*w12.y);
    sum+=float4(picture.SampleLevel(smooth,float2(c.x,b.y),0).rgb,1)*(w3.x*w12.y);
    sum+=float4(picture.SampleLevel(smooth,float2(b.x,c.y),0).rgb,1)*(w12.x*w3.y);
    return saturate(sum.rgb/sum.a);
}
// Fetch depth from exactly the four color texels at this location.
// A gather near a texel center can round across the boundary
// while floor() still selects the other cell. Aim between the centers.
float4 depthFootprint(float2 at) {
    return depth.GatherRed(smooth,(floor(at-.5)+1)/size.zw)*limits.w;
}
float4 footprint(float2 f) {
    return float4((1-f.x)*f.y,f.x*f.y,f.x*(1-f.y),(1-f.x)*(1-f.y));
}
float3 onSurface(float2 at,float hit,float2 delta) {
    float4 z4=depthFootprint(at);
    float4 same=step(abs(z4-hit),.07*hit+1e-5);
    float2 f=frac(at-.5);
    [branch] if(dot(same,footprint(f))<.01)return picture.Load(int3(int2(at),0)).rgb;
    int2 a=clamp(int2(floor(at-.5)),0,int2(size.zw)-1);
    int2 b=clamp(int2(floor(at+.5)),0,int2(size.zw)-1);
    float3 p=picture.Load(int3(a.x,b.y,0)).rgb;
    float3 q=picture.Load(int3(b,0)).rgb;
    float3 r=picture.Load(int3(b.x,a.y,0)).rgb;
    float3 s=picture.Load(int3(a,0)).rgb;
    [branch] if(all(same)) {
        // The outer lobes of the sharpening filter may cross a depth
        // edge even when these four samples agree. A moving edge can
        // then flash, especially next to sky. Keep the local color range.
        float3 lo=min(min(p,q),min(r,s)),hi=max(max(p,q),max(r,s));
        return clamp(crisp(at),lo,hi);
    }
    // A pure turn has no parallax, even at a silhouette. Rejecting
    // the neighboring surface there makes the color jump a whole pixel.
    // Ease the four weights between texel centers. Reduce any unmatched
    // contribution by how far the two surfaces actually shift apart in
    // this eye. Always retain full support on the selected surface.
    float2 g=smoothstep(0.,1.,f);
    float4 area=footprint(g);
    float4 slip=abs(z4-hit)*max(abs(delta.x),abs(delta.y));
    // A near tap can stamp itself onto distant scenery. Fade such a
    // tap out by 1.5 source pixels. Give the background a little more
    // support at a partly covered edge (2.5 pixels). Neither tap can
    // change the depth used for occlusion.
    slip*=lerp(.6,1.,step(hit,z4));
    float4 weights=area*max(same,1-smoothstep(.15,1.5,slip));
    return (p*weights.x+q*weights.y+r*weights.z+s*weights.w)/dot(weights,1);
}
float4 warp(float4 pos:SV_Position,out float reached:SV_Target1):SV_Target0 {
    reached=-1;
    float2 uv=pos.xy/size.xy;
    float3 ray=float3(lerp(fresh.x,fresh.y,uv.x),lerp(fresh.w,fresh.z,uv.y),-1);
    float3 direction=ray.x*across.xyz+ray.y*up.xyz+ray.z*back.xyz;
    float3 origin=float3(across.w,up.w,back.w);
    float ahead=-direction.z;
    if(ahead<=.05) return float4(0,0,0,1);
    float2 slope=direction.xy/ahead;
    float2 grid=size.zw/float2(drawn.y-drawn.x,drawn.z-drawn.w);
    float2 far=(slope-drawn.xw)*grid;
    float2 delta=(origin.xy+slope*origin.z)*grid;
    int2 cell=clamp(int2(far/16),0,int2((size.zw+15)/16)-1);
    float most=nearest.Load(int3(cell,0))*limits.w;
    float path=max(abs(delta.x),abs(delta.y))*most;
    float2 at=far;
    float hit=0;
    [branch] if(path<.3) {
        at=far+delta*readDepth(far);
        hit=readDepth(at);
    } else {
        int steps=int(clamp(ceil(path),1,limits.x));
        float miss=1e9, hidden=0;
        float emptiest=1e9;
        float2 filler=far, background=far;
        bool found=false;
        // Search from the closest candidate, bounded even on a rapid
        // change of viewpoint. A depth break is not a hit. The implied
        // point must still be visible there in the originating eye.
        [loop] for(int i=0;i<=steps;++i) {
            float d=most*(1-float(i)/steps);
            float2 p=far+delta*d;
            float s=readDepth(p);
            if(s<emptiest) {emptiest=s;filler=p;}
            if(s<d && d-s<miss) {
                miss=d-s;hidden=s;background=p;
            }
            if(1+s*origin.z<=0 || abs(s-d)>most/steps+.02*s+1e-5)continue;
            float2 q=far+delta*s;
            float v=readDepth(q);
            if(1+v*origin.z>0 && abs(v-s)<=.02*s+1e-5) {
                // At a depth edge, refuse a fractional foreground texel
                // when the ray barely catches it and the surrounding
                // footprint belongs to the background.
                float4 z4=depthFootprint(q);
                float4 step4=step(.85*s-1e-5,z4);
                float2 f=frac(q-.5);
                float coverage=lerp(lerp(step4.w,step4.z,f.x),lerp(step4.x,step4.y,f.x),f.y);
                if(coverage<.55)continue;
                at=q;
                hit=v;
                found=true;
                break;
            }
        }
        if(!found) {
            // At a disocclusion, extend the closest visible part of the
            // interrupted surface instead of reaching through it to sky.
            if(miss<1e8 && emptiest>0 && readDepth(far+delta*hidden)>hidden*1.1+1e-5) {
                filler=background;emptiest=hidden;
            }
            at=clamp(floor(filler)+.5,.5,size.zw-.5);hit=emptiest;
        }
    }
    // A foreground sample behind the new eye cannot occlude a label.
    reached=1+hit*origin.z>0?max(0,ahead*hit/max(1+hit*origin.z,.01)):-1;
    // Past the edge of the old picture there is nothing. Fade, so a fast
    // turn meets a soft border instead of a hard black one.
    float2 perPixel=float2(drawn.y-drawn.x,drawn.w-drawn.z)/size.zw;
    float2 out2=max(max(-at,at-size.zw),0)*perPixel;
    float share=1-smoothstep(0,limits.y,length(out2));
    if(share<=0) {reached=-1;return float4(0,0,0,1);}
    [branch] if(clear.x>0) {
        // What stands behind the water in this very pixel. Solve for where
        // the new sight line gets as far away from the old eye.
        int3 p=int3(clamp(int2(floor(at)),0,int2(size.zw)-1),0);
        float behind=solid.Load(p)*limits.w;
        if(1+behind*origin.z>0 && behind<depth.Load(p)*limits.w)reached=max(0,-direction.z*behind/max(1+behind*origin.z,.01));
    }
    reached/=limits.w;
    return float4(onSurface(clamp(at,.5,size.zw-.5),hit,delta)*share,1);
}
