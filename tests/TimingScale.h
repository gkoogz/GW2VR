#pragma once
#include "AuditName.h"
#include <filesystem>

namespace vr::audit {
// The simulator keeps the native swapchain recommendation. Only the requested
// scale changes, before VR starts. One absent marker means the legacy 60%.
inline unsigned timingScale(const char* root,unsigned take) noexcept {
    if(!root || !*root || !take || take>6)return 0;
    unsigned chosen=0;
    for(unsigned percent=50;percent<=100;percent+=5) {
        char name[16];
        std::snprintf(name,sizeof name,"scale%u",percent);
        const auto path=AuditName::control(root,name,take);
        if(!path)return 0;
        try {
            if(!std::filesystem::exists(path.path()))continue;
            if(chosen || !std::filesystem::is_regular_file(path.path()))return 0;
        } catch(...) {return 0;}
        chosen=percent;
    }
    return chosen?chosen:60;
}
}
