#include "AuditRun.h"
#include "TimingMap.h"
#include "TimingScale.h"
#include "TimingRig.h"
#include "MotionPose.h"
#include "FrameLens.h"
#include "StudyGuard.h"
#include "MotionAudit.h"
#include "ShorelineAudit.h"
#include <fstream>
#include <stdexcept>

namespace fs=std::filesystem;
using namespace vr::audit;
void expect(bool ok,const char* message) {
    if(!ok) throw std::runtime_error(message);
}
int main(int argc,char** argv) try {
    if(argc==2 && std::string(argv[1])=="--check-study-recorder") {
        expect(StudyGuard::live(),"Study recorder absent or stale");
        std::puts("Study recorder handshake OK.");
        return 0;
    }
    for(bool revolution:{false,true}) for(bool side:{false,true}) {
        auto baseline=MotionCheck::stages(revolution,side);
        expect(baseline.first==(revolution?6u:side?3u:5u) &&
               baseline.last==(revolution?8u:11u) && baseline.trace==baseline.last,
               "Default material checkpoints changed");
        for(unsigned n=0;n<=MotionCheck::snapshots;++n) {
            auto s=MotionCheck::stages(revolution,side,n);
            unsigned count=0;
            for(unsigned j=0;j<MotionCheck::snapshots;++j) count+=s.has(j);
            expect(count==2 && !s.has(0) && s.has(s.trace) &&
                   s.trace==(n && n<MotionCheck::snapshots?n:baseline.last),
                   "A trace displaced the baseline, missed its source, or exceeded its staging budget");
        }
    }
    expect(MotionCheck::canProbe(5,4800) && MotionCheck::canProbe(8,8000) &&
           MotionCheck::canProbe(10,12100) && !MotionCheck::canProbe(5,4100) &&
           !MotionCheck::canProbe(5,5900) && !MotionCheck::canProbe(0,600) &&
           !MotionCheck::canProbe(11,12900) && !MotionCheck::canProbe(~0u,0),
           "A selected lighting sample must stay strictly between its neighbours");
    for(unsigned sample:{5u,10u}) for(int offset=-200;offset<=150;offset+=10) {
        const auto h=MotionCheck::canopy(unsigned(int(MotionCheck::times[sample])+offset));
        expect(std::abs(h.yaw)<.00001f && std::abs(h.pitch-.83f)<.00001f && !h.x,
               "Canopy comparison must hold the same upward pose");
    }
    using namespace std::chrono_literals;
    // Check against SteamVR's independent projection matrix. A swapped
    // vertical sign silently inflates high-angle coverage over the ground.
    struct Angles { float l,r,u,d; };
    for(int i=0;i<2;++i) {
        const auto f=frameLenses[i].angles<Angles>();
        const float l=std::tan(f.l),r=std::tan(f.r),u=std::tan(f.u),d=std::tan(f.d);
        auto matrixClose=[](float v,float wanted) { return std::abs(v-wanted)<.00001f; };
        expect(matrixClose(2.f/(r-l),i?.69356298f:.69168091f) &&
               matrixClose((r+l)/(r-l),i?.15676248f:-.17914572f) &&
               matrixClose(2.f/(u-d),i?.68972963f:.68827456f) &&
               matrixClose((u+d)/(u-d),i?-.18911166f:-.19918394f),
               "Frame view angles no longer reproduce the measured projection");
    }
    expect(std::abs(frameLenses[1].x-frameLenses[0].x-.06403978f)<1e-6f,
           "Frame interpupillary separation changed");
    expect(!StudyGuard::recent(0,0) && !StudyGuard::recent(90,89) &&
        StudyGuard::recent(100,1850) && !StudyGuard::recent(100,1851),"Stale recorder accepted");
    float turned=0,previousYaw=0;
    for(unsigned t=0;t<=MotionCheck::duration;t+=10) {
        const auto h=MotionCheck::revolution(t);
        const float delta=std::remainder(h.yaw-previousYaw,6.2831853f);
        expect(delta>=-1e-5f && delta<.011f && std::abs(h.pitch)<.4f && !h.x,
               "Discontinuous or translated full turn");
        previousYaw=h.yaw;
        turned+=delta;
    }
    expect(std::abs(turned-6.2831853f)<.001f &&
           std::abs(MotionCheck::revolution(5900).yaw-3.14159265f)<1e-4f &&
           MotionCheck::revolution(5900).yaw==MotionCheck::revolution(6600).yaw &&
           std::abs(MotionCheck::revolution(13200).yaw)<1e-6f,
           "Full sweep skipped the rear view or failed to return");
    const auto& schedule=MotionCheck::times;
    expect(MotionCheck::skyline(5000).pitch>.65f && MotionCheck::skyline(5000).yaw<-.98f &&
           MotionCheck::skyline(10700).yaw>.98f && MotionCheck::skyline(0).pitch==0 &&
           MotionCheck::skyline(50000).pitch==MotionCheck::skyline(MotionCheck::duration).pitch,
           "Upward skyline scan does not pause over both shoulders");
    expect(MotionCheck::materials(schedule[5]).yaw==0 && MotionCheck::materials(schedule[5]).pitch==0 &&
           MotionCheck::materials(schedule[11]).yaw==0 && MotionCheck::materials(schedule[11]).pitch==.18f &&
           MotionCheck::materials(2200).yaw<-.4f && MotionCheck::materials(7200).yaw>.4f,
           "Material comparison requires two centred views with different elevation");
    MotionCheck::Pan pan;
    int count=0,turns=0;
    float minDesk=0,maxDesk=0,lateral=0.f;
    for(unsigned t=0;t<=MotionCheck::duration;t+=10) {
        const auto view=MotionCheck::head(t,true);
        expect(MotionCheck::head(t,false).x==0.f && std::abs(view.yaw)<1,"Invalid combined view");
        pan.advance(t);
        lateral=std::max(lateral,std::abs(view.x));
        minDesk=std::min(minDesk,pan.body);maxDesk=std::max(maxDesk,pan.body);
        expect(pan.advance(t).desk==0.f,"Spent a pan more than once");
        if(pan.requested) ++turns;
        if(count<int(MotionCheck::snapshots) && t>=schedule[count]) ++count;
    }
    expect(minDesk<-.19f && maxDesk>.19f && lateral>.69f && turns>90 && !pan.requested &&
        count==int(MotionCheck::snapshots) && MotionCheck::head(MotionCheck::duration,true).yaw==0 &&
        MotionCheck::deadline*1000>MotionCheck::duration,"Unbounded or inactive observer motion");
    std::puts("PASS: combined head, pan and lateral camera motion, 12 samples and one bounded end.");
    for(unsigned hold:{1450u,2610u,5530u,7620u,9760u}) for(unsigned gap:{96u,140u,186u,242u}) {
        MotionCheck::Pan delayed{};
        float shown=0;
        for(unsigned t=10;t<=MotionCheck::duration;t+=10) {
            if(t>hold && t<hold+gap) continue;
            shown+=delayed.advance(t).desk;
            expect(std::abs(shown-delayed.view)<.0001f,"Pan lost mouse motion across a display gap");
        }
    }
    unsigned full=0;
    for(unsigned i=0;i<Shoreline::count;++i) {
        const auto head=Shoreline::pose(i);
        expect(std::abs(head.x)<=.28f && std::abs(head.yaw)<=.195f &&
               std::abs(head.pitch+.195f)<.045f,"Shore motion beyond expected bounds");
        expect(Shoreline::save(i,0,"recovered") && Shoreline::save(i,0,"native-depth") &&
               Shoreline::save(i,0,"refracted-depth"),"Missing compact shore evidence");
        expect(!Shoreline::save(i,1,"native") && !Shoreline::save(i,0,"fx"),
               "Extra readback requested");
        full+=Shoreline::save(i,0,"native") && Shoreline::save(i,0,"reference-depth");
    }
    expect(full==3 && Shoreline::pose(16).x==0 && Shoreline::pose(16).pitch==Shoreline::pose(0).pitch &&
        !Shoreline::save(17,0,"recovered"),"Shore sweep did not close or exceeded its capture budget");
    std::puts("PASS: closed shore sweep, 17 depth pairs and 3 replay inputs.");
    const auto dir=fs::temp_directory_path()/("GW2VR-audit-test-"+
        std::to_string(Run::Clock::now().time_since_epoch().count()));
    expect(fs::create_directory(dir),"Test work directory already exists");
    constexpr std::time_t seconds=1'800'000'000;
    expect(!claim(dir,seconds),"Recorder armed without a request");
    const auto root=(dir/"").string();
    expect(timingScale(root.c_str(),1)==60 && !timingScale(root.c_str(),7),
           "Unexpected scale default or take outside recording plan");
    for(unsigned percent=50;percent<=100;percent+=5) {
        const auto control=dir/("scale"+std::to_string(percent)+"-01");
        std::ofstream(control)<<"";
        expect(timingScale(root.c_str(),1)==percent && timingScale(root.c_str(),2)==60,
               "Scale changed a neighbouring take");
        fs::remove(control);
    }
    std::ofstream(dir/"scale60-01")<<"";
    std::ofstream(dir/"scale100-01")<<"";
    expect(!timingScale(root.c_str(),1),"Conflicting resolutions accepted");
    fs::remove(dir/"scale60-01");fs::remove(dir/"scale100-01");
    motion::glance=true;
    expect(motion::pose(8.99).yaw==0 && motion::pose(27).yaw==0,"Unbounded glance");
    for(int i=0;i<3;++i) {
        const double start=9.+6*i, expected=i==0?60.:i==1?120.:200.;
        float peak=0;
        auto previous=motion::pose(start);
        for(int j=1;j<=6000;++j) {
            const auto head=motion::pose(start+j*.001);
            expect(std::abs(head.yaw)<.629f && !head.pitch,"Glance left intended angular sector");
            peak=std::max(peak,57295.78f*std::abs(head.yaw-previous.yaw));
            previous=head;
        }
        expect(std::abs(peak-expected)<.01 && previous.yaw==0,"Glance speed or endpoint changed");
        const auto current=motion::pose(start+.2);
        expect(motion::predict(start+.2,.06).yaw==current.yaw &&
               motion::pose(start+.26).yaw>current.yaw,"Simulator predicted an unseen start");
    }
    motion::glance=false;
    expect(motion::pose(10).yaw!=motion::glancePose(10).yaw,"Glance leaked into normal tests");
    TimingRig rig;
    const auto select=[&](std::string_view a="",std::string_view b="") {
        return rig.select([&](std::string_view key){return key==a || key==b;});
    };
    expect(select("compact","seventytwo") && rig.id==1 && rig.width==1832 && rig.height==1920 &&
           rig.hz==72 && rig.lens[0].x==-.030f,"Wrong compact profile");
    expect(select("tall","onefortyfour") && rig.id==2 && rig.width==2160 && rig.height==2400 &&
           rig.hz==144 && rig.lens[1].x==.035f,"Wrong tall profile");
    expect(!select("compact","tall") && !select("eighty","onetwenty"),"Conflicting display markers");
    expect(select("onetwenty") && rig.hz==120 && !rig.id && rig.width==3036 &&
           rig.lens[0].left==frameLenses[0].left,"Profile leaked across takes");
    expect(select() && rig.hz==90 && rig.height==3036 && rig.lens[1].x==frameLenses[1].x,
           "Missing legacy profile");
    TimingMap ordinary;
    ordinary.read(dir);
    expect(ordinary.allows(0,false),"Missing optional map file blocks an ordinary trial");
    for(const auto* bad:{"","0","-2","1 3","214.5","375 extra","4294967296","375\n1","0000000000000375"}) {
        std::ofstream(dir/"target-map.txt")<<bad;
        TimingMap invalid;
        invalid.read(dir);
        expect(!invalid.allows(invalid.target,true),"Malformed timing destination was accepted");
    }
    std::ofstream(dir/"target-map.txt")<<"375\n";
    TimingMap home;
    home.read(dir);
    fs::remove(dir/"target-map.txt");
    home.read(dir);
    expect(home.allows(375,true) && !home.allows(1509,true) && !home.allows(375,false),
           "Destination lost across trials or an old link started the test");
    for(const auto* bad:{"","1800000001","1799999819","xyz","1800000000 extra","11111111111111111111"}) {
        std::ofstream(dir/"run.once")<<bad;
        expect(!claim(dir,seconds),"Invalid or expired request started recorder");
    }
    std::ofstream(dir/"run.once")<<seconds<<'\n';
    expect(claim(dir,seconds) && !claim(dir,seconds),"Launch was not single use");
    std::ofstream(dir/"run.once")<<seconds;
    expect(!claim(dir,seconds),"Previously consumed request replayed");
    fs::remove(dir/"run.once");
    fs::remove(dir/"run-1800000000.claimed");
    const auto first=dir/"series"/"01",second=dir/"series"/"02";
    fs::create_directories(first);
    fs::create_directories(second);
    const auto touch=[](const fs::path& path){std::ofstream fp(path);};
    touch(dir/"motion-check");touch(second/"ready");
    std::ofstream(second/"run.once")<<seconds;
    expect(!claimNext(dir,2,seconds),"Implicit rearm");
    touch(dir/"route");
    expect(!claimNext(dir,2,seconds),"Previous take incomplete");
    touch(first/"complete");touch(dir/"stop");
    expect(!claimNext(dir,2,seconds),"Stop file ignored");
    fs::remove(dir/"stop");
    touch(second/"started");
    expect(!claimNext(dir,2,seconds),"Overwriting a recording");
    fs::remove(second/"started");
    expect(!claimNext(dir,1,seconds) && !claimNext(dir,17,seconds) && !claimNext(dir,2,seconds+181),
           "Out of range or expired request");
    expect(claimNext(dir,2,seconds) && !claimNext(dir,2,seconds),"Next request was not single use");
    fs::remove(second/"run-1800000000.claimed");
    fs::remove(second/"ready");fs::remove(first/"complete");
    fs::remove(first);fs::remove(second);fs::remove(dir/"series");
    fs::remove(dir/"motion-check");fs::remove(dir/"route");
    fs::remove(dir);
    Run run;
    const auto now=Run::Clock::now();
    run.begin(now);
    expect(!run.finished(now+104s) && run.finished(now+105s),"Deadline did not stop a stalled run");
    run.done=true;
    expect(run.finished(now),"Completed take kept rendering");
    run.begin(now);
    expect(!run.finished(now),"State leaked to a new run");
    const auto t0=Run::Clock::now();
    run.wait();
    for(int i=0;i<15;++i) {
        const auto before=run.next;
        run.wait();
        expect(Run::Clock::now()>=before,"Frame started ahead of the cap");
    }
    expect(Run::Clock::now()-t0>=500ms,"Recorder exceeded 30 Hz");
    std::this_thread::sleep_for(65ms);
    const auto late=Run::Clock::now();
    run.wait();
    run.wait();
    expect(Run::Clock::now()-late>=Run::interval,"Back-to-back catch-up frames");
    std::puts("PASS: one-use launch, refusal after restart, 30 Hz cap, stall and completion stop.");
    return 0;
} catch(const std::exception& error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
