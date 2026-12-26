// The two clocks are independent. Reproduce the shape of a slow half
// second during a real turn, without any captured world or player data.
// Times are rounded to ms. The middle column is the last published pose
// time relative to the first sample. Repeated poses and repeated game
// ticks are different events.
struct IrregularTurn {
    struct Sample {int ms,pose,tick;};
    static constexpr Sample burst[]={
        {0,0,0},{32,0,1},{71,66,2},{96,77,2},{142,133,4},
        {190,189,5},{232,232,6},{269,254,7},{297,287,7},{330,320,9},
        {361,353,10},{382,364,10},{421,408,12},{442,430,12},{467,463,14}
    };
    int actions{},saturated{},sameTick{},samePose{};
    double maxLive{},maxDelivered{},peakStop{},rest{};
};

// Evolve camera motion in response to the actual commands. Do not feed
// old recorded camera positions back into a different controller.
IrregularTurn irregular(bool slow,int side,double stop=2200.,double deg=.2394,double blend=50.) {
    IrregularTurn result;
    constexpr double home=172*rad;
    const double scale=deg*rad;
    HeadSampleFeed feed;
    feed.enable(true);
    const auto ticket=feed.ticket();
    CameraDrive drive;
    auto angle=[&](double t) {
        const double u=std::clamp((std::min(t,stop)-1020.)/3200.,0.,1.);
        return side*176*rad*(1-std::cos(2*pi*u));
    };
    auto stamp=[](int t) {return origin+uint64_t((t*8+5)/125)*125/8;};
    double cam=0,pending=0;
    int lastTick=-1,lastPose=-1,feedback=-1;
    std::deque<vr::SceneClock::Sample> delivered;
    auto step=[&](int ms,int pose,int tick,bool focus) {
        if(lastPose!=pose) {
            const double a=.5*angle(pose);
            feed.publish(ticket,stamp(pose),0,0,float(std::sin(a)),0,float(std::cos(a)),
                         1000000000ll+pose*1000000ll);
        }
        const auto h=feed.read();
        const auto now=stamp(ms);
        if(!ms) {
            check(drive.start(home,home,0.,-scale,-scale,now,h),"Irregular drive did not start");
            drive.filtered=drive.x.calibrated=drive.y.calibrated=true;
        }
        if(lastTick!=tick) {
            const double change=pending*std::min(1.,(ms-feedback)/blend);
            pending-=change;
            cam+=change;
            feedback=ms;
            delivered.push_back({now,float(CameraDrive::wrap(home+cam)),0});
        }
        constexpr double age=87.;
        while(delivered.size()>1 && delivered[1].at+age<=now) delivered.pop_front();
        const auto packet=delivered.front().at+age<=now?delivered.front():vr::SceneClock::Sample{};
        const auto motion=drive.update(h,now,100+tick,CameraDrive::wrap(home+cam),0.,home,age,0.,
                                       50.+.001*ms,packet);
        if(motion.failure)
            std::fprintf(stderr,"Lost camera at %d ms, gain %.3f, blend %.1f: %s\n",ms,deg,blend,motion.failure);
        check(!motion.failure && !motion.foreign && !motion.dy,"Bad motion under irregular feedback");
        if(lastTick==tick || pose==lastPose) check(!motion.dx,"Repeated feedback sent a command");
        check(std::abs(motion.dx)<=48 && std::abs(drive.x.pending)<=13.9001*rad,
              "Irregular command exceeded budget");
        pending-=motion.dx*scale;
        if(focus) {
            result.actions+=motion.dx!=0;
            result.saturated+=std::abs(motion.dx)==48;
            result.sameTick+=lastTick==tick;
            result.samePose+=pose==lastPose;
        }
        lastTick=tick;
        lastPose=pose;
        if(ms>=1600 && ms<=2450) {
            result.maxLive=std::max(result.maxLive,side*(angle(ms)-cam)/rad);
            result.maxDelivered=std::max(result.maxDelivered,side*(angle(ms+age)-cam)/rad);
        }
        if(ms>=stop) {
            result.peakStop=std::max(result.peakStop,side*(cam-angle(stop))/rad);
            result.rest=std::abs(cam-angle(stop))/rad;
        }
    };
    for(int i=0;i<80;++i) step(20*i,20*i,i,false);
    for(int i=0;i<15;++i) {
        auto v=IrregularTurn::burst[i];
        step(1600+v.ms,1600+(slow?v.pose:v.ms),80+(slow?v.tick:i),true);
    }
    for(int i=0;i<75;++i) step(2090+20*i,2090+20*i,95+i,false);
    return result;
}

void interruptedTurn() {
    check(LiveSwitch::set("turn-reserve",false),"Unknown switch");
    for(int side:{-1,1}) {
        const auto a=irregular(false,side),b=irregular(true,side);
        std::printf("Repeat feedback %d: %d ticks, %d poses, %d commands, %d saturated. Live %.2f -> %.2f, delivered %.2f -> %.2f, residual %.3f.\n",
                    side,b.sameTick,b.samePose,b.actions,b.saturated,a.maxLive,b.maxLive,
                    a.maxDelivered,b.maxDelivered,b.rest);
        check(!a.sameTick && !a.samePose && b.sameTick==4 && b.samePose==1 &&
              b.actions<=10 && b.rest<.5,"Irregular cadence did not exercise all gates");
        check(b.saturated>=6 && b.maxDelivered>a.maxDelivered+10.,
              "Irregular baseline did not reproduce the camera deficit");
    }
}
