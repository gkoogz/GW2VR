#pragma once
#include "WindowList.h"

// The open windows: place, order, drag, resize, notes. Headset thread.
// Package D.
namespace vr::pane {
class Shelf{
public:
    struct Open{Id id{};Entry entry;Pane place{};bool restored{},iconic{},pulse{};Refusal note{};uint64_t noteUntil{};};
    struct Opened{Id id{};bool known{};};                    // id 0: full
    static constexpr float nearest=.8f;                      // metres, with the wheel during a drag
    Opened open(const Entry& entry,const View& view,float curve,float hudNear,uint64_t now) {
        for(auto& w:all_)if(w.entry.window==entry.window && w.entry.pid==entry.pid) {
            const Id id=w.id;
            w.entry=entry;w.iconic=entry.iconic;
            if(entry.iconic)restore(w);
            auto& own=find(id);
            if(w.place.inView(view)<.6f) {
                drop(id);
                glide(own,w.place,opening(w.place.width(),w.place.aspect(),view,curve,hudNear,id));
            }
            w.pulse=true;own.pulseUntil=now+600;
            front(id);
            return {id,true};
        }
        if(all_.size()>=maxPanes)return {};
        Open w;
        w.id=++last_;w.entry=entry;w.iconic=entry.iconic;
        const float aspect=sane(entry.aspect,1.6f),wide=sane(entry.logicalWidth,1280);
        detail_=detail(view);
        w.place=opening(sizes(wide,aspect,detail_).opening,aspect,view,curve,hudNear,0);
        if(entry.iconic)restore(w);
        all_.insert(all_.begin(),std::move(w));
        for(auto& own:own_)if(!own.id) {own={};own.id=last_;own.away=distance(hudNear);break;}
        return {last_,false};
    }
    void close(Id id,uint64_t) noexcept {
        for(size_t i=0;i<all_.size();++i)if(all_[i].id==id) {
            // A window that was minimized before goes back to that.
            if(all_[i].restored)ask(Request::Kind::Forget,all_[i]);
            drop(id);
            find(id)={};
            all_.erase(all_.begin()+i);
            return;
        }
    }
    void front(Id id) noexcept {
        for(size_t i=1;i<all_.size();++i)if(all_[i].id==id) {
            std::rotate(all_.begin(),all_.begin()+i,all_.begin()+i+1);
            return;
        }
    }
    void note(Id id,Refusal why,uint64_t now) noexcept {
        if(auto* w=at(id)) {w->note=why;w->noteUntil=now+3000;}
    }
    void shape(Id id,float aspect,float logicalWidth) noexcept { // the real window changed
        auto* w=at(id);
        if(!w || !(aspect>0 && std::isfinite(aspect) && logicalWidth>0 && std::isfinite(logicalWidth)))return;
        const float before=sane(w->entry.logicalWidth,1280),was=w->place.aspect();
        if(std::abs(aspect-was)<.001f*was && std::abs(logicalWidth-before)<.5f)return;
        // Its text keeps its size.
        const float more=logicalWidth/before;
        w->entry.aspect=aspect;w->entry.logicalWidth=logicalWidth;
        const auto fit=[&](Pane& p) {p=p.sized(p.width()*more,aspect).settled();};
        fit(w->place);
        auto& own=find(id);
        if(own.gliding) {fit(own.from);fit(own.to);}
        if(grab_ && held_==id)hold(*w);
    }
    void minimized(Id id,bool on) noexcept {if(auto* w=at(id))w->iconic=on;}
    void input(const Event& e,bool use,uint64_t now) noexcept { // use: a click on content asks for Request::Use
        switch(e.kind) {
        case Event::Kind::Press: {
            drop(held_);
            const auto* found=at(e.hit.id);
            if(!found || e.hit.part==Part::Tile || e.hit.part==Part::Panel || e.hit.part==Part::None)return;
            front(e.hit.id);
            auto& w=all_.front();
            find(w.id).gliding=false;
            held_=w.id;part_=e.hit.part;yaw_=e.yaw;pitch_=e.pitch;
            along_=e.hit.u;beyond_=(e.hit.u-1)*w.place.width();below_=(e.hit.v-1)*w.place.height();
            if(part_==Part::Bar && barId_==w.id && now-barAt_<=doubleClick) {
                barId_=0;
                grow(w,e);
                held_=0;part_=Part::None;
                return;
            }
            barId_=part_==Part::Bar?w.id:0;barAt_=now;
            if(part_==Part::Bar || part_==Part::Corner)hold(w);
            return;
        }
        case Event::Kind::Release: {
            const Id id=held_;
            const Part part=part_;
            drop(id);
            if(!id || e.hit.id!=id || e.hit.part!=part)return;
            if(part==Part::Close)close(id,now);
            if((part==Part::Content || part==Part::Popup) && use) {
                // Three pixels of the hand. More was not a click.
                const float dx=std::remainder(e.yaw-yaw_,6.2831853f)*std::cos(pitch_),dy=e.pitch-pitch_;
                if(const auto* w=at(id);w && std::hypot(dx,dy)<=3.1f*Limits::perPixel*HudPlacement::rad)
                    ask(Request::Kind::Use,*w,e.hit.u,e.hit.v);
            }
            return;
        }
        case Event::Kind::Cancel:
            drop(held_);
            if(e.why!=Refusal::None)note(e.hit.id,e.why,now);
            return;
        case Event::Kind::Wheel: // away from the player is further
            if(grab_ && part_==Part::Bar && e.hit.id==held_)find(held_).wanted+=.1f*e.amount/WHEEL_DELTA;
            return;
        default: return;
        }
    }
    void tick(const Sight& pointer,const View& view,float curve,float hudNear,uint64_t now,float dt) noexcept {
        dt=dt>0?std::min(dt,.1f):0.f;
        if(view.valid())detail_=detail(view);
        const float normal=distance(hudNear),soft=1-std::exp(-dt*14);
        float before=0;
        for(auto& w:all_) {
            auto& own=find(w.id);
            if(w.note!=Refusal::None && now>=w.noteUntil)w.note=Refusal::None;
            if(w.pulse && now>=own.pulseUntil)w.pulse=false;
            const bool held=grab_ && held_==w.id;
            if(bend(w.place,curve)) {
                bend(own.from,curve);bend(own.to,curve);
                if(held)hold(w);
            }
            if(own.gliding) {
                own.time=std::min(1.f,own.time+dt/.3f);
                const float t=own.time*own.time*(3-2*own.time);
                const auto mix=[t](float a,float b) {return a+t*(b-a);};
                const float width=mix(own.from.width(),own.to.width());
                w.place=w.place.sized(width,own.to.aspect())
                    .moved(own.from.yaw+t*std::remainder(own.to.yaw-own.from.yaw,6.2831853f),
                           mix(own.from.pitch(),own.to.pitch())).settled();
                if(own.time>=1) {w.place=own.to;own.gliding=false;}
            }
            if(held)w.place=grab_.to(pointer.yaw,pointer.pitch);
            // What is in front also hangs nearer, or the picture would
            // contradict itself in depth.
            own.wanted=std::clamp(own.wanted,nearest-normal,0.f);
            const float to=std::max(normal+own.wanted,before>0?before+.02f:0.f);
            own.away+=soft*(to-own.away);
            if(std::abs(own.away-to)<.0005f)own.away=to;
            w.place.distance=own.away;
            before=to;
        }
    }
    bool dragging() const noexcept {return bool(grab_);}
    bool take(Request& out) noexcept {
        if(!asked_)return false;
        out=requests_[0];
        std::copy(requests_+1,requests_+asked_,requests_);
        --asked_;
        return true;
    }
    const std::vector<Open>& all() const noexcept {return all_;}         // front to back
private:
    static constexpr uint64_t doubleClick=450;
    // What only the shelf has to know about a window.
    struct Own{
        Id id{};
        Pane from{},to{};float time{};bool gliding{};
        float away{},wanted{};                               // metres, and how much nearer than normal
        uint64_t pulseUntil{};
    };
    std::vector<Open> all_;
    Own own_[maxPanes]{},nobody_{};
    Request requests_[16]{};
    unsigned asked_{};
    Grab grab_{};
    Id last_{},held_{},barId_{};
    Part part_{};
    float yaw_{},pitch_{};                                   // the pointer at the press
    float along_{},beyond_{},below_{};                       // where the control was taken: share of the width, du past the edges
    uint64_t barAt_{};

    static float sane(float v,float other) noexcept {return v>0 && std::isfinite(v)?v:other;}
    static float detail(const View& view) noexcept {return sane(view.pixelsPerDegree,20);}
    static float distance(float hudNear) noexcept {return std::max(nearest,std::min(1.90f,sane(hudNear,2.2f)-.20f));}
    Open* at(Id id) noexcept {
        for(auto& w:all_)if(id && w.id==id)return &w;
        return nullptr;
    }
    Own& find(Id id) noexcept {
        for(auto& own:own_)if(id && own.id==id)return own;
        return nobody_={};
    }
    void drop(Id id) noexcept {
        if(!id || held_!=id)return;
        grab_.end();held_=0;part_=Part::None;
    }
    // The hand keeps the same spot of the control at any size.
    void hold(const Open& w) noexcept {
        const float v=1+below_/w.place.height();
        if(part_==Part::Bar)grab_.bar(w.place,along_,v);else grab_.corner(w.place,1+beyond_/w.place.width(),v);
    }
    static void glide(Own& own,const Pane& from,const Pane& to) noexcept {
        own.from=from;own.to=to;own.time=0;own.gliding=true;
    }
    static bool bend(Pane& pane,float curve) noexcept {
        if(!pane.valid())return false;
        const auto next=Pane::window(pane.yaw,pane.pitch(),pane.distance,pane.width(),pane.aspect(),curve);
        if(!next.valid() || next.shape.curve==pane.shape.curve)return false;
        pane=next.settled();
        return true;
    }
    void ask(Request::Kind kind,const Open& w,float u=.5f,float v=.5f) noexcept {
        if(asked_==std::size(requests_))return;
        requests_[asked_++]={kind,w.id,w.entry.window,w.entry.pid,w.entry.tid,u,v};
    }
    void restore(Open& w) noexcept {w.restored=true;ask(Request::Kind::Restore,w);}
    // Double click on the bar: large enough to read, and back. The bar stays
    // under the pointer.
    void grow(Open& w,const Event& e) noexcept {
        const auto size=sizes(sane(w.entry.logicalWidth,1280),w.place.aspect(),detail_);
        if(!(size.opening>0))return;
        const auto to=w.place.sized(w.place.width()>=.9f*size.reading?size.opening:size.reading,w.place.aspect());
        Grab g;
        g.bar(to,.5f+(e.hit.u-.5f)*w.place.width()/to.width(),1+(e.hit.v-1)*w.place.height()/to.height());
        glide(find(w.id),w.place,g.to(e.yaw,e.pitch));
    }
    // In front of the view, its lower edge 8 degrees below the horizon. If
    // it would hide another window, beside it, but only where he can see it.
    Pane opening(float width,float aspect,const View& view,float curve,float hudNear,Id self) const noexcept {
        const float ahead=view.valid()?view.yaw():0.f;
        const auto level=Pane::window(0,0,distance(hudNear),Limits::width(width,aspect),aspect,curve);
        float yaw,low;
        direction(level.point(.5f,1),yaw,low);
        const auto place=[&](float side) {return level.moved(ahead+side,-8*HudPlacement::rad-low).settled();};
        const auto straight=place(0);
        for(int i=0;i<=44;++i) {
            const auto to=place((i%2?1:-1)*((i+1)/2)*4*HudPlacement::rad);
            if(i && to.inView(view)<.6f)continue;
            if(hides(to,self)<=.25f)return to;
        }
        return straight;
    }
    // The larger share: of the new window that lies on others, or of one
    // other window that would vanish behind it.
    float hides(const Pane& pane,Id self) const noexcept {
        constexpr int n=8;
        const auto share=[](const Pane& a,const Pane& b) {
            int on=0;
            for(int y=0;y<n;++y)for(int x=0;x<n;++x) {
                Sight s;
                float u,v,range;
                direction(a.point((x+.5f)/n,(y+.5f)/n),s.yaw,s.pitch);
                on+=b.meets(s,u,v,range) && Box{0,0,1,1}.holds(u,v);
            }
            return float(on)/(n*n);
        };
        float most=0,sum=0;
        for(const auto& w:all_)if(w.id!=self) {
            sum+=share(pane,w.place);
            most=std::max(most,share(w.place,pane));
        }
        return std::max(most,sum);
    }
    float detail_{20};                                       // pixels per degree of the headset
};
} // namespace vr::pane
