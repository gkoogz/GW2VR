#pragma once
#include "Bridge.h"
#include "LitStereo.h"
#include "Observer.h"
#include <DirectXMath.h>
#include <array>
#include <cmath>
#include <cstring>
#include <d3dcompiler.h>
#include <stdexcept>

namespace vr {
// Lighting for a shared native depth buffer, on the private device only.
// Keep matched, immutable pre-HUD copies without retaining game resources.
// Movement history can be stale, even where it passes the local depth tests.
class PanoramaStereo {
    static constexpr unsigned limit=5;
    static constexpr uint64_t pixelLimit=32000000; // 256 MB of BGRA8 + R32
    struct View {
        FrameInfo info;
        CameraDelta toAnchor;
        ComPtr<ID3D11ShaderResourceView> world,depth;
        bool primary{};
    };
    std::array<View,limit> views_{};
    unsigned count_{},movementMask_{},skyView_{};
    uint64_t pixels_{};
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_,skyPS_;
    ComPtr<ID3D11RenderTargetView> skyRT_;
    ComPtr<ID3D11ShaderResourceView> skySRV_;
    ComPtr<ID3D11SamplerState> sampler_;
    ComPtr<ID3D11BlendState> blend_;
    ComPtr<ID3D11Buffer> params_;
    struct Camera {
        float inverse[16],size[2],farZ;
        UINT primary;
        float vertical[3],validAxes,lens[2],spare[2];
    };
    struct Parameters {
        float size[2];
        UINT count,flags;
        Camera cameras[limit];
        float worldUp[3],pad,lens[2],spare[2];
    };
    static_assert(sizeof(Camera)==112 && sizeof(Parameters)==608);
    static constexpr char shader_[]=R"hlsl(
struct Camera {
    row_major float4x4 inverseClip;
    float2 size;
    float farZ;
    uint primary;
    float3 vertical;
    float validAxes;
    float2 lens,unused;
};
cbuffer Params:register(b0) {
    float2 targetSize;
    uint numViews,flags;
    Camera cameras[5];
    float3 worldUp;
    float pad;
    float2 sourceLens,spare;
}
Texture2D<float> depths[5]:register(t0);
Texture2D<float4> worlds[5]:register(t5);
Texture2D<float> nativeDepth:register(t10);
Texture2D<float4> previousSky:register(t11);
SamplerState bilinearClamp:register(s0);
float4 vs(uint id:SV_VertexID):SV_Position {
    float2 t=float2((id<<1)&2,id&2);
    return float4(t*float2(2,-2)+float2(-1,1),0,1);
}
bool inside(float2 uv) { return all(uv>=0) && all(uv<1); }
bool farPlane(float d) {return isfinite(d) && d>=.998 && d<=1.01;}
bool matches(float d,float z,float farZ) {
    if(z==0) return farPlane(d);
    return d>0 && d<.998 && abs(d*farZ-z)<=max(.015,.01*z);
}
float readDepth(int source,float2 uv,float2 size) {
    if(!inside(uv)) return 0;
    // SM5.0 texture slots must be constant. Every lane on a given camera
    // iteration uses the same slot, so only one depth fetch is required.
    int3 p=int3(int2(uv*size),0);
    float d=0;
    [branch] if(source==0) d=depths[0].Load(p);
    else if(source==1) d=depths[1].Load(p);
    else if(source==2) d=depths[2].Load(p);
    else if(source==3) d=depths[3].Load(p);
    else d=depths[4].Load(p);
    return d;
}
// A single GPU texel for the optional sky extension. Only use a recent
// outdoor measurement when the primary lacks LitStereo's sky evidence.
float4 skyPS(float4 p:SV_Position):SV_Target {
    int backup=int(flags>>16);
    float3 sum=0;
    float total=0;
    [loop] for(int passIndex=0;passIndex<2;++passIndex) {
        int id=passIndex==0?0:backup;
        float2 size=cameras[id].size;
        if(any(size<128)) return 0;
        int columns=0;
        [loop] for(int x=0;x<32;++x) {
            int n=0;
            float3 column=0;
            [loop] for(int y=0;y<4;++y) {
                float2 uv=float2((x+.5)/32,.003+.012*y);
                if(!farPlane(readDepth(id,uv,size))) continue;
                ++n;
                if(id==0) continue;
                int3 pt=int3(int2(uv*size),0);
                float3 c=0;
                if(id==1) c=worlds[1].Load(pt).rgb;
                else if(id==2) c=worlds[2].Load(pt).rgb;
                else if(id==3) c=worlds[3].Load(pt).rgb;
                else c=worlds[4].Load(pt).rgb;
                column+=lerp(c/12.92,pow((c+.055)/1.055,2.4),step(.04045,c));
            }
            if(n<3) continue;
            ++columns;
            if(id==0 && columns>=5) return 0;
            if(id==0) continue;
            column/=n;
            float weight=1/(.25+max(column.r,max(column.g,column.b)));
            sum+=column*weight;
            total+=weight;
        }
        if(id!=0 && columns<5) return 0;
    }
    return float4(sum/max(total,1e-6),1);
}
// A ray in source clip space has coordinates o + t*r. Its xy values
// are lens-scaled and z is the original clip W (positive axial metres).
// The parameter t always measures axial depth along THIS headset eye.
bool solveHole(int depth,Camera c,float3 o,float3 r,
               out float2 uv,out float z,out float t) {
    uv=0;
    z=0;
    t=0;
    float2 scale=float2(.5,-.5);
    float2 base=.5+scale*r.xy/r.z;
    float2 offset=scale*(o.xy-o.z*r.xy/r.z);
    float d=readDepth(depth,base,c.size);
    if(farPlane(d)) {
        uv=base;
        t=1e20;
        return true;
    }
    if(!(d>0 && d<.998)) return false;
    float distanceM=d*c.farZ;
    // Use the same near-root seed and behind-eye rejection as LitStereo.
    // When preserving that pass, only its supported fragments own a ray.
    float nearSeed=readDepth(depth,base+.5*offset,c.size);
    if(nearSeed>0 && nearSeed<d) distanceM=nearSeed*c.farZ;
    [unroll] for(int k=0;k<3;++k) {
        if(distanceM<.08 || distanceM-o.z<=.01) return false;
        z=distanceM;
        uv=base+offset/z;
        d=readDepth(depth,uv,c.size);
        if(!(d>0 && d<.998)) return false;
        distanceM=d*c.farZ;
    }
    if(!matches(d,z,c.farZ) || any(abs((base+offset/distanceM-uv)*c.size)>.75)) return false;
    t=(distanceM-o.z)/r.z;
    return t>=.08 && isfinite(t);
}
// Under an orbit, a ray's direction at infinity may miss the source
// entirely, yet its near portion can cross a measured surface. Clip the
// line uv(q) = base + offset*q, q=1/sourceZ, to the observed rectangle.
bool clipAxis(float base,float offset,inout float lo,inout float hi) {
    if(abs(offset)<1e-7) return base>=0 && base<1;
    float a=-base/offset,b=(1-base)/offset;
    lo=max(lo,min(a,b));
    hi=min(hi,max(a,b));
    return hi>lo;
}
bool orbitHit(int depth,Camera c,float3 o,float3 r,
              inout float2 uv,inout float z,inout float t) {
    float2 base=.5+float2(.5,-.5)*r.xy/r.z;
    float2 offset=float2(.5,-.5)*(o.xy-o.z*r.xy/r.z);
    float lo=1/(.998*c.farZ),hi=1/max(.08,o.z+.08*r.z);
    if(!clipAxis(base.x,offset.x,lo,hi)) return false;
    if(!clipAxis(base.y,offset.y,lo,hi)) return false;
    float2 span=abs(offset*c.size);
    float pixels=max(span.x,span.y);
    if((hi-lo)*pixels<1) return false;
    // Nine near-to-far seeds; use a secant step for sloping surfaces.
    // Inverse depth varies linearly across a projected planar patch.
    // The seed is NEVER the answer: require a measured return within
    // 0.75 texel and the same depth tolerance as direct reprojection.
    float nearest=0;
    [loop] for(int i=0;i<9;++i) {
        float a=lerp(hi,lo,(i+.04)/8.08);
        if(a<nearest) break;
        float d=readDepth(depth,base+offset*a,c.size);
        if(!(d>0 && d<.998)) continue;
        float b=1/(d*c.farZ);
        float fa=b-a;
        [loop] for(int j=0;j<3;++j) {
            if(!(b>=lo && b<=hi && b>nearest)) break;
            float2 projected=base+offset*b;
            float scene=readDepth(depth,projected,c.size);
            if(!(scene>0 && scene<.998)) break;
            float fb=1/(scene*c.farZ)-b;
            if(abs(fb)*pixels<=.75 && matches(scene,1/b,c.farZ)) {
                float axial=(scene*c.farZ-o.z)/r.z;
                if(axial>=.08 && isfinite(axial)) {
                    nearest=b;
                    uv=projected;
                    z=1/b;
                    t=axial;
                }
                break;
            }
            if(abs(fb-fa)<1e-8) break;
            float nextQ=b-fb*(b-a)/(fb-fa);
            a=b;
            fa=fb;
            b=nextQ;
        }
    }
    return nearest>0;
}
)hlsl"
R"hlsl(
// A camera walking forward can leave a visible patch of old floor BEHIND
// the current eye. Clip the finite eye ray against the old frustum instead
// of projecting its direction at infinity. Each half-space is a+b*t >= 0.
bool clipRay(float a,float b,inout float first,inout float last) {
    if(abs(b)<1e-6) return a>=0;
    if(b>0) first=max(first,-a/b);
    else last=min(last,-a/b);
    return first<last;
}
// At grazing angles the nearest texel can represent a point several
// output pixels away. Interpolate reciprocal depth on a continuous patch
// only, never across a missing sample, a silhouette or measured sky.
float patchDepth(int source,float2 uv,float2 size) {
    float2 p=uv*size-.5;
    float2 anchor=floor(p)+.5,blend=frac(p);
    float sum=0,lo=1,hi=0;
    [loop] for(int i=0;i<4;++i) {
        float2 stepUV=float2(i&1,i>>1);
        float d=readDepth(source,(anchor+stepUV)/size,size);
        if(!(d>0 && d<.998)) return 0;
        lo=min(lo,d);
        hi=max(hi,d);
        float2 weight=lerp(1-blend,blend,stepUV);
        sum+=weight.x*weight.y/d;
    }
    return hi<=lo*1.12 ? 1/sum : 0;
}
bool previousSurface(int source,Camera c,float3 o,float3 r,out float2 uv,out float z,out float t) {
    uv=0; z=0; t=0;
    float first=.08,last=10000;
    if(!clipRay(o.z-.08,r.z,first,last)) return false;
    if(!clipRay(.998*c.farZ-o.z,-r.z,first,last)) return false;
    if(!clipRay(o.z+o.x,r.z+r.x,first,last)) return false;
    if(!clipRay(o.z-o.x,r.z-r.x,first,last)) return false;
    if(!clipRay(o.z+o.y,r.z+r.y,first,last)) return false;
    if(!clipRay(o.z-o.y,r.z-r.y,first,last)) return false;
    float3 a=o+first*r,b=o+last*r;
    float qa=1/a.z,qb=1/b.z;
    float2 start=.5+float2(.5,-.5)*a.xy*qa;
    float2 endUV=.5+float2(.5,-.5)*b.xy*qb;
    float pixels=length((endUV-start)*c.size);
    if(pixels<4) return false;
    // Reciprocal source depth and UV are both affine in screen distance.
    // Accept only a crossing from free space into the observed surface.
    // The reverse crossing is the hidden back of a wall the eye passed.
    float low=0,fl=0;
    bool before=false;
    [loop] for(int i=0;i<=10;++i) {
        float s=(i+.004)/10.008;
        float scene=readDepth(source,lerp(start,endUV,s),c.size);
        if(!(scene>0 && scene<.998)) { before=false; continue; }
        float f=1/(scene*c.farZ)-lerp(qa,qb,s);
        if(before && f>=0) {
            float high=s,fh=f;
            [loop] for(int j=0;j<3;++j) {
                float slope=(fh-fl)/max(high-low,1e-7);
                if(slope<1e-6) break;
                float root=clamp(low-fl/slope,low,high);
                float2 sampleUV=lerp(start,endUV,root);
                float d=patchDepth(source,sampleUV,c.size);
                if(!(d>0 && d<.998)) break;
                float q=lerp(qa,qb,root);
                float residual=1/(d*c.farZ)-q;
                if(abs(residual)*pixels<=.8*slope && matches(d,1/q,c.farZ)) {
                    // A secant cutting across a depth discontinuity can
                    // appear to converge. Require local surface support.
                    float2 du=(endUV-start)*(1.25/pixels);
                    float da=readDepth(source,sampleUV-du,c.size);
                    float db=readDepth(source,sampleUV+du,c.size);
                    if(!(da>0 && da<.998 && db>0 && db<.998) ||
                       max(abs(d-da),abs(d-db))>.12*d) break;
                    if(1/(db*c.farZ)-1/(da*c.farZ)<=(qb-qa)*2.5/pixels) break;
                    t=lerp(first*qa,last*qb,root)/q;
                    uv=sampleUV;
                    z=1/q;
                    return t>=.08 && isfinite(t);
                }
                if(residual<0) {low=root;fl=residual;}
                else {high=root;fh=residual;}
            }
        }
        low=s;fl=f;before=f<0;
    }
    return false;
}
// A distant plane can write native depth even where the actual road
// has been culled. Only consider a continuous, upward-facing patch
// measured below this eye. Do not infer a floor from color or height.
bool roadPatch(int source,Camera c,float3 r,float t,float2 uv,float z) {
    if(!c.validAxes || t>25 || dot(float3(r.xy*c.lens,r.z),c.vertical)*t>-.5) return false;
    float2 mid=floor(uv*c.size)+.5;
    float3 p[4];
    [loop] for(int i=0;i<4;++i) {
        float2 shift=i<2?float2(i==0?-2:2,0):float2(0,i==2?-2:2);
        float2 sampleUV=(mid+shift)/c.size;
        float d=readDepth(source,sampleUV,c.size);
        if(!(d>0 && d<.998) || abs(d*c.farZ-z)>.08*z) return false;
        p[i]=float3((sampleUV-.5)*float2(2,-2)*c.lens,1)*(d*c.farZ);
    }
    float3 n=cross(p[1]-p[0],p[3]-p[2]);
    float len=length(n);
    if(!(len>1e-9) || dot(n,c.vertical)<.8*len) return false;
    // Opposite pairs of samples must lie on the same plane.
    float3 center=float3((uv-.5)*float2(2,-2)*c.lens,1)*z;
    float tolerance=len*max(.012,.0008*z);
    return abs(dot(n,p[0]-center))<tolerance && abs(dot(n,p[2]-center))<tolerance;
}
struct Winner {
    int index;
    float score;
    float2 uv;
    float z;
    float axial;
    float alpha;
};
float margin(float2 uv) {
    float2 edge=min(uv,1-uv);
    return min(edge.x,edge.y);
}
void consider(int index,Camera c,float2 ndc,float d,out Winner best) {
    best=(Winner)0;
    best.index=-1;
    float3 r=mul(float4(ndc,0,1),c.inverseClip).xyw;
    bool returning=r.z<=.04 && (flags&(1u<<(8+index)))!=0;
    if(r.z<=.0001 && !returning) return;
    float3 o=mul(float4(0,0,.08,0),c.inverseClip).xyw;
    bool matched=false;
    float2 uv=0;
    float z=0,t=0;
    if(returning) {
        if(!previousSurface(index,c,o,r,uv,z,t)) return;
        if(d>0) {
            float actual=.08/d;
            matched=abs(t-actual)<=max(.03,.02*actual);
            if(!matched) {
                if((flags&1u)==0 || actual<max(t+2,1.5*t)) return;
                if(!roadPatch(index,c,r,t,uv,z)) return;
            }
        }
    } else if(d>0) {
        t=.08/d;
        float3 position=o+t*r;
        z=position.z;
        if(z>.01 && z<c.farZ) {
            uv=.5+float2(.5,-.5)*position.xy/z;
            matched=matches(readDepth(index,uv,c.size),z,c.farZ);
        }
    }
    // A background mesh can match at its projected UV even when a nearer
    // missing foreground projects onto this eye ray from a different UV.
    // Only the primary may restore it. Preserved primary matches already
    // ran the same foreground check in LitStereo.
    bool found=matched || returning;
    if(!returning && (flags&1u)!=0 && (d==0 || c.primary!=0) && (!matched || (flags&4u)==0)) {
        float2 candidateUV;
        float candidateZ,candidateT;
        bool hit=solveHole(index,c,o,r,candidateUV,candidateZ,candidateT);
        // Only secondary holes with appreciable parallax warrant the
        // bounded search. Keep a measured sky if there is no finite hit.
        [branch] if(c.primary==0 && d==0 && (!hit || candidateZ==0) && dot(o,o)>.04) {
            if(orbitHit(index,c,o,r,candidateUV,candidateZ,candidateT)) hit=true;
        }
        if(hit && (d==0 || candidateT+max(.03,.02*t)<t)) {
            found=true;
            matched=false;
            uv=candidateUV;
            z=candidateZ;
            t=candidateT;
        }
    }
    if(!found) return;
    float edge=margin(uv);
    // r.z is the cosine of the viewing angle times the eye ray length,
    // which is common to all views. Resolve actual depth differences
    // before angle ties. Infinite sky always loses to a finite surface.
    best.index=index;
    float confidence=smoothstep(0,.045,edge);
    best.score=(returning?.08:r.z)*((flags&2u)!=0?confidence:(.8+.2*confidence));
    best.uv=uv;
    best.z=z;
    best.axial=t;
    best.alpha=matched && (flags&2u)!=0 ? smoothstep(0,.025,edge) : 1;
}
void choose(Winner v,bool locked,inout Winner best,inout Winner second) {
    if(v.index<0) return;
    if(best.index<0) { best=v; return; }
    // Blend only at the same eye-space surface. In particular, a
    // finite building never contributes to the sky or vice versa.
    float tolerance=max(.015,.005*min(best.axial,v.axial));
    if(abs(v.axial-best.axial)>tolerance || ((v.z==0)!=(best.z==0))) {
        if(!locked && v.axial<best.axial) { best=v; second.index=-1; }
        return;
    }
    if(!locked && v.score>best.score) { second=best; best=v; }
    else if(second.index<0 || v.score>second.score) second=v;
}
float4 shade(Texture2D<float4> world,Texture2D<float> depth,Camera c,Winner best) {
    // A single color fetch, with hardware filtering only if the entire
    // footprint belongs to the same surface. Never mix across a silhouette.
    int2 anchor=int2(floor(best.uv*c.size-.5));
    bool safe=true;
    [unroll] for(int i=0;i<4;++i) {
        int2 a=clamp(anchor+int2(i&1,i>>1),0,int2(c.size)-1);
        if(!matches(depth.Load(int3(a,0)),best.z,c.farZ)) safe=false;
    }
    float2 uv=safe?best.uv:(floor(best.uv*c.size)+.5)/c.size;
    float3 rgb=world.SampleLevel(bilinearClamp,uv,0).rgb;
    float3 light=lerp(rgb/12.92,pow((rgb+.055)/1.055,2.4),step(.04045,rgb));
    return float4(light,best.alpha);
}
float4 ps(float4 p:SV_Position):SV_Target {
    float d=nativeDepth.Load(int3(int2(p.xy),0));
    if(!(d>=0 && d<=1) || (d==0 && (flags&1u)==0)) discard;
    float2 ndc=(p.xy/targetSize-.5)*float2(2,-2);
    // Solid surfaces already have their own lighting and depth. Only extend
    // an uncovered upward ray outside the primary with a measured sky texel.
    if((flags&8u)!=0) {
        if(d!=0) discard;
        float3 ray=mul(float4(ndc,0,1),cameras[0].inverseClip).xyw;
        if(ray.z>0 && all(abs(ray.xy)<=ray.z)) discard;
        float elevation=dot(normalize(float3(ray.xy*sourceLens,ray.z)),worldUp);
        if(elevation<=0) discard;
        Winner sky=(Winner)0;
        [loop] for(int view=1;view<int(numViews);++view) {
            Camera c=cameras[view];
            float3 r=mul(float4(ndc,0,1),c.inverseClip).xyw;
            if(r.z<=0) continue;
            float2 uv=.5+r.xy/r.z*float2(.5,-.5);
            float m=margin(uv);
            if(m<=sky.score || !farPlane(readDepth(view,uv,c.size))) continue;
            float2 delta=2/c.size;
            if(!farPlane(readDepth(view,uv+float2(delta.x,0),c.size)) ||
               !farPlane(readDepth(view,uv-float2(delta.x,0),c.size)) ||
               !farPlane(readDepth(view,uv+float2(0,delta.y),c.size)) ||
               !farPlane(readDepth(view,uv-float2(0,delta.y),c.size))) continue;
            sky.score=m;sky.index=view;sky.uv=uv;
        }
        if(sky.score<=0) discard;
        sky.alpha=smoothstep(0,.04,sky.score)*smoothstep(0,.08,elevation);
        [unroll] for(int slot=1;slot<5;++slot) {
            [branch] if(sky.index==slot) return shade(worlds[slot],depths[slot],cameras[slot],sky);
        }
        discard;
    }
    Winner best=(Winner)0,second=(Winner)0;
    best.index=-1;
    second.index=-1;
    // Keep the expensive orbit search out of unrolled texture branches.
    // The primary is authoritative except in its verified overlap band.
    bool locked=false;
    bool soften=(flags&2u)!=0;
    [loop] for(int i=0;i<int(numViews);++i) {
        Winner candidate;
        consider(i,cameras[i],ndc,d,candidate);
        choose(candidate,locked,best,second);
        if(i==0 && cameras[0].primary!=0 && best.index==0) {
            locked=true;
            if(!soften || margin(best.uv)>=.055) break;
        }
    }
    if(best.index<0) {
        if(d!=0 || (flags>>16)==0) discard;
        float3 r=mul(float4(ndc,0,1),cameras[0].inverseClip).xyw;
        if(r.z>0 && all(abs(r.xy)<=r.z)) discard;
        // Undo the primary lens scaling before measuring elevation in LH axes.
        float altitude=dot(normalize(float3(r.xy*sourceLens,r.z)),worldUp);
        if(altitude<=0) discard;
        float4 sky=previousSky.Load(int3(0,0,0));
        if(sky.w==0) discard;
        return float4(sky.rgb,smoothstep(0,.16,altitude));
    }
    float w=0;
    if(soften && second.index>=0) {
        if(locked) w=(1-smoothstep(0,.055,margin(best.uv)))*smoothstep(0,.045,margin(second.uv));
        else w=.5*(1-smoothstep(0,.22,(best.score-second.score)/max(best.score,1e-6)));
    }
    // Fetch a second color only across an observed seam. If LitStereo
    // already drew the primary, use that as the blend destination.
    bool keep=locked && (flags&4u)!=0;
    if(keep && w<=0) discard;
    float4 primary=0,secondary=0;
    [unroll] for(int k=0;k<5;++k) {
        [branch] if((!keep && best.index==k) || (w>0 && second.index==k)) {
            Winner v=best;
            if(second.index==k) v=second;
            float4 color=shade(worlds[k],depths[k],cameras[k],v);
            if(second.index==k) secondary=color;
            else primary=color;
        }
    }
    if(keep) return float4(secondary.rgb,secondary.a*w);
    return lerp(primary,secondary,w);
}
)hlsl";
#ifdef GW2VR_BAKE_SHADERS
public:
#endif
    static ComPtr<ID3DBlob> compile(const char* name,const char* target) {
#ifdef GW2VR_FIXED_SHADERS
        return baked::panorama(name,target);
#else
        ComPtr<ID3DBlob> bytes,errors;
        if(FAILED(D3DCompile(shader_,sizeof(shader_)-1,"PanoramaStereo",nullptr,nullptr,name,target,
                             D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&bytes,&errors)))
            throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):
                                      "Compile panorama lighting");
        return bytes;
#endif
    }
    bool owns(ID3D11DeviceChild* child) const {
        ComPtr<ID3D11Device> owner;
        if(child) child->GetDevice(&owner);
        return device_ && owner.Get()==device_.Get();
    }
    ComPtr<ID3D11Resource> texture(ID3D11View* view,UINT width,UINT height) const {
        if(!owns(view) || !width || !height) return {};
        ComPtr<ID3D11Resource> res;
        ComPtr<ID3D11Texture2D> tex;
        view->GetResource(&res);
        if(!res || FAILED(res.As(&tex))) return {};
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        if(d.Width!=width || d.Height!=height || d.SampleDesc.Count!=1 || d.ArraySize!=1 || d.MipLevels!=1)
            return {};
        return res;
    }
    DXGI_FORMAT format(ID3D11ShaderResourceView* srv,UINT w,UINT h) const {
        if(!texture(srv,w,h)) return DXGI_FORMAT_UNKNOWN;
        D3D11_SHADER_RESOURCE_VIEW_DESC d{};
        srv->GetDesc(&d);
        return d.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D && !d.Texture2D.MostDetailedMip ?
               d.Format:DXGI_FORMAT_UNKNOWN;
    }
    bool store(const Sample& frame,const CameraDelta& delta,bool primary) {
        const auto& f=frame.info;
        const uint64_t pixels=uint64_t(f.width)*f.height;
        if(!params_ || count_>=limit || (primary && count_) || pixels>pixelLimit-pixels_ ||
           !(std::isfinite(f.zFar) && f.zFar>.08f) ||
           !(std::hypot(delta.translation[0],delta.translation[1],delta.translation[2])<=42.f)) return false;
        float matrix[16];
        if(!eyeClipMatrix({f.lens,1,0,.08f},Eye{},matrix,&delta)) return false;
        const auto color=format(frame.world.Get(),f.width,f.height);
        if((color!=DXGI_FORMAT_B8G8R8A8_UNORM && color!=DXGI_FORMAT_R8G8B8A8_UNORM) ||
            format(frame.depth.Get(),f.width,f.height)!=DXGI_FORMAT_R32_FLOAT) return false;
        views_[count_++]={f,delta,frame.world,frame.depth,primary};
        pixels_+=pixels;
        return true;
    }
public:
    void init(ID3D11Device* device) {
        if(!device) throw std::runtime_error("Missing panorama device");
        if(device_.Get()==device && params_) return;
        *this=PanoramaStereo{};
        device_=device;
        auto vs=compile("vs","vs_5_0"),ps=compile("ps","ps_5_0");
        check(device->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,&vs_),"Panorama VS");
        check(device->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&ps_),"Panorama PS");
        auto sky=compile("skyPS","ps_5_0");
        check(device->CreatePixelShader(sky->GetBufferPointer(),sky->GetBufferSize(),nullptr,&skyPS_),"History sky");
        D3D11_TEXTURE2D_DESC tint{};
        tint.Width=tint.Height=tint.ArraySize=tint.SampleDesc.Count=tint.MipLevels=1;
        tint.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        tint.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        ComPtr<ID3D11Texture2D> tex;
        check(device->CreateTexture2D(&tint,nullptr,&tex),"History sky measurement");
        check(device->CreateRenderTargetView(tex.Get(),nullptr,&skyRT_),"History sky target");
        check(device->CreateShaderResourceView(tex.Get(),nullptr,&skySRV_),"History sky sample");
        D3D11_SAMPLER_DESC s{};
        s.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        s.ComparisonFunc=D3D11_COMPARISON_NEVER;
        s.MaxAnisotropy=1;
        check(device->CreateSamplerState(&s,&sampler_),"Panorama sampler");
        D3D11_BLEND_DESC blends{};
        auto& blend=blends.RenderTarget[0];
        blend.BlendEnable=TRUE;
        blend.SrcBlend=D3D11_BLEND_SRC_ALPHA;
        blend.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
        blend.SrcBlendAlpha=D3D11_BLEND_ONE;
        blend.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
        blend.BlendOp=blend.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        blend.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        check(device->CreateBlendState(&blends,&blend_),"Panorama blend");
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=sizeof(Parameters);
        b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        check(device->CreateBuffer(&b,nullptr,&params_),"Panorama constants");
    }
    void reset() { views_={}; count_=0; pixels_=0; movementMask_=skyView_=0; }
    unsigned count() const { return count_; }
    void movementView(unsigned i) {if(i>0 && i<count_) movementMask_|=1u<<(8+i);}
    void skyBackup(unsigned i) {if(i>0 && i<count_) skyView_=i;}
    // The first, optional, identity view is authoritative. Every other
    // delta must be the SAME LH source-to-anchor change as native append.
    bool add(const Sample& primary) { return store(primary,{{1,0,0,0,1,0,0,0,1},{}},true); }
    bool add(const Sample& secondary,const CameraDelta& toAnchor) { return store(secondary,toAnchor,false); }
    // keepPrimary is only for a successful LitStereo draw with the same
    // primary frame, projection, native depth and reconstruction mode.
    bool draw(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h,const Eye& eye,
              ID3D11ShaderResourceView* eyeDepth,bool fillGaps=true,bool soften=false,
              bool keepPrimary=false,bool skyOnly=false) {
        if(skyOnly && (count_<2 || !views_[0].primary || !fillGaps || !soften)) return false;
        if(!count_ || !owns(ctx) || format(eyeDepth,w,h)!=DXGI_FORMAT_R32_FLOAT) return false;
        auto destination=texture(rt,w,h);
        if(!destination) return false;
        D3D11_RENDER_TARGET_VIEW_DESC output{};
        rt->GetDesc(&output);
        if(output.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D || output.Texture2D.MipSlice ||
           (output.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT &&
            output.Format!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB && output.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB))
            return false;
        const auto& primary=views_[0].info;
        Parameters data{{float(w),float(h)},count_,(fillGaps?1u:0u)|(soften?2u:0u)|(keepPrimary?4u:0u),
                        {},{},0,{primary.lens.tanX,primary.lens.tanY},{}};
        ID3D11ShaderResourceView* input[2*limit+1]{};
        for(unsigned i=0;i<count_;++i) {
            const auto& v=views_[i];
            auto& c=data.cameras[i];
            ComPtr<ID3D11Resource> resource;
            v.world->GetResource(&resource);
            if(resource.Get()==destination.Get()) return false;
            // Invert exactly the same rigid pose and eye projection as
            // the native geometry pass, including asymmetric XR lenses.
            float matrix[16];
            if(!eyeClipMatrix({v.info.lens,1,0,.08f},eye,matrix,&v.toAnchor)) return false;
            DirectX::XMFLOAT4X4 x;
            std::memcpy(&x,matrix,sizeof(x));
            DirectX::XMStoreFloat4x4(&x,DirectX::XMMatrixInverse(nullptr,DirectX::XMLoadFloat4x4(&x)));
            std::memcpy(c.inverse,&x,sizeof(x));
            for(float n:c.inverse) if(!std::isfinite(n)) return false;
            c.size[0]=float(v.info.width);
            c.size[1]=float(v.info.height);
            c.farZ=v.info.zFar;
            c.primary=v.primary?1u:0u;
            if(movementMask_ & (1u<<(8+i))) {
                CameraDelta axes;
                if(relativeCamera(v.info.camera,v.info.camera,axes)) {
                    sourceWorldUp(v.info.camera,c.vertical);
                    c.validAxes=1.f;
                    c.lens[0]=v.info.lens.tanX;
                    c.lens[1]=v.info.lens.tanY;
                }
            }
            input[i]=v.depth.Get();
            input[limit+i]=v.world.Get();
        }
        input[2*limit]=eyeDepth;
        const bool sky=!skyOnly && soften && fillGaps && skyView_ && views_[0].primary;
        if(sky || skyOnly) sourceWorldUp(primary.camera,data.worldUp);
        if(skyOnly) data.flags|=8u;
        data.flags|=movementMask_|(sky?skyView_<<16:0u);
        ctx->UpdateSubresource(params_.Get(),0,nullptr,&data,0,0);
        const D3D11_VIEWPORT viewport{0,0,float(w),float(h),0,1};
        ctx->RSSetState(nullptr);
        ctx->RSSetViewports(1,&viewport);
        ctx->OMSetBlendState(soften?blend_.Get():nullptr,nullptr,~0u);
        ctx->OMSetDepthStencilState(nullptr,0);
        ctx->OMSetRenderTargets(1,&rt,nullptr);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs_.Get(),nullptr,0);
        ctx->GSSetShader(nullptr,nullptr,0);
        ctx->PSSetShader(ps_.Get(),nullptr,0);
        ctx->PSSetConstantBuffers(0,1,params_.GetAddressOf());
        ctx->PSSetSamplers(0,1,sampler_.GetAddressOf());
        ctx->PSSetShaderResources(0,2*limit+1,input);
        if(sky) {
            const D3D11_VIEWPORT one{0,0,1,1,0,1};
            ctx->RSSetViewports(1,&one);
            ctx->OMSetRenderTargets(1,skyRT_.GetAddressOf(),nullptr);
            ctx->OMSetBlendState(nullptr,nullptr,~0u);
            ctx->PSSetShader(skyPS_.Get(),nullptr,0);
            ctx->Draw(3,0);
            ctx->OMSetRenderTargets(1,&rt,nullptr);
            ctx->OMSetBlendState(blend_.Get(),nullptr,~0u);
            ctx->RSSetViewports(1,&viewport);
            ctx->PSSetShader(ps_.Get(),nullptr,0);
            ctx->PSSetShaderResources(11,1,skySRV_.GetAddressOf());
        }
        ctx->Draw(3,0);
        ID3D11ShaderResourceView* none[2*limit+2]{};
        ID3D11SamplerState* clear=nullptr;
        ctx->PSSetShaderResources(0,2*limit+2,none);
        ctx->PSSetSamplers(0,1,&clear);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        if(soften) ctx->OMSetBlendState(nullptr,nullptr,~0u);
        return true;
    }
};
} // namespace vr
