cbuffer Placement:register(b0) {
    row_major float4x4 desk;
    row_major float4x4 projection;
    float4 panelFlat,panelArc; // half extents, sine and cosine of the tilt
    float4 skillFlat,skillArc;
    float4 shape; // two vertical pivots, radius, curvature fraction
    float4 grid;  // columns, reciprocal, source lens tangents
    float4 atlas; // native height ratio, tail offset, half texel UV
    float4 name;  // name scale, world up in source camera axes
    float4 observer; // shared centre of the eyes in the same axes
};
Texture2D<float4> artwork:register(t0);
SamplerState linearClamp:register(s0);
struct Vertex {
    float4 p:SV_Position;
    float2 uv:TEXCOORD0;
    nointerpolation float4 box:TEXCOORD1;
    nointerpolation float label:TEXCOORD2;
    nointerpolation float3 sheet:TEXCOORD3;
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

    // Same conformal sphere as HudPlacement::pivot. Interpolate clipped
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
          float4 contact:TEXCOORD3,float nameLayer:TEXCOORD4,float3 sheet:TEXCOORD5) {
    Vertex o;
    o.label=z>0?1:(z==-2?-1:0);
    o.sheet=sheet;
    if(z<=0 && shape.w>0) {
        float first=floor(rect.x*grid.x+.00001);
        o.uv.x=clamp((first+(id>>1))*grid.y,rect.x,rect.z);
        o.uv.y=(id&1)?rect.w:rect.y;
    } else {
        o.uv=lerp(rect.xy,rect.zw,float2(id&1,(id>>1)&1));
    }
    if(z>0) {
        // Build the complete plate in metric space before projection.
        // A pixel offset added afterwards rolls with the headset and
        // slides across the scene as the contact leaves the lens centre.
        float2 at=contact.y>0 ? contact.xy:o.uv;
        float2 scale=float2(2,-2)*grid.zw;
        float3 pivot=float3((at+contact.zw-.5)*scale,1)*z;
        float3 ray=pivot-observer.xyz;
        float range=max(length(ray),.001);
        float3 forward=ray/range;
        float3 across=cross(name.yzw,forward);
        float squared=dot(across,across);
        across=squared>.000001?across*rsqrt(max(squared,.000001)):float3(1,0,0);
        float3 up=cross(forward,across);
        float2 shift=(o.uv-at)*scale*range*(nameLayer<0?1:name.x);
        pivot+=shift.x*across+shift.y*up;
        o.p=mul(float4(pivot.xy/grid.zw,1,pivot.z),projection);
    } else {
        float3 p=deskPoint(o.uv,z==-1);
        o.p=mul(float4(p.xy,1,p.z),desk);
    }
    float offset=nameLayer>0 ? atlas.x+atlas.y:(z==-2 ? atlas.y:0);
    o.uv.y=o.uv.y*atlas.x+offset;
    o.box=rect;
    o.box.yw=clipY*atlas.x+offset;
    o.box+=float4(atlas.zw,-atlas.zw);
    return o;
}
float4 readInk(float2 uv,Vertex v) {
    uv=clamp(uv,v.box.xy,v.box.zw);
    float4 printed=artwork.SampleLevel(linearClamp,uv,0);
    // A closer name can share a rectangle with a more distant one.
    // Give each its own lettering at its own disparity. Retain the
    // game's per-pixel visibility test, including a partially hidden row.
    [branch] if(v.sheet.z>0){
        float4 glyph=artwork.SampleLevel(linearClamp,uv+v.sheet.xy,0);
        printed=printed.a>0 ? glyph*v.sheet.z:0;
    }
    return printed;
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
        result=.25*(readInk(v.uv+a,v)+readInk(v.uv-a,v)+
                    readInk(v.uv+b,v)+readInk(v.uv-b,v));
    } else result=readInk(v.uv,v);
    return result;
}
float3 decode(float3 c) {
    return lerp(c/12.92,pow(max(0,(c+.055)/1.055),2.4),step(.04045,c));
}
float4 ps(Vertex v):SV_Target {
    // Pixels hold premultiplied display RGB. Undo premultiplication
    // before decoding for the headset's sRGB render target.
    float4 ink=filteredInk(v);
    if(ink.a<.002) discard;
    [branch] if(v.label<0) {
        // GW2 blends its windows in display RGB. The eye blends in
        // linear light. Fit the same operation over black and white
        // instead of transmitting too much light through dark panels.
        float3 black=decode(ink.rgb);
        float3 white=decode(saturate(ink.rgb+(1-ink.a)));
        float passThrough=dot(white-black,float3(.2126,.7152,.0722));
        return float4(black,saturate(1-passThrough));
    }
    float3 c=decode(saturate(ink.rgb/max(ink.a,.002)));
    return float4(c*ink.a,ink.a);
}
