#include "FlatNotice.h"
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
    constexpr const char* title="VR mode is running";
    constexpr const char* text="The cursor and camera follow your headset.";
    constexpr const char* label="Exit VR";
    constexpr const char* rule="Hold the button for one second.";
    auto* font=ImGui::GetFont();
    const float em=std::round(ImGui::GetFontSize()*std::clamp(height/1080.f,1.f,2.f)),big=std::round(em*1.3f);
    const auto size=[&](float px,const char* s) {return font->CalcTextSizeA(px,1e6f,0.f,s);};
    const float sign=em*1.15f,gap=em*.9f,pad=em*1.2f;
    const float words=std::max(size(big,title).x,size(em,text).x);
    const float w=std::ceil(2*pad+2*sign+gap+words),h=std::ceil(2*pad+big+em*1.35f+em*.9f+em*2.2f+em*1.5f);
    card_=button_={};
    if(width<w+20 || height<h+20) return;
    card_.l=std::floor((width-w)*.5f);card_.t=std::floor((height-h)*.5f);
    card_.r=card_.l+w;card_.b=card_.t+h;
    const float half=em*5.f,mid=(card_.l+card_.r)*.5f,top=std::round(card_.t+pad+big+em*1.35f+em*.9f);
    button_={std::round(mid-half),top,std::round(mid+half),std::round(top+em*2.2f)};

    ImDrawList d(ImGui::GetDrawListSharedData());
    d._ResetForNewFrame();
    d.PushTextureID(font->ContainerAtlas->TexID);
    d.PushClipRect({0,0},{width,height});
    // The colours of the menu, see-through.
    d.AddRectFilled({card_.l,card_.t},{card_.r,card_.b},IM_COL32(14,18,23,150),em*.4f);
    d.AddRect({card_.l,card_.t},{card_.r,card_.b},IM_COL32(56,74,87,150),em*.4f);
    const ImVec2 c{card_.l+pad+sign,card_.t+pad+(big+em*1.35f)*.5f};
    const ImU32 amber=IM_COL32(255,181,99,225);
    d.AddCircle(c,sign,amber,40,std::max(1.5f,em*.11f));
    d.AddRectFilled({c.x-em*.09f,c.y-em*.58f},{c.x+em*.09f,c.y+em*.18f},amber,em*.09f);
    d.AddCircleFilled({c.x,c.y+em*.48f},em*.12f,amber,16);
    const float x=std::round(c.x+sign+gap);
    d.AddText(font,big,{x,std::round(card_.t+pad)},IM_COL32(235,240,242,235),title);
    d.AddText(font,em,{x,std::round(card_.t+pad+big+em*.35f)},IM_COL32(190,200,210,230),text);
    const ImVec2 b0{button_.l,button_.t},b1{button_.r,button_.b};
    d.AddRectFilled(b0,b1,over_ || held_>0 ? IM_COL32(172,54,54,235) : IM_COL32(148,46,46,205),em*.25f);
    if(held_>0) {
        d.PushClipRect(b0,{b0.x+(b1.x-b0.x)*held_,b1.y},true);
        d.AddRectFilled(b0,b1,IM_COL32(236,96,88,255),em*.25f);
        d.PopClipRect();
    }
    const auto centred=[&](float y,ImU32 color,const char* s) {
        d.AddText(font,em,{std::round(mid-size(em,s).x*.5f),std::round(y)},color,s);
    };
    centred((b0.y+b1.y-em)*.5f,IM_COL32(255,245,242,245),label);
    centred(b1.y+em*.5f,IM_COL32(158,171,184,220),rule);
    d.PopClipRect();
    d.PopTextureID();

    ImDrawList* lists[]{&d};
    ImDrawData data;
    data.Valid=true;
    data.CmdLists=lists;data.CmdListsCount=1;
    data.TotalVtxCount=d.VtxBuffer.Size;data.TotalIdxCount=d.IdxBuffer.Size;
    data.DisplaySize={width,height};data.FramebufferScale={1,1};
    paint(with,data);
}
} // namespace vr
