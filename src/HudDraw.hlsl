cbuffer Placement:register(b0) {
    row_major float4x4 desk;
    row_major float4x4 projection;
    float4 panelFlat,panelArc; // half extents, sine and cosine of the tilt
    float4 skillFlat,skillArc;
    float4 shape; // two vertical pivots, radius, curvature fraction
    float4 grid;  // columns, reciprocal, per-eye label scale
    float4 atlas; // native height ratio, tail offset, half texel UV
    float4 name;  // x resizes native plates without changing combat animations
};
Texture2D<float4> artwork:register(t0);
SamplerState linearClamp:register(s0);
struct Vertex {
    float4 p:SV_Position;
    float2 uv:TEXCOORD0;
    nointerpolation float4 box:TEXCOORD1;
    nointerpolation float label:TEXCOORD2;
};

float3 tilt(float3 p,float2 sc) {
    return float3(p.x,p.y*sc.y-p.z*sc.x,p.y*sc.x+p.z*sc.y);
}
float3 deskPoint(float2 uv,bool skill) {
    float4 plane=skill?skillFlat:panelFlat;
    float4 arc=skill?skillArc:panelArc;
    float2 xy=float2(uv.x-.5,(skill?shape.y:shape.x)-uv.y)*2;
    float3 flatPoint=tilt(float3(xy*plane.xy,1),plane.zw);
    if(shape.w==0)return flatPoint*shape.z;

    // Same conformal sphere as HudPlacement::point. Interpolate clipped
    // endpoints along the shared column edge. A hole left by a name can
    // then start halfway through a strip without opening a seam.
    float col=uv.x*grid.x;
    float2 longitude=((floor(col)+float2(0,1))*grid.y*2-1)*arc.x;
    float2 s,c;
    sincos(longitude,s,c);
    float2 meridian=lerp(float2(s.x,c.x),float2(s.y,c.y),frac(col));
    float e=exp(xy.y*arc.y);
    float3 shell=float3(2*e*meridian.x,e*e-1,2*e*meridian.y)/(e*e+1);
    return lerp(flatPoint,tilt(shell,arc.zw),shape.w)*shape.z;
}
Vertex vs(uint id:SV_VertexID,float4 rect:TEXCOORD0,float z:TEXCOORD1,float2 clipY:TEXCOORD2,
          float4 contact:TEXCOORD3,float nameLayer:TEXCOORD4) {
    Vertex o;
    o.label=z>0?1:0;
    if(z<=0 && shape.w>0) {
        float first=floor(rect.x*grid.x+.00001);
        o.uv.x=clamp((first+(id>>1))*grid.y,rect.x,rect.z);
        o.uv.y=(id&1)?rect.w:rect.y;
    } else {
        o.uv=lerp(rect.xy,rect.zw,float2(id&1,(id>>1)&1));
    }
    if(z>0) {
        // The contact is in world space. Build the plate facing the
        // current eyes, independent of the desktop camera's yaw/pitch.
        // Use the same anchor for every part and every clipped fragment.
        float2 at=contact.y>0 ? contact.xy:o.uv;
        o.p=mul(float4((at+contact.zw-.5)*float2(2,-2)*z,1,z),projection);
        o.p.xy+=(o.uv-at)*grid.zw*o.p.w*((nameLayer<0 || nameLayer>1)?1:name.x);
    } else {
        float3 p=deskPoint(o.uv,z==-1);
        o.p=mul(float4(p.xy,1,p.z),desk);
    }
    float offset=nameLayer>0 ? atlas.x+atlas.y:(z==-2 ? atlas.y:0);
    o.box=rect;
    if(z>0){
        o.uv+=clipY;
        o.box+=clipY.xyxy;
    } else o.box.yw=clipY;
    o.uv.y=o.uv.y*atlas.x+offset;
    o.box.yw=o.box.yw*atlas.x+offset;
    o.box+=float4(atlas.zw,-atlas.zw);
    return o;
}
float4 readInk(float2 uv,float4 box) {
    return artwork.SampleLevel(linearClamp,clamp(uv,box.xy,box.zw),0);
}
float4 filteredInk(Vertex v) {
    // One desktop stroke can be narrower than one eye pixel, especially
    // with a wide headset and a smaller render scale. Average coverage
    // inside the footprint, keeping all taps on this label's artwork.
    float2 dx=ddx(v.uv),dy=ddy(v.uv);
    float2 span=sqrt(dx*dx+dy*dy)*(.5/atlas.zw);
    float4 result=0;
    [branch] if(v.label>0 && any(span>1.05)){
        float2 offset=atlas.zw*min(max(span-1,0),.5*span);
        float2 a=offset,b=float2(offset.x,-offset.y);
        result=.25*(readInk(v.uv+a,v.box)+readInk(v.uv-a,v.box)+
                    readInk(v.uv+b,v.box)+readInk(v.uv-b,v.box));
    } else result=readInk(v.uv,v.box);
    return result;
}
float4 ps(Vertex v):SV_Target {
    // Pixels hold premultiplied display RGB. Undo premultiplication
    // before decoding for the headset's sRGB render target.
    float4 ink=filteredInk(v);
    if(ink.a<.002) discard;
    float3 c=saturate(ink.rgb/max(ink.a,.002));
    c=lerp(c/12.92,pow((c+.055)/1.055,2.4),step(.04045,c));
    return float4(c*ink.a,ink.a);
}
