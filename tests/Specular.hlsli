R"hlsl(
// Update only the directional reflection represented by the captured
// light. Recover view-independent irradiance and retain all other lights,
// scene colour, opacity and geometry. One update per new source pair.
cbuffer LightModel:register(b2) {
    float4 rayRight,rayUp,rayForward;
    float4 sunDirection,sunColor;
    float4 skyFit[3];
    float4 cameraShift;
};
Texture2D<float4> materialLight:register(t28);
Texture2D<float4> normalGloss:register(t29);

float reflectionStrength(float3 n,float roughnessPower,float3 v,float nl) {
    float3 h=normalize(v+sunDirection.xyz);
    float nh=max(1.e-4,dot(n,h)),vh=max(1.e-4,dot(v,h));
    float nv=max(1.e-4,dot(n,v));
    float visible=min(1.,2*nh*min(nv,nl)/vh);
    float grazing=1-vh;
    float fresnel=.5+.5*grazing*grazing*grazing;
    return (visible/nv)*pow(nh,roughnessPower)*fresnel;
}
float3 adaptShine(int2 p,float3 scene) {
    float z=sourceDepth.Load(int3(p,0));
    if(!(z>0 && z<.998)) return scene;
    z*=zFar;
    float2 uv=(p+.5)/sourceSize;
    int2 at=int2(uv*targetSize);
    float d=nativeDepth.Load(int3(at,0));
    // The full-size neutral witness, the shaded depth and the captured
    // light must all describe the same opaque receiver.
    if(!(d>0 && abs(z*d-.08)<.001)) return scene;
    float4 ng=normalGloss.Load(int3(p,0));
    float3 n=ng.xyz*2-1;
    float nn=dot(n,n);
    if(!(nn>.9 && nn<1.1)) return scene;
    n*=rsqrt(nn);
    float nl=dot(n,sunDirection.xyz);
    float3 ray=rayForward.xyz+(2*uv.x-1)*rayRight.xyz*rayRight.w+
                             (1-2*uv.y)*rayUp.xyz*rayUp.w;
    float3 eye=cameraShift.xyz-ray*z;
    if(nl<=0 || dot(eye,eye)<.01 || dot(n,eye)<=0 || dot(n,ray)>=0) return scene;
    float3 original=-normalize(ray),target=normalize(eye);
    float4 light=materialLight.Load(int3(p,0));
    if(light.a<.5/255. || light.a>=1.) return scene;
    // Preserve the directional shadow term. Estimate its strength from
    // the cosine-weighted diffuse channels, independent of view angle.
    float4 normal=float4(n,1);
    float3 ambient=float3(dot(skyFit[0],normal),dot(skyFit[1],normal),dot(skyFit[2],normal));
    float3 tint=sunColor.rgb;
    float scale=rayForward.w;
    float3 unlit=light.rgb/scale-ambient;
    float invEnergy=rcp(dot(tint,tint));
    float attenuation=clamp(dot(unlit,tint)*invEnergy/max(.01,nl),.5,1.);
    float exponent=ng.w*sunDirection.w;
    float old=saturate(scale*attenuation*reflectionStrength(n,exponent,original,nl));
    // Reject lights or normal encodings the observed model cannot
    // reproduce. Fade confidence through quantisation and local lights.
    float agreement=1-smoothstep(1.,6.,255*abs(old-light.a));
    if(agreement<=0) return scene;
    float now=saturate(scale*attenuation*reflectionStrength(n,exponent,target,nl));
    float change=max(-light.a,now-old);
    // The neutral draw used this exact material with constant diffuse
    // light and no specular. Estimate the positive residual along the
    // directional colour in GW2's original UNORM space. A matte surface,
    // an additive effect and a missing comparison are not gloss data.
    float3 base=encodeRGB(eyeMaterial.Load(int3(at,0)).rgb);
    if(max(base.x,max(base.y,base.z))<=1./255.) return scene;
    float3 residual=scene-base*light.rgb/cameraShift.w;
    float strength=clamp(dot(residual,tint)*invEnergy/max(light.a,3./255.),0.,3.);
    float incidence=min(nl,min(dot(n,original),dot(n,target)));
    float confidence=agreement*smoothstep(0.,.08,incidence);
    float amount=strength*min(change,1.5*light.a);
    return saturate(scene+tint*(amount*confidence));
}
[numthreads(8,8,1)]
void adjustShine(uint3 pos:SV_DispatchThreadID) {
    if(any(pos.xy>=sourceSize)) return;
    int2 p=int2(pos.xy);
    float4 rgba=world.Load(int3(p,0));
    opaqueResult[p]=float4(adaptShine(p,rgba.rgb),rgba.a);
}
)hlsl"
