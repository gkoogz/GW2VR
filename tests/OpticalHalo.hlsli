R"hlsl(
// Light scattered by the display filter reaches *outside* the native draw.
// At these pixels before == after. The sharp particle was removed from the
// incident image, but a hollow afterimage at the receiver depth survived.
// Measure only positive changes made by a depth-tested, replayed draw.
// Each tile describes the distribution of the light sources, not their
// colours. The output colour still comes from the measured final image.
Texture2D<float4> haloMoments:register(t50);
RWTexture2D<float4> haloResult:register(u7);
groupshared float3 haloSamples[64];

float3 markedSurface(int2 p) {
    float3 pre=beforeSurface.Load(int3(p,0)).rgb;
    // Ground marks stay on the receiver and cannot seed a halo.
    uint marks=(flags>>4)&3u;
    [branch] if(marks) {
        float3 painted=0;
        [unroll] for(uint i=0;i<3;++i) if(i<marks)
            painted+=markAfter[i].Load(int3(p,0)).rgb-markBefore[i].Load(int3(p,0)).rgb;
        pre=saturate(pre+painted);
    }
    return pre;
}

[numthreads(8,8,1)]
void measureHalo(uint3 id:SV_DispatchThreadID,uint lane:SV_GroupIndex,uint3 tile:SV_GroupID) {
    uint stride=uint(pad);
    uint2 p=id.xy*stride+stride/2;
    float3 sampleData=0;
    [branch] if(all(p<sourceSize)) {
        float stored=surfaceCoverage.Load(int3(p,0));
        float raw=stored*axisY.w;
        [branch] if(stored>0 && stored<1 && raw<1 && nativeCoverage.Load(int3(p,0))==stored) {
            float z=axisZ.w/(raw-axisX.w);
            float solid=sourceDepth.Load(int3(p,0))*zFar;
            float3 post=afterSurface.Load(int3(p,0)).rgb;
            float3 gain=post-markedSurface(p);
            float energy=smoothstep(2./255,48./255,max(gain.r,max(gain.g,gain.b)));
            // The same clip-space test as separateSurface. A cleared pane,
            // occluded emitter or far-plane triangle contributes nothing.
            [branch] if(energy>0 && z>.08 && z<zFar && solid>.08 &&
                       raw<=axisX.w+axisZ.w/max(.08,solid)+1.1920929e-7) {
                sampleData=float3(1,z,z*z)*energy;
            }
        }
    }
    haloSamples[lane]=sampleData;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for(uint stepSize=32;stepSize>0;stepSize/=2) {
        if(lane<stepSize) haloSamples[lane]+=haloSamples[lane+stepSize];
        GroupMemoryBarrierWithGroupSync();
    }
    if(lane==0) haloResult[tile.xy]=float4(haloSamples[0]*(1./64),0);
}

// Return a confidence only when a nearby light has one coherent depth,
// strictly in front of this receiver. Filter weighted moments BEFORE
// dividing. Interpolating depths would invent an owner between two layers.
float haloOwner(int2 p,float solid,out float z) {
    float2 uv=(p+.5)*targetSize/(8*pad);
    float2 d=.55*targetSize;
    float3 a=haloMoments.SampleLevel(skyLinear,uv-d,0).xyz+
             haloMoments.SampleLevel(skyLinear,uv+d,0).xyz+
             haloMoments.SampleLevel(skyLinear,uv+float2(d.x,-d.y),0).xyz+
             haloMoments.SampleLevel(skyLinear,uv+float2(-d.x,d.y),0).xyz;
    float scale=rcp(max(a.x,1.e-6));
    z=a.y*scale;
    float deviation=sqrt(max(0,a.z*scale-z*z))/max(.08,z);
    float separation=smoothstep(.01,.04,(solid-z)/max(.08,z));
    // A thin flame can light less than one percent of this footprint.
    // It must pass the same depth coherence test as a larger source.
    return smoothstep(.001,.010,a.x*.25)*(1-smoothstep(.03,.17,deviation))*separation;
}
)hlsl"
