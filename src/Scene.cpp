#include "Scene.h"

#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace vr {
namespace {
using Microsoft::WRL::ComPtr;
constexpr float pi = 3.14159265f;
constexpr unsigned shadowSize = 2048;

struct V {
    float x, y, z;
    V operator+(V v) const { return {x+v.x, y+v.y, z+v.z}; }
    V operator-(V v) const { return {x-v.x, y-v.y, z-v.z}; }
    V operator*(float f) const { return {x*f, y*f, z*f}; }
};
constexpr V X{1,0,0}, Y{0,1,0}, Z{0,0,1};
V radial(float a) { return {std::sin(a), 0, -std::cos(a)}; }
V color(unsigned rgb) {
    return {float(rgb>>16)/255, float((rgb>>8)&255)/255, float(rgb&255)/255};
}
struct Vertex { V p, n, tint; };
const V stone = color(0xeed2a4), ivory = color(0xffe4b5), red = color(0xc54032),
        jade = color(0x19878c), bronze = color(0x9d5732), gold = color(0xffc257),
        pine = color(0x164c59), ink = color(0x34263a);

// Generate the entire world once, with a stable seed for repeatable A/B tests.
struct Court {
    std::vector<Vertex> v;
    uint32_t seed = 419;
    float random() {
        seed = 1664525 * seed + 1013904223;
        return float(seed >> 8) / 16777216;
    }
    void triangle(V a, V b, V c, V tint) {
        V s = b-a, t = c-a;
        V n{s.y*t.z-s.z*t.y, s.z*t.x-s.x*t.z, s.x*t.y-s.y*t.x};
        float l2 = n.x*n.x + n.y*n.y + n.z*n.z;
        if (l2 < 1e-12f) return;
        n = n * (1 / std::sqrt(l2));
        for (V p : {a,b,c}) v.push_back({p,n,tint});
    }
    void quad(V a, V b, V c, V d, V tint) {
        triangle(a,b,c,tint);
        triangle(c,d,a,tint);
    }
    void tube(V p, float h, float r, float top, V tint, int sides = 12) {
        for (int i = 0; i < sides; ++i) {
            V a = radial(2*pi*i/sides), b = radial(2*pi*(i+1)/sides);
            V q = p+Y*h;
            quad(p+a*r, p+b*r, q+b*top, q+a*top, tint);
            triangle(q, q+a*top, q+b*top, tint);
            triangle(p, p+a*r, p+b*r, tint);
        }
    }
    void oval(V center, V radii, V tint, int sides = 10) {
        auto point = [&](int i, int j) {
            float a = pi*(float(i)/sides-.5f);
            V p = radial(2*pi*j/sides)*std::cos(a);
            return center+V{p.x*radii.x, std::sin(a)*radii.y, p.z*radii.z};
        };
        for (int i = 0; i < sides; ++i)
            for (int j = 0; j < sides; ++j)
                quad(point(i,j), point(i+1,j), point(i+1,j+1), point(i,j+1), tint);
    }
    void beam(V a, V b, V depth, float h, V tint) {
        V up = Y*h;
        quad(a,b,b+up,a+up,tint);
        quad(a+depth,b+depth,b+depth+up,a+depth+up,tint);
        quad(a,b,b+depth,a+depth,tint);
        quad(a+up,b+up,b+depth+up,a+depth+up,tint);
        for (V c : {a,b}) quad(c,c+up,c+up+depth,c+depth,tint);
    }

    // The silhouette is a separate mesh in the scene, never attached to either eye.
    void traveler() {
        const V center{0,0,-3};
        auto at = [&](float x, float y, float z) { return center+V{x,y,z}; };
        for (float s : {-1.f,1.f}) {
            V foot = at(.126f*s,0,-.07f*s);
            tube(foot,.54f,.08f,.106f,ink);
            oval(foot+V{0,.08f,-.035f},{.103f,.083f,.15f},color(0x502931));
            tube(foot+Y*.21f,.038f,.093f,.094f,bronze);
            oval(at(.275f*s,.934f,-.02f),{.093f,.252f,.105f},pine);
            oval(at(.325f*s,.75f,-.04f),{.083f,.099f,.085f},bronze);
        }
        tube(at(0,.31f,0),.82f,.245f,.177f,pine);
        // Pleated cloak, swept slightly to one side with an inlaid gold hem.
        auto cape = [&](int i, float t) {
            float a = (i-10)*.187f;
            float r = .244f+t*(.163f+.017f*std::cos(10*a));
            return at(r*std::sin(a)-.085f*t*t,
                      1.17f-t*(.886f+.066f*std::cos(4*a)),
                      r*std::cos(a)*.71f+.118f*t*t);
        };
        for (int i=0; i<20; ++i) {
            float a = 0;
            for (float b : {.47f,.91f,.944f,1.f}) {
                quad(cape(i,a),cape(i+1,a),cape(i+1,b),cape(i,b),b==.944f ? gold : red);
                a=b;
            }
        }
        // Compass embroidery on the back.
        V c = at(-.012f,.819f,.267f);
        for (float sx : {-1.f,1.f}) for (float sy : {-1.f,1.f})
            triangle(c+Y*(.167f*sy)-Z*(.068f*sy),c+X*(.118f*sx),
                     c+X*(.028f*sx)+Y*(.034f*sy)-Z*(.014f*sy),gold);
        oval(at(0,1.149f,0),{.32f,.146f,.239f},color(0x992137));
        tube(at(0,1.15f,0),.035f,.302f,.298f,gold);
        oval(at(0,1.385f,0),{.214f,.237f,.228f},red);
        tube(at(0,1.452f,0),.229f,.205f,0,red);
        V staff = at(.366f,0,-.04f);
        tube(staff,1.485f,.022f,.029f,bronze);
        tube(staff+Y*1.43f,.099f,.043f,.078f,gold);
        tube(staff+Y*1.529f,.109f,.028f,.085f,jade,6);
        tube(staff+Y*1.638f,.123f,.085f,0,color(0x43f3d4),6);
        for (int i=0;i<4;++i)
            tube(staff+Y*(.885f+i*.043f),.021f,.038f,.038f,gold,8);
    }

    void arcade() {
        constexpr int bays=12;
        for (int i=0; i<bays; ++i) {
            float angle = i*2*pi/bays;
            V back = radial(angle), across = radial(angle+pi/2);
            V base = radial(angle-pi/bays)*8;
            tube(base,.22f,.60f,.60f,stone);
            tube(base+Y*.22f,.14f,.59f,.436f,ivory);
            tube(base+Y*.36f,2.52f,.409f,.351f,stone);
            tube(base+Y*.40f,.086f,.42f,.42f,jade);
            tube(base+Y*2.87f,.095f,.409f,.409f,gold);
            tube(base+Y*2.96f,.22f,.41f,.548f,ivory);
            tube(base+Y*3.18f,2.25f,.431f,.431f,stone,8);
            const V p = back*7.38f;
            // Recessed voussoirs and keystones around a round opening.
            for (int j=0; j<17; ++j) {
                auto arch = [&](int k, float rad) {
                    float t = pi*k/17;
                    return p+Y*(3.17f+std::sin(t)*rad)+across*(std::cos(t)*rad);
                };
                V a = arch(j,1.716f), b = arch(j+1,1.716f);
                V l = arch(j,2.045f), r = arch(j+1,2.045f);
                V d = back*.683f;
                quad(a,b,r,l,j==8 ? gold : ivory*(.90f+random()*.1f));
                quad(a,b,b+d,a+d,stone);
                quad(l,r,r+d,l+d,stone);
                quad(l+d,r+d,b+d,a+d,stone);
            }
            auto rail = [&](float y, float h, V col, float inset) {
                V start = p+Y*y-back*inset;
                beam(start-across*2.14f, start+across*2.14f,back*(.683f+2*inset),h,col);
            };
            rail(5.20f,.21f,stone,.01f);
            rail(5.41f,.103f,gold,.079f);
            rail(5.513f,.22f,jade,.16f);
            rail(5.733f,.09f,ivory,.21f);
            rail(-.19f,.49f,stone,-.15f);
            rail(.30f,.078f,ivory,-.093f);
            // Pennants face inward. Painted diamonds make stereo drift visible.
            const V normal = radial(angle-pi/bays), side = radial(angle-pi/bays+pi/2);
            V flag = base-normal*.571f+Y*4.90f;
            const V fabrics[] = {jade,color(0x6449a0),color(0x195895),red};
            V cloth = i%3==2 ? color(0x9d3944) : fabrics[i/3];
            auto diamond = [&](V center, float w, float h, V tint) {
                quad(center+Y*h,center+side*w,center-Y*h,center-side*w,tint);
            };
            beam(flag-side*.599f, flag+side*.599f,normal*.144f,.075f,gold);
            V a = flag-side*.403f, b = flag+side*.403f;
            quad(a,b,b-Y*2.91f,a-Y*2.91f,cloth);
            triangle(a-Y*2.91f,b-Y*2.91f,flag-Y*3.41f,cloth);
            for (V q : {a+side*.052f,b-side*.071f})
                quad(q-normal*.005f,q-normal*.005f+side*.019f,
                     q-normal*.005f+side*.019f-Y*2.95f,q-normal*.005f-Y*2.95f,gold);
            V center = flag-Y*1.77f;
            diamond(center-normal*.009f,.273f,.66f,gold);
            diamond(center-normal*.013f,.216f,.528f,cloth);
            diamond(center-normal*.017f,.116f,.238f,ivory);
        }
    }

    void spire(V p, float h, V shade) {
        tube(p-Y*15,h+15,2.6f,1.42f,ivory);
        tube(p+Y*(h-1.42f),.43f,1.57f,1.97f,stone);
        tube(p+Y*(h-1.18f),.18f,1.97f,1.97f,gold);
        tube(p+Y*(h-1),1,1.8f,1.8f,shade);
        for (int j=0;j<10;++j) {
            tube(p+Y*(h-1.1f)+radial(j*pi/5)*1.78f,1.2f,.154f,.15f,stone,5);
            V front = radial(j*pi/5);
            V side = radial(j*pi/5+pi/2)*.19f;
            V ledge = p + Y*(h-4.28f)+front*1.747f;
            V sill = p + Y*(h-2.31f)+front*1.618f;
            quad(ledge-side,ledge+side,sill+side,sill-side,pine);
            triangle(sill-side,sill+side,sill+Y*.34f,pine);
        }
        tube(p+Y*h,3.66f,2.26f,.39f,shade);
        tube(p+Y*(h+.71f),.114f,1.982f,1.943f,gold);
        tube(p+Y*(h+3.66f),1.92f,.397f,0,gold);
        tube(p+Y*(h+4.13f),.387f,.36f,.309f,gold);
    }

    void valley() {
        for (int tier=0;tier<3;++tier) {
            constexpr int n=144;
            V foot[n], peak[n], edge[n];
            float d = 57.f+tier*72;
            for (int i=0;i<n;++i) {
                V dir = radial(i*2*pi/n);
                float h = (.6f*std::sin(i*.466f+2*tier)+random()-.6f)*.113f;
                h = d*(.069f+tier*.129f+h);
                foot[i]=dir*(d*.81f)-Y*(d*.17f);
                peak[i]=dir*(d+d*.054f*random())+Y*h;
                edge[i] = peak[i]*.79f+foot[i]*.21f;
            }
            for (int i=0;i<n;++i) {
                int j=(i+1)%n;
                V cliff = color(tier==0 ? 0x237575 : 0x395a86)*(.8f+.2f*random());
                quad(foot[i],foot[j],edge[j],edge[i],cliff);
                quad(edge[i],edge[j],peak[j],peak[i],
                     tier==2 || peak[i].y>30 ? color(0xe1f5ff) : cliff);
            }
        }
        for (int i=0;i<12;++i) {
            float a=i*pi/6;
            V site=radial(a+.14f*std::sin(9.f*i+.58f))*32;
            V roof=i%2 ? red : pine;
            spire(site,6+random()*3,roof);
            spire(site+radial(a+pi/2)*4.5f,4.f,roof);
            // Tall cypresses and copper-leaf trees, each visible through the bays.
            for (int j=0;j<6;++j) {
                V p=radial(a+random()*.43f-.215f)*(13+random()*8);
                tube(p-Y*10,10,1.245f,.82f,pine,5);
                tube(p,2+random()*3,.843f,0,pine,7);
            }
            V p=radial(a+.23f)*10.4f;
            tube(p-Y*5,8.4f,.46f,.195f,bronze,7);
            V leaf=i%3 ? color(0xff991a) : color(0xd65323);
            for (int j=0;j<12;++j) {
                V q=p+radial(j*4.18f)*(1.5f*random())+Y*(2.15f+random()*2.7f);
                oval(q,{.90f,.76f,.97f},leaf*(.82f+.22f*random()),5);
                for (int k=0;k<3;++k)
                    oval(q+radial(k*2.1f+j)*.71f+Y*.21f,{.52f,.438f,.535f},leaf*(.85f+.114f*k),4);
            }
        }
    }

    void hoop(V center, V a, V b, V normal, V tint, float thickness) {
        auto p = [&](int j) {
            float t = 2*pi*j/52;
            return a*std::cos(t)+b*std::sin(t);
        };
        for (int i=0;i<52;++i) {
            V r = p(i), s = p(i+1);
            V l = r*(1-thickness), k = s*(1-thickness);
            for (float face : {-1.f,1.f}) {
                V c = center+normal*face;
                quad(c+r,c+s,c+k,c+l,tint);
            }
            quad(center+r+normal,center+s+normal,center+s-normal,center+r-normal,tint);
            quad(center+l+normal,center+k+normal,center+k-normal,center+l-normal,tint);
        }
    }

    void landmarks() {
        // East and west have matching plinths but distinct outlines. This makes
        // handedness and yaw errors immediately apparent when looking around.
        for (V p : {X*4.73f,X*(-4.73f)}) {
            tube(p,.17f,.894f,.894f,stone);
            tube(p+Y*.17f,.169f,.821f,.676f,ivory);
            tube(p+Y*.339f,.496f,.67f,.552f,pine);
            tube(p+Y*.835f,.071f,.604f,.73f,gold);
            tube(p+Y*.906f,.101f,.764f,.764f,ivory);
            tube(p+Y*1.007f,.058f,.696f,.696f,bronze);
        }

        // A brass orrery with tilted ecliptic rings on the west side.
        V o = X*(-4.73f)+Y*1.92f;
        tube(o-Y*.88f,1.87f,.036f,.023f,gold);
        oval(o,{.437f,.437f,.437f},jade,16);
        hoop(o,Y*.825f,Z*.825f,X*.048f,gold,.069f);
        hoop(o,Y*.723f,X*.723f,Z*.037f,bronze,.074f);
        V axis=(Z*.866f+Y*.50f);
        hoop(o,X*.95f,axis*.95f,(Y*.866f-Z*.50f)*.025f,gold,.069f);
        for (float sign : {-1.f,1.f})
            oval(o+axis*(.914f*sign),{.117f,.117f,.117f},red);
        oval(o+Y*.99f,{.081f,.081f,.081f},gold);

        // Faceted blue crystals on the east side.
        V p = X*4.73f+Y*1.056f;
        for (int i=0;i<7;++i) {
            V d=radial(2*pi*i/6);
            float h = i==6 ? 1.93f : .57f+.55f*random();
            V a=p+d*(i==6 ? 0.f:.39f);
            V b=a+d*(i==6 ? 0.f:.22f)+Y*h;
            V crystal = i==6 ? color(0x3e96ff) : color(0x35d6d0);
            float radius = i==6 ? .329f : .159f;
            for (int j=0;j<6;++j) {
                V l=radial(2*pi*j/6)*radius, r=radial(2*pi*(j+1)/6)*radius;
                V c=b-Y*(radius*1.42f);
                quad(a+l,a+r,c+r,c+l,crystal*(.8f+.22f*random()));
                triangle(c+l,c+r,b,crystal*1.26f);
            }
        }

        // A compass dial marks the direction behind the starting view.
        V base=Z*5.95f;
        tube(base,.26f,1.48f,1.48f,stone);
        tube(base+Y*.26f,.25f,1.34f,1.063f,pine);
        tube(base+Y*.51f,.105f,1.14f,1.14f,gold);
        o = base+Y*1.92f;
        hoop(o,Y*1.42f,X*1.42f,Z*.156f,jade,.155f);
        hoop(o,Y*1.36f,X*1.36f,Z*.169f,gold,.042f);
        hoop(o,Y*1.235f,X*1.235f,Z*.166f,gold,.032f);
        for (int i=0;i<8;++i) {
            float a = i*pi/4;
            V spoke = X*std::cos(a)+Y*std::sin(a);
            V tip = o+spoke*(i%2 ? .936f : 1.24f);
            V s = (X*(-std::sin(a))+Y*std::cos(a))*.306f;
            V b = o+spoke*.233f;
            triangle(b+s,tip,o-Z*.326f,ivory);
            triangle(b-s,tip,o-Z*.326f,gold);
        }
        oval(o-Z*.291f,{.226f,.226f,.141f},red);
    }

    Court() {
        v.reserve(112000);
        // Flag the paving for the procedural mosaic in the fragment shader.
        tube({0,-.73f,0},.73f,8.65f,8.65f,{-1,0,0},48);
        valley();
        arcade();
        traveler();
        landmarks();
    }
};

constexpr char hlsl[] = R"hlsl(
cbuffer EyeParams : register(b0) {
    float4 q;
    float3 pos;
    float pad;
    float4 fov;
};
Texture2D shadow : register(t0);
SamplerComparisonState pcf : register(s0);

static const float3 sun = normalize(float3(-.68,.97,.38));
static const float3 right = normalize(cross(float3(0,1,0),sun));
static const float3 up = cross(sun,right);
float4 light(float3 p : POSITION) : SV_Position {
    return float4(dot(p,right)/15,dot(p,up)/15,.5-dot(p,sun)/60,1);
}
float3 rotate(float3 v, float3 xyz) {
    return v+2*cross(xyz,cross(xyz,v)+v*q.w);
}

struct Vary {
    float4 clip : SV_Position;
    float3 p : POSITION;
    float3 n : NORMAL;
    float3 tint : COLOR;
};
Vary camera(float3 p : POSITION, float3 n : NORMAL, float3 tint : COLOR) {
    Vary v;
    float3 rel = rotate(p-pos,-q.xyz);
    float d = -rel.z;
    float2 ndc = (2*rel.xy-(fov.xz+fov.yw)*d)/(fov.yw-fov.xz);
    v.clip = float4(ndc,(d-.055)*(400/399.945),d);
    v.p=p; v.n=n; v.tint=tint;
    return v;
}

float hash(float2 p) {
    float3 t = frac(float3(p.xyx)*float3(.1031,.11369,.13787));
    t += dot(t,t.yzx + 19.19);
    return frac((t.x+t.y)*t.z);
}
float noise(float2 p) {
    float2 f = frac(p), i = floor(p);
    f=f*f*(3-2*f);
    return lerp(lerp(hash(i),hash(i+float2(1,0)),f.x),
                lerp(hash(i+float2(0,1)),hash(i+1),f.x),f.y);
}
float3 pavement(float2 p) {
    float2 tiles = p*float2(1.34,2.5);
    tiles.x += .5*(floor(tiles.y)%2);
    float2 s = abs(frac(tiles)-.5);
    float2 aa = max(.002,fwidth(tiles));
    float2 gap = smoothstep(.486-aa,.489+aa,s);
    float3 base = float3(.75,.67,.535)*(.62+.27*hash(floor(tiles)));
    base *= 1-.46*max(gap.x,gap.y);
    float r = length(p);
    float ring = min(abs(r-1.32),abs(r-5.48));
    float3 jade = float3(.032,.22,.245);
    float3 gold = float3(.91,.54,.135);
    if (ring<.205) {
        float2 spoke = abs(p)/max(.1,r);
        float2 k = float2(max(spoke.x,spoke.y),min(spoke.x,spoke.y));
        float pattern = abs(frac(k.y*21)-.5);
        base = ring>.17 || abs(ring-.133)<.009 || pattern*2+ring*9<.58 ? gold : jade;
    }
    if (r<1.12) {
        float2 t = abs(p);
        float2 b = abs(float2(p.x+p.y,p.y-p.x))*.7071;
        float axis = min(max(t.x,t.y)+4*min(t.x,t.y),
                         max(b.x,b.y)+4*min(b.x,b.y)+.18);
        if (axis<1.11) base = axis>.91 || r<.19 ? gold : jade;
    }
    // Fixed contact shadows for the traveler and the plinths.
    float2 a = p-float2(0,-3);
    base *= .56+.44*saturate(dot(a,a)*5);
    float pedestal = min(length(abs(p)-float2(4.73,0))-.87,length(p-float2(0,5.95))-1.46);
    base *= .57+.43*saturate(pedestal*2.7);
    base *= 1-.47*smoothstep(6.39,7.88,r);
    base *= .94+.094*noise(p*5.67);
    return base;
}
float occlusion(float3 p, float3 n) {
    float3 coord = light(p+.012*n).xyz;
    if (any(abs(coord.xy)>.993) || length(p)>14) return 1;
    float2 uv = coord.xy*float2(.5,-.5)+.5;
    float z = coord.z-.00018;
    float2 a=float2(.00034,.00017);
    float2 b=float2(-a.y,a.x);
    return .25*(shadow.SampleCmpLevelZero(pcf,uv+a,z)+shadow.SampleCmpLevelZero(pcf,uv-a,z)
              + shadow.SampleCmpLevelZero(pcf,uv+b,z)+shadow.SampleCmpLevelZero(pcf,uv-b,z));
}
float4 surface(Vary i, out float axial : SV_Target1) : SV_Target0 {
    // Optional reference view uses the same normalized axial depth as Good Render.
    axial = saturate(-rotate(i.p-pos,-q.xyz).z / 400.0);
    float3 n = i.n * (dot(i.n,pos-i.p)<0 ? -1:1);
    float3 tint = i.tint.x < 0 ? pavement(i.p.xz) : i.tint*i.tint;
    float direct = saturate(dot(n,sun))*occlusion(i.p,n);
    float3 sky = lerp(float3(.34,.26,.25),float3(.354,.448,.661),n.y*.5+.5);
    float3 c = tint*(sky+float3(1.12,.957,.753)*direct);
    float d = length(i.p-pos);
    c *= .898+.118*smoothstep(0,4,i.p.y);
    float fog = min(.61,1-exp(-.0064*max(0,d-6)));
    float3 haze = lerp(float3(.554,.762,.908),float3(.963,.818,.676),saturate(dot(sun,(i.p-pos)/d)));
    return float4(lerp(c,haze,fog),1);
}

struct Ray { float4 clip : SV_Position; float3 dir : TEXCOORD; };
Ray sky(uint id : SV_VertexID) {
    float2 uv = float2((id<<1)&2,id&2);
    Ray v;
    v.clip = float4(uv*float2(2,-2)+float2(-1,1),.999999,1);
    float2 xy = lerp(fov.xw,fov.yz,uv);
    v.dir=rotate(float3(xy,-1),q.xyz);
    return v;
}
float4 atmosphere(Ray i, out float axial : SV_Target1) : SV_Target0 {
    axial=1;
    float3 dir=normalize(i.dir);
    float h = saturate(dir.y);
    float3 sky=lerp(float3(.91,.932,.951),float3(.037,.241,.61),pow(h,.49));
    float2 p=dir.xz*2/(h+.12);
    float density = .55*noise(p)+.27*noise(p*2.2)+.13*noise(p*4.3)+.05*noise(p*9);
    float clouds=smoothstep(.491,.597,density+.048*noise(p*18));
    float3 c=lerp(sky,lerp(float3(.692,.80,.889),1,density),clouds);
    float s=saturate(dot(dir,sun));
    c += float3(1,.749,.41)*(.33*pow(s,17)+.63*smoothstep(.9979,.99835,s));
    return float4(c,1);
}
)hlsl";

void checked(HRESULT hr, const char* op) {
    if (FAILED(hr)) throw std::runtime_error(op);
}

ComPtr<ID3DBlob> compile(const char* entry, const char* profile) {
    ComPtr<ID3DBlob> shader, messages;
    if (FAILED(D3DCompile(hlsl, sizeof(hlsl)-1, "Courtyard", nullptr, nullptr,
                          entry, profile, D3DCOMPILE_ENABLE_STRICTNESS |
                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &shader, &messages))) {
        throw std::runtime_error(messages ? static_cast<const char*>(messages->GetBufferPointer())
                                          : "Scene shader compilation failed");
    }
    return shader;
}

void makeDepth(ID3D11Device* device, unsigned w, unsigned h,
               ComPtr<ID3D11DepthStencilView>& target,
               ComPtr<ID3D11ShaderResourceView>* srv = nullptr) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = w;
    desc.Height = h;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_R32_TYPELESS;
    desc.BindFlags = D3D11_BIND_DEPTH_STENCIL | (srv ? D3D11_BIND_SHADER_RESOURCE : 0u);
    ComPtr<ID3D11Texture2D> texture;
    checked(device->CreateTexture2D(&desc, nullptr, &texture), "Allocate scene depth");
    D3D11_DEPTH_STENCIL_VIEW_DESC dsv{};
    dsv.Format = DXGI_FORMAT_D32_FLOAT;
    dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    checked(device->CreateDepthStencilView(texture.Get(), &dsv, target.ReleaseAndGetAddressOf()),
            "Create scene depth view");
    if (srv) {
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format = DXGI_FORMAT_R32_FLOAT;
        view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipLevels = 1;
        checked(device->CreateShaderResourceView(texture.Get(), &view, srv->ReleaseAndGetAddressOf()),
                "Create scene shadow view");
    }
}
} // namespace

std::vector<Scene::CalibrationVertex> Scene::calibrationMesh() {
    Court court;
    std::vector<CalibrationVertex> result;
    result.reserve(court.v.size());
    for(const auto& v:court.v)
        result.push_back({{v.p.x,v.p.y,v.p.z},{v.n.x,v.n.y,v.n.z},{v.tint.x,v.tint.y,v.tint.z}});
    return result;
}

void Scene::init(ID3D11Device* device) {
    if (!device) throw std::runtime_error("Missing scene device");
    *this = Scene{};
    auto vs = [&](const char* entry, Ptr<ID3D11VertexShader>& shader) {
        auto code = compile(entry, "vs_4_0");
        checked(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr,
                                           &shader), "Create scene vertex shader");
        return code;
    };
    auto ps = [&](const char* entry, Ptr<ID3D11PixelShader>& shader) {
        auto code = compile(entry, "ps_4_0");
        checked(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr,
                                          &shader), "Create scene fragment shader");
    };
    auto input = vs("camera", camera_);
    vs("light", sun_);
    vs("sky", sky_);
    ps("surface", surface_);
    ps("atmosphere", atmosphere_);
    constexpr D3D11_INPUT_ELEMENT_DESC attrs[] = {
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"COLOR",0,DXGI_FORMAT_R32G32B32_FLOAT,0,24,D3D11_INPUT_PER_VERTEX_DATA,0}
    };
    checked(device->CreateInputLayout(attrs,3,input->GetBufferPointer(),input->GetBufferSize(),
                                      &layout_), "Create scene vertex layout");

    Court court;
    count_ = static_cast<unsigned>(court.v.size());
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = count_*sizeof(Vertex);
    desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    D3D11_SUBRESOURCE_DATA initial{court.v.data(),0,0};
    checked(device->CreateBuffer(&desc, &initial, &mesh_), "Upload courtyard");
    desc.ByteWidth = 48;
    desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    desc.Usage = D3D11_USAGE_DEFAULT;
    checked(device->CreateBuffer(&desc, nullptr, &params_), "Create eye transform buffer");
    D3D11_RASTERIZER_DESC raster{};
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    checked(device->CreateRasterizerState(&raster, &raster_), "Create scene rasterizer");
    makeDepth(device, shadowSize, shadowSize, shadow_, &shade_);
    D3D11_SAMPLER_DESC sample{};
    sample.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sample.AddressU = sample.AddressV = sample.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sample.MaxAnisotropy = 1;
    sample.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    checked(device->CreateSamplerState(&sample, &sampler_), "Create shadow sampler");
}

void Scene::draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target,
                 unsigned width, unsigned height, const Eye& eye, ID3D11RenderTargetView* axial) {
    if (!ctx || !target || !mesh_ || !width || !height ||
        !(eye.left<eye.right && eye.down<eye.up))
        throw std::runtime_error("Invalid scene view");
    // Some devices report different eye resolutions. Avoid alternating allocations.
    auto& depth = buffers_[buffers_[0].depth &&
        (width != buffers_[0].width || height != buffers_[0].height) ? 1 : 0];
    if (!depth.depth || width != depth.width || height != depth.height) {
        Ptr<ID3D11Device> device;
        ctx->GetDevice(&device);
        makeDepth(device.Get(), width, height, depth.depth);
        depth.width = width;
        depth.height = height;
    }
    const float data[] = {
        eye.orientation[0],eye.orientation[1],eye.orientation[2],eye.orientation[3],
        eye.position[0],eye.position[1],eye.position[2],0,
        eye.left,eye.right,eye.down,eye.up
    };
    ctx->UpdateSubresource(params_.Get(),0,nullptr,data,0,0);
    ctx->VSSetConstantBuffers(0,1,params_.GetAddressOf());
    ctx->PSSetConstantBuffers(0,1,params_.GetAddressOf());
    ctx->IASetInputLayout(layout_.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    unsigned stride = sizeof(Vertex), start = 0;
    ctx->IASetVertexBuffers(0,1,mesh_.GetAddressOf(),&stride,&start);
    ctx->RSSetState(raster_.Get());
    ctx->OMSetDepthStencilState(nullptr,0);
    ctx->OMSetBlendState(nullptr,nullptr,~0u);

    if (!baked_) {
        const D3D11_VIEWPORT viewport{0,0,float(shadowSize),float(shadowSize),0,1};
        ctx->RSSetViewports(1,&viewport);
        ctx->OMSetRenderTargets(0,nullptr,shadow_.Get());
        ctx->ClearDepthStencilView(shadow_.Get(),D3D11_CLEAR_DEPTH,1,0);
        ctx->VSSetShader(sun_.Get(),nullptr,0);
        ctx->PSSetShader(nullptr,nullptr,0);
        ctx->Draw(count_,0);
        baked_ = true;
    }
    const D3D11_VIEWPORT view{0,0,float(width),float(height),0,1};
    ctx->RSSetViewports(1,&view);
    ID3D11RenderTargetView* outputs[]{target, axial};
    ctx->OMSetRenderTargets(axial ? 2u : 1u, outputs, depth.depth.Get());
    ctx->ClearDepthStencilView(depth.depth.Get(),D3D11_CLEAR_DEPTH,1,0);
    ctx->VSSetShader(camera_.Get(),nullptr,0);
    ctx->PSSetShader(surface_.Get(),nullptr,0);
    ctx->PSSetShaderResources(0,1,shade_.GetAddressOf());
    ctx->PSSetSamplers(0,1,sampler_.GetAddressOf());
    ctx->Draw(count_,0);

    // Far-depth fullscreen sky. Covered samples are rejected by the depth test.
    ctx->IASetInputLayout(nullptr);
    ctx->VSSetShader(sky_.Get(),nullptr,0);
    ctx->PSSetShader(atmosphere_.Get(),nullptr,0);
    ctx->Draw(3,0);
    ID3D11ShaderResourceView* empty = nullptr;
    ctx->PSSetShaderResources(0,1,&empty);
    ctx->OMSetRenderTargets(0,nullptr,nullptr);
    ctx->RSSetState(nullptr);
}
} // namespace vr

