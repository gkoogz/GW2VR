#pragma once
#include "WindowList.h"

// Selection, spring, fades and tile places of the panel. No graphics.
// Package B.
namespace vr::pane {
class Switcher{
public:
    // The panel in du from its middle, right and up positive. scale() comes on top.
    static constexpr float width=62,height=31;
    static constexpr float row=4.6f;                         // middle of the tiles
    static constexpr float bigWidth=22,bigHeight=12.4f,smallWidth=15,smallHeight=8.4f;
    static constexpr float step1=19.9f,step2=16.4f;          // to the first neighbour, to every further one
    static constexpr unsigned ring=5;                        // from here on the row goes round
    static constexpr uint64_t holdMs=150;                    // a shorter Alt+Tab shows no panel
    struct Card{unsigned index{};float x{},y{},halfWidth{},halfHeight{},chosen{};}; // chosen: 1 in the middle, 0 from the neighbour on

    void open(const std::vector<Entry>& list,bool gameFirst,const View& view,uint64_t now,bool pinned) {
        const bool seen=visible();
        count_=unsigned(list.size())+gameFirst;
        selected_=0;at_=goal_=speed_=0;
        openedAt_=now;pinned_=pinned;open_=true;
        if(!seen)place(view);                                // a panel that was just leaving stays where it is
    }
    void step(int by) noexcept {
        if(!open_ || !count_)return;
        const int n=int(count_);
        selected_=unsigned(((int(selected_)+by)%n+n)%n);
        goal_=count_>=ring?goal_+by:float(selected_);
    }
    void select(unsigned index) noexcept {
        if(!open_ || index>=count_)return;
        selected_=index;
        goal_=count_>=ring?goal_+std::remainder(float(index)-goal_,float(count_)):float(index);
    }
    void close(uint64_t) noexcept {open_=false;}
    // Once per pair. dt from the display time, so both eyes and uneven
    // refreshes show one even movement.
    void tick(const View& view,uint64_t now,float dt) noexcept {
        dt=dt>0?std::min(dt,.1f):0.f;                        // also for a broken number
        if(!open_)opacity_=std::max(0.f,opacity_-dt/.14f);
        else if(pinned_ || (now>=openedAt_ && now-openedAt_>=holdMs))opacity_=std::min(1.f,opacity_+dt/.12f);
        if(!opacity_) {if(open_)place(view);}
        else follow(view,dt);
        // Critically damped and exact for any step.
        constexpr float w=18;
        const float off=at_-goal_,j=(speed_+w*off)*dt,fall=std::exp(-w*dt);
        speed_=(speed_-w*j)*fall;
        at_=goal_+(off+j)*fall;
        if(std::abs(at_-goal_)<1e-4f && std::abs(speed_)<1e-3f) {at_=goal_;speed_=0;}
        if(count_>=ring) {                                   // stay near 0 after many rounds
            const float turns=std::floor(goal_/count_)*count_;
            goal_-=turns;at_-=turns;
        }
    }
    int selected() const noexcept {return open_ && count_?int(selected_):-1;} // -1: none. With gameFirst 0 is the game
    bool active() const noexcept {return open_;}             // takes input
    bool visible() const noexcept {return opacity_>0;}
    bool pinned() const noexcept {return pinned_;}
    unsigned count() const noexcept {return count_;}
    float opacity() const noexcept {return opacity_*opacity_*(3-2*opacity_);}
    float scale() const noexcept {return scale_;}

    Pane panel(float curve,float distance) const noexcept {return Pane::window(yaw_,pitch_,distance,width*scale_,width/height,curve);}
    // Where a tile is now. False: outside the panel.
    bool card(unsigned index,Card& c) const noexcept {
        if(index>=count_)return false;
        float d=float(index)-at_;
        if(count_>=ring)d=std::remainder(d,float(count_));
        const float away=std::abs(d),first=std::min(away,1.f),part=first*first*(3-2*first);
        c.index=index;c.chosen=1-part;c.y=row;
        c.x=std::copysign(step1*first+step2*std::max(0.f,away-1),d);
        c.halfWidth=.5f*(bigWidth+(smallWidth-bigWidth)*part);
        c.halfHeight=.5f*(bigHeight+(smallHeight-bigHeight)*part);
        return std::abs(c.x)-c.halfWidth<.5f*width-1;
    }
    // The visible tiles from the middle outwards, then the panel. They are
    // drawn on the panel itself. Each place here is the flat pane that covers
    // the same part of the view, for the pointer.
    unsigned items(Item (&out)[maxTiles+1],float curve,float distance) const noexcept {
        const auto whole=panel(curve,distance);
        if(!visible() || !whole.valid())return 0;
        Card cards[maxTiles];
        unsigned n=0;
        for(unsigned i=0;i<count_;++i) {
            Card c;
            if(!card(i,c))continue;
            unsigned at=n<maxTiles?n:maxTiles;
            while(at && std::abs(cards[at-1].x)>std::abs(c.x)) {if(at<maxTiles)cards[at]=cards[at-1];--at;}
            if(at<maxTiles) {cards[at]=c;n=std::min(n+1,maxTiles);}
        }
        for(unsigned i=0;i<n;++i) {
            const auto& c=cards[i];
            const float edge=.5f*width-.5f;
            out[i]={};
            out[i].id=c.index+1;out[i].whole=Part::Tile;out[i].inert=!open_;
            out[i].place=cover(whole,std::max(c.x-c.halfWidth,-edge),std::min(c.x+c.halfWidth,edge),c.y-c.halfHeight,c.y+c.halfHeight);
        }
        out[n]={};
        out[n].place=whole;out[n].whole=Part::Panel;out[n].inert=!open_;
        return n+1;
    }
private:
    static constexpr float rad=HudPlacement::rad;
    Pane cover(const Pane& whole,float left,float right,float low,float high) const noexcept {
        const auto at=[&](float x,float y) {
            Sight s;
            direction(whole.point(.5f+x/width,.5f-y/height),s.yaw,s.pitch);
            return s;
        };
        const float x=.5f*(left+right),y=.5f*(low+high);
        const auto p=whole.point(.5f+x/width,.5f-y/height);
        const auto middle=at(x,y);
        const auto flat=Pane::window(middle.yaw,middle.pitch,std::hypot(p.x,p.y,p.z),2,1,0);
        // The edges as seen from the seat, in du of the flat pane.
        const auto seen=[&](float a,float b,bool across) {
            float u=.5f,v=.5f,range;
            flat.meets(at(a,b),u,v,range);
            return across?2*u-1:1-2*v;
        };
        const float l=seen(left,y,true),r=seen(right,y,true),b=seen(x,low,false),t=seen(x,high,false);
        if(!(r>l && t>b))return {};
        const auto centre=flat.point(.5f+.25f*(l+r),.5f-.25f*(b+t));
        float yaw,pitch;
        direction(centre,yaw,pitch);
        return Pane::window(yaw,pitch,std::hypot(centre.x,centre.y,centre.z),r-l,(r-l)/(t-b),0);
    }
    // In the middle of the view, but never at the player's knees.
    static bool wanted(const View& view,float& yaw,float& pitch) noexcept {
        if(!view.valid())return false;
        Sight ahead{view.at,view.yaw(),std::clamp(view.pitch(),-20*rad,25*rad)};
        direction(along(ahead,1.5f),yaw,pitch);
        pitch=std::clamp(pitch,-20*rad,25*rad);
        return true;
    }
    void place(const View& view) noexcept {
        if(!wanted(view,yaw_,pitch_))return;
        gliding_=false;
        // Few pixels per degree: larger, so the small lines stay readable.
        scale_=view.pixelsPerDegree>0?std::clamp(13/view.pixelsPerDegree,1.f,1.25f):1.f;
    }
    void follow(const View& view,float dt) noexcept {
        float yaw,pitch;
        if(!wanted(view,yaw,pitch))return;
        const float turn=std::remainder(yaw-yaw_,6.2831853f),off=std::hypot(turn*std::cos(pitch_),pitch-pitch_);
        if(off>25*rad)gliding_=true;
        if(off<2*rad)gliding_=false;
        if(!gliding_)return;
        const float part=1-std::exp(-dt/.25f);
        yaw_=std::remainder(yaw_+part*turn,6.2831853f);
        pitch_+=part*(pitch-pitch_);
    }
    unsigned count_{},selected_{};
    float at_{},goal_{},speed_{};                            // of the row, in tiles
    float yaw_{},pitch_{},scale_{1},opacity_{};
    uint64_t openedAt_{};
    bool open_{},pinned_{},gliding_{};
};
} // namespace vr::pane
