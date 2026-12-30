// CPU-only sentinel test of a real hand changing after the bridge snapshot.
// Uses the same late hand and pose invalidation functions as Session.
// No claim of actual scanout, compositor timing or game hit adjudication.
namespace replay::pointer_parity {
using namespace vr;
constexpr int x=1241,y=924,w=pick_test::w,h=pick_test::h;
static void start(pick_test::Pair& a) {
    ax::clearField();ax::actions.gameplay=true;ax::castPoint.clear();
    ax::hand.pace.speed=0;publication={};
    livePointer=&ax::livePointerNow;
    a.input.travel=a.f.grid.travel=ax::hand.travel.load();
    pointerRig.store(a.rig);
    ax::submitPointer(a.input);
    check(ax::hand.track(window),"no relative hand");
}
static void stop(Rig& r) {
    livePointer=nullptr;
    headSample.enable(false);
    r.finish();
    ax::castPoint.clear();ax::clearField();ax::actions.gameplay=false;
    pointerRig.store({});publication={};
}
static PresentedPick submit(const pick_test::Frame& f,bool projected) {
    PointerPresentation pair{};
    pair.observe(0,&f,g.time);pair.observe(1,&f,g.time);
    const auto shown=pair.take(projected);
    presentedPick.store(shown);
    return shown;
}
enum class Change { Still, Raw, Click, Return, Early };
static void late(bool orbit,Change change,bool preview) {
    Rig r({"late"});
    pick_test::Pair a(x,y,.30f,1.f,orbit,g.time);
    start(a);
    const int dx=change==Change::Still ? 0:8;
    if(dx)raw(dx,0);
    const auto moved=ax::hand.travel.load();
    check(moved==a.input.travel+unsigned(dx!=0),"wrong raw travel count");
    auto f=a.f;
    check(refreshPointerHand(f),"no late hand");
    check(int(f.grid.x*w)==x+dx && int(f.grid.y*h)==y,"late UV did not follow raw packet");
    expect(f.grid.travel==moved && a.f.grid.travel==a.input.travel,"wrong late raw ordinal");
    check(locatePointer(f,a.rig,g.time),"could not locate late hand");
    const auto shown=submit(f,true);
    check(shown.time && shown.x==x+dx && shown.y==y,"wrong submitted hand");
    g.time+=40;
    pick_test::Pair b(x+dx,y,.34f,1.f,orbit,g.time);
    b.input.travel=moved;
    if(change!=Change::Early)ax::submitPointer(b.input);
    if(preview)pointerRig.store(b.rig); // B is under construction, no submit
    if(change==Change::Return) {raw(3,0);raw(-3,0);}
    const auto input=ax::pointerField.load();
    const auto rig=pointerRig.load();
    PointerMap::Pixel visible{};
    check(shown.project(input,w,h,visible),"visible point off image");
    const auto ray=input.updated(rig,g.time).pixel(x+dx,y,w,h);
    const bool apart=visible.x!=ray.x || visible.y!=ray.y;
    if(change==Change::Click) {
        r.dragLeft(true,0,0);
        const auto hover=ax::lastHover.load();
        expect(g.physicalLeft==1 && hover.x==visible.x && hover.y==visible.y,
               "left press missed the submitted hand");
        r.dragLeft(false,0,0);
        stop(r);
        return;
    }
    const auto prior=ax::actions.presented.load(),started=ax::actions.starts.load();
    event(WM_KEYDOWN,'E');drain();
    const auto got=ax::actions.target.load();
    const auto hover=ax::lastHover.load();
    const bool match=ax::actions.presented.load()==prior+1;
    const bool held=ax::castPoint.point.same(shown);
    check(ax::actions.starts==started+1 && got.delivered &&
          got.pixel.x==hover.x && got.pixel.y==hover.y,"invalid key or hover");
    const bool should=change!=Change::Return && change!=Change::Early;
    const bool received=got.pixel.x==visible.x && got.pixel.y==visible.y;
    const bool fresh=got.pixel.x==ray.x && got.pixel.y==ray.y;
    const auto name=change==Change::Still?"still":change==Change::Raw?"raw":
                    change==Change::Return?"return":"early";
    std::printf("parity orbit=%d nextRig=%d %s presented=%d held=%d ring=(%d,%d) ray=(%d,%d) got=(%d,%d) gap=%.2fpx\n",
        int(orbit),int(preview),name,int(match),int(held),visible.x,visible.y,ray.x,ray.y,
        int(got.pixel.x),int(got.pixel.y),std::hypot(double(visible.x-ray.x),double(visible.y-ray.y)));
    if(preview && change!=Change::Early)check(apart,"separate the pre-warp ray and submitted contact");
    expect(match==should && held==should && (should?received:fresh),"late sample broke submitted identity");
    event(WM_KEYUP,'E');drain();stop(r);
}
static void lost(bool orbit,bool afterSubmit) {
    Rig r({"loss"});
    pick_test::Pair a(x,y,.30f,1.f,orbit,g.time);
    headSample.enable(true);
    headSample.publish(headSample.ticket(),g.time,0,0,0,0,1,1000000000ll);
    const auto pose=headSample.read();
    check(pose.valid && pose.epoch,"no tracked pose");
    a.rig.epoch=a.f.grid.epoch=a.input.epoch=pose.epoch;
    start(a);
    check(submit(a.f,true).time!=0,"no first pair");
    g.time+=11;
    // Invalid views on the next frame, before another producer update.
    invalidatePointerTracking();
    if(afterSubmit) {
        PointerPresentation blank{};
        presentedPick.store(blank.take(false));
    }
    check(!pointerRig.load().time,"old rig survived view invalidation");
    check(!headSample.read().valid && headSample.read().epoch!=pose.epoch &&
          !presentedPick.load().time,"loss did not invalidate pose and presentation");
    const auto started=ax::actions.starts.load(),prior=ax::actions.presented.load();
    event(WM_KEYDOWN,'E');drain();
    const bool intercept=ax::actions.starts.load()!=started;
    const bool delivered=ax::actions.target.load().delivered;
    const bool held=ax::castPoint.live(g.time);
    std::printf("loss orbit=%d afterSubmit=%d intercepted=%d delivered=%d held=%d\n",
        int(orbit),int(afterSubmit),int(intercept),int(delivered),int(held));
    check(ax::actions.presented==prior,"unexpected submitted contact on loss");
    expect(!intercept && !delivered && !held,"old ray survived invalid tracking");
    event(WM_KEYUP,'E');drain();stop(r);
}
static void crossing(bool orbit) {
    Rig r({"route"});
    pick_test::Pair a(x,y,.30f,1.f,orbit,g.time);
    start(a);
    constexpr int dx=16;
    auto hud=std::make_shared<HudFrame>();
    hud->width=w;hud->height=h;hud->time=g.time;hud->generation=a.f.generation;hud->lens=pick_test::lens;
    hud->coverage.resize(w*h/16);
    hud->coverage[(y/4)*(w/4)+(x+dx)/4]=0x40;
    ax::submitPointer(a.input,hud);
    auto f=a.f;
    f.grid.route=PointerRoute::Panel;
    check(refreshPointerHand(f) && f.grid.route==PointerRoute::Panel,"same-pixel pin lost");
    f.grid.route=PointerRoute::World;
    raw(dx,0);
    check(refreshPointerHand(f) && f.grid.route==PointerRoute::Panel,"missed entry onto control");
    auto from=f;
    raw(-dx,0);
    check(refreshPointerHand(f) && f.grid.route==PointerRoute::World,"missed exit from control");
    // A repeated producer packet must get the same fresh hand.
    check(refreshPointerHand(from) && from.grid.travel==f.grid.travel &&
          from.grid.x==f.grid.x && from.grid.route==f.grid.route,"repeat diverged");
    // Windows moved past the delivered raw counts. Preview stays immediate.
    ax::hand.warped({497,400});
    auto preview=a.f;
    check(refreshPointerHand(preview) && int(preview.grid.x*w)>x &&
          preview.grid.travel==a.input.travel,"OS preview acquired a raw ordinal");
    ax::hand.warped({500,400});
    auto old=a.f;
    ++old.grid.epoch;
    check(refreshPointerHand(old) && old.grid.travel==a.input.travel,"new motion stamped old epoch");
    old=a.f;old.grid.orbit=!orbit;
    check(!refreshPointerHand(old),"old mode accepted late coordinates");
    old=a.f;--old.grid.width;
    check(!refreshPointerHand(old),"old extent accepted late coordinates");
    // Interleave the display between the counter and point writes.
    ++ax::hand.travel;
    old=a.f;
    check(refreshPointerHand(old) && old.grid.travel==a.input.travel,"queued count acquired a point");
    stop(r);
}
static void run() {
    for(bool orbit:{false,true}) {
        crossing(orbit);
        for(bool preview:{false,true})for(auto change:{Change::Still,Change::Raw,
            Change::Click,Change::Return,Change::Early})late(orbit,change,preview);
        lost(orbit,false);
        lost(orbit,true);
    }
}
} // namespace replay::pointer_parity
