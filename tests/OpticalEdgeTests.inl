// A bright slat and a distant wall do not share a depth. Smoothing the
// boundary mixes their projected colours after the depth test. Verify the
// new background, the foreground edge and three negative controls.
void edgeColours(Fixture& f) {
    const auto saved=f.frame;
    constexpr auto unorm=DXGI_FORMAT_R8G8B8A8_UNORM;
    constexpr unsigned space=17,bar=6;
    const auto mix=[](uint32_t x,uint32_t y,unsigned alpha) {
        uint32_t color=x&0xff000000;
        for(int k=0;k<24;k+=8)
            color|=(((x>>k&255)*(8-alpha)+(y>>k&255)*alpha+4)/8)<<k;
        return color;
    };
    std::vector<uint32_t> before(W*H),world(W*H);
    std::vector<float> z(W*H);
    for(int enable:{0,1,0}) {
        f.frame=saved;
        for(unsigned y=0;y<H;++y) for(unsigned x=0;x<W;++x) {
            unsigned i=y*W+x,u=x%space;
            bool foreground=u<bar;
            uint32_t front=0x00259cabu,wall=0x00503921u;
            if(y<H/3) {front=0x00cfad83u;wall=0x00273839u;}
            if(y>2*H/3) {front=0x00475f36u;wall=0x00c2a679u;}
            if(y>=90 && y<100 && foreground)front|=0x40000000u;
            before[i]=foreground?front:wall;
            world[i]=before[i];
            z[i]=foreground?.03f:.62f;
            const bool boundary=u==0 || u==bar-1 || u==bar || u==space-1;
            if(boundary && (enable || (y>=150 && y<155)))
                world[i]=mix(before[i],foreground?wall:front,2);
            // A local light, deliberately at the edge of the mesh, has
            // a colour outside the segment spanned by wall and slat.
            if(y==165 && u==bar)world[i]=0x00a04c36u;
            if(y==181 && u==bar+4)world[i]=mix(wall,front,2);
        }
        f.frame.opaqueColor=f.frame.surfaceColor=f.input(unorm,before.data());
        f.frame.world=f.input(unorm,world.data());
        f.frame.depth=f.input(DXGI_FORMAT_R32_FLOAT,z.data());
        expect(f.lit.separate(f.ctx.Get(),f.frame),"Desktop edge separation");
        ComPtr<ID3D11Resource> source;
        f.frame.world->GetResource(&source);
        auto read=f.texture(W,H,unorm,0);
        f.ctx->CopyResource(read.Get(),source.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(f.ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&mapped),"Read edge evidence");
        int residual=0,preserved=0,count=0;
        for(unsigned y:{45u,94u,150u,165u,181u,225u}) {
            const auto* row=reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(mapped.pData)+mapped.RowPitch*y);
            for(unsigned x=space;x<W-space;++x) {
                const unsigned i=y*W+x,u=x%space;
                if(world[i]==before[i])continue;
                const bool guarded=!enable || y==94 || (y==165 && u==bar) || u==bar+4;
                // Compare like colours in the recovered space. The fitted
                // global response may absorb part of the edge bias.
                for(int k=0;k<24;k+=8) {
                    int value=(row[x]>>k)&255;
                    if(guarded)preserved=std::max(preserved,std::abs(value-int((world[i]>>k)&255)));
                    else {
                        int reference=(row[x-u+(u<bar?2:bar+6)]>>k)&255;
                        residual=std::max(residual,std::abs(value-reference));
                        ++count;
                    }
                }
            }
        }
        f.ctx->Unmap(read.Get(),0);
        std::printf("Widespread mix %d, %d edge channels, peak differential %d, control change %d.\n",enable,count,residual,preserved);
        expect(!enable || (count>500 && residual<=3),"A silhouette kept the other surface's colour");
        expect(preserved<=3,"A coloured light, tagged edge or a scene without edge evidence changed");
    }
    // A moving set of evenly spaced rails. At some offsets a regular
    // grid misses every edge and incorrectly identifies a global change.
    const auto sweepingEdges=[&] {
        int highest=0,minimum=999,count=0;
        for(int offset=0;offset<19;++offset) {
            f.frame=saved;
            auto front=[=](int y){return std::fmod(float(int(2*H)+y-offset)+.5f,H/16.f)<H/48.f;};
            for(int y=0;y<int(H);++y) for(unsigned x=0;x<W;++x) {
                unsigned i=y*W+x;
                uint32_t frontColor=x<W/2?0x00259cabu:0x00cfad83u;
                uint32_t backColor=x<W/2?0x00503921u:0x00273839u;
                const bool edge=front(y-1)!=front(y) || front(y+1)!=front(y);
                z[i]=front(y)?.03f:.62f;
                before[i]=front(y)?frontColor:backColor;
                world[i]=edge?mix(before[i],front(y)?backColor:frontColor,2):before[i];
            }
            f.frame.opaqueColor=f.frame.surfaceColor=f.input(unorm,before.data());
            f.frame.world=f.input(unorm,world.data());
            f.frame.depth=f.input(DXGI_FORMAT_R32_FLOAT,z.data());
            expect(f.lit.separate(f.ctx.Get(),f.frame),"No response for moving edges");
            ComPtr<ID3D11Resource> source;
            f.frame.world->GetResource(&source);
            auto read=f.texture(W,H,unorm,0);
            f.ctx->CopyResource(read.Get(),source.Get());
            D3D11_MAPPED_SUBRESOURCE mapped{};
            check(f.ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&mapped),"Read moving edges");
            int worst=0;
            for(int y=16;y<int(H)-16;++y) for(unsigned x:{W/4,3*W/4}) {
                unsigned i=y*W+x;
                if(before[i]==world[i]) continue;
                int dy=front(y)==front(y+1)?2:-2;
                const auto at=[&](int row) {
                    auto* p=static_cast<const uint8_t*>(mapped.pData)+row*mapped.RowPitch;
                    return reinterpret_cast<const uint32_t*>(p)[x];
                };
                for(int k=0;k<24;k+=8) {
                    worst=std::max(worst,std::abs(int((at(y)>>k)&255)-int((at(y+dy)>>k)&255)));
                    ++count;
                }
            }
            f.ctx->Unmap(read.Get(),0);
            highest=std::max(highest,worst);minimum=std::min(minimum,worst);
        }
        std::printf("Moving edges, %d channels over 19 stops, worst residual ranges from %d to %d.\n",count,minimum,highest);
        expect(count>=6000 && highest<=3,"The position of the rail decided whether it left an outline");
    };
    sweepingEdges();
    f.frame=saved;
    std::puts("PASS: desktop edge mixtures, marked selection, tone and depth controls.");
}
