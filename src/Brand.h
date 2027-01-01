#pragma once
#include "ProMode.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>

namespace vr::brand {
// Both the host and the headset already have the atlas white pixel.
// Indexed fills avoid seams along the internal diagonals of each glyph.
// Only its real outline (including the holes) gets an antialias fringe.
struct Vertex {short x,y,nx,ny;unsigned short next;};
#include "BrandMesh.inl"

template<size_t V,size_t I>
inline void layer(ImDrawList& d,ImVec2 at,float scale,ImU32 color,
                  const Vertex (&points)[V],const unsigned short (&indices)[I]) {
    const auto white=ImGui::GetFontTexUvWhitePixel();
    d.PrimReserve(int(I+6*V),int(2*V));
    const auto base=d._VtxCurrentIdx;
    const float half=d._FringeScale/1024.f;
    for(auto i:indices)d.PrimWriteIdx(ImDrawIdx(base+2*i));
    for(const auto& v:points) {
        const unsigned a=d._VtxCurrentIdx,b=base+2*v.next;
        d.PrimWriteIdx(ImDrawIdx(a));d.PrimWriteIdx(ImDrawIdx(a+1));d.PrimWriteIdx(ImDrawIdx(b));
        d.PrimWriteIdx(ImDrawIdx(b));d.PrimWriteIdx(ImDrawIdx(a+1));d.PrimWriteIdx(ImDrawIdx(b+1));
        const float x=at.x+v.x*(scale/16.f),y=at.y+v.y*(scale/16.f);
        const float dx=v.nx*half,dy=v.ny*half;
        d.PrimWriteVtx({x-dx,y-dy},white,color);
        d.PrimWriteVtx({x+dx,y+dy},white,color&~IM_COL32_A_MASK);
    }
}

// Preview and grandfathered desktop access are not a Pro Forever license.
struct Mark {
    static constexpr float logoAspect=564.f/108.f,tagAspect=1130.f/190.f;
    float height{},tag{};
    Mark(const pro::View& view,float requested,float available) {
        const bool active=view.access==pro::Access::ProForever;
        const float aspect=logoAspect+(active?.40f+tagAspect*.80f:0.f);
        height=std::floor(std::min(requested,available/aspect));
        if(active)tag=std::floor(height*.80f);
    }
    float width() const {return height*logoAspect+(tag>0?height*.40f+tag*tagAspect:0.f);}
    void draw(ImDrawList& d,ImVec2 at) const {
        if(height<1)return;
        layer(d,at,height/108.f,gameColor,gamePoints,gameIndices);
        layer(d,at,height/108.f,vrColor,vrPoints,vrIndices);
        if(tag>0) {
            const ImVec2 origin{at.x+std::round(height*(logoAspect+.40f)),at.y+std::round((height-tag)*.5f)};
            layer(d,origin,tag/190.f,plateColor,platePoints,plateIndices);
            layer(d,origin,tag/190.f,lettersColor,lettersPoints,lettersIndices);
        }
    }
};

// Draw only in the caption band. The native close button owns its entire
// hit area, and the gradient covers ImGui's plain caption on either theme.
inline void title(const pro::View& view) {
    auto& w=*ImGui::GetCurrentWindow();
    const auto r=w.TitleBarRect();
    const float em=ImGui::GetFontSize(),pad=w.WindowPadding.x;
    const float end=r.Max.x-em-2*ImGui::GetStyle().FramePadding.x;
    const float left=r.Min.x+pad;
    const Mark mark(view,std::round(1.46f*em),end-left-pad);
    if(mark.height<12)return; // Keep the native caption on unusually narrow screens.
    auto& d=*w.DrawList;
    d.PushClipRect(r.Min,{end,r.Max.y});
    const float fade=std::min(end,left+std::max(mark.width(),ImGui::CalcTextSize(w.Name).x)+pad);
    const ImU32 tint=IM_COL32(19,36,48,255);
    d.AddRectFilled({r.Min.x+1,r.Min.y+1},{fade,r.Max.y},tint,4.f,ImDrawCornerFlags_TopLeft);
    const float edge=std::min(end,fade+6*em);
    if(edge>fade)d.AddRectFilledMultiColor({fade,r.Min.y+1},{edge,r.Max.y},tint,
                                          tint&~IM_COL32_A_MASK,tint&~IM_COL32_A_MASK,tint);
    mark.draw(d,{left,r.Min.y+std::round((r.GetHeight()-mark.height)*.5f)});
    d.PopClipRect();
}

// The existing name remains the window identity for saved positions,
// Escape and the tab IDs. Neither the mark nor its tag is an input widget.
inline bool begin(bool& open,const pro::View& view) {
    const float em=ImGui::GetFontSize();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowTitleAlign,ImVec2(0,.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(std::round(em*.8f),std::round(em*.70f)));
    const bool visible=ImGui::Begin("GW2 VR",&open,ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoCollapse);
    if(visible)title(view);
    ImGui::PopStyleVar(2);
    return visible;
}

inline void row(const pro::View& view,float maxWidth) {
    const Mark mark(view,std::round(ImGui::GetFontSize()*1.21f),maxWidth);
    if(mark.height<12)return;
    mark.draw(*ImGui::GetWindowDrawList(),ImGui::GetCursorScreenPos());
    ImGui::Dummy({std::ceil(mark.width()),mark.height});
}

// Small launchers get just the VR cut of the same asset. Keep an open
// corner for the live/error indicator, including at small game UI scales.
inline void icon(ImDrawList& d,ImVec2 center,float side,bool hover,bool active) {
    const float radius=std::floor(side*.43f),round=std::round(radius*.47f);
    const ImVec2 lo{center.x-radius,center.y-radius},hi{center.x+radius,center.y+radius};
    d.AddRectFilled(lo,hi,hover?IM_COL32(23,55,67,255):IM_COL32(15,27,39,245),round);
    d.AddRect(lo,hi,hover?vrColor:IM_COL32(90,132,148,215),round);
    const float h=std::round(radius*1.53f*100.f/218.f),k=h/100.f;
    layer(d,{std::round(center.x-h*1.09f)-345*k,std::round(center.y-h*(active?.38f:.50f))-4*k},
          k,vrColor,vrPoints,vrIndices);
}
} // namespace vr::brand
