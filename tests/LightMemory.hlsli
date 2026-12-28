R"hlsl(
// The light an eye drew before, by place in the world. Never a colour: the
// ratio (stops per channel) of finished light to this eye's plain material,
// at half its resolution, and the depth it belongs to. Alpha 0 is nothing
// known, else .01 + .99 * how surely the game itself showed that light.
// It can only light a surface this eye has now, at the same place.
cbuffer LightMemory:register(b1) {
    float4 keepX,keepY,keepZ; // capture space to the axes of the eye then, z forward
    float4 keepTangents;
    float2 keepSize;          // texels
    float keepGlide;          // share of the light then in an estimate now. 0: no memory
    float keepFade;           // the same for light the game showed, and what is left of that certainty
    float keepReuse;          // 1: what is known is taken as it is, nothing is estimated in this pair
    float3 keepSpare;
};
Texture2D<float4> keptLight:register(t38);
Texture2D<float2> keptDepth:register(t39); // depth, and how far inside the known light it lies
static float recalledInside=0;
static float3 keptWhy=0; // rig view: memory, measured now, an earlier picture
static float4 keptNow=0; // what this pixel leaves for the next scene
float3 lightRatio(float3 raw,float3 lit) {
    return clamp(log2((max(lit,0)+.006)/(max(raw,0)+.006)),-8,8);
}
float4 recallLight(float3 hit,float slack) {
    if(keepGlide<=0) return 0;
    float4 p=float4(hit.xy,-hit.z,1);
    float3 v=float3(dot(keepX,p),dot(keepY,p),dot(keepZ,p));
    if(!(v.z>.08)) return 0;
    float2 uv=(v.xy/v.z-keepTangents.xz)/(keepTangents.yw-keepTangents.xz);
    uv.y=1-uv.y;
    if(!inside(uv)) return 0;
    // The sparse pass samples actual full-resolution pixel centres,
    // e.g. 0.5, 2.5, 4.5. Treating them as the centres of an image
    // half the size offsets the shadows by half a pixel and stretches
    // them on odd-sized eyes. Invert the exact grid used by LIGHT_HALF.
    // The separate history pass really does average 2x2 footprints.
    float stepSize=max(keepSpare.z,1);
    float2 from=keepSpare.z>0 ?
        (uv*targetSize-.5-floor((stepSize-1)*.5))/stepSize : uv*keepSize-.5;
    int2 base=int2(floor(from));
    float2 f=from-base;
    float allowed=.012+min(.10,4*slack);
    float4 sum=0;
    float total=0,within=0;
    [unroll] for(int i=0;i<4;++i) {
        int2 delta=int2(i&1,i>>1);
        int2 at=clamp(base+delta,0,int2(keepSize)-1);
        float2 w=lerp(1-f,f,float2(delta));
        float4 t=keptLight.Load(int3(at,0));
        float2 there=keptDepth.Load(int3(at,0));
        float share=(t.a>0 && abs(there.x*v.z/.08-1)<allowed) ? w.x*w.y : 0;
        sum+=t*share;
        within+=there.y*share;
        total+=share;
    }
    recalledInside=total>.12 ? within/total : 0;
    return total>.12 ? sum/total : 0;
}
// This eye's plain material, under the lamps and the sun of the game where
// their records are known. Only for pixels that need an estimate.
float3 plainAt(Receiver r,int2 at) {
    float3 material=max(0,eyeMaterial.Load(int3(at,0)).rgb);
    [branch] if(lightKnown() && dot(r.hit,r.hit)<lightEnds()*lightEnds())
        material=underLight(material,eyeLight(r.hit,-r.normal,at),length(r.hit));
    return material;
}
float3 lightBy(float3 raw,float3 ratio) {return saturate((max(raw,0)+.006)*exp2(ratio)-.006);}
// `shown`: how surely the game's picture gave `lit`, now or in the last
// moments (`late`). A picture of another moment has finer detail than the
// memory, which would come and go with it: it only teaches the memory.
float3 rememberLight(Receiver r,float3 raw,float3 lit,float shown,bool late) {
    [branch] if(keepSpare.y<=0) return lit;
    float3 now=lightRatio(raw,lit);
    float4 then=recallLight(r.hit,dot(abs(r.slope),1));
    keptWhy=float3(saturate((then.a-.01)/.99),late?0:shown,late?shown:recalledInside);
    if(then.a<=0) {
        keptNow=float4(now,.01+.99*shown);
        return lit;
    }
    float sure=saturate((then.a-.01)/.99);
    // Light once measured outlasts an estimate. Light measured now replaces
    // an estimate within a moment, and earlier measured light at once.
    // Both shares are of the time since the last scene, for they add up
    // from scene to scene.
    // Where the known light ends beside an estimate it passes softly.
    float keep=lerp(lerp(keepGlide,keepFade,min(sure,recalledInside)),keepGlide*(1-sure),shown);
    if(late) keep=keepGlide;
    sure*=keepFade;
    now=lerp(now,then.rgb,keep);
    keptNow=float4(now,.01+.99*max(shown,sure));
    return lightBy(raw,now);
}
// Halve what a pair left, on one surface.
Texture2D<float4> leftLight:register(t40);
struct KeptLight {float4 light:SV_Target0;float2 depth:SV_Target1;};
KeptLight keepLight(float4 p:SV_Position) {
    int2 corner=int2(p.xy)*2;
    float4 t[4];float d[4];
    float best=0;
    [unroll] for(int i=0;i<4;++i) {
        int2 at=min(corner+int2(i&1,i>>1),int2(targetSize)-1);
        t[i]=leftLight.Load(int3(at,0));d[i]=nativeDepth.Load(int3(at,0));
        if(t[i].a>0) best=max(best,d[i]);
    }
    KeptLight o=(KeptLight)0;
    float n=0;
    [unroll] for(int k=0;k<4;++k) if(best>0 && t[k].a>0 && d[k]>best*.98) {o.light+=t[k];o.depth.x+=d[k];n+=1;}
    if(n<=0) return o;
    o.light/=n;o.depth.x/=n;
    // The share of known light around here on the same surface: half at the
    // border, which counts as nothing, and all of it 48 pixels inside.
    // Squared, so that it begins without a kink.
    float known=0,seen=0;
    [branch] if(o.light.a>.02) [loop] for(int m=0;m<40;++m) {
        float turn=(m%10)*.628319+(m/10)*.0785398;
        int2 at=corner+int2(round((12+12*(m/10))*float2(cos(turn),sin(turn))));
        if(any(at<0) || any(at>=int2(targetSize))) continue;
        float a=leftLight.Load(int3(at,0)).a,z=nativeDepth.Load(int3(at,0));
        if(!(a>0 && abs(z-o.depth.x)<.08*o.depth.x)) continue;
        known+=saturate((a-.01)/.99);seen+=1;
    }
    float within=seen>0 ? saturate(2*known/seen-1) : 0;
    o.depth.y=within*within;
    return o;
}
)hlsl"
