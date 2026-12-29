#pragma once
#include "ResidentFeed.h"

namespace vr {
// Verification only. Render the full, ordinary copy, then compare the
// proposed eye-device texture to the actual game transfer. A direct
// block copy into an integer texture avoids sampling, colour conversion
// and the ambiguity of two BC encodings producing the same colour.
class ReceiptCheck {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> candidate_;
    std::vector<BlockDiff::Rect> rows_;
    BlockDiff diff_;
    UINT count_{};
    size_t bytes_{};
public:
    bool resolve(ID3D11DeviceContext* ctx,bool replace=false) noexcept {
        if(!count_)return true;
        std::array<UINT,BlockTicket::maxBlocks> changed{};
        if(diff_.poll(ctx,changed)) {
            bcDelta.proofChecked+=count_;
            bcDelta.proofWrong+=std::count_if(changed.begin(),changed.begin()+count_,[](auto v){return v!=0;});
            bcDelta.proofBytes+=bytes_;
        } else if(replace)bcDelta.proofLate+=count_;
        else return false;
        count_=0;bytes_=0;
        return true;
    }
    template<class Views>
    void submit(ID3D11Device* device,ID3D11DeviceContext* ctx,ID3D11Texture2D* atlas,
                const BlockTicket& ticket,const Views& views) noexcept try {
        resolve(ctx,true);
        if(!ticket.bindings || !ticket.bindings->verify)return;
        D3D11_TEXTURE2D_DESC d{};
        atlas->GetDesc(&d);
        if(!candidate_) {
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.MiscFlags=0;
            if(FAILED(device->CreateTexture2D(&d,nullptr,&candidate_))) {++bcDelta.proofFailed;return;}
        }
        rows_.clear();
        UINT id{};
        size_t bytes=0;
        for(const auto& record:views.tiles) {
            const auto& t=*record.image;
            if(t.blocks.get()!=&ticket)continue;
            const auto it=ticket.bindings->slots.find(BlockMarks::origin(t));
            if(it==ticket.bindings->slots.end() || !it->second.pin)continue;
            const auto& tile=it->second.pin;
            if(id==BlockTicket::maxBlocks || !tile->surface || !record.texture || record.resident ||
               tile==record.texture || tile->size!=t.blockBytes()) {++bcDelta.proofFailed;return;}
            Microsoft::WRL::ComPtr<ID3D11Device> owner;
            tile->surface->GetDevice(&owner);
            D3D11_TEXTURE2D_DESC source{};tile->surface->GetDesc(&source);
            if(owner.Get()!=device || source.Width!=t.w || source.Height!=t.h ||
               source.Format!=t.format || source.MipLevels!=t.tailCount+1) {++bcDelta.proofFailed;return;}
            for(UINT i=0;i<=t.tailCount;++i) {
                const UINT x=i?t.blockTail[i-1].x:t.blockX,y=i?t.blockTail[i-1].y:t.blockY;
                ctx->CopySubresourceRegion(candidate_.Get(),0,x,y,0,tile->surface.Get(),i,nullptr);
                rows_.push_back({x,y,x,y,(t.w>>i)/4,(t.h>>i)/4,id});
            }
            ++id;bytes+=t.blockBytes();
        }
        if(!id)return;
        if(!diff_.submitPair(ctx,candidate_.Get(),nullptr,{}) ||
           !diff_.submitPair(ctx,atlas,candidate_.Get(),rows_)) {++bcDelta.proofFailed;return;}
        count_=id;bytes_=bytes;bcDelta.proofIssued+=id;
    } catch(...) {++bcDelta.proofFailed;count_=0;bytes_=0;}
};
} // namespace vr
