Texture2D<float4> before:register(t0);
Texture2D<float4> after:register(t1);
Texture2D<float> geometry:register(t2);
Texture2D<float4> surface:register(t3);
Texture2D<float4> fixedHud:register(t4);
Texture2D<float4> beforeNames:register(t5);
Texture2D<float4> afterNames:register(t6);
Texture2D<float4> beforeMoreNames:register(t7);
Texture2D<float4> afterMoreNames:register(t8);
Texture2D<float4> lettering:register(t9);
SamplerState scaled:register(s0);
cbuffer Params:register(b0) {uint2 size; float farPlane; uint flags;}
cbuffer Compass:register(b1) {float4 mapTransform[15];}
// The minimap is an opaque, already-composited control. A subtraction
// against the world can lose its dark roads and borders. Keep the
// original colour of its interior, including any covering window.
bool compassTile(uint2 at) {
    if((flags&32)==0 || at.x<size.x/2) return false;
    float4 x=mapTransform[0],y=mapTransform[1],w=mapTransform[4],h=mapTransform[5];
    float2 unit=.5*size*float2(x.x,y.y);
    float2 origin=(.5+float2(.5,-.5)*float2(x.w,y.w))*size+unit*float2(w.w,-h.w);
    float4 r=float4(origin.x,origin.y-unit.y*h.y,origin.x+unit.x*w.x,origin.y);
    float2 extent=r.zw-r.xy;
    bool valid=all(unit>.35) && all(unit<4) && abs(unit.x-unit.y)<.002 &&
        abs(x.y)+abs(y.x)+abs(w.y)+abs(h.x)<.0001 && abs(mapTransform[3].w-1)<.0001 &&
        abs(r.z-size.x)<max(6,size.x*.012) && (abs(r.y)<size.y*.075 || abs(r.w-size.y)<size.y*.075) &&
        all(extent>64) && all(extent<size*float2(.48,.7)) && r.x>=0 && r.y>=-4.0 && r.w<=size.y+4.0;
    return valid && all(float2(at)>=r.xy+2) && all(float2(at)+4<=min(float2(size),r.zw-2));
}
RWTexture2D<unorm float4> ink:register(u0);
RWTexture2D<uint> cells:register(u1);
float peak(float3 c){return max(c.x,max(c.y,c.z));}
float coverageFloor(float3 a,float3 b){
    // Minimum source coverage consistent with source-over in each
    // channel. Subtract the old backdrop before moving the pixel.
    float3 d=a-b;
    return saturate(peak(max(d/max(1-b,.004),-d/max(b,.004))));
}
float4 separate(float3 a,float3 b,float change){
    float alpha=max(coverageFloor(a,b),smoothstep(.16,.46,change));
    return float4(clamp(a-b*(1-alpha),0,alpha),alpha);
}
// At each changed name pixel use the real result of GW2's depth test
// and antialiasing. The minimum source-over alpha recovers dark outlines
// without promoting colour from the terrain between thin strokes.
float4 letter(float3 printed,float3 under){
    float a=coverageFloor(printed,under);
    return float4(clamp(printed-(1-a)*under,0,a),a);
}
float3 background(uint2 p){
    return (flags&1)!=0 ? before.Load(int3(p,0)).rgb :
                          before.SampleLevel(scaled,(p+.5)/size,0).rgb;
}
uint pigment(float3 c){
    float hi=peak(c),lo=min(c.x,min(c.y,c.z));
    if(hi<.38)return 0;
    if(hi-lo<.18) return hi>.69?5:0;
    if(c.g<.66*c.r && c.b<.79*c.r)return 1;
    if(c.g>c.r*1.32 && c.b>c.g*.65)return 2;
    if(c.r>.52 && c.g>.43 && c.b<.66*min(c.r,c.g))return 3;
    if(c.g>1.2*c.r && c.g>1.18*c.b)return 4;
    if(c.b>c.r*1.25||c.b>c.g*1.16)return 6;
    return 0;
}
// Fit a neutral, multiplicative dimmer using the samples we already
// read for opacity. The CPU checks spatial agreement and requires a
// separate region of foreground controls before admitting a modal layer.
uint dimmer(float3 sums) {
    float k=sums.z/max(sums.x,1.e-6);
    float error=max(0,sums.y-k*sums.z);
    if(sums.x<.03 || k<.04 || k>.975 || error>.00052+.00015*sums.x)return 0;
    return clamp(uint(k*31+.5),1u,31u);
}
// A window can cover a bright spell or a label with a nearly black
// background. Per-pixel opacity bounds alone turn that background into
// transparent speckles. Fit one transmitted fraction over each interior
// tile. When the foreground varies more than the signal in the backdrop
// (icons or lettering), favour the measured coverage instead.
uint fitWindow(uint2 start,uint extra) {
    float3 back=0,front=0,sums=0;
    float minimum=0;
    [loop] for(uint i=0;i<16;i++){
        uint2 p=start+uint2(i&3,i>>2);
        float3 a=after.Load(int3(p,0)).rgb;
        float3 b=fixedHud.Load(int3(p,0)).rgb;
        back+=b;front+=a;
        sums+=float3(dot(b,b),dot(a,a),dot(a,b));
        minimum=max(minimum,coverageFloor(a,b));
    }
    float bg=max(0,sums.x-dot(back,back)/16);
    float fg=max(0,sums.y-dot(front,front)/16);
    float cov=sums.z-dot(front,back)/16;
    float through=saturate(cov/max(bg,1.e-6));
    float residual=max(0,fg+through*(through*bg-2*cov));
    float confidence=bg/(bg+residual+.0004);
    float matte=lerp(minimum,1-through,confidence);
    uint dim=dimmer(sums);
    // Quantization can swamp the covariance of smooth terrain. For a
    // neutral veil, use its fitted gain rather than per-tile gradients.
    if(dim && bg<.002)matte=1-saturate(sums.z/sums.x);
    [loop] for(uint j=0;j<16;j++){
        uint2 p=start+uint2(j&3,j>>2);
        float3 a=after.Load(int3(p,0)).rgb;
        float3 b=fixedHud.Load(int3(p,0)).rgb;
        float alpha=max(matte,coverageFloor(a,b));
        ink[p+uint2(0,extra)]=float4(clamp(a-b*(1-alpha),0,alpha),alpha);
    }
    return dim?dim+32:0;
}
[numthreads(8,8,1)]
void cs(uint3 tid:SV_DispatchThreadID){
    uint2 start=tid.xy*4;
    if(any(start>=size))return;
    uint extra=(flags&64)!=0?size.y:(size.y+2)/3;
    uint count=0,hue=0,votes=0,tags=0,baseCount=0,veil=0;
    float strong=0;
    float3 bs=0,asum=0,moments=0;
    float strongest=0;
    uint covered=0,distinct=0,nameMask=0,laterMask=0,windowCount=0;
    bool layered=false;
    bool compass=compassTile(start);
    uint2 depthSize;geometry.GetDimensions(depthSize.x,depthSize.y);
    float depth=1;
    // Sample a compact range neighbourhood even where there is no text.
    // A character silhouette below a word is more useful than the sky
    // directly behind the type. Good Render reserves mask value 5 for it.
    [unroll] for(uint dy=0;dy<4;dy+=2) [unroll] for(uint dx=0;dx<4;dx+=2) {
        float2 uv=(min(start+uint2(dx,dy),size-1)+.5)/size;
        uint2 p=min((uint2)(uv*depthSize),depthSize-1);
        float g=geometry.Load(int3(p,0));
        uint actor=((flags&2)!=0 && abs(surface.Load(int3(p,0)).a*255-5)<.5) ? 1u : 0u;
        if(g>0 && g<.998 && actor>=(tags&1)){
            if(actor>(tags&1))depth=g;else depth=min(g,depth);
            tags|=actor;
        }
    }
    [loop] for(uint y=0;y<4;y++) [loop] for(uint x=0;x<4;x++){
        uint2 p=start+uint2(x,y);
        if(any(p>=size))continue;
        float3 a=after.Load(int3(p,0)).rgb;
        float3 b=background(p);
        // The bottom of a tall dialog may cross the skill area. Give
        // windows an independent strip so a tooltip never drags half
        // of its pixels down to the player's feet.
        // Private aligned glyphs share the existing dispatch. Only the
        // original name-pass mask authorizes a stereo sample.
        [branch] if(p.y<256 && p.x<(flags>>8)){
            float4 letterColor=lettering.Load(int3(p,0));
            ink[p+uint2(0,2*size.y+extra)]=float4(letterColor.rgb*letterColor.a,letterColor.a);
        }
        float4 between=0;
        [branch] if((flags&8)!=0){
            float3 under=beforeNames.Load(int3(p,0)).rgb;
            float3 printed=afterNames.Load(int3(p,0)).rgb;
            uint bit=1u<<(4*y+x);
            bool changed=peak(abs(under-printed))>.5/255.;
            float4 first=changed?letter(printed,under):0;
            // One optional continuation. Measure each run against its
            // own background. A control between runs stays on the HUD,
            // even if a later label covers its location.
            [branch] if((flags&16)!=0){
                float3 prior=beforeMoreNames.Load(int3(p,0)).rgb;
                float3 next=afterMoreNames.Load(int3(p,0)).rgb;
                if(peak(abs(next-prior))>.5/255.){
                    if(peak(abs(prior-printed))>.5/255.){
                        float4 last=letter(next,prior);
                        first=last+first*(1-last.a);
                        between=letter(prior,printed);
                        layered=true;
                    } else first=letter(next,under);
                    printed=next;
                    laterMask|=bit;
                    changed=first.a>0;
                }
            }
            ink[p+uint2(0,size.y+extra)]=first;
            if(changed){
                nameMask|=bit;
                // Controls must stay on their own plane, even where a
                // minimap or a window covers a complete nameplate.
                b=printed;
            }
        }
        float3 fixedColor=(flags&4)!=0 ? fixedHud.Load(int3(p,0)).rgb:a;
        float delta=peak(abs(fixedColor-a));
        bool window=delta>2./255.;
        if(window){tags|=2;windowCount++;}
        if(p.y+extra>=size.y){
            ink[p+uint2(0,extra)]=window?separate(a,fixedColor,delta):0;
            a=fixedColor;
        }
        if(compass){
            float3 panel=after.Load(int3(p,0)).rgb;
            ink[p]=float4(panel,1);
            if(p.y+extra>=size.y)ink[p+uint2(0,extra)]=0;
            strongest=max(strongest,peak(panel));
            continue;
        }
        float change=peak(abs(a-b));
        float threshold=(flags&1)!=0?1.5/255.:4.5/255.;
        float4 color=0;
        [branch] if(change>threshold) {
            color=separate(a,b,change);
            if(change>.038){
                uint k=pigment(a);
                if(k){
                    votes++;
                    float score=peak(a)*change;
                    if(score>strong){strong=score;hue=k;}
                }
                if(peak(a)<.28)tags|=4;
            }
        }
        if(between.a>0){
            color+=between*(1-color.a);
            tags|=2;
        }
        bs+=b;asum+=a;
        moments+=float3(dot(b,b),dot(a,a),dot(a,b));
        strongest=max(strongest,color.a);
        if(change>threshold)covered++;
        if(change>.027)distinct++;
        if(change>.027 || color.a>.1)baseCount++;
        if(change>.027 || color.a>.1 || window)count++;
        ink[p]=color;
    }
    // For a run of fully changed texels fit the transmitted fraction
    // from spatial variation: output = ink + transmission * background.
    // A skill icon often has exactly the same value as the ground in
    // one channel. Per-pixel lower bounds alone would punch holes in it.
    // Smooth chat tints follow the background and retain their opacity.
    // A small resize or rounding difference on textured ground also
    // touches every pixel. Do not amplify it into a solid foreground tile.
    [branch] if(!layered && covered>=15 && distinct>=6 && all(start+3<size)){
        veil=dimmer(moments);
        float bg=max(0,moments.x-dot(bs,bs)/16);
        float fg=max(0,moments.y-dot(asum,asum)/16);
        float cov=moments.z-dot(asum,bs)/16;
        float through=saturate(cov/max(bg,1.e-6));
        float residual=max(0,fg+through*(through*bg-2*cov));
        float matte=0;
        if(veil && bg<.002)
            matte=1-saturate(moments.z/moments.x);
        else if(bg>.00038 && residual<.00025+.028*fg)
            matte=1-through;
        else if(fg>.0007 || (bg>.001 && fg<.00032))
            matte=1;
        else
            matte=strongest;
        [branch] if(matte>.03) {
            [loop] for(uint j=0;j<4;j++) [loop] for(uint i=0;i<4;i++) {
                uint2 p=start+uint2(i,j);
                float3 a=((flags&4)!=0 && p.y+extra>=size.y) ?
                    fixedHud.Load(int3(p,0)).rgb:after.Load(int3(p,0)).rgb;
                uint bit=1u<<(4*j+i);
                float3 b=(nameMask&bit)!=0 ?
                    ((laterMask&bit)!=0?afterMoreNames.Load(int3(p,0)).rgb:
                                       afterNames.Load(int3(p,0)).rgb):background(p);
                float opacity=max(matte,coverageFloor(a,b));
                ink[p]=float4(clamp(a-b*(1-opacity),0,opacity),opacity);
            }
        }
    }
    [branch] if(!compass && windowCount>=15 && start.y+extra>=size.y && all(start+3<size))
        veil=fitWindow(start,extra);
    // The high half has room for exact control coverage in addition
    // to 0..16 ordinary changed texels. Count dark blocks separately.
    if(compass)count=strongest>.04?17:18;
    // A faint single texel may have alpha even below the click/noise
    // threshold. Retain its block without making it a clickable tile.
    if(!baseCount && strongest>0)baseCount=17;
    uint range=depth<.998?f32tof16(min(65504.,depth*farPlane)):0;
    // Keep the exact 16 name bits. The unused upper half carries
    // per-pass occupancy and transmission, even on a label-free frame.
    if((flags&128)!=0)cells[tid.xy+uint2(0,(size.y+3)/4)]=
        nameMask|(baseCount<<16)|(windowCount<<21)|(veil<<26);
    cells[tid.xy]=range|(count<<16)|(votes<<21)|(hue<<26)|(tags<<29);
}
