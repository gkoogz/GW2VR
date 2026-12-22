R"hlsl(
// A closed, chisel-cut gold solid, in units of one cursor length.
// The origin is the click and the positive z axis points at the viewer.
// Trace only the pixels in the pointer's small projected bounds. Each
// eye sees the same cuts from its own position, including the sidewalls.
struct ChiselInterval {
    float back, front;
    float3 enter, exitFace;
};
ChiselInterval blankGold() {
    ChiselInterval h;
    h.back=-8; h.front=8; h.enter=h.exitFace=float3(0,0,1);
    return h;
}
void facet(inout ChiselInterval h, float3 p, float3 v, float3 n, float b) {
    // Restrict p+t*v to dot(n,x)<=b. The eye lies at the positive end.
    float d=dot(n,v),a=b-dot(n,p);
    float t=a/(abs(d)<1e-6 ? (d<0 ? -1e-6 : 1e-6) : d);
    if(d<0 && t>h.back) {h.back=t;h.enter=n;}
    if(d>=0 && t<h.front) {h.front=t;h.exitFace=n;}
}
void chiselOut(inout ChiselInterval h,ChiselInterval cut) {
    if(cut.back<=h.front && cut.front>=h.front) {
        h.front=cut.back;
        h.exitFace=-cut.enter;
    }
}
float2 goldTurn(float2 p,float2 sc) {
    return sc.y*p+sc.x*float2(-p.y,p.x);
}
float3 goldLocal(float3 p,float2 tilt,float2 spin,float2 roll) {
    p.xy=goldTurn(p.xy,roll);
    p.yz=goldTurn(p.yz,tilt);
    p.xz=goldTurn(p.xz,spin);
    return p;
}
float4 intersectGold(float3 p,float3 v,float3 light,float3 specular,float uncertain) {
    ChiselInterval h=blankGold();
    // Taper to a single point. Two steep bevels meet the broad polished
    // faces, a forty-degree ridge and a thick, dark heel.
    facet(h,p,v,float3(-1,.135,0),0);
    facet(h,p,v,float3(.79,-1,0),0);
    facet(h,p,v,float3(0,-.085,-1),0);
    facet(h,p,v,float3(-2.10,.273,1),0);
    facet(h,p,v,float3(1.698,-2.16,1),0);
    facet(h,p,v,float3(-.68,.0418,1),0);
    facet(h,p,v,float3(.431,-.604,1),0);
    facet(h,p,v,float3(.0,-.307,1),.0007);
    facet(h,p,v,float3(.08,.255,1),.349);
    facet(h,p,v,float3(.02,1,0),.994);
    facet(h,p,v,float3(1,.24,0),.901);
    // Concave fishtail with two planes that cut all the way through.
    ChiselInterval notch=blankGold();
    facet(notch,p,v,float3(.094,-1,-.095),-.553);
    facet(notch,p,v,float3(-1.49,-1,-.17),-1.173);
    chiselOut(h,notch);
    // Three off-centre chips. Their slopes expose the fresh inner gold.
    ChiselInterval chip=blankGold();
    facet(chip,p,v,float3(-1.53,1,-.42),-.299);
    facet(chip,p,v,float3(.315,1,-.32),.638);
    chiselOut(h,chip);
    chip=blankGold();
    facet(chip,p,v,float3(1,-1.05,-.28),-.648);
    facet(chip,p,v,float3(1,.98,-.49),.949);
    chiselOut(h,chip);
    chip=blankGold();
    facet(chip,p,v,float3(1,-.68,-.50),-.325);
    facet(chip,p,v,float3(1,.64,-.15),.519);
    chiselOut(h,chip);
    if(h.front<=h.back) return 0;
    float3 n=normalize(h.exitFace);
    float3 r=reflect(-normalize(v),n);
    float sun=saturate(dot(n,light));
    float sheen=pow(saturate(dot(r,specular)),12);
    float edge=1-saturate(dot(n,normalize(v)));
    // Linear light. A cool strip reflected in the bevel and a warm
    // broad highlight make the facets legible against light or dark.
    float band=smoothstep(.88,.992,abs(dot(r,float3(.942,-.243,.231))));
    float3 bronze=float3(.068,.025,.003);
    float3 gold=float3(.65,.304,.036);
    float3 c=bronze*(.27+.53*sun)+gold*(.59*sun*sun+.28*edge);
    c+=float3(.84,.55,.20)*sheen + float3(.73,.49,.20)*band;
    float crest=saturate((n.z-.90)*20)*saturate(-n.y*6);
    float flash=pow(saturate(dot(r,float3(-.925,.148,.350))),22);
    float3 edgeGold=float3(.94,.71,.317);
    c+=edgeGold*(crest*(.7+.3*sun)+.19*flash);
    // A depth edge can change confidence from one frame to the next.
    // Keep the gold point and the face intact. Only the heel changes
    // metal, at the same luminance, in the model's own coordinates.
    float heel=smoothstep(.69,.75,p.y+h.front*v.y);
    float luminance=dot(saturate(c),float3(.2126,.7152,.0722));
    float3 silver=luminance+min(luminance,1-luminance)*float3(-.15,.024,.205);
    c=lerp(c,silver,heel*uncertain);
    return float4(c,1);
}
// Screen Y increases down. The tapered edges bisect at 60.3 degrees in
// model space. Aim the heel down-right, leaving the point up-left.
static const float goldHeel=.7853981634;
static const float goldAxis=1.0526;
// p is the ray's intersection with the contact plane. vx and vy are
// the separation of adjacent pixel rays there. All motion pivots about
// p=0. Neither the contact nor its depth is wobbled or filtered.
float4 wedge(float3 p,float3 v,float3 vx,float3 vy,float phase,float uncertain) {
    float2 tilt,spin,roll;
    sincos(.137*sin(2*phase+.53),tilt.x,tilt.y);
    sincos(.197*sin(phase),spin.x,spin.y);
    sincos(goldAxis-goldHeel+.018*sin(phase+.74),roll.x,roll.y);
    p=goldLocal(p,tilt,spin,roll);
    v=goldLocal(v,tilt,spin,roll);
    vx=goldLocal(vx,tilt,spin,roll);
    vy=goldLocal(vy,tilt,spin,roll);
    float3 light=goldLocal(normalize(float3(-.7,-.5,.51)),tilt,spin,roll);
    float3 specular=goldLocal(normalize(float3(.78,-.48,.39)),tilt,spin,roll);
    float4 ink=0;
    [loop] for(int i=0;i<4;i++) {
        // A sub-sample along the diagonal covers the true apex
        // even when the tip is exactly on a pixel centre.
        float2 a=float2((i&1)?.25:-.25,(i&2)?.25:-.25);
        ink+=.25*intersectGold(p+a.x*vx+a.y*vy,v,light,specular,uncertain);
    }
    return ink;
}
float4 wedge(float3 p,float3 v,float3 vx,float3 vy,float phase) {
    return wedge(p,v,vx,vy,phase,0);
}
// Map the true usable client rectangle. The same function serves the
// desk theater and the projection of the live game camera into each eye.
float4 pointerEdge(float2 uv,float4 pulse) {
    float2 aspect=float2(pulse.w,1);
    float2 borders=min(uv,1-uv)*aspect;
    float d=max(0,min(borders.x,borders.y));
    float2 r=(uv-pulse.xy)*aspect;
    float spot=exp2(-dot(r,r)*145);
    float core=1-smoothstep(.0011,.0038,d);
    float glow=exp2(-d*(65+80*(1-spot)));
    float a=saturate(core*(.23+.62*spot)+glow*(.085+.56*spot));
    float3 color=lerp(float3(.71,.323,.049),float3(1,.842,.415),core*spot);
    return float4(color,1)*(pulse.z*a);
}
)hlsl"
