#include "PaneRoom.h"
#include <cstdio>
#include <cmath>
#include <stdexcept>

// Package E.
namespace vr::pane {
// ------------------------------------------------------- the row of cards

void Row::open(std::vector<Entry> list,const View& view,uint64_t now,bool pinned,const HudPlacement& hud) {
    list_=std::move(list);
    cards_.open(list_,false,view,now,pinned,&hud);
}
void Row::tick(const View& view,float curve,float distance,uint64_t now,float dt) noexcept {
    cards_.tick(view,now,dt);
    count_=cards_.items(items_,curve,distance);
}
const Entry* Row::selected() const noexcept {
    const int i=cards_.selected();
    return i>=0 && size_t(i)<list_.size()?&list_[size_t(i)]:nullptr;
}
const Entry* Row::at(Id item) const noexcept {return item && item<=list_.size()?&list_[item-1]:nullptr;}
unsigned Row::ahead(const Entry* (&out)[2]) const noexcept {
    unsigned next[2]{},n=0;
    const unsigned count=cards_.ahead(items_,count_,next);
    for(unsigned i=0;i<count;++i)if(next[i]<list_.size())out[n++]=&list_[next[i]];
    return n;
}
void Row::draw(PanePainter& painter,const Dressed* dressed,const Picture& hint) const noexcept {
    drawSwitcher(painter,cards_,dressed,count_,hint);
}

// ---------------------------------------------------------------- the room

namespace {
// Keys of the texts. A window keeps its own, so that its title is only drawn
// again when it changes.
enum Line:uint32_t{Pinned=1,KeysOnly,NoWindows,OpenHere,Iconic,Guarded,Moment,Typing,Notes=0x20};
constexpr float wide=60;                                     // du, the longest line on a window
uint32_t titleKey(HWND window) noexcept {return 0x80000000u|uint32_t(reinterpret_cast<uintptr_t>(window));}
constexpr const wchar_t* noteText(Refusal why) noexcept {
    switch(why) {
    case Refusal::Elevated:return L"This window runs as administrator. You can only look at it.";
    case Refusal::Covered:return L"Another window covers this one on your desktop.";
    case Refusal::NoInput:return L"Windows blocked mouse control. You can only look.";
    case Refusal::Hung:return L"This program is not responding.";
    case Refusal::NoPicture:return L"This window does not allow a picture.";
    case Refusal::Failed:return L"This window cannot be shown.";
    case Refusal::ClickMissed:return L"Windows could not complete the click. Try again.";
    case Refusal::Full:return L"Close a window first.";
    case Refusal::Memory:return L"Not enough graphics memory for another window.";
    default:return nullptr;
    }
}
bool same(const Entry& a,const Entry& b) noexcept {return a.window==b.window && a.pid==b.pid && a.tid==b.tid;}
const Entry* known(const List& list,const Entry& of) noexcept {
    if(list)for(const auto& e:*list)if(same(e,of))return &e;
    return nullptr;
}
// From the seat to the nearest point of the game's sheet, with its slide.
float nearest(const HudPlacement& hud) noexcept {
    float least=100;
    for(int y=0;y<=4;++y)for(int x=0;x<=4;++x) {
        const auto p=hud.placed(.25f*x,.25f*y);
        least=std::min(least,std::hypot(p.x,p.y,p.z));
    }
    return least>.1f && least<100?least:HudPlacement::distance;
}
// Stands in for the icon of a program that has none.
feed::Bitmap plainIcon() {
    constexpr int n=64;
    std::vector<uint32_t> p(n*n);
    for(int y=0;y<n;++y)for(int x=0;x<n;++x) {
        const bool inside=x>=6 && x<58 && y>=10 && y<54,edge=inside && (x<9 || x>=55 || y>=51 || y<20);
        p[size_t(y)*n+x]=edge?0xffb8c2cc:inside?0xff39424c:0;
    }
    return feed::finish(n,n,p.data());
}
}

PaneRoom::Report PaneRoom::report() const noexcept {
    return {started_,failed_,reason_,unsigned(shelf_.all().size()),opened_,peak_};
}
void PaneRoom::words(FocusNotice::Input& in) const noexcept {
    if(!awake_)return;
    in.eligible=in.eligible && !row_.visible();              // never both
    // A window of ours has the keyboard: a quiet line on the HUD. Everything
    // else is said before his eyes. The windows may cover both.
    in.hung=using_();
    if(in.hung)return;
    in.why=homeWhy_;in.quick=homeWhy_!=Refusal::None;
    for(const auto& w:shelf_.all())in.window=std::max(in.window,w.place.distance);
}

void PaneRoom::beat(const Beat& b) noexcept {
    if(failed_)return;
    if((started_ && !b.wanted) || (localOnly_ && b.wanted))stop();
    allowRoom_=b.allowRoom;
    if(!allowRoom_)eye_.reset();
    if(!b.wanted) {
        if(!allowRoom_) {stop();return;}
        // The eye does not need desktop access. No hotkey, global hook,
        // worker thread, window list or capture in this path.
        if(!localOnly_) {
            Event e;
            while(hub.play.events.pop(e)) {}
            localOnly_=true;
        }
        lost_=b.lost;
        if(!b.shows || (awake_ && ++idle_>5 && b.now-updated_>300))rest(b.now);
        return;
    }
    lost_=b.lost;
    if(!b.lost)homeWhy_=Refusal::None;
    if(!b.shows) {if(started_)rest(b.now);return;}
    if(!started_) {
        // A helper stuck in another window can outlive its entire room.
        // Let VR continue. Retry on the next beat, before using any queue.
        if(!Runner::drained())return;
        // Whatever an earlier session left behind.
        Event e;Answer a;Request r;
        while(hub.play.events.pop(e) || hub.desk.events.pop(e)) {}
        while(hub.answers.pop(a)) {}
        while(hub.wishes.pop(r)) {}
        hub.homeAsked.store({});
        hub.panelAsked=false;
        hub.directReturns=hub.returnFailures=hub.xrLosses=0;
        hub.contentPresses=hub.useRequests=hub.useAccepted=hub.useRefused=hub.sheetStalls=0;
        hub.lastReturn=0;
        started_=true;
        if(!input_.start() || !desk_.start(input_)) {fail("Its helper threads could not start.");return;}
    }
    const auto& key=b.settings->keys[size_t(KeyAction::Windows)];
    hub.game=b.game;
    hub.homeChord=uint32_t(key.code)|uint32_t(key.mods)<<16;
    hub.altTab=b.settings->paneAltTab;
    hub.input=b.settings->paneInput;
    hub.enabled=true;
    capture_.front(GetForegroundWindow());
    // Nothing was drawn for a while, for example without tracking. A single
    // slow frame is not that.
    if(awake_ && ++idle_>5 && b.now-updated_>300)rest(b.now);
    hub.lease.headset=b.now;
}
// Everybody else sees at once that nothing of ours is there.
void PaneRoom::home() noexcept {
    hub.browserSeen=0;
    hub.awake=hub.live=hub.roomEye=hub.under=hub.panel=hub.pinned=false;
    focus_={};
    scene_={};
    scene_.time=GetTickCount64();
    hub.scene.store(scene_);
    hub.park();                                              // brings the cursor back to the hand, for the last time
}
void PaneRoom::rest(uint64_t now) noexcept {
    eye_.cancel();
    if(localOnly_) {
        if(std::exchange(awake_,false))home();
        pointer_={};under_={};hand_={};ring_={};shown_=false;display_=0;
        return;
    }
    hub.panelAsked=false;
    if(!std::exchange(awake_,false))return;
    home();
    Event e;
    while(hub.play.events.pop(e) || hub.desk.events.pop(e)) {}
    e={};e.kind=Event::Kind::Cancel;
    shelf_.input(e,false,now);
    opening_={};row_={};
    pointer_={};under_={};hand_={};
    pressed_=0;wheel_=0;display_=0;
    shown_=false;
    capture_.wish(nullptr,0);
}
void PaneRoom::stop() noexcept {
    allowRoom_=false;eye_.reset();
    if(localOnly_) {rest(0);localOnly_=false;}
    if(!started_)return;
    home();
    hub.enabled=hub.altTab=hub.input=false;
    hub.homeChord=0;
    hub.lease.headset=0;
    input_.stop();                                           // the hook first
    desk_.stop();
    capture_.stop();
    hub.game=nullptr;
    // Titles and pictures do not outlive VR.
    text_.clear();
    reader_={};
    shelf_={};row_={};opening_={};ring_={};
    for(auto& l:lit_)l={};
    for(auto& d:windows_)d={};
    for(auto& d:cards_)d={};
    hint_=plain_={};plainView_.Reset();
    pointer_={};under_={};hand_={};homeWhy_={};
    pressed_=0;wheel_=0;display_=0;
    started_=capturing_=awake_=shown_=false;
}
void PaneRoom::fail(const char* why) noexcept {
    if(failed_)return;
    stop();
    failed_=true;reason_=why;
}

// ----------------------------------------------------------- opening a row

// It fails a moment after the first call, so every pair asks again.
bool PaneRoom::capture(LUID adapter) {
    const auto make=testDesktop.load();
    return make?capture_.start(adapter,make()):capture_.start(adapter);
}
void PaneRoom::ask(bool pinned,int by,const Pair& p) {
    eye_.cancel();
    if(opening_.on || row_.active() || lost_ || p.notice)return;
    capturing_=true;
    if(!capture(p.adapter))return;                           // update() ends it
    opening_={true,pinned,false,by,p.now,capture_.list()};
    capture_.refresh();
    pinned_=pinned;pressed_=0;wheel_=0;
}
void PaneRoom::shut(uint64_t now) noexcept {
    opening_={};
    row_.close(now);
    pressed_=0;wheel_=0;
}
void PaneRoom::choose(const Entry& entry,const Pair& p) {
    const auto got=shelf_.open(entry,view_,curve_,hudNear_,p.now);
    if(!got.id) {
        if(!shelf_.all().empty())shelf_.note(shelf_.all().front().id,Refusal::Full,p.now);
    } else if(!got.known) {
        ++opened_;
        peak_=std::max(peak_,unsigned(shelf_.all().size()));
    }
}
void PaneRoom::take(const Event& e,const Pair& p) {
    using Kind=Event::Kind;
    if(eye_.take(e,allowRoom_ && p.theater && scene_.eye.valid() &&
                 !opening_.on && !row_.active(),p.now) || localOnly_)return;
    const bool open=row_.active();
    switch(e.kind) {
    case Kind::Open:ask(e.pinned,std::min(e.amount,0),p);return;
    case Kind::Step:
        if(open)row_.step(e.amount);
        else if(opening_.on)opening_.steps+=e.amount;
        return;
    case Kind::Choose:case Kind::Tap:                        // a tap takes the first one before anything shows
        if(open) {
            if(const auto* entry=row_.selected())choose(*entry,p);
            shut(p.now);
        } else if(opening_.on)opening_.chosen=true;
        return;
    // A choice that waits for the first list is made. The input thread sees
    // a row that nobody holds and closes it after 300 ms: that must not undo it.
    case Kind::Close:if(open || (opening_.on && !opening_.chosen))shut(p.now);return;
    case Kind::Wheel:
        if(!open)break;
        for(wheel_+=e.amount;std::abs(wheel_)>=WHEEL_DELTA;) {
            const int by=wheel_>0?1:-1;
            row_.step(-by);                                  // towards the player: on to the older ones
            wheel_-=by*WHEEL_DELTA;
        }
        return;
    case Kind::Press:
        if(e.hit.part==Part::Content || e.hit.part==Part::Popup)++hub.contentPresses;
        pressed_=e.hit.part==Part::Tile?e.hit.id:0;
        if(e.hit.part==Part::Tile || e.hit.part==Part::Panel)return;
        break;
    case Kind::Release:
        if(const Id id=std::exchange(pressed_,0);id && open && e.hit.part==Part::Tile && e.hit.id==id)if(const auto* entry=row_.at(id)) {
            choose(*entry,p);
            shut(p.now);
            return;
        }
        break;
    default:break;
    }
    shelf_.input(e,hub.input,p.now);
}
void PaneRoom::events(const Pair& p) {
    if(hub.panelAsked.exchange(false)) {
        if(opening_.on || row_.active())shut(p.now);
        else ask(true,0,p);
    }
    Event e;
    while(hub.play.events.pop(e))take(e,p);
    while(hub.desk.events.pop(e))take(e,p);
    if(!using_() && hand_.zone==Zone::Game && !hand_.held && shelf_.dragging()) {
        // The hand was taken home in the middle of a drag.
        e={};e.kind=Event::Kind::Cancel;
        shelf_.input(e,false,p.now);
    }
    if(lost_ && (row_.active() || opening_.on))shut(p.now);  // the notice needs the place
    if(!opening_.on)return;
    // The list that was asked for, the last one if that takes long.
    const auto list=capture_.list();
    const auto waited=p.now-opening_.since;
    if(!(list && (list!=opening_.old || waited>=120)) && waited<1500)return;
    const auto o=std::exchange(opening_,{});
    row_.open(list?*list:std::vector<Entry>{},view_,o.since,o.pinned,sheet_.shape);
    cardsAt_=listed_=p.now;
    row_.step(o.steps);
    if(o.chosen) {
        if(const auto* entry=row_.selected())choose(*entry,p);
        shut(p.now);
    }
}
void PaneRoom::answers(uint64_t now) noexcept {
    Answer a;
    while(hub.answers.pop(a)) {
        if(a.kind==Request::Kind::Home)
            homeWhy_=lost_ && (a.why==Refusal::KeptFocus || a.why==Refusal::ElevatedFront)?a.why:Refusal::None;
        else if(a.kind==Request::Kind::Restore) {
            if(a.why==Refusal::Gone)shelf_.close(a.id,now);
            else if(a.why!=Refusal::None)shelf_.note(a.id,a.why,now);
        } else if(a.kind==Request::Kind::Use && a.why!=Refusal::None) {
            if(a.why==Refusal::Gone)shelf_.close(a.id,now);
            else shelf_.note(a.id,a.why,now);
        }
    }
}

// ------------------------------------------------------------- every pair

void PaneRoom::follow(const Pair& p,float dt) {
    reader_.update(capture_,p.device,p.ctx,p.ease);
    if(capturing_ && !shelf_.all().empty() && p.now-listed_>=3000) {
        listed_=p.now;
        capture_.refresh();                                  // titles change
    }
    const auto list=capture_.list();
    struct Seen{Id id{};bool gone{},known{},iconic{},live{};float aspect{},width{};} seen[maxPanes]{};
    unsigned n=0;
    bool browser=false;
    for(const auto& w:shelf_.all()) {
        const auto picture=reader_.window(w.id);
        browser|=picture.browser;
        const auto* e=known(list,w.entry);
        auto& s=seen[n++];
        s.id=w.id;s.gone=picture.why==Refusal::Gone;
        s.known=e!=nullptr;s.iconic=e && e->iconic;
        if(!picture.stale && picture.width && picture.height) {
            s.live=true;
            s.aspect=float(picture.width)/float(picture.height);
            s.width=float(picture.width)*96/float(std::max(48u,e?e->dpi:w.entry.dpi));
        }
    }
    for(unsigned i=0;i<n;++i) {
        const auto& s=seen[i];
        if(s.gone) {shelf_.close(s.id,p.now);continue;}
        if(s.live) {shelf_.minimized(s.id,false);shelf_.shape(s.id,s.aspect,s.width);}
        else if(s.known)shelf_.minimized(s.id,s.iconic);
    }
    hub.browserSeen=browser?p.now:0;
    shelf_.tick(ring_.sight(),view_,curve_,hudNear_,p.now,dt);
    Request r;
    bool asked=false;
    while(shelf_.take(r)) {
        if(hub.wishes.push(r)) {
            asked=true;
            if(r.kind==Request::Kind::Use)++hub.useRequests;
        } else if(r.kind==Request::Kind::Use)shelf_.note(r.id,Refusal::ClickMissed,p.now);
    }
    if(const DWORD desk=deskThread;asked && desk)PostThreadMessageW(desk,WM_NULL,0,0);
    // Pictures of windows that were closed go at once.
    const auto& all=shelf_.all();
    for(auto& l:lit_)if(l.id && std::none_of(all.begin(),all.end(),[&](const Shelf::Open& w) {return w.id==l.id;})) {
        reader_.forget(l.id);
        l={};
    }
    for(const auto& w:all)if(std::none_of(std::begin(lit_),std::end(lit_),[&](const Lit& l) {return l.id==w.id;}))
        for(auto& l:lit_)if(!l.id) {l.id=w.id;break;}
}
void PaneRoom::publish(const Pair& p) noexcept {
    const auto& all=shelf_.all();
    scene_={};
    scene_.time=p.now;
    scene_.sheet=sheet_;
    for(unsigned i=0;i<row_.count() && scene_.count<maxItems;++i)scene_.items[scene_.count++]=row_.items()[i];
    for(const auto& w:all)if(scene_.count<maxItems) {
        auto& item=scene_.items[scene_.count++];
        item.id=w.id;item.place=w.place;
    }
    if(using_())for(const auto& w:all)if(w.id==focus_.user) {
        const auto picture=reader_.window(w.id);
        scene_.user={w.id,w.place.inView(view_)>.01f,0,0,0,picture.width,picture.height};
        const auto& b=real_.bounds;
        const float wide=float(b.right-b.left),high=float(b.bottom-b.top);
        for(unsigned i=0;i<scene_.count && wide>0 && high>0;++i)
            if(auto& item=scene_.items[i];item.whole==Part::Content && item.id==w.id)
                for(unsigned n=0;n<real_.popupCount;++n) {
                    const auto& r=real_.popups[n];
                    item.popups[item.popupCount++]={float(r.left-b.left)/wide,float(r.top-b.top)/high,
                                                    float(r.right-b.left)/wide,float(r.bottom-b.top)/high};
                }
    }
    if(Menus m;p.menus && hub.menus.load(m) && Lease::fresh(m.time,p.now,500)) {
        scene_.menuCount=uint8_t(std::min<unsigned>(m.count,maxMenus));
        std::copy_n(m.boxes,scene_.menuCount,scene_.menus);
    }
    // Opening Settings stops game steering. It doesn't put the menu in
    // front of a Windows pane. Use the same ray for hit testing and ink.
    const bool menuHand=p.menus && p.gold && p.menuHand;
    // In Depth the menu feed deliberately drops its pointer the moment
    // the hand leaves a widget. The live theater still supplies its own
    // client pixel. It can reach a pane without flattening uncovered
    // terrain onto the menu plane or drawing a second settings cursor.
    const bool theaterHand=p.theater && p.gold;
    scene_.pointer=p.pointer && (!hub.menuOpen || menuHand || theaterHand || hand_.zone==Zone::Free);
    scene_.panel=opening_.on || row_.active();
    scene_.pinned=scene_.panel && pinned_;
    if(allowRoom_ && p.theater && p.pointer)scene_.eye=RoomEye::place(sheet_);
    if(!scene_.eye.valid() || scene_.panel)eye_.cancel();
    ring_.fill(scene_);
    if(p.gold)showGold(scene_,view_,p.u,p.v,!menuHand);
    const bool under=underGold(scene_);
    hub.scene.store(scene_);
    hub.pinned=scene_.pinned;
    hub.panel=scene_.panel;
    hub.live=scene_.count || scene_.panel;
    hub.roomEye=scene_.eye.valid();
    hub.under=under;
    hub.park();

    // The same pointer for the picture.
    const bool free=hand_.zone==Zone::Free;
    pointer_={};under_={};
    const bool content=using_() && hand_.onContent && scene_.user.id;
    if(free || under || content || (menuHand && scene_.pointer)) {
        pointer_.on=true;
        pointer_.sight=free?ring_.sight():content?pointerAt(scene_,hand_):scene_.gold.sight;
        pointer_.red=ring_.red();
        pointer_.dim=free && !ring_.seen();
        under_=hit(scene_,pointer_.sight);
        float u,v,range;
        if(under_)pointer_.range=under_.range;
        else if(sheet_.meets(pointer_.sight,u,v,range)) {
            pointer_.range=range;
            pointer_.gameSheet=menuHand && !free && !content && !under_.menu && !scene_.panel &&
                               std::abs(u-p.u)<.0001f && std::abs(v-p.v)<.0001f;
        }
        else pointer_.range=sheet_.distance;
    }
    shown_=scene_.count || pointer_.on;
}
void PaneRoom::wishes() noexcept {
    if(!capturing_)return;
    Wish all[WindowCapture::most]{};
    unsigned n=0;
    for(const auto& w:shelf_.all()) {
        const bool pointed=under_.id==w.id && under_.part!=Part::None && under_.part!=Part::Tile && under_.part!=Part::Panel;
        const bool seen=w.place.inView(view_)>.01f;
        const bool used=using_() && w.id==focus_.user;
        all[n++]={w.id,w.entry.window,w.entry.pid,w.entry.tid,uint8_t(pointed || used?60:seen?30:2),uint8_t(used?0:pointed?1:seen?2:3),false};
    }
    for(unsigned i=0;i<real_.popupCount && n<WindowCapture::most;++i) {
        const auto& m=real_.menus[i];
        all[n++]={m.id,m.window,m.pid,m.tid,30,0,false};
    }
    for(unsigned i=0;i<maxPopups;++i) {
        const Id id=menus_[i];
        if(id && std::none_of(real_.menus,real_.menus+real_.popupCount,[&](const Real::Menu& m) {return m.id==id;}))reader_.forget(id);
    }
    for(unsigned i=0;i<maxPopups;++i)menus_[i]=i<real_.popupCount?real_.menus[i].id:0;
    const auto card=[&](const Entry* e,bool chosen) {
        if(e && n<WindowCapture::most)all[n]={0,e->window,e->pid,e->tid,uint8_t(chosen?10:0),uint8_t(4+n),true},++n;
    };
    if(row_.active()) {
        for(unsigned i=0;i<row_.count();++i)
            if(const auto& item=row_.items()[i];item.whole==Part::Tile)card(row_.at(item.id),row_.chosen(item.id));
        const Entry* next[2]{};
        const unsigned more=row_.ahead(next);
        for(unsigned i=0;i<more;++i)card(next[i],false);
    }
    capture_.wish(all,n);
}
void PaneRoom::dress(const Pair& p,float dt) {
    if(!shown_)return;
    const auto line=[&](uint32_t key,const wchar_t* text,float size,float room) {
        const float pixels=std::round(Lettering::pixels(size,view_.pixelsPerDegree));
        text_.ask(key,text,pixels,std::round(pixels*room/size));
        return text_.get(p.device,key);
    };
    if(!plainView_ && feed::upload(p.device,plainIcon(),&plainView_)) {
        plain_.view=plainView_.Get();plain_.width=plain_.height=64;
    }
    const auto list=capture_.list();
    const auto title=[&](const Entry& mine) {
        const auto* now=known(list,mine);
        return line(titleKey(mine.window),(now?now->title:mine.title).c_str(),Lettering::title,Lettering::room);
    };
    unsigned n=0;
    for(const auto& w:shelf_.all()) {
        auto& d=windows_[n];
        d={};
        d.item=&scene_.items[row_.count()+n];
        d.picture=reader_.window(w.id);
        d.icon=reader_.icon(w.entry.window);
        if(!d.icon.view)d.icon=plain_;
        d.title=title(w.entry);
        d.iconic=w.iconic;d.pulse=w.pulse;
        d.used=using_() && w.id==focus_.user;
        if(d.used)for(unsigned i=0;i<d.item->popupCount && i<maxPopups;++i)d.popups[i]=reader_.window(real_.menus[i].id);
        d.dragging=!n && shelf_.dragging();                  // a press brings its window to the front
        if(under_.id==w.id && under_.part!=Part::Tile && under_.part!=Part::Panel)d.hover=under_.part;
        const auto why=w.note!=Refusal::None?w.note:d.picture.why;
        if(d.used && p.now-focus_.since<5000)
            d.note=line(Typing,L"You type here now. Click outside or press Alt+Tab to go back.",Lettering::chip,wide);
        else if(const auto* text=noteText(why))d.note=line(Notes+uint32_t(why),text,Lettering::chip,wide);
        else if(w.iconic)d.note=line(Iconic,L"Minimized",Lettering::state,Lettering::room);
        else if(!d.picture.view)d.note=line(Moment,L"One moment",Lettering::chip,wide);
        for(auto& l:lit_)if(l.id==w.id) {
            const bool pressed=hand_.held==w.id && hand_.part!=Part::None && hand_.part!=Part::Tile && hand_.part!=Part::Panel;
            l.glow.tick(d.dragging && pressed?hand_.part:d.hover,pressed,w.pulse,dt);
            d.glow=&l.glow;
        }
        ++n;
    }
    for(unsigned i=0;i<row_.count();++i) {
        auto& d=cards_[i];
        d={};
        d.item=&row_.items()[i];
        if(d.item->whole!=Part::Tile) {d.title=line(NoWindows,L"No open windows",Lettering::title,Lettering::room);continue;}
        const auto* e=row_.at(d.item->id);
        if(!e)continue;
        d.picture=reader_.thumb(e->window);
        d.icon=reader_.icon(e->window);
        if(!d.icon.view && p.now-cardsAt_>400)d.icon=plain_; // give the real one a moment
        d.title=title(*e);
        d.iconic=e->iconic;
        const auto& all=shelf_.all();
        if(std::any_of(all.begin(),all.end(),[&](const Shelf::Open& w) {return same(w.entry,*e);}))
            d.note=line(OpenHere,L"Already open here",Lettering::state,Lettering::room);
        else if(e->guarded)d.note=line(Guarded,L"Does not allow a picture",Lettering::state,Lettering::room);
        else if(e->iconic)d.note=line(Iconic,L"Minimized",Lettering::state,Lettering::room);
        if(under_.part==Part::Tile && under_.id==d.item->id)d.hover=Part::Tile;
    }
    hint_={};
    if(row_.count() && pinned_)hint_=scene_.pointer?
        line(Pinned,L"Click a window or press Enter. Esc closes.",Lettering::hint,wide):
        line(KeysOnly,L"Arrow keys choose, Enter opens, Esc closes.",Lettering::hint,wide);
}
void PaneRoom::update(const Pair& p) noexcept {
    pointer_.gameSheet=false;
    if((!started_ && !localOnly_) || failed_)return;
    try {
        if(testFailure)throw std::runtime_error("test");
        const auto view=View::from(*p.left,*p.right,p.settings->worldScale,p.eyeWidth);
        if(!view.valid() || !(p.hud.halfWidth>0)) {rest(p.now);return;}
        if(capturing_ && !capture(p.adapter)) {
            const char* step=captureTrouble.step;
            std::snprintf(trouble_,sizeof trouble_,"Windows does not deliver pictures of its windows. It stopped at %s, code %08lx.",
                          step?step:"an unknown step",static_cast<unsigned long>(captureTrouble.code.load()));
            fail(trouble_);
            return;
        }
        const float dt=display_ && p.display>display_?std::min(float(double(p.display-display_)*1e-9),.1f):0.f;
        display_=p.display;
        view_=view;
        sheet_=Pane::hud(p.hud);
        if(localOnly_) {
            awake_=true;idle_=0;updated_=p.now;
            hand_={};
            hub.hand(hand_);
            ring_.tick(hand_,view_,sheet_,false,dt);
            Event e;
            while(hub.play.events.pop(e))take(e,p);
            publish(p);
            return;
        }
        curve_=p.hud.curve;hudNear_=nearest(p.hud);
        if(!std::exchange(awake_,true))updated_=p.now;
        hub.awake=true;
        idle_=0;
        if(!hub.focus.load(focus_))focus_={};
        real_={};
        if(using_()) {
            // Until the mouse moves, the pointer stays where the click was.
            if(Hand h;hub.desk.hand.load(h) && h.time>=focus_.since)hand_=h;
            if(!hub.real.load(real_) || real_.id!=focus_.user || !Lease::fresh(real_.time,p.now,500))real_={};
        } else {
            hand_={};
            hub.hand(hand_);
        }
        // The used window was closed here. The keyboard goes back.
        const auto& open=shelf_.all();
        if(focus_.mode==Mode::Using && std::none_of(open.begin(),open.end(),[&](const Shelf::Open& w) {return w.id==focus_.user;})) {
            hub.homeAsked.store({HomeCause::Closed,focus_.serial});
            if(const DWORD desk=deskThread)PostThreadMessageW(desk,WM_NULL,0,0);
        }
        ring_.tick(hand_,view_,sheet_,shelf_.dragging(),dt);
        events(p);
        answers(p.now);
        follow(p,dt);
        float front=std::min(1.90f,hudNear_-.20f);
        for(const auto& w:shelf_.all())front=std::min(front,w.place.distance);
        row_.tick(view_,curve_,std::clamp(front-.15f,.5f,1.50f),p.now,dt);
        publish(p);
        wishes();
        dress(p,dt);
        updated_=p.now;
    } catch(...) {fail("An error in the windows.");}
}

// ------------------------------------------------------------------ one eye

void PaneRoom::roomButton(const Target& t) const noexcept {
    if(!t.painter || !allowRoom_ || !scene_.eye.valid() || scene_.panel)return;
    t.painter->begin(t.ctx,t.rt,t.w,t.h,*t.eye,t.worldScale);
    t.painter->eyeButton(scene_.eye,eye_.on(),under_.part==Part::RoomEye && !pointer_.dim,eye_.pressed());
    t.painter->end();
}
void PaneRoom::windows(const Target& t) const noexcept {
    if(!t.painter || !shown_ || shelf_.all().empty())return;
    t.painter->begin(t.ctx,t.rt,t.w,t.h,*t.eye,t.worldScale);
    for(auto i=std::min<size_t>(shelf_.all().size(),maxPanes);i--;)drawPane(*t.painter,windows_[i]);
    t.painter->end();
}
void PaneRoom::panel(const Target& t) const noexcept {
    if(!t.painter || !shown_ || !row_.count())return;
    t.painter->begin(t.ctx,t.rt,t.w,t.h,*t.eye,t.worldScale);
    row_.draw(*t.painter,cards_,hint_);
    t.painter->end();
}
} // namespace vr::pane
