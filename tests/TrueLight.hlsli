R"hlsl(
// The game lights a frame by adding up lamps, each a record of a few numbers,
// on top of the sun with its shadow maps and the sky. The same sum can be
// done for any place, seen by the game's camera or not.
//
// Everything below works with ratios of finished colour to plain material.
// With that material first lit by this sum, the ratio has only haze, gloss
// and the lamps of rare kinds left in it: nearly the same all around, so
// carrying it to a hidden place no longer drags light and shadow along.
cbuffer TrueLight:register(b6) {
    float4 trueRight,trueUp,trueForward; // w: game units per metre, neutral light, 1 when in use
    float4 trueCamera;                   // w: number of lamps
    float4 trueSky[3];
    float4 trueSun,trueSunColour,trueSunRay; // w of the colour: carry what is not explained; of the ray: how dark a shadow is
    float4 trueCascade[12];
    float4 trueCentre[4];                    // w of the first: where all this ends, metres
    float4 trueReach,trueBias,trueSpread;    // spread: xy, number of cascades, 1 when the maps are known
    float4 trueGrid[2];                      // corner in game units, size of a cell
    float4 trueFar[3];                       // the coarse map of everything farther away
    float4 trueAtlas;                        // share of the height the near maps take, 1 with the coarse one, size of its part
};
struct TrueLamp {float3 position;float reach;float3 colour;float fall;float3 axis;float open;};
StructuredBuffer<TrueLamp> trueLamps:register(t42);
StructuredBuffer<uint4> trueCells:register(t43); // which lamps reach a cell, two grids of 32 x 32 x 16
Texture2D<float> trueShadow:register(t44);
Texture2D<float4> trueSeen:register(t45);        // the game's own light picture
SamplerComparisonState trueCompare:register(s11);
float farReaches(float4 at) {
    if(trueAtlas.y<=0) return 1;
    float2 uv=float2(dot(at,trueFar[0]),dot(at,trueFar[1]));
    if(any(uv<0) || any(uv>1)) return 1;
    float z=saturate(dot(at,trueFar[2]));
    uv=clamp(uv,.5/1024,1-.5/1024)*trueAtlas.zw+float2(0,trueAtlas.x);
    float mean=trueShadow.SampleLevel(skyLinear,uv,0);
    if(z<mean) return 1;
    float spread=trueShadow.SampleLevel(skyLinear,uv+float2(trueAtlas.z,0),0);
    float var=min(spread*spread+5e-6,1),away=mean-z;
    return saturate((var/(var+away*away)-.4)*1.666667);
}
float sunReaches(float3 p) {
    float4 at=float4(p,1);
    float3 ray=normalize(trueSunRay.xyz);
    int count=int(trueSpread.z),k=0;
    float away=0;
    [loop] for(;k<count;++k) {
        float3 off=p-trueCentre[k].xyz;
        away=length(off-ray*dot(ray,off));
        if(away<=trueReach[k]) break;
    }
    if(k>=count) return farReaches(at);
    // The next map takes over softly towards the edge of this one.
    float inner=.5*trueReach[k],blend=saturate((away-inner)/inner);
    blend=dot(trueCamera.xyz-trueCentre[k].xyz,p-trueCentre[k].xyz)<0 ? blend*blend*(3-2*blend) : 0;
    float result=0;
    [loop] for(int j=0;j<2;++j) {
        float share=j?blend:1-blend;
        if(share<=0) continue;
        int m=k+j;
        if(m>=count) {result+=share*farReaches(at);continue;}
        float2 uv=float2(dot(at,trueCascade[3*m]),dot(at,trueCascade[3*m+1]));
        float z=saturate(dot(at,trueCascade[3*m+2]))-trueBias[m];
        float lit=0;
        [unroll] for(int i=0;i<9;++i) {
            float2 o=float2(i%3,i/3)-1;
            lit+=trueShadow.SampleCmpLevelZero(trueCompare,(uv+o*trueSpread.xy)*float2(1,trueAtlas.x),z)*(o.x?1:2)*(o.y?1:2)/16.;
        }
        result+=share*lit;
    }
    return result;
}
// hit and normal in the space of the captured camera, metres.
float3 trueLight(float3 hit,float3 normal) {
    float3 n=normalize(normal.x*trueRight.xyz+normal.y*trueUp.xyz-normal.z*trueForward.xyz);
    float3 p=trueCamera.xyz+(hit.x*trueRight.xyz+hit.y*trueUp.xyz-hit.z*trueForward.xyz)*trueRight.w;
    float4 plane=float4(n,1);
    float3 light=float3(dot(trueSky[0],plane),dot(trueSky[1],plane),dot(trueSky[2],plane));
    float facing=saturate(dot(trueSun,plane));
    [branch] if(facing>0) {
        float reaches=trueSpread.w>0 ? sunReaches(p) : 1;
        reaches=trueSunRay.w>=0 ? (1-trueSunRay.w)*reaches : 1-(1-reaches)*(1+trueSunRay.w);
        light+=trueSunColour.rgb*(facing*reaches);
    }
    uint4 mask=0;
    [branch] if(trueCamera.w>0) {
        [loop] for(int g=0;g<2;++g) {
            int3 cell=int3(floor((p-trueGrid[g].xyz)/trueGrid[g].w));
            if(any(cell<0) || any(cell>=int3(32,32,16))) continue;
            mask=trueCells[g*16384+cell.x+32*(cell.y+32*cell.z)];
            break;
        }
    }
    [loop] for(int w=0;w<4;++w) {
        uint bits=mask[w];
        [loop] while(bits) {
            uint b=firstbitlow(bits);
            bits&=bits-1;
            TrueLamp l=trueLamps[32*w+b];
            float3 to=l.position-p;
            float far=length(to);
            light+=l.colour*(saturate((l.reach-far)*l.fall)*saturate(dot(to,n)/max(far,1e-3))*
                             saturate(l.open-dot(to,l.axis)/max(far,1e-3)));
        }
    }
    // The game adds this up in a picture that ends at one.
    return saturate(light);
}
// The game mixes its haze into the material itself, and no lamp lights the
// haze. How much of a material's colour still follows the light is measured
// by distance, from the places the game does show (clearCount), three steps
// to a doubling from 10 m on.
StructuredBuffer<float> trueClear:register(t46);
static const int CLEAR_STEPS=24;
float clearStep(float metres) {return 3*log2(max(metres,1e-3)/10);}
float clearShare(float metres) {
    float at=clearStep(metres)-.5;
    int i=int(floor(at));
    return lerp(trueClear[clamp(i,0,CLEAR_STEPS-1)],trueClear[clamp(i+1,0,CLEAR_STEPS-1)],at-i);
}
// Far away the sum misses more of what the game shows (gloss, baked light, a
// border of a shadow map), by day visibly so from about 200 m on. In two places
// it was clearly better up to 120 m. Between 90 and 140 m it hands over to the
// light carried from the neighbours, on the shown and the hidden side alike, so
// that there is no edge. Beyond that nothing of it is worked out.
float lightEnds() {return trueCentre[0].w;} // 140 m, or never (live switch near-light)
float lightReach(float metres) {return 1-smoothstep(.64*lightEnds(),lightEnds(),metres);}
// A plain material under this light instead of the even one it was drawn in.
float3 underLight(float3 raw,float3 light,float metres) {
    float3 c=encodeRGB(max(raw,0))*(1+clearShare(metres)*lightReach(metres)*(light/trueUp.w-1));
    return lerp(c/12.92,pow(max((c+.055)/1.055,0),2.4),step(.04045,c));
}
bool lightKnown() {return trueForward.w>0;}
float gameDistance(int2 at,float depth) {
    return length(float3(((at+.5)/sourceSize*2-1)*lens,1))*depth*zFar;
}
// finished = plain * (1 + share * (light - 1)): both sums of that fit.
RWStructuredBuffer<int> clearSums:register(u0);
RWStructuredBuffer<float2> clearPast:register(u1);
RWStructuredBuffer<float> clearResult:register(u2);
[numthreads(8,8,1)]
void clearCount(uint3 id:SV_DispatchThreadID) {
    int2 at=int2(id.xy)*8+4;
    if(any(at>=int2(sourceSize))) return;
    float depth=sourceDepth.Load(int3(at,0));
    if(!(depth>0 && depth<.998)) return;
    float metres=gameDistance(at,depth);
    int k=int(floor(clearStep(metres)));
    if(k<0 || k>=CLEAR_STEPS) return;
    int2 dst=int2((at+.5)/sourceSize*targetSize);
    float d=nativeDepth.Load(int3(dst,0));
    if(!(d>0 && abs(d*depth*zFar-.08)<.0008)) return;
    float3 plain=encodeRGB(max(eyeMaterial.Load(int3(dst,0)).rgb,0));
    float3 seen=world.Load(int3(at,0)).rgb;
    float3 light=trueSeen.Load(int3(at,0)).rgb/trueUp.w;
    if(!all(isfinite(seen+plain)) || min(plain.r,min(plain.g,plain.b))<.02 || max(seen.r,max(seen.g,seen.b))>.97) return;
    float3 x=plain*(light-1),y=seen-plain;
    if(any(abs(x)>1)) return;
    int ignored;
    InterlockedAdd(clearSums[2*k],int(round(4096*dot(x,y))),ignored);
    InterlockedAdd(clearSums[2*k+1],int(round(4096*dot(x,x))),ignored);
}
// Over about the last ten scenes, so that a figure walking by does not move
// the haze. Farther away is never clearer, and what nothing shows follows
// the nearest distance that is known.
[numthreads(1,1,1)]
void clearResolve() {
    float before=1;
    [loop] for(int k=0;k<CLEAR_STEPS;++k) {
        float2 now=float2(clearSums[2*k],clearSums[2*k+1])/4096;
        float2 past=(mode!=0 ? clearPast[k]*.9 : 0)+now;
        clearPast[k]=past;
        clearSums[2*k]=clearSums[2*k+1]=0;
        before=clamp((past.x+.5*before)/(past.y+.5),0,min(1,before+.03));
        clearResult[k]=before;
    }
}
)hlsl"
