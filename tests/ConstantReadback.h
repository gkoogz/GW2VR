#pragma once
#ifdef GW2VR_TEST_COPY_TIME
#include "CopyTimeline.h"
#endif
#ifdef GW2VR_TEST_CB_FACTS
#include "ConstantFacts.h"
#endif
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdint>
#include <utility>
#include <vector>

namespace vr {
// Accumulate whole constant buffers into disjoint ranges of READ staging
// pages on the original immediate context. A dynamic source can be
// discarded at the next draw. Never defer the copy or share a destination
// with an outstanding capture. Pages live with one capture slot.
class ConstantReadback {
    using Ptr=Microsoft::WRL::ComPtr<ID3D11Buffer>;
    static constexpr UINT capacity=1u<<20;
    static constexpr UINT limit=16;
    std::vector<Ptr> pages_;
#ifdef GW2VR_TEST_COPY_TIME
    // One independent staging destination per real page. Never mapped or
    // substituted for a real result. A failed test allocation is counted
    // as a missing duplicate and does not affect the original capture.
    std::array<Ptr,limit> trial_;
#endif
    ID3D11Device* owner_{};
    UINT count_{},used_{};
public:
#ifdef GW2VR_TEST_CB_FACTS
    ConstantFacts facts;
#endif
    struct Range {
        ID3D11Buffer* page{};
        UINT offset{},bytes{};
    };
    // Drop unused high water pages after the next, smaller capture.
    void reset() noexcept {
#ifdef GW2VR_TEST_CB_FACTS
        facts.reset();
#endif
        if(pages_.size()>count_)pages_.resize(count_);
        used_=count_=0;
    }
    void clear() noexcept {
#ifdef GW2VR_TEST_CB_FACTS
        facts.reset();
#endif
        pages_.clear();owner_=nullptr;used_=count_=0;
#ifdef GW2VR_TEST_COPY_TIME
        trial_={};
#endif
    }
    UINT count() const noexcept {return count_;}
    // The caller has read the exact byte width from the bound buffer.
    bool copy(ID3D11Device* device,ID3D11DeviceContext* ctx,ID3D11Buffer* source,
              UINT bytes,Range& out) {
        if(!device || !ctx || !source || !bytes || bytes>65536 || bytes%16 || out.page)return false;
        if(owner_!=device) {
            if(count_)return false;
            clear();owner_=device;
        }
        if(!count_ || bytes>capacity-used_) {
            if(count_==limit)return false;
            if(count_==pages_.size()) {
                D3D11_BUFFER_DESC d{};
                d.ByteWidth=capacity;d.Usage=D3D11_USAGE_STAGING;
                d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                Ptr page;
                if(FAILED(device->CreateBuffer(&d,nullptr,&page)))return false;
                pages_.push_back(std::move(page));
            }
            ++count_;
            used_=0;
        }
        out={pages_[count_-1].Get(),used_,bytes};
        // Null source box copies the ENTIRE binding. Only the staging
        // destination has a byte offset. No shader or IA state changes.
        ctx->CopySubresourceRegion(out.page,0,used_,0,0,source,0,nullptr);
#ifdef GW2VR_TEST_COPY_TIME
        auto& frame=audit::copyFrame;
        ++frame.copies;frame.bytes+=bytes;
        if(frame.twice) {
            auto& duplicate=trial_[count_-1];
            if(!duplicate && !used_) {
                D3D11_BUFFER_DESC desc{};
                out.page->GetDesc(&desc);
                if(SUCCEEDED(device->CreateBuffer(&desc,nullptr,&duplicate)))++frame.pages;
            }
            if(duplicate) {
                ctx->CopySubresourceRegion(duplicate.Get(),0,used_,0,0,source,0,nullptr);
                ++frame.duplicates;
            }
        }
#endif
        used_+=(bytes+255u)&~255u;
        return true;
    }
    // Never keep a mapping past this poll, including a secondary read
    // which returns WAS_STILL_DRAWING, or a failed CPU allocation.
    template<class Context> class Reader {
        Context* ctx_;
        ID3D11Buffer* current_{};
        const uint8_t* base_{};
        void close() noexcept {
            if(current_)ctx_->Unmap(current_,0);
            current_=nullptr;
        }
    public:
        explicit Reader(Context* ctx) noexcept : ctx_(ctx) {}
        Reader(const Reader&)=delete;
        Reader& operator=(const Reader&)=delete;
        ~Reader() {close();}
        HRESULT read(const Range& range,std::vector<uint8_t>& bytes) {
            const uint8_t* data=nullptr;
            const auto result=get(range,data);
            if(result==S_OK)bytes.assign(data,data+range.bytes);
            return result;
        }
        HRESULT get(const Range& range,const uint8_t*& data) noexcept {
            data=nullptr;
            if(!range.page || !range.bytes || range.bytes>65536 ||
               range.offset>capacity-range.bytes)return E_INVALIDARG;
            if(current_!=range.page) {
                close();
                D3D11_MAPPED_SUBRESOURCE m{};
                const auto hr=ctx_->Map(range.page,0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
                if(hr!=S_OK)return hr;
                current_=range.page;
                base_=static_cast<const uint8_t*>(m.pData);
            }
            data=base_+range.offset;
            return S_OK;
        }
    };
    // NormalPrelude fills the first page before the colour pass appends
    // its constants. A colour draw and its matching normal can alternate
    // between two pages hundreds of times. Keep the first page mapped
    // independently, with the same nonblocking, single-poll lifetime.
    // Every range on a given page always uses the same reader.
    template<class Context> class PairedReader {
        ID3D11Buffer* first_;
        Reader<Context> early_,later_;
        Reader<Context>& select(const Range& range) noexcept {
            return range.page==first_ ? early_ : later_;
        }
    public:
        PairedReader(Context* ctx,const ConstantReadback& pages) noexcept
            :first_(pages.count_ ? pages.pages_.front().Get() : nullptr),early_(ctx),later_(ctx) {}
        HRESULT read(const Range& range,std::vector<uint8_t>& bytes) {
            return select(range).read(range,bytes);
        }
        HRESULT get(const Range& range,const uint8_t*& data) noexcept {
            return select(range).get(range,data);
        }
    };
};
} // namespace vr
