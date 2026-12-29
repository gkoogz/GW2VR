#pragma once
#include <imgui.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace gw2vr::host {
// The window belongs to GW2. Never change the process DPI mode. Bake a
// small set of text sizes once, then select a font at the frame boundary.
// This keeps the atlas used by the desktop and both eyes alive even if
// the player moves to a monitor at a different scale with the menu open.
struct MenuFonts {
    static constexpr int sizes[]={17,21,26,30,34,43,51};
    std::array<ImFont*,sizeof(sizes)/sizeof(*sizes)> normal{};
    ImFont* large{};

    static constexpr unsigned index(unsigned width,unsigned height,unsigned dpi) noexcept {
        // At 4K even a 100% desktop needs readable labels on the VR panel.
        // Leave space for six tabs, a scrolling body and the fixed footer.
        const unsigned target=std::max((std::clamp(dpi,96u,288u)*17+48)/96,
            (std::min(height,4320u)*17+720)/1440);
        unsigned i=0;
        for(unsigned j=1;j<sizeof(sizes)/sizeof(*sizes);++j) {
            const unsigned px=unsigned(sizes[j]);
            if(px>target || px*33+24>width || px*30+24>height)break;
            i=j;
        }
        return i;
    }
    void prepare(ImFontAtlas& atlas,const char* file) {
        normal={};
        large=nullptr;
        if(file) {
            ImFontConfig config;
            for(unsigned i=0;i<normal.size();++i) {
                // Larger fonts already have enough samples per glyph.
                config.OversampleH=i<2 ? 2:1;
                normal[i]=atlas.AddFontFromFileTTF(file,float(sizes[i]),&config);
                if(!normal[i])break;
            }
            if(normal[0])large=atlas.AddFontFromFileTTF(file,24.f);
        }
        if(!normal[0])normal[0]=atlas.AddFontDefault();
        if(!large)large=normal[0];
    }
    ImFont* select(unsigned width,unsigned height,unsigned dpi) const noexcept {
        unsigned i=index(width,height,dpi);
        while(i && !normal[i])--i;
        return normal[i];
    }
};
} // namespace gw2vr::host
