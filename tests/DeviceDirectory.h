#pragma once
#include <d3d11.h>
#include <objbase.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace vr {
// GW2 creates new D3D objects for the same program throughout a session.
// Keep calibration and material data by *content*. An object is just a way
// to get back to that content. All calls are under the owning directory's
// existing lock, including the second capture lane.
//
// Keep a small, fast set of references. On replacement put a numeric
// index on the outgoing D3D object. No private pointer, callback, shader
// modification or lifetime extension beyond the hot set. A destroyed
// object's replacement at the same address has no index. Private data
// from a previous directory cannot match the new directory's GUID.
template<class Object,class Entry,size_t Slots=2048>
class DeviceDirectory {
    static_assert(Slots && !(Slots&(Slots-1)));
    struct Hot {
        Microsoft::WRL::ComPtr<Object> object;
        uint32_t index{};
        bool tagged{};
    };
    GUID id_{};
    bool valid_=SUCCEEDED(CoCreateGuid(&id_));
    mutable std::array<Hot,Slots> hot_{};
    mutable bool cold_{};
    std::vector<Entry> data_;
    std::unordered_multimap<uint64_t,uint32_t> byContent_;
    mutable unsigned tagErrors_{};
    unsigned aliases_{},refused_{};
    Hot& slot(Object* object) const noexcept {
        const auto mixed=(reinterpret_cast<uintptr_t>(object)>>3)*0x9e3779b97f4a7c15ull;
        return hot_[(mixed^(mixed>>32))&(Slots-1)];
    }
    static bool tag(Object* o,REFGUID id,uint32_t index) noexcept {
        return SUCCEEDED(o->SetPrivateData(id,sizeof(index),&index));
    }
    void remember(Object* o,uint32_t index,bool tagged) const noexcept {
        auto& record=slot(o);
        if(record.object.Get()==o) return;
        if(record.object && !record.tagged) {
            if(!valid_ || !tag(record.object.Get(),id_,record.index)) {
                // The previous association still has its reference.
                // A driver refusing private data must never alias two objects.
                if(!tagged && (!valid_ || !tag(o,id_,index))) ++tagErrors_;
                else cold_=true;
                return;
            }
            cold_=true;
        }
        record.object=o;record.index=index;record.tagged=tagged;
    }
public:
    DeviceDirectory()=default;
    DeviceDirectory(const DeviceDirectory&)=delete;
    DeviceDirectory& operator=(const DeviceDirectory&)=delete;
    // A key narrows the search only. The caller verifies the entire
    // original program or the normalized layout before sharing a record.
    static uint64_t key(const void* data,size_t bytes) noexcept {
        uint64_t prefix{};
        if(bytes>=12) std::memcpy(&prefix,static_cast<const uint8_t*>(data)+4,sizeof prefix);
        return prefix^(bytes*0x9e3779b97f4a7c15ull);
    }
    static bool same(const std::vector<uint8_t>& v,const void* data,size_t bytes) noexcept {
        return bytes==v.size() && bytes && std::memcmp(v.data(),data,bytes)==0;
    }
    const Entry* find(Object* object) const noexcept {
        if(!object) return nullptr;
        auto& record=slot(object);
        if(record.object.Get()==object) return &data_[record.index];
        if(!cold_) return nullptr;
        uint32_t index{};
        UINT tagSize=sizeof(index);
        if(FAILED(object->GetPrivateData(id_,&tagSize,&index)) || tagSize!=sizeof(index) || index>=data_.size()) return nullptr;
        remember(object,index,true);
        return &data_[index];
    }
    Entry* find(Object* object) noexcept {
        return const_cast<Entry*>(static_cast<const DeviceDirectory*>(this)->find(object));
    }
    template<class Equal>
    bool reuse(Object* object,uint64_t key,Equal equal) {
        if(find(object)) return true;
        const auto [from,to]=byContent_.equal_range(key);
        for(auto i=from;i!=to;++i) if(equal(data_[i->second])) {
            remember(object,i->second,false);++aliases_;
            return true;
        }
        return false;
    }
    void add(Object* object,uint64_t key,Entry value) {
        const auto index=uint32_t(data_.size());
        data_.push_back(std::move(value));
        try {byContent_.emplace(key,index);}
        catch(...) {data_.pop_back();throw;}
        remember(object,index,false);
    }
    void refused() noexcept {++refused_;}
    size_t size() const noexcept {return data_.size();}
    unsigned aliases() const noexcept {return aliases_;}
    unsigned misses() const noexcept {return tagErrors_+refused_;}
    void clear() noexcept {
        for(auto& record:hot_) record={};
        cold_=false; valid_=SUCCEEDED(CoCreateGuid(&id_));
        byContent_.clear();data_.clear();tagErrors_=aliases_=refused_=0;
    }
};
// Per stage, per unique program. Allocate only the code actually seen.
// Object churn no longer spends either allowance.
struct ProgramStorage {
    static constexpr size_t count=32768, bytes=96ull<<20;
    static constexpr bool fits(size_t entries,size_t used,size_t incoming) noexcept {
        return entries<count && used<=bytes && incoming<=bytes-used;
    }
};
struct DirectoryUsage {
    size_t vertex{},pixel{},layout{},bytes{};
    unsigned aliases{},refused{};
};
} // namespace vr
