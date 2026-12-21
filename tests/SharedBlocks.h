#pragma once
#include "SharedLight.h"
#include "Material.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <unordered_map>
#include <unordered_set>

namespace vr {
inline std::atomic<bool> blockTransferEnabled{true};

// Microsoft, "Format Conversion Using Direct3D 10.1". Reinterpret a BC
// block as one UINT texel of identical bit width. No sampling, decoding,
// encoding or shader invocation. BC6H/7 stay on ordinary CPU staging.
inline UINT blockSize(DXGI_FORMAT view,DXGI_FORMAT source) {
    DXGI_FORMAT family;
    UINT size;
    switch(view) {
    case DXGI_FORMAT_BC1_UNORM: case DXGI_FORMAT_BC1_UNORM_SRGB: family=DXGI_FORMAT_BC1_TYPELESS;size=8;break;
    case DXGI_FORMAT_BC2_UNORM: case DXGI_FORMAT_BC2_UNORM_SRGB: family=DXGI_FORMAT_BC2_TYPELESS;size=16;break;
    case DXGI_FORMAT_BC3_UNORM: case DXGI_FORMAT_BC3_UNORM_SRGB: family=DXGI_FORMAT_BC3_TYPELESS;size=16;break;
    case DXGI_FORMAT_BC4_UNORM: case DXGI_FORMAT_BC4_SNORM: family=DXGI_FORMAT_BC4_TYPELESS;size=8;break;
    case DXGI_FORMAT_BC5_UNORM: case DXGI_FORMAT_BC5_SNORM: family=DXGI_FORMAT_BC5_TYPELESS;size=16;break;
    default: return 0;
    }
    return source==view || source==family ? size : 0;
}
struct BlockTicket {
    enum State { writing,ready,reading,done,failed };
    std::atomic<State> state{writing};
    std::shared_ptr<const LightHandle> handle;
    UINT stride{};
    DXGI_FORMAT format() const { return stride==8 ? DXGI_FORMAT_R16G16B16A16_UINT : DXGI_FORMAT_R32G32B32A32_UINT; }
};
// Predict each atlas independently. Count the rows that the ordinary
// mips would have occupied, including partial shelves and CPU spill.
// Upgrades never feed back into this estimate or enlarge the shared page.
struct BlockDetail {
    static constexpr UINT width=2048;
    std::array<UINT,513> ordinary{};
    UINT rows{},forecast{},upgradedRows{};
    size_t extra{};
    void next() noexcept {
        if(rows) forecast=std::max(rows,forecast*3/4);
        rows=upgradedRows=0;
        extra=0;
        ordinary={};
    }
    void observe(UINT w,UINT h) noexcept {
        auto& x=ordinary[h];
        if(!x || x+w>width) {x=0;rows+=h;}
        x+=w;
    }
    bool allow(UINT quality,UINT stride,UINT height,UINT used,UINT newRows,size_t increase) const noexcept {
        // Reserve the previous ordinary workload plus one 256-pixel shelf.
        // The first capture probes just one extra 512-pixel shelf per page.
        const UINT reserve=forecast ? std::max(rows,forecast)+64 : height-128;
        const size_t cap=size_t(quality==2 ? 6 : 3)*stride/8*(1u<<20);
        return quality && extra+increase<=cap && used+newRows+64<=height &&
               reserve+upgradedRows+newRows<=height;
    }
};
class BlockPublisher {
    // 16 MiB for BC1/4 and 48 MiB for BC2/3/5. Place equal-height
    // rectangles together so interleaved small mips do not waste rows.
    struct Page {
        ComPtr<ID3D11Texture2D> atlas;
        ComPtr<IDXGIKeyedMutex> mutex;
        std::shared_ptr<LightHandle> handle;
        std::shared_ptr<BlockTicket> active;
        struct Shelf {UINT x{},y{};};
        std::array<Shelf,513> shelves{};
        BlockDetail detail;
        UINT nextY{},mipCopies{};
        bool held{},attempted{},disabled{};
        ~Page() { cancel(); }
        void cancel() noexcept {
            if(!held) return;
            held=false;
            if(mutex->ReleaseSync(0)!=S_OK) disabled=true;
            active->state.store(BlockTicket::failed);
            active.reset();
        }
        void seal() {
            if(!held) return;
            held=false;
            const bool ok=mutex->ReleaseSync(1)==S_OK;
            active->state.store(ok?BlockTicket::ready:BlockTicket::failed);
            if(!ok) disabled=true;
        }
        bool enter(ID3D11Device* device,UINT stride) {
            if(held) {
                ComPtr<ID3D11Device> owner;
                atlas->GetDevice(&owner);
                return owner.Get()==device;
            }
            if(disabled || attempted) return false;
            attempted=true;
            auto ticket=std::make_shared<BlockTicket>();
            ticket->stride=stride;
            UINT64 key=0;
            if(active) {
                auto state=active->state.load();
                if(state==BlockTicket::failed) disabled=true;
                if(disabled || state==BlockTicket::reading) return false;
                if(state==BlockTicket::ready) {
                    if(active.use_count()!=1) return false;
                    key=1; // fully filtered batch, no receiver
                }
            }
            ComPtr<ID3D11Device> owner;
            if(atlas) atlas->GetDevice(&owner);
            if(owner.Get()!=device) {
                auto address=std::make_shared<LightHandle>();
                try { address->adapter=adapterId(device); } catch(...) { disabled=true;return false; }
                D3D11_TEXTURE2D_DESC d{};
                d.Width=address->width=BlockDetail::width;
                d.Height=address->height=stride==8 ? 1024 : 1536;
                d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
                d.Format=ticket->format();
                d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
                d.MiscFlags=D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX|D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
                ComPtr<IDXGIResource1> shared;
                if(device->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0 ||
                   FAILED(device->CreateTexture2D(&d,nullptr,&atlas)) || FAILED(atlas.As(&mutex)) ||
                   FAILED(atlas.As(&shared)) || FAILED(shared->CreateSharedHandle(nullptr,
                        DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE,nullptr,&address->value)) ||
                   !address->value) { disabled=true;return false; }
                handle=std::move(address);
                active.reset();
                key=0;
            }
            if(mutex->AcquireSync(key,0)!=S_OK) return false;
            ticket->handle=handle;
            active=std::move(ticket);
            nextY=mipCopies=0;shelves={};
            held=true;
            return true;
        }
        void sharpen(const D3D11_TEXTURE2D_DESC& d,UINT quality,UINT& level,TransientImage& image) {
            // image.level is relative to the bound SRV. Never access a
            // sharper mip outside it, even when the resource contains one.
            if(!quality || !level || !image.level || image.w>256 || image.h>256) return;
            const UINT w=d.Width>>(level-1),h=d.Height>>(level-1);
            if((w|h)&3u || w>512 || h>512) return;
            const auto& row=shelves[h/4];
            const auto addedRows=(!row.x || row.x+w/4>handle->width) ? h/4 : 0u;
            const auto pitch=w/4*active->stride;
            const size_t increase=size_t(pitch)*(h/4)-size_t(image.pitch)*(image.h/4);
            if(!detail.allow(quality,active->stride,handle->height,nextY,addedRows,increase)) return;
            // The shelf check guarantees append succeeds. Exactly one
            // CopySubresourceRegion is issued, just as for the baseline.
            detail.upgradedRows+=addedRows;
            detail.extra+=increase;
            --level;
            --image.level;
            image.w=w;image.h=h;image.pitch=pitch;
        }
        bool append(ID3D11DeviceContext* ctx,ID3D11Texture2D* source,UINT level,TransientImage& image,UINT mip=0) {
            const UINT w=(image.w>>mip)/4,h=(image.h>>mip)/4;
            auto& row=shelves[h];
            if(!row.x || row.x+w>handle->width) {
                if(nextY+h>handle->height) return false;
                // Never grow the page. Leave space for the predicted
                // ordinary workload before accepting another shelf.
                if(mip) {
                    const UINT future=std::max(detail.rows,detail.forecast)-detail.rows;
                    if(nextY+h+future+64>handle->height) return false;
                    detail.upgradedRows+=h;
                }
                row={0,nextY};
                nextY+=h;
            }
            if(!mip) {
                image.blocks=active;
                image.blockX=row.x;
                image.blockY=row.y;
                image.tailCount=0;
            } else {
                image.blockTail[image.tailCount++]={uint16_t(row.x),uint16_t(row.y)};
                ++mipCopies;
            }
            // Source is a whole, aligned BC mip. Destination coordinates
            // count UINT texels, one for each source block.
            ctx->CopySubresourceRegion(atlas.Get(),0,row.x,row.y,0,source,level+mip,nullptr);
            row.x+=w;
            return true;
        }
    };
    std::array<Page,2> pages_;
    size_t count_{},bytes_{},fallback_{};
public:
    BlockPublisher()=default;
    BlockPublisher(const BlockPublisher&)=delete;
    BlockPublisher& operator=(const BlockPublisher&)=delete;
    bool stage(ID3D11DeviceContext* ctx,ID3D11Texture2D* source,UINT level,TransientImage& image,UINT quality=0,
               UINT viewEnd=0,UINT maxTail=5) {
        if(!blockTransferEnabled.load(std::memory_order_relaxed) || !ctx || !source || image.blocks ||
           image.light || image.pendingCopy || !image.pixels.empty() ||
           !image.w || !image.h || (image.w|image.h)&3u || image.w>2048 || image.h>2048 ||
           ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
        D3D11_TEXTURE2D_DESC d{};
        source->GetDesc(&d);
        const auto stride=blockSize(image.format,d.Format);
        if(!stride || image.pitch!=image.w/4*stride || d.ArraySize!=1 || d.SampleDesc.Count!=1 ||
           d.MiscFlags || d.CPUAccessFlags || !(d.BindFlags&D3D11_BIND_SHADER_RESOURCE) ||
           level>=d.MipLevels || (d.Width>>level)!=image.w || (d.Height>>level)!=image.h) return false;
        ComPtr<ID3D11Device> device,owner;
        ctx->GetDevice(&device);
        source->GetDevice(&owner);
        if(owner.Get()!=device.Get()) return false;
        auto& page=pages_[stride==8?0:1];
        page.detail.observe(image.w/4,image.h/4);
        if(count_>=2048 || !page.enter(device.Get(),stride)) {
            ++fallback_; return false;
        }
        page.sharpen(d,quality,level,image);
        if(!page.append(ctx,source,level,image)) {++fallback_;return false;}
        // Keep the game's own prefiltered colours and masks. Mips below
        // the SRV, or with a partial BC block, are never copied. Under
        // pressure a shorter chain is valid and leaves the base intact.
        for(UINT mip=1;mip<=maxTail && mip<=image.blockTail.size() && level+mip<std::min(viewEnd,d.MipLevels) &&
                         page.mipCopies<384;++mip) {
            const UINT w=image.w>>mip,h=image.h>>mip;
            if(!w || !h || (w|h)&3u || !page.append(ctx,source,level,image,mip)) break;
        }
        ++count_;
        bytes_+=image.blockBytes();
        return true;
    }
    void seal() { for(auto& page:pages_) page.seal(); }
    void cancel() noexcept { for(auto& page:pages_) page.cancel(); }
    void next() {
        seal();
        for(auto& page:pages_) {page.attempted=false;page.detail.next();}
        count_=bytes_=fallback_=0;
    }
    void clear() {
        cancel();
        next();
        for(auto& page:pages_) page={};
    }
    size_t count() const {return count_;}
    size_t bytes() const {return bytes_;}
    size_t fallback() const {return fallback_;}
};
struct BlockTexture {
    ComPtr<ID3D11Texture2D> surface;
    ComPtr<ID3D11ShaderResourceView> view;
    uint64_t key{};
    unsigned last{};
    size_t size{};
};
struct BlockViews {
    struct Record {
        std::shared_ptr<const TransientImage> image;
        std::shared_ptr<BlockTexture> texture;
    };
    std::vector<Record> tiles;
    size_t bytes{},reuses{},failures{};
    double ms{};
};
class BlockReader {
    struct Page {
        std::shared_ptr<const LightHandle> opened;
        ComPtr<ID3D11Texture2D> atlas;
        ComPtr<IDXGIKeyedMutex> mutex;
        bool acquire(ID3D11Device* device,const BlockTicket& ticket) {
            const auto& handle=ticket.handle;
            if(!handle || !handle->value) return false;
            if(opened!=handle) {
                try { if(!sameAdapter(adapterId(device),handle->adapter)) return false; }
                catch(...) { return false; }
                ComPtr<ID3D11Device1> newer;
                ComPtr<ID3D11Texture2D> surface;
                ComPtr<IDXGIKeyedMutex> keyed;
                if(FAILED(device->QueryInterface(IID_PPV_ARGS(&newer))) ||
                   FAILED(newer->OpenSharedResource1(handle->value,IID_PPV_ARGS(&surface))) ||
                   FAILED(surface.As(&keyed))) return false;
                D3D11_TEXTURE2D_DESC d{};
                surface->GetDesc(&d);
                if(d.Format!=ticket.format() || d.Width!=handle->width || d.Height!=handle->height ||
                   d.ArraySize!=1 || d.MipLevels!=1 || d.SampleDesc.Count!=1) return false;
                atlas=surface;mutex=keyed;opened=handle;
            }
            return mutex->AcquireSync(1,0)==S_OK;
        }
    };
    ComPtr<ID3D11Device> device_;
    std::array<Page,2> pages_;
    // Private surfaces recycle only after every draw list and pending
    // worker releases its lease. All GPU work uses the same XR context.
    using Tile=std::shared_ptr<BlockTexture>;
    std::vector<Tile> pool_;
    std::unordered_map<uint64_t,std::vector<size_t>> available_;
    size_t retained_{};
    unsigned serial_{};
    void begin(ID3D11Device* device) {
        if(device_.Get()!=device) { pages_={};pool_.clear();retained_=0;device_=device; }
        ++serial_;
        available_.clear();
        for(size_t i=0;i<pool_.size();) {
            auto& tile=pool_[i];
            if(tile.use_count()==1) {
                if(serial_-tile->last>4) {
                    retained_-=tile->size;
                    if(i+1<pool_.size()) tile.swap(pool_.back());
                    pool_.pop_back();
                    continue;
                }
                available_[tile->key].push_back(i);
            }
            ++i;
        }
    }
    Tile allocate(const TransientImage& t,size_t& reuses) {
        const auto key=uint64_t(t.tailCount)<<48|uint64_t(t.format)<<32|uint64_t(t.w)<<16|t.h;
        auto& free=available_[key];
        if(!free.empty()) {
            auto tile=pool_[free.back()];
            free.pop_back();
            tile->last=serial_;
            ++reuses;
            return tile;
        }
        auto tile=std::make_shared<BlockTexture>();
        D3D11_TEXTURE2D_DESC d{};
        d.Width=t.w;d.Height=t.h;d.Format=t.format;
        d.ArraySize=d.SampleDesc.Count=1;d.MipLevels=1+t.tailCount;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        if(FAILED(device_->CreateTexture2D(&d,nullptr,&tile->surface)) ||
           FAILED(device_->CreateShaderResourceView(tile->surface.Get(),nullptr,&tile->view))) return {};
        tile->key=key;
        tile->size=t.blockBytes();
        tile->last=serial_;
        if(tile->size+retained_<=160u*1024*1024 && pool_.size()<6144) {
            retained_+=tile->size;
            pool_.push_back(tile);
        }
        return tile;
    }
public:
    BlockViews read(ID3D11Device* device,ID3D11DeviceContext* ctx,const std::vector<std::shared_ptr<TransientImage>>& images) {
        BlockViews views;
        if(images.empty()) return views;
        const auto start=std::chrono::steady_clock::now();
        ComPtr<ID3D11Device> owner;
        if(ctx) ctx->GetDevice(&owner);
        if(!device || owner.Get()!=device || ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE || images.size()>2048) {
            views.failures=images.size();return views;
        }
        begin(device);
        views.tiles.reserve(images.size());
        std::array<std::shared_ptr<BlockTicket>,2> tickets{};
        for(const auto& image:images) {
            if(!image || !image->blocks) {++views.failures;continue;}
            const auto& t=*image;
            const auto& ticket=t.blocks;
            const auto& handle=ticket->handle;
            const auto stride=blockSize(t.format,t.format);
            if(!stride || stride!=ticket->stride || !handle || !t.w || !t.h || (t.w|t.h)&3u ||
               t.w>2048 || t.h>2048 || t.pitch!=t.w/4*stride ||
               t.blockX>handle->width || t.w/4>handle->width-t.blockX ||
               t.blockY>handle->height || t.h/4>handle->height-t.blockY) {++views.failures;continue;}
            bool valid=t.tailCount<=t.blockTail.size();
            for(UINT mip=1;valid && mip<=t.tailCount;++mip) {
                const auto b=t.blockTail[mip-1];
                const UINT w=t.w>>mip,h=t.h>>mip;
                valid=w && h && !((w|h)&3u) && b.x+w/4<=handle->width && b.y+h/4<=handle->height;
            }
            if(!valid) {++views.failures;continue;}
            auto& group=tickets[stride==8?0:1];
            if(!group) group=ticket;
            if(group!=ticket || ticket->state.load()!=BlockTicket::ready) {++views.failures;continue;}
            auto tile=allocate(t,views.reuses);
            if(!tile) {++views.failures;continue;}
            views.tiles.push_back({image,std::move(tile)});
        }
        for(unsigned i=0;i<2;++i) if(tickets[i]) {
            auto& ticket=*tickets[i];
            auto expected=BlockTicket::ready;
            if(!ticket.state.compare_exchange_strong(expected,BlockTicket::reading)) {
                for(auto& record:views.tiles) if(record.image->blocks==tickets[i]) record.texture.reset();
                continue;
            }
            auto& page=pages_[i];
            bool ok=page.acquire(device,ticket);
            if(ok) {
                for(const auto& record:views.tiles) if(record.image->blocks==tickets[i]) {
                    const auto& t=*record.image;
                    const D3D11_BOX box{t.blockX,t.blockY,0,t.blockX+t.w/4,t.blockY+t.h/4,1};
                    ctx->CopySubresourceRegion(record.texture->surface.Get(),0,0,0,0,page.atlas.Get(),0,&box);
                    for(UINT mip=1;mip<=t.tailCount;++mip) {
                        const auto b=t.blockTail[mip-1];
                        const D3D11_BOX source{b.x,b.y,0,b.x+(t.w>>mip)/4,b.y+(t.h>>mip)/4,1};
                        ctx->CopySubresourceRegion(record.texture->surface.Get(),mip,0,0,0,page.atlas.Get(),0,&source);
                    }
                }
                ok=page.mutex->ReleaseSync(0)==S_OK;
            }
            if(!ok) for(auto& record:views.tiles) if(record.image->blocks==tickets[i]) record.texture.reset();
            ticket.state.store(ok?BlockTicket::done:BlockTicket::failed);
        }
        for(const auto& r:views.tiles) {
            if(r.texture) views.bytes+=r.texture->size;
            else ++views.failures;
        }
        views.ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        return views;
    }
};
}
