#pragma once
#include "Material.h"
#include <wrl/client.h>
#include <unordered_map>
#include <string>
#include <algorithm>

namespace vr {
// Render-thread only. Keep the exact view alive, including its mip range
// and format. No pointer identity is used for mutable resources, even if
// their view and contents appeared to stay constant in previous frames.
class ImmutableImages {
    using View=ID3D11ShaderResourceView;
    struct Item {
        Microsoft::WRL::ComPtr<View> source;
        std::shared_ptr<TransientImage> image;
        size_t sourceBytes;
        bool referenced;
    };
    std::unordered_map<View*,Item> entries_;
    size_t bytes_{},sources_{},hits_{},saved_{},totalSaved_{},totalHits_{};
public:
    static constexpr size_t capacity=48ull<<20,sourceCapacity=384ull<<20;
    std::shared_ptr<TransientImage> find(View* view,size_t freeBytes=capacity) {
        const auto it=entries_.find(view);
        if(it==entries_.end()) return {};
        auto& item=it->second;
        if(!item.referenced) {
            if(item.image->pixels.size()>freeBytes) return {};
            ++hits_;++totalHits_;
            saved_+=item.image->pixels.size();
            totalSaved_+=item.image->pixels.size();
            item.referenced=true;
        }
        return item.image;
    }
    void add(View* view,const std::shared_ptr<TransientImage>& image) {
        if(!view || !image || !image->w || !image->h || image->pixels.empty() || entries_.size()>=1024 ||
           image->pixels.size()>capacity-bytes_) return;
        Microsoft::WRL::ComPtr<ID3D11Resource> resource;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        view->GetResource(&resource);
        if(!resource || FAILED(resource.As(&texture))) return;
        D3D11_TEXTURE2D_DESC d{};
        texture->GetDesc(&d);
        // A cube is kept as one stacked image of its six faces.
        if(d.Usage!=D3D11_USAGE_IMMUTABLE || d.ArraySize!=(image->cubeMips?6u:1u) || d.SampleDesc.Count!=1) return;
        // Bound retained source images separately. Include all mip levels,
        // even when only one smaller level is used in the headset.
        const auto blocks=[](UINT w,UINT h){return size_t((w+3)/4)*((h+3)/4);};
        size_t units=0;
        for(UINT i=0;i<d.MipLevels;++i) units+=blocks(std::max(1u,d.Width>>i),std::max(1u,d.Height>>i));
        const auto retained=std::max(units*image->pixels.size()/blocks(image->w,image->h),
                                     size_t(d.Width)*d.Height*image->pixels.size()/(size_t(image->w)*image->h)*2);
        if(retained>sourceCapacity-sources_) return;
        if(entries_.emplace(view,Item{view,image,retained,true}).second) {
            bytes_+=image->pixels.size();
            sources_+=retained;
        }
    }
    void advance() {
        for(auto it=entries_.begin();it!=entries_.end();) {
            if(it->second.referenced) {it->second.referenced=false;++it;continue;}
            bytes_-=it->second.image->pixels.size();
            sources_-=it->second.sourceBytes;
            it=entries_.erase(it);
        }
        saved_=hits_=0;
    }
    size_t hits() const {return hits_;}
    size_t saved() const {return saved_;}
    std::string report() const {
        return "Immutable images | hits "+std::to_string(hits_)+" | saved bytes "+std::to_string(saved_)+
            " | total hits "+std::to_string(totalHits_)+" | total saved bytes "+std::to_string(totalSaved_);
    }
};
}
