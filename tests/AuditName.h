#pragma once
#include <array>
#include <cstdio>

namespace vr::audit {
// Probes and their results are used in the same call expressions. A
// probe must never be able to change its result's destination or turn
// the recording into a control switch for a different run.
class AuditName {
    std::array<char,260> name_{};
    AuditName(const char* dir,const char* stem,unsigned take,const char* extension) noexcept {
        if(!dir || !*dir || !stem || !*stem || !take)return;
        int size=std::snprintf(name_.data(),name_.size(),"%s%s-%02u%s",dir,stem,take,extension);
        if(size<1 || size>=int(name_.size()))name_[0]=0;
    }
public:
    static AuditName control(const char* dir,const char* stem,unsigned take) noexcept {
        return AuditName(dir,stem,take,"");
    }
    static AuditName table(const char* dir,const char* stem,unsigned take) noexcept {
        return AuditName(dir,stem,take,".tsv");
    }
    explicit operator bool() const noexcept {return name_[0]!=0;}
    const char* path() const noexcept {return name_.data();}
};
} // namespace vr::audit
