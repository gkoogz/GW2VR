#include "HudLabels.h"
#include "HudModalBounds.h"
#include "HudTrack.h"
#ifdef GW2VR_TEST_HUD_SCAN
#include "HudCells.h"
#include "HudFlood.h"
#include "../tests/HudScanTrial.h"
#endif
#include "Observer.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <climits>
#include <utility>
#include <vector>

namespace vr {
namespace {
using Cell=uint32_t;
constexpr Cell actor=1u<<29,window=1u<<30,outline=1u<<31;
int coverage(Cell a){return (a>>16)&31;}
int pigment(Cell a){return (a>>21)&31;}
int hue(Cell a){return (a>>26)&7;}
float depth(Cell a) {
    // Positive, normal binary16 in axial metres, never NDC depth.
    const unsigned exp=(a>>10)&31;
    if(!exp || exp==31)return 0;
    const uint32_t word=((exp+112u)<<23)|((a&1023)<<13);
    float value;std::memcpy(&value,&word,4);
    return value>.25f && value<10000 ? value:0;
}
struct Grid {
    const Cell* cells;unsigned pitch;
    int w,h;
    const uint8_t* ownership;
#ifdef GW2VR_TEST_HUD_SCAN
    const hud::Cells& index;
#endif
    bool detached(int x,int y) const {return (ownership[size_t(y)*w+x]&0x80)!=0;}
    bool reserved(int x,int y) const {return (ownership[size_t(y)*w+x]&0xa0)!=0;}
    Cell operator()(int x,int y) const {return cells[size_t(y)*pitch+x];}
};
struct Box {
    int l,t,r,b;
    int width() const{return r-l;}
    int height() const{return b-t;}
    int area() const{return height()*width();}
    int cx() const{return (l+r)/2;}
    bool hits(const Box& other) const{return l<other.r && r>other.l && t<other.b && b>other.t;}
    void extend(const Box& other){
        l=std::min(l,other.l);t=std::min(t,other.t);r=std::max(r,other.r);b=std::max(b,other.b);
    }
    Box grow(int s,const Grid& g) const {
        return {std::max(0,l-s),std::max(0,t-s),std::min(g.w,r+s),std::min(g.h,b+s)};
    }
};
// Find the native lower toolbar using its broad continuous row, not the
// location or colour of any one health globe. Gaps between slots may be
// several pixels wide. Upper corners and the minimap keep their own plane.
SkillArea skillArea(const HudFrame& f,const Grid& g) {
    auto bar=SkillArea::fallback(f.width,f.height);
    const int center=g.w/2;
    int line=g.h;
    for(int y=g.h-1;y>=g.h*96/100;y--){
        int painted=0;
        for(int i=0;i<g.w;i++)painted+=coverage(g(i,y))>=3;
        // Chat + minimap + skill slots can briefly span over 90% of a
        // row. Only the contiguous band at the bottom is the XP strip.
        if(painted*100>=g.w*98)line=y;
        else if(line!=g.h || y<g.h-2)break;
    }
    bar.line=std::min(f.height,unsigned(4*line));
    const int gap=std::max(2,g.w/200);
    std::vector<int> spans;
    for(int y=std::min(line-1,g.h-1);y>=g.h*81/100;y--){
        auto reach=[&](int dir) {
            int end=0;
            for(int d=0;d-end<=gap && center+d*dir>=0 && center+d*dir<g.w;++d){
                const auto a=g(center+d*dir,y);
                if(coverage(a)>2)end=d+1;
            }
            return end;
        };
        int l=reach(-1),r=reach(1);
        int a=std::min(l,r),b=std::max(l,r);
        if(a>=g.w/12 && b<=g.w*43/100 && a*4>b*3)spans.push_back(b);
    }
    if(spans.size()>=3) {
        auto mid=spans.begin()+spans.size()/2;
        std::nth_element(spans.begin(),mid,spans.end());
        int extent=*mid+std::max(2,g.w/128);
        // Reserve space for profession-specific buttons, cooldowns and boons.
        bar.top=4*std::max(g.h*72/100,line-std::max(g.h/7,extent/2));
        bar.left=4*std::max(0,center-extent);
        bar.right=std::min(unsigned(4*(center+extent)),f.width);
        // The XP tips extend well above the continuous strip. Find
        // the lower edge of a docked compass without including the
        // adjacent ornament. Prefer the actual draw footprint. A
        // dense rectangle is also useful on other UI shader layouts.
        const int end=std::max(0,line-1);
        int right=g.w,foot=0,streak=0;
        for(int y=end;y>=g.h*76/100 && streak<12;--y){
            int l=g.w,hit=0,miss=0;
            const int skip=std::max(2,g.w/64);
            for(int x=g.w-skip;x>=g.w/2;--x){
                const auto cell=g(x,y);
                if(coverage(cell)>=13 && (!(cell&window) || coverage(cell)>16)){
                    ++hit;miss=0;l=x;
                } else if(++miss>2)break;
            }
            if(hit<std::max(9,g.w/23) || hit*5<(g.w-skip-l)*4){
                foot=0;right=g.w;streak=0;continue;
            }
            if(!foot)foot=y+1;
            ++streak;right=std::min(right,l);
        }
        const bool docked=streak>=std::min(12,std::max(4,g.h/16));
        if(docked){
            // Include the border omitted by the inset in the shader.
            const int stop=std::min(line,foot+(f.compassTiles?1:0));
            if(stop>=g.h*94/100)bar.line=std::min(bar.line,unsigned(4*stop));
        } else if(line<g.h){
            const int margin=std::min(g.h/24,(g.h-line)*5/2);
            bar.line=std::min(bar.line,unsigned(4*(g.h-margin)));
        }
        const unsigned spread=unsigned(4*extent);
        bar.paintTop=std::max(bar.top,f.height-std::min(f.height/7,spread/3));
        // Keep the detached brush strokes that stop before the map.
        // The opposite edge reserves chat even on ultrawide displays.
        const unsigned space=std::min(spread*5/3,f.width/2);
        bar.paintLeft=std::min(bar.left,std::max(f.width/2-space,f.width*24/100));
        const unsigned edge=docked ? unsigned(4*right)-std::min(12u,unsigned(4*right)):f.width;
        bar.paintRight=std::min(f.width,std::max(bar.right,std::min(f.width/2+space,edge)));
    }
    return bar;
}
// Per-pixel marks from the game before panels cover the labels. Use
// exact half-open extent, including tiny bars and badges. A touching
// letter from the next row cannot resurrect a depth-rejected name.
unsigned printed(const WorldCaption& q,const Cell* mask,unsigned pitch) {
    static constexpr uint8_t ones[]{0,1,1,2,1,2,2,3,1,2,2,3,2,3,3,4};
    if(!mask)return 0;
    unsigned found=0;
    for(unsigned y=q.top;y<q.bottom;y++){
        const auto* row=mask+size_t(y/4)*pitch;
        const unsigned shift=4*(y%4);
        for(unsigned x=q.left;x<q.right;){
            const unsigned stop=std::min(q.right,(x&~3u)+4);
            found+=ones[(row[x/4]>>(shift+x%4))&((1u<<(stop-x))-1)];
            x=stop;
        }
        if(found>=4)break;
    }
    return found;
}
// Whether less than half of a text's rectangle has ink. Every fourth row is
// enough for the log.
bool sparse(const WorldCaption& q,const Cell* mask,unsigned pitch) {
    unsigned found=0,all=0;
    for(unsigned y=q.top+1;y<q.bottom;y+=4){
        const auto* row=mask+size_t(y/4)*pitch;
        const unsigned shift=4*(y%4);
        for(unsigned x=q.left;x<q.right;++x)found+=(row[x/4]>>(shift+x%4))&1;
        all+=q.right-q.left;
    }
    return 2*found<all;
}
// A matching draw can be completely hidden by the game's own depth
// test. Detach only visible text, and leave controls that cover a name
// where they are. No source text or unoccluded glyph atlas is ever used.
bool visible(const Box& b,const Grid& g){
    int ink=0,core=0,edge=0;
    const Box surround=b.grow(1,g);
    int outside=0;
    for(int y=surround.t;y<surround.b;++y)for(int x=surround.l;x<surround.r;++x){
        const auto a=g(x,y);
        if(x<b.l || x>=b.r || y<b.t || y>=b.b){
            outside+=coverage(a);
            continue;
        }
        if((a&window) || coverage(a)>16)return false;
        ink+=coverage(a);
        core+=pigment(a);
        edge+=(a&outline)!=0;
    }
    // An occasional touching title is fine. A large surrounding block
    // of UI or a solid fill is unsafe to move as a rectangle.
    return ink>=std::max(8,b.area()/3) && ink<15*b.area() &&
           (core>=3 || edge>=3) && outside<10*std::max(1,surround.area()-b.area());
}
// Permanent panels live at the perimeter. In particular, a team-coloured
// line in chat, the red health globe and an objective title are not names.
// Window/tooltip pixels also carry a separate before-windows witness.
bool fixed(Box b,const Grid& g){
    return b.t<g.h*6/100 || b.b>g.h*89/100 ||
        (b.cx()<g.w*28/100 && b.b>g.h*71/100) ||
        (b.cx()>g.w*81/100 && b.b>g.h*66/100) ||
        (b.cx()>g.w*79/100 && b.t<g.h*47/100) ||
        // Party frames and lists lean on an edge of the screen.
        b.l<g.w*5/100 || b.r>g.w*95/100 ||
        // New items scroll by above the compass, between the two.
        (b.cx()>g.w*76/100 && b.r>g.w*82/100 && b.b>g.h*36/100) ||
        (b.cx()<g.w*21/100 && b.t<g.h*28/100) ||
        (b.l<g.w*64/100 && b.r>g.w*36/100 && b.t<g.h*14/100) ||
        (b.l<g.w*68/100 && b.r>g.w*32/100 && b.b>g.h*85/100);
}
struct Run:Box {
    unsigned parent{};
};
// Join rows of glyph cores, not the background they're drawn over.
// Disconnected letters and spaces stay together. Adjacent vertical lines
// can share the eventual distance without turning a panel into a word.
std::vector<Box> words(const Grid& g){
    std::vector<Run> runs;
    runs.reserve(512);
    size_t previous=0;
    auto root=[&](unsigned i){
        while(runs[i].parent!=i){
            runs[i].parent=runs[runs[i].parent].parent;
            i=runs[i].parent;
        }
        return i;
    };
    const int gap=std::clamp(g.h/144,1,3);
    for(int y=0;y<g.h;y++){
        const auto before=runs.size();
        auto prior=previous;
        for(int x=0;x<g.w;){
            auto core=[&](int i){
                Cell a=g(i,y);
                return pigment(a)>0 && !(a&window) && !g.reserved(i,y);
            };
#ifdef GW2VR_TEST_HUD_SCAN
            // Pigment and the window bit are immutable. Ownership is not.
            x=g.index.next(x,y,&hud::Cells::Candidates::pigment);
            while(x<g.w && g.reserved(x,y))x=g.index.next(x+1,y,&hud::Cells::Candidates::pigment);
#else
            while(x<g.w && !core(x))++x;
#endif
            if(x==g.w)break;
            const auto start=x;
            int end=x+1;
            while(++x<g.w && x-end<=gap)if(core(x))end=x+1;
            // The first pixel after the permitted gap may start another run.
            Run r{{start,y,end,y+1},unsigned(runs.size())};
            while(prior<before && runs[prior].r<start)++prior;
            for(auto i=prior;i<before && runs[i].l<=end;i++){
                const auto a=root(unsigned(i));
                if(r.parent==runs.size())r.parent=a;
                else if(a!=r.parent){runs[std::max(a,r.parent)].parent=std::min(a,r.parent); r.parent=std::min(a,r.parent);}
            }
            runs.push_back(r);
            if(runs.size()>16384)return {};
        }
        previous=before;
    }
    for(unsigned i=0;i<runs.size();++i)runs[root(i)].extend(runs[i]);
    std::vector<Box> out;
    for(unsigned i=0;i<runs.size();++i)if(root(i)==i){
        const auto b=runs[i];
        if(b.width()<2 || b.height()<2 || b.height()>std::max(12,g.h/14) ||
           b.width()>g.w/3 || fixed(b,g))continue;
        out.push_back(b);
        if(out.size()>768)return {};
    }
    return out;
}
struct Mark:Box {
    int tone{},ink{};
};
bool strokes(const Box& b,const Grid& g,Mark& result) {
    // Include the dark edge and the one-pixel antialiasing fringe.
    const Box bound=b.grow(1,g);
    int count=0,edge=0,paint=0;
    std::array<int,8> votes{};
    for(int y=bound.t;y<bound.b;++y)for(int x=bound.l;x<bound.r;++x) {
        Cell a=g(x,y);
        if((a&window) || g.reserved(x,y))return false;
        if(a&outline)++edge;
        paint+=coverage(a);
        votes[hue(a)]+=pigment(a);
        count+=pigment(a);
    }
    const int area=bound.area()*16;
    if(!edge || edge<std::max(1,b.width()/4) || count<6 || count<area/55 ||
       paint>area*93/100 || count>area*57/100)return false;
    const int tone=int(std::max_element(votes.begin()+1,votes.end())-votes.begin());
    if(!votes[tone])return false;
    result={bound,tone,count};
    return true;
}
// A row of adjacent names can look exactly like a single long word.
// Only cut it when the game also drew distinct silhouettes under it,
// and the text has a matching space or a change of colour at the cut.
void splitRow(const Mark& word,const Grid& g,std::vector<Mark>& out) {
    const int h=word.height();
    auto keep=[&]{out.push_back(word);};
    if(word.width()<4*h || word.width()<16)return keep();
    struct Body {int l,r,y;float z;int center() const{return (l+r)/2;}};
    std::vector<Body> shapes;
    const int limit=std::min(g.h-1,word.b+std::min(std::max(3*h,g.h/24),g.h/7));
    for(int x=word.l;x<word.r;++x)for(int y=word.b-1;y<limit;++y){
        if(!(g(x,y)&g(x,y+1)&actor))continue;
        const auto z=depth(g(x,y));
        if(!z || std::abs(z-depth(g(x,y+1)))>std::max(.35f,z*.03f))continue;
        if(!shapes.empty() && x-shapes.back().r<2 && std::abs(y-shapes.back().y)<h &&
           std::abs(z-shapes.back().z)<std::max(.5f,z*.035f)) {
            shapes.back().r=x+1;
        } else shapes.push_back({x,x+1,y,z});
        break;
    }
    shapes.erase(std::remove_if(shapes.begin(),shapes.end(),[](const Body& a){return a.r-a.l<2;}),shapes.end());
    if(shapes.size()<2 || shapes.size()>10)return keep();
    auto ink=[&](int l,int r) {
        l=std::max(l,word.l);r=std::min(r,word.r);
        std::array<int,8> bins{};
        int n=0;
        for(int x=l;x<r;x++)for(int y=word.t;y<word.b;y++){
            const auto a=g(x,y);
            bins[hue(a)]+=pigment(a);n+=pigment(a);
        }
        const auto best=std::max_element(bins.begin()+1,bins.end());
        return std::pair<int,int>{n,*best*2>=n?int(best-bins.begin()):0};
    };
    const size_t begin=out.size();
    // If a run extends across several distinct actors but cannot be
    // separated, do not assign everybody the distance of the middle one.
    auto undo=[&] {
        out.resize(begin);
        if(shapes.size()<3 || shapes.back().center()-shapes.front().center()<word.width()/2)keep();
    };
    int l=word.l;
    for(size_t i=0;i<shapes.size();i++){
        const int x=shapes[i].center();
        int r=word.r;
        if(i+1<shapes.size()){
            const int next=shapes[i+1].center(),span=next-x;
            if(span<std::max(4,3*h/2) || std::abs(shapes[i].y-shapes[i+1].y)>h)return undo();
            const int mid=(x+next)/2,range=std::max(1,span/5);
            int best=INT_MAX,penalty=0;
            const int left=ink(x-range,x+range).second;
            const int right=ink(next-range,next+range).second;
            for(int cut=mid-range;cut<=mid+range;cut++){
                auto a=ink(cut-1,cut),b=ink(cut,cut+1);
                // Moving the cut one column right reassigns just that
                // column. Accumulate mismatched colour in a single scan.
                if(left && right && left!=right){
                    if(a.second==right)penalty+=a.first;
                    if(a.second==left)penalty-=a.first;
                } else if(a.first && b.first)continue;
                const int cost=4*std::abs(cut-mid)+a.first+b.first+penalty*6;
                if(cost<best){best=cost;r=cut;}
            }
            if(r==word.r)return undo();
        }
        // Reject incidental shoulders under one long, centered title.
        int a=l,b=r;
        while(a<b && !ink(a,a+1).first)++a;
        while(b>a && !ink(b-1,b).first)--b;
        const auto [n,tone]=ink(a,b);
        if(b-a<3 || n<8 || std::abs(a+b-2*x)>std::max(5,(b-a)/(shapes.size()<3?3:2)))return undo();
        out.push_back({{l,word.t,r,word.b},tone?tone:word.tone,n});
        l=r;
    }
}
// Look *below* the word. Its pixels often face the sky. Prefer the
// game's character mask, then allow a well-supported foreground object.
// Never use different depths for two letters in one caption.
float anchor(const Mark& m,const Grid& g) {
    const int cx=m.cx(),h=m.height();
    const bool number=m.width()<=3*h;
    const int rx=std::clamp(number?h:std::max(h/2,m.width()/12),2,std::max(3,g.w/22));
    const int limit=std::min(g.h,m.b+std::min(std::max(h*(number?7:4),g.h/23),g.h/6));
    const int start=number?m.t:m.b-1;
    float best=1.e6f,z=0;
    for(int y=start;y<limit;y++) {
        const float vertical=float(std::abs(y-m.b))/h;
        if(y>=m.b && vertical>=best)break;
        for(int x=std::max(1,cx-rx);x<std::min(g.w-1,cx+rx+1);x++) {
            const auto cell=g(x,y);
            if(!(cell&actor))continue;
            const float d=depth(cell);
            if(!d)continue;
            const float score=vertical+float(3*std::abs(x-cx))/rx;
            if(score>=best)continue;
            float distances[9]{};
            int n=0;
            for(int i=std::max(0,y-1);i<=std::min(y+1,g.h-1);++i)
                for(int j=x-1;j<=x+1;++j){
                    const auto neighbour=g(j,i);float zd=depth(neighbour);
                    if((neighbour&actor) && zd && std::abs(zd-d)<std::max(.4f,.03f*d))distances[n++]=zd;
                }
            if(n<2)continue;
            std::sort(distances,distances+n);
            const float weight=score+1.f/n;
            if(weight<best) {best=weight;z=distances[n/2];}
        }
    }
    if(z)return z;

    // Nodes have no character tag, and some frame providers supply
    // only depth. Require an abrupt, supported foreground edge. A slope
    // sampled a whole line above can look nearer by several metres.
    if(m.tone==5 && !number)return 0;
    // Look on both sides of the visual centre. Kerning, level icons
    // and the last short word of a title can bias its ink by a few pixels.
    // Require agreement on both rows and a real step behind the object.
    const int width=std::min(3,std::max(1,h/4));
    const int span=std::max(rx,std::min(m.width()/6,g.w/28));
    for(int y=m.b-1;y<limit-1;y++){
        const float vertical=float(y-(m.b-1))/h;
        if(vertical>=best)break;
        for(int x=std::max(width,cx-span);x<=std::min(g.w-width-1,cx+span);x++){
            const float d=depth(g(x,y));
            if(!d || y<2)continue;
            const float above=depth(g(x,y-1)),prior=depth(g(x,y-2));
            const float step=above?above-d:d;
            if(above && (step<std::max(.32f,.045f*d) ||
                (prior && step<2.25f*std::max(0.f,prior-above))))continue;
            const float score=vertical+float(2*std::abs(x-cx))/span+
                              2.f*std::max(0.f,1.f-step/(d*.35f));
            if(score>=best)continue;
            float sum=0;
            int hits[2]{};
            for(int i=0;i<2;i++)for(int j=x-width;j<=x+width;j++) {
                const float range=depth(g(j,y+i));
                if(range && std::abs(range-d)<std::max(.25f,.02f*d)){sum+=range;++hits[i];}
            }
            if(hits[0]<=width || hits[1]<=width)continue;
            best=score;
            z=sum/(hits[0]+hits[1]);
        }
    }
    return z;
}
// A rising number can move beyond its supporting silhouette. Associate
// only ink that's actually present in this frame, never re-draw an old
// word. Bring the old 3D anchor into the new source camera first, so a
// camera turn or a zoom is not mistaken for migration of a label.
// A prompt or a speech bubble keeps its distance for longer than a word.
constexpr int cardTone=8;
struct Prediction {
    float x,y,width,height,z;
    int tone;
    uint64_t measured;
    bool used{};
};
std::vector<Prediction> history(const HudFrame* previous,const HudFrame& f) {
    std::vector<Prediction> tracks;
    if(!previous || previous->generation!=f.generation || !previous->time ||
       previous->width!=f.width || previous->height!=f.height ||
       f.time<previous->time || f.time-previous->time>(f.namePass?250:100) ||
       !previous->lens.valid() || !f.lens.valid() || previous->labels.size()>192)return tracks;
    CameraDelta delta{};
    if(!relativeCamera(previous->camera,f.camera,delta) ||
       std::hypot(delta.translation[0],delta.translation[1],delta.translation[2])>4)return tracks;
    for(const auto& a:previous->labels){
        if(!a.measured || a.measured>f.time || f.time-a.measured>(a.tone==cardTone?1500:260) || !a.tone)continue;
        const auto x=(float(a.left+a.right)/f.width-1)*previous->lens.tanX*a.metres;
        const auto y=(1-float(a.top+a.bottom)/f.height)*previous->lens.tanY*a.metres;
        auto point=[&](int i){
            return delta.translation[i]+x*delta.rotation[i]+y*delta.rotation[i+3]+a.metres*delta.rotation[i+6];
        };
        const auto z=point(2);
        if(!(z>.25f && z<10000))continue;
        const auto u=(1+point(0)/(z*f.lens.tanX))*f.width*.125f;
        const auto v=(1-point(1)/(z*f.lens.tanY))*f.height*.125f;
        if(!(u>0 && v>0 && u<f.width*.25f && v<f.height*.25f))continue;
        tracks.push_back({u,v,(a.right-a.left)*.25f,(a.bottom-a.top)*.25f,z,a.tone,a.measured});
    }
    return tracks;
}
thread_local float lastMatch{}; // distance of the track used by the last call
float associate(const Mark& m,std::vector<Prediction>& tracks,float observed,uint64_t& measured){
    lastMatch=0;
    const float x=(m.l+m.r)*.5f,y=(m.t+m.b)*.5f;
    float best=1.f;
    Prediction* match=nullptr;
    for(auto& p:tracks){
        if(p.used || p.tone!=m.tone)continue;
        const float h=std::max(2.f,p.height);
        const bool small=p.width<=3*h;
        float dx=(x-p.x)/(h*(small?1.f:.65f));
        // Floating combat text tends to rise, but can drift sideways.
        float dy=(y-p.y)/(h*(small && y<p.y?1.8f:.85f));
        float dw=(m.width()-p.width)/std::max(2.f,p.width*.32f);
        float dh=(m.height()-p.height)/std::max(2.f,h*.5f);
        float loss=dx*dx+dy*dy+dw*dw+dh*dh;
        if(loss<best){match=&p;best=loss;}
    }
    if(!match)return observed;
    match->used=true;
    lastMatch=match->z;
    if(!observed){
        measured=match->measured;
        return match->z;
    }
    // Suppress only small depth changes within an actor's own surface.
    // A resolved different target wins immediately, with no transition.
    if(std::abs(match->z-observed)<std::min(.23f,.024f*observed))
        return .5f*(match->z+observed);
    return observed;
}
// A plate can carry more than its text: a completion star, a guild or
// commander emblem, a merchant's or a quest icon. GW2 draws some of them
// with other shaders, in other passes. Wherever they came from, small art
// that touches a plate belongs to that plate, at its depth and its motion.
struct Plate:Box {
    unsigned lead{};
    int line{}; // height of its tallest text row, in blocks
};
std::vector<Plate> plates(const HudFrame& f) {
    std::vector<Plate> out;
    for(unsigned i=0;i<f.nativeLabels;++i) {
        const auto& a=f.labels[i];
        if(!a.contact.present() || a.unseen)continue;
        const Box b=Box{int(a.left/4),int(a.top/4),int((a.right+3)/4),int((a.bottom+3)/4)};
        const int line=a.kind==WorldCaption::Kind::Text ? b.height():0;
        auto known=std::find_if(out.begin(),out.end(),[&](const Plate& p){
            const auto& q=f.labels[p.lead];
            return q.contact.x==a.contact.x && q.contact.y==a.contact.y && q.metres==a.metres;
        });
        if(known==out.end())out.push_back({b,i,line});
        else {known->extend(b);known->line=std::max(known->line,line);}
    }
    return out;
}
// How far a mark is from a plate in units of its text height, or a large
// number when its place does not make sense for an emblem.
float reach(const Box& m,const Plate& p) {
    const float h=float(std::max(3,p.line));
    const float dx=float(std::max({0,m.l-p.r,p.l-m.r})),dy=float(std::max({0,m.t-p.b,p.t-m.b}));
    // A control that covers a plate is not part of it.
    const int w=std::min(m.r,p.r)-std::max(m.l,p.l),v=std::min(m.b,p.b)-std::max(m.t,p.t);
    if(w>0 && v>0 && 3*w*v>m.area())return 1.e6f;
    const bool beside=m.t<p.b+1 && m.b>p.t-1;
    if(beside)return dx<=1.15f*h+1 ? dx/h:1.e6f;
    // Above, icons are centred over the name. Below, only right under it.
    const float centre=std::abs(.5f*(m.l+m.r)-.5f*(p.l+p.r));
    if(dx>0 || centre>std::max(.30f*p.width(),1.2f*h))return 1.e6f;
    return m.b<=p.t ? (dy<=1.9f*h ? .2f+dy/h:1.e6f) : (dy<=.6f*h ? .3f+dy/h:1.e6f);
}
template<class Occupied>
bool component(int x,int y,const Grid& g,std::vector<uint8_t>& seen,int most,Occupied&& occupied,Box& out) {
    // Walk all of it, even when it is far too large. A remainder must not
    // look like a smaller piece of its own.
#ifdef GW2VR_TEST_HUD_SCAN
    static thread_local std::vector<hud::FloodSpan> stack;
    out={x,y,x+1,y+1};
    hud::flood(x,y,g.w,g.h,stack,
        [&](int i,int j){return !seen[size_t(j)*g.w+i] && occupied(i,j);},
        [&](int l,int r,int j){
            std::fill_n(seen.data()+size_t(j)*g.w+l,r-l,uint8_t(1));
            out.extend({l,j,r,j+1});
        });
#else
    static thread_local std::vector<std::pair<short,short>> stack;
    stack.assign(1,{short(x),short(y)});
    seen[size_t(y)*g.w+x]=1;
    out={x,y,x+1,y+1};
    while(!stack.empty()) {
        const auto [i,j]=stack.back();
        stack.pop_back();
        out.extend({i,j,i+1,j+1});
        for(int v=j-1;v<=j+1;++v)for(int u=i-1;u<=i+1;++u) {
            if(u<0 || v<0 || u>=g.w || v>=g.h || seen[size_t(v)*g.w+u] || !occupied(u,v))continue;
            seen[size_t(v)*g.w+u]=1;
            stack.push_back({short(u),short(v)});
        }
    }
#endif
    return out.width()<=most && out.height()<=most;
}
void emblems(HudFrame& f,const Grid& g,const Cell* mask) {
    const auto list=plates(f);
    if(list.empty())return;
    std::vector<uint8_t> seen(size_t(g.w)*g.h);
    const auto attach=[&](const Box& m,const Plate& p,bool isolated) {
        if(f.labels.size()>=192)return false;
        WorldCaption a=f.labels[p.lead];
        a.left=unsigned(4*m.l);a.top=unsigned(4*m.t);
        a.right=std::min(f.width,unsigned(4*m.r));a.bottom=std::min(f.height,unsigned(4*m.b));
        a.kind=WorldCaption::Kind::Art;a.region=0;a.isolated=isolated;a.ink={};a.glyphs=0;
        a.order=WorldCaption::unordered;
        // Ink of the name pass stood the same test as its name. Other art
        // may be drawn over everything, and so is ink far from any name.
        if(!isolated || reach(m,p)>1.e5f)a.band=-1;
        f.labels.push_back(a);
        return true;
    };
    const auto nearest=[&](const Box& m,bool any) {
        const Plate* best=nullptr;
        float least=1.e5f;
        for(const auto& p:list) {
            float d=reach(m,p);
            if(any && d>1.e5f)d=100+std::hypot(.5f*(m.l+m.r-p.l-p.r),.5f*(m.t+m.b-p.t-p.b));
            // In a stack the closer character wears the emblem in between.
            if(d<least-.05f || (d<least+.05f && best && f.labels[p.lead].metres<f.labels[best->lead].metres)){least=d;best=&p;}
        }
        return best;
    };
    // Ink inside the isolated pass that no recognised draw claimed. It is
    // on no other plane, so it needs an owner or it would vanish.
    if(mask) {
        std::vector<uint8_t> claimed(size_t(g.w)*g.h);
        for(const auto& a:f.labels)if(a.isolated && !a.unseen)
            for(unsigned y=a.top/4;y<(a.bottom+3)/4;++y)
                std::fill(claimed.begin()+size_t(y)*g.w+a.left/4,claimed.begin()+size_t(y)*g.w+(a.right+3)/4,uint8_t(1));
        const auto loose=[&](int x,int y){return (mask[size_t(y)*g.pitch+x]&0xffff)!=0 && !claimed[size_t(y)*g.w+x];};
        const int most=std::max(24,g.h/5);
        for(int y=0;y<g.h;++y)for(int x=0;x<g.w;++x) {
#ifdef GW2VR_TEST_HUD_SCAN
            x=g.index.next(x,y,&hud::Cells::Candidates::loose);
            if(x==g.w)break;
#endif
            if(seen[size_t(y)*g.w+x] || !loose(x,y))continue;
            Box m{};
            component(x,y,g,seen,most,loose,m);
            ++f.tally.loose;
            const auto* p=nearest(m,true);
            if(p && !attach(m,*p,true))return;
        }
        std::fill(seen.begin(),seen.end(),uint8_t(0));
    }
    // Ordinary interface ink, but small and leaning on a plate.
    const auto painted=[&](int x,int y) {
        const auto a=g(x,y);
        return coverage(a)>=1 && coverage(a)<=16 && !(a&window) && !g.reserved(x,y);
    };
    for(const auto& p:list) {
        const int h=std::max(3,p.line),most=std::clamp(16*h/5+2,10,std::max(12,g.h/12));
        const Box around{std::max(0,p.l-2*h-1),std::max(0,p.t-2*h-1),std::min(g.w,p.r+2*h+1),std::min(g.h,p.b+h)};
        for(int y=around.t;y<around.b;++y)for(int x=around.l;x<around.r;++x) {
            if(seen[size_t(y)*g.w+x] || !painted(x,y))continue;
            Box m{};
            if(!component(x,y,g,seen,most,painted,m) || m.width()<2 || m.height()<2 || fixed(m,g) ||
               f.skills.covers(4*m.cx(),4*(m.b-1)))continue;
            const auto* owner=nearest(m,false);
            if(!owner)continue;
            // Include the faint rim, unless something else is right there.
            const Box rim=m.grow(1,g);
            bool clear=true;
            for(int v=rim.t;v<rim.b && clear;++v)for(int u=rim.l;u<rim.r;++u)
                if((g(u,v)&window) || coverage(g(u,v))>16 || g.reserved(u,v)){clear=false;break;}
            const Box& area=clear?rim:m;
            if(!attach(area,*owner,false))return;
            for(int v=area.t;v<area.b;++v)
                std::fill_n(f.coverage.data()+size_t(v)*g.w+area.l,area.width(),uint8_t(0x80));
        }
    }
}
// Speech bubbles, interaction prompts and similar things float over the
// world without a range of their own. They have a background, a picture, a
// key and several words. Move all of it together, or none of it. Taking
// only the words leaves an empty bubble behind, and one distance per word
// tears a prompt apart.
struct Cards {
    std::vector<int> id;          // cell to part, or -1
    struct Part:Box {int cells{},placed{};bool solid{};};
    std::vector<Part> parts;
    std::vector<uint8_t> words;   // cells under the native text of this frame
    bool panes{};                 // windows have pixels of their own
    // A window keeps a card where it is, unless its pixels are on another
    // sheet. The same mark also means a control under text painted later. A
    // bubble whose words are native text has it there, and is still whole.
    bool shut(const Grid& g,int x,int y) const {
        const auto a=g(x,y);
        return coverage(a)>16 || ((a&window) && !panes && !words[size_t(y)*g.w+x]);
    }
    Cards(const HudFrame& f,const Grid& g):id(size_t(g.w)*g.h,-1),words(size_t(g.w)*g.h),panes(f.separateWindows) {
        for(unsigned i=0;i<f.nativeLabels;++i) {
            const auto& a=f.labels[i];
            if(a.unseen || a.kind!=WorldCaption::Kind::Text)continue;
            for(unsigned y=a.top/4;y<(a.bottom+3)/4;++y)
                std::fill(words.begin()+size_t(y)*g.w+a.left/4,words.begin()+size_t(y)*g.w+(a.right+3)/4,uint8_t(1));
        }
        const auto painted=[&](int x,int y) {
            const auto a=g(x,y);
            return coverage(a)>=2 && coverage(a)<=16 && (!(a&window) || (!panes && words[size_t(y)*g.w+x]));
        };
#ifdef GW2VR_TEST_HUD_SCAN
        std::vector<hud::FloodSpan> stack;
#else
        std::vector<std::pair<short,short>> stack;
#endif
        for(int y=0;y<g.h;++y)for(int x=0;x<g.w;++x) {
#ifdef GW2VR_TEST_HUD_SCAN
            x=g.index.next(x,y,&hud::Cells::Candidates::card);
            if(x==g.w)break;
#endif
            if(id[size_t(y)*g.w+x]>=0 || !painted(x,y))continue;
            const int n=int(parts.size());
            Part p;static_cast<Box&>(p)={x,y,x+1,y+1};
#ifdef GW2VR_TEST_HUD_SCAN
            hud::flood(x,y,g.w,g.h,stack,
                [&](int i,int j){return id[size_t(j)*g.w+i]<0 && painted(i,j);},
                [&](int l,int r,int j){
                    std::fill_n(id.data()+size_t(j)*g.w+l,r-l,n);
                    p.cells+=r-l;
                    for(int i=l;i<r;++i)p.placed+=g.reserved(i,j);
                    p.extend({l,j,r,j+1});
                });
#else
            stack.assign(1,{short(x),short(y)});
            id[size_t(y)*g.w+x]=n;
            while(!stack.empty()) {
                const auto [i,j]=stack.back();
                stack.pop_back();
                ++p.cells;
                p.placed+=g.reserved(i,j);
                p.extend({i,j,i+1,j+1});
                for(int v=std::max(0,j-1);v<=std::min(g.h-1,j+1);++v)for(int u=std::max(0,i-1);u<=std::min(g.w-1,i+1);++u) {
                    if(id[size_t(v)*g.w+u]>=0 || !painted(u,v))continue;
                    id[size_t(v)*g.w+u]=n;
                    stack.push_back({short(u),short(v)});
                }
            }
#endif
            p.solid=p.cells*2>=p.area();
            parts.push_back(p);
            if(parts.size()>6000)return;
        }
    }
};
struct Card {
    Box box{};
    float z{};
    uint64_t measured{};
    const Plate* owner{};
};
int distanceX(const Box& a,const Box& b){return std::max({0,a.l-b.r,b.l-a.r});}
int distanceY(const Box& a,const Box& b){return std::max({0,a.t-b.b,b.t-a.b});}
// The nearest solid thing around the edge. Used only when nobody stands
// below, so that a prompt never sits behind the object it belongs to.
float backing(const Box& b,const Grid& g) {
    std::vector<float> found;
    const Box around=b.grow(2,g);
    const auto take=[&](int x,int y){if(const float z=depth(g(x,y)))found.push_back(z);};
    for(int x=around.l;x<around.r;x+=2){take(x,around.t);take(x,around.b-1);}
    for(int y=around.t;y<around.b;y+=2){take(around.l,y);take(around.r-1,y);}
    if(found.size()<6)return 0;
    const auto at=found.begin()+found.size()/5;
    std::nth_element(found.begin(),at,found.end());
    return std::clamp(*at,1.5f,30.f);
}
void floatingCards(HudFrame& f,const Grid& g,std::vector<Mark>& marks,std::vector<Prediction>& tracks) {
    const Cards map(f,g);
    if(map.parts.size()>6000)return;
    const int wide=g.w*32/100,tall=g.h*32/100;
    // Text that is part of a larger panel stays with that panel.
    struct Unit:Box {bool solid{};};
    std::vector<Unit> units;
    const auto unit=[&](const Box& b,bool solid){Unit u;static_cast<Box&>(u)=b;u.solid=solid;units.push_back(u);};
    const auto list=plates(f);
    std::vector<uint8_t> taken(map.parts.size());
    for(size_t i=0;i<map.parts.size();++i) {
        const auto& p=map.parts[i];
        // Not what is on its way already, such as an emblem or a number.
        if(p.solid && 2*p.placed<p.cells && p.width()>=10 && p.height()>=5 && p.width()<=wide && p.height()<=tall) {
            unit(p,true);taken[i]=1;
        }
    }
    for(auto& m:marks) {
        // Which part carries most of this text?
        const Cards::Part* host=nullptr;
        bool card=false;
        for(int y=m.t;y<m.b && !host;++y)for(int x=m.l;x<m.r;++x) {
            const int n=map.id[size_t(y)*g.w+x];
            if(n<0)continue;
            const auto& p=map.parts[n];
            if(p.solid && p.width()>=m.width()+2 && p.height()>=m.height()+2) {host=&p;card=taken[n]!=0;break;}
        }
        if(!host)unit(m,false);
        else if(!card)m.ink=0; // on a fixed or very large panel
    }
    // Join a key, its picture and the words next to it.
    for(size_t i=0;i<units.size();++i)for(size_t j=0;j<i;) {
        auto& a=units[i];
        auto& b=units[j];
        if(!b.area()){++j;continue;}
        const int h=std::max(3,std::min({a.height(),b.height(),g.h/30}));
        const int overlapY=std::min(a.b,b.b)-std::max(a.t,b.t),overlapX=std::min(a.r,b.r)-std::max(a.l,b.l);
        const bool row=2*overlapY>=std::min(a.height(),b.height()) && distanceX(a,b)<=std::max(3,3*h/2);
        const bool column=4*overlapX>=std::min(a.width(),b.width()) && distanceY(a,b)<=std::max(1,h/2);
        Box all=a;all.extend(b);
        if((row || column || a.hits(b)) && all.width()<=wide && all.height()<=tall){static_cast<Box&>(a)=all;a.solid|=b.solid;b={};j=0;}
        else ++j;
    }
    // The tail of a bubble, a corner of its border or a small picture can
    // stand apart from the background. None of it may stay behind.
    for(size_t i=0;i<map.parts.size();++i) {
        const auto& p=map.parts[i];
        if(taken[i] || 2*p.placed>=p.cells)continue;
        for(auto& u:units) {
            if(!u.area() || !u.solid || p.width()>u.width() || p.height()>u.height() ||
               distanceX(u,p)>2 || distanceY(u,p)>2)continue;
            u.extend(p);break;
        }
    }
    std::vector<Card> cards;
    for(const auto& raw:units) {
        if(!raw.area() || fixed(raw,g) || f.skills.covers(4*raw.cx(),4*(raw.b-1)))continue;
        // Include the soft edge. Give the whole thing up when a control
        // or a window reaches into it, a hole would be worse.
        Box box=raw;
        bool clear=true;
        for(int grow=2;grow>=0;--grow) {
            box=raw.grow(grow,g);
            clear=true;
            for(int y=box.t;y<box.b && clear;++y)for(int x=box.l;x<box.r;++x)
                // A part that already has a place in the world, such as an
                // emblem, a number or a word, cannot hold a bubble back.
                if(map.shut(g,x,y) || (g.reserved(x,y) && !raw.solid)){clear=false;break;}
            if(clear)break;
        }
        if(!clear)continue;
        Card c;c.box=box;c.measured=f.time;
        // A bubble hangs over the name of the character who speaks.
        int best=std::max(10,g.h/14);
        for(const auto& p:list) {
            const int centre=(p.l+p.r)/2,below=p.t-raw.b;
            if(centre<raw.l-2 || centre>raw.r+2)continue;
            if(raw.solid && p.l>=raw.l && p.r<=raw.r && p.t>=raw.t && p.b<=raw.b) {
                // Native text inside. Its own words were painted over the
                // background, a name behind it was painted before.
                const auto& a=f.labels[p.lead];
                if(!a.isolated || (!map.panes && (g(centre,(p.t+p.b)/2)&window))){c.owner=&p;break;}
            }
            // The lower edge and the tail of a bubble may lie over the name.
            const int gap=below<0 ? -2*below:below;
            if(below<(raw.solid?-std::max(3,raw.height()/3):-3) || gap>=best)continue;
            best=gap;c.owner=&p;
        }
        if(c.owner)c.z=f.labels[c.owner->lead].metres;
        else {
            Mark foot;static_cast<Box&>(foot)=raw;
            foot.t=std::max(raw.t,raw.b-std::max(4,std::min(raw.height(),g.h/24)));
            foot.tone=cardTone;
            Mark whole=foot;whole.t=raw.t;
            const float seen=anchor(foot,g);
            c.z=associate(whole,tracks,seen,c.measured);
            // Ease towards a new reading. A prompt that hops between the
            // object and the wall behind it is worse than either.
            if(seen && c.z && lastMatch>0)c.z=1.f/(1.f/lastMatch+.18f*(1.f/seen-1.f/lastMatch));
            if(!c.z && raw.solid){c.z=backing(raw,g);c.measured=f.time;}
        }
        if(c.z)cards.push_back(c);
    }
    for(const auto& c:cards) {
        if(f.labels.size()>=192)return;
        WorldCaption q;
        if(c.owner)q=f.labels[c.owner->lead];
        q.left=unsigned(4*c.box.l);q.top=unsigned(4*c.box.t);
        q.right=std::min(f.width,unsigned(4*c.box.r));q.bottom=std::min(f.height,unsigned(4*c.box.b));
        q.metres=c.z;q.tone=cardTone;q.measured=c.measured;
        q.kind=WorldCaption::Kind::Art;q.region=0;q.isolated=false;q.ink={};q.glyphs=0;
        q.order=WorldCaption::unordered;q.band=-1;
        f.labels.push_back(q);
        for(int y=c.box.t;y<c.box.b;++y)
            std::fill_n(f.coverage.data()+size_t(y)*g.w+c.box.l,c.box.width(),uint8_t(0x80));
    }
}
// Reconstruct a combat event before running the general stroke detector.
// GW2 animates several quads from a single origin. The position belongs
// to this frame only and is never treated as a persistent target ID.
struct CombatMark {
    WorldCaption art{};
    Box digits{};
    float z{};
    uint64_t measured{};
    unsigned group{};
    bool blocked{};
};
Box cellsFor(const WorldCaption& q) {
    return {int(q.left/4),int(q.top/4),int((q.right+3)/4),int((q.bottom+3)/4)};
}
bool sameOrigin(const WorldCaption& a,const WorldCaption& b) {
    return std::abs(a.contact.x-b.contact.x)<.05f && std::abs(a.contact.y-b.contact.y)<.05f;
}
void enclose(WorldCaption& a,const WorldCaption& b){
    a.left=std::min(a.left,b.left);a.right=std::max(a.right,b.right);
    a.top=std::min(a.top,b.top);a.bottom=std::max(a.bottom,b.bottom);
}
// Numbers have no depth constant. Prefer a nearby character surface,
// with its plate's precise range when both measurements agree. A nearby
// bar can also support a number with no mask behind it.
float combatRange(const Mark& m,const HudFrame& f,const Grid& g) {
    const float surface=anchor(m,g);
    float nearest=1,z=0;
    const float x=2.f*(m.l+m.r),y=2.f*(m.t+m.b);
    const float rx=std::max(m.height()*3.2f,f.height*.026f);
    const float ry=std::max(m.height()*4.f,f.height*.055f);
    for(unsigned i=0;i<f.nativeLabels;++i){
        const auto& p=f.labels[i];
        if(!p.isolated || p.unseen || !p.contact.present())continue;
        if(surface && std::abs(p.metres-surface)>std::max(1.f,.08f*surface))continue;
        const float u=(x-p.contact.x)/rx,v=(y-p.contact.y)/ry;
        const float score=u*u+v*v-(p.kind==WorldCaption::Kind::Fill?.24f:0.f);
        if(score<nearest){nearest=score;z=p.metres;}
    }
    return z ? z:surface;
}

void combatText(HudFrame& f,const Grid& g,const std::vector<WorldCaption>& quads,
                std::vector<Prediction>& tracks) {
    using Kind=WorldCaption::Kind;
    std::vector<CombatMark> numbers;
    const WorldCaption* accent=nullptr;
    for(const auto& q:quads){
        if(q.left>=q.right || q.top>=q.bottom || q.right>f.width || q.bottom>f.height ||
           !q.contact.present() || q.isolated)continue;
        if(q.kind==Kind::Accent){accent=&q;continue;}
        if(q.kind!=Kind::Digit)continue;
        const Box b=cellsFor(q);
        if(!numbers.empty() && sameOrigin(numbers.back().art,q)){
            auto& a=numbers.back();
            a.digits.extend(b);enclose(a.art,q);++a.art.glyphs;
        } else {
            CombatMark a{q,b};
            a.art.kind=Kind::Number;a.art.glyphs=1;
            a.group=unsigned(numbers.size());
            if(accent && sameOrigin(*accent,q))enclose(a.art,*accent);
            numbers.push_back(a);
        }
        accent=nullptr;
    }
    // Overlapping native damage is already composited. Keep each event's
    // exact bounds, but use one projection for the intersecting ink. A
    // second depth at this seam would slice the original digits in two.
    for(size_t i=0;i<numbers.size();++i){
        auto& a=numbers[i];
        const auto area=cellsFor(a.art);
        int ink=0,core=0;
        a.blocked=fixed(a.digits,g) || area.width()>g.w/3 ||
            f.skills.covers(4*a.digits.cx(),4*(a.digits.b-1));
        for(int y=area.t;y<area.b;++y)for(int x=area.l;x<area.r;++x){
            const Cell cell=g(x,y);
            if(((cell&window) && !f.separateWindows) || coverage(cell)>16 || g.detached(x,y))a.blocked=true;
            if(x>=a.digits.l && x<a.digits.r && y>=a.digits.t && y<a.digits.b){
                ink+=coverage(cell);core+=pigment(cell);
            }
            // Even an unsupported number must stay whole on the HUD.
            f.coverage[size_t(y)*g.w+x]|=0x20;
        }
        // A verified sprite can lose its bright core as it fades.
        // Keep the remaining ink together with its group. A fully
        // transparent member must not veto a different visible hit.
        if(!ink)continue;
        if(!a.blocked && (core || ink>=4)){
            const Mark m{a.digits,7,core};
            a.measured=f.time;
            a.z=associate(m,tracks,combatRange(m,f,g),a.measured);
        }
        for(size_t j=0;j<i;++j){
            const auto& b=numbers[j];
            if(a.group==b.group || !area.hits(cellsFor(b.art)))continue;
            const unsigned prior=a.group;
            for(size_t k=0;k<=i;++k)if(numbers[k].group==prior)numbers[k].group=b.group;
        }
    }
    for(size_t i=0;i<numbers.size();++i){
        if(numbers[i].group!=i)continue;
        const CombatMark* lead=nullptr;
        unsigned count=0;
        bool blocked=false;
        for(const auto& a:numbers)if(a.group==i){
            ++count;blocked|=a.blocked;
            if(a.z && (!lead || a.digits.area()>lead->digits.area()))lead=&a;
        }
        if(!lead || blocked || count+f.labels.size()>192)continue;
        auto contact=lead->art.contact;
        contact.x=2.f*(lead->digits.l+lead->digits.r);
        contact.y=2.f*(lead->digits.t+lead->digits.b);
        for(const auto& a:numbers)if(a.group==i){
            auto& q=f.labels.emplace_back(a.art);
            q.contact=contact;q.metres=lead->z;q.measured=lead->measured;q.tone=7;
            const auto box=cellsFor(q);
            for(int y=box.t;y<box.b;++y)for(int x=box.l;x<box.r;++x){
                auto& own=f.coverage[size_t(y)*g.w+x];
                own=uint8_t(0x80|(own&0x40));
            }
        }
    }
}
// Broad differences are normally a loading screen or an unrelated
// backbuffer. Windows and the ordinary HUD have independent ownership.
// A confirmation is recognizable from how the background was multiplied
// across the view, with a distinct foreground inside it. No dialog name,
// font, colour scheme or exact button location is part of this decision.
bool broadInterface(HudFrame& f,const Grid& g,const Cell* stats) {
    if(!f.tileStats || !stats)return false;
    unsigned hist[64]{},base=0,late=0;
    const unsigned total=g.w*g.h;
    for(int y=0;y<g.h;++y) {
        const auto* row=stats+size_t(y)*g.pitch;
        for(int x=0;x<g.w;++x) {
            const auto word=row[x];
            const auto n=(word>>16)&31;
            if(n<=16)base+=n;
            late+=(word>>21)&31;
            ++hist[word>>26];
        }
    }
    // An inventory and the HUD underneath it can exceed the combined
    // threshold without either pass covering the scene.
    if(f.separateWindows && base*100ull<=total*16ull*57 && late &&
       late*100ull<=total*16ull*85)return true;
    unsigned best=0,peak=0;
    for(unsigned i=1;i<64;i++)if(i&31u) {
        const unsigned n=hist[i]+((i&31u)>1?hist[i-1]:0)+((i&31u)<31?hist[i+1]:0);
        if(n>best){best=n;peak=i;}
    }
    if(best*5<total || ((peak&32) && base*100ull>total*16ull*57))return false;
    unsigned quarters[4]{},inside=0;
    for(int y=0;y<g.h;++y) {
        const auto* row=stats+size_t(y)*g.pitch;
        for(int x=0;x<g.w;++x) {
            const unsigned word=row[x],code=word>>26;
            if(code && std::abs(int(code)-int(peak))<=1) {
                ++quarters[(x>=g.w/2)+2*(y>=g.h/2)];
            } else if(x>=g.w/6 && x<g.w-g.w/6 && y>=g.h/6 && y<g.h-g.h/6) {
                const auto n=(word>>((peak&32)?21:16))&31;
                if(n>=12 && n<=16 && !code)++inside;
            }
        }
    }
    // A uniform fade without a dialog has no contrasting interior.
    if(inside<std::max(8u,total/800))return false;
    for(auto n:quarters)if(n<total/80)return false;
    f.modal=true;
    f.windowModal=(peak&32u)!=0;
    // A confirmed modal supersedes any popup recorded underneath it.
    f.relief.clear();
    if(const auto a=hud::modalBounds(stats,g.pitch,f.width,f.height,peak)){
        const bool upper=f.windowModal;
        if(f.relief.modal(a.l,a.t,a.r,a.b,upper) && !upper)
            f.recordFront({a.l,a.t,a.r,a.b},stats,g.pitch);
    }
    return true;
}
} // namespace

#ifdef GW2VR_TEST_HUD_SCAN
bool hud::accelerated(HudFrame& f,const uint32_t* cells,unsigned pitch,const HudFrame* previous,
                      const std::vector<WorldCaption>& quads,const uint32_t* nameMask) {
    return separateSnapshot(f,cells,pitch,previous,quads,nameMask,lab::nameCover.load()==lab::eyeAllSubmitted);
}
bool hud::separateSnapshot(HudFrame& f,const uint32_t* cells,unsigned pitch,const HudFrame* previous,
                           const std::vector<WorldCaption>& quads,const uint32_t* nameMask,bool restore) {
#else
bool HudLabels::separate(HudFrame& f,const uint32_t* cells,unsigned pitch,const HudFrame* previous,
                         const std::vector<WorldCaption>& quads,const uint32_t* nameMask) {
#endif
    f.labels.clear();f.nativeLabels=0;f.tally={};f.coverage.clear();f.skills={};f.lowerWindow=f.modal=false;
    f.windowModal=false;
    f.front={};
    f.relief.clear();
    if(!cells || !f.width || !f.height || f.extraRows>f.height || f.width>8192 || f.height>8192 || pitch<(f.width+3)/4)return false;
    const int w=int((f.width+3)/4),h=int((f.height+3)/4);
    if(w<16 || h<16)return false;
    unsigned changed=0;
    f.sparse=f.tileStats && nameMask;
    if(f.sparse){f.artwork={};f.windows={};}
    f.compassTiles=f.darkTiles=0;
    f.window={f.width,f.height,0,0};
    f.coverage.resize(size_t(w)*h);
#ifdef GW2VR_TEST_HUD_SCAN
    hud::Cells index;
    changed=index.scan(f,cells,pitch,nameMask);
    const Grid g{cells,pitch,w,h,f.coverage.data(),index};
#else
    const Grid g{cells,pitch,w,h,f.coverage.data()};
    for(int y=0;y<g.h;y++)for(int x=0;x<g.w;x++){
        auto cell=g(x,y);
        const auto n=coverage(cell);
        const bool map=n>16;
        if(f.sparse) {
            const unsigned occupancy=nameMask[size_t(y)*pitch+x];
            if(map || ((occupancy>>16)&31))f.artwork.mark(x,y);
            if((occupancy>>21)&31)f.windows.mark(x,y);
        }
        f.compassTiles+=map;f.darkTiles+=n==18;
        changed+=std::min(n,16);
        if((cell&window) && f.extraRows && unsigned(y*4+4)>f.height-f.extraRows){
            f.lowerWindow=true;
            f.window.l=std::min(f.window.l,unsigned(x*4));
            f.window.r=std::max(f.window.r,std::min(f.width,unsigned(x*4+4)));
            f.window.t=std::min(f.window.t,std::max(f.height-f.extraRows,unsigned(y*4)));
            f.window.b=std::max(f.window.b,std::min(f.height,unsigned(y*4+4)));
        }
        f.coverage[size_t(y)*g.w+x]=uint8_t(std::min(n,16)|((map || (cell&window))?0x40:0));
    }
#endif
    if(changed>uint64_t(f.width)*f.height*57/100 && !broadInterface(f,g,nameMask))return false;
    if(!changed && !f.namePass && quads.empty())return true;
    if(f.modal) {
        // A screen-filling scrim cannot tell us the skill bar boundaries.
        // Keep the previous split, but never its pixels or world contacts.
        f.skills=previous && previous->generation==f.generation && previous->width==f.width &&
            previous->height==f.height && previous->skills.line ? previous->skills :
            SkillArea::fallback(f.width,f.height);
    } else f.skills=skillArea(f,g);
    // Depth's flat text setting leaves names and hits at their original
    // pixels. Stop before a single glyph can cut a hole in the desk.
    if(f.flatText)return !f.namePass;
    auto detach=[&](const Box& box) {
        for(int y=box.t;y<box.b;y++)
            std::fill_n(f.coverage.data()+y*g.w+box.l,box.width(),uint8_t(0x80));
    };
#ifndef GW2VR_TEST_HUD_SCAN
    const bool restore=lab::nameCover.load()==lab::eyeAllSubmitted;
#endif
    unsigned unseen=0;
    for(const auto& q:quads){
        if(q.left>=q.right || q.top>=q.bottom || q.right>f.width || q.bottom>f.height ||
           !(q.metres>.25f && q.metres<10000))continue;
        const Box box{int(q.left/4),int(q.top/4),int((q.right+3)/4),int((q.bottom+3)/4)};
        const bool name=q.isolated && q.kind==WorldCaption::Kind::Text;
        const unsigned ink=q.isolated ? printed(q,nameMask,pitch):0;
        if(q.isolated ? ink<4:!visible(box,g)){
            f.tally.hidden+=name;
            if(!name || !restore || !f.individual(q))continue;
            f.labels.push_back(q);
            f.labels.back().unseen=true;
            ++unseen;
            if(++f.nativeLabels==192)break;
            continue;
        }
        f.tally.covered+=name && sparse(q,nameMask,pitch);
        // A depth-rejected quad can have the very same footprint as a
        // closer name. The pass has only one set of pixels there. Never
        // let a farther submission pull them away from a visible bar.
        if(name){
            auto found=std::find_if(f.labels.begin(),f.labels.end(),[&](const WorldCaption& a){
                return a.isolated && !a.unseen && a.kind==q.kind && a.left==q.left && a.top==q.top &&
                       a.right==q.right && a.bottom==q.bottom;
            });
            if(found!=f.labels.end()){
                ++f.tally.duplicates;
                if(q.metres<=found->metres)*found=q;
                continue;
            }
        }
        f.labels.push_back(q);
        // A separate sheet never steals a real control beneath the name.
        if(!q.isolated)detach(box);
        if(++f.nativeLabels==192)break;
    }
    // Names behind a hill must not take the room of numbers and icons. The
    // farthest go first, and all of those before any visible one.
    while(unseen && f.nativeLabels>128) {
        auto most=f.labels.end();
        for(auto a=f.labels.begin();a!=f.labels.end();++a)
            if(a->unseen && (most==f.labels.end() || a->metres>most->metres))most=a;
        f.labels.erase(most);
        --unseen;--f.nativeLabels;
    }
    HudTrack::stabilize(f,previous);
    if(f.nativeLabels==192 || f.modal)return true;
    auto tracks=history(previous,f);
    combatText(f,g,quads,tracks);
    emblems(f,g,f.namePass?nameMask:nullptr);
    if(f.labels.size()>=192)return true;
    std::vector<Mark> marks;
    for(const auto& b:words(g)){
        Mark m{};
        if(strokes(b,g,m))marks.push_back(m);
    }
    // Merge touching strokes before assigning depth. If two overlapping
    // labels cannot be separated cleanly, leave the combined ink intact.
    for(size_t i=0;i<marks.size();++i){
        auto& a=marks[i];
        for(size_t j=0;j<i;){
            auto& b=marks[j];
            if(!b.ink || !a.hits(b)){++j;continue;}
            if(b.ink>a.ink)a.tone=b.tone;
            a.ink+=b.ink;
            a.extend(b);b.ink=0;j=0;
        }
    }
    if(f.namePass) {
        // Names arrive in their own pass here. What is left are things
        // that must stay in one piece.
        marks.erase(std::remove_if(marks.begin(),marks.end(),[](const Mark& m){return !m.ink;}),marks.end());
        floatingCards(f,g,marks,tracks);
        return true;
    }
    std::vector<Mark> pieces;
    pieces.reserve(marks.size());
    for(const auto& m:marks)if(m.ink)splitRow(m,g,pieces);
    for(const auto& m:pieces){
        if(m.width()>g.w/3 || m.height()>std::max(14,g.h/12) || fixed(m,g))continue;
        if(f.skills.covers(4*m.cx(),4*(m.b-1)))continue;
        auto measured=f.time;
        const float z=associate(m,tracks,anchor(m,g),measured);
        if(!z)continue;
        f.labels.push_back({unsigned(m.l*4),unsigned(m.t*4),std::min(f.width,unsigned(m.r*4)),
                            std::min(f.height,unsigned(m.b*4)),z,m.tone,measured});
        detach(m);
        if(f.labels.size()>=192)break;
    }
    return true;
}
} // namespace vr
