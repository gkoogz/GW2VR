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
    // colour.w selects the direction used when measuring unexplained light
    // (0 off, 1 neutral replay grid, 2 GW2 grid). ray.w is shadow strength.
    float4 trueSun,trueSunColour,trueSunRay;
    float4 trueCascade[12];
    float4 trueCentre[4];                    // w: [0] reach in metres, [1] atlas width in texels
    float4 trueReach,trueBias,trueSpread;    // spread: xy, number of cascades, 1 when the maps are known
    float4 trueGrid[2];                      // corner in game units, size of a cell
    float4 trueFar[3];                       // the coarse map of everything farther away
    float4 trueAtlas;                        // near UV scale, first row of the world map, SunShadow::Address
};
struct TrueLamp {
    float3 position;float reach;float3 colour;float fall;float3 axis;float open;
    float4 tile;       // top left and extent in the private pattern atlas
    float4 u,v,w;      // world to lamp, independent of both viewing cameras
};
StructuredBuffer<TrueLamp> trueLamps:register(t42);
Texture2D<float4> lampPatterns:register(t48);
Texture2D<float4> eyeNormals:register(t49);     // the surviving eye samples, world-space RGB
StructuredBuffer<uint4> trueCells:register(t43); // which lamps reach a cell, two grids of 32 x 32 x 16
Texture2D<float> trueShadow:register(t44);
Texture2D<float4> trueSeen:register(t45);        // the game's own light picture
SamplerComparisonState trueCompare:register(s11);
// The two halves hold the mean depth and standard deviation. Wrap each tap
// inside its own tile and filter the two original moments, as the game does.
// Interpolating deviation directly loses the variance between adjacent texels.
float2 worldMoments(int2 pixel) {
    int2 q=(pixel & 1023)+int2(0,int(trueAtlas.z));
    float mean=trueShadow.Load(int3(q,0));
    float spread=trueShadow.Load(int3(q+int2(1024,0),0));
    return float2(mean,mean*mean+spread*spread);
}
float farReaches(float4 at) {
    if(trueAtlas.w<=0) return 1;
    float2 uv=float2(dot(at,trueFar[0]),dot(at,trueFar[1]));
    if(trueAtlas.w==1 && (any(uv<0) || any(uv>1))) return 1;
    uv=trueAtlas.w==2 ? frac(uv) : clamp(uv,.5/1024,1-.5/1024);
    float2 texel=uv*1024-.5;
    int2 q=int2(floor(texel));
    float2 w=frac(texel);
    float2 m=lerp(lerp(worldMoments(q),worldMoments(q+int2(1,0)),w.x),
                  lerp(worldMoments(q+int2(0,1)),worldMoments(q+int2(1,1)),w.x),w.y);
    float z=saturate(dot(at,trueFar[2]));
    if(z<m.x) return 1;
    float var=min(max(m.y-m.x*m.x,0)+5e-6,1),away=m.x-z;
    return saturate((var/(var+away*away)-.4)*1.666667);
}
float sunReaches(float3 p) {
    float4 at=float4(p,1);
    float3 ray=normalize(trueSunRay.xyz);
    int count=int(trueSpread.z);
    float remaining=1,result=0;
    // A headset can see behind the source camera. The game starts its
    // long fade only on the forward hemisphere. Using that law alone
    // drops the entire rear shadow in one step at the outer radius.
    // Fade the uncovered fraction into successively coarser maps. Each
    // contribution is zero with zero slope at that map's boundary.
    [loop] for(int m=0;m<count;++m) {
        float3 off=p-trueCentre[m].xyz;
        float away=length(off-ray*dot(ray,off));
        float radius=trueReach[m];
        if(!(away<radius)) continue;
        float3 axis=trueCentre[m].xyz-trueCamera.xyz;
        float width=max(1.e-5,.01*radius*length(axis));
        float forward=dot(axis,axis)>1.e-10 ? smoothstep(-width,width,dot(axis,off)) : 0;
        float radial=away/radius;
        float blend=lerp(smoothstep(.9,1,radial),smoothstep(.5,1,radial),forward);
        float share=remaining*(1-blend);
        remaining*=blend;
        float2 uv=float2(dot(at,trueCascade[3*m]),dot(at,trueCascade[3*m+1]));
        float z=saturate(dot(at,trueCascade[3*m+2]))-trueBias[m];
        // The comparison sampler clamps to the texture. A cascade is a
        // tile within that texture. Its neighbour and the far atlas
        // below it have unrelated depth values. Contain even the linear
        // part of the footprint within the selected tile.
        float2 tile=float2(count,1);
        float2 inset=.5/max(float2(trueCentre[1].w,trueAtlas.z),1);
        float2 lower=float2(m,0)/tile+inset;
        float2 upper=float2(m+1,1)/tile-inset;
        float lit=0;
        [unroll] for(int i=0;i<9;++i) {
            float2 o=float2(i%3,i/3)-1;
            float2 address=clamp(uv+o*trueSpread.xy,lower,upper)*trueAtlas.xy;
            lit+=trueShadow.SampleCmpLevelZero(trueCompare,address,z)*(o.x?1:2)*(o.y?1:2)/16.;
        }
        result+=share*lit;
        if(remaining<=0) return result;
    }
    return result+remaining*farReaches(at);
}
// Hit in capture space (metres), shading normal in the game's world axes.
float3 gameNormal(float3 normal) {
    return normal.x*trueRight.xyz+normal.y*trueUp.xyz-normal.z*trueForward.xyz;
}
float3 lightAtPoint(float3 hit,float3 n,out float3 shadowable) {
    shadowable=0;
    float3 p=trueCamera.xyz+(hit.x*trueRight.xyz+hit.y*trueUp.xyz-hit.z*trueForward.xyz)*trueRight.w;
    float4 plane=float4(n,1);
    float3 light=float3(dot(trueSky[0],plane),dot(trueSky[1],plane),dot(trueSky[2],plane));
    float facing=saturate(dot(trueSun,plane));
    [branch] if(facing>0) {
        float reaches=trueSpread.w>0 ? sunReaches(p) : 1;
        reaches=trueSunRay.w>=0 ? (1-trueSunRay.w)*reaches : 1-(1-reaches)*(1+trueSunRay.w);
        light+=trueSunColour.rgb*(facing*reaches);
        // How much darker can this exact ray get from losing direct sun?
        // Ambient light, the floor of a shadow and lamps are not removable.
        shadowable=trueSunColour.rgb*(facing*max(0,reaches-saturate(-trueSunRay.w)));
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
            float strength=saturate((l.reach-far)*l.fall)*saturate(dot(to,n)/max(far,1e-3))*
                           saturate(l.open-dot(to,l.axis)/max(far,1e-3));
            float3 emission=l.colour*strength;
            [branch] if(strength>0 && l.tile.z>0) {
                float4 at=float4(p,1);
                float divisor=dot(at,l.w);
                float2 uv=float2(dot(at,l.u),dot(at,l.v))/(abs(divisor)>1e-6?divisor:1e-6);
                // Match the source clamp without filtering an adjacent pattern.
                uv=clamp(uv,.5/256,1-.5/256)*l.tile.zw+l.tile.xy;
                emission*=lampPatterns.SampleLevel(skyLinear,uv,0).rgb;
            }
            light+=emission;
        }
    }
    // The game adds this up in a picture that ends at one. In saturated
    // channels the available contrast can be smaller than the sun term.
    shadowable=saturate(light)-saturate(light-shadowable);
    return saturate(light);
}
)hlsl"
R"hlsl(
float3 trueLight(float3 hit,float3 normal) {
    float3 ignored;
    return lightAtPoint(hit,normalize(gameNormal(normal)),ignored);
}
float3 shadingDirection(float3 normal,int2 at,out bool valid) {
    // Shading normals are independent of the visible triangle's slope.
    // Never use them to decide visibility or surface correspondence.
    float3 fromPass=eyeNormals.Load(int3(at,0)).rgb*2-1;
    float len=dot(fromPass,fromPass);
    // Quantising a unit direction to UNORM8 changes squared length by
    // less than .014. A clear texel or absent resource decodes to length² 3.
    valid=abs(len-1)<.02;
    return normalize(valid ? fromPass : gameNormal(normal));
}
float3 eyeLight(float3 hit,float3 normal,int2 at) {
    bool valid;
    float3 ignored;
    return lightAtPoint(hit,shadingDirection(normal,at,valid),ignored);
}
// Only the unexplained part of the measurement is shared between
// surfaces. Visibility at a blade or a railing can change with the ray.
// The eye already evaluates the shadow atlas at its own actual hit.
float3 measureIllumination(float3 hit,float3 normal,int2 at,inout float3 observed) {
    bool valid;
    float3 shadowable;
    float3 estimate=lightAtPoint(hit,shadingDirection(normal,at,valid),shadowable);
    if(valid && trueSunColour.w>1.5 && trueSpread.z>0) {
        float3 missing=estimate-observed;
        // Nearest point on the segment from full local light to shade.
        // Only attribute a loss to the sun if its colour AND strength
        // agree. Leave additional light and unrelated changes in place.
        float part=saturate(dot(missing,shadowable)/max(1.e-8,dot(shadowable,shadowable)));
        float3 loss=shadowable*part;
        float3 left=missing-loss;
        float error=dot(left,left)/(.0001+dot(missing,missing));
        observed+=loss*(1-smoothstep(.01,.0625,error));
    }
    return estimate;
}
// The game mixes its haze into the material itself, and no lamp lights the
// haze. How much of a material's colour still follows the light is measured
// by distance, from the places the game does show (clearCount), three steps
// to a doubling from 10 m on.
// x = share affected by lighting, y = that share times exposure.
// The exposure belongs to the scene, independent of any one lens edge.
StructuredBuffer<float2> trueClear:register(t46);
static const int CLEAR_STEPS=24;
float clearStep(float metres) {return 3*log2(max(metres,1e-3)/10);}
float2 clearShare(float metres) {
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
    float2 response=clearShare(metres);
    float3 c=encodeRGB(max(raw,0))*(1+lightReach(metres)*(response.y*light/trueUp.w-response.x));
    return lerp(c/12.92,pow(max((c+.055)/1.055,0),2.4),step(.04045,c));
}
bool lightKnown() {return trueForward.w>0;}
float gameDistance(int2 at,float depth) {
    return length(float3(((at+.5)/sourceSize*2-1)*lens,1))*depth*zFar;
}
// A haze-only fit assumes the neutral image already has the right exposure.
// When that is false it turns a common multiplier into a different error on
// opposite sides of each shadow. Fit the two quantities independently.
// With p the neutral material, b=p*light, x=b-p, y=finished-p,
// y = q*x + q*(exposure-1)*b. Five inner products suffice for both fits.
RWStructuredBuffer<int> clearSums:register(u0);
RWStructuredBuffer<float> clearPast:register(u1);
RWStructuredBuffer<float2> clearResult:register(u2);
static const int terms=5;
// Close to a constant field the columns of the fit can be almost
// parallel. Rounding five large sums independently at ten bits creates
// fictitious contrast. Split each product into signed high and low parts.
// At most 1024^2 blocks at 8192 square. Per block at most 1024 and 512
// in magnitude respectively, both safely in signed 32-bit atomics.
static const int radix=1024;
[numthreads(8,8,1)]
void clearCount(uint3 id:SV_DispatchThreadID) {
    int2 at=int2(id.xy)*8+4;
    if(any(at>=int2(sourceSize))) return;
    float depth=sourceDepth.Load(int3(at,0));
    if(!(depth>0 && depth<.998)) return;
    float metres=gameDistance(at,depth);
    int k=max(0,int(floor(clearStep(metres))));
    if(k>=CLEAR_STEPS) return;
    int2 dst=int2((at+.5)/sourceSize*targetSize);
    float d=nativeDepth.Load(int3(dst,0));
    if(!(d>0 && abs(d*depth*zFar-.08)<.0008)) return;
    float3 plain=encodeRGB(max(eyeMaterial.Load(int3(dst,0)).rgb,0));
    float3 seen=world.Load(int3(at,0)).rgb;
    float3 light=trueSeen.Load(int3(at,0)).rgb/trueUp.w;
    if(!all(isfinite(seen+plain+light)) || min(plain.r,min(plain.g,plain.b))<.02 ||
       any(max(seen,plain)>.97) || max(seen.r,max(seen.g,seen.b))<.02) return;
    // Centre on the known response. For a perfect match the residual is
    // exactly zero, including when the material has only a single colour.
    float3 b=plain*light,x=b-plain,y=seen-b;
    // Normalize by the energy of this material. A bright glint or one
    // unrelated emissive texture must not move the entire light field.
    float norm=rcp(dot(b,b)+dot(plain,plain)+.00065);
    // Black or clipped samples measure neither transmission nor exposure.
    // Downweight strong local differences using a common scale for RGB.
    // Only the actual reference view sees into this border. Reduce its
    // influence on the shared response smoothly as samples enter or leave
    // the view. The measured colour itself is still usable at the edge.
    float2 margin=1-abs(2*(at+.5)/sourceSize-1);
    float coverage=smoothstep(0,.2,min(margin.x,margin.y));
    float weight=coverage*norm/(1+16*dot(b-seen,b-seen)*norm);
    float products[5]={dot(x,x),dot(x,y),dot(x,b),dot(b,y),dot(b,b)};
    int ignored;
    [unroll] for(int j=0;j<terms;++j) {
        float v=clamp(weight*products[j],-1,1)*radix;
        int high=int(round(v));
        int low=int(round((v-high)*radix));
        InterlockedAdd(clearSums[2*(terms*k+j)],high,ignored);
        InterlockedAdd(clearSums[2*(terms*k+j)+1],low,ignored);
    }
}
// Over about the last ten scenes, so that a figure walking by does not move
// the haze. Farther away is never clearer, and what nothing shows follows
// the nearest distance that is known.
[numthreads(1,1,1)]
void clearResolve() {
    // First estimate one exposure from the well-lit foreground. Regularize
    // toward full transmission when a single flat colour cannot determine
    // both coefficients. Never condition exposure on the current eye.
    float nearSums[5]={0,0,0,0,0};
    [loop] for(int i=0;i<terms*CLEAR_STEPS;++i) {
        float now=(float(clearSums[2*i])+float(clearSums[2*i+1])/radix)/radix;
        float past=(mode!=0?clearPast[i]*.9:0)+now;
        clearPast[i]=past;
        clearSums[2*i]=0;
        clearSums[2*i+1]=0;
        if(i<terms*5) nearSums[i%terms]+=past; // through 31.75 metres
    }
    float crossTerm=nearSums[2]/max(.01,nearSums[4]);
    float variance=max(0,nearSums[0]-nearSums[2]*crossTerm);
    // y=(q-1)*x + q*(exposure-1)*b. In a uniform scene only the
    // brightness is identifiable. Do not infer haze from quantisation.
    float ridge=1+.0001*nearSums[4];
    float share=saturate(1+(nearSums[1]-nearSums[3]*crossTerm)/(variance+ridge));
    float adjustment=clamp((nearSums[3]+nearSums[2]*(1-share))/((nearSums[4]+1)*max(share,.4)),-.42,.62);
    float before=1;
    [loop] for(int k=0;k<CLEAR_STEPS;++k) {
        int start=terms*k;
        float xy=clearPast[start+1]+clearPast[start]+adjustment*(clearPast[start+3]+clearPast[start+2]);
        float xx=clearPast[start]+adjustment*(2*clearPast[start+2]+adjustment*clearPast[start+4]);
        before=clamp((xy+.5*before)/(max(0,xx)+.5),0,min(1,before+.03));
        clearResult[k]=float2(before,before*(1+adjustment));
    }
}
)hlsl"
