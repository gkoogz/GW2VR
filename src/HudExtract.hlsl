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
// What earlier frames proved about each 4x4 block of fixed artwork: the
// variance of the backdrop, of the result and of both together, and the
// number of frames in them. Empty on the first frame.
// Beside them, in the same rows, the mean backdrop and the mean result.
Texture2D<float4> proven:register(t10);
SamplerState scaled:register(s0);
cbuffer Params:register(b0) {uint2 size; float farPlane; uint flags;}
cbuffer Compass:register(b1) {float4 mapTransform[15];}
// The minimap is an opaque, already-composited control. A subtraction
// against the world can lose its dark roads and borders. Keep the
// original colour of its interior behind the separate window strip.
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
RWTexture2D<float4> proving:register(u2);
float peak(float3 c){return max(c.x,max(c.y,c.z));}
#ifdef GW2VR_PANEL_COMPLETION
// The two pictures should differ by the last controls of ONE interval.
// Use the same global grid in every group, never a local tile decision
// which could cut an icon in half. No query or CPU readback is needed.
// TAB42 had <=11 suspect cells on this grid, <=6 on affected Hero frames.
Texture2D<float4> original:register(t11);
groupshared uint comparison;
void comparePresentation(uint index){
    if(index==0)comparison=0;
    GroupMemoryBarrierWithGroupSync();
    if(index<64){
        uint2 pointUV=uint2(index%8,index/8);
        uint2 q=(2*pointUV+1)*size/16;
        float3 first=original.Load(int3(q,0)).rgb;
        float3 candidate=after.Load(int3(q,0)).rgb;
        // Packed independent counts. Each fits in seven bits.
        uint count=(peak(abs(first-candidate))>3./255.?1u:0u)
                 + (peak(candidate)>3./255.?128u:0u);
        if(count!=0)InterlockedAdd(comparison,count);
    }
    GroupMemoryBarrierWithGroupSync();
}
#endif
float3 readInterface(uint2 p){
#ifdef GW2VR_PANEL_COMPLETION
    [branch] if(comparison<128u || (comparison&127u)>16u)return original.Load(int3(p,0)).rgb;
#endif
    return after.Load(int3(p,0)).rgb;
}
float coverageFloor(float3 a,float3 b){
    // Minimum source coverage consistent with source-over in each
    // channel. Subtract the old backdrop before moving the pixel.
    float3 d=a-b;
    return saturate(peak(max(d/max(1-b,.004),-d/max(b,.004))));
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
// Opacity is a property of the artwork, and artwork is smooth where it is
// translucent: a flame behind the skill bar, a glow, a tinted panel. Fit
// output = ink + transmission * backdrop over overlapping neighbourhoods
// and blend their evidence for every pixel. One answer per 4x4 block made
// such art look like bricks. The group shares its samples, so a border of
// two blocks costs half as much again, not nine times.
static const int groupTiles=16,sharedTiles=groupTiles+4;
struct Evidence {
    float backdrop,ink,both; // variance about each block's own mean
    float cover;             // fraction of the block this layer changed
    float fallback;          // opacity where the backdrop is featureless
    float veil;              // a neutral dimmer explains the whole block
    float layer;             // a faint, even layer fills the block around stronger paint
    float faint;             // the least opacity that explains that layer
};
groupshared Evidence hudEvidence[sharedTiles*sharedTiles];
groupshared Evidence windowEvidence[sharedTiles*sharedTiles];
float changeFloor(){return (flags&1)!=0?1.5/255.:4.5/255.;}
bool windowRow(uint y,uint extra){return y+extra>=size.y;}
// The picture under the current layer. Controls stay on their own plane
// even where they cover a complete nameplate.
#ifdef GW2VR_TEST_HUD_BLANK
float3 beneath(uint2 p,inout bool names){
#else
float3 beneath(uint2 p){
#endif
    float3 b=background(p);
    [branch] if((flags&8)!=0){
        float3 under=beforeNames.Load(int3(p,0)).rgb,printed=afterNames.Load(int3(p,0)).rgb;
        if(peak(abs(under-printed))>.5/255.){
            b=printed;
#ifdef GW2VR_TEST_HUD_BLANK
            names=true;
#endif
        }
        [branch] if((flags&16)!=0){
            float3 prior=beforeMoreNames.Load(int3(p,0)).rgb,next=afterMoreNames.Load(int3(p,0)).rgb;
            if(peak(abs(next-prior))>.5/255.){
                b=next;
#ifdef GW2VR_TEST_HUD_BLANK
                names=true;
#endif
            }
        }
    }
    return b;
}
#ifdef GW2VR_TEST_HUD_BLANK
float3 beneath(uint2 p){
    bool unused=false;
    return beneath(p,unused);
}
#endif
struct Fit {
    float3 back,front,sums;
    float tallest;
    uint covered,distinct;
    // The faintly changed texels of the block: how many, by how much, how evenly.
    float3 drift,faintBack;
    float driftSquares,faintTop;
    uint faint;
};
static const float faintChange=.16;
void add(inout Fit f,float3 a,float3 b,float threshold){
    f.back+=b;f.front+=a;
    f.sums+=float3(dot(b,b),dot(a,a),dot(a,b));
    float change=peak(abs(a-b));
    if(change>threshold){f.covered++;f.tallest=max(f.tallest,coverageFloor(a,b));}
    if(change>.027)f.distinct++;
    if(change>threshold && change<faintChange){
        float3 d=a-b;
        f.faint++;f.drift+=d;f.driftSquares+=dot(d,d);f.faintBack+=b;
        f.faintTop=max(f.faintTop,coverageFloor(a,b));
    }
}
Evidence conclude(Fit f){
    Evidence e;
    e.backdrop=max(0,f.sums.x-dot(f.back,f.back)/16);
    e.ink=max(0,f.sums.y-dot(f.front,f.front)/16);
    e.both=f.sums.z-dot(f.front,f.back)/16;
    e.cover=f.covered/16.*smoothstep(1,6,float(f.distinct));
    // Skill icons and portraits are opaque. A neutral veil is not, even
    // over a flat sky, and its gain follows from the brightness alone.
    e.fallback=max(f.tallest,smoothstep(.0004,.0016,e.ink));
    e.veil=dimmer(f.sums)?1-smoothstep(.001,.003,e.backdrop):0;
    e.fallback=lerp(e.fallback,1-saturate(f.sums.z/max(f.sums.x,1.e-6)),e.veil);
    // The backing of the tracked quest under its lettering: a faint tint
    // that changes every texel by nearly the same amount, with letters or
    // other stronger paint in the same block. The letters made the whole
    // block solid, and the tint carried a patch of the flat picture's sky
    // around them. Solid art that only resembles the scenery differs from it
    // unevenly, texel by texel.
    float count=max(1,float(f.faint));
    float uneven=max(0,f.driftSquares-dot(f.drift,f.drift)/count)/count;
    // Dark art over dark ground looks the same in one frame: leave that solid.
    e.layer=smoothstep(5,9,float(f.faint))*(1-smoothstep(.0008,.003,uneven))*step(15.5,float(f.covered))*
        smoothstep(.20,.35,peak(f.faintBack)/count);
    e.faint=f.faintTop;
    return e;
}
// Artwork does not change its opacity when the scenery behind it moves.
// One frame over flat or dark ground proves little, and its answer follows
// the ground: that is the shimmer around the skill bar. Keep what earlier
// frames proved for as long as this frame agrees with it.
// Scenery that is smooth inside a block still differs from frame to frame
// while the camera moves. The block's mean colours of the earlier frames
// are kept beside the sums, and how far this frame's means lie from them
// is evidence of the same kind as the variance inside the block.
static const float remembered=.875; // eight frames
float misfit(float3 sums,float through){return max(0,sums.y+through*(through*sums.x-2*sums.z));}
struct Proof {float4 sums;float3 back,front;float wobble;};
Proof recall(Evidence e,float3 back,float3 front,Proof old){
    Proof p;p.sums=float4(e.backdrop,e.ink,e.both,1);p.back=back;p.front=front;p.wobble=0;
    if(e.cover<.999 || !(old.sums.w>=1))return p;
    float3 db=back-old.back,da=front-old.front;
    const float3 apart=16*float3(dot(db,db),dot(da,da),dot(da,db));
    float share=remembered*old.sums.w/(remembered*old.sums.w+1);
    float3 now=p.sums.xyz+share*apart;
    float through=saturate(old.sums.z/max(old.sums.x,1.e-6)),own=saturate(now.z/max(now.x,1.e-6));
    // Sixteen texels of three channels, each within a step and a half.
    const float noise=48*changeFloor()*changeFloor();
    // Art that changed, a bar that emptied, a box that fades: this frame no
    // longer lies where the old slope puts it. Start again, or the old
    // frames outweigh it and the box stays solid while it closes.
    float was=misfit(old.sums.xyz,through)/old.sums.w,is=misfit(now,through);
    if(is>2*was+noise || was>2*is+noise)return p;
    // It fits a slope of its own better than chance allows: forget in
    // proportion, so that a slow change is followed and not averaged.
    float best=misfit(now,own);
    // The art's own texture is in every misfit, but it does not move. How
    // far the block's mean went from where any slope would put it is free
    // of it, and tells a change even over flat ground.
    float moved=share*misfit(apart,own);
    // Opacity that differs inside the block lets textured ground through
    // unevenly: allow for that in proportion to the texture.
    if(moved>4*old.wobble/old.sums.w+noise+.07*(e.backdrop+old.sums.x/old.sums.w))return p;
    float kept=remembered*(1-smoothstep(.25,1,(is-best)/(2*best+noise)));
    share=kept*old.sums.w/(kept*old.sums.w+1);
    p.sums+=float4(share*apart,0)+kept*old.sums;
    p.back=lerp(back,old.back,share);p.front=lerp(front,old.front,share);
    p.wobble=moved+kept*old.wobble;
    return p;
}
#ifdef GW2VR_TEST_HUD_BLANK
void measure(int2 tile,uint slot,uint extra,bool keep,out bool blank){
    bool names=false;
    blank=false;
#else
void measure(int2 tile,uint slot,uint extra,bool keep){
#endif
    int2 last=int2((size+3)/4)-1;
    uint2 start=uint2(clamp(tile,0,last))*4;
    Fit hud=(Fit)0,win=(Fit)0;
    const bool lower=(flags&4)!=0 && windowRow(start.y+3,extra);
    // Most blocks of a picture carry no interface at all. A block without
    // one changed texel weighs nothing anywhere (every use of its evidence
    // is multiplied by its cover, and its memory is empty), so it needs no
    // sums: the same sheet bit for bit, for less work.
    bool touched=false;
    [loop] for(uint j=0;j<16;j++){
        uint2 p=min(start+uint2(j&3,j>>2),size-1);
        float3 a=readInterface(p);
        [branch] if(lower){
            float3 bar=fixedHud.Load(int3(p,0)).rgb;
            if(peak(abs(a-bar))>2./255.){touched=true;break;}
            if(windowRow(p.y,extra))a=bar;
        }
#ifdef GW2VR_TEST_HUD_BLANK
        float3 under=beneath(p,names);
        if(peak(abs(a-under))>changeFloor()){touched=true;break;}
#else
        if(peak(abs(a-beneath(p)))>changeFloor()){touched=true;break;}
#endif
    }
    [branch] if(!touched){
        if(keep)proving[clamp(tile,0,last)]=0;
        hudEvidence[slot]=(Evidence)0;
        windowEvidence[slot]=(Evidence)0;
#ifdef GW2VR_TEST_HUD_BLANK
        // A printed name can replace the backdrop without changing
        // either control layer. It still needs its own ink and mask.
        blank=!names;
#endif
        return;
    }
    [loop] for(uint i=0;i<16;i++){
        uint2 p=min(start+uint2(i&3,i>>2),size-1);
        float3 a=readInterface(p);
        [branch] if(lower){
            float3 bar=fixedHud.Load(int3(p,0)).rgb;
            add(win,a,bar,2./255.);
            if(windowRow(p.y,extra))a=bar;
        }
        add(hud,a,beneath(p),changeFloor());
    }
    Evidence fixed=conclude(hud);
    // The block's own pixels were all changed by the interface before and
    // are now: only then is it the inside of lasting artwork.
    // The memory is three grids side by side: sums, mean backdrop, mean result.
    const int3 at=int3(clamp(tile,0,last),0),beside=int3(last.x+1,0,0);
    Proof old;
    float4 place=proven.Load(at+beside);
    old.sums=proven.Load(at);old.back=place.rgb;old.wobble=place.a;old.front=proven.Load(at+2*beside).rgb;
    Proof proof=recall(fixed,hud.back/16,hud.front/16,old);
    float4 sums=proof.sums;
    // The mean of the frames, not their sum: the same picture shown again
    // proves nothing new and must leave the answer as it is. What counts is
    // that a textured backdrop of a moment ago still speaks for a flat one.
    fixed.backdrop=sums.x/sums.w;fixed.ink=sums.y/sums.w;fixed.both=sums.z/sums.w;
    if(keep){
        proving[at.xy]=fixed.cover<.999?0:sums;
        proving[at.xy+beside.xy]=float4(proof.back,proof.wobble);
        proving[at.xy+2*beside.xy]=float4(proof.front,0);
    }
    hudEvidence[slot]=fixed;
    Evidence pane=(Evidence)0;
    [branch] if(lower)pane=conclude(win);
    windowEvidence[slot]=pane;
}
struct Weighted {float3 fit;float count,cover,dense,fallback,veil,layer,faint;};
void gather(inout Weighted w,Evidence e,float wide,float close){
    // Blocks beyond the edge of the artwork know nothing about it. Weigh
    // them out, or the rim of every icon and window would turn soft.
    wide*=e.cover;
    w.fit+=wide*float3(e.backdrop,e.ink,e.both);
    w.count+=wide;
    w.cover+=close*e.cover;
    if(close>.0001)w.dense=max(w.dense,e.cover);
    close*=e.cover;
    w.fallback+=close*e.fallback;
    w.veil+=close*e.veil;
    w.layer+=close*e.layer;
    w.faint+=close*e.layer*e.faint;
}
// Combine a cone of blocks around this pixel. The three-by-three spread
// steadies the regression, the bilinear step removes every block edge.
float opacity(uint2 p,uint2 origin,float3 a,float3 b,bool window,float threshold){
    float2 at=(float2(p)-float2(origin)+.5)/4+1.5;
    int2 cell=int2(floor(at));
    float2 f=at-cell;
    Weighted w=(Weighted)0;
    [loop] for(int y=-1;y<=2;y++) [loop] for(int x=-1;x<=2;x++){
        // [1 2 1]/4 convolved with [1-f f]
        float2 near=float2(x==0?1-f.x:(x==1?f.x:0),y==0?1-f.y:(y==1?f.y:0));
        float wx=x==-1?1-f.x:(x==0?2-f.x:(x==1?1+f.x:f.x));
        float wy=y==-1?1-f.y:(y==0?2-f.y:(y==1?1+f.y:f.y));
        int2 c=clamp(cell+int2(x,y),0,sharedTiles-1);
        uint slot=uint(c.y*sharedTiles+c.x);
        if(window)gather(w,windowEvidence[slot],wx*wy*.25,near.x*near.y);
        else gather(w,hudEvidence[slot],wx*wy*.25,near.x*near.y);
    }
    float back=w.fit.x,front=w.fit.y,both=w.fit.z,near=max(w.cover,.001);
    w.fallback/=near;w.veil/=near;
    float through=saturate(both/max(back,1.e-6));
    float residual=max(0,front+through*(through*back-2*both));
    // Standard error of the fraction. Correlation that chance explains is
    // no transparency, and a featureless backdrop proves nothing.
    float error=sqrt((residual/max(48*w.count,1)+3.e-6)/max(back,1.e-7));
    through*=smoothstep(1,3,through/max(error,1.e-4));
    float trust=(1-smoothstep(.10,.30,error))*(1-smoothstep(.5,1,w.veil));
    float lower=coverageFloor(a,b),change=peak(abs(a-b));
    // Flat paint over a flat backdrop gives no other clue than contrast.
    // Leave sparse lettering at its measured coverage, or its antialiased
    // edges would turn into hard steps.
    float plain=max(w.fallback,(1-w.veil)*smoothstep(.16,.46,change))*smoothstep(.45,.95,w.dense);
    // A texel of a faint, even layer is no more solid than that layer needs
    // to be, whatever stronger paint shares its block. Only without proof.
    float tint=w.faint/max(w.layer,1.e-4);
    plain=lerp(plain,min(plain,tint),saturate(w.layer/near)*(1-smoothstep(.75*faintChange,faintChange,change)));
    // A soft shadow around lettering dims the scenery evenly and has no
    // colour of its own. Inside a block that also holds a letter it was
    // taken as solid paint, and carried a patch of the flat picture's sky
    // around the text over whatever the eyes see there. Such a texel is
    // exactly as dark as the game made it, whatever its block says: a block
    // has one answer for the letter and its shadow together.
    // Only coloured scenery can tell: any grey is a dimmed grey.
    float dim=dot(a,b)/max(dot(b,b),1.e-6),top=peak(b),hue=(top-min(b.x,min(b.y,b.z)))/max(top,1.e-3);
    float shade=dim<1?(1-smoothstep(2/255.,4/255.,peak(abs(a-dim*b))))*smoothstep(.10,.20,top)*smoothstep(.15,.30,hue):0;
    float matte=lerp(plain,1-through,trust)*(1-shade);
    // Inside solid art a texel may equal the ground. Do not punch it out.
    float own=change>threshold?smoothstep(threshold,threshold+6/255.,change):0;
    float gate=max(own,smoothstep(.80,1,w.cover));
    return change>threshold ? max(lower,matte*gate) : matte*smoothstep(.80,1,w.cover);
}
[numthreads(16,16,1)]
void cs(uint3 tid:SV_DispatchThreadID,uint3 lane:SV_GroupThreadID,uint3 gid:SV_GroupID,uint index:SV_GroupIndex){
#ifdef GW2VR_PANEL_COMPLETION
    comparePresentation(index);
#endif
    uint2 start=tid.xy*4;
    const uint2 origin=gid.xy*(groupTiles*4);
#ifdef GW2VR_TEST_HUD_BLANK
    bool blank;
#endif
    {
        const uint room=(flags&64)!=0?size.y:(size.y+2)/3;
        const int2 corner=int2(gid.xy)*groupTiles-2;
        int2 own=int2(lane.xy)+2;
#ifdef GW2VR_TEST_HUD_BLANK
        measure(corner+own,uint(own.y*sharedTiles+own.x),room,all(tid.xy*4<size),blank);
#else
        measure(corner+own,uint(own.y*sharedTiles+own.x),room,all(tid.xy*4<size));
#endif
        // The first 144 threads also measure the border.
        if(index<144){
            const uint wide=uint(sharedTiles),skip=uint(groupTiles);
            uint row=index/wide,side=(index-80)&3;
            uint2 rim=index<80 ? uint2(index%wide,row<2?row:row+skip) :
                uint2(side<2?side:side+skip,((index-80)>>2)+2);
#ifdef GW2VR_TEST_HUD_BLANK
            bool unused;
            measure(corner+int2(rim),rim.y*wide+rim.x,room,false,unused);
#else
            measure(corner+int2(rim),rim.y*wide+rim.x,room,false);
#endif
        }
    }
    GroupMemoryBarrierWithGroupSync();
    if(any(start>=size))return;
    uint extra=(flags&64)!=0?size.y:(size.y+2)/3;
    uint count=0,hue=0,votes=0,tags=0,baseCount=0,veil=0;
    uint mapInk=0,mapColor=0,mapWhite=0;
    float strong=0;
    float3 moments=0;
    float strongest=0;
    uint covered=0,distinct=0,nameMask=0,windowCount=0;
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
#ifdef GW2VR_TEST_HUD_BLANK
    // The central evidence is zero and both comparisons passed at every
    // texel. Neither opacity branch can run. The private glyph sheet and
    // opaque minimap have independent inputs. A short window strip also
    // leaves upper rows outside the comparisons, so use the full path.
    [branch] if(blank && !compass && ((flags&64)!=0 || (flags&4)==0) &&
                (start.y>=256 || start.x>=(flags>>8))){
        uint z=depth<.998?f32tof16(min(65504.,depth*farPlane)):0;
        if((flags&128)!=0)cells[tid.xy+uint2(0,(size.y+3)/4)]=0;
#ifdef GW2VR_VERIFY_HUD_BRANCH
        // Independent coverage witness in verification only. A valid cell
        // can never have this half depth, even in a labelled tile.
        cells[tid.xy]=0xffffffff;
#else
        cells[tid.xy]=z|(tags<<29);
#endif
        return;
    }
#endif
    [loop] for(uint y=0;y<4;y++) [loop] for(uint x=0;x<4;x++){
        uint2 p=start+uint2(x,y);
        if(any(p>=size))continue;
        float3 a=readInterface(p);
        float3 b=background(p);
        // The bottom of a tall dialog may cross the skill area. Give
        // windows an independent strip so a tooltip never drags half
        // of its pixels down to the player's feet.
        // Save the aligned glyphs independently of the original mask.
        // The eye tests a visible word against its own foreground depth.
        [branch] if(p.y<256 && p.x<(flags>>8)){
            float4 letterColor=lettering.Load(int3(p,0));
            if(letterColor.a>0)ink[p+uint2(0,2*size.y+extra)]=float4(letterColor.rgb*letterColor.a,letterColor.a);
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
                    changed=first.a>0;
                }
            }
            if(any(first!=0))ink[p+uint2(0,size.y+extra)]=first;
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
        if(window)tags|=2; // unchanged game ownership, including a short strip
        if(p.y+extra>=size.y){
            // Count only the pixels that can land on this page. A 4x4
            // tile can straddle the first recorded window row.
            if(window)windowCount++;
            float4 pane=0;
            // A matching compass texel already belongs to an opaque page.
            // Keep it there even inside a mostly changed evidence tile.
            [branch] if(window || (!compass && windowEvidence[(lane.y+2)*sharedTiles+lane.x+2].cover>.9)){
                float alpha=opacity(p,origin,a,fixedColor,true,2./255.);
                pane=float4(clamp(a-fixedColor*(1-alpha),0,alpha),alpha);
            }
            if(any(pane!=0))ink[p+uint2(0,extra)]=pane;
            a=fixedColor;
        }
        if(compass){
            // The opaque map is a backing, including for tooltips. Inside
            // the late strip 'a' is the pre-window map and 'pane' above
            // already contains the change. Outside it 'a' is the final
            // colour. Never paste the final picture onto both surfaces.
            ink[p]=float4(a,1);
            float top=peak(a),low=min(a.x,min(a.y,a.z));
            strongest=max(strongest,top);
            mapInk+=uint(top<.25);
            mapColor+=uint(top>.78 && top-low>.29);
            mapWhite+=uint(low>.68 && top>.83);
            continue;
        }
        float change=peak(abs(a-b));
        float threshold=(flags&1)!=0?1.5/255.:4.5/255.;
        float4 color=0;
        [branch] if(change>threshold || hudEvidence[(lane.y+2)*sharedTiles+lane.x+2].cover>.9) {
            float alpha=opacity(p,origin,a,b,false,threshold);
            color=float4(clamp(a-b*(1-alpha),0,alpha),alpha);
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
        moments+=float3(dot(b,b),dot(a,a),dot(a,b));
        strongest=max(strongest,color.a);
        if(change>threshold)covered++;
        if(change>.027)distinct++;
        if(change>.027 || color.a>.1)baseCount++;
        if(change>.027 || color.a>.1 || window)count++;
        if(any(color!=0))ink[p]=color;
    }
    // The CPU looks for a modal dimmer in these votes.
    [branch] if(!layered && covered>=15 && distinct>=6 && all(start+3<size))
        veil=dimmer(moments);
    [branch] if(!compass && windowCount>=15 && windowRow(start.y,extra) && all(start+3<size)){
        float3 pane=0;
        [loop] for(uint i=0;i<16;i++){
            uint2 p=start+uint2(i&3,i>>2);
            float3 a=readInterface(p),b=fixedHud.Load(int3(p,0)).rgb;
            pane+=float3(dot(b,b),dot(a,a),dot(a,b));
        }
        uint dim=dimmer(pane);
        veil=dim?dim+32:0;
    }
    // The high half has room for exact control coverage in addition
    // to 0..16 ordinary changed texels. Count dark blocks separately.
    if(compass)count=strongest>.04?17:18;
    // A faint single texel may have alpha even below the click/noise
    // threshold. Retain its block without making it a clickable tile.
    if(!baseCount && strongest>0)baseCount=17;
    // 17..31 all mean occupied but excluded from ordinary panel counts.
    // Only on the proven compass, use the spare bits for compact symbols.
    if(compass && strongest>0)
        baseCount=17u|(mapColor>=2?2u:0u)|(mapInk>=2?4u:0u)|(mapWhite>=2?8u:0u);
    uint range=depth<.998?f32tof16(min(65504.,depth*farPlane)):0;
    // Keep the exact 16 name bits. The unused upper half carries
    // per-pass occupancy and transmission, even on a label-free frame.
    if((flags&128)!=0)cells[tid.xy+uint2(0,(size.y+3)/4)]=
        nameMask|(baseCount<<16)|(windowCount<<21)|(veil<<26);
    cells[tid.xy]=range|(count<<16)|(votes<<21)|(hue<<26)|(tags<<29);
}
