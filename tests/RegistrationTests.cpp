#include <cstring>
#include "SceneryCatalog.h"
#include "AnimationFrame.h"
#include "HudTrack.h"
#include "SceneGate.h"
#include <random>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <string>
using namespace vr;
using namespace vr::scenery;
namespace {
void expect(bool value,const char* text) {if(!value) throw std::runtime_error(text);}
WalkAvatar avatar{{-60.f,20.f,360.f},true};
ClipSource clip{{1.24517f,.7004084f},39.37f,1.00008f,-3.15f};
good_render::Camera orbit(float yaw,float pitch) {
    good_render::Camera c{};
    c.aspect=16.f/9.f;c.fov=2*std::atan(clip.lens.tanY);
    c.projection[0]=1.f/clip.lens.tanX;c.projection[5]=1.f/clip.lens.tanY;
    c.projection[10]=clip.zScale;c.projection[11]=1;c.projection[14]=clip.zBias;
    Point x{std::cos(yaw),0,std::sin(yaw)};
    Point z{-x.z*std::cos(pitch),std::sin(pitch),x.x*std::cos(pitch)};
    const auto pos=Point::read(avatar.position)+Point{0,7.08f,0}-z*15.24f;
    Rigid{x,z.cross(x),z,pos}.write(c);
    return c;
}
std::vector<uint8_t> buffer(const Rigid& model,const good_render::Camera& camera,bool transposed) {
    const auto v=model.then(Rigid::from(camera).inverse());
    const Point rows[]={v.x,v.y,v.z,v.p*clip.unitsPerMeter};
    float m[16];
    for(unsigned r=0;r<4;++r) {
        const float data[]={rows[r].x/clip.lens.tanX,rows[r].y/clip.lens.tanY,
                            rows[r].z*clip.zScale+(r==3?clip.zBias:0.f),rows[r].z};
        for(unsigned j=0;j<4;++j) m[transposed?4*j+r:4*r+j]=data[j];
    }
    std::vector<uint8_t> copy(208);
    std::memcpy(copy.data()+48,m,64);
    return copy;
}
struct Scene {
    std::vector<Snapshot> draws;
    SurfaceMesh mesh;
    std::shared_ptr<Program> programs[2]={std::make_shared<Program>(),std::make_shared<Program>()};
    explicit Scene(unsigned count=18) {
        for(unsigned n=0;n<count;++n) {
            auto& s=draws.emplace_back();
            s.vs=programs[n%2];s.material=std::make_shared<Material>();
            s.indices.resize(72+6*n);s.stride=24;
            mesh.parts.push_back({n,clip});
        }
    }
    void pose(const good_render::Camera& camera,bool global,unsigned moving=0) {
        for(unsigned i=0;i<draws.size();++i) {
            Rigid model{{1,0,0},{0,0,-1},{0,1,0},{}};
            if(!global) model.p=Point{float(i*7)-55.f,20.f,330.f+float(i)};
            if(i<moving) model.p.x+=.27f;
            draws[i].cb=buffer(model,camera,i%3==0);
        }
    }
};
// No animation packet accompanies this scene. The game may nevertheless
// have supplied the exact camera used to draw it, including at rest.
void sceneTicket() {
    using Result=DrawCamera::Result;
    const auto report=orbit(.21f,-.18f);
    auto finish=report;
    Calibration source{};
    source.width=2560;source.height=1440;source.zFar=700;
    good_render::Moment end{};
    end.moment=good_render::MOMENT_WORLD_FINISHED;end.camera=&finish;
    end.width=source.width;end.height=source.height;end.z_far=source.zFar;
    const auto same=[&]{return CameraFit::sameReport(report,source,end);};
    expect(same(),"Identical reports did not match");
    Scene scene(12);
    CameraFit fit;
    auto camera=report;
    scene.pose(report,true);
    const auto aligned=fit.update(camera,avatar,scene.draws,scene.mesh,1,100);
    const auto view=DrawCamera::begin(),next=DrawCamera::begin();
    CameraFit::publish(view,camera,aligned,same());
    good_render::Camera received{};
    expect(aligned.inliers==12 && !aligned.corrected && !aligned.travel.measured &&
           view->apply(received)==Result::Aligned && !std::memcmp(&received,&report,sizeof report) &&
           next->apply(received)==Result::Unavailable,"Stationary full scene did not confirm just its own ticket");
    const auto refused=[&](const Registration& proof) {
        const auto ticket=DrawCamera::begin();
        CameraFit::publish(ticket,report,proof,same());
        expect(ticket->apply(received)==Result::Unavailable &&
               (ticket->misses()&unsigned(DrawCamera::Miss::Scene)),"Unverified scene published a view");
    };
    // A changed report at the end of the same world invalidates alignment.
    finish.position[0]+=.001f;refused(aligned);finish=report;
    finish.up[0]+=.001f;refused(aligned);finish=report;
    finish.front[2]+=.001f;refused(aligned);finish=report;
    finish.fov+=.001f;refused(aligned);finish=report;
    finish.projection[0]+=.001f;refused(aligned);finish=report;
    ++end.width;refused(aligned);--end.width;
    ++end.z_far;refused(aligned);--end.z_far;
    end.moment=good_render::MOMENT_AFTER_OPAQUE;refused(aligned);end.moment=good_render::MOMENT_WORLD_FINISHED;
    expect(same(),"Source mismatch fixture did not reset");
    // The corrected path still carries the draw camera. Whichever producer
    // accepted this frame first keeps its result.
    const auto truth=orbit(.24f,-.18f);
    scene.pose(truth,true);
    const auto correction=fit.update(camera,avatar,scene.draws,scene.mesh,2,125);
    CameraFit::publish(next,camera,correction,false);
    CameraFit::publish(next,report,aligned,true);
    expect(correction.corrected && next->apply(received)==Result::Corrected &&
           Rigid::from(received).agrees(Rigid::from(truth),.00004f,.004f),"Scene correction lost to later report");
    CameraFit::publish(view,camera,correction,false);
    expect(view->apply(received)==Result::Aligned,"Late worker replaced an accepted view");
    // Too little support, model-relative landmarks alone, missing scale,
    // a small unexplained displacement, and a real conflict must all abstain.
    Scene sparse(11);
    sparse.pose(report,true);camera=report;
    refused(fit.update(camera,avatar,sparse.draws,sparse.mesh,3,150));
    fit.reset();
    scene.pose(report,false);
    fit.update(camera,avatar,scene.draws,scene.mesh,1,200);
    const auto relative=fit.update(camera,avatar,scene.draws,scene.mesh,2,225);
    expect(relative.inliers==12 && !relative.absolute,"No relative-only vote");
    refused(relative);
    fit.reset();
    auto shifted=report;shifted.position[0]+=.003f;
    scene.pose(shifted,true);
    const auto cold=fit.update(camera,avatar,scene.draws,scene.mesh,1,300);
    expect(cold.inliers==12 && !cold.conflict,"No uncalibrated agreement");
    refused(cold);
    scene.pose(report,true);
    expect(fit.update(camera,avatar,scene.draws,scene.mesh,2,325).aligned,"Could not establish scale");
    shifted.position[0]+=.003f;
    scene.pose(shifted,true);
    const auto slight=fit.update(camera,avatar,scene.draws,scene.mesh,3,350);
    expect(slight.inliers==12 && !slight.conflict,"No slight disagreement");
    refused(slight);
    shifted.position[0]+=.5f;
    scene.pose(shifted,true);
    const auto dispute=fit.update(camera,avatar,scene.draws,scene.mesh,4,375);
    expect(dispute.conflict!=0,"No scene dispute");
    refused(dispute);
    // Twelve direct votes agree with the report. Forty-eight distinct
    // landmarks then move together, contradicting those votes by 27 cm.
    fit.reset();
    camera=report;
    scene.pose(report,true);
    Scene mixed(60);
    const auto compare=[&](unsigned seq,unsigned moving) {
        mixed.pose(report,false,moving);
        for(unsigned i=0;i<12;++i)mixed.draws[i].cb=scene.draws[i].cb;
        return fit.update(camera,avatar,mixed.draws,mixed.mesh,seq,400+25*seq);
    };
    expect(compare(1,0).aligned,"Could not establish direct and model-relative landmarks");
    const auto veto=compare(2,60);
    expect(veto.absolute==12 && veto.relative==60 && !veto.inliers,"Relative disagreement did not veto direct votes");
    refused(veto);
    std::puts("PASS: calibrated full scenes independently verify an unchanged camera for the same world.");
}
// Hold a luminous object and a label at one world position. The game
// camera orbits a different point, and its report leads or trails the
// projection in the actual draws. Compare both against the same two
// physical eyes. No source name or texture is required.
void layerRegistration(){
    Scene scene;
    auto feed=std::make_shared<AnimationFeed>();
    feed->reference=clip;feed->scene=12;
    const auto target=Point::read(avatar.position)+Point{2.7f,3.5f,7};
    const auto view=Rigid::from(orbit(0,-.23f));
    HudFrame previous;
    double unregistered=0,registered=0,glow=0;
    float worst=0;
    unsigned n=0,adjusted=0;
    for(unsigned i=0;i<480;++i){
        const float t=float(i)*.045f;
        const float yaw=.42f*std::sin(t),pitch=-.23f+.17f*std::cos(t*1.27f);
        const int slip=i<4||i%3==0 ? 0:(i%3==1?1:-1);
        const auto truth=orbit(yaw,pitch);
        const auto reported=orbit(yaw+slip*.032f,pitch-slip*.013f);
        const auto sample=Rigid::from(truth).local(target);
        scene.pose(truth,true);
        const auto ticket=DrawCamera::begin();
        auto pose=std::make_shared<AnimationFrame>();
        pose->ordinal=i+2;pose->time=1000+16*i;pose->camera=reported;pose->player=avatar;
        for(unsigned j=0;j<scene.draws.size();++j){
            const auto& d=scene.draws[j];
            feed->witness[j+1]={uintptr_t(j%2+1),j+1};
            expect(pose->place(j+1,d.cb.data(),unsigned(d.cb.size())),"Missing pose evidence");
        }
        feed->publish(pose,ticket);
        HudFrame f;
        f.camera=reported;f.width=2560;f.height=1440;
        f.lens=clip.lens;f.time=pose->time;f.generation=5;
        const auto state=ticket->apply(f.camera);
        expect(pose->registered && state!=DrawCamera::Result::Unavailable,"Missing draw camera");
        adjusted+=state==DrawCamera::Result::Corrected;
        const unsigned x=unsigned(std::round(1280*(1+sample.x/(f.lens.tanX*sample.z))));
        const unsigned y=unsigned(std::round(720*(1-sample.y/(f.lens.tanY*sample.z))));
        f.labels={{x-64,y-27,x+64,y-9,sample.z},{x-52,y-9,x+52,y,sample.z}};
        f.labels[0].region=17;f.labels[1].kind=WorldCaption::Kind::Fill;f.nativeLabels=2;
        HudTrack::stabilize(f,i?&previous:nullptr);
        const auto& plate=f.labels.front();
        const auto& p=plate.contact;
        expect(p.dx==f.labels[1].contact.dx && p.y==f.labels[1].contact.y,"Detached health fill");
        const Point local{((p.x+p.dx)/1280-1)*f.lens.tanX*plate.metres,
                          (1-(p.y+p.dy)/720)*f.lens.tanY*plate.metres,plate.metres};
        // The headset swings independently of the boom and has its
        // own origin. Measure error after perspective division, per eye.
        const float a=.51f*std::sin(.86f*t),b=.24f*std::cos(1.1f*t);
        const Point right{std::cos(a),0,std::sin(a)};
        const Point front{-right.z*std::cos(b),std::sin(b),right.x*std::cos(b)};
        for(float side:{-.032f,.032f}){
            const Rigid eye{right,front.cross(right),front,view.p+right*side};
            const auto point=eye.local(target);
            auto error=[&](Point q){
                const auto test=eye.local(q);
                return 1042.f*std::hypot(test.x/test.z-point.x/point.z,test.y/test.z-point.y/point.z);
            };
            const auto bad=error(Rigid::from(reported).world(sample));
            const auto corrected=error(Rigid::from(f.camera).world(sample));
            const auto actual=error(Rigid::from(f.camera).world(local));
            unregistered+=bad*bad;registered+=actual*actual;glow+=corrected*corrected;
            worst=std::max(worst,actual);++n;
        }
        previous=std::move(f);
    }
    std::printf("Joint view: %u corrected packets, %u eye samples, old glow %.3f px RMS, registered %.4f, plate %.3f, peak %.3f.\n",
                adjusted,n,std::sqrt(unregistered/n),std::sqrt(glow/n),std::sqrt(registered/n),worst);
    expect(adjusted>300 && unregistered>n*10 && glow<n*.001 && registered<n*.14 && worst<1.5f,
           "Late plates or particles drifted from the scene on head turns");
}

void testRegistration(bool global) {
    Scene data;
    CameraFit fit;
    unsigned corrected=0;
    for(unsigned i=1;i<=240;++i) {
        float a=float(i)*.03f,p=.36f*std::sin(float(i)*.024f);
        auto truth=orbit(a,p);
        const bool slip=i%7==0;
        auto report=slip?orbit(a+.01467f,p+.00802f):truth;
        data.pose(truth,global,slip?2:0);
        const auto stats=fit.update(report,avatar,data.draws,data.mesh,i,100+i*43);
        expect(stats.matrices==data.draws.size(),"Did not recognize projection in both matrix orders");
        expect(stats.corrected==unsigned(slip),"Incorrect correction decision");
        expect(Rigid::from(truth).agrees(Rigid::from(report),.00001f,.001f),"Rebuilt camera disagrees with draw pose");
        corrected+=stats.corrected;
    }
    std::printf("PASS: %s matrices, %u corrected slips in 240 captures.\n",global?"world":"local",corrected);
}
// The overlay lens was only a few ten-thousandths away. At large
// coordinates the error was enough to reject most useful corrections,
// with complete loss of projection evidence at particular world headings.
void precision() {
    Scene data;
    CameraFit fit;
    auto feed=std::make_shared<AnimationFeed>();
    const auto saved=avatar;
    for(const auto& place:std::array<Point,3>{{{-52,24,347},{900,73,-480},{-812,257,1147}}}) {
        place.write(avatar.position);
        fit.reset();
        auto approx=clip;
        approx.lens.tanX*=1.00031f;
        approx.lens.tanY*=1.00031f;
        approx.unitsPerMeter*=.99969f;
        for(auto& part:data.mesh.parts) part.source=approx;
        feed->reference=approx;
        feed->metric={};
        for(unsigned n=0;n<360;++n) {
            const float angle=n*.017453293f;
            auto truth=orbit(angle,-.26f);
            // An adjacent frame can briefly report a shorter radius.
            const bool wide=(n%4)==3;
            auto reported=n?orbit(angle+(wide?.235f:.0465f),-.259f):truth;
            if(n) {
                auto d=Rigid::from(reported);
                d.p=d.p+d.z*(wide?.25f:.026f);
                d.write(reported);
            }
            data.pose(truth,true);
            AnimationFrame sample;
            sample.camera=reported;sample.player=avatar;
            for(unsigned i=0;i<data.draws.size();++i) {
                const auto& s=data.draws[i];
                feed->witness[i+1]={uintptr_t(1+i%2),i+1};
                expect(sample.place(i+1,s.cb.data(),unsigned(s.cb.size())),"Invalid animation slice");
            }
            auto pose=feed->registerView(sample);
            const auto scene=fit.update(reported,avatar,data.draws,data.mesh,n+1,50+n*35);
            expect(scene.inliers==data.draws.size() && pose.inliers==scene.inliers,
                   "Lens rounding lost the world projection");
            expect(scene.corrected==unsigned(n!=0) && pose.corrected==scene.corrected,
                   "Inconsistent scene and animation corrections");
            expect(Rigid::from(truth).agrees(Rigid::from(reported),.00001f,.002f) &&
                   Rigid::from(truth).agrees(Rigid::from(sample.camera),.00001f,.002f),
                   "Camera slid during a turn");
            if(n) {
                if(wide) {
                    sample.camera=orbit(angle+.235f,-.259f);
                    sample.camera.position[1]+=.5f;
                    expect(!feed->registerView(sample).corrected,"Unrelated elevated view moved the camera");
                    sample.camera=orbit(angle+.235f,-.259f);
                    for(unsigned i=10;i<=data.draws.size();++i) feed->witness[i].binding=1;
                    expect(!feed->registerView(sample).corrected,"Sparse vote moved the camera on a wide turn");
                }
                for(auto& key:feed->witness) key.binding=1;
                expect(!feed->registerView(sample).inliers && !sample.registered,"Repeated pose steered the view");
            }
        }
    }
    avatar=saved;
    std::puts("PASS: 1080 positions, rounded optics and metric scale, matching animation and full scene.");
}
// Same rigid scenery and independent poses, sampled one game tick apart.
// Exchange the lead/lag and cross both axes. The live avatar is a witness
// for movement only. It must never steer the desk or the physical eyes.
void running() {
    const auto old=avatar;
    unsigned count=0,missScene=0,missPose=0;
    float worstScene=0,worstPose=0;
    for(int sign:{-1,1}) for(bool turning:{false,true}) for(float rate:{30.f,60.f,90.f}) {
        Scene data;
        CameraFit fit;
        auto feed=std::make_shared<AnimationFeed>();
        auto approx=clip;
        approx.unitsPerMeter*=.99969f;
        for(auto& part:data.mesh.parts) part.source=approx;
        feed->reference=approx;
        avatar=old;
        WalkTravel history;
        const float dt=1.f/rate;
        for(int i=0;i<360;++i) {
            const float t=dt*i;
            const Point step=i<2 ? Point{} : i<90 ? Point{5.8f,0,0} :
                i<180 ? Point{0,0,-5.8f} : i<270 ? Point{-5.8f,0,0} : Point{0,0,5.8f};
            const Point travel=step*dt;
            (Point::read(avatar.position)+travel).write(avatar.position);
            auto measured=history.finish(avatar,1.+1000.*dt*i);
            // One in every three packets has the wrong source pose.
            const int offset=i>3 && i%3==1 ? sign : 0;
            const auto yaw=[&](float at){return turning?.72f*std::sin(at*3.6f):.23f;};
            const auto tilt=[&](float at){return turning?.15f*std::cos(at*2.1f)-.26f:-.21f;};
            auto reported=orbit(yaw(t),tilt(t));
            const float at=t+offset*dt;
            auto truth=orbit(yaw(at),tilt(at));
            (Point::read(truth.position)+travel*float(offset)).write(truth.position);
            data.pose(truth,true);
            AnimationFrame f;
            f.camera=reported;f.player=measured;
            for(unsigned j=0;j<data.draws.size();++j) {
                auto& s=data.draws[j];
                feed->witness[j+1]={uintptr_t(j%2+1),j+1};
                expect(f.place(j+1,s.cb.data(),unsigned(s.cb.size())),"Invalid moving pose");
            }
            const auto anim=feed->registerView(f);
            expect(f.registered,"Dense moving pose did not recover its own camera");
            const auto full=fit.update(reported,measured,data.draws,data.mesh,i+1,100+uint64_t(t*1000));
            if(!offset) {
                expect(!anim.corrected && !full.corrected,"Changed an aligned frame during movement");
                continue;
            }
            expect(full.travel.moving && full.travel.measured && full.travel.translated &&
                   anim.travel.translated && !anim.travel.rejected,"No walking correction telemetry");
            const auto tick=travel*float(offset);
            for(const auto* r:{&anim,&full}) expect(scenery::nearPoint(Point::read(r->pivot),tick,.02f),"The tick between player and draws has the wrong way");
            ++count;
            auto delta=[&](const good_render::Camera& sample) {
                const auto actual=Rigid::from(sample),wanted=Rigid::from(truth);
                const auto point=Point::read(avatar.position)+Point{2,1.25f,1};
                return std::sqrt((actual.world(wanted.local(point))-point).norm2());
            };
            worstScene=std::max(worstScene,delta(reported));
            worstPose=std::max(worstPose,delta(f.camera));
            missScene+=!full.corrected;missPose+=!anim.corrected;
        }
    }
    avatar=old;
    std::printf("Walking: %u offset samples. Missed full %u poses %u. Largest near-object error %.6f / %.6f m.\n",
                count,missScene,missPose,worstScene,worstPose);
    expect(count>1200 && !missScene && !missPose && worstScene<.002f && worstPose<.002f,
           "Adjacent camera sample displaced a moving scene or character");
}
// He jumps on the spot. The camera goes up and down with him and no step of
// his is measured, because a step is a way along the ground. A picture drawn
// between two camera reports lies on the way from the last report to this
// one, with axes between theirs. That explains its camera. A view beside that
// way stays refused. The second time the head turns the game camera a little
// in every frame, as it does in the headset.
void jumping() {
    const auto old=avatar;
    unsigned between=0,missed=0,aligned=0,beside=0,flagged=0,last=0;
    float worst=0,largest=0;
    // How far the feet a pose is seated by are from where its draws show him:
    // as reported, as registered, and as registered with the switch off.
    float reportedFeet=0,seatedFeet=0,oldFeet=0,turnedFeet=0;
    unsigned turned=0;
    for(bool fix:{false,true}) for(bool turning:{false,true}) for(float rate:{30.f,40.f,60.f}) {
        LiveSwitch::set("feet-with-draws",fix);
        Scene data;
        auto feed=std::make_shared<AnimationFeed>();
        auto approx=clip;
        approx.unitsPerMeter*=.99969f;
        feed->reference=approx;
        avatar=old;
        WalkTravel history;
        const float dt=1.f/rate;
        const auto yaw=[&](float tick){return .23f+(turning?.006f*tick:0.f);};
        // Half a second on the ground, then up 1.2 m and down again in 0.8 s.
        const auto height=[&](float tick) {
            const float phase=std::fmod(dt*tick,1.3f);
            return phase<.5f ? 0.f : 1.2f*std::sin(3.14159265f*(phase-.5f)/.8f);
        };
        const auto view=[&](float tick) {
            avatar.position[1]=old.position[1]+height(tick);
            return orbit(yaw(tick),-.21f);
        };
        for(int i=0;i<300;++i) {
            // Every third picture was drawn part of the way, and every
            // seventh of those 3 cm beside it. Some of the others were drawn
            // with the whole last report.
            const bool part=i>20 && i%3==1,off=part && !turning && i%7==0,whole=i>20 && i%3==2 && i%4==0;
            const float drawn=part?float(i)-.6f:whole?float(i)-1.f:float(i);
            auto truth=view(drawn);
            const float body=avatar.position[1];
            if(off) (Point::read(truth.position)+Point{.03f,0,0}).write(truth.position);
            const auto reported=view(float(i));
            const auto measured=history.finish(avatar,1.+1000.*dt*i,&reported);
            const float apart=std::sqrt((Point::read(truth.position)-Point::read(reported.position)).norm2());
            data.pose(truth,true);
            AnimationFrame f;
            f.camera=reported;f.player=measured;
            for(unsigned j=0;j<data.draws.size();++j) {
                feed->witness[j+1]={uintptr_t(j%2+1),j+1};
                expect(f.place(j+1,data.draws[j].cb.data(),unsigned(data.draws[j].cb.size())),"Invalid jumping pose");
            }
            const auto stats=feed->registerView(f);
            expect(!measured.moving && !Point::read(measured.step).norm2(),"The jump fixture measured a step");
            if(!fix) {
                // As before: the pose is taken, his feet are those of the report.
                if(f.registered && (part || whole) && !off) oldFeet=std::max(oldFeet,std::abs(f.player.position[1]-body));
                continue;
            }
            if(off) {
                expect(!f.registered && !stats.corrected,"A view beside the camera's way was taken for the camera");
                ++beside;continue;
            }
            if(!part && !whole) {
                expect(f.registered && !stats.corrected,"Changed an aligned frame during a jump");
                expect(f.player.position[1]==measured.position[1],"Moved the feet of an aligned frame");
                ++aligned;continue;
            }
            if(apart<.012f) continue; // within what a standing camera may be off
            if(whole) {
                expect(f.registered && stats.corrected,"A pose drawn with the last camera report of a jump was withheld");
                ++last;
            } else {
                ++between;largest=std::max(largest,apart);
                if(!f.registered || f.conflict || !stats.corrected) {++missed;continue;}
            }
            reportedFeet=std::max(reportedFeet,std::abs(measured.position[1]-body));
            const float feet=std::sqrt((Point::read(f.player.position)-Point{measured.position[0],body,measured.position[2]}).norm2());
            // A camera that turns explains a small way by itself, as it always did.
            if(stats.behind) seatedFeet=std::max(seatedFeet,feet);
            else {expect(turning,"A camera that stands explained a way by its turn");++turned;turnedFeet=std::max(turnedFeet,feet);}
            if(whole) continue;
            flagged+=stats.travel.segment && stats.travel.previous;
            if(!turning) expect(stats.travel.segment && stats.travel.previous,"No telemetry for a camera between two reports");
            worst=std::max(worst,std::sqrt((Point::read(f.camera.position)-Point::read(truth.position)).norm2()));
        }
    }
    avatar=old;
    LiveSwitch::set("feet-with-draws",true);
    std::printf("Jumping: %u pictures drawn between two camera reports, up to %.3f m from the report. Refused %u. Camera off by at most %.6f m, %u explained by the two reports. Aligned %u, beside the way and refused %u.\n",
                between,largest,missed,worst,flagged,aligned,beside);
    std::printf("Jumping: the feet such a pose is seated by, from where its draws show him: %.4f m (as reported %.3f m, with the switch off %.3f m). %u more drawn with the whole last report. Explained by the camera's turn alone %u, feet %.4f m.\n",
                seatedFeet,reportedFeet,oldFeet,last,turned,turnedFeet);
    expect(between>120 && beside>20 && aligned>800 && last>30,"The jump fixture is empty");
    expect(!missed && worst<.002f,"A pose drawn between two camera reports of a jump was withheld");
    expect(reportedFeet>.08f && oldFeet>.08f && seatedFeet<.004f && turnedFeet<.004f,"A pose drawn before the camera report is seated by the feet of the report");
}
// Keep the desk heading independent of a circling headset during a right
// hold. A delayed camera report isn't always exactly one player step off.
// Project fixed targets in the *current* eyes after registering each
// source. Measuring a camera delta alone misses parallax on a near target.
void circles() {
    const auto saved=avatar;
    unsigned eyes=0,fullSlips=0,poseSlips=0,disagreements=0;
    float sceneWorst=0,poseWorst=0;
    for(int axis=0;axis<4;++axis) for(bool steer:{false,true}) {
        avatar=saved;
        Scene data;
        CameraFit fit;
        auto feed=std::make_shared<AnimationFeed>();
        auto approx=clip;
        approx.unitsPerMeter*=.99969f;
        for(auto& part:data.mesh.parts) part.source=approx;
        feed->reference=approx;
        WalkTravel history;
        double ms=100;
        for(unsigned n=0;n<192;++n) {
            const float phase=n*.084f;
            const float yaw=steer?.32f*std::sin(.43f*phase):.10f;
            const float right=axis==0||axis==2?0.f:axis==1?1.f:-1.f;
            const float front=axis==1||axis==3?0.f:axis==0?1.f:-1.f;
            const float dt=.016f+.006f*std::cos(phase*3);
            const Point side{std::cos(yaw),0,std::sin(yaw)},ahead{-side.z,0,side.x};
            const auto step=(side*right+ahead*front+Point{0,.035f,0})*(n<3?0.f:5.8f*dt);
            (Point::read(avatar.position)+step).write(avatar.position);
            ms+=1000.*dt;
            auto measured=history.finish(avatar,ms);
            const auto rig=[&](float p){return orbit(yaw+.20f*std::cos(p),-.25f+.12f*std::sin(p));};
            auto report=rig(phase);
            const float offsets[]={0,.38f,-.65f,0,-1.45f,1,0,1.32f};
            const float offset=n<3 ? 0 : offsets[n%8];
            auto truth=rig(phase+.084f*offset);
            (Point::read(truth.position)+step*offset).write(truth.position);
            data.pose(truth,true);
            AnimationFrame frame;
            frame.camera=report;frame.player=measured;frame.time=uint64_t(ms);frame.ordinal=2;
            for(unsigned j=0;j<data.draws.size();++j) {
                auto& s=data.draws[j];
                feed->witness[j+1]={uintptr_t(j%2+1),j+1};
                expect(frame.place(j+1,s.cb.data(),UINT(s.cb.size())),"Circle pose binding");
            }
            feed->registerView(frame);
            fit.update(report,measured,data.draws,data.mesh,n+1,frame.time);
            const auto actual=Rigid::from(truth);
            const auto full=Rigid::from(report),pose=Rigid::from(frame.camera);
            const auto eye=Rigid::from(orbit(yaw+.20f*std::cos(phase+.31f),-.25f+.12f*std::sin(phase+.31f)));
            for(int i=0;i<2;++i) {
                ++eyes;
                // Use Frame's measured horizontal and vertical tangents.
                const float sx=1973.f/(i?2.88366f:2.89151f),sy=1973.f/(i?2.89969f:2.90582f);
                const auto origin=Point::read(avatar.position)+Point{0,2.5f,0}-ahead*5.f+side*(i?.032f:-.032f);
                const auto image=[&](Point p) {
                    const auto q=eye.unrotate(p-origin);
                    expect(q.z>1,"Circle target behind viewer");
                    return Point{sx*q.x/q.z,sy*q.y/q.z,0};
                };
                float fs=0,ps=0;
                for(const Point target:{origin+ahead*4.f+side*1.1f,origin+ahead*9.f-side*2.f,origin+ahead*31.f}) {
                    const auto local=actual.local(target),ref=image(target);
                    fs=std::max(fs,std::sqrt((image(full.world(local))-ref).norm2()));
                    ps=std::max(ps,std::sqrt((image(pose.world(local))-ref).norm2()));
                }
                if(offset && !frame.registered) ++disagreements;
                fullSlips+=fs>.5f;poseSlips+=ps>.5f;
                sceneWorst=std::max(sceneWorst,fs);poseWorst=std::max(poseWorst,ps);
            }
        }
    }
    avatar=saved;
    std::printf("Right hold, WASD, circling head: %u eyes. Over half a pixel: scene %u, poses %u, unverified %u. Peak %.4f / %.4f px.\n",
                eyes,fullSlips,poseSlips,disagreements,sceneWorst,poseWorst);
    expect(!fullSlips && !poseSlips && !disagreements,"Variable travel misregistered a camera during a head circle");
}
void travelChecks() {
    WalkTravel travel;
    WalkAvatar a{{0,0,0},true};
    const auto moved=[](const WalkAvatar& a){return Point::read(a.step).norm2()>0;};
    expect(!moved(travel.finish(a,10)),"First callback invented travel");
    a.position[0]=.12f;
    const auto early=travel.sample(a,24),late=travel.finish(a,26);
    expect(moved(early) && moved(late) && early.step[0]==late.step[0],
           "Opaque callback consumed movement before the animation packet");
    expect(!moved(travel.finish(a,42)),"Stop retained travel");
    a.position[0]+=.1f;
    expect(!moved(travel.finish(a,290)),"Paused world retained travel");
    a.position[1]+=.3f;
    expect(!moved(travel.finish(a,306)),"Vertical-only jump voted for horizontal movement");
    a.position[0]+=4.f;
    expect(!moved(travel.finish(a,322)),"Teleport counted as a step");
    travel.reset();
    expect(!moved(travel.finish(early,340)),"Generation reset retained annotated movement");
    travel.finish({},356);
    expect(!moved(travel.finish(a,372)),"Missing avatar joined different movements");
    const auto c=orbit(0,-.18f);
    const auto report=Rigid::from(c);
    const auto arm=OrbitSample::read(c.position,c.front,avatar.position);
    // A throttled producer still shows walking. Do not let a displacement
    // parallel to the vector from the world origin masquerade as zoom.
    for(double delay:{86.,100.,160.,250.,500.}) {
        WalkTravel slow;
        WalkAvatar start{{0,0,0},true};
        slow.finish(start,1,&c);
        start.position[0]=float(.005*delay);
        const auto sample=slow.sample(start,1+delay);
        // The last report stays known, as one end of the way the draws' own
        // camera must lie on, never as a step. Not with the switch off.
        expect(sample.moving && !moved(sample) && sample.previous.valid && !std::memcmp(sample.previous.p,c.position,sizeof sample.previous.p),
               "A slow post lost motion or forgot the last camera report");
        LiveSwitch::set("long-way",false);
        const auto before=slow.sample(start,1+delay);
        LiveSwitch::set("long-way",true);
        expect(before.moving && !moved(before) && !before.previous.valid,"The switch of the long way changes more than it says");
        auto measured=report;
        auto radial=report;
        radial.p={100,0,0};
        measured.p={100.10f,0,0};
        ViewRegistration::Metric ordinary{},held{};
        ordinary.units=held.units=1;
        auto control=measured;
        ordinary.adjust(control,radial,arm,1,false);
        held.adjust(measured,radial,arm,1,sample.moving);
        expect(std::abs(ordinary.units-1.f)>.0005f && held.units==1 &&
               std::abs(measured.p.x-100.10f)<.0001f,
               "Radial travel changed the calibrated world scale");
        start.position[0]=0;
        expect(!slow.sample(start,1+delay).moving,"Stationary low-rate frame counted as travel");
        start.position[0]=10;
        expect(!slow.sample(start,1+delay).moving && !slow.sample(start,1+delay).previous.valid,"A teleport counted as slow motion");
        expect(!slow.sample(sample,502).moving,"Paused motion outlived the measurement interval");
        slow.reset();
        expect(!slow.sample(sample,1+delay).moving,"Old movement crossed a map change");
    }
    for(int k=0;k<9;++k) {
        auto pose=report;
        pose.p.x+=.12f;
        Point step{.12f,0,0};
        Registration stats{};
        stats.inliers=k==3?11:80;
        if(k==0) step={};
        if(k==1) step={.03f,0,0};
        if(k==2) step={0,0,.12f};
        if(k==6) pose.p.y+=.3f;
        if(k==7) pose.p.x+=.2f;
        auto test=c;
        const bool changed=ViewRegistration::apply(report,pose,arm,k!=4,k!=5,stats,test,step);
        expect(changed==(k==8),"Uncorroborated translation was applied or a measured step was lost");
        expect(Rigid::from(test).agrees(changed?pose:report,.00001f,.001f),"Partial pose on rejection");
    }
}
void conflictedSamples() {
    const auto camera=orbit(.32f,-.21f);
    const auto reported=Rigid::from(camera);
    const auto arm=OrbitSample::read(camera.position,camera.front,avatar.position);
    const Point step{.12f,0,0};
    for(int i=0;i<8;++i) {
        Registration evidence{};
        evidence.inliers=i==4?11:18;
        auto sample=camera;
        auto model=reported;
        const auto fraction=i==1?-1.4f:(i==2?1.8f:.43f);
        model.p=model.p+step*fraction;
        if(i==3) model.p.y+=.02f;
        const auto changed=ViewRegistration::apply(reported,model,arm,i!=5,i!=6,evidence,sample,
                                                   i==7 ? Point{} : step);
        expect(changed==(i<2) && evidence.travel.segment==unsigned(changed) &&
               Rigid::from(sample).agrees(changed?model:reported,.00001f,.001f),
               "Fractional travel accepted the wrong axis, distance or source");
    }
    // The previous camera was shortened by a wall. It is only evidence
    // when it agrees with the draw transforms in every component.
    auto wall=camera;
    wall.position[1]+=.38f;
    WalkTravel history;
    history.finish(avatar,100,&wall);
    auto actor=avatar;
    actor.position[0]+=.08f;
    auto measured=history.sample(actor,116);
    // Through a slow frame too (long-way), but never longer than half a second.
    expect(history.sample(actor,186).previous.valid && !history.sample(actor,601).previous.valid,"The last camera is remembered for the wrong time");
    // The rest here is the narrow route, which stays as it was.
    struct Narrow {Narrow() {LiveSwitch::set("long-way",false);}~Narrow() {LiveSwitch::set("long-way",true);}} narrow;
    expect(measured.previous.valid && !history.sample(actor,100).previous.valid &&
           !history.sample(actor,186).previous.valid,"Previous camera exceeded its clock window");
    actor.position[0]+=12;
    expect(!history.sample(actor,116).previous.valid,"Camera witness survived teleport");
    history.reset();
    expect(!history.sample(measured,117).previous.valid,"Camera evidence persisted across worlds");
    for(unsigned i=0;i<6;++i) {
        auto last=measured.previous;
        if(i==1) last.p[0]+=.02f;
        if(i==2) last.forward[0]+=.002f;
        if(i==3) last.up[1]+=.002f;
        Registration stats{};stats.inliers=i==4?10:18;
        auto sample=camera;
        const auto ok=ViewRegistration::apply(reported,Rigid::from(wall),arm,true,i!=5,stats,sample,step,&last);
        expect(ok==(i==0) && stats.travel.previous==unsigned(ok),"Previous camera used without corroboration");
    }
    Scene data;
    auto feed=std::make_shared<AnimationFeed>(),front=std::make_shared<AnimationFeed>();
    front->scene=7;feed->scene=8;feed->prior=front;feed->reference=clip;
    auto packet=[&](const good_render::Camera& actual,unsigned ordinal,uint64_t time) {
        auto f=std::make_shared<AnimationFrame>();
        f->ordinal=ordinal;f->camera=camera;f->player=avatar;f->time=time;
        step.write(f->player.step);
        data.pose(actual,true);
        for(unsigned i=0;i<data.draws.size();++i) {
            auto& d=data.draws[i];
            feed->witness[i+1]={uintptr_t(i%2+1),i+1};
            expect(f->place(i+1,d.cb.data(),UINT(d.cb.size())),"Creating camera-conflict sample");
        }
        return f;
    };
    auto good=packet(camera,2,120);
    feed->publish(good);
    expect(good->registered && front->latest==good && feed->latest==good,"First camera not latched");
    auto disputed=packet(wall,3,132);
    const auto conflictView=DrawCamera::begin();
    feed->publish(disputed,conflictView);
    auto rejected=wall;
    expect(conflictView->apply(rejected)==DrawCamera::Result::Unavailable &&
           rejected.position[1]==wall.position[1],"Disputed pose moved an independent layer");
    expect(conflictView->misses()==static_cast<unsigned>(DrawCamera::Miss::Conflict),
           "An observed conflict was recorded as no camera evidence");
    CameraDelta delta{};
    expect(disputed->conflict && !disputed->relative(camera,avatar,110,135,delta) && feed->withheld==1 &&
           front->latest==good && feed->latest==good,"Fresh but contradictory camera evicted a verified pose");
    feed->accept(disputed);
    feed->publish(packet(camera,4,119));
    expect(feed->latest==good && front->latest==good,"Backwards timestamp or conflict admitted");
    auto matched=packet(wall,5,140);
    matched->player.previous=measured.previous;
    const auto ticket=DrawCamera::begin();
    feed->publish(matched,ticket);
    ticket->publish(camera,false); // A late producer cannot revise this interval.
    auto shared=camera;
    expect(ticket->apply(shared)==DrawCamera::Result::Corrected &&
           Rigid::from(shared).agrees(Rigid::from(wall),.00004f,.002f),"Registration was overwritten");
    expect(feed->latest==matched && front->latest==matched && matched->registered && matched->travel.previous &&
           Rigid::from(matched->camera).agrees(Rigid::from(wall),.00004f,.002f),"Valid pose did not resume");
    auto opaque=packet(wall,6,140);
    opaque->opaque=measured.previous;
    feed->publish(opaque);
    expect(opaque->registered && !opaque->conflict && opaque->travel.opaque &&
           !opaque->travel.rejected && !opaque->travel.previous &&
           Rigid::from(opaque->camera).agrees(Rigid::from(wall),.00004f,.002f),
           "Same-interval opaque view failed independent validation");
    auto unrelated=packet(wall,7,140);
    unrelated->opaque=measured.previous;
    unrelated->opaque.p[1]+=.02f;
    feed->publish(unrelated);
    expect(unrelated->conflict && feed->latest==opaque,"Foreign projection replaced the last complete pose");
    // The log names the check that failed against the reported camera,
    // whether or not a second report was tried after it.
    unsigned refusal[2]{};
    for(int second=0;second<2;++second) {
        auto f=packet(wall,7,140);
        if(second) f->opaque=unrelated->opaque;
        const auto stats=feed->registerView(*f);
        expect(f->conflict,"Refusal fixture");
        refusal[second]=stats.refusal;
    }
    std::printf("Refused by check %u, with a second report %u.\n",refusal[0],refusal[1]);
    expect(refusal[0]==4 && refusal[1]==refusal[0],"The second attempt hid why the pose was refused");
    auto sparse=packet(wall,8,140);
    for(auto& vote:feed->witness) vote.binding=1;
    const auto sparseView=DrawCamera::begin();
    feed->publish(sparse,sparseView);
    expect(sparseView->apply(shared)==DrawCamera::Result::Unavailable,
           "Sparse evidence inherited a different view with the same time");
    DrawCamera::Coverage coverage;
    expect(!coverage.missed({}) && coverage.absent==1,"Missing ticket counted as a pending view");
    sparseView->note(DrawCamera::Miss::Scene);
    bool pending=coverage.missed(sparseView);
    expect(pending && coverage.scene==1 && coverage.sparse+coverage.split==1 && !coverage.quiet,
           "Missing scene or animation votes at HUD decode");
    sparseView->publish(wall,false);
    coverage.recycle(sparseView,pending);
    coverage.recycle(sparseView,pending);
    expect(!pending && coverage.checked==1 && coverage.late==1,
           "A late camera was missed or counted twice");
    const auto noResult=DrawCamera::begin();
    pending=coverage.missed(noResult);
    coverage.recycle(noResult,pending);
    expect(coverage.quiet==1 && coverage.checked==2 && coverage.late==1,
           "Unattempted view counted as a late producer");
    expect(feed->latest==sparse && !sparse->conflict && !sparse->registered,
           "Equal timestamp or lack of evidence blocked an ordinary update");
}
struct Props {
    Scene scene;
    CameraFit fit;
    Catalog catalog;
    Evidence evidence;
    unsigned seq{};
    uint64_t now=100;
    Token token{};
    static constexpr unsigned moved=1,replaced=2,skinned=4,writable=8,alpha=16,closeBy=32,second=64,vanished=128,rider=256;
    Fringe sample(float yaw,unsigned f=0,uint64_t advance=90,WalkAvatar player=avatar) {
        auto c=orbit(yaw,0);
        now+=advance;
        evidence={};
        scene.mesh.parts.clear();
        for(auto& d:scene.draws) d.indices.clear();
        auto push=[&](unsigned draw,Point p) {
            auto& s=scene.draws.at(draw);
            s.layout.clear();
            s.indices.resize((f&replaced) && draw==0?96:72+6*(draw==2?0:draw));
            s.vs=scene.programs[draw%2];
            s.material->program=std::make_shared<PixelProgram>();
            s.material->program->fixedCoverage=!(f&alpha);
            s.transientGeometry=f&writable;
            if((f&skinned) && !draw) s.layout.push_back({"BLENDINDICES"});
            const Rigid model{{1,0,0},{0,0,-1},{0,1,0},p};
            s.cb=buffer(model,c,draw%2==1);
            scene.mesh.parts.push_back({draw,clip});
        };
        // A global transform must never be used as a model position.
        push(1,{});
        if(!(f&vanished))
            push(0,Point::read(avatar.position)+((f&closeBy)?Point{1,0,0}:Point{f&moved?31.4f:30.3f,7.08f,10}));
        if(f&second) push(2,Point::read(avatar.position)+Point{-6,7,10});
        if(f&rider) {
            push(4,Point::read(avatar.position)+Point{29.6f,5.9f,9.75f});
            scene.draws[4].layout.push_back({"BLENDWEIGHT"});
        }
        evidence.fit=fit.update(c,player,scene.draws,scene.mesh,++seq,now);
        return catalog.update(c,player,scene.draws,fit.landmarks(),seq,now,evidence,fit.actors());
    }
    Token establish(unsigned f=0) {
        expect(sample(-.022f,f).tag(0)<=liveOnly,"Single observation granted retention");
        expect(sample(-.012f,f).tag(0)<=liveOnly,"Premature retention");
        const auto seen=sample(0,f);
        expect(seen.tag(1)==unlocated,"Global camera pose catalogued as a prop");
        return token=seen.tag(0);
    }
};
void visibility() {
    Props p;
    expect(p.establish()>liveOnly,"Stable edge prop never admitted");
    auto gap=p.sample(.04f,Props::vanished);
    expect(gap.available(p.token) && gap.claim(p.token) && !gap.claim(p.token),"Duplicate or missing fringe draw");
    expect(p.sample(.05f,Props::vanished).available(p.token),"Stale check discarded a nearby turn");
    expect(p.sample(0,Props::vanished).missing.empty() && p.evidence.retired==1,"Destroyed prop in plain view survived");
    expect(p.sample(.1f,Props::vanished).missing.empty(),"Destroyed prop resurrected after looking away");
    for(auto flags:{Props::moved,Props::replaced,Props::skinned,Props::writable,Props::alpha,Props::closeBy,Props::rider}) {
        Props t;
        t.establish();
        expect(!t.sample(.06f,flags).available(t.token),"Replaced, moving or unsafe surface retained");
        expect(t.sample(.05f,Props::vanished).missing.empty(),"Retired surface reappeared");
    }
    for(auto flags:{Props::skinned,Props::writable,Props::alpha,Props::closeBy,Props::rider}) {
        Props t;
        expect(t.establish(flags)<=liveOnly,"Dynamic, cutout or near-player draw accepted as a landmark");
    }
    Props equipped;
    equipped.establish();
    expect(equipped.sample(.07f,Props::vanished|Props::rider).missing.empty(),
           "Separate accessory retained at a new rider");
    Props twins;
    twins.establish(Props::second);
    expect(twins.evidence.confirmed==2,"Identical meshes at distinct placements collided");
    auto edge=twins.sample(.04f,Props::vanished|Props::second);
    expect(edge.available(twins.token) && edge.missing.size()==1,"Did not preserve only the missing twin");
    expect(twins.sample(.06f,Props::second).missing.empty(),"Live mesh doubled its retained twin");
    Props still;
    for(int i=0;i<10;++i) expect(still.sample(0).tag(0)<=liveOnly,"No independent camera baseline");
    Props expired;
    expired.establish();
    for(int i=0;i<16;++i)
        expect(expired.sample(.07f,Props::vanished,100).available(expired.token),"Unstable retention within horizon");
    expect(expired.sample(.07f,Props::vanished,1).missing.empty(),"Expiry exceeded");
    Props map;
    map.establish();
    map.seq=0;
    expect(map.sample(.07f,Props::vanished).missing.empty(),"New map reused object ID");
    Props pause;
    pause.establish();
    expect(pause.sample(.07f,Props::vanished,401).missing.empty(),"Interrupted captures reused a prop");
    Props walk;
    walk.establish();
    auto travelled=avatar;travelled.position[0]+=5.1f;
    expect(walk.sample(.07f,Props::vanished,170,travelled).missing.empty(),"Too much travel");
    std::puts("PASS: stable props across a small turn, duplicate mesh placements, removal, motion, LOD, expiry and scene changes.");
}
void crowd() {
    constexpr unsigned n=1600;
    std::shared_ptr<Program> programs[]={std::make_shared<Program>(),std::make_shared<Program>()};
    auto material=std::make_shared<Material>();
    material->program=std::make_shared<PixelProgram>();
    material->program->fixedCoverage=true;
    std::vector<Snapshot> draws(n);
    SurfaceMesh mesh;
    for(unsigned i=0;i<n;++i) {
        auto& d=draws[i];
        d.material=material;d.vs=programs[i%2];d.indices.resize(60);d.stride=36;
        // Distinct shape hints with a dense but regular arrangement.
        d.vb.resize(36);
        for(size_t k=0;k<d.vb.size();++k) d.vb[k]=uint8_t((i>>(k%2?8:0))&255);
        mesh.parts.push_back({i,clip});
    }
    CameraFit fit;
    Catalog catalog;
    std::vector<double> costs;
    for(unsigned j=1;j<=60;++j) {
        auto camera=orbit(.09f*std::sin(j*.2f),-.04f);
        for(unsigned i=0;i<n;++i) {
            Rigid object{{1,0,0},{0,1,0},{0,0,1},{}};
            object.p=Point::read(avatar.position)+Point{float(i%40)-20,5,float(i/40)+8};
            draws[i].cb=buffer(object,camera,i%2);
        }
        const auto start=std::chrono::steady_clock::now();
        Evidence evidence;
        evidence.fit=fit.update(camera,avatar,draws,mesh,j,50*j);
        const auto fringe=catalog.update(camera,avatar,draws,fit.landmarks(),j,50*j,evidence,fit.actors());
        costs.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
        expect(!evidence.fit.corrected && evidence.fit.examined==1536 && evidence.fit.matrices==1536,
               "Candidate ceiling or stable camera failed in dense scene");
        expect(catalog.size()<=Catalog::capacity && fringe.missing.empty(),"Dense catalog exceeded its budget");
        if(j>=4) expect(evidence.confirmed>=1500,"Stable landmarks lost at capacity");
    }
    // A crowd can exhaust both the landmark budget and the old
    // 256-part body list before an idle actor is submitted. Its equipment
    // must still lose permission, without suppressing the entire block.
    auto camera=orbit(.09f*std::sin(60*.2f),-.04f);
    constexpr unsigned nearGear=20+20*40,farProp=nearGear+10;
    for(unsigned i=0;i<=256;++i) {
        auto skin=draws[i<256?20:nearGear];
        skin.layout.push_back({"BLENDINDICES"});
        mesh.parts.push_back({unsigned(draws.size()),clip});
        draws.push_back(std::move(skin));
    }
    Evidence late;
    late.fit=fit.update(camera,avatar,draws,mesh,61,3050);
    const auto last=catalog.update(camera,avatar,draws,fit.landmarks(),61,3050,late,fit.actors());
    expect(fit.actors().size()==2 && late.fit.examined==1536,
           "A late actor was lost or its identical body parts repeated");
    expect(last.tag(nearGear)==liveOnly && last.tag(farProp)>liveOnly,
           "Character protection failed beyond the landmark or body-part limit");
    std::sort(costs.begin(),costs.end());
    std::printf("PASS: dense synthetic scene, 1536 landmarks checked per capture. Median %.3f ms, p95 %.3f ms.\n",
                costs[30],costs[56]);
}
// The world matrices of one frame agree on a view, but the reported camera
// is half a metre away and neither turn, arm nor step explains it.
void disputes() {
    Scene data;
    CameraFit fit;
    unsigned seq=0;
    const auto sample=[&](const good_render::Camera& truth,good_render::Camera reported) {
        data.pose(truth,true);
        for(unsigned i=9;i<data.draws.size();++i)
            data.draws[i].cb=buffer({{1,0,0},{0,0,-1},{0,1,0},{float(i*7)-55.f,20.f,330.f+float(i)}},truth,i%3==0);
        const auto before=Rigid::from(reported);
        ++seq;
        auto stats=fit.update(reported,avatar,data.draws,data.mesh,seq,100+seq*50);
        expect(stats.corrected || Rigid::from(reported).agrees(before,1.e-6f,1.e-5f),"A disputed camera was moved");
        return stats;
    };
    for(unsigned i=0;i<4;++i) {
        const auto c=orbit(.01f*i,-.2f);
        const auto stats=sample(c,c);
        expect(!stats.conflict && !stats.corrected && stats.inliers>=4,"Aligned scene disputed");
    }
    for(int axis=0;axis<3;++axis) {
        const auto truth=orbit(.05f+.01f*axis,-.2f);
        auto wrong=truth;
        wrong.position[axis]+=.5f;
        const auto stats=sample(truth,wrong);
        expect(stats.conflict==1 && !stats.corrected,"Half a metre of disagreement went unnoticed");
        // Landmarks placed with the wrong camera must not outvote a
        // good correction in the following scene.
        const auto next=orbit(.06f+.01f*axis,-.2f);
        const auto slip=sample(next,orbit(.075f+.01f*axis,-.192f));
        expect(slip.corrected==1 && !slip.conflict,"A disputed scene spoiled the next correction");
        auto slight=next;
        slight.position[axis]+=.03f;
        expect(!sample(next,slight).conflict,"A small error counted as a dispute");
    }
    // Without a world consensus there is nothing to dispute the report with.
    for(auto& d:data.draws) d.vs=data.programs[0];
    const auto truth=orbit(.1f,-.2f);
    auto wrong=truth;wrong.position[0]+=.5f;
    expect(!sample(truth,wrong).conflict,"One program disputed the camera");
    Evidence total,one;
    one.fit.conflict=one.fit.withheld=1;
    total.add(one);total.add(one);
    expect(total.fit.conflict==2 && total.fit.withheld==2,"Disputes missing from the report");
}
// Drive the gate as the display does. Whatever the evidence says, scenes
// keep arriving on screen.
void gate() {
    constexpr unsigned stale=650;
    for(unsigned interval:{4u,11u,33u,83u,120u,200u,400u,700u}) for(unsigned build:{0u,40u,150u}) {
        SceneGate g;
        uint64_t shown=1000,last=1000;
        unsigned held=0;
        for(unsigned i=1;i<400;++i) {
            const uint64_t now=1000+uint64_t(i)*interval;
            if(g.withhold(true,now,shown,stale)) {
                ++held;
                expect(now-last<=stale/2+interval,"Withholding outlived the view it protects");
                continue;
            }
            shown=now>build?now-build:0;last=now;
        }
        expect(held<=SceneGate::most,"A lasting dispute kept withholding scenes");
        expect(interval>200 || held>0,"An isolated disputed scene was shown");
        expect(!g.withhold(false,400000,399990,stale) && g.withhold(true,400010,400000,stale),"Gate did not rearm");
    }
    SceneGate g;
    expect(!g.withhold(true,5000,0,stale) && !g.withhold(true,5010,5005,stale),"Withheld with nothing on display");
    g.reset();
    expect(!g.withhold(true,5000,4500,stale),"Withheld behind an old scene");
    g.reset();
    expect(!g.withhold(true,5000,6000,stale),"Withheld with a clock that ran backwards");
    g.reset();
    expect(g.withhold(true,5000,4990,stale) && !g.withhold(true,5250,4990,stale) &&
           !g.withhold(true,5260,5250,stale),"Time limit missed");
    std::mt19937 random(7);
    for(unsigned mask=1;mask<8;++mask) {
        g.reset();
        uint64_t now=1000,shown=1000;
        unsigned run=0;
        for(unsigned i=0;i<20000;++i) {
            now+=5+random()%180;
            if(g.withhold((random()&7)<=mask,now,shown,stale)) expect(++run<=SceneGate::most,"Three scenes in a row withheld");
            else {run=0;shown=now;}
        }
    }
    std::puts("PASS: disputed scenes withheld at most twice or 250 ms, then shown.");
}
void reject() {
    Scene data;
    CameraFit fit;
    auto reported=orbit(.3f,.04f);
    const auto captured=orbit(.32f,.04f);
    data.pose(captured,true);
    for(auto& d:data.draws) d.vs=data.programs[0];
    expect(!fit.update(reported,avatar,data.draws,data.mesh,1,10).corrected,"Single program steered the camera");
    for(unsigned i=0;i<data.draws.size();++i) data.draws[i].vs=data.programs[i%2];
    for(auto& d:data.draws) d.overlay=OverlayBlend::Add;
    expect(!fit.update(reported,avatar,data.draws,data.mesh,2,20).matrices,"Blended overlay voted");
    for(auto& d:data.draws) {d.overlay=OverlayBlend::None;d.layout.push_back({"BLENDINDICES"});}
    expect(!fit.update(reported,avatar,data.draws,data.mesh,3,30).matrices,"Skeleton voted");
    for(auto& d:data.draws) {d.layout.clear();d.cb.resize(24);}
    expect(!fit.update(reported,avatar,data.draws,data.mesh,4,40).matrices,"Truncated matrix voted");
    data.pose(captured,false);
    expect(!fit.update(reported,avatar,data.draws,data.mesh,10,1500).corrected,"New world inherited previous landmarks");
    data.pose(reported,false,12);
    expect(!fit.update(reported,avatar,data.draws,data.mesh,11,1550).corrected,"Moving props moved the world");
    // One hovering object can contain many programs and submeshes
    // with a shared origin. Its motion is never evidence of a slip.
    const Rigid vehicle{{1,0,0},{0,1,0},{0,0,1},{-80,35,315}};
    for(auto& d:data.draws) d.cb=buffer(vehicle,reported,false);
    fit.reset();
    fit.update(reported,avatar,data.draws,data.mesh,20,2000);
    for(auto& d:data.draws) d.cb=buffer(vehicle,captured,false);
    expect(!fit.update(reported,avatar,data.draws,data.mesh,21,2050).corrected,
           "Multipart vehicle moved the camera");
    data.pose(captured,true);
    auto other=orbit(.9f,-.21f);
    expect(!fit.update(other,avatar,data.draws,data.mesh,12,1700).corrected,"Unrelated camera accepted");
}
}

void testSavedMotion() {
    using namespace vr::scenery;
    const auto matrix=[](float a,Point p) {
        const float x=std::cos(a),y=std::sin(a);
        return std::array<float,16>{x,0,y,p.x,0,1,0,p.y,-y,0,x,p.z,0,0,0,1};
    };
    for(unsigned order:{0u,1u}) {
        Scene d;
        d.draws.resize(6);
        MotionHistory history;
        auto step=[&](unsigned index,bool active,bool spin,bool moved=false,bool swap=false) {
            const auto camera=orbit(.02f*index,.1f);
            d.mesh.parts.clear();
            for(unsigned i=0;i<d.draws.size();++i) {
                auto& s=d.draws[i];
                if(!active && i<4) continue;
                d.mesh.parts.push_back({i,clip});
                const auto pos=Point{40.f+float(i),8,345};
                // One static post, a rotating sail with fixed pivot,
                // a translating weapon and a second static structure.
                float a=i==1 && spin?.002f*index:0.f;
                Point p=pos;
                if(i==2) p.x+=index*.03f;
                if(moved && i==0) p.z+=.04f;
                auto world=matrix(a,p);
                auto view=matrix(.02f*index+a,Rigid::from(camera).local(p));
                auto projection=matrix(.02f*index,{});
                const unsigned r=order?7:4;
                s.cb.assign((r+12)*16,0);
                std::memcpy(s.cb.data()+r*16,projection.data(),64);
                std::memcpy(s.cb.data()+(r+4)*16,order?view.data():world.data(),64);
                std::memcpy(s.cb.data()+(r+8)*16,order?world.data():view.data(),64);
                if(i==3) s.transientGeometry=true;
                if(i==4) s.layout={{"BLENDINDICES"}};
                if(swap && i==0) s.cb.clear();
            }
            return history.update(camera,avatar,d.draws,d.mesh,index,index*50);
        };
        auto a=step(1,true,true),b=step(2,true,true),c=step(3,true,true);
        expect(!a.tag(0) && !b.tag(0) && c.tag(0) && c.tag(5),"Stationary placement window");
        expect(!c.tag(1) && !c.tag(2) && !c.tag(3) && !c.tag(4),"Rotating, held, streamed or animated object retained");
        auto missing=step(4,false,true);
        expect(missing.claim(c.tag(0)) && !missing.claim(c.tag(0)) &&
               !missing.claim(c.tag(5)) && missing.absent.size()==1,"Missing or duplicated edge surface");
        auto back=step(5,true,true);
        expect(back.tag(0)==c.tag(0) && !back.claim(c.tag(0)),"Unmoved object lost its identity or doubled its live draw");
        // The copy saved before the first gap has the same exact pose.
        auto again=step(6,false,true);
        expect(again.needs(c.tag(0)) && again.claim(c.tag(0)) && !again.claim(c.tag(0)),
               "A surface dropped twice in one turn could not use its saved copy");
        again.resident(c.tag(0));
        expect(!again.needs(c.tag(0)),"A supplied surface asked for another saved view");
        back=step(7,true,true);
        auto shifted=step(8,true,true,true);
        expect(!shifted.tag(0) && !shifted.claim(back.tag(0)),"Moved object kept a historical copy");
        for(unsigned t=9;t<=11;++t) step(t,true,true,true);
        auto invalid=step(12,true,true,true,true);
        expect(!invalid.tag(0) && invalid.absent.empty(),"Invalid placement treated as offscreen");
        auto gap=step(20,false,true);
        expect(!history.size() || (gap.absent.empty() && !gap.tag(5)),"Catalog crossed a skipped world");
        // A new level of detail takes over at the same placement. Parts of
        // a larger group sharing one origin must not retire each other.
        for(unsigned copies:{1u,6u}) {
            Scene swap;
            swap.draws.resize(copies+1);
            MotionHistory lod;
            MotionPermits::Id original{};
            for(unsigned i=1;i<=6;++i) {
                const auto camera=orbit(.02f*i,.1f);
                swap.mesh.parts.clear();
                for(unsigned k=0;k<=copies;++k) {
                    // Draw 0 leaves as the last draw arrives.
                    if((k==0 && i>=5) || (k==copies && i<5)) continue;
                    auto& s=swap.draws[k];
                    s.indices.assign(60+6*k,0);
                    s.cb.assign(16*16,0);
                    const Point p{40,8,345};
                    const auto projection=matrix(.02f*i,{}),world=matrix(0,p),
                               view=matrix(.02f*i,Rigid::from(camera).local(p));
                    std::memcpy(s.cb.data()+4*16,projection.data(),64);
                    std::memcpy(s.cb.data()+8*16,order?view.data():world.data(),64);
                    std::memcpy(s.cb.data()+12*16,order?world.data():view.data(),64);
                    swap.mesh.parts.push_back({k,clip});
                }
                auto permits=lod.update(camera,avatar,swap.draws,swap.mesh,i,i*50);
                if(i==4) {original=permits.tag(0);expect(original!=0,"Level of detail fixture");}
                if(i>=5) expect(permits.claim(original)==(copies>1),
                                copies>1?"A shared origin retired unrelated scenery":"Two levels of detail drawn together");
            }
        }
        history.reset();
        for(unsigned i=1;i<=4;++i) {
            auto& s=d.draws[0];
            const auto camera=orbit(.02f*i,.1f);
            const Rigid base{{1,0,0},{0,1,0},{0,0,1},{}};
            s.cb=buffer(base,camera,false);
            s.cb.resize(23*16);
            auto common=matrix(.02f*i,{}),v=matrix(.02f*i,{0,0,300});
            auto w=matrix(0,(Point::read(avatar.position)+Point{0,1.45f,0})*clip.unitsPerMeter);
            std::memcpy(s.cb.data()+8*16,common.data(),64);
            std::memcpy(s.cb.data()+12*16,order?v.data():w.data(),64);
            std::memcpy(s.cb.data()+16*16,order?w.data():v.data(),64);
            d.mesh.parts={{0,clip}};
            auto held=history.update(camera,avatar,d.draws,d.mesh,i,i*60);
            expect(!held.tag(0) && !held.absent.size(),"An idle player's gear earned a stationary permit");
        }
    }
}

// The first scene is measured on a small raster. It once gave 39.2963 units
// per metre, and then no scene of the session had its camera corrected.
void roughScale() {
    static_assert(wholeInch(39.2963f)==wholeInch(39.37f) && wholeInch(1.f)==1.f && wholeInch(38.f)==38.f);
    unsigned fixed[2]{};
    float apart[2]{};
    for(unsigned rounded=0;rounded<2;++rounded) {
        Scene scene;
        for(auto& p:scene.mesh.parts) p.source.unitsPerMeter=rounded?wholeInch(39.2963f):39.2963f;
        CameraFit fit;
        // He looks ahead, then the camera turns a third of a degree per scene
        // and the draws are one tick behind the report.
        for(unsigned i=0;i<40;++i) {
            const float yaw=i<8?0.f:.006f*float(i-8),before=i<9?0.f:.006f*float(i-9);
            auto camera=orbit(yaw,-.2f);
            const auto drawn=orbit(before,-.2f);
            scene.pose(drawn,true);
            const auto r=fit.update(camera,avatar,scene.draws,scene.mesh,i+1,1000+i*50);
            fixed[rounded]+=r.corrected;
            const auto have=Rigid::from(camera),want=Rigid::from(drawn);
            apart[rounded]=std::max(apart[rounded],57.3f*std::sqrt((have.z-want.z).norm2()));
        }
    }
    std::printf("A rough scale: %u scenes corrected as measured, off by %.3f deg. %u as whole inches, off by %.4f deg.\n",
                fixed[0],apart[0],fixed[1],apart[1]);
    expect(!fixed[0] && apart[0]>.3f,"The rough scale is no longer the case that failed");
    expect(fixed[1]==31 && apart[1]<.002f,"A rough scale turned the camera correction off");
}
// A wall pushes the game's camera towards the player while the head turns: it
// runs metres between two reports, on an arc with a changing arm, and the scene
// is drawn part of the way. The measured camera used to be refused, and the
// scene stood beside its place for one picture. The same after a slow frame,
// when the last report used to be forgotten. A camera beside that way or with
// another view stays refused.
// The source camera swept 1.54 m past a wall while the eye stayed within
// 1 mm. A rigid fit to the two depth buffers found ~31 cm of false travel.
// Reconstruct the relative poses only, with the game location removed.
void wallTurn() {
    const auto camera=orbit(1.33651f,-.05984f);
    const auto report=Rigid::from(camera);
    auto drawn=Rigid::from(orbit(1.33651f+.00942f,-.05984f));
    drawn.p=report.p+Point{.28349f,.09084f,.06694f};
    const auto from=Rigid::from(orbit(1.33651f+.05312f,-.05986f));
    WalkAvatar::View last{};
    (report.p+Point{1.39154f,.44278f,.48800f}).write(last.p);
    from.z.write(last.forward);from.y.write(last.up);last.valid=true;
    const OrbitSample arm{13.79f,7.08f,0,true};
    expect(switches::longWay.on(),"Long camera sweeps disabled in the candidate");
    for(bool enabled:{false,true}) {
        LiveSwitch::set("long-way",enabled);
        Registration evidence{};
        evidence.inliers=91;
        auto out=camera;
        const bool accepted=ViewRegistration::apply(report,drawn,arm,true,true,evidence,out,{},&last);
        if(!enabled) {
            expect(!accepted && evidence.refusal==3 && Rigid::from(out).agrees(report,.00001f,.0001f),
                   "Wall turn no longer reproduces the original no-step refusal");
            continue;
        }
        expect(accepted && evidence.corrected && evidence.behind &&
               evidence.displacement>.30f && evidence.displacement<.31f &&
               Rigid::from(out).agrees(drawn,.00001f,.0001f),"31 cm wall-turn shift survived camera registration");
        // A change in the camera arm alone must never pull the player.
        expect(Point::read(evidence.pivot).norm2()==0,"Stationary player followed a camera collision");
        expect(Rigid::from(camera).agrees(report,.00001f,.0001f),"Modified the native camera");
        std::printf("Wall turn with no player step, 91 votes. Registered %.3f m and %.3f degrees, avatar unchanged.\n",
                    evidence.displacement,evidence.degrees);
    }
}
void longWay() {
    const auto old=avatar;
    unsigned taken[2]{},cases[2]{},wrong=0,wrongTaken=0;
    float worst=0,apart=0;
    for(int on=0;on<2;++on) for(double ms:{25.,140.}) for(float turn:{.02f,.09f,.2f}) for(float push:{.4f,2.f,4.f}) {
        expect(LiveSwitch::set("long-way",on!=0),"The switch of the long way is missing");
        Scene data;
        auto feed=std::make_shared<AnimationFeed>();
        auto approx=clip;approx.unitsPerMeter*=.99969f;
        feed->reference=approx;
        avatar=old;
        WalkTravel history;
        double clock=1000;
        float yaw=.23f,arm=0;
        const auto at=[&](float yaw,float shorter) {
            auto c=orbit(yaw,-.21f);
            // Towards the player along the view, as a wall does it.
            (Point::read(c.position)+Point::read(c.front)*shorter).write(c.position);
            return c;
        };
        for(int i=0;i<90;++i) {
            const auto before=at(yaw,arm);(void)before;
            const float yaw0=yaw,arm0=arm;
            const bool jump=i>30 && i%6==0;
            if(jump) {yaw+=(i%12?-1:1)*turn;arm=arm>0?0.f:push;}
            // Position and view do not run in step: the arm leads.
            const bool lie=jump && i%18==0;
            auto truth=jump?at(yaw0+(yaw-yaw0)*.62f,arm0+(arm-arm0)*.7f):at(yaw,arm);
            const auto reported=at(yaw,arm);
            if(lie) {
                const auto away=(Point::read(truth.position)-Point::read(reported.position));
                (Point::read(truth.position)+Point{0,1,0}*(.6f*std::sqrt(away.norm2())+.3f)).write(truth.position);
            }
            const auto measured=history.finish(avatar,clock+=jump?ms:25.,&reported);
            data.pose(truth,true);
            AnimationFrame f;
            f.camera=reported;f.player=measured;
            for(unsigned j=0;j<data.draws.size();++j) {
                feed->witness[j+1]={uintptr_t(j%2+1),j+1};
                expect(f.place(j+1,data.draws[j].cb.data(),unsigned(data.draws[j].cb.size())),"Invalid pose on a long way");
            }
            const auto stats=feed->registerView(f);
            if(!jump) {if(i>30) expect(f.registered && !stats.corrected,"Changed an aligned frame between long ways");continue;}
            if(lie) {++wrong;wrongTaken+=stats.corrected;continue;}
            ++cases[on];
            apart=std::max(apart,std::sqrt((Point::read(truth.position)-Point::read(reported.position)).norm2()));
            if(std::getenv("GW2VR_LONG_WAY") && on && cases[1]%5==0) std::printf("ms %.0f turn %.2f push %.1f: corrected %u refusal %u inliers %u conflict %d previous %d\n",ms,turn,push,unsigned(stats.corrected),unsigned(stats.refusal),stats.inliers,int(f.conflict),int(measured.previous.valid));
            if(!stats.corrected || f.conflict) continue;
            ++taken[on];
            worst=std::max(worst,std::sqrt((Point::read(f.camera.position)-Point::read(truth.position)).norm2()));
        }
    }
    // Many draws that agree are the camera of the picture, without any report to
    // lean on. Not a tilted view, not one far beyond the arm, not a few draws.
    {
        const auto camera=orbit(.32f,-.21f);
        const auto reported=Rigid::from(camera);
        const auto arm=OrbitSample::read(camera.position,camera.front,old.position);
        const auto elsewhere=Rigid::from(orbit(.47f,-.24f));
        for(int i=0;i<7;++i) {
            LiveSwitch::set("long-way",i!=1);
            Registration evidence{};evidence.inliers=i==2?18:40;
            auto pose=elsewhere;
            pose.p=pose.p+Point{.7f,.25f,-.4f};
            if(i==3) {const float c=std::cos(.02f),t=std::sin(.02f);const auto x=pose.x,y=pose.y;pose.x=x*c+y*t;pose.y=y*c-x*t;}
            if(i==4) pose.p=pose.p+Point{14,0,0};
            // Shifted but not turned, as a wrong scale of the world would do it.
            if(i==6) {pose=reported;pose.p=pose.p*1.0008f+Point{.3f,0,0};}
            auto sample=camera;
            const bool ok=ViewRegistration::apply(reported,pose,arm,true,i!=5,evidence,sample,{},nullptr);
            expect(ok==(i==0),"The camera of the picture was refused, or a doubtful one taken");
            if(ok) expect(Rigid::from(sample).agrees(pose,.00001f,.001f) && !evidence.behind,"The measured camera was changed");
        }
    }
    // The view is already the report's, only the place lags behind on a crooked
    // way. Not half the way beside it, not past its ends, not with few draws.
    {
        const auto camera=orbit(.32f,-.21f);
        const auto reported=Rigid::from(camera);
        const auto arm=OrbitSample::read(camera.position,camera.front,old.position);
        const Point way{1.2f,.3f,-.5f},across=Point{0,1,0}-way*(Point{0,1,0}.dot(way)/way.norm2());
        const float length=std::sqrt(way.norm2()/across.norm2());
        WalkAvatar::View last{};
        (reported.p-way).write(last.p);reported.z.write(last.forward);reported.y.write(last.up);last.valid=true;
        for(int i=0;i<6;++i) {
            LiveSwitch::set("long-way",i!=1);
            Registration evidence{};evidence.inliers=i==2?18:40;
            auto pose=reported;
            const float part=i==4?1.3f:i==5?-.3f:.7f,beside=i==3?.5f:.2f;
            pose.p=reported.p-way*(1-part)+across*(length*beside);
            auto sample=camera;
            const bool ok=ViewRegistration::apply(reported,pose,arm,true,true,evidence,sample,{},&last);
            expect(ok==(i==0),"A camera lagging behind its report was refused, or a wrong one taken");
            if(ok) expect(Rigid::from(sample).agrees(pose,.00001f,.001f) && evidence.behind,"The lagging camera was changed");
        }
    }
    avatar=old;
    LiveSwitch::set("long-way",true);
    std::printf("A long way between two camera reports, up to %.2f m: %u of %u drawn cameras taken without the switch, %u of %u with it, off by at most %.4f m. Wrong cameras taken: %u of %u.\n",
                apart,taken[0],cases[0],taken[1],cases[1],worst,wrongTaken,wrong);
    expect(cases[1]>60 && wrong>30,"The fixture of the long way is empty");
    expect(taken[1]==cases[1] && worst<.01f,"A camera on a long way between two reports was refused");
    expect(taken[0]*2<cases[0],"The fixture shows no fault without the switch");
    expect(!wrongTaken,"A camera beside the way was taken");
}
// The game tells his position about 25 times a second, not once per picture:
// at ten metres a second the steps are 0, 0.40 and now and then 0.79 m. Some
// pictures are drawn halfway from the last camera report to this one or at the
// last one. A step was allowed 4 cm and 2 cm for every ms of the picture, 60 cm
// at most. So ONE report in a SHORT picture was a leap, under 18 ms at this
// speed (that is what the flight of 25 December shows, 0.40 m in the middle of
// 868 refusals), and on a fast mount every one. The reported camera stayed
// although ninety draws agreed on another, and the whole world stood 17 to 23 cm
// further along, in one of four new worlds. The faster the PC, the more often.
void doubleReports() {
    const auto old=avatar;
    std::string wrong;
    enum Course {Runs,StartsAndStops,Turns,FastGame,courses};
    static constexpr const char* names[courses]{"runs","starts, stops","head turns","fast game"};
    for(const bool fix:{false,true}) for(unsigned course=0;course<courses;++course) for(const float speed:{5.4f,10.f,20.f,30.f}) {
        unsigned off=0,twice=0,missed=0,poses=0,aligned=0;
        float worst=0,worstPose=0,apart[2]{},starting[2]{};
        for(unsigned start=1;start<=4;++start) {
            Scene data;
            CameraFit fit;
            auto feed=std::make_shared<AnimationFeed>();
            auto approx=clip;
            approx.unitsPerMeter*=.99969f;
            for(auto& part:data.mesh.parts) part.source=approx;
            feed->reference=approx;
            WalkTravel history;
            unsigned seed=start*7919u;
            double ms=1000,before=1000;
            const auto from=Point::read(old.position);
            Point told=from;
            // Every other second he stands, in one of the courses.
            const auto ran=[&](double t) {
                const double s=(t-1000)*.001,whole=2*std::floor(s*.5);
                return course==StartsAndStops ? .5*whole+std::min(1.,s-whole) : s;
            };
            const auto at=[&](double t){return from+Point{speed*float(ran(t)),0,0};};
            const auto view=[&](double t) {
                avatar=old;
                auto c=orbit(.23f+(course==Turns ? .5f*float(std::sin(.0025*(t-1000))) : 0.f),-.21f);
                (Point::read(c.position)+(at(t)-from)).write(c.position);
                return c;
            };
            for(int i=0;i<400;++i) {
                seed=seed*1103515245u+12345u;
                // He stands at first, so that the scale of the world is known.
                const bool ready=i>=24;
                const double t=i<20 ? 1000 : ms,clock=1.+(i<20 ? i*33. : 660+t-1000);
                const auto now=at(1000+40*std::floor((t-1000)/40));
                auto reported=view(t);
                now.write(avatar.position);
                // As the add-on asks: before the end of the picture, then at it.
                const auto measured=history.sample(avatar,clock,fix);
                const auto own=history.finish(avatar,clock,&reported,fix); // the poses ask at its end
                const float part=ready ? .5f*float((seed>>18)%3) : 1.f;
                const auto truth=view(before+(t-before)*part);
                now.write(avatar.position);
                data.pose(truth,true);
                AnimationFrame f;
                f.camera=reported;f.player=own;
                for(unsigned j=0;j<data.draws.size();++j) {
                    auto& d=data.draws[j];
                    feed->witness[j+1]={uintptr_t(j%2+1),j+1};
                    expect(f.place(j+1,d.cb.data(),unsigned(d.cb.size())),"Invalid pose of a fast runner");
                }
                feed->registerView(f);
                const auto wanted=Point::read(truth.position);
                const auto miss=[&](const good_render::Camera& c){return std::sqrt((Point::read(c.position)-wanted).norm2());};
                const float shift=miss(reported);
                const auto scene=fit.update(reported,measured,data.draws,data.mesh,i+1,uint64_t(99+clock));
                if(ready && shift>.02f) {
                    ++off;twice+=std::sqrt((now-told).norm2())>.06f*speed;missed+=!scene.corrected;poses+=!f.registered;
                    worst=std::max(worst,miss(reported));
                    // What the world draws of him stands at the moment of its
                    // draws. How far from where a world without a correction
                    // puts it, by the reported feet and by those set back.
                    if(scene.corrected) for(int set:{0,1}) {
                        auto seat=measured;
                        if(set) seatWithDraws(seat,scene);
                        const auto drawn=at(before+(t-before)*part)-Point::read(seat.position),usual=at(t)-now;
                        // Once he has run for a quarter of a second his speed is known.
                        const bool steady=std::sqrt((at(t)-at(std::max(1000.,t-250))).norm2())>.24f*speed;
                        auto& most=steady ? apart[set] : starting[set];
                        most=std::max(most,std::sqrt((drawn-usual).norm2()));
                    }
                    if(f.registered) worstPose=std::max(worstPose,miss(f.camera));
                } else if(ready) {
                    ++aligned;
                    if(miss(reported)>.02f) wrong="An aligned picture was moved";
                }
                told=now;before=t;
                if(i>=20) ms+=course==FastGame ? 8+double((seed>>24)%9) : 22+double((seed>>24)%24);
            }
        }
        std::printf("%-13s %4.1f m/s, 25 reports a second, %s: %3u pictures drawn beside their report, %2u with two reports at once. Kept the wrong camera %2u, off by up to %.3f m. Poses withheld %2u, else within %.4f m. His parts in it beside his body by up to %.3f m, with the feet set back %.3f (starting and stopping %.3f and %.3f).\n",
                    names[course],speed,fix?"several kept":"as before   ",off,twice,missed,worst,poses,worstPose,apart[0],apart[1],starting[0],starting[1]);
        expect(off>150 && aligned>50,"The fast runner is empty");
        if(fix) expect(speed<7 || apart[0]>.12f,"The fixture does not show his parts beside him");
        // While he starts nobody can tell his way from a wall that pushes the
        // camera, so little is set back. Never may it be worse than without.
        if(apart[1]>.015f+.002f*speed || starting[1]>starting[0]+.001f) wrong="What the world draws of him stands beside his body";
        if(!fix) expect(speed<7 || (missed && worst>.1f),"The fast runner does not show the hopping world");
        // From a stand he can be too fast for what is known of him, once per start
        // (four runs, eight starts in each of one course, one in the others).
        else if(missed>(course==StartsAndStops ? 4*8u : 4u) || worstPose>.002f || (!missed && worst>.002f))
            wrong="A world beside its report was shown with the reported camera";
    }
    // He stands and a wall pushes the camera, or he runs and it does: that is no
    // way of his, and his parts may not go with it.
    for(const float room:{0.f,.6f}) {
        WalkAvatar he;he.valid=true;he.room=room;
        Registration fit;fit.corrected=1;fit.slip[2]=-3;
        auto seat=he;seatWithDraws(seat,fit);
        if(Point::read(seat.position).norm2()>0) wrong="A wall moved his feet";
        fit.behind=1;fit.pivot[0]=-.2f;
        seat=he;seatWithDraws(seat,fit);
        if(!scenery::nearPoint(Point::read(seat.position),Point{-.2f,0,0},.001f)) wrong="His own way back is not taken beside a wall";
        fit.corrected=0;
        seat=he;seatWithDraws(seat,fit);
        if(Point::read(seat.position).norm2()>0) wrong="A world without a correction moved his feet";
    }
    // A leap is still none: a blink or a gate within one picture.
    for(const float speed:{0.f,10.f}) for(const float leap:{3.f,50.f}) for(const bool aside:{false,true}) {
        WalkTravel history;
        avatar=old;
        auto c=orbit(.23f,-.21f);
        double ms=1000;
        for(int i=0;i<30;++i) {ms+=30;avatar.position[0]=old.position[0]+speed*.001f*float(40*std::floor((ms-1000)/40));history.finish(avatar,ms,&c);}
        avatar.position[aside?2:0]+=leap;
        const auto after=history.sample(avatar,ms+30,true);
        if(after.previous.valid || after.moving) wrong="A leap was taken for running";
        history.finish(avatar,ms+30,&c);
        // And the leap itself is no speed to judge the next one by. Three metres
        // twice could be a mount that sets off. To keep the last report then does
        // no harm, the draws still have to show a camera on the way from it.
        avatar.position[0]+=leap;
        if(leap>10 && history.sample(avatar,ms+60,true).previous.valid) wrong="A second leap was taken for running";
        // Nor is it after he stood for a while: a few metres more are no run.
        if(speed==0 && leap>10) {
            WalkTravel still;
            avatar=old;
            for(int i=0;i<60;++i) still.finish(avatar,1000+30.*i,&c);
            avatar.position[0]+=leap;still.finish(avatar,2800,&c);
            avatar.position[0]+=2.5f;
            if(still.sample(avatar,2830,true).previous.valid) wrong="After a long stand a leap passed for a run";
            avatar=old;avatar.position[aside?2:0]+=2*leap;
        }
        // Another map: the capture forgets everything.
        history.reset();avatar.position[0]+=700;
        if(history.sample(avatar,ms+90,true).previous.valid) wrong="Another map kept the last report";
    }
    avatar=old;
    expect(wrong.empty(),wrong.c_str());
}
// A decoupled eye stays put while the game camera pitches, turns and
// briefly tilts on its arm. Both the scene capture and the separately
// sampled animation camera must invert the *whole* draw transform.
void pivotShake() {
    Scene scene(36);
    const auto seat=Rigid::from(orbit(0,-.19f));
    const auto rolled=[](good_render::Camera camera,float angle) {
        auto t=Rigid::from(camera);
        const auto x=t.x,y=t.y;
        t.x=x*std::cos(angle)+y*std::sin(angle);
        t.y=y*std::cos(angle)-x*std::sin(angle);
        t.write(camera);
        return camera;
    };
    float peak[2]{},uncorrected[2]{};
    unsigned missed[2]{},poses[2]{};
    for(int cold=0;cold<2;++cold) {
        CameraFit fit;
        AnimationFeed feed;
        feed.reference=clip;
        for(unsigned i=0;i<160;++i) {
            const bool settled=!cold && i<4;
            const float u=float(i)*.079f;
            const float yaw=.19f*std::cos(u),pitch=-.16f+.13f*std::sin(u);
            const auto report=orbit(yaw,pitch);
            const auto drawn=settled?report:rolled(orbit(yaw+.008f*std::sin(u*5.1f),
                pitch+.006f*std::cos(u*3.7f)),.005f*std::cos(u*3.1f));
            scene.pose(drawn,true);
            auto camera=report;
            const auto sceneProof=fit.update(camera,avatar,scene.draws,scene.mesh,i+1,1100+18*i);
            AnimationFrame pose;
            pose.camera=report;pose.player=avatar;
            for(unsigned j=0;j<scene.draws.size();++j) {
                const auto& d=scene.draws[j];
                feed.witness[j+1]={uintptr_t(j%2+1),j+1};
                expect(pose.place(j+1,d.cb.data(),unsigned(d.cb.size())),"No shake witness");
            }
            const auto proof=feed.registerView(pose);
            if(settled) continue;
            missed[cold]+=!sceneProof.corrected || sceneProof.conflict;
            poses[cold]+=!proof.corrected || pose.conflict || !pose.registered;
            for(float ipd:{-.032f,.032f}) {
                auto eye=seat;
                eye.p=seat.world({ipd,0,0});
                for(auto target:{Point{1.1f,1.6f,4},Point{-2.f,-1.f,9},Point{18,8,44}}) {
                    const auto point=Rigid::from(drawn).local(eye.world(target));
                    auto error=[&](const good_render::Camera& c) {
                        const auto q=eye.local(Rigid::from(c).world(point));
                        return 930.f*std::hypot(q.x/q.z-target.x/target.z,q.y/q.z-target.y/target.z);
                    };
                    peak[cold]=std::max({peak[cold],error(camera),error(pose.camera)});
                    uncorrected[cold]=std::max(uncorrected[cold],error(report));
                }
            }
        }
        std::printf("Turn with roll, cold %d: %u missed, %u poses, peak %.4f px (%.2f using report).\n",
                    cold,missed[cold],poses[cold],peak[cold],uncorrected[cold]);
    }
    expect(!missed[0] && !missed[1] && !poses[0] && !poses[1] &&
           std::max(peak[0],peak[1])<.12f && std::min(uncorrected[0],uncorrected[1])>10,
           "A changing bank at a proven pivot rocked the world");
    const auto camera=orbit(0,-.14f);
    const auto base=Rigid::from(camera);
    const auto arm=OrbitSample::read(camera.position,camera.front,avatar.position);
    for(unsigned i=0;i<7;++i) {
        auto pose=Rigid::from(rolled(i==6?camera:orbit(.012f,-.14f),i==4?.12f:.006f));
        if(i==3) pose.p.y+=.13f;
        Registration evidence{};evidence.inliers=i==1?12:36;
        auto result=camera;
        const bool ok=ViewRegistration::apply(base,pose,arm,i!=2,i!=5,evidence,result);
        expect(ok==(i==0 || i==6),"Weak, implausible or displaced frame accepted during roll, or true roll lost");
    }
}

int main() try {
    sceneTicket();pivotShake();roughScale();
    testSavedMotion();precision();running();jumping();wallTurn();longWay();doubleReports();travelChecks();circles();conflictedSamples();layerRegistration();
    testRegistration(true);testRegistration(false);disputes();gate();reject();visibility();crowd();
    std::puts("PASS: underconstrained, moving, skinned, blended and changed-world cameras ignored.");
} catch(const std::exception& e) {
    std::fprintf(stderr,"Scene registration failed. %s\n",e.what());
    return 1;
}
