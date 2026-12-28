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
    // Relative to the game camera.
    Image draw(float yaw,float pitch,unsigned ms) {
        ++f.frame.info.sequence;f.frame.info.capturedMs+=ms;
        return repeat(yaw,pitch);
    }
    Image repeat(float yaw,float pitch) {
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
// Remembered clouds fade into the estimate during their last 40 s. With
// ages counted in whole steps of 2 s they would do so in visible steps.
void fadingSky(SteadySky& s) {
    const SteadySky::Paint clouds=[](const float* d,float* c) {
        const float n=std::sin(std::atan2(d[0],d[2])*40)*std::sin(std::asin(d[1])*40)*90;
        for(int i=0;i<3;++i) c[i]=140+n;
    };
    s.restart();
    for(int i=0;i<10;++i) {s.look(0,.3f,&clouds);s.draw(0,.35f,100);}
    constexpr float pi=3.14159f;
    s.look(pi,0,nullptr);
    for(int i=0;i<82;++i) s.draw(-pi,.35f,2400);
    Image last=s.draw(-pi,.35f,500);
    const double first=s.measure(last,nullptr).contrast;
    double change=0,end=0;
    for(int i=0;i<88;++i) {
        const auto now=s.draw(-pi,.35f,500);
        const auto m=s.measure(now,&last);
        if(std::getenv("GW2VR_SKY_SERIES")) std::printf("fade,%d,%.2f,%.3f\n",i,m.contrast,m.change);
        change=std::max(change,m.change);end=m.contrast;last=now;
    }
    std::printf("Clouds fading out: contrast %.2f to %.2f, largest step %.2f on average.\n",first,end,change);
    // Old clouds are soft, and the half faded memory is averaged over time.
    expect(first>3 && end<first*.2,"Old clouds did not fade out");
    expect(change<=3.5,"Old clouds fade out in steps");
}
// No sky was ever seen on this map and its colour is only a guess from the
// scenery. Every capture samples other pixels of it while the camera turns.
void guessedSky(SteadySky& s,unsigned captures) {
    auto hash=[](int x,int y) {
        uint32_t n=uint32_t(x)*374761393u+uint32_t(y)*668265263u;
        n=(n^(n>>13))*1274126177u;
        return n^(n>>16);
    };
    auto& f=s.f;
    auto scenery=[&](int shift) {
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
            const int u=int(x)+shift;
            const uint32_t range=hash(u/45,int(y)/30),tone=hash(u/6+7000,int(y)/6);
            f.depth[y*W+x]=.05f+.9f*(range%64)/63*(.9f+.1f*(tone%32)/31);
            f.rgb[y*W+x]=0xff000000u|(20+tone%130)|(20+(tone>>8)%130)<<8|(20+(tone>>16)%130)<<16;
        }
        f.upload();
    };
    s.restart();s.look(0,0,nullptr);
    Image last;double step=0,sum=0,before=0;
    for(unsigned i=0;i<captures;++i) {
        scenery(int(i)*7);
        const auto now=s.draw(0,1,16);
        if(i%8==3) {
            // The other eye asks for the sky of the same capture once more.
            const auto again=s.repeat(0,1);
            expect(again.rgb==now.rgb,"The guessed sky differs between the two eyes");
        }
        const auto m=s.measure(now,nullptr);
        expect(m.contrast<1 && m.mean>10,"The guessed sky is missing");
        if(std::getenv("GW2VR_SKY_SERIES")) std::printf("guess,%u,%.2f\n",i,m.mean);
        if(i) {step=std::max(step,std::abs(m.mean-before));sum+=std::abs(m.mean-before);}
        before=m.mean;last=now;
    }
    std::printf("Sky guessed from passing scenery: steps of %.2f on average, %.2f at most.\n",sum/(captures-1),step);
    // It still follows within seconds, and at once after a teleport.
    auto plain=[&](uint32_t colour) {
        std::fill(f.rgb.begin(),f.rgb.end(),colour);std::fill(f.depth.begin(),f.depth.end(),.6f);f.upload();
    };
    plain(0xffc0c0c0u);
    for(int i=0;i<6;++i) last=s.draw(0,1,2000);
    const auto later=s.measure(last,nullptr);
    plain(0xff404040u);f.frame.info.camera.position[0]=200;
    const auto moved=s.measure(s.draw(0,1,16),nullptr);
    std::printf("After 12 s below grey 192 it shows %.1f, after a teleport to grey 64 %.1f.\n",later.mean,moved.mean);
    expect(std::abs(later.mean-192)<=5 && std::abs(moved.mean-64)<=2,"The guessed sky does not follow the scenery");
    // A tiny patch of real sky between the samples beats the guess at once.
    plain(0xff404040u);
    for(UINT y=100;y<108;++y) for(UINT x=246;x<254;++x) {f.rgb[y*W+x]=0xffd0b090u;f.depth[y*W+x]=1;}
    f.upload();
    const auto patch=s.measure(s.draw(0,1,16),nullptr);
    std::printf("After a tiny patch of sky with green 176 it shows %.1f.\n",patch.mean);
    expect(std::abs(patch.mean-176)<=5,"A guess replaced the only real sky");
    expect(step<=1.01 && sum/(captures-1)<=.3,"The guessed sky flickers while the camera moves");
}
// The scene of a single capture could not be separated from its effects.
void unseparatedCapture(SteadySky& s) {
    const SteadySky::Paint clouds=[](const float* d,float* c) {
        const float n=std::sin(std::atan2(d[0],d[2])*9)*30;
        c[0]=150+n;c[1]=165+n;c[2]=200+n*.5f;
    };
    auto& f=s.f;
    auto compare=[&](const Image& a,const Image& b,const char* what) {
        double mean=0;size_t many=0;
        for(size_t i=0;i<a.rgb.size();++i) {
            const int d=std::abs(int(a.rgb[i]>>8&255)-int(b.rgb[i]>>8&255));
            mean+=d;many+=d>20;
        }
        mean/=a.rgb.size();
        const double share=100.*many/a.rgb.size();
        std::printf("%s: average change %.2f, %.2f percent by more than 20.\n",what,mean,share);
        return mean<=.5 && share<=.2;
    };
    s.restart();
    for(int i=0;i<10;++i) {s.look(0,.3f,&clouds);s.draw(0,.35f,100);}
    // The game camera looks down for so long that the directions above it
    // are only refreshed in turns. The eye still sees the horizon.
    s.look(0,-.9f,nullptr);
    for(int i=0;i<5;++i) s.draw(0,1,2400);
    for(int i=0;i<4;++i) s.draw(0,1,16);
    const auto before=s.draw(0,1,16);
    f.frame.separated=false;const auto single=s.draw(0,1,16);
    f.frame.separated=true;const auto after=s.draw(0,1,16);
    bool steady=compare(before,single,"Capture without a separated scene");
    steady=compare(before,after,"Capture after it") && steady;
    // What the game draws in front of its own sky stays visible.
    s.look(0,.3f,&clouds);s.draw(0,0,16);
    for(UINT y=100;y<140;++y) for(UINT x=240;x<280;++x) f.rgb[y*W+x]=red;
    f.upload();
    f.frame.separated=false;const auto effects=s.draw(0,0,16);f.frame.separated=true;
    expect(effects.at(260,120)==red,"The borrowed sky covered an effect");
    expect(steady,"The sky flashes in a capture without a separated scene");
}
// Real sky is seen only through small gaps between leaves, and every capture
// hits other gaps. The sky nobody sees, beside and above the game picture,
// must not change colour with them.
void skyThroughLeaves(SteadySky& s,unsigned captures) {
    auto& f=s.f;auto& v=f.frame.info;
    const auto hash=[](int x,int y) {uint32_t n=uint32_t(x)*374761393u+uint32_t(y)*668265263u;n=(n^(n>>13))*1274126177u;return n^(n>>16);};
    double most[2]{};
    for(int view=0;view<2;++view) {
        s.restart();
        double last=-1,phase=0;
        for(unsigned i=0;i<captures;++i) {
            phase+=.075;
            const float yaw=.4f*float(std::sin(phase)),S=std::sin(yaw),k=std::cos(yaw),u=std::sin(.2f),t=std::cos(.2f);
            v.camera={};v.camera.front[0]=S*t;v.camera.front[1]=u;v.camera.front[2]=k*t;
            v.camera.up[0]=-S*u;v.camera.up[1]=t;v.camera.up[2]=-k*u;
            for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
                const float a=((x+.5f)/W*2-1)*v.lens.tanX,b=(1-(y+.5f)/H*2)*v.lens.tanY;
                float d[3]{S*t+a*k-b*S*u,u+b*t,k*t-a*S-b*k*u},c[3];
                const float n=std::sqrt(d[0]*d[0]+d[1]*d[1]+d[2]*d[2]);for(float& e:d) e/=n;
                const float az=std::atan2(d[0],d[2]),el=std::asin(d[1]);
                // Cells of 0.7 degrees, one hole of two by two cells in 500.
                const int ca=int(std::floor(az/.012f)),cb=int(std::floor(el/.012f));
                const bool sky=d[1]>0 && hash(ca/2+9000,cb/2)%10000<20;
                if(sky) {
                    const float m=std::sin(az*5)*std::cos(el*6)*40+std::sin(az*17)*std::sin(el*15)*15;
                    c[0]=110+m;c[1]=145+m;c[2]=195+m*.5f;
                } else {
                    const float g=.5f+.005f*float(hash(ca,cb+500)%100);
                    c[0]=(d[1]>0?50:90)*g+15;c[1]=(d[1]>0?85:75)*g+15;c[2]=(d[1]>0?35:60)*g+15;
                }
                f.depth[y*W+x]=sky?1.f:.05f+.3f*float(hash(ca/6,cb/6+77)%64)/64;
                uint32_t p=0xff000000u;
                for(int e=0;e<3;++e) p|=uint32_t(std::clamp(std::lround(c[e]),0l,255l))<<(8*e);
                f.rgb[y*W+x]=p;
            }
            f.upload();
            const double mean=s.measure(s.draw((view?0.f:2.2f)-yaw,view?1.f:.45f,16),nullptr).mean;
            if(i>20) most[view]=std::max(most[view],std::abs(mean-last));
            last=mean;
        }
    }
    std::printf("Sky through leaves, 0.2 %% open: largest change of the unseen sky from capture to capture %.2f beside, %.2f above.\n",most[0],most[1]);
    expect(most[0]<=2 && most[1]<=2,"The unseen sky flickers when real sky shows only between leaves");
}
// Inside a gateway. The game camera, behind the player, sees one small piece of
// sky through the opening. The eye, further ahead, sees much more of it. While
// the camera swings round the player the opening slides over the sky and every
// capture samples it at other points. The sky itself never changes, so what
// the eye sees of it must not either.
void saveSky(const Image& m,const char* name);
void skyThroughAGate(SteadySky& s,unsigned captures) {
    const float sizes[]{.05f,.09f,.16f};
    double most[2][3]{},drift[3]{};
    auto& f=s.f;
    struct Restore {~Restore() {vr::LiveSwitch::set("slow-small-sky",true);}} restore;
    for(int run=0;run<6;++run) {
        const int size=run%3,slow=run/3; // first as it was before
        expect(vr::LiveSwitch::set("slow-small-sky",slow!=0),"The switch of small pieces of sky is missing");
        s.restart();
        double phase=0,low=1e9,high=0;
        Image last;
        for(unsigned i=0;i<captures;++i) {
            phase+=.1;
            const float yaw=.35f*float(std::sin(phase)),wide=sizes[size];
            const SteadySky::Paint sky=[](const float* d,float* c) {
                const float up=std::clamp(std::asin(std::clamp(d[1],0.f,1.f))/.7f,0.f,1.f);
                // Brighter towards the sun on one side, with small clouds.
                const float az=std::atan2(d[0],d[2]);
                const float glow=1+.18f*std::sin(3*az)+.05f*std::sin(az*23)*std::sin(up*17+az*7);
                c[0]=(205-80*up)*glow;c[1]=(195-35*up)*glow;c[2]=(170+10*up)*glow;
            };
            s.look(yaw,.1f,&sky);
            const auto& v=f.frame.info;
            const float S=std::sin(yaw),k=std::cos(yaw),u=std::sin(.1f),t=std::cos(.1f);
            for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
                const float a=((x+.5f)/W*2-1)*v.lens.tanX,b=(1-(y+.5f)/H*2)*v.lens.tanY;
                const float d[3]{S*t+a*k-b*S*u,u+b*t,k*t-a*S-b*k*u};
                const float n=std::sqrt(d[0]*d[0]+d[1]*d[1]+d[2]*d[2]);
                const float side=std::atan2(d[0],d[2])-.5f*yaw,up=std::asin(d[1]/n);
                // Narrower towards the top, its lower border a roof that rises to one side.
                const bool open=up>.12f+.3f*std::abs(side) && up<.12f+1.4f*wide && std::abs(side)<wide*(1.6f-up);
                if(!open) {f.rgb[y*W+x]=0xff30364au;f.depth[y*W+x]=.03f;}
            }
            f.upload();
            // The same directions in every picture: up into the opening of the eye.
            const auto m=s.draw(-yaw,.35f,60);
            // Only where the eye looks past the wall in both pictures.
            struct {double mean{},change{};} now;
            double seen=0,both=0;
            for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
                const int g=SteadySky::green(m,x,y);
                if(g<120) continue;
                now.mean+=g;++seen;
                if(!i) continue;
                const int before=SteadySky::green(last,x,y);
                if(before<120) continue;
                now.change+=std::abs(g-before);++both;
            }
            now.mean/=std::max(seen,1.);now.change/=std::max(both,1.);
            if(i>=20) {expect(seen>W*H/10,"The eye sees no sky past the gate");most[slow][size]=std::max(most[slow][size],now.change);low=std::min(low,now.mean);high=std::max(high,now.mean);}
            if(slow && std::getenv("GW2VR_SKY_SERIES")) {std::printf("%d %u %.3f %.2f %.2f\n",size,i,yaw,now.mean,now.change);char name[32];std::snprintf(name,sizeof name,"gate-%d-%02u",size,i);if(size==1 && i>=40 && i<72) saveSky(m,name);}
            last=m;
        }
        drift[size]=high-low;
    }
    std::printf("Sky through a gate, openings of 5.7, 10 and 18 degrees: largest change of the sky in the eye from capture to capture %.2f, %.2f, %.2f at once, %.2f, %.2f, %.2f slowly; range %.1f, %.1f, %.1f.\n",
        most[0][0],most[0][1],most[0][2],most[1][0],most[1][1],most[1][2],drift[0],drift[1],drift[2]);
    for(int k=0;k<3;++k) expect(most[1][k]<=1,"The whole sky flickers when the game camera sees only a small piece of it");
    // One step of 255 is the finest an eye can be shown. The smallest opening
    // gains nothing, it was as calm before. In the game the sky jumped by up to
    // 16 steps: that fault has another cause and is not shown here.
    expect(most[1][1]<=.7*most[0][1] && most[1][2]<=.7*most[0][2],"The slow entry of small sky calms nothing, or this test shows no fault");
}
// The game lays a colour curve over its finished picture. Remembered sky is kept
// without it and gets the curve that was fitted to the present scene. Inside a
// gateway hardly anything but a small piece of sky is bright: what glows on the
// walls in this scene or that bends the upper end of the fit, and all the
// remembered sky with it. Neither the sky nor the game's curve changes here.
// Two cases, as measured in the game inside a gate (40 scenes each):
// Night: the sky is painted after the solid things, so the fit, which leaves
// out what the late passes change, has almost none of it among its samples.
// Day: the sky is in the fit, but the game's curve is steeper than ours may be.
// Ours is made flatter by a factor that differs from scene to scene.
void skyUnderACurve(SteadySky& s,unsigned captures,bool day) {
    auto& f=s.f;auto& v=f.frame.info;
    const auto saved=f.frame;
    struct Restore {bool was=vr::switches::steadyCurve.on();~Restore() {vr::LiveSwitch::set("steady-curve",was);}} restore;
    struct RestoreSky {bool was=vr::switches::finishedSky.on();~RestoreSky() {vr::LiveSwitch::set("finished-sky",was);}} restoreSky;
    const auto hash=[](int x,int y) {uint32_t n=uint32_t(x)*374761393u+uint32_t(y)*668265263u;n=(n^(n>>13))*1274126177u;return n^(n>>16);};
    double most[3]{},range[3]{},apart[3]{};
    const float farther=1-.08f/v.zFar; // where the painted sky lies in the game's own depth
    for(int steady=0;steady<3;++steady) { // as before, with a curve that follows, with a sky kept finished
        expect(vr::LiveSwitch::set("steady-curve",steady==1) && vr::LiveSwitch::set("finished-sky",steady==2),"A switch of the sky is missing");
        s.restart();
        double phase=0,low=1e9,high=0;
        Image last;
        for(unsigned i=0;i<captures;++i) {
            phase+=.1;
            const float yaw=.35f*float(std::sin(phase));
            const SteadySky::Paint sky=[](const float* d,float* c) {
                const float up=std::clamp(std::asin(std::clamp(d[1],0.f,1.f))/.7f,0.f,1.f);
                c[0]=205-40*up;c[1]=195-20*up;c[2]=165+10*up;
            };
            s.look(yaw,.1f,&sky);
            const float S=std::sin(yaw),k=std::cos(yaw),u=std::sin(.1f),t=std::cos(.1f);
            std::vector<uint32_t> plain(W*H),solid(W*H,0xff000000u);
            std::vector<float> late(W*H);
            std::vector<bool> sight(W*H);
            for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
                const float a=((x+.5f)/W*2-1)*v.lens.tanX,b=(1-(y+.5f)/H*2)*v.lens.tanY;
                const float d[3]{S*t+a*k-b*S*u,u+b*t,k*t-a*S-b*k*u};
                const float n=std::sqrt(d[0]*d[0]+d[1]*d[1]+d[2]*d[2]);
                const float az=std::atan2(d[0],d[2]),side=az-.5f*yaw,up=std::asin(d[1]/n);
                const bool open=up>.12f+.3f*std::abs(side) && up<.25f && std::abs(side)<.09f*(1.6f-up);
                float glow=0,shine=0;
                if(!open) {
                    // The glow of sunlit stones around them, a little more or less in every scene.
                    shine=.10f*(float(hash(int(i),5)%1000)/1000-.5f);
                    // Painted stones in several colours, up to a good middle grey.
                    const auto h=hash(int(std::floor(az/.04f)),int(std::floor(up/.04f)));
                    f.rgb[y*W+x]=0xff000000u|(20+h%110)|((20+(h>>8)%90)<<8)|((20+(h>>16)%100)<<16);
                    f.depth[y*W+x]=.03f;
                    // Two lamps whose haze comes and goes from scene to scene.
                    glow=.05f*float(hash(int(i),7)%1000)/1000*std::exp(-60*((az-.5f)*(az-.5f)+(up+.1f)*(up+.1f)))+
                         .05f*float(hash(int(i),9)%1000)/1000*std::exp(-60*((az+.4f)*(az+.4f)+up*up));
                }
                plain[y*W+x]=f.rgb[y*W+x];
                if(open && !day) late[y*W+x]=farther;
                else solid[y*W+x]=plain[y*W+x];
                sight[y*W+x]=open;
                uint32_t p=0xff000000u;
                for(int e=0;e<3;++e) {
                    const float c=(plain[y*W+x]>>(8*e)&255)/255.f;
                    p|=uint32_t(std::clamp(std::lround(255*(c+(day?.85f*c*(1-c):.08f*c+.1f*c*(c-.5f))+glow+shine*c)),0l,255l))<<(8*e);
                }
                f.rgb[y*W+x]=p;
            }
            const auto info=v; // look() has set the camera
            f.frame=saved;f.frame.info=info;
            ++v.sequence;v.capturedMs+=60;
            f.upload();
            f.frame.separated=false;
            f.frame.opaqueColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,solid.data());
            f.frame.surfaceColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,plain.data());
            auto painted=f.input(DXGI_FORMAT_R32_FLOAT,late.data());
            expect(f.lit.separate(f.ctx.Get(),f.frame,painted.Get(),1,-.08f),"Could not separate a scene under a curve");
            // High above the wall, where only the sky is.
            const auto m=s.repeat(-yaw,.75f);
            double mean=0,change=0;
            for(UINT y=0;y<H/3;++y) for(UINT x=W/4;x<3*W/4;++x) {
                mean+=SteadySky::green(m,x,y);
                if(i) change+=std::abs(SteadySky::green(m,x,y)-SteadySky::green(last,x,y));
            }
            constexpr double n=double(H/3)*(3*W/4-W/4);
            mean/=n;change/=n;
            // What the game shows of the sky in its opening, against the eye beside it.
            double shown=0;size_t seen=0;
            for(UINT k=0;k<W*H;++k) if(sight[k]) {shown+=f.rgb[k]>>8&255;++seen;}
            shown/=std::max<size_t>(seen,1);
            if(i>=20) apart[steady]=std::max(apart[steady],std::abs(mean-shown));
            if(std::getenv("GW2VR_SKY_SERIES")) std::printf("curve %d %u %.2f %.2f\n",steady,i,mean,change);
            if(i>=20) {most[steady]=std::max(most[steady],change);low=std::min(low,mean);high=std::max(high,mean);}
            last=m;
        }
        range[steady]=high-low;
    }
    f.frame=saved;
    ++f.frame.info.generation;
    std::printf("Remembered sky under the game's colour curve by %s, largest change from capture to capture: %.2f with a curve for every scene, %.2f with a curve that follows, %.2f kept finished; range %.1f, %.1f, %.1f; farthest from the sky the game shows %.1f, %.1f, %.1f.\n",day?"day":"night",
        most[0],most[1],most[2],range[0],range[1],range[2],apart[0],apart[1],apart[2]);
    expect(most[0]>=3,"This test shows no fault");
    expect(most[2]<=1 && most[2]<=.3*most[0],"The remembered sky flickers with the colour curve of each scene");
}
// A smooth gradient retained just above the lens. A changing mix of
// timestamps at a cube knot used to leave a narrow line there.
void smoothSkyRows(SteadySky& s) {
    auto& v=s.f.frame.info;
    struct RestoreLens {Lens& target;Lens saved;~RestoreLens(){target=saved;}} restore{v.lens,v.lens};
    v.lens={1.24517f,.700408f};
    int jump=0,pulse=0;
    for(int sign:{-1,1}) {
        const SteadySky::Paint sky=[sign](const float* d,float* c) {
            const float g=sign<0?102-135*d[1]:30+145*d[1];
            c[0]=g*.7f;c[1]=g;c[2]=g+31;
        };
        s.restart();
        s.look(0,-.058f,&sky);
        for(int i=0;i<4;++i) s.draw(0,.058f,100);
        Image prev;
        for(int j=0;j<20;++j) {
            const float next=-.24f+.009f*std::sin(.13f*j);
            s.look(0,next,&sky);
            // The eye stays level while the game camera pans down.
            const auto p=s.draw(0,-next,100);
            for(unsigned y=3;y<40;++y) for(unsigned x=110;x<390;++x) {
                const int g=SteadySky::green(p,x,y);
                jump=std::max(jump,std::abs(g-SteadySky::green(p,x,y-1)));
                if(j) pulse=std::max(pulse,std::abs(g-SteadySky::green(prev,x,y)));
            }
            prev=p;
        }
    }
    std::printf("Two smooth sky gradients above the lens, maximum step %d in space and %d in time.\n",jump,pulse);
    expect(jump<=3 && pulse<=3,"A time boundary cuts across a smooth sky");
}
// Two pieces of sky seen one after the other, the second a quarter darker,
// as when the exposure or the clouds change. Seconds later the player looks
// at where they meet and at their upper border: no line may show there.
void rememberedPieces(SteadySky& s) {
    float gain=1;
    const SteadySky::Paint smooth=[&](const float* d,float* c) {
        const float g=(.6f+.3f*d[0])*gain;
        c[0]=150*g;c[1]=180*g;c[2]=230*g;
    };
    s.restart();
    for(int i=0;i<10;++i) {s.look(-.5f,.3f,&smooth);s.draw(0,.35f,100);}
    gain=.75f;
    for(int i=0;i<10;++i) {s.look(.5f,.3f,&smooth);s.draw(0,.35f,100);}
    constexpr float pi=3.14159f;
    s.look(pi,0,nullptr);
    int most[2]{};
    for(int i=0;i<50;++i) {
        const auto m=s.draw(-.285f-pi,.5f,100);
        if(i!=9 && i!=49) continue;
        int& top=most[i>9];
        for(UINT y=0;y<H/2;++y) for(UINT x=0;x+1<W;++x) {
            top=std::max(top,std::abs(SteadySky::green(m,x,y)-SteadySky::green(m,x+1,y)));
            if(y) top=std::max(top,std::abs(SteadySky::green(m,x,y)-SteadySky::green(m,x,y-1)));
        }
    }
    std::printf("Two remembered pieces of sky, one a quarter darker: largest step between neighbouring pixels %d after 1 s, %d after 5 s.\n",most[0],most[1]);
    expect(most[0]<=4 && most[1]<=4,"A remembered piece of sky ends in a line");
}
// The game camera turns steadily, nine pictures a second, and each picture
// differs a little from the one before, as exposure, clouds and the camera's
// direction do in the game. The player looks at the sky the camera has just
// left: no picture may leave its edge behind there.
// Largest step between neighbouring pixels in rows y0 to y1.
int skySteps(const Image& m,UINT y0,UINT y1) {
    int top=0;
    for(UINT y=y0;y<y1;++y) for(UINT x=0;x+1<W;++x) {
        top=std::max(top,std::abs(SteadySky::green(m,x,y)-SteadySky::green(m,x+1,y)));
        if(y>y0) top=std::max(top,std::abs(SteadySky::green(m,x,y)-SteadySky::green(m,x,y-1)));
    }
    return top;
}
void saveSky(const Image& m,const char* name) {
    const char* folder=std::getenv("GW2VR_SKY_PICTURES");
    if(!folder) return;
    std::ofstream out(std::string(folder)+"/"+name+".ppm",std::ios::binary);
    out<<"P6\n"<<m.w<<" "<<m.h<<"\n255\n";
    for(const uint32_t p:m.rgb) for(int i=0;i<3;++i) out.put(char(p>>(8*i)&255));
}
// A small high-contrast feature in an otherwise unobstructed sky. Compare
// the same world directions after the native camera has moved away. Use
// the immediate picture on this device as the reference.
void skyBeyondTheLens(SteadySky& s) {
    constexpr float pi=3.14159265f;
    const SteadySky::Paint sky=[](const float* d,float* c) {
        const float a=std::atan2(d[0],d[2])*.8f,b=std::asin(d[1])-.63f;
        const float r=.066f;
        const float w=std::clamp((r-std::hypot(a,b))/.007f,0.f,1.f)
                     *std::clamp((std::hypot(a-.013f,b-.023f)-r)/.007f,0.f,1.f);
        c[0]=14+201*w;c[1]=27+216*w;c[2]=48+207*w;
    };
    for(int edge=0;edge<2;++edge) {
        s.restart();
        s.look(0,.63f,&sky);
        Image fresh;
        for(int i=0;i<10;++i) fresh=s.draw(0,0,100);
        saveSky(fresh,"raised");
        // First look away entirely. Then lower the native view just
        // enough to put the bright shape outside, so that only part of
        // the surrounding dark sky gets a new timestamp.
        if(edge) s.look(0,-.045f,&sky);
        else s.look(pi,0,nullptr);
        int worstMatch=100,worstSpill=0;
        for(int i=0;i<64;++i) {
            const auto other=s.draw(edge?0:-pi,edge?.675f:.63f,250);
            if(i!=0 && i!=5 && i!=15 && i!=31 && i!=63) continue;
            saveSky(other,(std::string(edge?"edge-":"lowered-")+std::to_string(i)).c_str());
            int ref=0,match=0,noise=0;
            for(unsigned y=H/2-55;y<H/2+55;++y)for(unsigned x=W/2-55;x<W/2+55;++x) {
                const int original=SteadySky::green(fresh,x,y),shown=SteadySky::green(other,x,y);
                ref+=original>164;
                match+=original>164 && shown>125;
                noise+=original<40 && shown>55;
            }
            expect(ref>90,"No resolved high-contrast shape in the native sky");
            worstMatch=std::min(worstMatch,match*100/ref);
            worstSpill=std::max(worstSpill,noise);
        }
        std::printf("Retained sky detail %s, at least %d %%, at most %d bright spill pixels.\n",
                    edge?"at the edge":"after a half turn",worstMatch,worstSpill);
        expect(worstMatch>=95 && worstSpill<20,"High-contrast sky detail blurred or cut by a camera boundary");
    }
}
void skyLeftBehind(SteadySky& s) {
    float gain=1;
    const SteadySky::Paint smooth=[&](const float* d,float* c) {
        const float g=(.6f+.3f*d[0])*gain;
        c[0]=150*g;c[1]=180*g;c[2]=230*g;
    };
    s.restart();
    int most=0,rest=0;
    Image m;
    // Between the upper border of what the camera saw and the haze of the
    // horizon.
    constexpr UINT y0=140,y1=220;
    // 60 degrees a second. The eye looks 69 degrees behind the heading.
    float yaw=0;
    for(int i=0;i<27;++i) {
        yaw=i*.1164f;gain=i%2?1.f:.85f;
        s.look(yaw,0,&smooth);
        m=s.draw(-1.2f,.35f,110);
        if(i>=16) most=std::max(most,skySteps(m,y0,y1));
        if(i==24) saveSky(m,"turning");
    }
    // The turn has ended. Half a second later the eye still looks there.
    for(int i=0;i<5;++i) {s.look(yaw,0,&smooth);m=s.draw(-1.2f,.35f,110);}
    rest=skySteps(m,y0,y1);saveSky(m,"after-turn");
    std::printf("Sky left behind by a turning camera, every second picture 15 %% darker: largest step between neighbouring pixels %d while turning, %d half a second after.\n",most,rest);
    expect(most<=4 && rest<=4,"A game picture leaves its edge behind in the sky");
}
// The game camera stands still under bold clouds that cross the left edge of
// its picture, and the player looks at that edge. The picture must not end in
// a line there: not against sky nobody has seen, and not against sky that is
// remembered from a look half a minute ago, when it was a quarter darker.
// The clouds are bands by height, so a step between two pixels side by side
// is the edge and nothing else.
void cloudsAtPictureEdge(SteadySky& s) {
    float gain=1;
    const SteadySky::Paint bands=[&](const float* d,float* c) {
        const float n=55*std::clamp(2.5f*std::sin(std::asin(d[1])*24),-1.f,1.f)*gain;
        c[0]=(130+n)*gain;c[1]=(155+n)*gain;c[2]=(195+.6f*n)*gain;
    };
    auto sideways=[](const Image& m) {
        int top=0;
        for(UINT y=20;y<190;++y) for(UINT x=0;x+1<W;++x)
            top=std::max(top,std::abs(SteadySky::green(m,x,y)-SteadySky::green(m,x+1,y)));
        return top;
    };
    // Both routes of the live switch sharp-sky-edge (SkyEdge.h): on, as
    // before and the default, the picture keeps its detail up to its edge;
    // off, the sky loses its detail towards that edge.
    int most[2][2]{};
    for(int soft=0;soft<2;++soft) {
        expect(vr::LiveSwitch::set("sharp-sky-edge",!soft),"The switch of the sky's picture edge is missing");
        for(int old=0;old<2;++old) {
            s.restart();
            if(old) {
                gain=.75f;
                for(int i=0;i<10;++i) {s.look(-1.1f,.3f,&bands);s.draw(0,.35f,100);}
                gain=1;
            }
            Image m;
            for(int i=0;i<(old?250:30);++i) {s.look(0,.3f,&bands);m=s.draw(-.78f,.2f,100);}
            most[soft][old]=sideways(m);
            saveSky(m,soft?(old?"edge-soft-remembered":"edge-soft-unseen"):(old?"edge-remembered":"edge-unseen"));
        }
    }
    vr::LiveSwitch::set("sharp-sky-edge",true);
    std::printf("Clouds crossing the left edge of the game picture: largest step between pixels side by side %d against unseen sky, %d against sky remembered darker; with sharp-sky-edge off %d and %d.\n",most[0][0],most[0][1],most[1][0],most[1][1]);
    // As before the picture ends in a line (10 and 16); the limits only keep
    // it from getting worse. Off, against unseen sky the clouds end like a
    // brush stroke, and against a memory of other brightness a soft slope
    // is left: 8 where a line of 16 was.
    expect(most[0][0]<=12 && most[0][1]<=18,"The edge of the game picture cuts the clouds off harder than before");
    expect(most[1][0]<=5 && most[1][1]<=9,"The edge of the game picture cuts the clouds off in a line with sharp-sky-edge off");
}
// The camera sweeps over sky it has seen seconds ago, when that was a quarter
// darker. Nothing of the older sky may stay behind in what it sweeps, also
// not along the upper border, where a picture enters the memory only in part.
void skySweptTwice(SteadySky& s) {
    float gain=.75f;
    const SteadySky::Paint smooth=[&](const float* d,float* c) {
        const float g=(.6f+.3f*d[0])*gain;
        c[0]=150*g;c[1]=180*g;c[2]=230*g;
    };
    s.restart();
    float yaw=0;
    for(int i=0;i<27;++i) {yaw=i*.1164f;s.look(yaw,0,&smooth);s.draw(-1.2f,.35f,110);}
    // Five seconds with no sky in the game picture.
    s.look(0,-1.2f,nullptr);
    for(int i=0;i<10;++i) s.draw(0,.35f,500);
    gain=1;
    int most=0;
    Image m;
    // From above the upper border of the sweep down to the haze of the horizon.
    constexpr UINT y0=20,y1=220;
    for(int i=0;i<27;++i) {
        yaw=i*.1164f;
        s.look(yaw,0,&smooth);
        m=s.draw(-1.2f,.35f,110);
        if(i>=16) most=std::max(most,skySteps(m,y0,y1));
        if(i==24) saveSky(m,"second-turning");
    }
    for(int i=0;i<5;++i) {s.look(yaw,0,&smooth);m=s.draw(-1.2f,.35f,110);}
    const int rest=skySteps(m,y0,y1);saveSky(m,"second-after");
    // Further up, with the upper border of the sweep in the middle of the eye.
    m=s.draw(-1.2f,.6f,110);
    const int up=skySteps(m,60,240);saveSky(m,"second-up");
    std::printf("Second sweep over sky remembered a quarter darker: largest step between neighbouring pixels %d while turning, %d half a second after, %d looking further up.\n",most,rest,up);
    expect(most<=4 && rest<=4 && up<=4,"A second sweep leaves a streak of the older sky behind");
}
// Right after a half turn nothing is known of the land behind the player.
// Whatever the eye then sees below the horizon must not be left empty.
void behindAfterTurn(SteadySky& s) {
    const SteadySky::Paint sky=[](const float*,float* c) {c[0]=130;c[1]=155;c[2]=195;};
    s.restart();
    s.look(0,.3f,&sky);
    for(unsigned i=0;i<10;++i) s.draw(0,0,100);
    // The empty eye is cyan, without red. Sky has red 130 here, the ground
    // of the game picture 70: any other red is the empty eye showing through.
    size_t empty[2]{};
    const float turns[]{3.14159f,1.6f};
    for(int k=0;k<2;++k) {
        const auto m=s.draw(turns[k],-.6f,16);
        for(const uint32_t p:m.rgb) empty[k]+=int(p&255)<125 && std::abs(int(p&255)-70)>2;
        saveSky(m,k?"open-beside":"open-behind");
    }
    std::printf("Right after a turn away from the game picture: %zu and %zu of %u pixels left empty or half filled.\n",empty[0],empty[1],W*H);
    expect(empty[0]==0 && empty[1]==0,"Part of the view is empty after a quick turn");
    // A dark room. Its opening reaches down to the horizon and is 3 %, 30 %
    // or 45 % of the picture wide: the floor behind the player stays dark.
    auto& f=s.f;
    size_t lit[3]{};
    const float widths[]{.03f,.3f,.45f};
    for(int k=0;k<3;++k) {
        s.restart();
        s.look(0,.3f,&sky);
        const UINT half=UINT(W*widths[k]/2+.5f);
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x)
            if(x<W/2-half || x>=W/2+half) {f.rgb[y*W+x]=0xff141414u;f.depth[y*W+x]=.05f;}
        f.upload();
        for(unsigned i=0;i<10;++i) s.draw(0,0,100);
        for(const float turn:turns) {
            const auto m=s.draw(turn,-.6f,16);
            // The lowest third looks more than twelve degrees below the
            // horizon in both views; down to there the made-up sky has
            // always reached.
            for(UINT y=H*2/3;y<H;++y) for(UINT x=0;x<W;++x) lit[k]+=int(m.at(x,y)&255)>40;
            if(k==1) saveSky(m,turn>3?"room-behind":"room-beside");
        }
    }
    std::printf("In a dark room with an opening 3 %%, 30 %% and 45 %% wide: %zu, %zu and %zu pixels of the floor behind lit by the sky.\n",lit[0],lit[1],lit[2]);
    expect(lit[0]==0 && lit[1]==0 && lit[2]==0,"The sky behind a door lights the floor of a dark room after a quick turn");
}
// Near things stand at the side of the game picture: a dark mass with an
// outline, reaching above the horizon. The camera turns at 60 degrees a
// second, 25 pictures a second, the player looks ahead of it and around
// afterwards. Whatever the eye shows where there is sky must be sky: not
// black, not dark, not empty.
void nearThingsBeside(SteadySky& s,float direction) {
    const SteadySky::Paint clouds=[](const float* d,float* c) {
        const float a=std::atan2(d[0],d[2]),b=std::asin(d[1]);
        const float n=std::sin(a*9)*std::sin(b*11)*25;
        c[0]=130+n;c[1]=155+n;c[2]=195+n*.6f;
    };
    auto& f=s.f;
    // Fixed in the world, 34 to 63 degrees to the right, up to about 14 degrees high.
    auto thing=[](const float* d) {
        const float a=std::atan2(d[0],d[2]),b=std::asin(d[1]);
        return a>.6f && a<1.1f && b<.2f+.05f*std::sin(a*40);
    };
    auto look=[&](float yaw) {
        s.look(yaw,0,&clouds);
        const auto& v=f.frame.info;
        const float S=std::sin(yaw),k=std::cos(yaw);
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
            const float a=((x+.5f)/W*2-1)*v.lens.tanX,b=(1-(y+.5f)/H*2)*v.lens.tanY;
            float d[3]{S+a*k,b,k-a*S};
            const float n=std::sqrt(d[0]*d[0]+d[1]*d[1]+d[2]*d[2]);
            for(float& i:d) i/=n;
            if(thing(d)) {f.rgb[y*W+x]=0xff283c5au;f.depth[y*W+x]=.02f;}
        }
        f.upload();
    };
    // Darker than anything in the scene, or the empty eye (cyan, no red).
    auto wrong=[](const Image& m,UINT y1) {
        size_t n=0;
        for(UINT y=0;y<y1;++y) for(UINT x=0;x<W;++x) {
            const uint32_t p=m.at(x,y);
            const int r=p&255,g=p>>8&255,b=p>>16&255;
            n+=(r<60 && g<60 && b<60) || (r<40 && g>200 && b>200);
        }
        return n;
    };
    s.restart();
    float yaw=0;
    for(int i=0;i<25;++i) {look(0);s.draw(0,.3f,40);}
    size_t most=0,after=0;
    Image m;
    char name[64];
    // Half a turn. The eye looks up a little and 50 degrees ahead of the camera.
    for(int i=0;i<75;++i) {
        yaw=direction*.0419f*(i+1);
        look(yaw);
        m=s.draw(direction*.87f,.45f,40);
        // The thing itself is in view while the eye passes it.
        const bool passing=direction>0 && yaw+.87f>.1f && yaw+.87f<1.9f;
        if(!passing) most=std::max(most,wrong(m,H/2));
        if(i%12==11) {std::snprintf(name,sizeof name,"near-%s-turn-%02d",direction>0?"towards":"away",i);saveSky(m,name);}
    }
    // Five seconds later, looking round from where the camera stopped.
    for(int i=0;i<25;++i) {look(yaw);s.draw(0,.45f,200);}
    for(int k=0;k<8;++k) {
        m=s.repeat(k*.785f,.45f);
        const float world=yaw+k*.785f;
        const float toThing=std::remainder(world-.85f,6.28318f);
        if(std::abs(toThing)>1.3f) after=std::max(after,wrong(m,H/2));
        std::snprintf(name,sizeof name,"near-%s-after-%d",direction>0?"towards":"away",k);saveSky(m,name);
    }
    std::printf("Near things at the side of the game picture, camera turning %s them: at most %zu black or empty pixels in the sky while turning, %zu five seconds after.\n",direction>0?"towards":"away from",most,after);
    expect(most==0 && after==0,"Black or empty shapes in the sky after a turn past near things");
}
// The player stands on a ledge over a chasm. The game camera is behind the
// figure, the eye is at its head, in front of it: where the camera sees the
// figure, the eye sees the far side of the chasm. No hole in the outline of
// the figure may stay there. In a room the same rays take no sky: there the
// far background is not below the horizon.
void pastThePlayer(SteadySky& s) {
    const SteadySky::Paint sky=[](const float*,float* c) {c[0]=130;c[1]=155;c[2]=195;};
    auto& f=s.f;
    struct Count {size_t holes{},lit{};int step{};};
    auto view=[&](bool chasm,const char* name) {
        s.restart();
        Image m;
        for(int i=0;i<12;++i) {
            s.look(0,0,&sky);
            for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
                const int dx=int(x)-int(W/2),dy=int(y)-int(H/2+10);
                // Far haze below the horizon, or the floor of a room.
                if(chasm && y>=H/2) {f.rgb[y*W+x]=0xffb48c6eu;f.depth[y*W+x]=1.f;}
                // The figure, 4.5 m in front of the camera.
                if(dx*dx+dy*dy<45*45) {f.rgb[y*W+x]=0xff283c5au;f.depth[y*W+x]=.045f;}
            }
            f.upload();
            ++f.frame.info.sequence;f.frame.info.capturedMs+=40;
            auto e=pose();e.position[2]=-5;
            m=f.render(e,s.none,true,true,W,H,false,true,nullptr,false,nullptr,false,true);
        }
        saveSky(m,name);
        // Below the horizon, in the middle third. The haze has red 110, the
        // empty eye none.
        Count c;
        for(UINT y=H/2+3;y<H;++y) for(UINT x=W/3;x<2*W/3;++x) {
            c.holes+=int(m.at(x,y)&255)<60;
            // Three rows at the horizon beside the figure were sky before already.
            c.lit+=y>=H/2+6 && int(m.at(x,y)&255)>=100;
            c.step=std::max(c.step,std::abs(SteadySky::green(m,x,y)-SteadySky::green(m,x+1,y)));
        }
        return c;
    };
    const auto open=view(true,"past-player-chasm"),room=view(false,"past-player-room");
    std::printf("Far background hidden from the game camera by the player's own figure: %zu pixels left black over a chasm, largest step between neighbouring pixels %d; over the floor of a room %zu pixels in the colour of the sky.\n",open.holes,open.step,room.lit);
    expect(open.holes==0 && open.step<=4,"A black hole in the outline of the player over a chasm");
    expect(room.lit==0,"Far background was made up below the horizon without a chasm");
}
// A tower stands in the game picture. The eye has nothing on those rays (it
// stands elsewhere, or the tower is not drawn for it), so it sees the sky
// behind the tower, which the game camera has never seen. That sky should go
// on from the clouds around it, with no patch in the outline of the tower.
void skyBehindATower(SteadySky& s) {
    // The clouds can drift sideways, in radians.
    float drift=0;
    const SteadySky::Paint clouds=[&drift](const float* d,float* c) {
        const float a=std::atan2(d[0],d[2])-drift,b=std::asin(d[1]);
        const float n=std::sin(a*9)*std::sin(b*11)*25+std::sin(a*31+b*23)*14;
        c[0]=130+n;c[1]=155+n;c[2]=195+n*.6f;
    };
    auto& f=s.f;
    // 17 degrees to either side, 26 degrees high, with a cornice.
    auto tower=[](const float* d) {
        const float a=std::abs(std::atan2(d[0],d[2])),b=std::asin(d[1]);
        return a<.3f && b<(a<.22f?.45f:.38f);
    };
    // One capture and one eye picture: five metres in front of the camera,
    // past the tower, looking up a little.
    auto frame=[&](bool with) {
        s.look(0,0,&clouds);
        const auto& v=f.frame.info;
        if(with) for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
            const float a=((x+.5f)/W*2-1)*v.lens.tanX,b=(1-(y+.5f)/H*2)*v.lens.tanY;
            float d[3]{a,b,1};
            const float n=std::sqrt(d[0]*d[0]+d[1]*d[1]+d[2]*d[2]);
            for(float& k:d) k/=n;
            if(tower(d)) {f.rgb[y*W+x]=0xff283c5au;f.depth[y*W+x]=.04f;}
        }
        f.upload();
        ++f.frame.info.sequence;f.frame.info.capturedMs+=40;
        auto e=pose();e.position[2]=-5;
        e.orientation[0]=std::sin(.125f);e.orientation[3]=std::cos(.125f);
        return f.render(e,s.none,true,true,W,H,false,true,nullptr,false,nullptr,false,true);
    };
    // What is left of the clouds inside the outline of the tower.
    auto inside=[](const Image& m) {
        double sum=0,square=0;
        for(UINT y=125;y<200;++y) for(UINT x=215;x<285;++x) {
            const double g=SteadySky::green(m,x,y);
            sum+=g;square+=g*g;
        }
        constexpr double n=75*70;
        return std::sqrt(std::max(0.,square/n-sum/n*sum/n));
    };
    int step[2]{};
    double contrast[2]{};
    size_t empty=0;
    for(int with=0;with<2;++with) {
        s.restart();
        Image m;
        for(int i=0;i<25;++i) m=frame(with!=0);
        step[with]=skySteps(m,60,205);
        contrast[with]=inside(m);
        // The empty eye is cyan: black in the game.
        if(with) for(UINT y=215;y<H;++y) for(UINT x=0;x<W;++x) empty+=(m.at(x,y)&255)<40 && SteadySky::green(m,x,y)>200;
        saveSky(m,with?"tower":"tower-none");
    }
    // The game camera swings round the player with every turn of the head,
    // so what stands near it covers another part of its sky a moment later.
    // Here the whole sky was seen first, then the tower comes between. The
    // eye still looks past it. Both routes of the live switch
    // forget-hidden-sky (SkyEdge.h): on, as before and the default, the
    // clouds behind the tower are dropped after 1.6 s; off, they stay.
    // Back to what it was, also when a test throws: a run started with the
    // switch off (GW2VR_SWITCH_OFF) keeps it off for the tests that follow.
    struct Restore {
        bool was=vr::switches::forgetHiddenSky.on(),soft=vr::switches::softenKeptSky.on();
        ~Restore() {vr::LiveSwitch::set("forget-hidden-sky",was);vr::LiveSwitch::set("soften-kept-sky",soft);}
    } restore;
    // And the third route: kept, and softened where it meets the picture only
    // as far as the two differ (live switch soften-kept-sky off).
    double later[3][3]{};
    int laterStep[3][3]{},laterTop[3][3]{};
    for(int keep=0;keep<3;++keep) {
        expect(vr::LiveSwitch::set("forget-hidden-sky",!keep),"The switch of the hidden sky is missing");
        expect(vr::LiveSwitch::set("soften-kept-sky",keep<2),"The switch of the kept sky's join is missing");
        s.restart();
        Image m;
        for(int i=0;i<25;++i) m=frame(false);
        const int at[3]{12,50,125};
        const char* names[3][3]{{"tower-seen-half-second-ago","tower-seen-2s-ago","tower-seen-5s-ago"},
                                {"tower-kept-half-second-ago","tower-kept-2s-ago","tower-kept-5s-ago"},
                                {"tower-plain-half-second-ago","tower-plain-2s-ago","tower-plain-5s-ago"}};
        for(int i=1,k=0;i<=125;++i) {
            m=frame(true);
            if(k<3 && i==at[k]) {
                later[keep][k]=inside(m);
                laterStep[keep][k]=skySteps(m,118,205);laterTop[keep][k]=skySteps(m,60,118);
                saveSky(m,names[keep][k]);++k;
            }
        }
        const auto& c=later[keep];const auto& t=laterStep[keep];const auto& u=laterTop[keep];
        std::printf("Sky behind a tower that came between after the camera had seen that sky%s: contrast of the clouds inside its outline %.1f after half a second, %.1f after 2 s, %.1f after 5 s (true sky %.1f); largest step between neighbouring pixels %d, %d and %d, and %d, %d and %d in the five degrees between its top and the upper edge of the game picture.\n",keep==2?", with forget-hidden-sky and soften-kept-sky off":keep?", with forget-hidden-sky off":"",c[0],c[1],c[2],contrast[0],t[0],t[1],t[2],u[0],u[1],u[2]);
    }
    // The same with clouds that drift once the tower has come, as they do in
    // the game: the kept clouds stand still in the outline while the sky
    // round them moves on. Five seconds after, at a slow and at a fast drift.
    int driftStep[3][2]{},driftTop[3][2]{};
    for(int keep=0;keep<3;++keep) for(int fast=0;fast<2;++fast) {
        vr::LiveSwitch::set("forget-hidden-sky",!keep);
        vr::LiveSwitch::set("soften-kept-sky",keep<2);
        s.restart();
        drift=0;
        Image m;
        for(int i=0;i<25;++i) m=frame(false);
        for(int i=1;i<=125;++i) {
            drift+=(fast?1.1f:.23f)*.04f*3.14159265f/180;
            m=frame(true);
        }
        driftStep[keep][fast]=skySteps(m,118,205);driftTop[keep][fast]=skySteps(m,60,118);
        const char* names[3][2]{{"tower-seen-drift-slow","tower-seen-drift-fast"},{"tower-kept-drift-slow","tower-kept-drift-fast"},
                                {"tower-plain-drift-slow","tower-plain-drift-fast"}};
        saveSky(m,names[keep][fast]);
    }
    drift=0;
    std::printf("The same with clouds that drift after the tower came, 5 s after, at 0.23 and 1.1 degrees a second: largest step between neighbouring pixels %d and %d (%d and %d at the top); with forget-hidden-sky off %d and %d (%d and %d at the top); with soften-kept-sky off as well %d and %d (%d and %d at the top).\n",
                driftStep[0][0],driftStep[0][1],driftTop[0][0],driftTop[0][1],driftStep[1][0],driftStep[1][1],driftTop[1][0],driftTop[1][1],
                driftStep[2][0],driftStep[2][1],driftTop[2][0],driftTop[2][1]);
    vr::LiveSwitch::set("forget-hidden-sky",restore.was);
    vr::LiveSwitch::set("soften-kept-sky",restore.soft);
    // Kept and softened only as far as it differs, clouds at rest: the sky
    // behind the tower is the true sky (4), also above the tower (5). With
    // clouds that drifted it must not be a cut-out (42 and 47 unsoftened).
    for(int k=0;k<3;++k) expect(laterStep[2][k]<=6 && laterTop[2][k]<=6 && later[2][k]>=12,"Kept sky shows the outline of the thing that hides it though both are the same sky");
    expect(driftStep[2][0]<=10 && driftStep[2][1]<=20,"Kept clouds are a cut-out in the outline of the hiding thing when the sky has drifted on");
    // The other two routes above the tower, as measured: 8, 5, 5 and 20.
    for(int k=0;k<3;++k) expect(laterTop[0][k]<=10 && laterTop[1][k]<=22,"A line above a thing that came between");
    // The default is not cured: a flat patch in the outline of the tower
    // from 1.6 s on (2.9 of 14.4), with a flat band along it first.
    expect(later[1][0]>=12 && later[1][1]>=12 && later[1][2]>=12,"Clouds the camera saw a moment ago are lost behind a thing that came between");
    // Not cured on either route: where the tower nearly reaches the upper
    // edge of the game picture the join is a line (20), and 11 at its cornice.
    expect(laterStep[1][0]<=12 && laterStep[1][1]<=12 && laterStep[1][2]<=12,"The outline of a thing that came between is a line in the sky behind it");
    std::printf("Sky behind a tower that only the game camera sees: contrast of the clouds inside its outline %.1f, of the same sky without the tower %.1f; largest step between neighbouring pixels %d and %d; %zu pixels of the ground behind it left empty.\n",contrast[1],contrast[0],step[1],step[0],empty);
    // Not cured: a soft patch in the outline of the tower lies inside the
    // clouds, as in the game on 24 December, and the ground behind the tower
    // is empty. The limit only keeps a line from forming along the outline.
    expect(step[1]<=8,"The outline of a tower in the game picture is a line in the sky behind it");
}
// Keep the full command for desk comparisons. CTest also exercises the
// hardware in four bounded runs, each with its own D3D fixture.
enum class SkyGroup { All, Motion, Edges, Curve, Occlusion };
void steadySky(Fixture& f,bool full,SkyGroup group=SkyGroup::All) {
    const auto saved=f.frame;
    SteadySky s(f);
    // Collect every failure, a single run then shows all of them.
    std::string failed;
    unsigned stage=0;
    auto run=[&](auto&& test) {
        const auto begin=GetTickCount64();
        try {test();}
        catch(const std::exception& e) {failed+=(failed.empty()?"":" | ")+std::string(e.what());}
        std::printf("Sky case %u took %llu ms.\n",++stage,GetTickCount64()-begin);
        std::fflush(stdout);
    };
    if(group==SkyGroup::All || group==SkyGroup::Motion) {
        run([&]{agedSkyDetail(s,false,full?500:2100,full?190000:96000);});
        run([&]{agedSkyDetail(s,true,full?500:2100,full?190000:96000);});
        run([&]{skyWhileTurning(s,full?360:70);});
        run([&]{skyBesideDriftingClouds(s,full?900:220);});
        run([&]{guessedSky(s,full?300:40);});
    }
    if(group==SkyGroup::All || group==SkyGroup::Edges) {
        run([&]{skyThroughLeaves(s,full?160:90);});
        run([&]{skyThroughAGate(s,full?160:90);});
    }
    if(group==SkyGroup::All || group==SkyGroup::Curve) {
        run([&]{skyUnderACurve(s,full?160:80,false);});
        run([&]{skyUnderACurve(s,full?160:80,true);});
    }
    if(group==SkyGroup::All || group==SkyGroup::Edges) {
        run([&]{smoothSkyRows(s);});
        run([&]{rememberedPieces(s);});
        run([&]{skyBeyondTheLens(s);});
        run([&]{skyLeftBehind(s);});
        run([&]{skySweptTwice(s);});
        run([&]{cloudsAtPictureEdge(s);});
    }
    if(group==SkyGroup::All || group==SkyGroup::Occlusion) {
        run([&]{skyBehindATower(s);});
        run([&]{behindAfterTurn(s);});
        run([&]{pastThePlayer(s);});
        run([&]{nearThingsBeside(s,1);});
        run([&]{nearThingsBeside(s,-1);});
        run([&]{unseparatedCapture(s);});
        if(full) run([&]{fadingSky(s);});
    }
    if(group==SkyGroup::All || group==SkyGroup::Edges) {
        // Last, because it cannot be undone: a device that cannot filter ages.
        run([&]{
            expect(f.lit.withoutSkyAges(),"The ages were not in use before");
            std::puts("Without the ages:");
            if(full) agedSkyDetail(s,false,500,190000);
            agedSkyDetail(s,true,full?500:2100,full?190000:40000);
        });
    }
    f.frame=saved;
    expect(failed.empty(),failed.c_str());
    switch(group) {
    case SkyGroup::All: std::puts("PASS: remembered, drifting, fading, guessed and borrowed sky stay steady.");break;
    case SkyGroup::Motion: std::puts("PASS: sky age, motion and drift.");break;
    case SkyGroup::Edges: std::puts("PASS: skyline, small openings and fallback without ages.");break;
    case SkyGroup::Curve: std::puts("PASS: remembered sky under changing exposure by day and night.");break;
    case SkyGroup::Occlusion: std::puts("PASS: occlusion, disocclusion and fading.");break;
    }
}
