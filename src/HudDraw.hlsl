cbuffer Placement:register(b0) {
    row_major float4x4 desk;
    row_major float4x4 projection;
    float4 panelFlat,panelArc; // tangent plane, tilt, angular spans, sphere radius, bulge
    float4 shape; // vertical pivot, theater focal distance or 0, centre distance, curvature
    float4 grid;  // columns, reciprocal, source lens tangents
    float4 atlas; // native height ratio, tail offset, half texel UV
    float4 name;  // name scale, world up in source camera axes
    float4 observer; // shared centre of the eyes in the same axes
    row_major float4x4 cover; // into the eye that drew the scene's depth
    float4 coverEye;  // where it was, lab::nameCover or 0 without depth
    float4 coverSize; // of its picture, then 1 if nothing drawn is sky
    float4 theaterEye; // physical eye relative to the sheet origin, inverse world scale
    float4 baseline;   // this eye minus the head midpoint in metres, mesh rows
    float4 seatOrigin;
    float4 popups[4];  // native client rectangles, normalized
    float4 rises;      // positive = window. Negative = base before windows
    float4 mapUV;      // base atlas UV range where every bilinear tap is map
    float4 mapOrigin;  // seatOrigin.xyw in homogeneous viewport pixels
};
Texture2D<float4> artwork:register(t0);
Texture2D<float> sceneDepth:register(t1); // .08 / metres, 0 where nothing was drawn, negative past the picture
Texture2D<float2> controlDepth:register(t2); // fixed and window height, same native UV
SamplerState linearClamp:register(s0);
struct Vertex {
    float4 p:SV_Position;
    float2 uv:TEXCOORD0;
    nointerpolation float4 box:TEXCOORD1;
    nointerpolation float label:TEXCOORD2;
    nointerpolation float3 sheet:TEXCOORD3;
    nointerpolation float3 over:TEXCOORD4; // letters over a bar, with negative opacity under art, two less under a bar
    nointerpolation float2 test:TEXCOORD5; // share of the label's distance or -1, and 1 without own ink
    float3 spot:TEXCOORD6; // the same point for the eye that drew the depth
    nointerpolation float2 foreign:TEXCOORD7; // the page shows this text, or the one over it, in another colour than the game
};
// The page is GW2's own artwork, the picture is what GW2 made of it. Compare
// both over the whole run. The picture never shows less of a letter than its
// least possible coverage, so a page of the right colour explains it over some
// backdrop between black and white. Another name or a bar in front spoils a
// part of the samples. Colour nearly everywhere over grey letters means that
// the page does not have the colour of this text.
float foreignPage(float4 r,float3 sheet) {
    if(sheet.z<=0)return 0;
    float2 size;artwork.GetDimensions(size.x,size.y);
    float2 from=r.xy*size,to=max(from,r.zw*size-1);
    uint fill=0,inked=0,tinted=0;
    [loop] for(uint i=0;i<256;++i) {
        float2 at=floor(lerp(from,to,(float2(i&31,i>>5)+.5)/float2(32,8)));
        float4 page=artwork.Load(int3(at+round(sheet.xy*size),0))*sheet.z;
        // Only the body of a letter, not its dark edge.
        if(page.a<.6*sheet.z || max(page.r,max(page.g,page.b))<.5*page.a)continue;
        ++fill;
        float4 printed=artwork.Load(int3(at,0));
        if(printed.a<=.02)continue;
        ++inked;
        float3 left=page.rgb-printed.rgb;
        const bool agreed=all(left>-.08) && all(left<max(0,page.a-printed.a)+.08);
        const float grey=max(page.r,max(page.g,page.b))-min(page.r,min(page.g,page.b));
        const float hue=max(printed.r,max(printed.g,printed.b))-min(printed.r,min(printed.g,printed.b));
        tinted+=!agreed && grey<.15*page.a && hue>.2*printed.a;
    }
    return fill>=6 && 2*inked>=fill && 4*tinted>=3*inked ? 1:0;
}

float3 tilt(float3 p,float2 sc) {
    return float3(p.x,p.y*sc.y-p.z*sc.x,p.y*sc.x+p.z*sc.y);
}
float stretch(float x) {
    return 1+panelArc.w*saturate(1-x*x);
}
float3 deskPoint(float2 uv) {
    float2 xy=float2(uv.x-.5,shape.x-uv.y)*2;
    xy.y*=stretch(xy.x);
    if(shape.w==0)return tilt(float3(xy*panelFlat.xy,1),panelFlat.zw)*shape.z;
    // The same latitude and sphere as HudPlacement::point. Interpolate
    // the ends of the global column segment so a clipped label cannot
    // open a seam between two regions sharing an edge.
    float col=uv.x*grid.x;
    float2 longitude=((floor(col)+float2(0,1))*grid.y*2-1)*panelArc.x;
    float2 s,c;
    sincos(longitude,s,c);
    float e=exp(xy.y*panelArc.y);
    float inv=rcp(e*e+1);
    float2 circle=lerp(float2(s.x,c.x),float2(s.y,c.y),frac(col))*(2*e*inv);
    float3 shell=float3(circle.x,(e*e-1)*inv,circle.y-1)*panelArc.z;
    shell.z+=1;
    return tilt(shell,panelFlat.zw)*shape.z;
}
// Project the physical baseline into the tangent plane along this ray.
// For a flat screen this is the exact epipolar displacement. On a curve
// the displacement varies along the surface, so evaluate it on the same
// mesh as the game and at the anchor of each complete name. A shared
// translation of both eyes moves neither the world nor the name off the HUD.
float2 stereoStep(float2 uv,float3 p) {
    float3 du=float3(2*panelFlat.x,0,0),dv=float3(0,-2*panelFlat.y,0);
    float x=2*uv.x-1,span=stretch(x);
    [branch] if(shape.w>0) {
        float s,c;
        sincos(x*panelArc.x,s,c);
        float e=exp((1-2*uv.y)*span*panelArc.y),inv=rcp(e*e+1);
        float r=2*e*inv,h=(e*e-1)*inv;
        du=float3(c,0,-s)*(2*panelArc.x*r*panelArc.z);
        dv=float3(s*h,-r,c*h)*(2*panelArc.y*r*panelArc.z);
    }
    // v' = .5 + (v - .5) * span(u). The horizontal derivative matters
    // for the ray and name disparity on the sloping sides of the arch.
    du+=dv*((uv.y-.5)*(abs(x)<=1 ? -4*x*panelArc.w : 0));
    dv*=span;
    du=shape.z*tilt(du,panelFlat.zw);
    dv=shape.z*tilt(dv,panelFlat.zw);
    float3 ray=p-theaterEye.xyz;
    float3 right=cross(dv,ray);
    float determinant=dot(du,right);
    if(abs(determinant)<.00001)return 0;
    return float2(dot(baseline.xyz,right),dot(baseline.xyz,cross(ray,du)))/determinant;
}
// Invert the world's mapping src = screen + step * (D/Z - 1) at a
// particular source pixel. Grouped labels and the gold ring must use
// the same convergence even off centre, on a curve or when leaning.
float2 theaterContact(float2 uv,float z) {
    float factor=1-shape.y*theaterEye.w/max(z,.08);
    float2 shifted=uv+stereoStep(uv,deskPoint(uv))*factor;
    return uv+stereoStep(shifted,deskPoint(shifted))*factor;
}
#ifdef GW2VR_THEATER_RAY
Texture2D<float4> desktopImage:register(t2);
SamplerState pointClamp:register(s1);
// The theater uses the original normalized camera depth (metres/zFar).
// Only the separated True VR label path binds inverse depth at t1.
float4 theaterRayClip(float2 uv,float farZ,float route,out float uncertain,out float range2) {
    // Routes match TheaterRay::Layer. Never replace the game mouse pixel
    // with a ray cast from the displaced near-hand model.
    bool panel=route==0;
    if(route==2) {
        // Same desktop fallback and halfway point as Project::draw.
        float3 diff=abs(desktopImage.SampleLevel(linearClamp,uv,0).rgb-artwork.SampleLevel(linearClamp,uv,0).rgb);
        panel=max(diff.r,max(diff.g,diff.b))>=.045;
    }
    if(route==3) {
        float2 at=float2(uv.x,uv.y*atlas.x);
        panel=artwork.SampleLevel(linearClamp,at,0).a>.1;
        if(atlas.y>0)
            panel=panel || artwork.SampleLevel(linearClamp,float2(at.x,at.y+atlas.z),0).a>.1;
    }
    float raw=sceneDepth.SampleLevel(pointClamp,uv,0);
    float z=raw*farZ;
    bool valid=raw>0 && raw<=1.01 && z>.08 && isfinite(z);
    uncertain=!panel && (!valid || raw>=.998) ? 1 : 0;
    float2 hit=uv;
    float distanceScale=1;
    if(!panel && valid) {
        hit=theaterContact(uv,z);
        // Preserve the exact projected pixel. The emitter additionally
        // needs the contact's metric range to point at it in both eyes.
        distanceScale=z/max(shape.y*theaterEye.w,.001);
    }
    // Size from the unshifted binocular ray, before the disparity of
    // each eye. Missing terrain has no near hit, even at screen depth.
    float3 middle=(deskPoint(uv)-theaterEye.xyz+baseline.xyz)*distanceScale;
    range2=uncertain>0?1.e8:dot(middle,middle);
    float3 p=deskPoint(hit);
    return mul(float4(p.xy,1,p.z),desk)*distanceScale;
}
#endif
struct TheaterVertex {float4 p:SV_Position;float4 surface:TEXCOORD0;};
TheaterVertex theaterVs(uint id:SV_VertexID) {
    static const float2 corners[6]={float2(0,0),float2(1,0),float2(0,1),float2(0,1),float2(1,0),float2(1,1)};
    uint cols=(uint)grid.x,cell=id/6;
    float2 uv=(float2(cell%cols,cell/cols)+corners[id%6])/float2(grid.x,baseline.w);
    float3 p=deskPoint(uv);
    TheaterVertex o;
    o.p=mul(float4(p.xy,1,p.z),desk);
    o.surface=float4(uv,stereoStep(uv,p));
    return o;
}
// Continue just the border cells outwards. The inner vertices use the
// exact game mesh, even at high curvature and bulge. Everything is drawn
// behind the picture, so shade never covers a HUD pixel or a pointer.
struct Rim {float4 p:SV_Position;float2 distance:TEXCOORD0;};
Rim rimVs(uint id:SV_VertexID) {
    static const float2 corners[6]={float2(0,0),float2(1,0),float2(0,1),float2(0,1),float2(1,0),float2(1,1)};
    float2 size=float2(grid.x,baseline.w);
    uint cell=id/6, span=(uint)size.x+2;
    float2 start;
    if(cell<2*span)start=float2(float(cell%span)-1,cell<span?-1.:size.y);
    else {
        cell-=2*span;
        start=float2((cell&1)?size.x:-1.,cell>>1);
    }
    float2 at=start+corners[id%6];
    float2 edge=clamp(at,0,size);
    float2 uv=edge/size;
    float2 outside=at-edge;
    float3 p=deskPoint(uv);
    // The sides extend along a line of latitude. Continuing the bulge
    // beyond the edge instead would pinch or fold the four corners.
    float a=(2*uv.x-1)*panelArc.x;
    float3 side=tilt(float3(cos(a),0,-sin(a)),panelFlat.zw);
    float3 up=normalize(deskPoint(uv-float2(0,.002))-deskPoint(uv+float2(0,.002)));
    p+=.255*outside.x*side-(outside.y>0?.35:.20)*outside.y*up;
    Rim o;
    o.p=mul(float4(p.xy,1,p.z),desk);
    o.distance=outside;
    return o;
}
float4 rimPs(Rim i):SV_Target {
    float a=1-smoothstep(0,1,length(i.distance));
    return float4(0,0,0,.96*a*a);
}
Vertex vs(uint id:SV_VertexID,float4 rect:TEXCOORD0,float z:TEXCOORD1,float2 clipY:TEXCOORD2,
          float4 contact:TEXCOORD3,float nameLayer:TEXCOORD4,float3 sheet:TEXCOORD5,
          float3 tested:TEXCOORD6,float3 over:TEXCOORD7) {
    Vertex o;
    o.over=over;
    o.test=float2(-1,tested.z);
    o.spot=0;
    o.label=z>0?1:(z==-2?-1:0);
    o.sheet=sheet;
    if(z<=0 && (shape.w>0 || panelArc.w>0 || rises.x!=0)) {
        float first=floor(rect.x*grid.x+.00001);
        o.uv.x=clamp((first+(id>>1))*grid.y,rect.x,rect.z);
        o.uv.y=(id&1)?rect.w:rect.y;
    } else {
        o.uv=lerp(rect.xy,rect.zw,float2(id&1,(id>>1)&1));
    }
    [branch] if(z>0 && shape.y>0) {
        float2 at=contact.y>0?contact.xy:(rect.xy+rect.zw)*.5;
        float2 ndc=(at+contact.zw-.5)*float2(2,-2);
        float4 now=mul(float4(ndc*z,1,z),projection);
        float2 uv=.5+now.xy/max(now.w,.08)*float2(.5,-.5);
        bool inside=now.w>.08 && all(uv>-.5) && all(uv<1.5);
        uv=clamp(uv,-.5,1.5);
        float2 shifted=theaterContact(uv,now.w);
        float2 target=shifted+(o.uv-at)*(nameLayer<0?1:name.x);
        float3 p=deskPoint(target);
        o.p=inside?mul(float4(p.xy,1,p.z),desk):float4(0,0,-1,1);
        o.test.x=-2;
        o.spot.xy=target;
    } else if(z>0) {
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
        [branch] if(coverEye.w>0 && tested.x>=0) {
            // GW2 compares the scene with a point lower on the body, less a
            // margin. Keep that as a share of the distance, so turning the
            // head changes nothing and the game's camera gives its answer.
            float3 sight=pivot-coverEye.xyz;
            float away=max(length(sight),.001),was=max(length(pivot),.001);
            float lift=name.w+dot(sight/away-pivot/was,name.yzw);
            o.test.x=max(0,1-(tested.y*lift+tested.x)*was/(z*away));
        }
        float2 shift=(o.uv-at)*scale*range*(nameLayer<0?1:name.x);
        pivot+=shift.x*across+shift.y*up;
        o.p=mul(float4(pivot.xy/grid.zw,1,pivot.z),projection);
        if(o.test.x>=0)o.spot=mul(float4(pivot.xy/grid.zw,1,pivot.z),cover).xyw;
    } else {
        float3 p=deskPoint(o.uv);
        o.p=mul(float4(p.xy,1,p.z),desk);
        if(mapOrigin.w>0)o.spot.y=o.p.w;
        [branch] if(rises.x!=0) {
            // Same smooth join as HudRelief::Profile::strength. The opaque
            // part of a menu may share its page with the panel beneath.
            // Keep this a continuous sheet, with no cut or repeated edge.
            float strength=0;
            [unroll] for(int j=0;j<4;++j) {
                float2 edge=max(popups[j].xy-o.uv,o.uv-popups[j].zw)*float2(96,64);
                float wall=saturate(1-.8*max(edge.x,edge.y));
                float a=z==-2?rises[j]:-rises[j];
                strength=max(strength,a*wall*wall*(3-2*wall));
            }
            // For q = 1-strength, project qP about the seated origin,
            // then divide the homogeneous clip point by q. This preserves
            // UV interpolation across the shoulder from the centre eye.
            float offsetScale=strength/(1-strength);
            o.p+=seatOrigin*offsetScale;
            // The perspective interpolation of vertex W gives local clip W.
            // Carry it explicitly, independent of pixel-position semantics.
            if(z==-2 || mapOrigin.w>0)o.spot.xy=float2(offsetScale,o.p.w);
        }
    }
    float offset=nameLayer>0 ? atlas.x+atlas.y:(z==-2 ? atlas.y:0);
    o.uv.y=o.uv.y*atlas.x+offset;
    o.box=rect;
    o.box.yw=clipY*atlas.x+offset;
    o.foreign=0; // letters under a bar have its colour anyway
    [branch] if(z>0)o.foreign=float2(foreignPage(o.box,sheet),foreignPage(o.box,over));
    o.box+=float4(atlas.zw,-atlas.zw);
    return o;
}
struct Ink {float4 seen,whole;}; // as the game showed it, and without its mask
float least(float3 c) {return min(c.x,min(c.y,c.z));}
float most(float3 c) {return max(c.x,max(c.y,c.z));}
Ink readInk(float2 uv,Vertex v) {
    uv=clamp(uv,v.box.xy,v.box.zw);
    float4 printed=artwork.SampleLevel(linearClamp,uv,0);
    Ink ink={printed,printed};
    // A closer name can share a rectangle with a more distant one.
    // Keep both the measured print and the original glyph. The original
    // camera may be several metres away from the eye that sees the word.
    [branch] if(v.sheet.z>0){
        ink.whole=artwork.SampleLevel(linearClamp,uv+v.sheet.xy,0)*v.sheet.z;
        // The page has the shape, but the game printed another colour.
        [flatten] if(v.foreign.x>0)ink.whole=ink.whole.a>.002 ? printed:0;
        ink.seen=printed.a>0 && v.test.y==0 ? ink.whole:0;
    } else if(v.over.z!=0){
        // Take the letters of a name painted later off a bar again, unless
        // the game had hidden them here. Letters under the bar are part of
        // it, but where it is clear they are not its own. Recorded names
        // come within a tenth of their letters, hidden ones never do.
        const bool bar=v.over.z<-1.5;
        float4 glyph=artwork.SampleLevel(linearClamp,uv+v.over.xy,0)*(bar?-2-v.over.z:abs(v.over.z));
        [flatten] if(glyph.a>0) {
            // Its own rectangle draws these letters. Their colour is not
            // known here, so they cannot be taken off, only left out.
            if(v.foreign.y>0)ink.seen=0;
            else if(v.over.z<0) {
                // A letter shines through a bar with all of its channels.
                // The bar's own paint is strong in one or two, so the
                // weakest tells how much of the letter is in there.
                float through=bar && most(glyph.rgb)>.15 ?
                    saturate(least(glyph.rgb>.05?printed.rgb/max(glyph.rgb,.05):1)):0;
                float3 own=printed.rgb-through*glyph.rgb;
                ink.seen=float4(own,max(printed.a*(1-through),most(own)));
                if(all(abs(printed-glyph)<.1))ink.seen=0;
            } else if(all(printed>=glyph-.1))ink.seen=glyph.a<.9?saturate((printed-glyph-.002)/(1-glyph.a)):0; // less half a level of rounding
        }
    }
    return ink;
}
Ink filteredInk(Vertex v) {
    // One desktop stroke can be narrower than one eye pixel, especially
    // with a wide headset and a smaller render scale. Average coverage
    // inside the footprint, keeping all taps on this label's artwork.
    float2 dx=ddx(v.uv),dy=ddy(v.uv);
    float2 span=sqrt(dx*dx+dy*dy)*(.5/atlas.zw);
    Ink result;
    [branch] if(v.label>0 && any(span>1.05)){
        float2 offset=atlas.zw*min(max(span-1,0),.5*span);
        float2 a=offset,b=float2(offset.x,-offset.y);
        Ink p=readInk(v.uv+a,v),q=readInk(v.uv-a,v),r=readInk(v.uv+b,v),s=readInk(v.uv-b,v);
        result.seen=.25*(p.seen+q.seen+r.seen+s.seen);
        result.whole=.25*(p.whole+q.whole+r.whole+s.whole);
    } else result=readInk(v.uv,v);
    return result;
}
// How much of this place is free for the eye, and how much is unknown. The
// step is hard, as in the game. Four neighbours, weighted by place, keep the
// pixels of a depth smaller than the picture from showing as steps. A depth
// of the same size gives an edge as sharp as the game's own.
float2 sightline(Vertex v) {
    float2 at=float2(v.spot.x,-v.spot.y)/max(v.spot.z,.0001)*.5+.5;
    if(v.spot.z<=0 || any(at<0) || any(at>1))return float2(0,1);
    float2 texel=at*coverSize.xy-.5,first=floor(texel),f=texel-first;
    float4 near=sceneDepth.Gather(linearClamp,(first+1)/coverSize.xy);
    float4 share=float4((1-f.x)*f.y,f.x*f.y,f.x*(1-f.y),(1-f.x)*(1-f.y));
    float4 known=near>0 || (near==0 && coverSize.z>0);
    float4 free=near*(v.test.x*v.spot.z)<=.08;
    return float2(dot(share,free*known),dot(share,1-known));
}
float4 visibleInk(Vertex v) {
    Ink ink=filteredInk(v);
    [branch] if(v.test.x<0)return ink.seen;
    float2 view=sightline(v);
    // Exactly one visibility test on measured rays. Intersecting with
    // the source silhouette here cuts the same leaf into a second place.
    // A missing hit falls back to print, independently for each tap.
    // Only the laboratory's mode 2 admits a wholly unprinted submission.
    if(coverEye.w>1 && v.sheet.z>0 && (v.test.y==0 || coverEye.w==2))
        return ink.whole*view.x+ink.seen*view.y;
    return ink.seen*(view.x+view.y);
}
float3 decode(float3 c) {
    return lerp(c/12.92,pow(max(0,(c+.055)/1.055),2.4),step(.04045,c));
}
// Map the current eye sample back to the unraised sheet. On one triangle
// the window clip coordinate is B + seatOrigin * s. With q measured in
// screen pixels and the desired pixel p, the base at q projects to p when
// q-p = (mapOrigin.xy - p*mapOrigin.z) * (s / clip.w)(q).
// Both s/w and uv/w are affine, so solve once, including the shoulder.
float2 mapBelow(Vertex v) {
    float2 source=v.uv-float2(0,atlas.y);
    [branch] if(rises.x==0)return source;
    float4 a=float4(source,1,v.spot.x)/v.spot.y;
    float4 dx=ddx(a),dy=ddy(a);
    float2 d=mapOrigin.xy-v.p.xy*mapOrigin.z;
    float det=1-dot(d,float2(dx.w,dy.w));
    if(!(det>.001))return float2(-1,-1);
    float2 offset=d*(a.w/det);
    float3 sampleAt=a.xyz+offset.x*dx.xyz+offset.y*dy.xyz;
    return sampleAt.z>1.e-6?sampleAt.xy/sampleAt.z:float2(-1,-1);
}
// Resolve a sub-cell relief surface on the same sheet as the big menus.
// The desk already projects B+sO, O is the homogeneous seated origin.
// An icon projects B+tO instead. For destination p its undisturbed page
// coordinate q satisfies q-p=(p*O.w-O.xy)*((t-s)/clip.w)(q). Each of
// uv/w, s/w and 1/w is affine on that triangle. Solve exactly for a given
// t, then refine once on the shoulder. No repeated artwork on either eye.
float2 controlAt(Vertex v) {
    const float2 pageOffset=float2(0,v.label<0?atlas.y:0);
    const float2 parentUV=v.uv-pageOffset;
    float4 a=float4(parentUV,1,v.spot.x)/max(v.spot.y,.0001);
    float2 away=v.p.xy*mapOrigin.z-mapOrigin.xy;
    float4 d=ddx(a)*away.x+ddy(a)*away.y;
    float2 result=parentUV;
    [unroll] for(uint iteration=0;iteration<2;iteration++) {
        float2 r=controlDepth.SampleLevel(linearClamp,float2(result.x,result.y/atlas.x),0);
        float h=(v.label<0?r.y:r.x)*mapOrigin.w;
        float t=h/(1-h);
        float approach=t*a.z-a.w;
        [branch] if(approach<=0 || v.spot.y<.0001)return iteration?result+pageOffset:v.uv;
        float det=1-(t*d.z-d.w);
        if(!(det>.1))return v.uv;
        float4 sampleAt=a+d*(approach/det);
        if(!(sampleAt.z>1.e-6))return v.uv;
        result=sampleAt.xy/sampleAt.z;
    }
    return result+pageOffset;
}
float4 ps(Vertex v):SV_Target {
    float2 mapAt=float2(-1,-1);
    [branch] if(v.label<0 && mapUV.z>0)mapAt=mapBelow(v);
    if(v.test.x==-2 && (any(v.spot.xy<0) || any(v.spot.xy>1)))discard;
    // Pixels hold premultiplied display RGB. Undo premultiplication
    // before decoding for the headset's sRGB render target.
    [branch] if(mapOrigin.w>0 && v.label<=0)v.uv=controlAt(v);
    float4 ink=visibleInk(v);
    if(ink.a<.002) discard;
    [branch] if(v.label<0) {
        // The compass is already opaque and at a known location. Rebuild
        // display-space source-over at the actual eye sample. The window
        // keeps only its own ink; no pattern travels with the near page.
        [branch] if(ink.a<1 && mapUV.z>0 && all(mapAt>=mapUV.xy) && all(mapAt<=mapUV.zw)){
            float4 backing=artwork.SampleLevel(linearClamp,mapAt,0);
            if(backing.a>=.99999)return float4(decode(saturate(ink.rgb+(1-ink.a)*backing.rgb)),1);
        }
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
