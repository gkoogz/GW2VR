#pragma once
#include "View.h"
#include "good_render.h"
#include <memory>
#include <algorithm>
#include <vector>

struct ID3D11Texture2D;
namespace vr {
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
        // The presentation offset eases a revised height estimate.
        // It never enters association or the next measurement.
        float anchor[3]{},drift[3]{};
        uint64_t time{};
    } sight{};
};
struct SkillArea {
    unsigned left{},top{},right{},line{}; // full-width XP strip starts at line
    static SkillArea fallback(unsigned w,unsigned h) noexcept {
        const unsigned half=std::min(w*29/100,h*33/100);
        return {w/2-half,h*83/100,w/2+half,h*99/100};
    }
    bool covers(unsigned x,unsigned y) const noexcept {
        return line && (y>=line || (left<=x && x<right && y>=top));
    }
};
enum class HudPlane { None,Panel,Skills };
struct HudFrame {
    unsigned width{},height{};
    uint64_t time{},generation{},sequence{};
    good_render::Camera camera{};
    Lens lens{};
    std::vector<WorldCaption> labels;
    unsigned nativeLabels{}; // First entries have a validated per-draw range.
    SkillArea skills{};
    // Optional extra rows hold window pixels that overlap the lower HUD.
    // Both layers share one keyed transfer and one source camera.
    unsigned extraRows{},nameRows{};
    bool lowerWindow{},namePass{};
    unsigned rows() const noexcept {return height+extraRows+nameRows;}
    // Coverage only. No text, colours or identifiable game content.
    std::vector<uint8_t> coverage;
    HudPlane over(float u,float v) const noexcept {
        if(!(u>=0 && u<1 && v>=0 && v<1) || !width || !height)return HudPlane::None;
        const unsigned w=(width+3)/4,h=(height+3)/4;
        if(coverage.size()!=size_t(w)*h)return HudPlane::None;
        const unsigned x=std::min(unsigned(u*width),width-1),y=std::min(unsigned(v*height),height-1);
        const unsigned px=x/4,py=y/4;
        const unsigned middle=coverage[py*w+px];
        // Text and translucent controls contain small holes. Keep the
        // pointer on the artwork while it crosses a one-cell gap, but
        // never pull a world pick onto the desk for a detached name.
        if(middle&0x80)return HudPlane::None;
        unsigned total=0,n=0;
        for(unsigned j=py?py-1:0;j<std::min(py+2,h);++j)
            for(unsigned i=px?px-1:0;i<std::min(px+2,w);++i){
                total+=coverage[j*w+i]&31;++n;
            }
        if((middle&31)<6 && total<6*n)return HudPlane::None;
        return !(middle&0x40) && skills.covers(x,y) ? HudPlane::Skills:HudPlane::Panel;
    }
    bool current(uint64_t now,uint64_t world) const noexcept {
        return generation && generation==world && time && now>=time && now-time<=180 &&
               width>0 && height>0 && lens.valid();
    }
};
struct HudSource {
    ID3D11Texture2D* color{}; // premultiplied, private and valid only during publish
    std::shared_ptr<const HudFrame> layout;
};
} // namespace vr
