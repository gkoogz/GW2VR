#pragma once
#ifndef GW2VR_TEST_CONSTANT_STORAGE
#error "Simulator only"
#endif
#include "ConstantStorage.h"
#include <atomic>
#include <cstdio>

namespace vr::audit {
struct ConstantPoolTrial {
    struct Sample {
        unsigned requests{},hits{},bytes{};
        void prepare(capture::ConstantStorage* pool,std::vector<uint8_t>& target,unsigned n) {
            if(!capture::ConstantStorage::eligible(n))return;
            ++requests;bytes+=n;
            if(pool && pool->prepare(target,n))++hits;
        }
    };
    using Count=std::atomic<unsigned long long>;
    Count requests{},hits{},bytes{},frames{};
    std::atomic<bool> enabled{};
    void arm(bool active=false) noexcept {enabled.store(active);}
    void observe(const Sample& s) noexcept {
        requests+=s.requests;hits+=s.hits;bytes+=s.bytes;++frames;
    }
    void header(FILE* f) const noexcept {
        std::fputs(" vsBank vsRequests vsHits vsBytes vsFrames",f);
    }
    void record(FILE* f) const noexcept {
        std::fprintf(f," %u %llu %llu %llu %llu",unsigned(enabled.load()),requests.load(),hits.load(),bytes.load(),frames.load());
    }
};
inline ConstantPoolTrial constantPool;
} // namespace vr::audit
