// Every direction keeps its colour here, so whatever an eye sees change in
// the remembered sky from one capture to the next is flicker of our own.
struct SteadySky {
    using Paint=std::function<void(const float*,float*)>;
    Fixture& f;
    std::vector<float> none=std::vector<float>(W*H);
    explicit SteadySky(Fixture& fixture):f(fixture) {
        auto& v=f.frame.info;
        f.frame.separated=true;
        v.sequence=9000;v.capturedMs=80000000;v.map=15;v.lens={1,.6f};
        restart();
    }
    void restart() {++f.frame.info.generation;}
    void look(float yaw,float pitch,const Paint* paint) {
        auto& v=f.frame.info;
        const float s=std::sin(yaw),k=std::cos(yaw),u=std::sin(pitch),t=std::cos(pitch);
        v.camera={};
        v.camera.front[0]=s*t;v.camera.front[1]=u;v.camera.front[2]=k*t;
        v.camera.up[0]=-s*u;v.camera.up[1]=t;v.camera.up[2]=-k*u;
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
            const float a=((x+.5f)/W*2-1)*v.lens.tanX,b=(1-(y+.5f)/H*2)*v.lens.tanY;
            float d[3]{s*t+a*k-b*s*u,u+b*t,k*t-a*s-b*k*u},c[3]{70,70,70};
            const float n=std::sqrt(d[0]*d[0]+d[1]*d[1]+d[2]*d[2]);
            for(float& i:d) i/=n;
            const bool sky=paint && d[1]>0;
            if(sky) (*paint)(d,c);
            f.depth[y*W+x]=sky?1.f:.3f;
            uint32_t p=0xff000000u;
            for(int i=0;i<3;++i) p|=uint32_t(std::clamp(std::lround(c[i]),0l,255l))<<(8*i);
            f.rgb[y*W+x]=p;
        }
        f.upload();
    }
    // Relative to a level game camera.
    Image draw(float yaw,float pitch,unsigned ms) {
        ++f.frame.info.sequence;f.frame.info.capturedMs+=ms;
        auto e=pose();
        const float a=-yaw/2,b=pitch/2;
        e.orientation[0]=std::cos(a)*std::sin(b);e.orientation[1]=std::sin(a)*std::cos(b);
        e.orientation[2]=-std::sin(a)*std::sin(b);e.orientation[3]=std::cos(a)*std::cos(b);
        return f.render(e,none,true,true,W,H,false,true,nullptr,false,nullptr,false,true);
    }
    static int green(const Image& m,UINT x,UINT y) {return m.at(x,y)>>8&255;}
    struct Look {double mean{},contrast{},change{},block{};int pixel{};};
    static Look measure(const Image& m,const Image* last) {
        constexpr UINT x0=80,x1=400,y0=40,y1=200,cell=32;
        Look r;double square=0;
        for(UINT y=y0;y<y1;y+=cell) for(UINT x=x0;x<x1;x+=cell) {
            double moved=0;
            for(UINT j=y;j<y+cell;++j) for(UINT i=x;i<x+cell;++i) {
                const int g=green(m,i,j);
                r.mean+=g;square+=double(g)*g;
                if(!last) continue;
                const int d=std::abs(g-green(*last,i,j));
                moved+=d;r.pixel=std::max(r.pixel,d);
            }
            r.change+=moved;r.block=std::max(r.block,moved/(cell*cell));
        }
        constexpr double n=(x1-x0)*(y1-y0);
        r.mean/=n;r.change/=n;
        r.contrast=std::sqrt(square/n-r.mean*r.mean);
        return r;
    }
};
// The game camera sees clouds and turns away. The player goes on looking
// at them until shortly before the memory fades out.
void agedSkyDetail(SteadySky& s,bool sweep,unsigned ms,unsigned until) {
    const SteadySky::Paint clouds=[](const float* d,float* c) {
        const float a=std::atan2(d[0],d[2]),b=std::asin(d[1]);
        const float n=std::sin(a*60)*std::sin(b*60)*30+std::sin(a*23+1)*std::cos(b*17)*20;
        c[0]=130+n;c[1]=155+n;c[2]=195+n*.6f;
    };
    s.restart();
    constexpr float pi=3.14159f;
    // Either at one time, or over twelve seconds from one side to the other.
    const unsigned seen=sweep?40:10,each=sweep?300:100;
    for(unsigned i=0;i<seen;++i) {
        const float yaw=sweep?(i+.5f)/seen*2-1:0;
        s.look(yaw,.3f,&clouds);s.draw(-yaw,.35f,each);
    }
    s.look(pi,0,nullptr);
    Image last;
    double low=1e9,high=0,change=0,block=0;int pixel=0;unsigned flips=0;
    // Settled after the first twelve seconds, before the fade at 200 s.
    for(unsigned t=ms;t<until;t+=ms) {
        const auto now=s.draw(-pi,.35f,ms);
        const auto m=s.measure(now,last.rgb.empty()?nullptr:&last);
        if(t>=12000) {
            low=std::min(low,m.contrast);high=std::max(high,m.contrast);
            change=std::max(change,m.change);block=std::max(block,m.block);
            pixel=std::max(pixel,m.pixel);flips+=m.change>.5;
        }
        if(std::getenv("GW2VR_SKY_SERIES")) std::printf("%s,%.1f,%.2f,%.3f,%.3f,%d\n",sweep?"sweep":"still",t*.001,m.contrast,m.change,m.block,m.pixel);
        last=now;
    }
    std::printf("%s clouds from 12 to %u s after they were seen: contrast %.2f to %.2f, largest change %.2f on average, "
                "%.2f in a block, %d in a pixel, %u captures with a jump.\n",sweep?"Swept":"Still",until/1000,low,high,change,block,pixel,flips);
    if(!sweep) expect(high-low<.5,"Remembered clouds flip between sharp and blurred");
    expect(!flips && block<=3,"Remembered clouds change from capture to capture");
}
// A slow turn below a smooth sky, with the head at rest in the world.
void skyWhileTurning(SteadySky& s,unsigned captures) {
    const SteadySky::Paint smooth=[](const float* d,float* c) {
        const float g=.5f+.5f*d[0];
        c[0]=60+150*g*(1-.6f*d[1]);c[1]=80+130*g*(1-.6f*d[1]);c[2]=130+100*g*(1-.5f*d[1]);
    };
    s.restart();
    Image last;unsigned jumps=0;int top=0;double mean=0;
    for(unsigned i=0;i<captures;++i) {
        const float yaw=i*.0043633f;
        s.look(yaw,0,&smooth);
        const auto now=s.draw(.8f-yaw,1.1f,16);
        int most=0;
        if(i) for(size_t k=0;k<now.rgb.size();++k) {
            const int d=std::abs(int(now.rgb[k]>>8&255)-int(last.rgb[k]>>8&255));
            most=std::max(most,d);mean+=d;
        }
        if(std::getenv("GW2VR_SKY_SERIES")) std::printf("turn,%u,%d\n",i,most);
        top=std::max(top,most);jumps+=most>=3;
        last=now;
    }
    std::printf("Turn of a quarter degree per capture: average change %.3f, largest %d, %u of %u captures reach 3.\n",
                mean/(double(W)*H*(captures-1)),top,jumps,captures);
    expect(top<=2,"The sky overhead changes in steps while the game camera turns");
}
// Clouds drift at an even overall brightness and the camera sweeps to and
// fro. The sky behind the player must not follow every cloud.
void skyBesideDriftingClouds(SteadySky& s,unsigned captures) {
    float shift=0;
    const SteadySky::Paint moving=[&](const float* d,float* c) {
        const float a=std::atan2(d[0],d[2])+shift,b=std::asin(d[1]);
        const float n=std::sin(a*5)*std::cos(b*6)*55;
        c[0]=130+n;c[1]=155+n;c[2]=195+n*.6f;
    };
    s.restart();
    for(int i=0;i<30;++i) {const float yaw=3.14159f+(i-15)*.06f;s.look(yaw,.2f,&moving);s.draw(3.14159f-yaw,.45f,200);}
    Image last;
    double low=1e9,high=0,step=0,change=0;double before=0;
    for(unsigned i=0;i<captures;++i) {
        shift+=.0004f;
        const float yaw=.6f*std::sin(i*.02f);
        s.look(yaw,.2f,&moving);
        const auto now=s.draw(3.14159f-yaw,.45f,100);
        const auto m=s.measure(now,last.rgb.empty()?nullptr:&last);
        if(i) {step=std::max(step,std::abs(m.mean-before));change=std::max(change,m.change);}
        if(std::getenv("GW2VR_SKY_SERIES")) std::printf("drift,%.1f,%.2f,%.3f,%.3f\n",(i+1)*.1,m.mean,m.change,m.block);
        low=std::min(low,m.mean);high=std::max(high,m.mean);
        before=m.mean;last=now;
    }
    std::printf("Sky behind, clouds drifting in front: brightness %.1f to %.1f, largest step %.2f, average change of a pixel %.2f.\n",
                low,high,step,change);
    expect(step<=.6 && change<=.8,"Remembered sky pulses with passing clouds");
}
void steadySky(Fixture& f,bool full) {
    const auto saved=f.frame;
    SteadySky s(f);
    // Collect every failure, a single run then shows all of them.
    std::string failed;
    auto run=[&](auto&& test) {try {test();} catch(const std::exception& e) {failed+=(failed.empty()?"":" | ")+std::string(e.what());}};
    run([&]{agedSkyDetail(s,false,full?500:2100,full?190000:96000);});
    run([&]{agedSkyDetail(s,true,full?500:2100,full?190000:96000);});
    run([&]{skyWhileTurning(s,full?360:70);});
    run([&]{skyBesideDriftingClouds(s,full?900:220);});
    f.frame=saved;
    expect(failed.empty(),failed.c_str());
    std::puts("PASS: remembered clouds, a slow turn and drifting clouds stay steady.");
}
