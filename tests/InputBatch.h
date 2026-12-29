#pragma once
#ifndef GW2VR_TEST_INPUT_BATCH
#error "For the opt-in input gathering trial only"
#endif
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <stdexcept>
#include <utility>
#include <vector>

namespace vr::audit {
struct InputBatch {
    using Counter=std::atomic<unsigned long long>;
    std::atomic<bool> enabled{};
    Counter fused{},rows{},skipped{},busy{},retries{},cancelled{};
    void arm(bool on) noexcept {
        fused=0;rows=0;skipped=0;busy=0;retries=0;cancelled=0;
        enabled=on;
    }
    static void header(FILE* f) noexcept {
        std::fputs(" ibFused ibRows ibSkipped ibBusy ibRetries ibCancelled",f);
    }
    void record(FILE* f) const noexcept {
        std::fprintf(f," %llu %llu %llu %llu %llu %llu",fused.load(),rows.load(),
                     skipped.load(),busy.load(),retries.load(),cancelled.load());
    }
};
inline InputBatch inputBatch;

// A single sealed lane's destination arrays. Each row moves once, after
// the last successful read for that row. No mapping or readback object
// escapes the poll. A busy row stays exactly where the usual retry expects.
template<class Draw,class Slice>
class InputRows {
    std::vector<Draw> draws_;
    std::vector<Slice> slices_;
    std::size_t total_{};
public:
    // Once on the initial map. A pending image might yet change eligibility
    // in MaterialCapture::take, so that entire batch keeps the original order.
    void begin(std::size_t count,bool eligible,bool imagesReady) {
        if(total_)throw std::logic_error("Previous input batch still active");
        if(!inputBatch.enabled.load(std::memory_order_relaxed))return;
        if(!count || !eligible){++inputBatch.skipped;return;}
        if(!imagesReady){++inputBatch.busy;return;}
        total_=count;
        draws_.reserve(count);
        slices_.reserve(count);
    }
    // Only the loop increment calls this. A return due to WAS_STILL_DRAWING
    // cannot consume a partially staged row, including one with a valid VS.
    template<class Row,class Finalize>
    void advance(std::size_t& cursor,Row& row,Finalize&& finalize) {
        if(total_ && !row.draw.cb.empty()) {
            finalize(row);
            slices_.push_back(row.slice);
            draws_.push_back(std::move(row.draw));
        }
        ++cursor;
    }
    void retry() const noexcept {if(total_)++inputBatch.retries;}
    bool finish(std::size_t cursor,std::size_t count,std::vector<Draw>& draws,
                std::vector<Slice>& slices,unsigned& rejected) {
        if(!total_)return false;
        if(cursor!=total_ || count!=total_ || draws_.size()!=slices_.size() ||
           draws_.size()>total_ || !draws.empty() || !slices.empty())
            throw std::logic_error("Incomplete input batch");
        draws.swap(draws_);
        slices.swap(slices_);
        rejected+=unsigned(total_-draws.size());
        total_=0;
        inputBatch.rows.fetch_add(draws.size(),std::memory_order_relaxed);
        ++inputBatch.fused;
        return true;
    }
    void cancel() noexcept {
        if(!total_)return;
        std::vector<Draw>().swap(draws_);
        std::vector<Slice>().swap(slices_);
        total_=0;
        ++inputBatch.cancelled;
    }
};
} // namespace vr::audit
