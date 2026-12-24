R"hlsl(
// Secondary support only for a surface that lacks nearby measurements.
// Index the *measured illumination ratio*, never RGB or an old eye image.
// A foreground card crossing an infinite tangent plane has a different
// normal and cannot train that plane. Quantise position in world space
// so a moving camera does not slide the bins along stationary geometry.
// Two banks of 26 directions, the unused centre, 160 offsets and
// ten stops of reference luminance. One frame shared by both eyes.
RWStructuredBuffer<int4> planeSums:register(u6);
StructuredBuffer<int4> planeLight:register(t22);
static const uint planeCount=27*160*10;
// The central direction has no normal. Reserve its first 26 entries
// for two colour moments at each of 13 distances. Use radial distance
// rather than camera Z so a head turn cannot change a mountain's bin.
// Only material observations that passed the two-way depth test train
// the profile. It is rebuilt with the neutral frame, shared by the eyes.
static const uint atmosphereBase=13*1600;
void addRange(uint index,int4 value) {
    InterlockedAdd(planeSums[index].x,value.x);
    InterlockedAdd(planeSums[index].y,value.y);
    InterlockedAdd(planeSums[index].z,value.z);
    InterlockedAdd(planeSums[index].w,value.w);
}
void measureAir(float distanceM,float3 observed) {
    if(distanceM<max(20,.10*zFar) || !all(isfinite(observed))) return;
    uint i=atmosphereBase+2*uint(round(12*saturate(distanceM/zFar)));
    // sqrt radiance approximates display contrast. At most 1024^2
    // observations, even if an entire 8K reference falls in one bin.
    float3 value=saturate(observed);
    addRange(i,int4(round(sqrt(value)*1792),1));
    addRange(i+1,int4(round(value*1792),0));
}
float4 airAt(float distanceM,bool bounds) {
    float cell=12*saturate(distanceM/zFar);
    int center=int(round(cell));
    float4 a=0;
    float3 b=0;
    [unroll] for(int j=-1;j<=1;++j) {
        int at=center+j;
        if(at<0 || at>12) continue;
        float d=abs(cell-at);
        float weight=d<=.5?.75-d*d:.5*(1.5-d)*(1.5-d);
        uint offset=atmosphereBase+2*at;
        a+=float4(planeLight[offset])*weight;
        b+=float3(planeLight[offset+1].xyz)*weight;
    }
    float scale=(1./1792)/max(1,a.w);
    float3 mean=a.rgb*scale;
    float3 variance=max(0,b*scale-mean*mean);
    float spread=max(variance.r,max(variance.g,variance.b));
    // A busy hillside with distinct materials is poor evidence of
    // airlight. Keep its native contrast until the observed surfaces
    // at that distance converge on a common colour.
    float support=smoothstep(4,28,a.w);
    if(bounds) return float4(sqrt(variance+.0001),support*smoothstep(.09,.22,distanceM/zFar));
    float confidence=support*(1-smoothstep(.001,.008,spread));
    return float4(mean*mean,confidence*smoothstep(.14,.80,distanceM/zFar));
}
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
    // Keep the signed distance until AFTER rounding to each bin. FXC
    // can fold frac(offset+80) to frac(offset) while still truncating
    // the biased sum for the index. Just below an integer, adding 80
    // can round up and send the entire weight to the next plane.
    return float2(offset,clamp(8+log2(.002+max(0,luma)),0,8.99));
}
// Light for a surface that no local, earlier or coplanar measurement
// describes. The second bank never uses its own centre entries. Group
// what the game showed by range in octaves, by elevation and by the six
// axis directions a surface can face. Fit colour = gain * texture + haze,
// because a plain mean gain turns dark trees behind blue air bright blue.
static const uint typicalBase=planeCount+atmosphereBase;
static const uint typicalFit=typicalBase+480;
static const int ranges=12,levels=4;
float2 typicalCell(float3 hit) {
    float far=max(length(hit),1e-3);
    float rise=dot(hit,float3(worldUp.xy,-worldUp.z))/far;
    return float2(clamp(log2(far)-1,0,ranges-1),1.5+1.5*clamp(2*rise,-1,1));
}
void observeTypical(uint2 i,float3 hit,float3 n,float3 light) {
    // At most 32768 samples keep the sums below in 32 bits.
    float2 grid=fieldSize();
    uint skip=max(1,uint(ceil(sqrt(grid.x*grid.y/32768))));
    if(any(i%skip)) return;
    float3 lit=saturate(ambientTiles.Load(int3(i,0)).rgb);
    float3 raw=saturate((lit+.006)*exp2(-light)-.006);
    int2 cell=int2(typicalCell(hit)+.5);
    uint at=typicalBase+uint(cell.x*levels+cell.y)*10;
    float3 normal=lightToWorld(n),part=normal*normal;
    [unroll] for(int k=0;k<3;++k) {
        float w=round(16*part[k]);
        if(w>0) addRange(at+2*k+(normal[k]<0?1:0),int4(round(light*w*64),w));
    }
    addRange(at+6,int4(round(raw*65535),1));
    float3 squared=lit*lit;
    addRange(at+7,int4(round(float4(lit,squared.r)*65535)));
    addRange(at+8,int4(round(float4(raw*lit,squared.g)*65535)));
    addRange(at+9,int4(round(float4(raw*raw,squared.b)*65535)));
}
// Fill every cell from its neighbours once per scene, so that a pixel
// needs no search and light changes gently from cell to cell.
[numthreads(48,1,1)]
void settleLight(uint3 id:SV_DispatchThreadID) {
    int range=id.x/levels,level=id.x%levels;
    float4 facing[6]={(float4)0,(float4)0,(float4)0,(float4)0,(float4)0,(float4)0},all6=0;
    float3 raw=0,lit=0,both=0,square=0,spread=0;
    float n=0,seen=0;
    [loop] for(int c=0;c<ranges*levels;++c) {
        float2 d=float2(c/levels-range,c%levels-level);
        float k=exp2(-1.5*d.x*d.x-d.y*d.y)+.002*exp2(-.5*d.x*d.x);
        uint at=typicalBase+uint(c)*10;
        [loop] for(int a=0;a<6;++a) {
            float4 e=float4(planeSums[at+a])*float4((1./64).xxx,1)*k;
            facing[a]+=e;all6+=e;
        }
        float w=k*planeSums[at+6].w;
        n+=w;seen+=w*(c/levels);
        raw+=k*float3(uint3(planeSums[at+6].xyz));
        lit+=k*float3(uint3(planeSums[at+7].xyz));
        both+=k*float3(uint3(planeSums[at+8].xyz));
        square+=k*float3(uint3(planeSums[at+9].xyz));
        spread+=k*float3(asuint(planeSums[at+7].w),asuint(planeSums[at+8].w),asuint(planeSums[at+9].w));
    }
    float scale=1/(65535*max(n,1e-4));
    raw*=scale;lit*=scale;both*=scale;square*=scale;spread*=scale;
    // Haze is what remains where the texture is black. It covers all
    // that is seen at a range, so nothing there can be darker. Varied
    // shadow nearby can imitate it. Allow it only over a real distance.
    float metres=exp2(range+1.);
    float3 plain=(lit+.002)/(raw+.002);
    float3 prior=.02*raw*raw+.00002;
    float3 gain=clamp((both-raw*lit+prior*plain*exp2(-metres/300))/(max(0,square-raw*raw)+prior),0,plain);
    float3 haze=max(0,min(lit-gain*raw,lit-sqrt(max(0,spread-lit*lit))))*(1-exp2(-metres*metres/1500));
    // The rest is light on the surface. Unseen sides rarely share the
    // full tint of the sun, so keep only part of it.
    gain=max(0,lit-haze)/(raw+.002);
    gain=lerp(dot(gain,float3(.2126,.7152,.0722)),gain,.65);
    // Beyond the farthest measurement the same air only gets thicker
    // and approaches the mean colour seen there, never a brighter one.
    float3 clear=saturate(1-haze/max(lit,1e-4));
    float further=max(1,metres/exp2(seen/max(n,1e-4)+1.25));
    float3 through=pow(max(clear,1e-3),further);
    gain*=through/max(clear,1e-3);
    haze=further>1?lit*(1-through):haze;
    uint to=typicalFit+id.x*8;
    [loop] for(int f=0;f<6;++f) {
        float3 delta=facing[f].rgb/max(1,facing[f].w)-all6.rgb/max(1,all6.w);
        delta*=facing[f].w/(facing[f].w+64);
        planeSums[to+f]=asint(float4(clamp(delta,-1.5,1.5),0));
    }
    planeSums[to+6]=asint(float4(gain,smoothstep(.05,2,n)));
    planeSums[to+7]=asint(float4(haze,0));
}
// Returns stops for the caller's exposure, haze included.
float4 typicalLight(float3 hit,float3 n,float3 raw) {
    float2 cell=min(typicalCell(hit),float2(ranges,levels)-1.001);
    float3 normal=lightToWorld(n),part=normal*normal;
    float3 delta=0,haze=0;
    float4 gain=0;
    [unroll] for(int j=0;j<4;++j) {
        int2 corner=int2(j&1,j>>1);
        float2 w=lerp(1-frac(cell),frac(cell),float2(corner));
        float weight=w.x*w.y;
        int2 c=int2(cell)+corner;
        uint at=typicalFit+uint(c.x*levels+c.y)*8;
        gain+=weight*asfloat(planeLight[at+6]);
        haze+=weight*asfloat(planeLight[at+7].xyz);
        [unroll] for(int k=0;k<3;++k)
            delta+=weight*part[k]*asfloat(planeLight[at+2*k+(normal[k]<0?1:0)].xyz);
    }
    float3 color=raw*gain.rgb*exp2(delta)+haze;
    return float4(log2((color+.006)/(raw+.006)),gain.a);
}
void observePlane(uint3 i,bool refine) {
    if(any(i.xy>=uint2(fieldSize()))) return;
    float4 light=gainTiles.Load(int3(i.xy,0));
    if(light.w<=0) return;
    float4 surface=receiverTiles.Load(int3(i.xy,0));
    float3 hit=light.w*fieldRay(i.xy);
    if(!refine) measureAir(length(hit),ambientTiles.Load(int3(i.xy,0)).rgb);
    else observeTypical(i.xy,hit,surface.xyz,light.rgb);
    uint base;float alignment;
    float2 cell=planeCoords(hit,surface.xyz,surface.w,base,alignment);
    if(alignment<.94 || cell.x< -80 || cell.x>=79) return;
    uint index=base+uint(int(floor(cell.x+.5))+80)*10+uint(cell.y+.5);
    if(!refine) {
        addRange(index,int4(round(light.rgb*256),1));
        return;
    }
    // This estimate illuminates the *unseen* continuation of a plane.
    // Keep a highlight or a tight shadow from setting the brightness
    // of a whole road as it crosses the lens. One bounded reweighting
    // in stops, with a common weight across channels to preserve tint.
    int4 coarse=planeSums[index];
    float3 delta=light.rgb-coarse.rgb/(256.*max(1,coarse.w));
    float w=round(512./(1.+dot(delta,delta)/3.));
    // At 8192 square, even 1024^2 samples all in one cell at 3.5
    // stops with full weight sum to 1879048192, below INT_MAX.
    addRange(planeCount+index,int4(round(light.rgb*w),w));
}
[numthreads(8,8,1)]
void reducePlanes(uint3 i:SV_DispatchThreadID) {
    observePlane(i,false);
}
[numthreads(8,8,1)]
void refinePlanes(uint3 i:SV_DispatchThreadID) {
    observePlane(i,true);
}
float4 planeEstimate(float3 hit,float3 normal,float3 raw) {
    uint base;float alignment;
    float2 cell=planeCoords(hit,normal,dot(raw,float3(.2126,.7152,.0722)),base,alignment);
    if(alignment<.94 || cell.x< -80 || cell.x>=79) return 0;
    float2 lower=floor(cell);
    uint index=planeCount+base+uint(int(lower.x)+80)*10+uint(lower.y);
    float2 w=cell-lower;
    float4 a=lerp(float4(planeLight[index]),float4(planeLight[index+1]),w.y);
    float4 b=lerp(float4(planeLight[index+10]),float4(planeLight[index+11]),w.y);
    float4 result=lerp(a,b,w.x);
    float support=smoothstep(.94,.99,alignment)*smoothstep(2,20,result.w/512.);
    return float4(result.rgb/max(1,result.w),support);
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
        // A tap on the edge of an earlier frustum can still have high
        // bilinear support. Dropping that tap at the next pixel etches
        // the old frustum onto a continuous floor. Fade its confidence
        // in angle space, handing the remainder to overlapping views or
        // the current surface fit. Use the distance to the *donor's*
        // side planes so both eyes give a world point the same weight.
        float3 direction=normalize(old);
        float2 edge=min(uv,1-uv)*(-direction.z)*
                    rsqrt(.25+view.projection.xy*view.projection.xy);
        float quality=smoothstep(.08,.125,abs(dot(direction,expected)))*
                      smoothstep(0,.075,min(edge.x,edge.y));
        if(quality==0) continue;
        // Whole tiles drop out where that camera saw another surface in
        // front. Their outline is a staircase. Count the tiles on this
        // surface with a kernel six tiles wide and let the view fade
        // before it runs dry. The colour still comes from the inner four.
        float covered=0,whole=0;
        [loop] for(int row=0;row<3;++row) {
            [unroll] for(int k=0;k<3;++k) {
                float2 corner=floor(cell)+2*float2(k,row)-2;
                float4 far=oldGains.GatherAlpha(skyLinear,float3((corner+1)/fieldSize(),view.projection.z));
                float4 x=corner.x+float4(0,1,1,0),y=corner.y+float4(1,1,0,0);
                float4 dx=x-cell.x,dy=y-cell.y;
                float4 w=saturate(1-dx*dx/9)*saturate(1-dy*dy/9);
                w*=w;
                x=(clamp(x,0,fieldSize().x-1)+.5)/fieldSize().x-.5;
                y=(clamp(y,0,fieldSize().y-1)+.5)/fieldSize().y-.5;
                float4 gap=abs(far*(x*expected.x/view.projection.x+y*expected.y/view.projection.y-expected.z)-dot(old,expected));
                covered+=dot(w,(far>0)*(1-smoothstep(1,3,gap/(.016+.0025*far))));
                whole+=dot(w,1);
            }
        }
        covered/=whole;
        quality*=smoothstep(.42,.8,covered);
        if(quality==0) continue;
        float4 sum=0;
        float present=0;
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
            float weight=w.x*w.y*(1-smoothstep(.4*epsilon,epsilon,error));
            present+=weight;
            weight*=smoothstep(.95,.995,facing)*(1-smoothstep(.16,.5,material));
            sum+=float4(t.rgb,1)*weight;
        }
        // Missing tiles are already in the wide fade. Here only tiles
        // that disagree in direction or material lower the confidence.
        float support=quality*smoothstep(.04,.72,sum.w/max(present,.25))*(1-smoothstep(1450,3200,view.projection.w));
        light+=sum.rgb*(remain*support/max(sum.w,1e-6));
        remain*=1-support;
        if(remain<.01) break;
    }
    return float4(light,1-remain);
}
)hlsl"
