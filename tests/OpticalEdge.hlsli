R"hlsl(
// A subpixel silhouette in the desktop picture is a mixture of two
// materials. Its depth belongs to just one of them. Each VR eye already
// resolves its own coverage. Remove a second, shifted contour only on
// evidence of both a scene-wide operation and a matching local mixture.
float edgeMagnitude(float3 d) {
    float3 m=abs(d);
    return max(m.r,max(m.g,m.b));
}
bool otherSurface(float a,float b) {
    return min(a,b)>0 && abs(a-b)>.04*min(a,b);
}
float2 edgeFit(float3 axis,float3 change) {
    float k=dot(axis,change)/max(.000001,dot(axis,axis));
    return float2(k,edgeMagnitude(change-k*axis));
}
int2 acrossEdge(int i) {
    return (i<2 ? int2(1,0) : int2(0,1))*((i&1)==0?1:-1);
}
// Vote for a convex mixture of a contrasting neighbour across a depth
// step. The same test in the opposite colour direction provides a
// control for coincidental matches under an exposure or tint change.
uint3 edgeSample(int2 p,float depth,float3 post,float3 change) {
    bool edge=false,closer=false,away=false;
    [unroll] for(int i=0;i<4;++i) {
        int2 q=p+acrossEdge(i);
        float z=sourceDepth.Load(int3(q,0));
        if(!otherSurface(depth,z))continue;
        float3 dir=afterSurface.Load(int3(q,0)).rgb-post;
        if(edgeMagnitude(dir)<45./255)continue;
        edge=true;
        float2 f=edgeFit(dir,change);
        if(edgeMagnitude(change)<=7./255 || abs(f.x)<.06 || abs(f.x)>.54 || f.y>4./255) continue;
        closer=closer || f.x>0;
        away=away || f.x<0;
    }
    return uint3(edge,closer,away);
}
groupshared uint3 edgeVotes[256];
groupshared int rimCount[768];
groupshared int rimBias[768];
groupshared float mixtureEvidence;
void decideEdge(uint lane,uint3 votes) {
    edgeVotes[lane]=votes;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for(uint stride=128;stride;stride>>=1) {
        if(lane<stride)edgeVotes[lane]+=edgeVotes[lane+stride];
        GroupMemoryBarrierWithGroupSync();
    }
    if(!lane) {
        float3 v=edgeVotes[0];
        float signal=max(0,v.y-2*v.z);
        float confidence=smoothstep(9,36,signal)*smoothstep(.095,.24,signal/max(1,v.x));
        mixtureEvidence=confidence;
        responseSum[uint2(0,6)]=float2(confidence,signal);
    }
    GroupMemoryBarrierWithGroupSync();
}
// The alpha transitions used to mark a selected mesh have a separate
// measured outline. Never suppress one on the strength of colour alone.
bool acrossDepth(int2 p,float depth,out bool4 candidate) {
    float4 d=float4(sourceDepth.Load(int3(p-int2(1,0),0)),sourceDepth.Load(int3(p+int2(1,0),0)),
                    sourceDepth.Load(int3(p-int2(0,1),0)),sourceDepth.Load(int3(p+int2(0,1),0)));
    candidate=min(d,depth)>0 && abs(d-depth)>.04*min(d,depth);
    return any(candidate);
}
float axialMixture(int2 p,bool4 candidate,float3 post,float3 change) {
    float mix=0;
    float label=afterSurface.Load(int3(p,0)).a;
    [unroll] for(int i=0;i<4;++i) {
        float4 other=afterSurface.Load(int3(p-acrossEdge(i),0));
        if(abs(other.a-label)>.20)return 0;
        if(!candidate[i]) continue;
        float3 dir=other.rgb-post;
        float2 v=edgeFit(dir,change);
        float valid=smoothstep(.01,.055,v.x)*(1-smoothstep(.50,.60,v.x));
        float agree=1-smoothstep(3./255,7./255,v.y);
        float contrast=smoothstep(16./255,42./255,edgeMagnitude(dir));
        mix=max(mix,valid*agree*contrast);
    }
    return mix;
}
)hlsl"
