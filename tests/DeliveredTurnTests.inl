// Exercise both buttons and simulated delivery metadata. All state belongs
// to the in-process rehearsal. Never issue a mouse or keyboard action.
namespace replay {
static void deliveredTurn() {
    for(bool left:{false,true}) {
        std::vector<float> before,after,oldCamera,newCamera;
        unsigned holds=0,loss[2]{},divergent=0;
        float deskDelta=0,bodyDelta=0;
        for(int hz:{48,60,72}) for(int xr:{72,80,90}) for(int seed:{1,3,5})
        for(int lag:{0,1}) for(int sign:{-1,1}) {
            std::vector<std::array<float,2>> path;
            for(int route:{0,1}) {
                check(vr::LiveSwitch::set("turn-reserve",route>0),"Switch missing");
                Rig r({"turn",hz,xr,0,lag,.4f,120,.2394f,55,40,seed,true});
                r.ui|=64;
                std::deque<ViewSample> frames;
                int pos=0,i=0;
                while(r.previousTime<7800) {
                    const int t=r.next();
                    const int wait=42+(seed+9*i)%18;
                    const int prep=18;
                    while(frames.size()>1 && frames[1].ms+prep<=t-wait) frames.pop_front();
                    if(!frames.empty() && frames.front().ms+prep<=t-wait) {
                        const auto& s=frames.front();
                        r.c.age=float(t-s.ms-prep);
                        r.delivered={r.clock(s.ms+prep),s.yaw*rad,s.pitch*rad};
                    }
                    r.c.response=std::min(1.f,(t-r.previousTime)*.020f);
                    const auto pose=[&](float ms)->Pose {
                        const float a=std::clamp((ms-1200.f)*.001f,0.f,5.6f);
                        return {sign*75*std::sin(a*4.488f),8*std::sin(a*8.976f)};
                    };
                    const bool held=t>=700 && t<7100;
                    const float cycle=.001f*std::clamp(t-700,0,6400);
                    const int now=int(std::lround(90*std::sin(cycle*2.13f)+
                                                 17*std::sin(cycle*5.6f)));
                    r.step(pose,held,held?now-pos:0,held?(t%780<390?1:-1):0,0,left);
                    if(held) pos=now;
                    if(!route) path.push_back({r.body,r.desk.yaw/rad});
                    else {
                        bodyDelta=std::max(bodyDelta,std::abs(delta(path.at(i)[0],r.body)));
                        deskDelta=std::max(deskDelta,std::abs(delta(path.at(i)[1],r.desk.yaw/rad)));
                    }
                    if(t>=1400 && t<6900) {
                        check(r.delivered.at!=0,"Missing scene feedback");
                        loss[route]+=!g.hidden;
                        const auto look=r.seenDesk+r.head;
                        const auto error=std::abs(delta(frames.front().yaw,look));
                        (route?after:before).push_back(error);
                        (route?newCamera:oldCamera).push_back(std::abs(delta(r.source,look)));
                        if(route && std::abs(before[after.size()-1]-error)>.1f) ++divergent;
                    }
                    if(i%2==0) frames.push_back({t,r.source,r.pitch,r.x,r.z});
                    ++i;
                }
                r.finish();
            }
            ++holds;
        }
        std::printf("%s, %u grips. Pairs %zu changed %u. Hidden loss %u -> %u. Body %.4f desk %.4f. Source p95 %.2f -> %.2f. Delivered p50/95/99 %.2f/%.2f/%.2f -> %.2f/%.2f/%.2f.\n",
                    left?"Left":"Right",holds,after.size(),divergent,loss[0],loss[1],bodyDelta,deskDelta,
                    quantile(oldCamera,.95f),quantile(newCamera,.95f),quantile(before,.5f),quantile(before,.95f),
                    quantile(before,.99f),quantile(after,.5f),quantile(after,.95f),quantile(after,.99f));
        expect(holds==108 && after.size()==before.size() && after.size()>35000 &&
               divergent>after.size()/2,"Too few delivered samples or inactive prediction");
        expect(!loss[0] && !loss[1] && bodyDelta<.001f && deskDelta<.001f,
               "Headset lead leaked into grip, steering or desk heading");
        expect(quantile(after,.5f)<quantile(before,.5f)-1.f &&
               quantile(after,.95f)<quantile(before,.95f)-2.f &&
               quantile(after,.99f)<=quantile(before,.99f)+.05f &&
               quantile(newCamera,.95f)<24.f,"Excess camera travel or insufficient visible benefit");
    }
}
}
