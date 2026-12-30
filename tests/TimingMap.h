#pragma once
// Optional destination for the timing host only. An instanced map may not
// survive logout. A start request must not be spent on the transit map.
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>

namespace vr::audit {
struct TimingMap {
    uint32_t target{};
    bool configured{},valid{};

    void read(const std::filesystem::path& root) noexcept {
        if(configured) return;
        configured=true;
        try {
            const auto file=root/"target-map.txt";
            if(!std::filesystem::exists(file)) {valid=true;return;}
            std::ifstream src(file,std::ios::binary);
            char digits[16]{};
            if(!src || src.read(digits,sizeof digits) || !src.eof() || src.bad()) return;
            auto end=digits+src.gcount();
            while(end>digits && (end[-1]=='\n' || end[-1]=='\r')) --end;
            const auto number=std::from_chars(digits,end,target);
            valid=number.ec==std::errc{} && number.ptr==end && target!=0;
        } catch(...) {valid=false;}
    }
    bool allows(uint32_t map,bool current) const noexcept {
        return valid && (!target || (current && target==map));
    }
};
}
