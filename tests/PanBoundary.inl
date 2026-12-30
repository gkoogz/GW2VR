// Regression for the displayed desk angle, downstream of capture. Use the
// production count conversion, desk commit and track with separate clocks.
// This fixture never creates a window, a device, a hook or an input event.
namespace replay::pan_boundary {
float degrees(float a,float b) {return std::remainder(a-b,vr::SplitTurn::whole)/rad;}
struct Stroke {
    vr::CameraTrack track;
    vr::DeskTurn desk;
    int sign;
    uint64_t tick{};
    double last{};
    float cameraX{};
    Stroke(int direction,double period,int counts=18):sign(direction) {
        // The seven large strokes cross the +/-pi seam in either direction.
        desk.yaw=desk.previous=170.f*sign*rad;
        post(1000,0,false);
        for(int i=1;i<=7;++i)post(1000+i*period,counts,true);
    }
    void post(double t,int counts,bool held,uint64_t generation=1,bool teleport=false) {
        const float front[]{-std::sin(desk.yaw),0,std::cos(desk.yaw)};
        const float feet[]{.003f*float(t-1000)+(teleport?8.f:0.f),0,0};
        cameraX=feet[0]-14.f*front[0];
        const float camera[]{cameraX,1.9f,-14.f*front[2]};
        const auto dx=vr::SplitTurn::strokeAngle(-sign*counts,.22f);
        const auto output=desk.present(vr::DeskDrag::FreeLook,front,dx,0,held);
        track.record(generation,t,camera,output.angle,.4f,.6f,feet,++tick,front,output.pan);
        last=t;
    }
    vr::TrackedView read(double t,uint64_t generation=1) const {
        const auto v=track.at(generation,t);
        check(v.valid && v.sourceTick==tick && v.hasFeet && v.arm.valid &&
              std::isfinite(v.desk),"pan observation missing or stale");
        return v;
    }
};
// Changing arrival by 20 microseconds must not change which correction
// the player gets. Compare identical eye deadlines, never packet ages.
void held(int sign,double period) {
    float worst=0;
    int cases=0;
    for(const double gap:{30.,65.,2.2*1.3*period})for(int n:{0,1,-1,18,-18,36}) {
        Stroke a(sign,period),b(sign,period);
        const double t=a.last+gap;
        a.post(t-.01,n,true);
        b.post(t+.01,n,true);
        check(a.desk.yaw==b.desk.yaw,"phase changed the measured desk");
        float peak=0;
        for(double elapsed:{12.5,25.,37.5,50.,62.5,75.,87.5}) {
            const auto x=a.read(t+elapsed),y=b.read(t+elapsed);
            check(x.turn.clock==1000 && y.turn.clock==1000 &&
                  x.turn.dragging && y.turn.dragging && x.turn.steering() && y.turn.steering(),
                  "continuous grip lost its identity");
            peak=std::max(peak,std::abs(degrees(x.desk,y.desk)));
        }
        if(peak>=.05f)std::printf("held gap %.2f ms, counts %d, peak %.4f deg\n",gap,n,peak);
        expect(peak<.05f,"tiny arrival difference split the held trajectory");
        worst=std::max(worst,peak);
        ++cases;
    }
    std::printf("held sign %d, cadence %.0f ms, %d pairs, worst %.5f deg\n",sign,period,cases,worst);
}
// All start from the same established stationary grip. A fourth count
// used to move *less* than three at both of these next-eye deadlines.
void fromRest(int sign,double period) {
    for(const double elapsed:{8.,12.5}) {
        float prior=0;
        for(int n:{0,1,2,3,4}) {
            Stroke s(sign,period,0);
            const float start=s.desk.yaw;
            s.post(s.last+period,n,true);
            const float shown=sign*degrees(s.read(s.last+elapsed).desk,start);
            check(std::abs(sign*degrees(s.desk.yaw,start)-.22f*n)<.001f,"bad small count");
            if(n==0)expect(std::abs(shown)<.001f,"still grip moved");
            else {
                if(shown<=prior)std::printf("from rest %.0f ms +%.1f ms sign %d count %d %.4f -> %.4f deg\n",
                                             period,elapsed,sign,n,prior,shown);
                expect(shown>prior,"extra count reduced the immediate response");
                if(n==1 && elapsed==12.5)expect(shown>.1f,"first count held back");
            }
            prior=shown;
        }
    }
}
enum class Exit {Release,World,Teleport,Cut,Changed};
// A late release may finish the old *display* correction, but it grants no
// permission to steer the old pair. Pose, tick and identity belong to now.
void leave(int sign,double period,double gap,Exit why) {
    Stroke s(sign,period);
    const auto t=s.last+gap;
    const auto old=s.read(t);
    vr::PairTurn pair;
    check(pair.forDisplay(1,old.turn,old,true).valid,"missing prior steering witness");
    const bool release=why==Exit::Release;
    const int counts=why==Exit::Cut ? 150 : why==Exit::Changed ? 1 : 0;
    const uint64_t world=why==Exit::World ? 2:1;
    s.post(t,counts,false,world,why==Exit::Teleport);
    const auto now=s.read(t,world),rest=s.read(t+100,world);
    const float jump=std::abs(degrees(now.desk,old.desk));
    check(std::abs(degrees(old.desk,s.desk.yaw))>.1f,"exit has no angular separation");
    if(release) {
        if(jump>.001f)std::printf("release sign %d, cadence %.0f ms, gap %.2f ms, jump %.4f deg\n",
                                  sign,period,gap,jump);
        expect(jump<.001f,"release snapped to the measured heading");
    } else expect(std::abs(degrees(now.desk,s.desk.yaw))<.001f,"cut inherited a forecast");
    expect(!now.turn.dragging && std::abs(degrees(rest.desk,s.desk.yaw))<.001f,
           "release kept dragging or failed to settle");
    if(why==Exit::World)expect(!s.track.at(1,t).valid,"old generation survived");
    if(gap>65 || !release) {
        expect(now.turn.clock==t && now.turn.drag==0 && !now.turn.steering() &&
               !old.turn.meets(now.turn) && now.turn.advance(12.5f)==0 &&
               !pair.forDisplay(1,old.turn,now,true).valid,"old pair retained steering");
        expect(now.position[0]==s.cameraX,"display correction replayed an old pose");
        if(release) {
            s.post(t+period,-1,true);
            const auto restart=s.read(s.last+12.5);
            expect(restart.turn.dragging && restart.turn.steering() &&
                   !old.turn.meets(restart.turn) && !pair.forDisplay(1,old.turn,restart,true).valid &&
                   pair.forDisplay(2,restart.turn,restart,true).valid,"new grip used the wrong identity");
        }
    }
}
void run() {
    for(int sign:{-1,1})for(double period:{20.,25.}) {
        held(sign,period);
        fromRest(sign,period);
        for(double gap:{64.99,65.,65.01,80.,99.99,100.})leave(sign,period,gap,Exit::Release);
        for(auto why:{Exit::World,Exit::Teleport,Exit::Cut,Exit::Changed})leave(sign,period,65.01,why);
        Stroke expired(sign,period);
        const auto t=expired.last+100.01;
        expect(!expired.track.at(1,t).valid,"stale pose still valid");
        expired.post(t,0,false);
        const auto fresh=expired.read(t);
        expect(fresh.turn.clock==t && !fresh.turn.steering() &&
               std::abs(degrees(fresh.desk,expired.desk.yaw))<.001f,"expired prediction reused");
    }
}
} // namespace replay::pan_boundary
