// Use the production input and camera path with an independent 80 Hz
// display clock. Sweep the phase between the hand, game and strafe
// updates. Start timing on the first nonzero packet of an established
// hold. Button admission and first-packet ordering have separate tests.
namespace replay {
static void dragResponse() {
    for(const bool left:{false,true}) for(int rate:{30,60,90,120}) {
        std::vector<float> start,miss,change,brake,correction,peak,fast;
        unsigned failed=0;
        for(int sign:{-1,1})for(int lag:{0,1,2})for(int phase=0;phase<40;phase+=4) {
            Rig r({"mouse",rate,80,0,lag,std::min(1.f,20.f/rate),120,.2394f,47,40,phase,true});
            r.ui|=64;
            r.packetSize=2;
            const float gain=left?r.c.gain:.22f;
            const float initial=r.body;
            const float begin=1000.f+phase*.95f;
            auto head=[](float t)->Pose {
                const float x=std::max(0.f,t-300.f)*.005f;
                return {8+11*std::cos(x),-6+9*std::sin(x)};
            };
            // One paced sweep, an immediate reversal at constant speed,
            // a complete stop, then a faster stroke at the body limit.
            auto mouse=[](float t) {
                return .080f*std::clamp(t,0.f,500.f)-
                    .080f*std::clamp(t-500.f,0.f,500.f)+
                    .120f*std::clamp(t-1650.f,0.f,400.f);
            };
            int previous=0,screen=0,first=0;
            float displayed=0,last=0,velocity=0,worst=0,rest=0,maxSpeed=0;
            while(r.next()<4050) {
                const int time=r.next();
                while(screen*1000<time*80) {
                    const float at=float(screen++)*12.5f,t=at-begin;
                    if(at<800)continue;
                    const auto view=r.tracker.at(1,at);
                    check(view.valid,"missing eye during manual turn");
                    const float pos=sign*delta(view.desk/rad,initial);
                    const float speed=(pos-last)*80.f;
                    if(first && !displayed && pos>.20f)displayed=at;
                    if((t>=75 && t<475) || (t>=575 && t<975)) {
                        miss.push_back(std::abs(pos-mouse(t)));
                        change.push_back(std::abs(speed-velocity));
                    }
                    if(t>=500 && t<660)worst=std::max(worst,pos-40.f);
                    if(t>=1200 && t<1580)rest=std::max(rest,std::abs(speed));
                    if(t>=1750 && t<2040)fast.push_back(std::abs(pos-mouse(t)));
                    if(t>=0)maxSpeed=std::max(maxSpeed,std::abs(speed));
                    last=pos;velocity=speed;
                }
                const bool down=time>=650 && time<3350;
                const int requested=-sign*int(std::lround(mouse(time-begin)/gain));
                const int dx=down?requested-previous:0;
                if(dx && !first)first=time;
                r.step(head,down,dx,(time%850<425)?-1:1,0,left);
                previous=requested;
            }
            if(!first || !displayed || (left ? g.downs!=0:g.downs==0))++failed;
            start.push_back(displayed-first);brake.push_back(worst);
            correction.push_back(rest);peak.push_back(maxSpeed);
            r.finish();
        }
        auto q=[](auto& v){return quantile(v,.95f);};
        std::printf("%s %d Hz. Misses %u/%zu. p95 first %.1f ms, paced %.2f deg, fast %.2f deg, speed change %.2f deg/s, overshoot %.2f deg, correction %.2f deg/s, peak %.2f deg/s.\n",
            left?"Left":"Right",rate,failed,start.size(),q(start),q(miss),q(fast),q(change),
            q(brake),q(correction),q(peak));
        expect(!failed && start.size()==60,"Lost a drag");
        // These are p95 regression limits. Low cadence plus two ticks
        // of keyboard feedback is the hardest case for right steering.
        const bool slow=rate==30;
        expect(q(start)<=19.f,"First motion took too long");
        expect(q(miss)<(slow?5.8f:1.8f),"Paced drag fell behind");
        expect(q(fast)<(slow?(left?5.3f:16.8f):(left?1.8f:7.1f)),"Fast drag fell behind");
        expect(q(change)<(slow?19.f:12.f),"Steady drag speed fluctuated");
        expect(q(brake)<1.2f && q(correction)<(slow?12.f:3.f),"Reversal or stop drifted");
        expect(q(peak)<190.f,"Drag produced a sudden jump");
    }
}
} // namespace replay
