#pragma once
#include "HudFrame.h"

namespace vr {
// One compact cell per 4x4 pixels. Raw game colour and glyphs never
// need to leave the GPU. Row pitch is in uint32_t, including padding.
struct HudLabels {
    static bool separate(HudFrame&,const uint32_t* cells,unsigned pitch,const HudFrame* previous=nullptr,
                         const std::vector<WorldCaption>& quads={},const uint32_t* nameMask=nullptr);
};
}
