#pragma once

// Simulator diagnostic only. Sample one PostRender-to-PostRender interval on
// the swap-chain device. All calls except report() use the render thread.
// No swap-chain target, Good Render data or application bindings are retained.
#include <d3d11.h>
#include <wrl/client.h>
#include "good_render.h"
#include <array>
#include <locale>
#include <sstream>
#include <string>

namespace vr {
class PipelineStats {
    static constexpr const char* moments_[] = {
        "After opaque", "After decals", "Surface end", "World finished",
        "Before windows", "UI finished"
    };
    static constexpr unsigned boundaries_ = sizeof(moments_)/sizeof(moments_[0]);
    static_assert(good_render::MOMENT_UI_FINISHED+1 == boundaries_);
    struct Interval {
        Microsoft::WRL::ComPtr<ID3D11Query> query;
        D3D11_QUERY_DATA_PIPELINE_STATISTICS counters{};
        const char* end = nullptr;
    };
    std::array<Interval,boundaries_+1> intervals_{};
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx_;
    unsigned used_ = 0, next_ = 0, polls_ = 0, ready_ = 0;
    bool open_ = false;
    const char* state_ = "idle";

    void close(const char* label) noexcept {
        auto& segment = intervals_[used_++];
        ctx_->End(segment.query.Get());
        segment.end = label;
        open_ = false;
    }
    void finish(const char* message) noexcept {
        if (open_) close("interrupted");
        for (auto& part : intervals_) part.query.Reset();
        ctx_.Reset();
        state_ = message;
    }

public:
    PipelineStats() = default;
    PipelineStats(const PipelineStats&) = delete;
    PipelineStats& operator=(const PipelineStats&) = delete;
    ~PipelineStats() { cancel(); }

    // Call on the arming post only. Allocate all queries before opening any.
    void begin(IDXGISwapChain* swap) noexcept {
        cancel();
        used_ = next_ = polls_ = ready_ = 0;
        Microsoft::WRL::ComPtr<ID3D11Device> device;
        if (!swap || FAILED(swap->GetDevice(IID_PPV_ARGS(&device))) || !device) {
            state_ = "device unavailable";
            return;
        }
        device->GetImmediateContext(&ctx_);
        if (!ctx_) { state_ = "immediate context unavailable"; return; }
        const D3D11_QUERY_DESC desc{D3D11_QUERY_PIPELINE_STATISTICS,0};
        for (auto& part : intervals_) {
            if (FAILED(device->CreateQuery(&desc,&part.query)) || !part.query) {
                finish("pipeline statistics unsupported");
                return;
            }
        }
        state_ = "sampling";
        ctx_->Begin(intervals_[0].query.Get());
        open_ = true;
    }

    void observe(const good_render::Moment& m) noexcept {
        if (!open_) return;
        // Missing moments are fine. Never attribute work from a different
        // context or label a repeated/out-of-order boundary as another pass.
        if (m.context != ctx_.Get()) { finish("context changed, sample dropped"); return; }
        if (m.moment >= boundaries_ || m.moment < next_) {
            finish("unexpected callback order, sample dropped");
            return;
        }
        next_ = m.moment+1;
        close(moments_[m.moment]);
        ctx_->Begin(intervals_[used_].query.Get());
        open_ = true;
    }

    // First call closes the sample even with zero Good Render callbacks.
    // Subsequent posts poll without waiting or flushing the game context.
    void post() noexcept {
        if (!ctx_) return;
        if (open_) {
            close("PostRender");
            state_ = "pending";
            return;
        }
        if (++polls_ > 120) { finish("GPU query timed out"); return; }
        while (ready_ < used_) {
            auto& part = intervals_[ready_];
            const HRESULT hr = ctx_->GetData(part.query.Get(), &part.counters,
                sizeof(part.counters), D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if (hr == S_FALSE) return;
            if (hr != S_OK) { finish("GPU query failed"); return; }
            ++ready_;
        }
        finish(used_ == 1 ? "whole frame without Good Render callbacks" : "one frame");
    }

    void cancel() noexcept {
        if (ctx_) finish("cancelled");
    }

    std::string report() const {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << "D3D11 pipeline statistics | " << state_;
        if (!ready_) return out.str();
        out << "\nInterval totals include other passes and add-ons. They do not count draws.";
        const char* start = "PostRender";
        for (unsigned i=0; i<ready_; ++i) {
            const auto& q = intervals_[i].counters;
            const auto* end = intervals_[i].end;
            out << '\n' << start << " -> " << end
                << " | IA vertices " << q.IAVertices << " | primitives " << q.IAPrimitives
                << " | VS invocations " << q.VSInvocations << " | PS invocations " << q.PSInvocations;
            start = end;
        }
        return out.str();
    }
};
} // namespace vr

