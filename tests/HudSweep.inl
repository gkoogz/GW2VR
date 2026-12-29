// Render a marker through the actual HUD and the same client pixel
// through the gold ray in two asymmetric eyes. A control-type transition
// must not shift either endpoint. No device window or game is required.
void hudSweep(bool hardware,const std::filesystem::path& folder={},unsigned ratio=0,unsigned displayHeight=1440) {
    using P=HudPlacement;
    Fixture f(hardware);
    const auto client=ClientAspect::native(ratio,int(displayHeight*16/9),int(displayHeight));
    constexpr unsigned n=640;
    const unsigned w=ratio?unsigned(client.width):960u,h=ratio?unsigned(client.height):540u;
    const auto fmt=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    auto image=f.texture(n,n,fmt,D3D11_BIND_RENDER_TARGET);
    auto staging=f.texture(n,n,fmt,0);
    ComPtr<ID3D11RenderTargetView> rt;
    check(f.device->CreateRenderTargetView(image.Get(),nullptr,&rt),"Sweep target");
    auto layout=std::make_shared<HudFrame>();
    Sample sample{};
    auto& m=sample.info;
    layout->width=m.width=w;layout->height=m.height=h;
    layout->generation=m.generation=10;layout->sequence=1;layout->time=1500;
    layout->camera.front[2]=layout->camera.up[1]=1;
    layout->lens={ratio?.7004f*w/h:1.f,ratio?.7004f:.5625f};
    layout->skills=SkillArea::fallback(w,h);
    layout->coverage.assign(((w+3)/4)*((h+3)/4),16);
    sample.hud=layout;m.cameraOnly=m.mapped=true;
    m.grid.width=w;m.grid.height=h;
    std::vector<uint32_t> ink(w*h);
    sample.hudColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,ink.data(),w,h);
    ComPtr<ID3D11Resource> art;
    sample.hudColor->GetResource(&art);
    HudDraw draw;
    Settings settings;
    settings.worldScale=1;
    const float clear[4]{.006f,.014f,.027f,1};
    auto eyes=[](float side) {
        Eye e=pose(side);
        const float a=-.5f*P::rad*30;
        e.orientation[0]=std::sin(a);e.orientation[3]=std::cos(a);
        e.left=side<0?-1.70475f:-1.21581f;e.right=side<0?1.18675f:1.66786f;
        e.up=side<0?1.16351f:1.17566f;e.down=side<0?-1.74230f:-1.72403f;
        e.position[0]=side;
        return e;
    };
    const auto le=eyes(-.032f),re=eyes(.032f);
    unsigned tested=0,panels=0,skills=0,outside=0;
    float maxError=0;
    auto paint=[&](unsigned l,unsigned t,unsigned r,unsigned b,unsigned rgba) {
        for(unsigned row=t;row<b;++row)
            std::fill(ink.begin()+w*row+l,ink.begin()+w*row+r,rgba);
    };
    const unsigned top=layout->skills.top;
    // Native GW2 keeps its button size when the client narrows. Probe
    // chat, the minimap, both ends of the skills and the skill boundary.
    // Use native-size controls at 1080p and 1440p, and the equivalent
    // 150% interface at 4K. Keep enough room for the skills even on
    // the 1082-wide client, where the minimap has only 134 pixels.
    const auto pixels=[&](unsigned value){return h>=2160 ? (value*3+1)/2 : value;};
    const unsigned barWidth=ratio?pixels(407):0;
    const unsigned side=ratio?std::min(pixels(292),w/2-barWidth):0;
    const unsigned inset=ratio?side/2:144;
    const std::array<unsigned,5> rows{ratio?h-pixels(380):165u,top-1,top,top+1,ratio?h-pixels(82):503u};
    const std::array<unsigned,3> standard{285,480,675};
    const std::array<unsigned,3> corners{inset,w/2,w-inset};
    const std::array<unsigned,3> toolbar{w/2-pixels(357),w/2,w/2+pixels(357)};
    for(bool bowed:{false,true})
    for(float curvature:{0.f,P::defaultCurve,50.f,100.f})for(unsigned y:rows)
    for(unsigned x:!ratio?standard:y>top?toolbar:corners) {
        if(ratio && ((bowed && curvature!=50.f) || (!bowed && curvature!=P::defaultCurve)))continue;
        settings.hudCurve=curvature;
        // Exercise the ray and drawn pixels together after every transform,
        // including a bulging sheet with zero underlying curvature.
        settings.hudLift=bowed?.18f:0.f;
        settings.hudForward=bowed?.62f:0.f;
        settings.hudBulge=bowed?75.f:0.f;
        settings.skillDrop=bowed?48.f:P::defaultDrop;
        auto pair=draw.prepare(f.ctx.Get(),sample,settings,1502);
        const float u=(x+.5f)/w,v=(y+.5f)/h;
        m.grid.x=u;m.grid.y=v;
        m.cursorX=.04f;m.cursorY=.97f;
        pair.aim(m,le,re);
        const auto source=pair.emitter;
        expect(pair.onControl(m) && m.cursorX==u && m.cursorY==v,"Lost physical hand");
        const auto* control=pair.control(m);
        expect(control==&pair.panel,"Independent placement on button or window");
        if(layout->over(u,v)==HudPlane::Skills)++skills;else ++panels;
        // Swapping terrain depth and changing the projected click must
        // leave the origin fixed on the near, scaled surface.
        m.cursorContact={.13f,.77f,float(y)};
        pair.aim(m,le,re);
        expect(source.x==pair.emitter.x && source.y==pair.emitter.y && source.z==pair.emitter.z,
               "Pointer source was pulled by the destination");
        std::fill(ink.begin(),ink.end(),0);
        if(ratio) {
            paint(0,h-pixels(441),side,h-pixels(41),0xe6363026);
            paint(w-side,h-pixels(441),w,h-pixels(41),0xff535e48);
            paint(w/2-barWidth,h-pixels(156),w/2+barWidth,h-pixels(31),0xff505035);
            paint(0,h-pixels(17),w,h,0xff538278);
            const auto radius=pixels(18);
            paint(x-radius,y-radius,x+radius+1,y+radius+1,green);
        } else {
            paint(235,100,725,top,0xe6363026);
            paint(235,top,725,523,0xff505035);
            for(unsigned col=253;col<720;col+=46)paint(col,467,col+38,505,0xff886349);
            paint(0,534,960,540,0xff538278);
            paint(x-7,y-7,x+8,y+8,green);
        }
        f.ctx->UpdateSubresource(art.Get(),0,nullptr,ink.data(),w*4,0);
        for(auto& e:{le,re}) {
            f.ctx->ClearRenderTargetView(rt.Get(),clear);
            expect(draw.draw(f.ctx.Get(),rt.Get(),n,n,e,e,layout->camera,pair),"Sweep HUD draw");
            const auto base=f.readback(image.Get(),staging.Get(),n,n);
            const float fx=n/(e.right-e.left),fy=n/(e.up-e.down);
            auto project=[&](float x,float y,float z) {
                return std::array<float,2>{fx*((x-e.position[0])/z-e.left),fy*(y/z+e.up)};
            };
            const auto p=control->placed(u,v);
            const float a=-30*P::rad;
            const auto contact=project(p.x,p.z*std::sin(a)-p.y*std::cos(a),
                                       p.z*std::cos(a)+p.y*std::sin(a));
            const auto apex=project(source.x,source.y,source.z);
            unsigned count=0;
            float sx=0,sy=0;
            for(unsigned row=0;row<n;++row)for(unsigned col=0;col<n;++col){
                auto pixel=base.at(col,row);
                if(((pixel>>8)&255)>180 && (pixel&255)<60){
                    ++count;sx+=col+.5f;sy+=row+.5f;
                }
            }
            // A far corner of the wide HUD really can be outside one
            // of the eyes. Count it from the analytic projection alone.
            if(ratio && (contact[0]<8 || contact[0]>=n-8 || contact[1]<8 || contact[1]>=n-8)) {
                expect(ratio==1 && (x==inset || x==w-inset),"A compact HUD marker is out of view");
                ++outside;
                continue;
            }
            if(count<=4)std::printf("Client %ux%u marker %u,%u eye %.3f projects %.1f,%.1f count %u\n",
                                   w,h,x,y,e.position[0],contact[0],contact[1],count);
            expect(count>4,"Unseen marker in the skill sweep");
            const float delta=std::hypot(contact[0]-sx/count,contact[1]-sy/count);
            maxError=std::max(maxError,delta);
            if(delta>=1.25f)std::printf("Client %ux%u marker %u,%u error %.3f\n",w,h,x,y,delta);
            expect(delta<1.25f,"Pointer target disagrees with the rendered control");
            expect(f.lit.pointer(f.ctx.Get(),rt.Get(),n,n,e,layout->camera,sample,e.position[0],control,1,
                                 pair.emitter),"Sweep laser draw");
            const auto final=f.readback(image.Get(),staging.Get(),n,n);
            auto changed=[&](const auto& point,unsigned minRed) {
                const int X=int(point[0]),Y=int(point[1]);
                for(int i=Y-2;i<=Y+2;++i)for(int j=X-2;j<=X+2;++j) {
                    if(UINT(i)>=n || UINT(j)>=n)continue;
                    auto pixel=final.at(j,i);
                    if(pixel!=base.at(j,i) && (pixel&255)>minRed)return true;
                }
                return false;
            };
            expect(changed(contact,180),"Gold contact missed a rendered control");
            expect(changed(apex,35),"Emitter detached from the near surface");
            ++tested;
            if(!folder.empty() && !bowed && curvature==P::defaultCurve) {
                const auto name="pointer-"+std::to_string(x)+"-"+std::to_string(y)+(e.position[0]<0?"-L":"-R")+".ppm";
                reserveExport(4096+3ULL*n*n);
                std::ofstream out(folder/name,std::ios::binary);
                out<<"P6\n"<<n<<' '<<n<<"\n255\n";
                for(auto& pixel:final.rgb)out.write(reinterpret_cast<const char*>(&pixel),3);
                expect(bool(out),"HUD proof output");
            }
        }
    }
    if(ratio) {
        std::printf("Native client %ux%u, out of view %u. ",w,h,outside);
        expect(tested+outside==60 && tested>=44 && panels && skills,"Incomplete native controls");
    } else expect(tested==240 && panels==96 && skills==24,"Incomplete control transitions");
    std::printf("HUD sweep: %u per-eye renders, %u panel and %u skill picks, peak centre error %.3f px.\n",
                tested,panels,skills,maxError);
}
