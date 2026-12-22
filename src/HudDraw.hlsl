cbuffer Placement:register(b0) {
    row_major float4x4 panel;
    row_major float4x4 skills;
    row_major float4x4 projection;
    float4 atlas; // native height ratio, tail offset, half texel UV
};
Texture2D<float4> artwork:register(t0);
SamplerState linearClamp:register(s0);
struct Vertex {float4 p:SV_Position; float2 uv:TEXCOORD0; nointerpolation float4 box:TEXCOORD1;};
Vertex vs(uint id:SV_VertexID,float4 rect:TEXCOORD0,float z:TEXCOORD1) {
    Vertex o;
    o.uv=lerp(rect.xy,rect.zw,float2(id&1,(id>>1)&1));
    // Use one axial depth for the whole piece of text, including its
    // outline. Both eyes use the camera from the same UI capture.
    o.p=z>0 ? mul(float4((o.uv-.5)*float2(2,-2)*z,1,z),projection)
            : z==-1 ? mul(float4(o.uv,0,1),skills) : mul(float4(o.uv,0,1),panel);
    float offset=z==-2 ? atlas.y:0;
    o.uv.y=o.uv.y*atlas.x+offset;
    o.box=rect;
    o.box.yw=o.box.yw*atlas.x+offset;
    o.box+=float4(atlas.zw,-atlas.zw);
    return o;
}
float4 ps(Vertex v):SV_Target {
    // Pixels hold premultiplied display RGB. Undo premultiplication
    // before decoding for the headset's sRGB render target.
    float4 ink=artwork.SampleLevel(linearClamp,clamp(v.uv,v.box.xy,v.box.zw),0);
    if(ink.a<.002) discard;
    float3 c=saturate(ink.rgb/max(ink.a,.002));
    c=lerp(c/12.92,pow((c+.055)/1.055,2.4),step(.04045,c));
    return float4(c*ink.a,ink.a);
}
