#pragma once
#include "SharedLight.h"
#include "BlockTicket.h"
#ifdef GW2VR_TEST_BLOCK_DELTA
#include "BlockDelta.h"
#ifdef GW2VR_TEST_SOURCE_VERSIONS
#include "ResidentFeed.h"
#include "ReceiptCheck.h"
#endif
#endif
#include "../src/TransferBudget.h"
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
    // A separate band at the end of each allocation holds late surface
    // maps (4/8 MiB). It shares the existing ticket, lock and handoff.
    // Neither band contributes to the other's packing forecast.
    static constexpr UINT colourRows(UINT stride) {return stride==8 ? 1024 : 1536;}
    static constexpr UINT normalRows=256;
    struct Page {
        ComPtr<ID3D11Texture2D> atlas;
        ComPtr<IDXGIKeyedMutex> mutex;
        std::shared_ptr<LightHandle> handle;
        std::shared_ptr<BlockTicket> active;
#ifdef GW2VR_TEST_SOURCE_VERSIONS
        std::shared_ptr<const ResidentFeed> acknowledged;
#endif
#ifdef GW2VR_TEST_BLOCK_DELTA
        ImmutableBlocks fixed;
#endif
        struct Shelf {UINT x{},y{};};
        std::array<Shelf,513> shelves{};
        std::array<Shelf,65> normals{};
        BlockDetail detail;
        UINT nextY{},normalY{},mipCopies{},fieldX{},fieldY{};
        bool held{},attempted{},disabled{};
        ~Page() { cancel(); }
        void cancel() noexcept {
            if(!held) return;
#ifdef GW2VR_TEST_SOURCE_VERSIONS
            acknowledged.reset();
#endif
#ifdef GW2VR_TEST_BLOCK_DELTA
            fixed.clear();
#endif
            held=false;
            if(mutex->ReleaseSync(0)!=S_OK) disabled=true;
            active->state.store(BlockTicket::failed);
            active.reset();
        }
        void seal() {
            if(!held) return;
#ifdef GW2VR_TEST_SOURCE_VERSIONS
            // Only the individual referenced images have to stay pinned.
            acknowledged.reset();
#endif
            held=false;
            const bool ok=mutex->ReleaseSync(1)==S_OK;
#ifdef GW2VR_TEST_BLOCK_DELTA
            fixed.seal(ok);
#endif
            active->state.store(ok?BlockTicket::ready:BlockTicket::failed);
            if(!ok) disabled=true;
        }
        bool enter(ID3D11Device* device,UINT stride,DXGI_FORMAT field=DXGI_FORMAT_UNKNOWN,UINT index=0) {
            if(held) {
                ComPtr<ID3D11Device> owner;
                atlas->GetDevice(&owner);
                return owner.Get()==device && active->field==field && active->page==index;
            }
            if(disabled || attempted) return false;
            attempted=true;
            auto ticket=std::make_shared<BlockTicket>();
            ticket->stride=stride;
            ticket->field=field;ticket->page=index;
            UINT64 key=0;
            if(active) {
                auto state=active->state.load();
                if(state==BlockTicket::failed) {
                    disabled=true;
#ifdef GW2VR_TEST_BLOCK_DELTA
                    fixed.clear();
#endif
                }
                if(disabled || state==BlockTicket::reading) return false;
                if(state==BlockTicket::ready) {
                    if(active.use_count()!=1) return false;
                    key=1; // fully filtered batch, no receiver
                }
            }
            ComPtr<ID3D11Device> owner;
            if(atlas) atlas->GetDevice(&owner);
            if(owner.Get()!=device || !handle || handle->format!=ticket->format()) {
#ifdef GW2VR_TEST_BLOCK_DELTA
                fixed.clear();
#endif
                auto address=std::make_shared<LightHandle>();
                try { address->adapter=adapterId(device); } catch(...) { disabled=true;return false; }
                D3D11_TEXTURE2D_DESC d{};
                d.Width=address->width=BlockDetail::width;
                d.Height=address->height=ticket->colour() ? BlockTicket::maxColour :
                    field!=DXGI_FORMAT_UNKNOWN ? BlockTicket::extent : colourRows(stride)+normalRows;
                d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
                d.Format=address->format=ticket->format();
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
            if(mutex->AcquireSync(key,0)!=S_OK) {
#ifdef GW2VR_TEST_BLOCK_DELTA
                fixed.clear();
#endif
                return false;
            }
            ticket->handle=handle;
#ifdef GW2VR_TEST_SOURCE_VERSIONS
            if(active && active->state.load()==BlockTicket::done)
                acknowledged=std::move(active->reply);
            else acknowledged.reset();
#endif
            active=std::move(ticket);
            nextY=mipCopies=fieldX=fieldY=0;shelves={};
            normalY=colourRows(stride);normals={};
            held=true;
            return true;
        }
        bool appendField(ID3D11DeviceContext* ctx,ID3D11Texture2D* source,TransientImage& t) {
            const bool wrap=fieldX+t.w>handle->width;
            const UINT x=wrap ? 0:fieldX,y=wrap ? nextY:fieldY;
            if(y+t.h>handle->height) return false;
            // A render target may be rewritten between consecutive draws
            // using the same SRV. Always issue the copy at this draw.
            ctx->CopySubresourceRegion(atlas.Get(),0,x,y,0,source,0,nullptr);
            t.blocks=active;t.blockX=x;t.blockY=y;
            fieldX=x+t.w;fieldY=y;nextY=std::max(nextY,y+t.h);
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
            if(!detail.allow(quality,active->stride,colourRows(active->stride),nextY,addedRows,increase)) return;
            // The shelf check guarantees append succeeds. Exactly one
            // CopySubresourceRegion is issued, just as for the baseline.
            detail.upgradedRows+=addedRows;
            detail.extra+=increase;
            --level;
            --image.level;
            image.w=w;image.h=h;image.pitch=pitch;
        }
        bool append(ID3D11DeviceContext* ctx,ID3D11Texture2D* source,UINT level,TransientImage& image,UINT mip,bool normal) {
            const UINT w=(image.w>>mip)/4,h=(image.h>>mip)/4;
            if(normal && h>=normals.size()) return false;
            auto& row=normal?normals[h]:shelves[h];
            auto& cursor=normal?normalY:nextY;
            const UINT end=normal?handle->height:colourRows(active->stride);
            if(!row.x || row.x+w>handle->width) {
                if(cursor+h>end) return false;
                // Never grow the page. Leave space for the predicted
                // ordinary workload before accepting another shelf.
                if(mip && !normal) {
                    const UINT future=std::max(detail.rows,detail.forecast)-detail.rows;
                    if(cursor+h+future+64>end) return false;
                    detail.upgradedRows+=h;
                }
                row={0,cursor};
                cursor+=h;
            }
            if(!mip) {
                image.blocks=active;
                image.blockX=row.x;
                image.blockY=row.y;
                image.tailCount=0;
            } else {
                image.blockTail[image.tailCount++]={uint16_t(row.x),uint16_t(row.y)};
                if(!normal) ++mipCopies;
            }
            // Source is a whole, aligned BC mip. Destination coordinates
            // count UINT texels, one for each source block.
            if(ctx)ctx->CopySubresourceRegion(atlas.Get(),0,row.x,row.y,0,source,level+mip,nullptr);
            row.x+=w;
            return true;
        }
    };
    std::array<Page,2> pages_;
#ifdef GW2VR_TEST_BLOCK_DELTA
    std::array<BlockDelta,2> delta_;
    std::array<std::unique_ptr<Page>,2> prior_;
    // On entry the last published atlas has just been reacquired, untouched.
    // Keep it under the producer key while writing the other one. Packing
    // forecasts stay on the logical page. A missing key is never waited on.
    void rotate(size_t i,ID3D11Device* device,UINT stride) noexcept {
        auto& old=prior_[i];
        auto& page=pages_[i];
        if(switches::compareBlocks.on() && bcDelta.pair.load())try {
            if(!old) { delta_[i].clear();old=std::make_unique<Page>(); }
            old->attempted=false;
            if(old->enter(device,stride)) {
                std::swap(old->atlas,page.atlas);
                std::swap(old->mutex,page.mutex);
                std::swap(old->handle,page.handle);
                std::swap(old->active,page.active);
                old->fixed.swap(page.fixed);
                return;
            }
        } catch(...) {}
        if(old) {old.reset();delta_[i].clear();}
    }
#endif
    std::array<std::unique_ptr<Page>,BlockTicket::texelPages> fields_;
    size_t fieldCount_{},fieldBytes_{};
    size_t count_{},bytes_{},fallback_{};
public:
    BlockPublisher()=default;
    BlockPublisher(const BlockPublisher&)=delete;
    BlockPublisher& operator=(const BlockPublisher&)=delete;
    bool stageField(ID3D11DeviceContext* ctx,ID3D11Texture2D* source,TransientImage& t) {
        if(!ctx || !source || ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE || !BlockTicket::transferable(t.format) ||
           t.blocks || t.light || t.normals || t.pendingCopy || !t.pixels.empty() ||
           t.tailCount || t.cubeMips || t.level || !t.w || !t.h ||
           t.w>BlockDetail::width || t.h>BlockTicket::extent || t.pitch!=t.w*4 || fieldCount_>=BlockTicket::maxFields) return false;
        D3D11_TEXTURE2D_DESC d{};
        source->GetDesc(&d);
        if(d.Width!=t.w || d.Height!=t.h || d.Format!=t.format || d.ArraySize!=1 || d.MipLevels!=1 ||
           d.SampleDesc.Count!=1 || d.SampleDesc.Quality || d.CPUAccessFlags || d.Usage!=D3D11_USAGE_DEFAULT ||
           d.MiscFlags || d.BindFlags!=(D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET)) return false;
        ComPtr<ID3D11Device> device,owner;
        ctx->GetDevice(&device);
        source->GetDevice(&owner);
        if(device.Get()!=owner.Get()) return false;
        for(UINT i=0;i<BlockTicket::fields;++i) {
            auto& page=fields_[i];
            if(!page) page=std::make_unique<Page>();
            if(!page->enter(device.Get(),4,t.format,i)) continue;
            if(!page->appendField(ctx,source,t)) continue;
            ++fieldCount_;
            fieldBytes_+=size_t(t.pitch)*t.h;
            return true;
        }
        return false;
    }
    bool stageColour(ID3D11DeviceContext* ctx,ID3D11Texture2D* source,UINT level,TransientImage& t,UINT viewEnd) {
        // One copy per original mip, across the same keyed hand-off as BC
        // textures. Only copy authored levels from this view. Never generate
        // normals, alpha or refraction masks by averaging arbitrary colours.
        const auto format=BlockTicket::colourFormat(t.format);
        if(!blockTransferEnabled.load(std::memory_order_relaxed) || !ctx || !source ||
           !t.fourByteColour() || count_>=BlockTicket::maxBlocks ||
           t.blocks || t.light || t.normals || t.pendingCopy || !t.pixels.empty() ||
           t.tailCount || t.cubeMips || t.w<2 || t.h<2 || t.pitch!=4*t.w ||
           t.w>BlockTicket::maxColour || t.h>BlockTicket::maxColour ||
           ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
        D3D11_TEXTURE2D_DESC d{};source->GetDesc(&d);
        if(BlockTicket::colourFormat(d.Format)!=format || d.MiscFlags || d.CPUAccessFlags || d.ArraySize!=1 ||
           d.SampleDesc.Count!=1 || d.BindFlags!=D3D11_BIND_SHADER_RESOURCE || d.Usage!=D3D11_USAGE_DEFAULT ||
           level>=d.MipLevels || level+1>=std::min(viewEnd,d.MipLevels) ||
           (d.Width>>level)!=t.w || (d.Height>>level)!=t.h || t.level>level) return false;
        ComPtr<ID3D11Device> device,owner;
        ctx->GetDevice(&device);source->GetDevice(&owner);
        if(device.Get()!=owner.Get()) return false;
        const UINT slot=BlockTicket::fields+(format==DXGI_FORMAT_R8G8B8A8_UNORM);
        auto& page=fields_[slot];
        if(!page) page=std::make_unique<Page>();
        if(!page->enter(device.Get(),4,format,slot)) return false;
        // Place a column of smaller levels to the right of the base. The
        // column is strictly shorter than the base, including odd extents.
        const UINT x=page->fieldX;
        if(x+t.w+t.w/2>page->handle->width || page->mipCopies>=32) return false;
        ctx->CopySubresourceRegion(page->atlas.Get(),0,x,0,0,source,level,nullptr);
        t.blocks=page->active;t.blockX=x;t.blockY=0;
        UINT y=0;
        for(UINT mip=1;mip<=t.blockTail.size() && level+mip<std::min(viewEnd,d.MipLevels) &&
            (t.w>>mip) && (t.h>>mip) && page->mipCopies<32;++mip) {
            ctx->CopySubresourceRegion(page->atlas.Get(),0,x+t.w,y,0,source,level+mip,nullptr);
            t.blockTail[t.tailCount++]={uint16_t(x+t.w),uint16_t(y)};
            y+=t.h>>mip;
            ++page->mipCopies;
        }
        page->fieldX=x+t.w+t.w/2;
        bytes_+=t.blockBytes();
        ++count_;
        return true;
    }
    bool stage(ID3D11DeviceContext* ctx,ID3D11Texture2D* source,UINT level,TransientImage& image,UINT quality=0,
               UINT viewEnd=0,UINT maxTail=5,bool late=false) {
        return publish(ctx,source,level,image,quality,viewEnd,maxTail,false,late);
    }
    bool stageNormal(ID3D11DeviceContext* ctx,ID3D11Texture2D* source,UINT level,TransientImage& image,UINT viewEnd) {
        if(image.w>256 || image.h>256 || viewEnd<=level) return false;
        return publish(ctx,source,level,image,0,viewEnd,1,true);
    }
#ifdef GW2VR_TEST_SOURCE_VERSIONS
    bool stageTracked(ID3D11DeviceContext* ctx,ID3D11Texture2D* source,UINT level,TransientImage& image,
                      UINT end,const ResidentFeed& feed,SourceRevision revision) {
        return publish(ctx,source,level,image,0,end,5,false,false,&feed,revision);
    }
#ifndef GW2VR_TEST_WRITES
    bool stageRevision(ID3D11DeviceContext* ctx,ID3D11Texture2D* source,UINT level,TransientImage& image,
                       UINT end,SourceRevision revision) {
        return publish(ctx,source,level,image,0,end,5,false,false,nullptr,revision);
    }
#endif
#endif
private:
    bool publish(ID3D11DeviceContext* ctx,ID3D11Texture2D* source,UINT level,TransientImage& image,UINT quality,
                 UINT viewEnd,UINT maxTail,bool normal,bool late=false
#ifdef GW2VR_TEST_SOURCE_VERSIONS
                 ,const ResidentFeed* feed=nullptr,SourceRevision revision={}
#endif
                 ) {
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
        if(!normal) page.detail.observe(image.w/4,image.h/4);
#ifdef GW2VR_TEST_BLOCK_DELTA
        const bool first=!page.held;
#endif
        if(count_>=BlockTicket::maxBlocks || !page.enter(device.Get(),stride)) {
            ++fallback_; return false;
        }
        auto* writer=ctx;
#ifdef GW2VR_TEST_BLOCK_DELTA
        if(first)rotate(stride==8?0:1,device.Get(),stride);
        BlockCopyPredicate copies(ctx,true);
#ifdef GW2VR_TEST_SOURCE_VERSIONS
        // Plan exactly the same shelf and tail placements, even on a hit.
        const bool tracked=!feed && copies.safe() && !switches::compareBlocks.on() &&
                           bcDelta.references.load(std::memory_order_relaxed);
#ifdef GW2VR_TEST_WRITES
        if(tracked && !revision)revision=texture::version(ctx,source,d,stride);
#endif
        if((tracked && revision) || (feed && copies.safe() && !switches::compareBlocks.on()))writer=nullptr;
#endif
        // Plan all the levels before checking the previous coordinates.
        if(copies.safe() && d.Usage==D3D11_USAGE_IMMUTABLE &&
           bcDelta.immutable.load(std::memory_order_relaxed))writer=nullptr;
#endif
        page.sharpen(d,quality,level,image);
        if(!page.append(writer,source,level,image,0,normal)) {++fallback_;return false;}
        // Keep the game's own prefiltered colours and masks. Mips below
        // the SRV, or with a partial BC block, are never copied. Under
        // pressure a shorter chain is valid and leaves the base intact.
        for(UINT mip=1;mip<=maxTail && mip<=image.blockTail.size() && level+mip<std::min(viewEnd,d.MipLevels) &&
                         (normal || page.mipCopies<(late?416u:384u));++mip) {
            const UINT w=image.w>>mip,h=image.h>>mip;
            if(!w || !h || (w|h)&3u || !page.append(writer,source,level,image,mip,normal)) break;
        }
        ++count_;
#ifdef GW2VR_TEST_BLOCK_DELTA
#ifdef GW2VR_TEST_SOURCE_VERSIONS
        if(tracked) {
            if(revision && ResidentFeed::send(page.acknowledged.get(),revision,level,image,true)) {
                bcDelta.referenced+=1+image.tailCount;bcDelta.referencedBytes+=image.blockBytes();
                bytes_+=image.blockBytes();
                return true;
            }
            bcDelta.sent+=1+image.tailCount;bcDelta.sentBytes+=image.blockBytes();
        }
        if(!writer && feed && feed->offer(revision,level,image)) {
            bytes_+=image.blockBytes();
            return true;
        }
#endif
        if(!writer && !page.fixed.reuse(source,d,level,stride,image)) {
            ctx->CopySubresourceRegion(page.atlas.Get(),0,image.blockX,image.blockY,0,source,level,nullptr);
            for(UINT i=0;i<image.tailCount;++i) {
                const auto b=image.blockTail[i];
                ctx->CopySubresourceRegion(page.atlas.Get(),0,b.x,b.y,0,source,level+i+1,nullptr);
            }
        }
        if(copies.safe() && switches::compareBlocks.on()) {
            delta_[stride==8?0:1].record(source,level,image
#ifdef GW2VR_TEST_WRITES
                ,texture::version(ctx,source,d,stride)
#endif
                );
        }
#endif
        bytes_+=image.blockBytes();
        return true;
    }
public:
    void resolveDeltas([[maybe_unused]] ID3D11DeviceContext* ctx) noexcept {
#ifdef GW2VR_TEST_BLOCK_DELTA
        for(auto& d:delta_)d.resolve(ctx);
#endif
    }
    void seal([[maybe_unused]] ID3D11DeviceContext* ctx=nullptr) {
#ifdef GW2VR_TEST_BLOCK_DELTA
        for(size_t i=0;i<pages_.size();++i) {
            auto& p=pages_[i];
            if(p.held)delta_[i].seal(ctx,p.atlas.Get(),*p.active,prior_[i]?prior_[i]->atlas.Get():nullptr);
        }
#endif
        for(auto& page:pages_) page.seal();
        for(auto& page:fields_) if(page) page->seal();
    }
    void cancel() noexcept {
#ifdef GW2VR_TEST_BLOCK_DELTA
        for(size_t i=0;i<pages_.size();++i)if(pages_[i].held) {
            if(switches::compareBlocks.on())++bcDelta.cancelled;
            delta_[i].clear();prior_[i].reset();
        }
#endif
        for(auto& page:pages_) page.cancel();
        for(auto& page:fields_) if(page) page->cancel();
    }
    void next() {
        seal();
        for(auto& page:pages_) {page.attempted=false;page.detail.next();}
        for(auto& page:fields_) if(page) page->attempted=false;
        fieldCount_=fieldBytes_=0;
        count_=bytes_=fallback_=0;
    }
    void clear() {
        cancel();
#ifdef GW2VR_TEST_BLOCK_DELTA
        for(auto& d:delta_)d.clear();
        prior_={};
#endif
        next();
        for(auto& page:pages_) page={};
        fields_={};
    }
    size_t count() const {return count_;}
    size_t fieldCount() const {return fieldCount_;}
    size_t fieldBytes() const {return fieldBytes_;}
    size_t bytes() const {return bytes_;}
    size_t fallback() const {return fallback_;}
};
struct BlockTexture {
    ComPtr<ID3D11Texture2D> surface;
    ComPtr<ID3D11ShaderResourceView> view;
    uint64_t key{};
    unsigned last{},nextFree{};
    size_t size{};
    bool field{};
};
struct BlockViews {
    struct Record {
        std::shared_ptr<const TransientImage> image;
        std::shared_ptr<BlockTexture> texture;
#ifdef GW2VR_TEST_BLOCK_DELTA
        uint64_t version{};
        bool resident{};
#endif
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
    std::array<Page,2+BlockTicket::texelPages> pages_;
#ifdef GW2VR_TEST_SOURCE_VERSIONS
    std::array<ReceiptCheck,2> verifier_;
#endif
    // Private surfaces recycle only after every draw list and pending
    // worker releases its lease. All GPU work uses the same XR context.
    using Tile=std::shared_ptr<BlockTexture>;
#ifdef GW2VR_TEST_BLOCK_DELTA
    // One imported generation per lane. The producer never holds an
    // eye-device COM object. Missing or skipped versions are full copies.
    std::unordered_map<uint64_t,Tile> resident_,next_;
    std::array<Page,2> alternate_;
#endif
    std::vector<Tile> pool_;
    // Index plus one, zero ends the list. A separate vector per format
    // and size used to grow from scratch for every single import.
    std::unordered_map<uint64_t,unsigned> available_;
    size_t retained_{},fieldRetained_{};
    size_t limit_{};
    unsigned serial_{};
    void begin(ID3D11Device* device) {
#ifdef GW2VR_TEST_SOURCE_VERSIONS
        if(device_.Get()!=device)verifier_={};
#endif
#ifdef GW2VR_TEST_BLOCK_DELTA
        next_.clear();
        if(device_.Get()!=device || !bcDelta.pair.load())alternate_={};
        if(device_.Get()!=device || !switches::compareBlocks.on()) resident_.clear();
#endif
        if(device_.Get()!=device) { pages_={};pool_.clear();retained_=fieldRetained_=0;device_=device; }
        ++serial_;
        const bool extra=TransferBudget::extra.load(std::memory_order_relaxed);
        limit_=size_t(extra?TransferBudget::expanded:TransferBudget::ordinary)<<20;
        available_.clear();
        for(size_t i=0;i<pool_.size();) {
            auto& tile=pool_[i];
            const bool free=tile.use_count()==1;
            if((!tile->field && retained_>limit_) ||
               (free && serial_-tile->last>(extra && !tile->field?12u:4u))) {
                // Shedding our reference never takes a texture away from
                // a draw list that is still using it.
                (tile->field?fieldRetained_:retained_)-=tile->size;
                if(i+1<pool_.size()) tile.swap(pool_.back());
                pool_.pop_back();
                continue;
            }
            if(free) {
                auto& first=available_[tile->key];
                tile->nextFree=first;
                first=unsigned(i+1);
            } else {
                // A long lease is not idle time. Start aging storage
                // only once the final draw has released the texture.
                tile->last=serial_;
            }
            ++i;
        }
    }
    Tile allocate(const TransientImage& t,size_t& reuses) {
        const auto key=uint64_t(t.blocks->colour())<<63|uint64_t(t.tailCount)<<48|uint64_t(t.format)<<32|uint64_t(t.w)<<16|t.h;
        if(auto it=available_.find(key);it!=available_.end() && it->second) {
            auto tile=pool_[it->second-1];
            it->second=tile->nextFree;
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
        tile->field=t.blocks->field!=DXGI_FORMAT_UNKNOWN && !t.blocks->colour();
        tile->size=tile->field ? size_t(t.pitch)*t.h : t.blockBytes();
        tile->last=serial_;
        auto& bytes=tile->field?fieldRetained_:retained_;
        // Two complete alternating field batches. Leave the compressed
        // pool's allowance intact, including during long head turns.
        if(tile->size+bytes<=(tile->field?(128u<<20):limit_) && pool_.size()<6336) {
            bytes+=tile->size;
            pool_.push_back(tile);
        }
        return tile;
    }
public:
#ifdef GW2VR_TEST_SOURCE_VERSIONS
    bool resolveProofs(ID3D11DeviceContext* ctx) noexcept {
        bool ready=true;
        for(auto& proof:verifier_)if(!proof.resolve(ctx))ready=false;
        return ready;
    }
#endif
    BlockViews read(ID3D11Device* device,ID3D11DeviceContext* ctx,const std::vector<std::shared_ptr<TransientImage>>& images) {
        BlockViews views;
        if(images.empty()) return views;
        const auto start=std::chrono::steady_clock::now();
        ComPtr<ID3D11Device> owner;
        if(ctx) ctx->GetDevice(&owner);
        if(!device || owner.Get()!=device || ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE ||
           images.size()>BlockTicket::maxBlocks+BlockTicket::maxFields) {
            views.failures=images.size();return views;
        }
        // Keep the two independent budgets even for an invalid batch.
        if(images.size()>BlockTicket::maxFields) {
            const size_t fields=std::count_if(images.begin(),images.end(),[](const auto& t) {
                return t && t->blocks && t->blocks->field!=DXGI_FORMAT_UNKNOWN && !t->blocks->colour();
            });
            if(fields>BlockTicket::maxFields || images.size()-fields>BlockTicket::maxBlocks) {
                views.failures=images.size();return views;
            }
        }
        begin(device);
#ifdef GW2VR_TEST_SOURCE_VERSIONS
        resolveProofs(ctx);
#endif
        views.tiles.reserve(images.size());
        std::array<std::shared_ptr<BlockTicket>,2+BlockTicket::texelPages> tickets{};
        for(const auto& image:images) {
            if(!image || !image->blocks) {++views.failures;continue;}
            const auto& t=*image;
            const auto& ticket=t.blocks;
            const auto& handle=ticket->handle;
            const bool field=ticket->field!=DXGI_FORMAT_UNKNOWN;
            const UINT scale=field?1:4,stride=field?4:blockSize(t.format,t.format);
            if(ticket->colour() && (ticket->page>=BlockTicket::texelPages || !t.tailCount ||
               !t.fourByteColour() || BlockTicket::colourFormat(t.format)!=ticket->field ||
               t.w>BlockTicket::maxColour || t.h>BlockTicket::maxColour ||
               t.cubeMips || t.light || t.normals || !t.pixels.empty() || t.pendingCopy)) {++views.failures;continue;}
            if(field && !ticket->colour() && (!BlockTicket::transferable(t.format) || ticket->field!=t.format ||
               ticket->page>=BlockTicket::fields || t.tailCount || t.cubeMips || t.level ||
               t.light || t.normals || !t.pixels.empty() || t.pendingCopy)) {++views.failures;continue;}
            if(!stride || stride!=ticket->stride || !handle || !t.w || !t.h || ((t.w|t.h)&(scale-1)) ||
               t.w>2048 || t.h>2048 || t.pitch!=t.w/scale*stride ||
               t.blockX>handle->width || t.w/scale>handle->width-t.blockX ||
               t.blockY>handle->height || t.h/scale>handle->height-t.blockY) {++views.failures;continue;}
            bool valid=t.tailCount<=t.blockTail.size();
            for(UINT mip=1;valid && mip<=t.tailCount;++mip) {
                const auto b=t.blockTail[mip-1];
                const UINT w=t.w>>mip,h=t.h>>mip;
                valid=w && h && !((w|h)&(scale-1)) && b.x<=handle->width && w/scale<=handle->width-b.x &&
                      b.y<=handle->height && h/scale<=handle->height-b.y;
            }
            if(!valid) {++views.failures;continue;}
            auto& group=tickets[field?ticket->page+2:stride==8?0:1];
            if(!group) group=ticket;
            if(group!=ticket || ticket->state.load()!=BlockTicket::ready) {++views.failures;continue;}
#ifdef GW2VR_TEST_SOURCE_VERSIONS
            if(auto& proof=ticket->bindings;proof && !proof->verify) {
                auto it=proof->slots.find(BlockMarks::origin(t));
                if(it!=proof->slots.end() && it->second.pin) {
                    auto& hit=it->second;
                    ComPtr<ID3D11Device> eyeDevice;
                    hit.pin->surface->GetDevice(&eyeDevice);
                    // The region was intentionally not written. On a bad
                    // lease reject this packet instead of reading old data.
                    if(device!=eyeDevice.Get() || !hit.key.matches({hit.key.source,hit.key.level,
                                t.w,t.h,t.tailCount,t.format})) {++views.failures;continue;}
                    views.tiles.push_back({image,hit.pin,0,true});
                    ++views.reuses;
                    continue;
                }
            }
#endif
#ifdef GW2VR_TEST_BLOCK_DELTA
            const auto version=BlockMarks::version(t);
            if(version) {
                auto previous=resident_.find(version);
                if(previous!=resident_.end()) {
                    views.tiles.push_back({image,previous->second,version,true});
                    ++views.reuses;
                    continue;
                }
            }
#endif
            auto tile=allocate(t,views.reuses);
            if(!tile) {++views.failures;continue;}
            views.tiles.push_back({image,std::move(tile)});
#ifdef GW2VR_TEST_BLOCK_DELTA
            views.tiles.back().version=version;
#endif
        }
        for(unsigned i=0;i<tickets.size();++i) if(tickets[i]) {
            auto& ticket=*tickets[i];
            auto expected=BlockTicket::ready;
            if(!ticket.state.compare_exchange_strong(expected,BlockTicket::reading)) {
                for(auto& record:views.tiles) if(record.image->blocks==tickets[i]) record.texture.reset();
                continue;
            }
            auto& page=pages_[i];
#ifdef GW2VR_TEST_BLOCK_DELTA
            if(i<alternate_.size() && bcDelta.pair.load() && page.opened!=ticket.handle)
                std::swap(page,alternate_[i]);
#endif
            bool ok=page.acquire(device,ticket);
            if(ok) {
#ifdef GW2VR_TEST_BLOCK_DELTA
                BlockCopyPredicate copies(i<2?ctx:nullptr,false);
#ifdef GW2VR_TEST_SOURCE_VERSIONS
                if(i<2 && ticket.bindings && ticket.bindings->verify && copies.safe())
                    verifier_[i].submit(device,ctx,page.atlas.Get(),ticket,views);
#endif
#endif
                for(auto& record:views.tiles) if(record.image->blocks==tickets[i]) {
                    const auto& t=*record.image;
#ifdef GW2VR_TEST_BLOCK_DELTA
                    if(!copies.safe())record.version=0;
                    if(record.resident)continue;
#endif
                    const UINT scale=ticket.field!=DXGI_FORMAT_UNKNOWN ? 1:4;
                    const D3D11_BOX box{t.blockX,t.blockY,0,t.blockX+t.w/scale,t.blockY+t.h/scale,1};
                    ctx->CopySubresourceRegion(record.texture->surface.Get(),0,0,0,0,page.atlas.Get(),0,&box);
                    for(UINT mip=1;mip<=t.tailCount;++mip) {
                        const auto b=t.blockTail[mip-1];
                        const D3D11_BOX source{b.x,b.y,0,b.x+(t.w>>mip)/scale,b.y+(t.h>>mip)/scale,1};
                        ctx->CopySubresourceRegion(record.texture->surface.Get(),mip,0,0,0,page.atlas.Get(),0,&source);
                    }
                }
                ok=page.mutex->ReleaseSync(0)==S_OK;
            }
            if(!ok) for(auto& record:views.tiles) if(record.image->blocks==tickets[i]) record.texture.reset();
#ifdef GW2VR_TEST_SOURCE_VERSIONS
            ResidentFeed::answer(ticket,views,ok && bcDelta.unpredicate.load(std::memory_order_relaxed));
#endif
            ticket.state.store(ok?BlockTicket::done:BlockTicket::failed);
        }
#ifdef GW2VR_TEST_BLOCK_DELTA
        unsigned long long hits=0,saved=0,copies=0;
        for(const auto& r:views.tiles)if(r.texture && r.version) {
            if(r.resident) {++hits;saved+=r.texture->size;copies+=1+r.image->tailCount;}
            next_.emplace(r.version,r.texture);
        } else if(r.texture && r.resident) bcDelta.imported+=1+r.image->tailCount;
        resident_.swap(next_);next_.clear();
        bcDelta.hits+=hits;bcDelta.saved+=saved;bcDelta.copies+=copies;
#endif
        for(const auto& r:views.tiles) {
            if(r.texture) views.bytes+=r.texture->size;
            else ++views.failures;
        }
        views.ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        return views;
    }
};
}
