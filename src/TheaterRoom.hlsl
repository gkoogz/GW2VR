// Only the private pre-interface colour and its own linear depth are sampled.
// No live scene texture is bound while the headset background is shaded.
Texture2D<float4> scenery : register(t0);
Texture2D<float> depths : register(t1);
Texture2D<float4> palette : register(t2);
RWTexture2D<float4> result : register(u0);
SamplerState linearClamp : register(s0);

cbuffer Probes : register(b0) {
    float4 sites[8]; // uv, expected view Z in metres (-1 if unknown), vertical slope
    float4 capture;  // zFar, feet Y, radius, restart at last visible fraction (-1 = continue)
};

// Columns are the two square footprints, one at the ground and one overhead.
// Rows hold the ends of the current fade and the two most recent readings.
[numthreads(2,1,1)]
void roomSample(uint3 thread:SV_DispatchThreadID) {
    int x=thread.x;
    bool above=x!=0;
    float4 old=palette.Load(int3(x,0,0));
    float4 previous=palette.Load(int3(x,2,0));
    float4 older=palette.Load(int3(x,3,0));
    if(capture.w>=0) {
        // Leave the old scene at the colour actually shown, not the
        // pending destination of an interrupted 200 ms fade.
        old=lerp(palette.Load(int3(x,1,0)),old,capture.w);
        previous=older=0;
    }
    uint w,h;
    depths.GetDimensions(w,h);
    float3 total=0;
    float weight=0;
    [unroll] for(uint j=0;j<4;++j) {
        float4 site=sites[x*4+j];
        if(site.z==0)continue;
        float depth=depths.Load(int3(site.xy*float2(w,h),0));
        if(!(depth>0 && depth<=1.01))continue;
        float z=depth*capture.x;
        float y=site.w*z;
        float influence=0;
        if(above) {
            // Prefer the sky. An actual overhead roof or canopy can also
            // light the ceiling. A low wall or the character cannot.
            if(depth>=.998 && site.w>-.035)influence=1;
            else if(z>.65 && y>max(.35,capture.y+2.15))
                influence=.42*smoothstep(.35,1.6,y);
        } else if(depth<.998 && z>.32) {
            if(site.z>0) {
                // Reject a silhouette in front of the intended footprint,
                // or a distant object across the edge of a cliff.
                float miss=max(abs(z-site.z),abs(y-capture.y));
                influence=1-smoothstep(.36*capture.z,.95*capture.z,miss);
            } else if(y<-.12) {
                influence=smoothstep(.12,1.15,-y);
            }
        }
        if(influence>0) {
            float3 tint=scenery.SampleLevel(linearClamp,site.xy,0).rgb;
            // Reduce the influence of a hot individual highlight. Uniform
            // snow or a pale sky still produce their own full hue.
            influence/=1+1.7*dot(tint,tint);
            total+=tint*influence;
            weight+=influence;
        }
    }
    float4 reading=weight>0?float4(total/max(weight,.00001),1):0;
    float3 next=old.rgb;
    if(min(reading.a,min(previous.a,older.a))>0) {
        // A single flash never gets through. Smooth in display space so
        // black shadows cannot take a large first step after a bright spell.
        float3 low=min(previous.rgb,older.rgb),high=max(previous.rgb,older.rgb);
        float3 goal=clamp(reading.rgb,low,high);
        float3 step=(goal-old.rgb)*.083;
        float3 size=abs(step);
        next=old.rgb+step*min(1,.028/max(.0001,max(size.x,max(size.y,size.z))));
    }
    result[int2(x,0)]=float4(next,1);
    result[int2(x,1)]=old;
    result[int2(x,2)]=reading;
    result[int2(x,3)]=previous;
}

cbuffer View : register(b1) {
    float4 orientation;
    float4 seat; // physical position and fade phase, shared timing for both eyes
    float4 angles;
};
struct Room {
    float4 p:SV_Position;
    float3 direction:TEXCOORD0;
    nointerpolation float3 ground:TEXCOORD1;
    nointerpolation float3 horizon:TEXCOORD2;
    nointerpolation float3 high:TEXCOORD3;
};
float3 swatch(int x) {
    float3 a=palette.Load(int3(x,1,0)).rgb;
    float3 b=palette.Load(int3(x,0,0)).rgb;
    float3 c=lerp(a,b,seat.w);
    float light=dot(c,float3(.2126,.7152,.0722));
    return lerp(light.xxx,c,.86)/(.80+.20*light);
}
float3 linearRgb(float3 c) {
    return pow((c+.055)/1.055,2.4);
}
Room roomVs(uint id:SV_VertexID) {
    Room o;
    float2 uv=float2((id<<1)&2,id&2);
    o.p=float4(uv*float2(2,-2)+float2(-1,1),0,1);
    float3 r=float3(lerp(angles.x,angles.y,uv.x),lerp(angles.w,angles.z,uv.y),-1);
    o.direction=r+2*cross(orientation.xyz,cross(orientation.xyz,r)+orientation.w*r);
    float3 floorTint=swatch(0), skyTint=swatch(1);
    // Keep the game the brightest object in the room. Light from the
    // upper sample scatters into the distant foot of the curved wall.
    o.ground=linearRgb(.052+.36*floorTint);
    o.high=linearRgb(.047+.43*skyTint);
    o.horizon=linearRgb(.100+.39*lerp(floorTint,skyTint,.63));
    return o;
}
float4 roomPs(Room i):SV_Target {
    // Intersect the physical eye ray with a 12 m radius cylinder and
    // the disk at seated floor height. The join is tangent in colour.
    const float radius=12;
    float3 ray=i.direction;
    float2 origin=seat.xz;
    float height=max(.025,1.28+seat.y);
    float h2=max(dot(ray.xz,ray.xz),1.e-8);
    float b=dot(origin,ray.xz);
    float along=(sqrt(max(0,b*b+(radius*radius-dot(origin,origin))*h2))-b)/h2;
    float rise=max(0,height+ray.y*along);
    float3 color=lerp(i.horizon,i.high,smoothstep(0,1,rise/(rise+5.5)));
    if(ray.y<0 && rise<=0) {
        float2 hit=origin+ray.xz*(height/max(.00001,-ray.y));
        float r2=dot(hit,hit);
        float pool=1/(1+.19*r2);
        float3 disk=i.ground*(.62+.48*pool);
        // Fade with distance, rather than its square. Otherwise most
        // of the colour change crowds into a thin band at the horizon.
        color=lerp(disk,i.horizon,smoothstep(2,radius,sqrt(r2)));
    }
    // Sub-LSB, no frame index. Neither eye has animated noise.
    float grain=frac(52.9829189*frac(dot(floor(i.p.xy),float2(.06711056,.00583715))))-.5;
    return float4(max(0,color+grain*(.00010+.0032*sqrt(color))),1);
}
