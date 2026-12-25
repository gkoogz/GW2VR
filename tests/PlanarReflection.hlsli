R"hlsl(
// A point above the water plane has a virtual image below it. The
// game renders that view upside down in the reflection attachment.
// Measure the same projection with the captured opaque meshes and
// invert its oblique clip depth. Sky has no finite virtual position.
float mirrorDistance(int2 at) {
    float d=sourceDepth.Load(int3(at,0));
    if(!(d>0 && d<=1)) return 0;
    float3 dir=float3(((float2(at)+.5)/sourceSize*2-1)*lens,1);
    float denominator=(d-1)/axisZ.w-dot(dir,worldUp);
    float z=axisY.w/denominator;
    return z>.08 && z<zFar && isfinite(z)?z:0;
}
// Inverse axial distance varies linearly over the screen for a plane.
// Express the derivative per guide texel, relative to its center value.
// Require three agreeing samples. At a silhouette use the next tap on
// the measured side. A depth jump fails this test and keeps a zero slope.
float mirrorSlope(int2 p,int2 axis,float z) {
    float lo=mirrorDistance(p-axis),hi=mirrorDistance(p+axis);
    if(!(lo>0 && hi>0)) {
        if(!(lo>0 || hi>0)) return 0;
        float side=lo>0?-1.:1.;
        float nextZ=mirrorDistance(p+(lo>0?-2:2)*axis);
        float a=z/max(lo,hi)-1;
        if(nextZ>0 && abs(1+2*a-z/nextZ)<.0005 && abs(a)<.04) return side*a;
        return 0;
    }
    float a=1-z/lo,b=z/hi-1;
    return abs(a-b)<.0005 && abs(a+b)<.08 ? .5*(a+b) : 0;
}
float2 mirrorGradient(int2 p,float z) {
    return float2(mirrorSlope(p,int2(1,0),z),mirrorSlope(p,int2(0,1),z));
}
// The mirror colour and our replay do not always cover the same pixels.
// A gap between two samples of the same reflected surface otherwise
// behaves like an infinitely distant piece of scenery. Extend only between
// compatible anchors. A distinct colour in the gap may be genuine sky.
// Never feed these estimates back into the search for other anchors.
RWTexture2D<float> guideZ:register(u0);
float3 incident(int2 p) {
    return world.Load(int3(int2((p+.5)*targetSize/sourceSize),0)).rgb;
}
// The mirror ends at the game camera border, often in the middle of
// the bank opposite the viewer. Estimate only the broad incident colour
// in each direction. Both eyes use the same samples from this capture.
// Do not stretch a foreground reflection into an unobserved direction.
RWTexture2D<float4> rimOutput:register(u7);
Texture2D<float4> rimInput:register(t32);
void measureRim(int2 cell) {
    float4 sum=0;
    [loop] for(int y=-4;y<=4;y++) {
        [loop] for(int x=0;x<5;x++) {
            float along=(cell.x+.5+y*.52+x*.09)/96.;
            float into=(x+.5)*.006;
            float2 uv=float2((cell.y&1)?1-into:into,along);
            if(cell.y>=2) uv=uv.yx;
            int2 at=clamp(int2(uv*sourceSize),0,int2(sourceSize)-1);
            float z=mirrorDistance(at);
            float weight=z>0?smoothstep(10.,24.,z):1.;
            sum+=float4(incident(at),1)*weight;
        }
    }
    rimOutput[cell]=sum/45.;
}
bool mirrorAnchors(int2 p,int2 direction,float scale,float3 rgb,out float2 estimate) {
    estimate=0;
    int2 offsets=0;
    float2 distances=0;
    [loop] for(int i=1;i<=scale;i+=max(1,i/2)) {
        if(!offsets.x) {
            float z=mirrorDistance(p-direction*i);
            if(z>0) {offsets.x=i;distances.x=z;}
        }
        if(!offsets.y) {
            float z=mirrorDistance(p+direction*i);
            if(z>0) {offsets.y=i;distances.y=z;}
        }
        if(all(offsets)) break;
    }
    if(!all(offsets) || min(distances.x,distances.y)<.84*max(distances.x,distances.y)) return false;
    float3 lo=incident(p-direction*offsets.x);
    float3 hi=incident(p+direction*offsets.y);
    float3 a=abs(lo-rgb),b=abs(hi-rgb);
    float delta=max(max(a.r,max(a.g,a.b)),max(b.r,max(b.g,b.b)));
    if(delta>.065) return false;
    float span=offsets.x+offsets.y;
    float inv=dot(1/distances,float2(offsets.yx))/span;
    float score=rcp((1+span)*(1+20*delta));
    estimate=float2(inv*score,score);
    return true;
}
[numthreads(16,16,1)]
void closeMirror(uint3 id:SV_DispatchThreadID) {
    int2 p=int2(id.xy);
    if(any(id.xy>=sourceSize)) return;
    [branch] if((flags&4u)!=0 && p.x<96 && p.y<4) measureRim(p);
    float raw=sourceDepth.Load(int3(p,0));
    if(raw>0) {guideZ[p]=raw;return;}
    guideZ[p]=0;
    float3 dir=float3(((p+.5)/sourceSize*2-1)*lens,1);
    float slope=dot(dir,worldUp);
    // No finite virtual surface can lie above the reflected horizon.
    if(slope>=-axisY.w/zFar) return;
    float3 rgb=incident(p);
    float2 sum=0;
    [unroll] for(uint i=0;i<4;i++) {
        int2 axis=i==0?int2(1,0):i==1?int2(0,1):i==2?int2(1,1):int2(1,-1);
        float2 estimate;
        // Use angular separation so the guard behaves consistently at
        // different render scales and desktop aspect ratios.
        float separation=length(2*axis*lens/sourceSize);
        if(mirrorAnchors(p,axis,clamp(.105/separation,4.,64.),rgb,estimate)) sum+=estimate;
    }
    if(sum.y>0) {
        float depth=1+axisZ.w*(slope+axisY.w*sum.x/sum.y);
        if(depth>0 && depth<=1) guideZ[p]=depth;
    }
}
[numthreads(16,16,1)]
void projectMirror(uint3 id:SV_DispatchThreadID) {
    uint2 p=id.xy;
    if(any(p>=sourceSize)) return;
    float z=mirrorDistance(int2(p));
    if(z==0) return;
    float3 dir=float3(((float2(p)+.5)/sourceSize*2-1)*lens,-1);
    float3 r=dir*z-origin;
    r+=2*cross(-q.xyz,cross(-q.xyz,r)+q.w*r);
    float w=-r.z;
    if(!(w>.08)) return;
    float2 extent=tangents.yw-tangents.xz;
    float2 dst=(r.xy/w-tangents.xz)/extent*targetSize;
    if(!all(dst>=-2 && dst<targetSize+2)) return;
    uint bits=addressBits();
    uint limit=(1u<<(32u-bits))-1u;
    uint rank=1u+uint(saturate((14-log2(w))/18)*(limit-1u));
    uint key=(rank<<bits)|(p.x+p.y*sourceSize.x);
    // Project both basis vectors of a source texel. At yaw or roll a
    // square becomes a skewed quadrilateral. Using z/w alone leaves
    // cracks that flash in and out as a bright reflection moves.
    float2 pixel=2*lens*z/sourceSize;
    // Homogeneous eye position is proportional to dir - origin / Z.
    // Its Jacobian includes the depth gradient whenever the eye moves.
    float2 gradient=mirrorGradient(int2(p),z);
    float3 a=float3(pixel.x,0,0)-origin*gradient.x;
    float3 b=float3(0,pixel.y,0)-origin*gradient.y;
    a+=2*cross(-q.xyz,cross(-q.xyz,a)+q.w*a);
    b+=2*cross(-q.xyz,cross(-q.xyz,b)+q.w*b);
    float2 along=r.xy/w;
    float nearDepth=max(.08,w-.5*(abs(a.z)+abs(b.z)));
    float2 span=(abs(a.xy+along*a.z)+abs(b.xy+along*b.z))*targetSize/(extent*nearDepth);
    float2 radius=.5*clamp(span+.001,1,4);
    int2 lo=max(0,int2(ceil(dst-radius-.5)));
    int2 hi=min(int2(targetSize)-1,int2(floor(dst+radius-.5)));
    [loop] for(int y=lo.y;y<=hi.y;y++)
        [loop] for(int x=lo.x;x<=hi.x;x++)
            InterlockedMax(candidates[int2(x,y)],key);
}
)hlsl"
R"hlsl(
// Each eye can minify more than two source texels into a single
// reflected sample. Derive the local footprint in the actual attachment,
// including the angular change of an oblique ray and motion relative to
// the reflecting geometry. The oblique depth grid can be a different size.
float2 mirrorWidth(float3 ray,float2 slope,float z,float2 gradient) {
    if(!(z>0 && ray.z<-.01)) return 1;
    uint w,h;world.GetDimensions(w,h);
    float2 step=(tangents.yw-tangents.xz)/targetSize;
    float3 x=float3(step.x,0,0),y=float3(0,step.y,0);
    x+=2*cross(q.xyz,cross(q.xyz,x)+q.w*x);
    y+=2*cross(q.xyz,cross(q.xyz,y)+q.w*y);
    float2 scale=(.5*(1+origin.z/z))/(-ray.z*lens);
    float2 u=(x.xy+slope*x.z)*scale;
    float2 v=(y.xy+slope*y.z)*scale;
    float2 parallax=.5*(origin.xy+slope*origin.z)/(z*lens);
    float denom=1-dot(gradient,parallax*sourceSize);
    if(denom>.10) {
        u+=parallax*(dot(gradient,u*sourceSize)/denom);
        v+=parallax*(dot(gradient,v*sourceSize)/denom);
    }
    return clamp(sqrt(u*u+v*v)*float2(w,h),1,3);
}
float mirrorWeight(int2 pos,int2 size,float2 uv,float distance,float2 gradient) {
    if(!(distance>0)) return 1;
    // Compare each tap with the depth predicted there. Comparing to
    // one constant Z breaks filtering on a grazing surface.
    int2 guide=int2((float2(pos)+.5)*sourceSize/float2(size));
    float other=mirrorDistance(guide);
    float scale=1+dot(gradient,guide+.5-uv*sourceSize);
    return 1-smoothstep(.01,.04,abs(other*scale-distance)/distance);
}
float4 mirrorResolve(float2 uv,float distance,float2 gradient,float2 footprint) {
    uint width,height;
    world.GetDimensions(width,height);
    int2 size=int2(width,height);
    float2 at=uv*size-.5;
    int2 base=int2(floor(at));
    float2 f=frac(at);
    float4 result=0,area=0;
    float total=0,mass=0;
    float3 lo=1,hi=0;
    float2 radius=.5*(footprint+1);
    [unroll] for(int i=0;i<4;++i) {
        int2 stepXY=int2(i&1,i>>1);
        int2 pos=clamp(base+stepXY,int2(0,0),size-1);
        float2 w=lerp(1-f,f,float2(stepXY));
        float support=mirrorWeight(pos,size,uv,distance,gradient);
        float weight=w.x*w.y*support;
        float4 rgba=world.Load(int3(pos,0));
        result+=rgba*weight;
        total+=weight;
        if(support>.5) {lo=min(lo,rgba.rgb);hi=max(hi,rgba.rgb);}
        float2 extent=saturate(radius-abs(f-stepXY));
        float m=extent.x*extent.y*support;
        area+=rgba*m;
        mass+=m;
    }
    if(total<=1e-5) return world.Load(int3(clamp(int2(uv*size),int2(0,0),size-1),0));
    result/=total;
    // Keep the centre estimate on a smooth gradient. Pay for extra
    // depth-tested samples only where undersampling can cause shimmer.
    float3 range=hi-lo;
    float contrast=smoothstep(.065,.18,max(range.x,max(range.y,range.z)));
    [branch] if(any(footprint>1.001) && contrast>0) {
        [loop] for(int i=0;i<12;++i) {
            int2 d=i<8?int2((i&3)-1,i<4?-1:2):int2((i&1)==0?-1:2,(i>>1)-4);
            float2 overlap=saturate(radius-abs(f-d));
            float m=overlap.x*overlap.y;
            if(m<=0) continue;
            int2 pos=clamp(base+d,0,size-1);
            m*=mirrorWeight(pos,size,uv,distance,gradient);
            area+=world.Load(int3(pos,0))*m;
            mass+=m;
        }
        result=lerp(result,area/max(mass,1e-5),contrast);
    }
    return result;
}
float4 mirrorSample(float2 uv,float distance,float2 gradient) {
    return mirrorResolve(uv,distance,gradient,1);
}
// When a reflected foreground object moves away, the single source
// attachment cannot contain exact colour for the surface it hid. Look
// along the direction of parallax for a continuous, *farther* surface.
// Use its low-frequency light. Never extend the foreground or a sharp
// texture across that gap. Unsupported gaps stay open to the sky.
bool exposedMirror(float2 base,float2 slope,float front,int2 frontAt,out float4 colour) {
    colour=0;
    float2 delta=.5*(origin.xy+slope*origin.z)*sourceSize/lens;
    float2 pixel=base*sourceSize;
    float2 hit=pixel+delta/front;
    float z=mirrorDistance(int2(floor(hit)));
    if(z>0 && abs(z-front)<.006*front) {
        colour=mirrorSample(hit/sourceSize,front,0);
        return true;
    }
    if(z>0 && z<front) {front=z;frontAt=int2(floor(hit));}
    float amount=length(delta);
    if(amount<=1.e-5) return false;
    float2 along=delta/amount;
    float2 side=float2(-along.y,along.x);
    // Approach a sloping occluder along this ray until its local plane
    // would be reached. The range at the first texel can stop short of
    // the silhouette. Limit extrapolation when the eye grazes a surface.
    float2 tilt=mirrorGradient(frontAt,front);
    float reach=(1+dot(tilt,pixel-(frontAt+.5)))/max(.1,1-dot(tilt,delta/front));
    float bound=min(128.,amount/front*clamp(reach,1.,2.));
    // Include the endpoint even when a geometric step crosses the
    // boundary. It can be the only view past the departing occluder.
    [loop] for(float cursor=min(1.,bound);cursor<bound*1.65;cursor*=1.65) {
        float stepSize=min(cursor,bound);
        int2 p=int2(floor(pixel+along*stepSize));
        float other=mirrorDistance(p);
        // Walk the epipolar line from the distant ray inwards. A clear
        // patch along it belongs to the exposed background before any
        // more distant texel that happens to lie under the near edge.
        bool clear=other==0;
        if(!clear && other<=front*1.015) continue;
        if(!clear) {
            int2 cover=int2(floor(pixel+delta/other));
            float blocker=mirrorDistance(cover);
            // A tilted foreground surface can span a large depth range.
            // The ray has to cross an occlusion, not just a gradient.
            float2 grad=mirrorGradient(p,other);
            float predicted=1+dot(grad,frontAt-p);
            if(blocker==0 || blocker>other*1.015 || abs(predicted*front-other)<other*.012) continue;
        }
        float2 center=p+.5;
        float radius=clamp(stepSize*.2,1,8);
        float4 sum=0;
        float votes=0;
        [loop] for(int i=-2;i<=2;i++) {
            int2 probe=int2(floor(center+along*min(radius,bound-stepSize)+side*radius*i*.5));
            float test=mirrorDistance(probe);
            if(clear) {
                if(test>0 || any(probe<1 || probe>=int2(sourceSize)-1)) continue;
                if(mirrorDistance(probe+int2(1,0))>0 || mirrorDistance(probe-int2(1,0))>0 ||
                   mirrorDistance(probe+int2(0,1))>0 || mirrorDistance(probe-int2(0,1))>0) continue;
            } else if(test<=front*1.015 || abs(other-test)>=other*.08) continue;
            sum+=mirrorSample((float2(probe)+.5)/sourceSize,test,0);
            votes++;
        }
        if(votes>=3) {colour=sum/votes;return true;}
    }
    return false;
}
float4 reflectedSky(float3 ray) {
    float3 reflected=reflect(ray,float3(worldUp.xy,-worldUp.z));
    float4 sky=(flags&2048u)!=0 ? angularSky(reflected,false,false) : paintedSky(reflected);
    return sky.a>0 ? float4(encodeRGB(skyScene(sky.rgb)),sky.a) : 0;
}
float4 rimSample(float along,int edge) {
    float coord=clamp(along*96.-.5,0.,95.);
    int x=int(coord);
    return lerp(rimInput.Load(int3(x,edge,0)),rimInput.Load(int3(min(95,x+1),edge,0)),frac(coord));
}
float4 mirrorBoundary(float4 result,float2 uv,float z) {
    float2 edge=abs(uv-.5)-.5;
    float dist=max(edge.x,edge.y);
    [branch] if(dist<=-.034 || dist>=.23 || (z>0 && z<=10)) return result;
    float4 eastWest=rimSample(uv.y,uv.x>.5?1:0);
    float4 northSouth=rimSample(uv.x,uv.y>.5?3:2);
    float4 light=lerp(eastWest,northSouth,smoothstep(-.025,.025,edge.y-edge.x));
    float s=smoothstep(-.034,0.,dist)*(1-smoothstep(.045,.23,dist));
    if(z>0) s*=smoothstep(10.,24.,z);
    result.rgb=lerp(result.rgb,light.rgb/max(.0001,light.a),s*smoothstep(.12,.55,light.a));
    return result;
}
[numthreads(16,16,1)]
void mirrorEye(uint3 id:SV_DispatchThreadID) {
    if(any(id.xy>=targetSize)) return;
    loadSkyCurve();
    float2 uv=(id.xy+.5)/targetSize;
    float3 local=float3(lerp(tangents.x,tangents.y,uv.x),lerp(tangents.z,tangents.w,uv.y),-1);
    float3 ray=local+2*cross(q.xyz,cross(q.xyz,local)+q.w*local);
    float2 slope=ray.xy/max(-ray.z,.00001);
    float2 projected=.5+.5*slope/lens;
    float surfaceZ=0;
    float2 surfaceGradient=0;
    bool visible=ray.z<-.00001 && inside(projected) && (flags&1u)!=0;
    if((flags&2u)!=0) {
        uint key=winners.Load(int3(id.xy,0));
        if(key) {
            uint address=key&((1u<<addressBits())-1u);
            uint2 p=uint2(address%sourceSize.x,address/sourceSize.x);
            float z=mirrorDistance(int2(p));
            // Refine the subpixel coordinate on the winning surface.
            // A discontinuity cannot pull in an unrelated source texel.
            float2 hit=(float2(p)+.5)/sourceSize;
            if(abs(ray.z)>1e-5) {
                float t=-(z+origin.z)/ray.z;
                if(t>0) hit=.5+.5*(origin.xy+t*ray.xy)/(lens*max(z,.08));
            }
            float2 center=float2(p)+.5;
            float2 localHit=hit*sourceSize;
            float2 gradient=mirrorGradient(int2(p),z);
            // Intersect the eye ray with the local plane. If the relative
            // inverse-depth change is h, the source hit moves by delta*h
            // and h = dot(gradient, localHit - center + delta*h).
            float2 delta=.5*(origin.xy+slope*origin.z)*sourceSize/(lens*max(.08,z));
            float denom=1-dot(gradient,delta);
            if(ray.z<-.00001 && denom>.10) {
                float stepZ=dot(gradient,localHit-center)/denom;
                float2 corrected=localHit+delta*stepZ;
                if(abs(stepZ)<.12 && all(abs(corrected-center)<3)) {
                    localHit=corrected;
                    hit=corrected/sourceSize;
                }
            }
            float2 safe=center+clamp(localHit-center,-.5,.5);
            if(inside(hit) && any(abs(localHit-center)>.5) && all(abs(localHit-center)<3)) {
                float other=mirrorDistance(int2(localHit));
                float scale=1+dot(gradient,floor(localHit)-p);
                if(other>0 && abs(z-other*scale)<.01*z) safe=localHit;
            }
            projected=safe/sourceSize;
            visible=z>0;
            float scale=1+dot(gradient,safe-center);
            surfaceZ=z/scale;
            surfaceGradient=gradient/scale;
        } else if(visible) {
            // Cover the whole bilinear footprint at the old angular
            // location, including the half-texel mismatch between the
            // full-resolution attachment and the guide.
            float2 at=projected*sourceSize;
            int2 base=int2(floor(at-.5));
            float front=zFar;
            int2 frontAt=base;
            [unroll] for(int j=0;j<4;j++) {
                int2 tap=base+int2(j%2,j/2);
                float z=mirrorDistance(tap);
                if(z>0 && z<front) {front=z;frontAt=tap;}
            }
            [branch] if(front<zFar) {
                // The game's reflection quality can omit geometry
                // that the ordinary scene still submits. At an uncovered
                // pixel, agreement between the actual reflected image
                // and the independently measured sky takes precedence
                // over any attempt to infer a hidden surface.
                if((flags&64u)!=0) {
                    float4 clear=reflectedSky(ray);
                    float4 baseColour=mirrorSample(projected,0,0);
                    if(clear.a>.99 && all(abs(clear.rgb-baseColour.rgb)<.04)) {
                        effectResult[id.xy]=baseColour;
                        return;
                    }
                }
                float4 behind;
                if(exposedMirror(projected,slope,front,frontAt,behind)) {
                    effectResult[id.xy]=behind;
                    return;
                }
                visible=false;
            }
        }
    }
    float4 result=0;
    if(visible) result=mirrorResolve(projected,surfaceZ,surfaceGradient,
                                    mirrorWidth(ray,slope,surfaceZ,surfaceGradient));
    else if((flags&64u)!=0) result=reflectedSky(ray);
    if((flags&4u)!=0 && ray.z<-.00001 && dot(ray,float3(worldUp.xy,-worldUp.z))<0)
        result=mirrorBoundary(result,projected,surfaceZ);
    effectResult[id.xy]=result;
}
)hlsl"
