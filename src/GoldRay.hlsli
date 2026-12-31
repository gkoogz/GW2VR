R"hlsl(
// The emitter sweeps a smaller copy of the HUD. Its ray ends on
// the exact GW2 client pixel. Use the original
// chiseled wedge at the near end of the beam, after both the scene and curved HUD.
cbuffer PointerParams:register(b1) {
    row_major float4x4 clickToEye;
    float2 mouseUV, renderSize;
    uint2 desktopSize;
    float farPlane, radius;
    float eyeOffset, pointerPhase; float2 focal;
    float2 optical; float2 targetUV;
    float heldDepth,unitsToMetres,registeredRay,spare;
    float4 pointerPulse;
    float3 across; float handX;
    float3 down; float handY;
    float3 emitter; float redness;
};
#ifndef GW2VR_THEATER_RAY
Texture2D<float4> mapFinal:register(t53);
Texture2DArray<float4> mapBook:register(t54);
#endif
struct PointerVertex {
    float4 position:SV_Position;
    float2 offset:TEXCOORD0;
    nointerpolation float3 contactRay:TEXCOORD1;
    nointerpolation float3 lateral:TEXCOORD2;
    nointerpolation float3 downward:TEXCOORD3;
    nointerpolation float3 facing:TEXCOORD4;
    nointerpolation float unit:TEXCOORD5;
    nointerpolation float border:TEXCOORD6;
    nointerpolation float uncertain:TEXCOORD7;
};
PointerVertex pointerVS(uint id:SV_VertexID) {
    PointerVertex v=(PointerVertex)0;
#ifndef GW2VR_THEATER_RAY
    // The late source patch is in depth texels. A press and the tip
    // both use the client pixel centre. Never read the last texel of
    // a stale crop when the mouse has moved out of it.
    bool ui=mouseUV.x==-2;
    float z=1;
    bool supported=false;
    // A registered pick already solved the binocular ray. Its signed
    // depth may also specify a sky direction. A displaced desktop
    // camera can warn about a mismatch but cannot move either contact.
    bool registered=registeredRay>0 && heldDepth!=0;
    [branch] if(mouseUV.x>=0){
        int2 p=min(int2(mouseUV*desktopSize),int2(desktopSize)-1);
        z=sourceDepth.Load(int3(p,0));
        [branch] if(!registered && heldDepth!=0){
            // A continuous surface can take precedence over a filtered
            // estimate from a previous game frame. An isolated foreground
            // pixel, the sky and an incomplete crop cannot pull a ray off
            // its intended surface.
            float4 n=float4(sourceDepth.Load(int3(p+int2(-1,0),0)),
                            sourceDepth.Load(int3(p+int2( 1,0),0)),
                            sourceDepth.Load(int3(p+int2(0,-1),0)),
                            sourceDepth.Load(int3(p+int2(0, 1),0)));
            float4 agree=abs(n-z)<max(.015/farPlane,.025*z);
            supported=dot(agree,float4(1,1,1,1))>=3;
        }
    }
    bool measured=z>0 && z<.998 && z*farPlane>.08;
    bool useDepth=measured && (heldDepth==0 || supported);
    bool surface=ui || useDepth || heldDepth>0;
    float w=ui?1:(useDepth ? z*farPlane : (heldDepth>0 ? heldDepth:1));
    v.uncertain=ui || useDepth ? 0 : measured && heldDepth>0 ?
        smoothstep(.018,.065,abs(z*farPlane-w)/w) : 1;
    float2 hand=float2(handX,handY);
    float4 tip=float4((targetUV-.5)*float2(2,-2)*w,surface?1:0,w);
    if(pointerPulse.z>0 && id<24) {
        uint side=id/6, tri=id%6;
        uint j=tri%3;
        float2 st=float2(j&1,j>>1);
        if(tri>=3) st=1-st;
        if(side>=2) st.x=1-st.x;
        float2 uv=side<2?float2(st.x,st.y*.07):
                          float2(st.y*.07/pointerPulse.w,.07+st.x*.86);
        if(side&1) uv=1-uv;
        v.offset=uv;
        float4 edge=tip;
        edge.xyw+=w*((uv.x-hand.x)*across+(uv.y-hand.y)*down);
        v.position=mul(edge,clickToEye);
        v.position.z=0;
        v.border=1;
        return v;
    }
#endif
    uint part=(id-(pointerPulse.z>0?24:0))/6;
    uint tri=id%6;
    float2 corner=float2((tri%3)&1,(tri%3)>>1);
    if(tri>=3)corner=1-corner;
#ifdef GW2VR_THEATER_RAY
    bool surface=true,registered=true;
    float z=1;
    float range2;
    float4 clip=theaterRayClip(mouseUV,farPlane,spare,v.uncertain,range2);
#else
    float4 clip=mul(tip,clickToEye);
    [branch] if(ui && spare>0) {
        // Both eyes inspect the same original client pixel. At this
        // contrast CurvedScreen::change gives the last pass full coverage.
        int2 p=min(int2(hand*desktopSize),int2(desktopSize)-1);
        float3 delta=abs(mapFinal.Load(int3(p,0)).rgb-mapBook.Load(int4(p,1,0)).rgb);
        if(max(delta.x,max(delta.y,delta.z))>=.065)clip.xyw=across;
    }
#endif
    // View axes are right, down and forward. The same physical
    // midpoint is used for both eyes, even with scaled game units.
    float3 binocular=emitter/emitter.z;
    v.contactRay=binocular-float3(eyeOffset/emitter.z,0,0);
    float2 from=optical+focal*v.contactRay.xy;
    float2 to=(clip.xy/max(.08,clip.w)*float2(.5,-.5)+.5)*renderSize;
    float2 pixel;
    float r=clamp(.0058*focal.y,3.15,12.);
    if(part==0){
        float2 d=to-from;
        float len=length(d);
        float2 along=d/max(len,.1);
        float halfWidth=max(1.6,.43*r);
        // Carry the taper close to the contact. Leave a clean gap
        // before the ring, including on inventory controls.
        v.offset=float2(corner.x,2*corner.y-1);
        pixel=from+along*(corner.x*max(0,len-r*.8))+
              float2(-along.y,along.x)*halfWidth*v.offset.y;
        v.border=-1;
    } else if(part==2){
        // Project the SAME contact. Size it by squared binocular distance
        // in metres, not just forward Z (which changes with head turns).
#ifndef GW2VR_THEATER_RAY
        float3 hit=float3((to-optical)/focal,1)*(clip.w*unitsToMetres);
        hit.x+=eyeOffset;
        if(ui)hit*=heldDepth; // undo normalization of a floating pane
        float range2=surface?dot(hit,hit):1.e8;
#endif
        // Neutral at 6 m. A soft limit in both directions keeps the
        // centre readable at infinity and fine controls visible up close.
        r=max(2.6,r*(.78+.44*36/(36+range2)));
        // Draw the contact last, including when looking along the beam.
        v.offset=(2*corner-1)*(r+2.5);
        pixel=to+v.offset;
        v.unit=r;
        v.border=-2;
    } else {
        // Invert this eye's perspective, then subtract the same physical
        // apex in both eyes. The long axis now aims in three dimensions.
        // At infinity it follows the angular ray, with no artificial IPD.
        float3 ray=float3((to-optical)/focal,1);
        float3 target=surface ? float3(eyeOffset,0,0)+ray*(clip.w*unitsToMetres)-emitter : ray;
        float3 heel=-normalize(dot(target,target)>1e-8?target:binocular);
        // Shortest rotation from the neutral rear direction to heel.
        // Avoid a roll discontinuity when the shot is nearly vertical.
        float3 edge=heel.z<.9999 ?
            float3(float2(1,0)-heel.xy*heel.x/max(1-heel.z,1.e-5),heel.x) :
            cross(float3(0,-1,0),heel);
        edge=normalize(edge);
        float2 sc;
        sincos(.105*sin(pointerPhase+.63),sc.x,sc.y);
        edge=edge*sc.y+cross(heel,edge)*sc.x;
        v.facing=cross(heel,edge);
        v.lateral=.70710678*(heel+edge);
        v.downward=.70710678*(heel-edge);
        v.unit=radius*length(binocular)/focal.y;
        float2 span=1.24*v.unit*focal*(1+abs(v.contactRay.xy))/max(.4,1-1.24*v.unit)+2;
        v.offset=lerp(-span,span,corner);
        pixel=from+v.offset;
    }
    v.position=clip.w>.08 && (registered || (z>=0 && z<=1.01)) ?
        float4((pixel/renderSize-.5)*float2(2,-2),0,1) : float4(2,2,0,1);
    return v;
}
// Copper and ruby instead of gold, for a pointer beyond the game's edge.
// Works on premultiplied colour. Dark outlines stay dark, highlights light.
float3 reddened(float3 c) {
    float g=.554*c.g*c.g/max(c.r,1.e-5);
    return float3(c.r,g,.6*c.b+.3*g);
}
float4 pointerInk(PointerVertex v) {
    [branch] if(v.border>0)return pointerEdge(v.offset,pointerPulse);
    [branch] if(v.border==-1){
        float d=abs(v.offset.y);
        float core=1-smoothstep(.08,.52,d);
        float rim=1-smoothstep(.44,.98,d);
        float alpha=(.16*rim+.49*core)*(1-smoothstep(.26,.91,v.offset.x));
        return float4(lerp(float3(.035,.011,.001),float3(1,.57,.093),core),1)*alpha;
    }
    [branch] if(v.border==-2){
        float d=length(v.offset),r=v.unit;
        float edge=abs(d-r);
        float weight=max(.53,r*.105);
        float fill=1-smoothstep(weight-.39,weight+.52,edge);
        float outline=1-smoothstep(weight+.35,weight+1.32,edge);
        float centre=1-smoothstep(max(.25,r*.16),max(1.02,r*.16+.82),d);
        float a=max(centre,max(fill,.77*outline));
        float3 c=lerp(float3(.041,.013,.001),float3(1,.626,.109),fill);
        return float4(lerp(c,float3(1,.90,.49),centre),1)*a;
    }
    float3x3 basis=float3x3(v.lateral,v.downward,v.facing);
    float3 vx=mul(basis,float3(1/(focal.x*v.unit),0,0));
    float3 vy=mul(basis,float3(0,1/(focal.y*v.unit),0));
    float3 p=v.offset.x*vx+v.offset.y*vy;
    float3 ray=-mul(basis,v.contactRay+float3(v.offset/focal,0));
    // p is already on the plane of the apex in the eye's basis.
    // Projecting onto a model plane would divide by zero at grazing
    // incidence and lose the heel on a straight-ahead shot.
    float3 perpendicular=p-ray*dot(p,ray)/dot(ray,ray);
    [branch] if(dot(perpendicular,perpendicular)>1.69)return 0;
    // Same original chisel and cuts as the depth-mode cursor. Align
    // the diagonal to the spine and light the back bevel from above.
    const float2 neutral=float2(0,1);
    float2 rotation;
    sincos(goldAxis-goldHeel,rotation.x,rotation.y);
    float3 light=normalize(float3(.21,.84,.51));
    float3 shine=normalize(float3(-.39,.91,.15));
    float4 ink=0;
    [loop] for(int i=0;i<4;i++){
        float3 delta=((i&1)?.25:-.25)*vx+((i&2)?.25:-.25)*vy;
        float3 sampleOrigin=goldLocal(p+delta,neutral,neutral,rotation);
        float3 look=goldLocal(ray-delta*v.unit,neutral,neutral,rotation);
        ink+=.25*intersectGold(sampleOrigin,look,light,shine,.28*v.uncertain);
    }
    return ink;
}
float4 pointerPS(PointerVertex v):SV_Target {
    float4 c=pointerInk(v);
    // Nothing above knows about it, so without redness every bit is as before.
    [branch] if(redness>0) {
        c.rgb=lerp(c.rgb,reddened(c.rgb),saturate(redness));
        [branch] if(v.border==-2) {
            // Two gaps tell it apart without any sense of colour.
            float r=v.unit,open=smoothstep(.5,1,redness);
            float gap=smoothstep(.36*r-.6,.36*r+.6,abs(v.offset.y));
            if(length(v.offset)>.55*r)c*=lerp(1,gap,open);
        }
    }
    return c;
}
)hlsl"
