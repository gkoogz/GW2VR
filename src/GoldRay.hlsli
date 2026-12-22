R"hlsl(
// The emitter is a small solid at one physical distance from the
// headset. Its ray ends on the exact GW2 client pixel. Use the original
// chiseled wedge at the near end of the beam, after both the scene and curved HUD.
cbuffer PointerParams:register(b1) {
    row_major float4x4 clickToEye;
    float2 mouseUV, renderSize;
    uint2 desktopSize;
    float farPlane, radius;
    float eyeOffset, pointerPhase; float2 focal;
    float2 optical; float2 targetUV;
    float heldDepth,unitsToMetres; float2 spare;
    float4 pointerPulse;
    float3 across; float handX;
    float3 down; float handY;
};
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
    // The late source patch is in depth texels. A press and the tip
    // both use the client pixel centre. Never read the last texel of
    // a stale crop when the mouse has moved out of it.
    bool ui=mouseUV.x==-2;
    float z=1;
    bool supported=false;
    [branch] if(mouseUV.x>=0){
        int2 p=min(int2(mouseUV*desktopSize),int2(desktopSize)-1);
        z=sourceDepth.Load(int3(p,0));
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
    uint part=(id-(pointerPulse.z>0?24:0))/6;
    uint tri=id%6;
    float2 corner=float2((tri%3)&1,(tri%3)>>1);
    if(tri>=3)corner=1-corner;
    float4 clip=mul(tip,clickToEye);
    // View axes are right, down and forward. The same physical
    // midpoint is used for both eyes, even with scaled game units.
    const float3 emitter=float3(.15,.15,.76);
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
        // Stop at the inside edge of the reticle. Screen-space
        // thickness avoids subpixel shimmer on distant contacts.
        v.offset=float2(corner.x,2*corner.y-1);
        pixel=from+along*(corner.x*max(0,len-r*.8))+
              float2(-along.y,along.x)*halfWidth*v.offset.y;
        v.border=-1;
    } else if(part==1){
        v.offset=(2*corner-1)*(r+2.5);
        pixel=to+v.offset;
        v.unit=r;
        v.border=-2;
    } else {
        v.facing=-normalize(binocular);
        v.lateral=normalize(cross(float3(0,-1,0),v.facing));
        v.downward=cross(v.lateral,v.facing);
        // Turn the existing solid about its fixed point. Use the
        // binocular direction so the heel has one pose in both eyes.
        // At desk centre the original up-left diagonal is retained.
        float3 ray=float3((to-optical)/focal,1);
        float3 target=surface ? float3(eyeOffset,0,0)+ray*(clip.w*unitsToMetres)-emitter : ray;
        float2 d=float2(dot(target,v.lateral),dot(target,v.downward));
        float l=length(d);
        if(l>.0001){
            float2 cs=.70710678*float2(-d.x-d.y,d.x-d.y)/l;
            float3 x=v.lateral,y=v.downward;
            v.lateral=cs.x*x+cs.y*y;
            v.downward=cs.x*y-cs.y*x;
        }
        v.unit=radius*length(binocular)/focal.y;
        float2 span=1.24*v.unit*focal*(1+abs(v.contactRay.xy))/max(.4,1-1.24*v.unit)+2;
        v.offset=lerp(-span,span,corner);
        pixel=from+v.offset;
    }
    v.position=clip.w>.08 && z>=0 && z<=1.01 ?
        float4((pixel/renderSize-.5)*float2(2,-2),0,1) : float4(2,2,0,1);
    return v;
}
float4 pointerPS(PointerVertex v):SV_Target {
    [branch] if(v.border>0)return pointerEdge(v.offset,pointerPulse);
    [branch] if(v.border==-1){
        float d=abs(v.offset.y);
        float core=1-smoothstep(.08,.52,d);
        float rim=1-smoothstep(.44,.98,d);
        float alpha=(.21*rim+.57*core)*(1-.33*v.offset.x);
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
    // Advance to the centre plane before intersecting the solid.
    p-=ray*(p.z/max(ray.z,.0001));
    vx-=ray*(vx.z/max(ray.z,.0001));
    vy-=ray*(vy.z/max(ray.z,.0001));
    [branch] if(any(abs(p.xy)>1.3)) return 0;
    return wedge(p,ray,vx,vy,pointerPhase,v.uncertain);
}
)hlsl"
