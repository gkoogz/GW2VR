R"hlsl(
// Probe the eye's image plane too. Looking only at reference rays biases
// the report toward what the desktop already saw. These are counters,
// never a reason to paint, erase or fill a pixel in either eye.
Texture2DArray<float4> historicalDepth:register(t8);
Texture2DArray<float4> historicalNormal:register(t9);
bool inLens(float3 p) {
    return p.z<-.08 && all(abs(p.xy)<-p.z*lens);
}
float3 fromEye(float3 p) {
    return offset+p+2*cross(q.xyz,cross(q.xyz,p)+q.w*p);
}
bool toEye(float3 p,out float2 uv,out float z) {
    float3 v=p-offset;
    float3 eye=v+2*cross(q.xyz,cross(q.xyz,v)-q.w*v);
    z=-eye.z;
    uv=(eye.xy/max(.08,z)-bounds.xw)/(bounds.yz-bounds.xw);
    return z>.08 && all(uv>0) && all(uv<1);
}
void measureEye(float2 uv) {
    count(16);
    // Directional coverage at two metric distances remains meaningful
    // for rays with no retained geometry. Empty depth may be genuine sky.
    int2 pixel=int2(uv*dims);
    uv=(pixel+.5)/dims;
    float3 ray=float3(lerp(bounds.xw,bounds.yz,uv),-1);
    bool nearInside=inLens(fromEye(ray*5));
    bool farInside=inLens(fromEye(ray*100));
    bool central=all(abs(uv-.5)<.25);
    if(nearInside) count(17);
    if(farInside) count(18);
    if(central) {
        count(19);
        if(nearInside) count(20);
        if(farInside) count(21);
    }
    float raw=observed.Load(int3(pixel,0));
    if(!(raw>0 && raw<=1)) {
        count(22);
        if(central) count(23);
        if(!farInside) count(24);
        if(central && !farInside) count(25);
        return;
    }
    count(26);
    float3 pointHere=fromEye(ray*(.08/raw));
    if(!inLens(pointHere)) {
        count(27);
        if(central) count(28);
        return;
    }
    int2 pixelThere=int2((.5+float2(.5,-.5)*pointHere.xy/(-pointHere.z*lens))*desktop);
    float d=sourceZ.Load(int3(pixelThere,0))*farZ;
    float tolerance=max(.06,-.012*pointHere.z);
    if(abs(d+pointHere.z)<tolerance) count(29);
    else if(d< -pointHere.z-tolerance) count(30);
    else count(31);
}
// A hole outside the source lens is unverifiable using this frame alone.
// A position previously observed from two viewpoints with matching depth,
// surface orientation and luma is useful independent evidence. Keep this
// separate from direct matches: even two observations can become outdated.
float3 inverseVector(OldView v,float3 a) {
    return a.x*v.x.xyz+a.y*v.y.xyz+a.z*v.z.xyz;
}
float3 forwardVector(OldView v,float3 a) {
    return float3(dot(v.x.xyz,a),dot(v.y.xyz,a),dot(v.z.xyz,a));
}
// Previously observed surfaces can be inside the desktop frustum too.
// Classify one only when a coherent foreground surface hides it, and the
// displaced eye ray clears that foreground sample by at least two pixels.
// This is a candidate for study. It is never a command to paint the eye.
bool hiddenOnDesktop(float3 pointHere,out float frontZ) {
    float depth=-pointHere.z;
    float2 at=(.5+float2(.5,-.5)*pointHere.xy/(depth*lens))*desktop;
    int2 base=int2(floor(at-.5));
    frontZ=0;
    if(any(base<0) || any(base+1>=int2(desktop))) return false;
    float nearest=farZ;
    [unroll] for(int k=0;k<4;++k) {
        float d=sourceZ.Load(int3(base+int2(k&1,k>>1),0))*farZ;
        if(!(d>.08 && d<depth-max(.12,.02*depth))) return false;
        nearest=min(nearest,d);
        frontZ=max(frontZ,d);
    }
    if(frontZ-nearest>max(.06,.012*frontZ)) return false;
    // Intersection of the eye ray and the original blocker's depth plane.
    // Ignore points beyond the eye or a nearly parallel ray.
    if(depth+offset.z<=.08 || frontZ+offset.z<=0) return false;
    float2 crossing=lerp(offset.xy,pointHere.xy,(frontZ+offset.z)/(depth+offset.z));
    float2 separation=(crossing/frontZ-pointHere.xy/depth)*(.5*desktop/lens);
    return dot(separation,separation)>=4;
}
void checkPreviouslySeen(uint2 cell,float2 uv) {
    count(32);
    count(48);
    if(oldCount<2) return;
    count(33);
    count(49);
    uint width,height,layers;
    historicalDepth.GetDimensions(width,height,layers);
    uint2 shape=uint2(width,height);
    uint i=(cell.x+cell.y*3+sequence)%oldCount;
    OldView a=earlier[i];
    int2 address=int2(uv*shape);
    int4 p=int4(address,int(a.projection.z),0);
    float d=historicalDepth.Load(p).w;
    float4 n=historicalNormal.Load(p);
    if(!(d>.1 && d<farZ && dot(n.xyz,n.xyz)>.9)) return;
    float2 xy=((address+.5)/shape-.5)/a.projection.xy;
    float3 pos=inverseVector(a,float3(xy,1)*d-float3(a.x.w,a.y.w,a.z.w));
    float3 normal=inverseVector(a,float3(n.xy,-n.z));
    float3 current=float3(pos.xy,-pos.z);
    bool hidden=inLens(current);
    float frontZ=0;
    if(hidden) {
        count(50);
        if(!hiddenOnDesktop(current,frontZ)) return;
        count(51);
    } else count(34);
    float2 at;
    float z;
    if(!toEye(current,at,z)) return;
    count(hidden?52:35);
    float3 direction=pos-float3(offset.xy,-offset.z);
    float facing=dot(normal,direction);
    if(facing*facing<.04*dot(direction,direction)) return;
    bool verified=false;
    [loop] for(uint j=0;j<oldCount;++j) {
        OldView b=earlier[j];
        if(abs(a.projection.w-b.projection.w)<90) continue;
        float3 other=forwardVector(b,pos)+float3(b.x.w,b.y.w,b.z.w);
        if(other.z<=.08) continue;
        float2 qUV=.5+other.xy*b.projection.xy/other.z;
        if(any(qUV<=0) || any(qUV>=1)) continue;
        int2 tile=int2(qUV*shape);
        int4 tap=int4(tile,int(b.projection.z),0);
        float4 test=historicalNormal.Load(tap);
        float3 axis=float3(test.xy,-test.z);
        if(dot(forwardVector(b,normal),axis)<.97 || abs(n.w-test.w)>.1*(.06+n.w+test.w)) continue;
        float depth=historicalDepth.Load(tap).w;
        if(!(depth>.08) || abs(depth-other.z)>.06*other.z) continue;
        float2 duv=((tile+.5)/shape-.5)/b.projection.xy;
        float3 delta=float3(duv,1)*depth-other;
        if(abs(dot(delta,axis))>.025+.003*depth) continue;
        verified=true;
        break;
    }
    if(!verified) return;
    count(hidden?53:36);
    // Classify only at the earlier point's actual position in this eye.
    // A nearer opaque blocker is expected, not missing scenery.
    float error=1e12,nearest=1e12;
    int2 origin=int2(floor(at*dims-.5));
    [unroll] for(int k=0;k<4;++k) {
        float v=observed.Load(int3(clamp(origin+int2(k&1,k>>1),0,int2(dims)-1),0));
        if(v>0 && v<=1) {
            nearest=min(nearest,.08/v);
            error=min(error,abs(z-.08/v));
        }
    }
    float tolerance=max(.08,.015*z);
    if(error>tolerance && nearest<z-tolerance) {count(hidden?54:37);return;}
    bool central=all(abs(at-.5)<.25);
    if(hidden) {
        if(central) count(58);
        if(frontZ<=5) count(61);
        if(error<=tolerance) {count(55);return;}
        count(56);
        if(central) count(59);
        if(frontZ<=5) count(62);
        if(nearest>1e10) {
            count(57);
            if(central) count(60);
        }
        return;
    }
    if(central) count(38);
    if(error<=tolerance) {count(39);return;}
    count(40);
    if(nearest>1e10) count(41);
    if(central) count(42);
    if(central && nearest>1e10) count(43);
}
)hlsl"
