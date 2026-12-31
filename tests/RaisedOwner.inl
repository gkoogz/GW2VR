// Header-only placement and the existing sentinel message queue. No device,
// captures or external calls. Test the same hand with and without UI relief.
#include "HudDraw.h"
namespace replay::raised_owner {
using pointer_parity::x;
using pointer_parity::y;
using pointer_parity::w;
using pointer_parity::h;
using vr::PointerRoute;

static unsigned widgetEdges{};
static bool accept(HWND owner,UINT code,WPARAM,LPARAM point) {
    if(owner!=window || !ax::panelInput.onWidget())return false;
    if(code!=WM_LBUTTONDOWN && code!=WM_LBUTTONUP)return false;
    check(point==MAKELPARAM(x,y),"widget received projected game pixel");
    const bool down=code==WM_LBUTTONDOWN;
    check(widgetEdges==unsigned(!down),"unbalanced widget edges");
    ++widgetEdges;
    ax::panelInput.buttons=down?1u:0u;
    return true;
}
static std::array<LONG,6> handoff(bool orbit,bool raised,bool sparse=false) {
    Rig r({"raised-owner"});
    pick_test::Pair a(x,y,.30f,1.f,orbit,g.time);
    pointer_parity::start(a);
    const auto down=g.time;
    const auto panels=ax::actions.panels.load(),arrived=ax::actions.arrived.load();
    const auto presented=ax::actions.presented.load(),bad=ax::actions.mismatch.load();
    const auto first=pointer_parity::submit(a.f,true);
    event(WM_KEYDOWN,'E');drain();
    const auto ground=ax::actions.target.load();
    check(ground.delivered && ax::castPoint.point.same(first) && ax::castPoint.live(g.time) &&
          (ground.pixel.x!=x || ground.pixel.y!=y),"need a separate held ground point");

    // A GW2 control appears under an unmoved hand. Enter through a fresh
    // producer decision, not by forcing a new route on a repeated packet.
    g.time=down+16;ax::actions.frame(g.time);
    auto hud=std::make_shared<vr::HudFrame>();
    hud->width=w;hud->height=h;hud->lens=a.f.lens;hud->generation=a.f.generation;
    hud->time=g.time;hud->sequence=a.f.sequence+1;
    hud->lowerWindow=hud->separateWindows=true;hud->extraRows=h;
    constexpr unsigned l=1176,t=876,right=1308,bottom=972;
    hud->window={l,t,right,bottom};
    hud->coverage.resize(w*h/16);
    std::vector<uint32_t> cells(hud->coverage.size());
    for(unsigned j=t/4;j<bottom/4;++j)for(unsigned i=l/4;i<right/4;++i) {
        if(sparse && i>=l/4+4)continue; // text far from the contact, same-colour fill
        hud->coverage[j*(w/4)+i]=0x40;
        cells[j*(w/4)+i]=16u<<21;
    }
    if(raised) {
        hud->recordFront(hud->window,cells.data(),w/4);
        check(!hud->front.bits.empty() && hud->relief.popup(l,t,right,bottom),"no supported popup");
        if(sparse){
            hud->relief.regions[0].shortcut=true;
            hud->front.actions.push_back({l,y-11,right,y+12});
            hud->front.buttons=hud->front.actions;
            hud->coverage[y/4*(w/4)+x/4]=0x80; // earlier detached name, later menu
            check(!hud->front.present(x,y) && hud->front.onAction(x,y),"sparse action setup");
        }
    }
    ax::submitPointer(a.input,hud);
    vr::Sample image{};image.hud=hud;
    auto& p=image.info;
    p.width=w;p.height=h;p.mapped=true;p.generation=a.f.generation;p.sequence=hud->sequence;
    p.camera=a.f.camera;p.lens=a.f.lens;p.grid=a.f.grid;p.cursorContact=a.f.cursorContact;
    p.cursorX=a.f.cursorX;p.cursorY=a.f.cursorY;
    p.grid.route=ax::pointerRoute(a.input,p.grid.x,p.grid.y,w,h,g.time,ax::clickAnchor.load());
    vr::HudDraw::Pair overlay{};overlay.image=&image;overlay.panel=a.rig.ui.panel;overlay.hud=true;
    check(vr::refreshPointerHand(p) && p.grid.route==PointerRoute::Panel && overlay.onControl(p),
          "fresh HUD did not own unchanged hand");
    vr::HudPlacement local;
    const auto* hit=overlay.contact(p,true,local);
    check(hit && std::abs(hit->metres/overlay.panel.metres-(raised?.970f:1.f))<.00001f &&
          p.cursorX==(x+.5f)/w && p.cursorY==(y+.5f)/h &&
          overlay.contact(p,false,local)==&overlay.panel,"wrong visible or missing-transfer contact");
    vr::PointerPresentation pair{};
    pair.observe(0,static_cast<const vr::FrameInfo*>(nullptr),g.time);
    pair.observe(1,static_cast<const vr::FrameInfo*>(nullptr),g.time);
    vr::presentedPick.store(pair.take(true));
    event(WM_MOUSEMOVE);drain();
    check(ax::castPoint.live(g.time),"ordinary hover cancelled grace");
    g.time=down+17;
    event(WM_KEYUP,'E');drain();
    const auto panel=ax::actions.target.load();
    const auto hover=ax::lastHover.load();
    check(!ax::castPoint.until && panel.delivered && panel.pixel.x==x && panel.pixel.y==y &&
          hover.x==x && hover.y==y && ax::actions.panels==panels+1,
          "panel release stole or retained the cast");

    // The old game's posted hover arrives after the standalone menu claims
    // this exact pixel. The widget gets one physical pair. Neither raw edge
    // nor the corresponding window edge may leak back to the client.
    g.time=down+32;ax::actions.frame(g.time);ax::followTip(window);
    check(ax::hoverPending==window && g.queue.size()==1,"no queued panel hover");
    const auto saved=ax::panelInput.widget;
    ax::panelInput.widget=&accept;widgetEdges=0;
    ax::menuPointer=true;ax::worldPointer=false;
    check(ax::settingsCamera(window,true),"standalone widget ownership unavailable");
    ax::actions.gameplay=false;ax::clearField(true);
    auto queued=g.queue.front();g.queue.pop_front();
    check(dispatch(queued).message==WM_NULL && !ax::hoverPending && ax::lastHover.load().x<0,
          "old panel hover crossed into Settings");
    POINT client{};
    check(ax::panelPoint(window,client) && client.x==x && client.y==y,"widget hand jumped");
    g.left=true;
    check(!raw(0,0,RI_MOUSE_LEFT_BUTTON_DOWN).usButtonFlags &&
          event(WM_LBUTTONDOWN,MK_LBUTTON).message==WM_NULL,"raw-first widget down leaked");
    g.time=down+44;g.left=false;
    check(event(WM_LBUTTONUP).message==WM_NULL,"widget up leaked");
    ax::panelInput.hover=false;
    check(!raw(0,0,RI_MOUSE_LEFT_BUTTON_UP).usButtonFlags && widgetEdges==2 &&
          !ax::panelInput.buttons && !ax::panelInput.rawReleases && !g.tries && !g.look,
          "late raw release escaped widget");
    ax::settingsCamera(nullptr,false);ax::panelInput.widget=saved;
    ax::menuPointer=false;ax::worldPointer=true;ax::actions.gameplay=true;

    // New sample still starts on the panel. A late physical move leaves it
    // before display. The subsequent game field agrees on the new ordinal.
    g.time=down+58;
    constexpr int dx=96;
    pick_test::Pair b(x,y,.34f,1.f,orbit,g.time);
    b.input.travel=b.f.grid.travel=ax::hand.travel.load();
    b.f.sequence=hud->sequence+1;
    vr::pointerRig.store(b.rig);ax::submitPointer(b.input,hud);
    b.f.grid.route=ax::pointerRoute(b.input,b.f.grid.x,b.f.grid.y,w,h,g.time,ax::clickAnchor.load());
    check(b.f.grid.route==PointerRoute::Panel,"menu exit lost hand");
    auto late=b.f;
    raw(dx,0);
    check(vr::refreshPointerHand(late) && late.grid.route==PointerRoute::World &&
          int(late.grid.x*w)==x+dx && late.grid.travel==b.input.travel+1 &&
          b.f.grid.route==PointerRoute::Panel && vr::locatePointer(late,b.rig,g.time),
          "late world motion missed or mutated panel packet");
    p.grid=late.grid;
    check(!overlay.contact(p,true,local),"world hand inherited popup placement");
    const auto shown=pointer_parity::submit(late,true);
    g.time=down+61;
    pick_test::Pair next(x+dx,y,.34f,1.f,orbit,g.time);
    next.input.travel=ax::hand.travel.load();
    ax::submitPointer(next.input,hud);
    vr::PointerMap::Pixel wanted{},prior{};
    check(shown.pixel(next.input,g.time,next.input.travel,x+dx,y,w,h,wanted) &&
          first.project(next.input,w,h,prior) && (wanted.x!=prior.x || wanted.y!=prior.y) &&
          (wanted.x!=x || wanted.y!=y),"next ring not distinct");
    event(WM_KEYDOWN,'R');drain();
    const auto fresh=ax::actions.target.load();
    check(fresh.delivered && fresh.pixel.x==wanted.x && fresh.pixel.y==wanted.y &&
          ax::castPoint.point.same(shown) && ax::actions.presented==presented+2,
          "new skill inherited old panel or retained ground");
    g.time=down+70;event(WM_KEYUP,'R');drain();
    const auto released=ax::actions.target.load();
    check(released.delivered && released.pixel.x==wanted.x && released.pixel.y==wanted.y &&
          ax::actions.arrived==arrived+4 && ax::actions.mismatch==bad && ax::actions.panels==panels+1 &&
          !g.tries && !g.look && g.queue.empty(),"unbalanced native edges or stale hover");
    std::printf("owner orbit=%d raised=%d game=(%ld,%ld) panel=(%ld,%ld) widget=%u next=(%ld,%ld)\n",
        int(orbit),int(raised),ground.pixel.x,ground.pixel.y,panel.pixel.x,panel.pixel.y,
        widgetEdges,fresh.pixel.x,fresh.pixel.y);
    pointer_parity::stop(r);
    return {ground.pixel.x,ground.pixel.y,panel.pixel.x,panel.pixel.y,fresh.pixel.x,fresh.pixel.y};
}
// The camera thread may have authorized a new free look while the
// message thread was delivering a menu click. Change ownership between
// posting and delivery. All clocks, messages and windows are in memory.
static void queuedCamera() {
    Rig r({"late camera start"});
    ax::popup.clear();
    ax::menuGuard=true;
    ax::ringHold.clear();
    const auto guard=[] {
        ax::rightClick.queued(window,MAKELPARAM(500,400),true);
        ax::rightClick.sent(window,MAKELPARAM(500,400));
        check(ax::popup.blocks(g.time),"Delivered action did not hold the source camera");
    };
    check(ax::orbit(window,5,0,true) && !g.queue.empty(),"No queued orbit start");
    guard();
    g.time+=40;
    const auto waited=ax::popup.paused.load();
    drain();
    expect(!g.tries && !g.look && !ax::orbitWindow && !ax::queuedMotion,
           "Queued camera start reached the game over a new popup");
    expect(ax::popup.paused==waited,"Queued start was reported as another rendered frame");
    ax::endOrbit();drain();
    ax::popup.clear();
    g.time+=80;
    check(ax::orbit(window,5,0,true),"No orbit after popup cancellation");
    drain();
    check(g.look && ax::orbitWindow==window,"Dropped a new start after a cancellation");
    ax::endOrbit();drain();
    g.time+=80;
    ax::grip.allow(true);
    guard();
    right(true);
    check(ax::grip.owns(window),"No held right press");
    expect(ax::popup.blocks(g.time+251),"Reserved press dismissed a popup before delivery");
    ax::popup.clear();
    guard();
    raw(72,0);
    check(ax::grip.confirmed(window),"No confirmed physical drag");
    check(ax::orbit(window,5,0,true),"Did not queue a confirmed drag");
    drain();
    check(g.look && ax::orbitWindow==window,"The menu blocked a confirmed drag");
    right(false);
    expect(!ax::popup.blocks(g.time+300),"Delivered drag kept the next camera turn waiting");
    ax::endOrbit();drain();
    ax::popup.clear();
    // A confirmed action release can be waiting behind a long game
    // frame. No cursor sample from the old hand may be resurrected.
    const auto armed=ax::popup.armed.load();
    const auto site=MAKELPARAM(500,400);
    ax::rightClick.queued(window,site,true);
    g.time+=700;
    check(!ax::rightClick.live(window),"Stale cursor available before release");
    ax::rightClick.sent(window,site);
    expect(ax::popup.armed==armed+1 && !ax::rightClick.live(window),
           "Delayed release lost the menu guard or revived stale coordinates");
    ax::rightClick.sent(window,site);
    expect(ax::popup.armed==armed+1,"One up counted twice");
    guard();
    const auto first=ax::popup.armed.load();
    ax::rightClick.sent(window,site);
    expect(ax::popup.armed==first,"One fresh up counted twice");
    ax::popup.clear();
    for(int why=0;why<4;++why){
        ax::rightClick.queued(window,site,why!=0);
        g.time+=700;
        g.focus=why!=1;
        if(why==2)ax::rightClick.clear();
        ax::rightClick.sent(window,why==3?MAKELPARAM(502,400):site);
        g.focus=true;
        ax::rightClick.sent(window,site);
        expect(ax::popup.armed==first && !ax::rightClick.live(window),
               "Unrelated, expired or canceled up acquired a menu");
    }
    r.finish();
}
static void actionRelease(bool orbit) {
    Rig r({"sparse action release"});
    g.time+=500;
    ax::validThrough=g.time+400;
    pick_test::Pair a(x,y,.30f,1.f,orbit,g.time);
    pointer_parity::start(a);
    pointer_parity::submit(a.f,true);
    auto hud=std::make_shared<vr::HudFrame>();
    hud->width=w;hud->height=h;hud->lens=a.f.lens;hud->generation=a.f.generation;
    hud->time=g.time;hud->sequence=a.f.sequence+1;
    hud->lowerWindow=hud->separateWindows=true;hud->extraRows=h;
    constexpr unsigned l=1128,t=876,right=1308,bottom=972;
    hud->window={l,t,right,bottom};hud->coverage.resize(w*h/16);
    std::vector<uint32_t> cells(hud->coverage.size());
    for(int i=8;i<20;++i)cells[(y/4)*(w/4)+l/4+i/4]=16u<<21;
    hud->recordFront(hud->window,cells.data(),w/4);
    hud->relief.add(l,t,right,bottom,.03f,true,true);
    hud->front.actions.push_back({l,y-11,right,y+12});
    hud->front.buttons=hud->front.actions;
    ax::submitPointer(a.input,hud);
    auto owner=[&](int width=w){
        return ax::pointerRoute(a.input,(x+.5f)/w,(y+.5f)/h,width,h,g.time,{});
    };
    check(owner()==PointerRoute::Panel,"No fresh action");
    const MSG button{window,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(x,y),DWORD(g.time),{x,y}};
    expect(ax::under(window,button)==ax::Under::Panel,"Right click skipped a blank action");
    expect(owner(w+100)==PointerRoute::World,"Changed client size accepted an old action");
    auto old=a.input;++old.generation;
    expect(ax::pointerRoute(old,(x+.5f)/w,(y+.5f)/h,w,h,g.time,{})==PointerRoute::FromOverlay,
           "Action crossed a generation");
    event(WM_MOUSEMOVE);drain();
    r.dragLeft(true,0,0);r.dragLeft(false,0,0);
    const auto before=ax::lastHover.load();
    check(g.physicalLeft==1 && !g.look && before.x==x && before.y==y &&
        ax::clickAnchor.load().panel,"A real row click went to the world");
    ++g.time;
    expect(owner()==PointerRoute::World,"Released action survived in an unchanged picture");
    hud=std::make_shared<vr::HudFrame>(*hud);hud->time=g.time;++hud->sequence;
    ax::submitPointer(a.input,hud);
    check(owner()==PointerRoute::Panel,"A new action was blocked by the old one");
    ++g.time;event(WM_KEYDOWN,VK_ESCAPE);drain();
    ax::submitPointer(a.input,hud);
    expect(owner()==PointerRoute::World,"Escape accepted an old row on late delivery");
    expect(ax::under(window,button)==ax::Under::World,"New right grip latched a dismissed action");
    expect(ax::pointerRoute(a.input,(x+.5f)/w,(y+.5f)/h,w,h,g.time,ax::clickAnchor.load())==
           PointerRoute::World,"A click latch survived Escape");
    ++g.time;event(WM_MOUSEMOVE);drain();
    const auto next=ax::lastHover.load();
    expect(next.x!=x || next.y!=y,"An ordinary hover retained the closed menu's pixel");
    hud=std::make_shared<vr::HudFrame>(*hud);hud->time=++g.time;++hud->sequence;
    ax::submitPointer(a.input,hud);
    check(owner()==PointerRoute::Panel,"A new list did not reacquire the hand");
    ax::rightClick.queued(window,MAKELPARAM(x,y),true);
    check(owner()==PointerRoute::Panel,"An undelivered right tap stole its destination");
    ax::rightClick.sent(window,MAKELPARAM(x,y));
    expect(owner()==PointerRoute::World,"Delivered right tap retained the previous action");
    ax::popup.clear();
    pointer_parity::stop(r);
}
static void run() {
    queuedCamera();
    for(bool orbit:{false,true}) {
        const auto flat=handoff(orbit,false);
        check(handoff(orbit,true)==flat,"relief changed a delivered native pixel");
        check(handoff(orbit,true,true)==flat,"blank control lost the native pixel");
        actionRelease(orbit);
    }
}
} // namespace replay::raised_owner
