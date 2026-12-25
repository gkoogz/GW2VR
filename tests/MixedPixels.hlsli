R"hlsl(
// The game smooths its outlines. The first pixel of the ground beside a figure
// has part of his colour but the depth of the ground. Seen past him from the
// eye it lay on the ground as a dashed outline. Marked here once per scene.
Texture2D<float> mixedPixels:register(t47);
RWTexture2D<unorm float> mixedResult:register(u6);
bool mixedTexel(int2 at) {return mixedPixels.Load(int3(at,0))>.5;}
// Nearer means off this surface (4 %, twice the band in which two pixels count
// as one surface), and more than its own slope explains by the pixel opposite.
// Outside the picture the depths are 0.
float mixedDepth(int2 at) {return sourceDepth.Load(int3(at,0));}
[numthreads(8,8,1)]
void markMixed(uint3 pos:SV_DispatchThreadID) {
    if(any(pos.xy>=sourceSize)) return;
    int2 p=int2(pos.xy);
    float depth=mixedDepth(p);
    float4 beside=float4(mixedDepth(p-int2(1,0)),mixedDepth(p+int2(1,0)),mixedDepth(p-int2(0,1)),mixedDepth(p+int2(0,1)));
    float4 opposite=beside.yxwz,slope=opposite>depth && opposite<1 ? opposite-depth : 0;
    mixedResult[p]=depth>0 && depth<1 && any(beside>0 && beside<depth-2*slope-.04*depth) ? 1 : 0;
}
// What stands in where a footprint has nothing but marked pixels: the clean
// ones of the same surface within two pixels, near ones most. Alpha 0: none.
float4 cleanReceiver(float2 uv,float z,float2 dz) {
    float2 from=uv*sourceSize-.5;
    int2 base=int2(floor(from))-1;
    float4 sum=0;
    [loop] for(int i=0;i<16;++i) {
        int2 at=base+int2(i&3,i>>2);
        float2 off=float2(at)-from,near=max(0,2-abs(off));
        float weight=near.x*near.y;
        if(weight<=0 || any(at<0) || any(at>=int2(sourceSize)) || mixedTexel(at)) continue;
        float opaque=sourceDepth.Load(int3(at,0));
        if(!agrees(opaque,z/(1+dot(dz,off))) || coveredByEffect(at,opaque)) continue;
        float3 value=world.Load(int3(at,0)).rgb;
        if(all(isfinite(value))) sum+=float4(linearColor(value),1)*weight;
    }
    return sum.a>0 ? float4(sum.rgb/sum.a,1) : 0;
}
)hlsl"
