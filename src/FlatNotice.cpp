#include "FlatNotice.h"
#ifdef GW2VR_TEST_MAP_CHECK
#include "MapStudy.h"
#endif
#include "imgui.h"
#include <algorithm>
#include <cmath>

namespace vr {
bool FlatNotice::step(const Input& in) noexcept {
    const bool pressed=in.down && !was_;
    was_=in.down || !in.shown; // a button that is down when the card appears does not count
    over_=in.shown && in.ready && in.cursor && button_.has(in.x,in.y);
    const auto stop=[&]{since_=0;held_=0;counting_=false;};
    if(!in.shown || !in.ready || !in.down || in.other) {stop();return false;}
    if(pressed && button_.has(in.x,in.y)) {
        since_=in.now;
        counting_=true;
    }
    if(!since_) return false;
    const auto age=in.now-since_;
    if(age<settleMs) {x_=y_=0;broken_=false;}
    if(broken_ || std::abs(x_.load())>rest || std::abs(y_.load())>rest || (in.cursor && !card_.has(in.x,in.y))) {stop();return false;}
    held_=std::min(1.f,float(age)/holdMs);
    if(age<holdMs) return false;
    stop();
    return true;
}

void FlatNotice::message(UINT msg,LPARAM l) noexcept {
    if(msg!=WM_INPUT || !counting_) return;
    RAWINPUT raw{};
    UINT size=sizeof raw;
    if(GetRawInputData(reinterpret_cast<HRAWINPUT>(l),RID_INPUT,&raw,&size,sizeof(RAWINPUTHEADER))==UINT(-1) ||
       raw.header.dwType!=RIM_TYPEMOUSE || !raw.header.hDevice) return; // GW2VR steers with packets of no device
    const auto& m=raw.data.mouse;
    const USHORT press=GetSystemMetrics(SM_SWAPBUTTON) ? RI_MOUSE_RIGHT_BUTTON_DOWN : RI_MOUSE_LEFT_BUTTON_DOWN;
    if(m.usButtonFlags&~press) broken_=true;
    if(!(m.usFlags&MOUSE_MOVE_ABSOLUTE)) moved(m.lLastX,m.lLastY);
}

void FlatNotice::draw(float width,float height,void (*paint)(void*,const ImDrawData&),void* with) {
#ifdef GW2VR_TEST_MAP_CHECK
    // Visible to a tester standing at the monitor. The temporary build
    // never operates the keyboard or selects a destination.
#ifdef GW2VR_TEST_ADDON_WINDOWS
    constexpr const char* title="Add-on window check";
    constexpr const char* text="Leave meters visible. Open and close Nexus with Ctrl+O.";
#else
    constexpr const char* title="World map depth check";
    const auto pairs=std::min(mapstudy::raised[0].load(),mapstudy::raised[1].load());
    const char* text=pairs>=240 ? "Both eyes received the map. Close it with M." :
        mapstudy::offered.load() || mapstudy::noLayers.load() ? "Leave the map open for five seconds." :
        "Press M to show the map for five seconds.";
#endif
#else
    constexpr const char* title="VR mode is running";
    constexpr const char* text="Cursor and camera follow your headset";
#endif
    constexpr const char* label="Hold to exit VR";
    auto* font=ImGui::GetFont();
    // Small on purpose: no panel, only words on a soft shadow.
    // The host already supplies a DPI-sized font. Applying the display
    // multiplier again could put the entire exit control off the screen.
    const float em=std::round(std::max(ImGui::GetFontSize(),17.f*std::clamp(height/1080.f,1.f,2.f)));
    const float captionSize=std::round(em*.85f);
    const auto size=[&](float px,const char* s) {return font->CalcTextSizeA(px,1e6f,0.f,s);};
    const float sign=em*.62f,gap=em*.45f;
    const float first=2*sign+gap+size(em,title).x,words=std::max({first,size(captionSize,text).x,size(captionSize,label).x+em*1.6f});
    const float w=std::ceil(words),h=std::ceil(em*1.35f+captionSize*1.35f+em*.45f+captionSize*1.7f),glow=em*2.2f;
    card_=button_={};
    if(width<w+2*glow || height<h+2*glow) return;
    // The game puts its own questions (travel to a waypoint, yes or no) in
    // the very middle, and its target bar at the top. Stay between them.
    card_.l=std::floor((width-w)*.5f);card_.t=std::floor(height*above-h*.5f);
    card_.r=card_.l+w;card_.b=card_.t+h;
    const float mid=(card_.l+card_.r)*.5f,half=size(captionSize,label).x*.5f+em*.8f;
    button_={std::round(mid-half),std::round(card_.b-captionSize*1.7f),std::round(mid+half),card_.b};

    ImDrawList d(ImGui::GetDrawListSharedData());
    d._ResetForNewFrame();
    d.PushTextureID(font->ContainerAtlas->TexID);
    d.PushClipRect({0,0},{width,height});
    // Many faint layers add up to a shadow that fades out without an edge.
    constexpr int layers=36;
    for(int i=0;i<layers;++i) {
        const float out=glow*(1.f-2.f*float(i)/layers); // from outside the words to inside them
        d.AddRectFilled({card_.l-out,card_.t-out},{card_.r+out,card_.b+out},IM_COL32(0,0,0,4),std::max(out+em,em*.3f));
    }
    const auto words_at=[&](float px,float x,float y,ImU32 color,const char* s) {
        x=std::round(x);y=std::round(y);
        d.AddText(font,px,{x+1,y+1},IM_COL32(0,0,0,150),s);
        d.AddText(font,px,{x,y},color,s);
    };
    const ImVec2 c{std::round(mid-first*.5f+sign),std::round(card_.t+em*.55f)};
    const ImU32 amber=IM_COL32(255,190,110,220);
    d.AddCircle(c,sign,amber,32,std::max(1.2f,em*.08f));
    d.AddRectFilled({c.x-em*.055f,c.y-em*.33f},{c.x+em*.055f,c.y+em*.10f},amber,em*.05f);
    d.AddCircleFilled({c.x,c.y+em*.28f},em*.075f,amber,12);
    words_at(em,c.x+sign+gap,card_.t,IM_COL32(240,243,245,220),title);
    words_at(captionSize,mid-size(captionSize,text).x*.5f,card_.t+em*1.35f,IM_COL32(205,212,218,200),text);
    const ImVec2 b0{button_.l,button_.t},b1{button_.r,button_.b};
    const float round=(b1.y-b0.y)*.5f;
    d.AddRectFilled(b0,b1,over_ || held_>0 ? IM_COL32(190,50,50,150) : IM_COL32(170,45,45,85),round);
    if(held_>0) {
        d.PushClipRect(b0,{b0.x+(b1.x-b0.x)*held_,b1.y},true);
        d.AddRectFilled(b0,b1,IM_COL32(236,90,82,235),round);
        d.PopClipRect();
    }
    d.AddRect(b0,b1,IM_COL32(240,110,100,150),round);
    words_at(captionSize,mid-size(captionSize,label).x*.5f,(b0.y+b1.y-captionSize)*.5f,IM_COL32(255,240,236,230),label);
    d.PopClipRect();
    d.PopTextureID();
    card_={card_.l-glow-1,card_.t-glow-1,card_.r+glow+1,card_.b+glow+1}; // with its shadow

    ImDrawList* lists[]{&d};
    ImDrawData data;
    data.Valid=true;
    data.CmdLists=lists;data.CmdListsCount=1;
    data.TotalVtxCount=d.VtxBuffer.Size;data.TotalIdxCount=d.IdxBuffer.Size;
    data.DisplaySize={width,height};data.FramebufferScale={1,1};
    paint(with,data);
}
} // namespace vr
