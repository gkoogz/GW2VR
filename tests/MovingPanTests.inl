// A separate display clock consumes the real drag controller while the
// body, gesture, turn feedback, walking and game frames move independently.
namespace replay {
static void movingPan(bool traceMotion) {
    // Relative game and pair intervals (ms) from the same open-paving
    // Lion's Arch run. No inputs, coordinates or absolute clock values.
    constexpr int gameClock[]={
        24,40,25,18,27,26,41,33,32,19,46,23,26,35,23,24,36,24,23,40,
        34,16,48,37,16,40,33,30,44,43,18,49,28,20,38,30,31,44,31,17,
        64,27,16,32,42,17,80,26,16,46,28,16,31,31,21,32,28,22,42,23,
        27,47,30,17,53,25,17,43,39,17,31,43,19,31,40,22,40,35,16,38,
        32,15,47,37,16,51,28,15,40,26,15,44,23,26,34,28,24,62,26,23,
        39,33,21,57,26,18,41,36,15,31,44,18,41,27,22,53,27,17,29,44,
        19,86,21,16,41,30,16,36,42,20,42,24,48,27,39,26,42,26,38,40,
        17,53,28,41,34,19,47,17,29,37,18,34,39,21,28,33,20,48,30,17,
        55,29,14,44,35,15,40,34,19,42,37,19,28,50,18,34,41,19,43,42,
        23,49,31,22,55,29,30,23,44,33,
    };
    constexpr int eyeClock[]={
        21,55,20,21,44,23,12,19,66,22,37,22,23,60,29,12,74,10,45,23,
        13,22,26,22,12,21,28,29,11,11,23,31,18,22,22,19,18,36,13,38,
        30,12,28,10,30,13,28,13,23,12,76,14,25,21,11,30,22,13,52,16,
        14,30,32,10,46,25,12,28,57,22,34,25,24,12,28,32,21,11,38,17,
        19,14,44,11,11,40,12,29,24,14,35,25,21,12,43,12,31,10,30,22,
        49,10,49,18,24,41,19,12,64,25,26,29,22,13,27,59,20,20,28,21,
        24,10,53,11,23,20,30,13,31,21,29,25,31,55,23,12,47,21,15,23,
        26,7,41,9,72,10,30,21,33,21,12,39,12,32,21,36,13,23,21,22,
        22,36,21,21,19,17,13,27,45,12,31,19,48,22,55,40,17,46,25,6,
        24,27,27,34,15,29,30,20,49,24,12,30,18,35,11,22,36,13,22,23,
        34,23,12,21,38,14,25,22,42,18,24,41,25,12,21,41,14,35,12,50,
        20,
    };
    FILE* f=nullptr;
    if(traceMotion && fopen_s(&f,"moving-pan.tsv","w"))throw std::runtime_error("trace file");
    if(f)std::fprintf(f,"left body seed delay t target desk bodyYaw gameYaw head pitch vel desired confirmed preview active\n");
    for(bool left:{false,true})for(int bodyHz:{51,120}) {
        std::vector<float> miss,change,speedError,settled,late,peaks,stops,bodyErrors;
        int invalid=0,still=0,opposite=0,pairs=0,rest=0,lost=0,inconsistent=0;
        for(int seed=0;seed<24;++seed)for(int delay:{0,1,2}) {
            const float rate=bodyHz==51 ? 34.f:76.f;
            const float gain=left?.2394f:.22f;
            const float base=800+seed%4*7.f;
            const auto target=[&](float ms) {
                const float t=std::clamp(ms-base,0.f,3600.f)*.001f;
                return rate*(t<.9f?t:t<2.7f?1.8f-t:t-3.6f);
            };
            std::vector<float> reference;
            for(int look=0;look<=1;++look) {
                Rig r({"uneven",30,80,0,delay,.5f,float(bodyHz),.2394f,96,bodyHz==51?33:40,seed*4,true});
                r.ui|=64;
                r.packetSize=2;
                const float initial=r.body;
                auto pose=[&](float ms)->Pose {
                    const float k=.0036f*ms+.31f*seed;
                    return look ? Pose{13*std::sin(k),-6+9*std::cos(k)}:Pose{0,-6};
                };
                int eye=0,frameEye=0,frame=0,shown=0,lastCount=0,lastTime=0;
                float velocity=0,last=0;
                int first=0;
                for(;r.previousTime<5380;++frame) {
                    r.interval=gameClock[(frame+seed*11)%std::size(gameClock)];
                    r.c.response=1-std::exp(-.022f*r.interval);
                    const int time=r.next();
                    while(eye<time) {
                        if(look && eye>400) {
                            const auto sample=r.tracker.at(1,eye);
                            if(!sample.valid)++invalid;
                            else {
                                const float desk=delta(sample.desk/rad,initial);
                                const auto dt=float(eye-lastTime);
                                const float v=(desk-last)*1000/dt;
                                const float u=eye-base;
                                const auto expected=(target(float(eye))-target(float(lastTime)))*1000/dt;
                                if(first && !shown && std::abs(desk)>.15f) {
                                    shown=eye;late.push_back(float(eye-first));
                                }
                                if((u>=200 && u<900) || (u>=1100 && u<2700) || (u>=2900 && u<3600)) {
                                    miss.push_back(std::abs(desk-target(float(eye))));
                                    speedError.push_back(std::abs(expected-v));
                                    change.push_back(std::abs(v-velocity));
                                    bodyErrors.push_back(std::abs(delta(desk,delta(r.body,initial))));
                                    ++pairs;
                                    still+=std::abs(v)<1;
                                    opposite+=v*expected<0;
                                }
                                if(u>3920) {settled.push_back(std::abs(desk));stops.push_back(std::abs(v));++rest;}
                                if(u>0)peaks.push_back(std::abs(v));
                                if(f) {
                                    auto h=pose(float(eye));
                                    std::fprintf(f,"%d %d %d %d %d %.5f %.5f %.5f %.5f %.5f %.5f %.4f %.4f %.5f %.5f %d\n",
                                        int(left),bodyHz,seed,delay,eye,target(float(eye)),desk,delta(r.body,initial),
                                        delta(r.source,initial),h[0],h[1],v,expected,delta(r.desk.yaw/rad,initial),
                                        r.control.turnOffset()/rad,int(r.control.mousePan()));
                                }
                                velocity=v;lastTime=eye;last=desk;
                            }
                        }
                        eye+=eyeClock[(++frameEye+seed*13)%std::size(eyeClock)];
                    }
                    const int count=-int(std::lround(target(float(time))/gain));
                    const int dx=count-lastCount;
                    if(dx && !first)first=time;
                    lastCount=count;
                    r.step(pose,time>=500 && time<4980,dx,time%880<440?-1:1,0,left);
                    if(!look)reference.push_back(r.body);
                    else if(reference.at(frame)!=r.body)++inconsistent;
                }
                if(look)lost+=!shown || (left?g.downs!=0:!g.downs);
                r.finish();
            }
        }
        auto q=[](auto& vals){return quantile(vals,.95f);};
        std::printf("Uneven %s %d. Pairs %d, lost %d, head influence %d, invalid %d, pauses %.2f%%, counter %.2f%%. "
                    "p95 lag %.1f ms gap %.2f deg rate error %.2f change %.2f peak %.2f, stopped %.2f deg %.2f deg/s. Body gap %.2f.\n",
            left?"left":"right",bodyHz,pairs,lost,inconsistent,invalid,100.*still/pairs,100.*opposite/pairs,
            q(late),q(miss),q(speedError),q(change),quantile(peaks,.999f),q(settled),q(stops),q(bodyErrors));
        expect(pairs>7000 && rest && !lost && !inconsistent && !invalid,"Lost combined motion");
        expect(still*1000<pairs && opposite*400<pairs && q(late)<=60.f,
            "Dropped or reversed moving drag");
        expect(q(change)<(bodyHz==51?8.f:left?11.f:16.f) &&
               q(speedError)<(bodyHz==51?9.f:left?14.f:22.f) &&
               quantile(peaks,.999f)<(bodyHz==51?80.f:160.f),"Unsteady desk velocity");
        expect(q(miss)<(bodyHz==51?1.7f:3.5f) && q(stops)<.2f &&
               q(settled)<(left?.02f:5.2f),"Moving turn felt delayed or drifted");
    }
    if(f)std::fclose(f);
}
} // namespace replay
