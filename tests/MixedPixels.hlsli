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
float4 neighboursOf(Texture2D<float> z,int2 p) {
    return float4(z.Load(int3(p-int2(1,0),0)),z.Load(int3(p+int2(1,0),0)),
                  z.Load(int3(p-int2(0,1),0)),z.Load(int3(p+int2(0,1),0)));
}
bool onFarSide(float4 beside,float depth) {
    float4 opposite=beside.yxwz,slope=opposite>depth && opposite<1 ? opposite-depth : 0;
    return depth>0 && depth<1 && any(beside>0 && beside<depth-2*slope-.04*depth);
}
bool besideSilhouette(Texture2D<float> z,int2 p,float depth) {
    return onFarSide(neighboursOf(z,p),depth);
}
// An unconfirmed sample at a discontinuity is unsafe as an opaque
// replacement. A thin missing strand still has a coherent run on the
// game grid. Test opposite pairs in inverse depth, whose second
// difference vanishes for a plane. A rasterized slanted strand can
// alternate axial and diagonal steps. In that case accept a short turn
// at nearly equal depth as well. No similar evidence is required for a
// hole. This is computed once, for both eyes and all intermediate poses.
bool connectedSource(int2 p,float d,float4 axial) {
    float4 corners=float4(sourceDepth.Load(int3(p+int2(-1,-1),0)),
                          sourceDepth.Load(int3(p+int2( 1, 1),0)),
                          sourceDepth.Load(int3(p+int2(-1, 1),0)),
                          sourceDepth.Load(int3(p+int2( 1,-1),0)));
    float4 diag=d/max(corners,1.e-7);
    float4 a=float4(axial.xz,diag.xz),b=float4(axial.yw,diag.yw);
    bool straight=any(abs(a+b-2)<.0007 && abs(a-b)<.042);
    bool4 nearAxis=abs(axial-1)<.001;
    bool4 nearDiag=abs(diag-1)<.001;
    // Left, right, up, down. Pair each axial step with either diagonal
    // in the opposite half plane, never another step on the same side.
    bool bend=any(nearAxis && (nearDiag.yxzw || nearDiag.wzyx));
    bool area=dot((abs(axial-1)<.005?1.:0)+(abs(diag-1)<.005?1.:0),1.)>=4;
    return straight || bend || area;
}
// Pack the foreground evidence in the unused part of the same R8 map.
// The high bit still means that the background colour may be mixed.
// The reference is rendered by our geometry pass through the game's
// lens at eye resolution. A match proves the renderer submitted the
// surface even when different sample centres disagree on its boundary.
[numthreads(8,8,1)]
void markMixed(uint3 pos:SV_DispatchThreadID) {
    if(any(pos.xy>=sourceSize)) return;
    int2 p=int2(pos.xy);
    float d=sourceDepth.Load(int3(p,0));
    float4 beside=neighboursOf(sourceDepth,p);
    uint code=onFarSide(beside,d)?4u:0u;
    if(code!=0 && abs(world.Load(int3(p,0)).a-254./255)<.25/255)code=0;
    // A blade can cover a solid 2x2 (or larger) block here and still
    // miss a sample completely in the other lens. Checking only its
    // outline would let the centre overwrite the winding gap in the eye.
    // This proof is independent of whether the source sees an edge.
    [branch] if(d>0 && d<.998) {
        int2 q=int2(floor((p+.5)*targetSize/sourceSize-.5));
        float4 ref=float4(nativeDepth.Load(int3(q,0)),nativeDepth.Load(int3(q+int2(1,0),0)),
                          nativeDepth.Load(int3(q+int2(0,1),0)),nativeDepth.Load(int3(q+1,0)));
        bool confirmed=any(ref>0 && abs(ref*d*zFar-.08)<max(.0004,.015*ref));
        // A second difference in inverse depth is zero on a continuous
        // plane. It also finds receding edges and the inner samples of
        // a stack of cutouts. Never call a steep, smooth slope a stack.
        float4 inverse=d/max(beside,1.e-7);
        bool broken=any(abs(inverse.xz+inverse.yw-2)>.012);
        // 3 means that an occupied eye sample takes precedence. The
        // material was either replayed or lacks connected support.
        // Preserve the separate high bit for mixed background colour.
        bool keep=confirmed;
        [branch] if(!confirmed && broken) keep=!connectedSource(p,d,inverse);
        code|=keep?3u:broken?2u:1u;
    }
    mixedResult[p]=code*(1./7);
}
float smallest(float4 a) {return min(min(a.x,a.y),min(a.z,a.w));}
float largest(float4 a) {return max(max(a.x,a.y),max(a.z,a.w));}
// Only called for a foreground splat that could replace existing eye
// geometry. Use the very same 4x4 depth fetches as the hole check. Along
// a moving cutout the two grids can legitimately sample opposite sides.
bool eyeOwnsEdge(int2 p,float w,float4 ul,float4 ur,float4 dl,float4 dr) {
    uint mark=uint(round(7*mixedPixels.Load(int3(p,0))))&3u;
    if(!mark) return false;
    if(mark==3) return true;
    float4 gap=min(min(abs(ul*w-.08),abs(ur*w-.08)),min(abs(dl*w-.08),abs(dr*w-.08)));
    if(any(gap<.02*.08)) return true;
    // Among overlapping cutouts on a nearby cluttered surface there
    // may be no exact hit at all. Require a second discontinuity there.
    // Sums of opposite inverse depths on a plane are constant, even on
    // a slope. A missing wire over a wall must still be recoverable.
    if(mark!=2 || smallest(min(min(ul,ur),min(dl,dr)))*w<.75*.08) return false;
    float4 a=ul+dr.zwxy,b=ur+dl.zwxy;
    return (largest(max(a,b))-smallest(min(a,b)))*w>.003*.08;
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
    // The separable four-tap tent has a total weight of 4 on each axis.
    return sum.a>0 ? float4(sum.rgb/sum.a,saturate(sum.a/16)) : 0;
}
)hlsl"
