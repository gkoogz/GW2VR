#pragma once
#include "View.h"
#include "HudTiles.h"
#include "HudRelief.h"
#include "HudDetail.h"
#include "good_render.h"
#include <atomic>
#include <memory>
#include <algorithm>
#include <vector>

struct ID3D11Texture2D;
namespace vr {
namespace lab {
// Match coverEye.w in HudDraw.hlsl. Keep the existing laboratory
// comparisons independent from the choice used for ordinary play.
enum NameMask : unsigned {
    gameMask,          // original camera
    bothMasks,         // original camera intersected with the eye
    eyeAllSubmitted,   // lab only, includes entirely unprinted draws
    eyeVisibleWords    // each eye tests the artwork of already visible words
};
inline std::atomic<unsigned> nameCover{eyeVisibleWords};
}
// Every word owns one distance. A sky pixel behind the end of a name must
// never stretch individual letters across the scene. Rectangles are
// half-open, in native UI pixels, regardless of scene resolution.
struct WorldCaption {
    unsigned left{},top{},right{},bottom{};
    float metres{}; // axial distance along the source camera's forward axis
    int tone{};
    uint64_t measured{}; // Last direct depth evidence, never extended on prediction.
    // Texture coordinates always come from the current draw. Only the
    // projected contact moves as its placement is refined.
    struct Contact {
        float x{},y{},dx{},dy{};
        bool present() const noexcept {return y>0;}
    } contact{};
    uint64_t region{}; // Quantized UVs, not a name or an entity ID.
    bool isolated{}; // Owns ink from the name pass, not the controls.
    // Digit and Accent are transient inputs. Only a complete Number
    // with a matching group of glyphs can reach the stereo renderer.
    enum class Kind { Text, Art, Fill, Digit, Accent, Number } kind{};
    unsigned glyphs{};
    // A short-lived geometric measurement only. The range comparison
    // and label contact can be at different heights on the same body.
    struct Sight {
        // For height h, a candidate contact is point + h * slope.
        struct Sample {float point[3]{},slope[3]{};} last{},mean{};
        struct Scatter {
            float pp{},pb{},bb{};
            void add(float p,float b) noexcept {pp+=p*p;pb+=p*b;bb+=b*b;}
            void combine(const Scatter& prior,float a,float b) noexcept {
                pp=a*prior.pp+b*pp;pb=a*prior.pb+b*pb;bb=a*prior.bb+b*bb;
            }
            float residual(float h) const noexcept {
                return std::max(0.f,pp+h*(2*pb+h*bb));
            }
        } total{},vertical{},step{};
        float weight=1,goal{};
        float layer{};   // stable stacking order, in metres
        float trail[2]{}; // pixels it moves between this frame's camera and the last
        float unrest{}; // pixels this name usually disagrees with the crowd
        float below{}; // original pivot relative to the leading text row
        // The presentation offset eases a revised height estimate.
        // It never enters association or the next measurement.
        float anchor[3]{},drift[3]{};
        uint64_t time{};
    } sight{};
    // Aligned source for this visible text run in the same frame.
    struct Lettering {
        uint16_t x{},y{};
        float opacity{};
    } ink{};
    static constexpr unsigned unordered=~0u;
    unsigned order{unordered}; // place among the game's own draws of this frame
    // GW2 shows a label where the scene is at least this much nearer than the
    // label, or farther. Negative when it draws the label without that test.
    float band=-1;
    bool unseen{}; // none of its ink reached the game's picture
    uint8_t edges{};  // reaches past the left 1, top 2, right 4 or bottom 8 border
    // Native artwork is cropped on integer pixel boundaries. These offsets
    // belong to this piece of ink, independent of the group's 3D contact.
    float rasterX{},rasterY{};
    bool sameSpot(const WorldCaption& a) const noexcept {
        return contact.present() && contact.x==a.contact.x && contact.y==a.contact.y && metres==a.metres;
    }
};
struct SkillArea {
    unsigned left{},top{},right{},line{}; // full-width XP strip starts at line
    // The painted background is wider than the icons. Only its lower
    // rows extend towards the chat and compass.
    unsigned paintTop{},paintLeft{},paintRight{};
    unsigned start(unsigned y) const noexcept {return paintRight && y>=paintTop?paintLeft:left;}
    unsigned end(unsigned y) const noexcept {return paintRight && y>=paintTop?paintRight:right;}
    static SkillArea fallback(unsigned w,unsigned h) noexcept {
        const unsigned half=std::min(w*29/100,h*33/100);
        return {w/2-half,h*83/100,w/2+half,h*99/100};
    }
    bool covers(unsigned x,unsigned y) const noexcept {
        return line && (y>=line || (start(y)<=x && x<end(y) && y>=top));
    }
};
enum class HudPlane { None,Panel,Skills };
struct HudFrame {
    unsigned width{},height{};
    uint64_t time{},generation{},sequence{};
    // The readback and the two-device transfer can consume most of a
    // frame's lifetime. Give a decoded, complete layout time to reach
    // both eyes without ever refreshing the original capture timestamp.
    uint64_t decodedMs{};
    bool tileStats{},modal{},sparse{};
    bool windowModal{}; // the accepted full-screen dimmer belongs to the late window page
    HudTiles artwork,windows;
    // Sub-tick intervals for label fitting. The integer clock still
    // governs expiry, and sequence distinguishes frames within a tick.
    double capturedSeconds{};
    good_render::Camera camera{};
    // The pose came from this frame's draws, or was recovered from names
    // when the draw camera was unavailable.
    bool viewKnown{},registered{};
    // Fraction of a frame by which the game's text trails its picture,
    // measured from the names themselves, with the evidence for it.
    good_render::Camera drawn{};
    float textLag{},lagTop{},lagBase{};
    Lens lens{};
    std::vector<WorldCaption> labels;
    unsigned nativeLabels{}; // First entries have a validated per-draw range.
    SkillArea skills{};
    // Optional extra rows hold window pixels that overlap the lower HUD.
    // Both layers share one keyed transfer and one source camera.
    static constexpr unsigned pageSide=256;
    unsigned extraRows{},nameRows{},letterRows{},letterWidth{};
    bool lowerWindow{},namePass{},separateWindows{};
    bool flatText{}; // native names baked into this frame's primary page
    HudRelief relief{};
    HudDetail detail;
    bool raised() const noexcept {return relief.count || detail.active();}
    HudRelief::Profile profile() const noexcept {
        return relief.profile(width,height,extraRows,lowerWindow);
    }
    struct Area {unsigned l{},t{},r{},b{};} window{},compass{};
    Area windowArea() const noexcept {
        if(window.l<window.r && window.t<window.b && window.r<=width &&
           window.b<=height && window.t+extraRows>=height)return window;
        return {0,height-extraRows,width,height};
    }
    // A window can overlap the compass, a lower control or a primary
    // dialog. Preserve late evidence separately from 0x40 (also compass)
    // and 0x20 (combat marks). One bit per nearby 4x4 tile while raised.
    struct Front {
        Area cells{};
        std::vector<uint64_t> bits;
        // Keep the contact surface (including short seams) distinct
        // from exact, clipped action buttons. Only the latter can begin
        // the special press/retirement path for a native action.
        std::vector<Area> actions;
        std::vector<Area> buttons;
        bool onAction(unsigned x,unsigned y) const noexcept {
            for(const auto& a:actions)
                if(x>=a.l && x<a.r && y>=a.t && y<a.b)return true;
            return false;
        }
        bool present(unsigned x,unsigned y) const noexcept {
            x/=4;y/=4;
            if(bits.empty() || x<cells.l || x>=cells.r || y<cells.t || y>=cells.b)return false;
            const unsigned i=(y-cells.t)*(cells.r-cells.l)+x-cells.l;
            return i/64<bits.size() && ((bits[i/64]>>(i%64))&1)!=0;
        }
    } front;
    bool windowVote(uint32_t sample,unsigned row,bool tags) const noexcept {
        // Only the second plane limits changes to retained rows. A primary
        // tile straddling the cut cannot by itself identify a late pixel.
        if(!tags)return ((sample>>21)&31u)!=0;
        return row*4+extraRows>=height && ((sample>>30)&1u)!=0;
    }
    void recordFront(Area body,const uint32_t* stats,unsigned pitch,bool tags=false) {
        front={};
        if(!lowerWindow || !extraRows || extraRows>height || !stats || pitch<(width+3)/4)return;
        const auto w=windowArea();
        // The 1.25-cell shoulder can influence the next triangle too.
        const unsigned dx=(3*width+HudRelief::columns-1)/HudRelief::columns;
        const unsigned dy=(3*height+HudRelief::rows-1)/HudRelief::rows;
        const Area a{std::max(w.l,body.l>dx?body.l-dx:0u)/4,std::max(w.t,body.t>dy?body.t-dy:0u)/4,
                     (std::min(w.r,body.r+dx)+3)/4,(std::min(w.b,body.b+dy)+3)/4};
        if(a.l>=a.r || a.t>=a.b)return;
        const unsigned n=(a.r-a.l)*(a.b-a.t);
        for(unsigned y=a.t;y<a.b;++y)for(unsigned x=a.l;x<a.r;++x){
            const auto sample=stats[size_t(y)*pitch+x];
            if(!windowVote(sample,y,tags))continue;
            if(front.bits.empty()) {front.cells=a;front.bits.resize((n+63)/64);}
            const unsigned i=(y-a.t)*(a.r-a.l)+x-a.l;
            front.bits[i/64]|=uint64_t{1}<<(i%64);
        }
    }
    // Already routed to the HUD. Only the visible tip follows relief.
    float contactScale(float u,float v,const HudPlacement* placement=nullptr) const noexcept {
        const float parent=parentScale(u,v,placement);
        if(!detail.active())return parent;
        const float gain=placement?HudDetail::gain(*placement):1.f;
        // The detector clears covered desk controls before publishing the
        // immutable field. The front window and menu always take precedence.
        const float amount=std::max(detail.height(u,v,true),detail.height(u,v,false));
        return std::min(parent,1.f-gain*amount);
    }
    float parentScale(float u,float v,const HudPlacement* placement) const noexcept {
        const auto p=placement?profile().seated(*placement):profile();
        if(!p.active() || !(u>=0 && u<1 && v>=0 && v<1))return 1;
        bool base=false,late=false;
        for(float k:p.rise) {base|=k<0;late|=k>0;}
        const unsigned x=std::min(unsigned(u*width),width-1),y=std::min(unsigned(v*height),height-1);
        if(late) {
            // A dark button can contain small unchanged islands. Do not
            // pull an unrelated base hit up a shoulder, or bridge an open
            // hole to a different surface just because both are clickable.
            bool visible=front.bits.empty() || front.present(x,y) || front.onAction(x,y);
            if(!visible){
                for(unsigned i=0;i<HudRelief::limit && p.rise[i]!=0;++i){
                    const auto& a=p.box[i];
                    if(p.rise[i]<=0 || u<a[0] || u>=a[2] || v<a[1] || v>=a[3])continue;
                    visible=modal || (x>=8 && front.present(x-8,y) && front.present(x+8,y)) ||
                                      (y>=8 && front.present(x,y-8) && front.present(x,y+8));
                    break;
                }
            }
            if(visible){
                const float ratio=p.contact(u,v,width,height,windowArea(),1);
                if(!base || ratio<1)return ratio;
            } else if(!base)return 1;
        }
        if(front.present(x,y)) {
            const auto w=windowArea();
            if(x>=w.l && x<w.r && y>=w.t && y<w.b)return 1;
        }
        // Reconstruct the primary rectangle containing the hand. Only
        // non-isolated captions split its rows, even far to the left/right.
        Area a{0,0,width,height};
        if(labels.size()>192)return 1; // no exact retained-label subset
        for(const auto& c:labels){
            if(c.isolated || !(c.metres>.1f && c.metres<10000) || c.left>=c.right ||
               c.top>=c.bottom || c.right>width || c.bottom>height)continue;
            if(y<c.top)a.b=std::min(a.b,c.top);
            else if(y>=c.bottom)a.t=std::max(a.t,c.bottom);
            else {
                a.t=std::max(a.t,c.top);a.b=std::min(a.b,c.bottom);
                if(x<c.left)a.r=std::min(a.r,c.left);
                else if(x>=c.right)a.l=std::max(a.l,c.right);
                else return 1; // hole for a detached label
            }
        }
        return p.contact(u,v,width,height,a,-1);
    }
    bool individual(const WorldCaption& a) const noexcept {
        return namePass && a.isolated && a.kind==WorldCaption::Kind::Text &&
            a.ink.opacity>0 && a.ink.opacity<=1 &&
            a.ink.x+a.right<=letterWidth+a.left && a.ink.y+a.bottom<=letterRows+a.top;
    }
    unsigned compassTiles{},darkTiles{};
    unsigned rows() const noexcept {return height+extraRows+nameRows+letterRows;}
    // For the log. Covered is an estimate from how much of a text's
    // rectangle has ink. An open line fills three fifths or more.
    struct Tally {unsigned hidden{},covered{},duplicates{},loose{};} tally{};
    // Coverage only. No text, colours or identifiable game content.
    std::vector<uint8_t> coverage;
    bool actionButton(unsigned x,unsigned y) const noexcept {
        return actionSurface(x,y,false);
    }
    bool actionSurface(unsigned x,unsigned y,bool includeJoins) const noexcept {
        if(front.buttons.empty() || !lowerWindow || !extraRows || extraRows>height ||
           front.bits.empty() || !relief.count || relief.count>HudRelief::limit)return false;
        const auto strip=windowArea();
        const auto& spans=includeJoins?front.actions:front.buttons;
        for(const auto& b:spans){
            if(x<b.l || x>=b.r || y<b.t || y>=b.b ||
               b.l<strip.l || b.r>strip.r || b.t<strip.t || b.b>strip.b)continue;
            for(unsigned i=0;i<relief.count;++i){
                const auto& a=relief.regions[i];
                if(a.shortcut && a.rise>0 && a.l<=b.l && b.r<=a.r && a.t<=b.t &&
                   b.b<=a.b && a.r<=width && a.b<=height)return true;
            }
        }
        return false;
    }
    HudPlane over(float u,float v,bool allowActions=true) const noexcept {
        if(!(u>=0 && u<1 && v>=0 && v<1) || !width || !height)return HudPlane::None;
        const unsigned w=(width+3)/4,h=(height+3)/4;
        if(coverage.size()!=size_t(w)*h)return HudPlane::None;
        // A modal backdrop consumes input even in dark gaps between
        // its controls. Do not send a ground target through a dialog.
        if(modal)return HudPlane::Panel;
        const unsigned x=std::min(unsigned(u*width),width-1),y=std::min(unsigned(v*height),height-1);
        const unsigned px=x/4,py=y/4;
        const unsigned middle=coverage[py*w+px];
        // Text and translucent controls contain small holes. Keep the
        // pointer on the artwork while it crosses a one-cell gap, but
        // never pull a world pick onto the desk for a detached name.
        if(middle&0x40)return HudPlane::Panel;
        // Follow the physical sheet across a narrow join between proven
        // siblings. Keep the native pixel. Only the exact button can start
        // an action. Never bridge an absent row, outer rim or tooltip.
        if(allowActions && actionSurface(x,y,true))return HudPlane::Panel;
        // A transparent inventory slot or the hole inside a button
        // can have no new pixels. Require a thick wall of *late window*
        // pixels on all four sides within one slot. Never bridge from
        // a name, skill smear or scattered particles into the world.
        const int reach=std::clamp(int(h)/24,5,24);
        auto enclosed=[&](int dx,int dy){
            int i=int(px),j=int(py);
            bool prev=false;
            for(int step=1;step<=reach;++step){
                i+=dx;j+=dy;
                if(unsigned(i)>=w || unsigned(j)>=h)return false;
                const bool ink=(coverage[size_t(j)*w+i]&0x40)!=0;
                if(ink && prev)return true;
                prev=ink;
            }
            return false;
        };
        if(enclosed(1,0) && enclosed(-1,0) && enclosed(0,1) && enclosed(0,-1))return HudPlane::Panel;
        if(middle&0x80)return HudPlane::None;
        unsigned total=0,n=0;
        for(unsigned j=py?py-1:0;j<std::min(py+2,h);++j)
            for(unsigned i=px?px-1:0;i<std::min(px+2,w);++i){
                total+=coverage[j*w+i]&31;++n;
            }
        if((middle&31)<6 && total<6*n)return HudPlane::None;
        return skills.covers(x,y) ? HudPlane::Skills:HudPlane::Panel;
    }
    bool current(uint64_t now,uint64_t world) const noexcept {
        if(!generation || generation!=world || !time || now<time || !width || !height || !lens.valid())return false;
        if(!decodedMs)return now-time<=180;
        return decodedMs>=time && decodedMs-time<=180 && now>=decodedMs &&
            (now-time<=180 || now-decodedMs<=140);
    }
};
struct HudSource {
    ID3D11Texture2D* color{}; // premultiplied, private and valid only during publish
    std::shared_ptr<const HudFrame> layout;
};
} // namespace vr
