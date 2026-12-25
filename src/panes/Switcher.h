#pragma once
#include "WindowList.h"

// The open windows as one row of small cards: selection, movement and places.
// No graphics. Package B.
//
// The row lies on a ring around the seat, so 1 du along it is 1 degree of
// view everywhere. Every card is a level pane of its own that faces the
// player. What is drawn and what the pointer hits is the same pane.
namespace vr::pane {
class Switcher{
public:
    static constexpr float height=9.5f,gap=1.8f;             // du. Every card has this height
    static constexpr float grown=.13f;                       // the chosen one is that much larger
    static constexpr float slim=.55f,broad=2.f;              // shapes beyond these are cut, not squeezed
    static constexpr float rest=20;                          // the middle of the chosen card goes no further right than this
    static constexpr float titleAt=1.75f,noteAt=3.95f,hintAt=7.f; // below the chosen card, times scale()
    static constexpr float words=9;                          // the dark area is at least that wide to both sides of a title
    static constexpr float fade=11;                          // and then ends softly over this
    static constexpr uint64_t holdMs=150;                    // a shorter Alt+Tab shows nothing

    // hud: the first card begins 10 % of the screen left of its middle.
    void open(const std::vector<Entry>& list,bool gameFirst,const View& view,uint64_t now,bool pinned,const HudPlacement* hud=nullptr) {
        cards_.clear();
        cards_.reserve(list.size()+1);
        const auto add=[&](float aspect) {cards_.push_back({height*std::clamp(aspect>0?aspect:1.6f,slim,broad),0,0});};
        if(gameFirst)add(16.f/9);
        for(const auto& e:list)add(e.aspect);
        selected_=0;speed_=0;lead_=13.6f;
        if(hud && hud->halfWidth>0) {
            float yaw,pitch;
            direction(Pane::hud(*hud).point(.4f,.5f),yaw,pitch);
            lead_=std::clamp(-yaw/rad,5.f,20.f);
        }
        if(!cards_.empty())cards_[0].chosen=1;
        shift_=goal();
        openedAt_=now;pinned_=pinned;
        const bool seen=visible();
        open_=true;
        if(!seen)place(view);                                // a row that was just leaving stays where it is
        view_=view;
    }
    void step(int by) noexcept {
        if(!open_ || cards_.empty())return;
        const int n=int(cards_.size());
        selected_=unsigned(((int(selected_)+by)%n+n)%n);
    }
    void select(unsigned index) noexcept {if(open_ && index<cards_.size())selected_=index;}
    void close(uint64_t) noexcept {open_=false;}
    // Once per pair. dt from the display time, so both eyes and uneven
    // refreshes show one even movement.
    void tick(const View& view,uint64_t now,float dt) noexcept {
        dt=dt>0?std::min(dt,.1f):0.f;                        // also for a broken number
        if(!open_)opacity_=std::max(0.f,opacity_-dt/.14f);
        else if(pinned_ || (now>=openedAt_ && now-openedAt_>=holdMs))opacity_=std::min(1.f,opacity_+dt/.12f);
        if(!opacity_) {if(open_)place(view);}
        else follow(view,dt);
        if(view.valid())view_=view;
        for(unsigned i=0;i<cards_.size();++i)spring(cards_[i].chosen,cards_[i].speed,i==selected_?1.f:0.f,dt);
        spring(shift_,speed_,goal(),dt);
    }
    int selected() const noexcept {return open_ && !cards_.empty()?int(selected_):-1;} // -1: none. With gameFirst 0 is the game
    bool active() const noexcept {return open_;}             // takes input
    bool visible() const noexcept {return opacity_>0;}
    bool pinned() const noexcept {return pinned_;}
    unsigned count() const noexcept {return unsigned(cards_.size());}
    float opacity() const noexcept {return opacity_*opacity_*(3-2*opacity_);}
    float scale() const noexcept {return scale_;}            // of the letters, for few pixels per degree
    float chosen(unsigned index) const noexcept {return index<cards_.size()?std::clamp(cards_[index].chosen,0.f,1.f):0.f;}
    // The middle of a card in du from the middle of the view at the opening.
    float at(unsigned index) const noexcept {
        float x=shift_-lead_;
        for(unsigned i=0;i<cards_.size();++i) {
            const float w=wide(i);
            if(i==index)return x+.5f*w;
            x+=w+gap;
        }
        return x;
    }
    // A pane in the middle of the row, for lines that belong to no card.
    Pane middle(float distance) const noexcept {return Pane::window(yaw_,pitch_,distance,60,6,0);}

    // The one dark area behind all cards and the title. It follows from the
    // whole row and not from what is in view, so it moves only with the row.
    struct Area{Pane pane{};float x{},y{},halfWidth{},halfHeight{},soft{};}; // du of its own pane. soft: beyond that size
    Area area(float distance) const noexcept {
        const auto e=extent();
        // A level pane around the seat, where the row is a straight line at
        // any height. There a degree is 1/cos longer.
        const float k=1/std::cos(pitch_),left=std::max(e.left,-reach),right=std::min(e.right,reach);
        return {Pane::window(yaw_,0,distance+.12f,60,6,1),.5f*(left+right)*k,std::asinh(std::tan(pitch_))/rad+.5f*(e.top+e.low)*k,
                .5f*(right-left)*k,.5f*(e.top-e.low)*k,fade*k};
    }

    // The cards in view, the chosen one first, then from the middle of the
    // view outwards. Last an unseen strip about as large as the dark area, so
    // that no click between two cards reaches the game.
    unsigned items(Item (&out)[maxTiles+1],float curve,float distance) const noexcept {
        if(!visible() || !(distance>0))return 0;
        struct Seen{unsigned index{};float off{},left{},right{};Pane place{};} seen[maxTiles];
        unsigned n=0;
        float x=shift_-lead_;
        for(unsigned i=0;i<cards_.size();++i) {
            const float w=wide(i),mid=x+.5f*w;
            x+=w+gap;
            const float turn=mid*rad/std::cos(pitch_);
            if(turn<-reach*rad)continue;
            if(turn>reach*rad)break;                         // or a long row would come round from behind
            const auto pane=card(turn,mid,w,height*(1+grown*chosen(i)),curve,distance);
            if(!inView(pane))continue;
            const float off=i==selected_?-1:std::abs(std::remainder(pane.yaw-view_.yaw(),6.2831853f));
            unsigned at=n;
            while(at && seen[at-1].off>off) {if(at<maxTiles)seen[at]=seen[at-1];--at;}
            if(at<maxTiles) {seen[at]={i,off,mid-.5f*w,mid+.5f*w,pane};n=std::min(n+1,maxTiles);}
        }
        auto e=extent();
        float left=e.middle-words,right=e.middle+words;
        for(unsigned i=0;i<n;++i) {
            left=std::min(left,seen[i].left);right=std::max(right,seen[i].right);
            out[i]={};
            out[i].id=seen[i].index+1;out[i].whole=Part::Tile;out[i].inert=!open_;out[i].place=seen[i].place;
        }
        out[n]={};
        out[n].whole=Part::Panel;out[n].inert=!open_;out[n].place=strip(left-5,right+5,e.low-5,e.top+7,distance);
        return n+1;
    }
    // Cards further right whose small pictures may be fetched ahead.
    unsigned ahead(const Item* shown,unsigned count,unsigned (&out)[2]) const noexcept {
        unsigned last=0,n=0;                                 // id is index+1
        for(unsigned i=0;i<count;++i)if(shown[i].whole==Part::Tile)last=std::max(last,unsigned(shown[i].id));
        while(n<2 && last && last+n<cards_.size()) {out[n]=last+n;++n;}
        return n;
    }
private:
    static constexpr float rad=HudPlacement::rad,reach=110;
    struct Card{float width{},chosen{},speed{};};
    struct Extent{float left{},right{},low{},top{},middle{};}; // du, middle: of the chosen card, on its way too

    float wide(unsigned i) const noexcept {return cards_[i].width*(1+grown*chosen(i));}
    // Where the dark area is darkest. The outer cards and lines already lie
    // on its long fade, so no box can be made out.
    Extent extent() const noexcept {
        if(cards_.empty())return {-7,7,-1,1,0};
        float x=shift_-lead_,end=x-gap,sum=0,weight=0;
        const float first=x+2;
        for(unsigned i=0;i<cards_.size();++i)end+=wide(i)+gap;
        end-=2;
        // Room for a title at the ends grows and shrinks with the highlight.
        float before=0,after=0;
        for(unsigned i=0;i<cards_.size();++i) {
            const float w=wide(i),c=chosen(i),middle=x+.5f*w;
            sum+=c*middle;weight+=c;
            before+=c*std::max(0.f,first-middle+words);
            after+=c*std::max(0.f,middle+words-end);
            x+=w+gap;
        }
        const float half=.5f*height*(1+grown);
        return {first-before,end+after,-half-(pinned_?hintAt-1.5f:noteAt-1.5f)*scale_,half-5,weight>.01f?sum/weight:0.f};
    }
    // How far left the row has to be for the chosen card.
    float goal() const noexcept {
        if(cards_.empty())return 0;
        float x=-lead_;
        for(unsigned i=0;i<selected_;++i)x+=cards_[i].width+gap;
        return std::min(0.f,rest-x-.5f*cards_[selected_].width*(1+grown));
    }
    // Critically damped and exact for any step.
    static void spring(float& x,float& speed,float goal,float dt) noexcept {
        if(x==goal && speed==0)return;
        constexpr float w=18;
        const float off=x-goal,j=(speed+w*off)*dt,fall=std::exp(-w*dt);
        speed=(speed-w*j)*fall;
        x=goal+(off+j)*fall;
        if(std::abs(x-goal)<1e-4f && std::abs(speed)<1e-3f) {x=goal;speed=0;}
    }
    // As far away as the HUD's own curve is in that direction, but never
    // deeper than the windows behind the row.
    Pane card(float turn,float x,float w,float h,float curve,float distance) const noexcept {
        const float c=std::cos(std::min(std::abs(x)*rad,1.2f)),k=std::clamp(curve,0.f,1.f);
        float range=1/c;
        if(k>=.005f) {
            const float b=(1/k-1)*c;
            range=-b+std::sqrt(std::max(0.f,b*b+2/k-1));
        }
        return Pane::window(yaw_+turn,pitch_,std::min(range*distance,distance+.1f),w,w/h,curve);
    }
    bool inView(const Pane& pane) const noexcept {
        if(!view_.valid())return true;
        // View knows what both eyes see. One eye alone sees further out.
        auto lens=view_;
        for(float* edge:{&lens.left,&lens.right,&lens.up,&lens.down})*edge=std::tan(std::min(std::atan(*edge)+14*rad,1.45f));
        for(float v:{0.f,.5f,1.f})for(float u:{0.f,.5f,1.f}) {
            const auto p=pane.point(u,v);
            float yaw,pitch;
            direction({p.x-view_.at.x,p.y-view_.at.y,p.z-view_.at.z},yaw,pitch);
            if(lens.sees(yaw,pitch))return true;
        }
        return false;
    }
    // One pane around this part of the ring. It is a little higher than
    // needed when the row hangs high or low.
    Pane strip(float left,float right,float low,float top,float distance) const noexcept {
        const float turn=rad/std::cos(pitch_),yaw=yaw_+.5f*(left+right)*turn,pitch=pitch_+.5f*(low+top)*rad;
        const auto one=Pane::window(yaw,pitch,distance,2,1,1); // 1 du to each side
        float x=0,y=0;
        for(float a:{left,.5f*(left+right),right})for(float b:{low,top}) {
            const Sight s{{},yaw_+a*turn,pitch_+b*rad};
            float u=.5f,v=.5f,range;
            if(one.meets(s,u,v,range)) {x=std::max(x,std::abs(2*u-1));y=std::max(y,std::abs(2*v-1)*one.height()*.5f);}
        }
        return Pane::window(yaw,pitch,distance,2*x,x/y,1);
    }
    // In the middle of the view, but never at the player's knees.
    static bool wanted(const View& view,float& yaw,float& pitch) noexcept {
        if(!view.valid())return false;
        const Sight ahead{view.at,view.yaw(),std::clamp(view.pitch(),-20*rad,25*rad)};
        direction(along(ahead,1.5f),yaw,pitch);
        pitch=std::clamp(pitch,-20*rad,25*rad);
        return true;
    }
    void place(const View& view) noexcept {
        if(!wanted(view,yaw_,pitch_))return;
        gliding_=false;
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
    std::vector<Card> cards_;
    View view_{};
    unsigned selected_{};
    float shift_{},speed_{},lead_{13.6f};                    // du. shift_: 0 at the start, then to the left
    float yaw_{},pitch_{},scale_{1},opacity_{};
    uint64_t openedAt_{};
    bool open_{},pinned_{},gliding_{};
};
} // namespace vr::pane
