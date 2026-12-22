// Read the actual colour change after one native draw. A single group
// owns the tile, including its allocation. No game shader is executed
// twice and no state or stamp from another frame can create a label.
Texture2D<float4> target:register(t0);
Texture2D<float4> original:register(t1);
RWTexture2D<uint> last:register(u0);
RWTexture2D<unorm float4> sheet:register(u1);
RWByteAddressBuffer draws:register(u2);
cbuffer Item:register(b0){uint index,stride,width,height;}
groupshared uint2 at,span,dest;
groupshared uint shelf,count;

uint packXY(uint2 p){return p.x|(p.y<<16);}
uint2 unpackXY(uint p){return uint2(p&65535,p>>16);}
float peak(float3 c){return max(c.r,max(c.g,c.b));}
uint packRGB(float3 c){
    uint3 rgb=uint3(c*255+.5);
    return 0xff000000|rgb.x|(rgb.y<<8)|(rgb.z<<16);
}
float3 unpackRGB(uint rgb){return float3(rgb&255,(rgb>>8)&255,(rgb>>16)&255)/255.;}

void allocate(uint base){
    // Same byte offsets and half-open native viewport as HudQuadData.
    // The CPU validates dimensions for the entire batch before using it.
    uint vs=base+320;
    float4 x=asfloat(draws.Load4(vs)),y=asfloat(draws.Load4(vs+16));
    float2 pixel=.5*float2(width,height);
    float2 origin=(1+float2(x.w,-y.w))*pixel;
    float2 scale=float2(x.x,-y.y)*pixel;
    float2 topLeft,bottomRight;
    if(stride==32){
        topLeft=origin+scale*asfloat(draws.Load2(base));
        bottomRight=origin+scale*asfloat(draws.Load2(base+96));
    } else {
        float4 a=asfloat(draws.Load4(vs+64)),b=asfloat(draws.Load4(vs+80));
        float2 corner=origin+scale*float2(a.w,b.w);
        topLeft=corner+float2(0,scale.y*b.y);
        bottomRight=corner+float2(scale.x*a.x,0);
    }
    shelf=0;count=0;
    at=0;span=0;dest=0;
    if(!all(isfinite(float4(topLeft,bottomRight))) || any(topLeft>bottomRight))return;
    uint2 size=uint2(width,height);
    uint2 lo=uint2(clamp(topLeft,0,size)+.5);
    uint2 hi=uint2(clamp(bottomRight,0,size)+.5);
    uint2 next=0;
    uint row=0;
    if(index){
        uint3 previous=draws.Load3(base-16);
        if(!previous.z)return;
        next=unpackXY(previous.x)+uint2(previous.y&65535,0);
        row=previous.z;
    }
    uint2 wh=hi-lo;
    if(wh.x*wh.y>131072)return;
    if(next.x+wh.x>width){next=uint2(0,next.y+row);row=0;}
    if(next.y+wh.y>height)return;
    at=lo;span=wh;dest=next;
    shelf=max(1,max(row,wh.y));
}
[numthreads(16,16,1)]
void stamp(uint i:SV_GroupIndex) {
    uint base=index*640;
    if(!i)allocate(base);
    GroupMemoryBarrierWithGroupSync();
    uint n=0;
    for(uint k=i;k<span.x*span.y;k+=256){
        uint2 offset=uint2(k%max(1,span.x),k/max(1,span.x));
        uint2 p=at+offset;
        uint saved=last[p];
        float3 b=saved ? unpackRGB(saved):original.Load(int3(p,0)).rgb;
        float3 a=target.Load(int3(p,0)).rgb;
        float3 d=a-b;
        float4 ink=0;
        if(peak(abs(d))>.5/255.){
            float alpha=saturate(peak(max(d/max(1-b,.004),-d/max(b,.004))));
            ink=float4(clamp(a-(1-alpha)*b,0,alpha),alpha);
            last[p]=packRGB(a);
            ++n;
        }
        sheet[dest+offset]=ink;
    }
    if(n)InterlockedAdd(count,n);
    GroupMemoryBarrierWithGroupSync();
    if(!i)draws.Store4(base+624,uint4(packXY(dest),packXY(span),shelf,count));
}
