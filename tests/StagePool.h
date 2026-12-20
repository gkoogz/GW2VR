#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <cstddef>
#include <cstdint>
#include <map>
#include <tuple>
#include <unordered_map>
#include <vector>
#include <sstream>
#include <utility>

namespace vr {
// Render-thread only. The caller issues a fresh copy into every checkout,
// waits for its normal frame fence, then reads, unmaps and returns the sole
// owning pointer. A failed read simply drops its checkout. No input resource,
// mapped pointer, content or CPU-side snapshot participates in the cache key.
class StagePool {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    // Buffer keys have zero height. Texture keys use the resource format,
    // which can differ from the format used by the shader view.
    using Key=std::tuple<UINT,UINT,DXGI_FORMAT,size_t,UINT>;
    static constexpr size_t maxObjects=4096;
    template<class T> struct Bank {
        struct Slots {std::vector<Ptr<T>> ready,retired;};
        std::map<Key,Slots> buckets;
        std::unordered_map<T*,Key> checkedOut;
    };
    Bank<ID3D11Buffer> buffers_;
    Bank<ID3D11Texture2D> textures_;
    Ptr<ID3D11Device> device_;
    size_t budget_,cached_{},objects_{};
    uint64_t hits_{},created_{};

    template<class T,class Create>
    bool acquire(Bank<T>& bank,ID3D11Device* dev,const Key& key,Ptr<T>& out,Create create) {
        if(!dev || out) return false;
        if(device_.Get()!=dev) { clear();device_=dev; }
        const size_t bytes=std::get<3>(key);
        auto it=bank.buckets.find(key);
        if(it!=bank.buckets.end() && !it->second.ready.empty()) {
            auto& slots=it->second.ready;
            out=std::move(slots.back());
            slots.pop_back();
            cached_-=bytes;
            --objects_;++hits_;
        } else {
            if(FAILED(create()) || !out) return false;
            ++created_;
        }
        // A checkout dropped without recycling can have its address reused.
        // Always supersede its old entry. No map key is ever dereferenced.
        bank.checkedOut.erase(out.Get());
        if(bytes && bytes<=budget_ && bank.checkedOut.size()<maxObjects)
            bank.checkedOut.emplace(out.Get(),key);
        return true;
    }
    template<class T> void retire(Bank<T>& bank,Ptr<T>& object) {
        if(!object) return;
        const auto it=bank.checkedOut.find(object.Get());
        if(it!=bank.checkedOut.end()) {
            const Key key=it->second;
            bank.checkedOut.erase(it);
            const size_t bytes=std::get<3>(key);
            if(objects_<maxObjects && bytes<=budget_-cached_) {
                bank.buckets[key].retired.push_back(std::move(object));
                cached_+=bytes;
                ++objects_;
                return;
            }
        }
        object.Reset();
    }
    template<class T> void advance(Bank<T>& bank) {
        bank.checkedOut.clear();
        for(auto it=bank.buckets.begin();it!=bank.buckets.end();) {
            auto& slots=it->second;
            // Do not accumulate unused sizes from earlier world views.
            cached_-=slots.ready.size()*std::get<3>(it->first);
            objects_-=slots.ready.size();
            slots.ready.clear();
            slots.ready.swap(slots.retired);
            if(slots.ready.empty()) it=bank.buckets.erase(it);
            else ++it;
        }
    }
public:
    explicit StagePool(size_t budgetBytes=64u*1024*1024) : budget_(budgetBytes) {}
    StagePool(const StagePool&)=delete;
    StagePool& operator=(const StagePool&)=delete;

    bool buffer(ID3D11Device* dev,UINT size,Ptr<ID3D11Buffer>& out) {
        if(!size) return false;
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=size;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        return acquire(buffers_,dev,{size,0,DXGI_FORMAT_UNKNOWN,size,0},out,
                       [&]{return dev->CreateBuffer(&d,nullptr,&out);});
    }
    bool texture(ID3D11Device* dev,const D3D11_TEXTURE2D_DESC& d,size_t compactBytes,
                 Ptr<ID3D11Texture2D>& out) {
        if(!compactBytes || !d.Width || !d.Height || d.MipLevels!=1 || d.ArraySize!=1 ||
           d.SampleDesc.Count!=1 || d.Usage!=D3D11_USAGE_STAGING ||
           d.CPUAccessFlags!=D3D11_CPU_ACCESS_READ || d.BindFlags || d.MiscFlags) return false;
        return acquire(textures_,dev,{d.Width,d.Height,d.Format,compactBytes,d.SampleDesc.Quality},out,
                       [&]{return dev->CreateTexture2D(&d,nullptr,&out);});
    }
    void recycle(Ptr<ID3D11Buffer>& buf) { retire(buffers_,buf); }
    void recycle(Ptr<ID3D11Texture2D>& tex) { retire(textures_,tex); }
    void nextFrame() { advance(buffers_);advance(textures_); }
    size_t retainedBytes() const { return cached_; }
    uint64_t hits() const { return hits_; }
    uint64_t allocations() const { return created_; }
    std::string report() const {
        std::ostringstream out;
        out<<"pool hits "<<hits_<<" | allocations "<<created_<<" | retained payload bytes "<<cached_;
        return out.str();
    }
    void clear() {
        buffers_.checkedOut.clear();buffers_.buckets.clear();
        textures_.checkedOut.clear();textures_.buckets.clear();
        device_.Reset();
        cached_=objects_=0;
        hits_=created_=0;
    }
};
} // namespace vr
