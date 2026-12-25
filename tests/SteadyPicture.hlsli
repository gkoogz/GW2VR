R"hlsl(
// The game's picture lies on the surfaces it shows, and the eye's pixels
// slide across its texels as the head turns. Bilinear filtering returns a
// texel untouched where the two coincide and the mean of four in between, so
// fine texture kept changing between sharp and soft: a third of its contrast,
// at every step. A cubic B-spline treats every position alike but is soft.
// Sharpening the picture once beforehand gives back what it takes.
Texture2D<float4> steadyWorld:register(t41);
RWTexture2D<float4> steadyResult:register(u7);
static const float MIXED=.25; // alpha of a pixel that has part of a nearer thing's colour
bool mixedTexel(int2 at) {float a=steadyWorld.Load(int3(at,0)).a;return a>.1 && a<.5;}
// The game has smoothed its outlines: beside something nearer a pixel has part
// of that colour. Nearer means off this surface by the measure used below, and
// more than its own slope explains by the pixel opposite.
// The depths lie in rows of five. Outside the picture they are 0.
bool besideNearer(float z[25],int at) {
    float4 beside=float4(z[at-1],z[at+1],z[at-5],z[at+5]),opposite=beside.yxwz,depth=z[at];
    float4 slope=opposite>depth && opposite<1 ? opposite-depth : 0;
    return any(beside>0 && beside<depth-2*slope-.04*depth);
}
// Once per scene. Neighbours on another surface take no part, so nothing
// bright or dark gathers along an outline. Alpha 0: not a surface, or no
// usable colour here.
[numthreads(8,8,1)]
void steadyPicture(uint3 pos:SV_DispatchThreadID) {
    if(any(pos.xy>=sourceSize)) return;
    int2 p=int2(pos.xy);
    float3 centre=linearColor(world.Load(int3(p,0)).rgb);
    float depth=sourceDepth.Load(int3(p,0));
    if(!all(isfinite(centre)) || !(depth>0 && depth<1)) {steadyResult[p]=0;return;}
    bool apart=(flags&1u)!=0;
    float z[25];
    [unroll] for(int i=0;i<25;++i) {
        int2 o=int2(i%5,i/5)-2;
        z[i]=abs(o.x)+abs(o.y)<4 && (apart || all(abs(o)<2)) ? sourceDepth.Load(int3(p+o,0)) : 0;
    }
    float3 change=0;
    [unroll] for(int k=0;k<9;++k) {
        int2 o=int2(k%3,k/3)-1,q=p+o;
        if(k==4 || any(q<0) || any(q>=int2(sourceSize))) continue;
        float3 c=linearColor(world.Load(int3(q,0)).rgb);
        int at=12+o.x+5*o.y;
        float there=z[at];
        float same=saturate(2-abs(there-depth)/(.02*depth));
        // A mixed neighbour would leave a fringe of the opposite tone.
        if(apart && besideNearer(z,at)) same=0;
        if(all(isfinite(c))) change+=(c-centre)*(same*(o.x?1:2)*(o.y?1:2)/16.);
    }
    steadyResult[p]=float4(centre-.9*change,apart && besideNearer(z,12)?MIXED:1);
}
// Sixteen texels in four filtered taps where all of them belong to this
// surface, texel by texel along its edges. Alpha is the area found, on the
// scale of sampleReceiver. Zero: use that instead.
float4 steadyReceiver(float2 uv,float z,float2 dz,float2 width,float least) {
    float2 from=uv*sourceSize-.5,corner=floor(from),f=from-corner,g=1-f;
    if(steadyWorld.Load(int3(clamp(int2(from+.5),0,int2(sourceSize)-1),0)).a<.1) return 0;
    float2 w0=g*g*g/6,w1=(4+f*f*(3*f-6))/6,w3=f*f*f/6;
    float2 near=w0+w1,far=1-near;
    float4 sum=0;
    [loop] for(int k=0;k<4;++k) {
        float2 s=float2(k&1,k>>1);
        float2 share=lerp(near,far,s),o=lerp(w1/near,w3/far,s);
        float2 base=corner-1+2*s,at=(base+1)/sourceSize;
        float4 depth=sourceDepth.GatherRed(skyLinear,at);
        float4 rayZ=z/(1+dz.x*(base.x-from.x+float4(0,1,1,0))+dz.y*(base.y-from.y+float4(1,1,0,0)));
        float4 good=depth>0 && depth<1 && abs(depth*zFar-rayZ)<=max(.015,.01*rayZ);
        [branch] if((flags&128u)!=0 && axisZ.w<0) {
            float4 e=effectMask.GatherRed(skyLinear,at);
            float4 front=axisZ.w/min(e-axisY.w,-1e-7);
            good*=!(e>0 && e<1 && e<axisY.w && front>=.08 && front<zFar && front<=depth*zFar+max(.035,.004*depth*zFar));
        }
        float area=share.x*share.y;
        float4 tap=0;
        [branch] if(all(good>0)) tap=steadyWorld.SampleLevel(skyLinear,(base+o+.5)/sourceSize,0);
        [branch] if(tap.a>.999) sum+=float4(tap.rgb,1)*area;
        else {
            float4 w=good*area*float4((1-o.x)*o.y,o.x*o.y,o.x*(1-o.y),(1-o.x)*(1-o.y));
            [loop] for(int i=0;i<4;++i) {
                [branch] if(w[i]>0) {
                    int2 q=int2(base)+int2(i==1||i==2,i<2);
                    float4 texel=steadyWorld.Load(int3(clamp(q,0,int2(sourceSize)-1),0));
                    if(texel.a>.5) sum+=float4(texel.rgb,1)*w[i];
                }
            }
        }
    }
    if(sum.a<least) return 0;
    return float4(max(0,sum.rgb/sum.a),sum.a*width.x*width.y);
}
)hlsl"
