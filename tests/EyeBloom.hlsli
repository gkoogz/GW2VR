R"hlsl(
// Measure light spread after the game has drawn all its surfaces.
// Source pixels are in display codes. The eye texture decodes to linear.
Texture2D<float4> colour : register(t0);
Texture2D<float4> post : register(t1);
Texture2D<float4> reference : register(t2);
Texture2D<float4> unlit : register(t3);
Texture2D<float4> previousFit : register(t4);
SamplerState bilinear : register(s0);
RWTexture2D<float4> result : register(u0);

float3 encoded(float3 c) {
    c=saturate(c);
    return c<=.0031308 ? 12.92*c : 1.055*pow(c,1./2.4)-.055;
}
// A compact optical point spread, trained on pairs of ungraded and final
// game frames. It is a predictor. Its contribution to the picture is zero
// unless this scene shows the corresponding spatial change.
void energy(uint2 p,bool eye) {
    uint2 dims;
    result.GetDimensions(dims.x,dims.y);
    if(any(p>=dims)) return;
    if(eye && previousFit.Load(int3(0,0,0)).x<=0) {result[p]=0;return;}
    float3 sum=0;
    [unroll] for(int j=0;j<5;++j) [unroll] for(int i=0;i<5;++i) {
        float3 c=colour.SampleLevel(bilinear,(p+(float2(i,j)+.5)/5.)/dims,0).rgb;
        if(eye)c=encoded(c);
        sum+=c*dot(c,float3(.19,.74,.07));
    }
    result[p]=float4(sum*(1./25),1);
}
[numthreads(8,8,1)]
void gameLight(uint3 id:SV_DispatchThreadID) {energy(id.xy,false);}
[numthreads(8,8,1)]
void eyeLight(uint3 id:SV_DispatchThreadID) {energy(id.xy,true);}

// Filter in the low resolution optical field. The coefficients integrate
// to one. A tile reads the entire halo before writing any output. Clamping
// the tap positions also keeps a bright window out of the opposite edge.
groupshared float3 tile[24][24];
groupshared float3 along[24][16];
static const float weight[5]={.266560,.213445,.109586,.036075,.007614};
void convolve(uint2 p,uint2 xy,uint lane) {
    uint2 dims;
    result.GetDimensions(dims.x,dims.y);
    for(uint i=lane;i<576;i+=256) {
        int2 at=int2(p-xy)+int2(i%24,i/24)-4;
        tile[i/24][i%24]=colour.Load(int3(clamp(at,0,int2(dims)-1),0)).rgb;
    }
    GroupMemoryBarrierWithGroupSync();
    for(uint k=lane;k<384;k+=256) {
        const uint y=k/16,x=k%16+4;
        float3 sum=weight[0]*tile[y][x];
        [unroll] for(uint j=1;j<=4;++j) sum+=weight[j]*(tile[y][x-j]+tile[y][x+j]);
        along[y][x-4]=sum;
    }
    GroupMemoryBarrierWithGroupSync();
    if(any(p>=dims))return;
    const uint y=xy.y+4;
    float3 sum=weight[0]*along[y][xy.x];
    [unroll] for(uint j=1;j<=4;++j) sum+=weight[j]*(along[y-j][xy.x]+along[y+j][xy.x]);
    result[p]=float4(sum,1);
}
[numthreads(16,16,1)]
void spreadLight(uint3 p:SV_DispatchThreadID,uint3 xy:SV_GroupThreadID,uint i:SV_GroupIndex) {
    convolve(p.xy,xy.xy,i);
}
)hlsl"
R"hlsl(
// Only compare pixels of like colour within a single scene. A room-wide
// grade or brighter materials alone cannot establish a spatial response.
// Sample each stratum at a fixed low-discrepancy offset. The pattern
// is independent of time, of which eye is drawn and of frame rate.
// 128 x 96 samples, three channels, four bands and 64 colour bins.
// Bounds on each bin (12288 * 255 * 255) fit a signed 32-bit integer.
// Independent groups count in parallel. The next dispatch sees the
// exact totals and reduces the within-bin covariances in a fixed order.
RWTexture2D<int> counts:register(u0);
Texture2D<int> totals:register(t0);
[numthreads(128,1,1)]
void surveySpread(uint3 id:SV_DispatchThreadID) {
    uint2 size;post.GetDimensions(size.x,size.y);
    uint n=id.y*128u+id.x;
    float2 offset=frac(float2(n*.75487767,n*.569840296)+.5);
    uint2 p=min(size-1,uint2((id.xy+offset)*size/float2(128,96)));
    float2 uv=(p+.5)/size;
    // Five grid cells cover the convolution and reconstruction.
    // An emitter cut off by the lens changes the clamped filter at
    // its boundary. It cannot calibrate the rest of the scene.
    uint2 field;colour.GetDimensions(field.x,field.y);
    if(any(min(uv,1-uv)*field<5.)) return;
    float3 c=post.Load(int3(p,0)).rgb;
    if(any(abs(c-unlit.Load(int3(p,0)).rgb)>.5/255)) return;
    // Reject the sharp edges most affected by the desktop AA pass.
    float3 near=.5*(post.SampleLevel(bilinear,uv-.5/size,0).rgb+
                    post.SampleLevel(bilinear,uv+.5/size,0).rgb);
    if(any(abs(near-c)>17./255)) return;
    float3 final=reference.Load(int3(p,0)).rgb;
    float3 glow=saturate(colour.SampleLevel(bilinear,uv,0).rgb*4.28-.078);
    int band=min(3,int(4*dot(c,float3(.19,.74,.07))));
    [unroll] for(int j=0;j<3;++j) if(max(c[j],final[j])<247./255) {
        int ix=j*256+band*64+int(255*c[j]) / 4;
        int x=int(round(glow[j]*255)), y=int(round((final[j]-c[j])*255));
        InterlockedAdd(counts[int2(ix,0)],1);
        InterlockedAdd(counts[int2(ix,1)],x);
        InterlockedAdd(counts[int2(ix,2)],y);
        InterlockedAdd(counts[int2(ix,3)],x*x);
        InterlockedAdd(counts[int2(ix,4)],y*y);
        InterlockedAdd(counts[int2(ix,5)],x*y);
    }
}

groupshared float4 terms[256];
[numthreads(256,1,1)]
void detectSpread(uint i:SV_GroupIndex) {
    float4 stats=0;
    [unroll] for(uint j=0;j<3;++j) {
        uint k=i+j*256;
        int count=totals.Load(int3(k,0,0));
        if(count>=4) {
            float2 acc=float2(totals.Load(int3(k,1,0)),totals.Load(int3(k,2,0)));
            float2 mean=acc/count;
            stats+=float4(totals.Load(int3(k,3,0))-acc.x*mean.x,totals.Load(int3(k,4,0))-acc.y*mean.y,
                          totals.Load(int3(k,5,0))-acc.y*mean.x,count-1);
        }
    }
    terms[i]=stats;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for(uint step=128;step;step>>=1) {
        if(i<step) terms[i]+=terms[i+step];
        GroupMemoryBarrierWithGroupSync();
    }
    if(i) return;
    float4 m=terms[0];
    float angle=m.z*rsqrt(max(1,m.x*m.y));
    float deviation=sqrt(max(0,m.x)/max(m.w,1))/255;
    float raw=m.z/max(m.x,1);
    float confidence=smoothstep(.48,.76,angle)*smoothstep(.014,.042,deviation)*smoothstep(180,800,m.w);
    float strength=clamp(raw,0,.36)*smoothstep(.025,.065,raw);
    // No temporal latch. A different map, a disabled game effect and
    // insufficient evidence must all be safe on their very first picture.
    result[uint2(0,0)]=float4(strength*confidence,angle,deviation,confidence);
}
)hlsl"
