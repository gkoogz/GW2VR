#pragma once
#include "Bridge.h"
#ifdef GW2VR_TEST_POST_COST
#include "PostCost.h"
#endif
#include <d3d11_2.h>
#include <dxgi1_2.h>
#include <stdexcept>
#if defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_TEST_STREAM_CANCEL)
#include <chrono>
#include <mutex>
#endif

namespace vr {
inline std::atomic<bool> streamTransferEnabled{true};
// The D3D11.2 CopyTiles operation translates between a linear buffer and
// a locally tiled texture. A regular NT keyed texture connects the devices.
// Each device owns a separate tile pool and one permanent complete mapping.
// No shader, draw or compute dispatch runs on the producer context.
struct StreamHandle {
    HANDLE value{};
    UINT capacity{};
    LUID adapter{};
    StreamHandle()=default;
    StreamHandle(const StreamHandle&)=delete;
    StreamHandle& operator=(const StreamHandle&)=delete;
    ~StreamHandle() { if(value) CloseHandle(value); }
};
struct StreamTicket {
    enum State {writing,fresh,reading,done,failed};
    std::atomic<State> state{writing};
    std::shared_ptr<const StreamHandle> handle;
    UINT bytes{};
};
namespace tiled {
constexpr UINT maxBytes=64*1024*1024, rowBytes=1024*1024;
// Reopening a single-row pool returned shifted or stale bytes on the
// development adapter. Small payloads remain valid in larger pools.
constexpr bool validCapacity(UINT bytes) noexcept {
    return bytes>rowBytes && bytes<=maxBytes && bytes%rowBytes==0;
}
constexpr UINT shareFlags=D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX|D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
constexpr auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
inline D3D11_TEXTURE2D_DESC descriptor(UINT capacity) {
    D3D11_TEXTURE2D_DESC d{};
    d.Width=2048;
    d.Height=capacity/rowBytes*128;
    d.Format=format;
    d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
    d.MiscFlags=shareFlags;
    return d;
}
struct LocalTiles {
    ComPtr<ID3D11Buffer> pool;
    ComPtr<ID3D11Texture2D> texture;
    bool create(ID3D11Device* dev,ID3D11DeviceContext2* ctx,UINT capacity) {
        ComPtr<ID3D11Device2> newer;
        if(FAILED(dev->QueryInterface(IID_PPV_ARGS(&newer)))) return false;
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=capacity;
        d.MiscFlags=D3D11_RESOURCE_MISC_TILE_POOL;
        auto tex=descriptor(capacity);
        tex.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        tex.MiscFlags=D3D11_RESOURCE_MISC_TILED;
        if(FAILED(dev->CreateBuffer(&d,nullptr,&pool)) ||
           FAILED(dev->CreateTexture2D(&tex,nullptr,&texture))) return false;
        D3D11_PACKED_MIP_DESC packed{};
        D3D11_TILE_SHAPE shape{};
        UINT count{};
        newer->GetResourceTiling(texture.Get(),&count,&packed,&shape,nullptr,0,nullptr);
        if(count!=capacity/65536 || packed.NumPackedMips || shape.WidthInTexels!=128 ||
           shape.HeightInTexels!=128 || shape.DepthInTexels!=1) return false;
        const UINT zero=0;
        return SUCCEEDED(ctx->UpdateTileMappings(texture.Get(),1,nullptr,nullptr,pool.Get(),1,nullptr,
                                                &zero,nullptr,D3D11_TILE_MAPPING_NO_OVERWRITE));
    }
    void transfer(ID3D11DeviceContext2* ctx,ID3D11Buffer* linear,ID3D11Texture2D* shared,
                  UINT bytes,bool encode) const {
        const auto rows=(bytes+rowBytes-1)/rowBytes;
        const D3D11_BOX box{0,0,0,2048,rows*128,1};
        const D3D11_TILED_RESOURCE_COORDINATE origin{};
        D3D11_TILE_REGION_SIZE region{};
        region.NumTiles=rows*16;
        region.bUseBox=TRUE;
        region.Width=16;
        region.Height=UINT16(rows);
        region.Depth=1;
        if(encode) {
            ctx->CopyTiles(texture.Get(),&origin,&region,linear,0,
                           D3D11_TILE_COPY_LINEAR_BUFFER_TO_SWIZZLED_TILED_RESOURCE);
            ctx->CopySubresourceRegion(shared,0,0,0,0,texture.Get(),0,&box);
        } else {
            ctx->CopySubresourceRegion(texture.Get(),0,0,0,0,shared,0,&box);
            ctx->CopyTiles(texture.Get(),&origin,&region,linear,0,
                           D3D11_TILE_COPY_SWIZZLED_TILED_RESOURCE_TO_LINEAR_BUFFER);
        }
    }
};
} // namespace tiled

class StreamPublisher {
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext2> ctx_;
    ComPtr<ID3D11Buffer> linear_;
    ID3D11DeviceContext* sourceContext_{};
    ComPtr<ID3D11Texture2D> shared_;
    tiled::LocalTiles local_;
    ComPtr<IDXGIKeyedMutex> mutex_;
    std::shared_ptr<StreamHandle> handle_;
    std::shared_ptr<StreamTicket> active_;
    // There is one game-context writer. A transition may request cancellation
    // while the driver is copying. Only the owner of the active operation may
    // release the keyed mutex or clear its ticket. Never wait on a driver call.
    enum class Phase { idle, open, copying, cancelling, closing };
    std::atomic<Phase> phase_{Phase::idle};
    bool disabled_{};
    void abandon() noexcept {
        if(mutex_->ReleaseSync(0)!=S_OK) disabled_=true;
        active_.reset();
        phase_.store(Phase::idle);
    }
    bool create(ID3D11Device* dev,ID3D11DeviceContext* ctx,UINT capacity) {
        auto handle=std::make_shared<StreamHandle>();
        handle->capacity=capacity;
        try { handle->adapter=adapterId(dev); } catch(...) { return false; }
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=capacity;
        d.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        ComPtr<ID3D11Buffer> linear;
        ComPtr<ID3D11Texture2D> shared;
        auto desc=tiled::descriptor(capacity);
        tiled::LocalTiles local;
        ComPtr<IDXGIResource1> share;
        ComPtr<IDXGIKeyedMutex> mutex;
        ComPtr<ID3D11DeviceContext2> context;
        if(!supported(dev) || FAILED(ctx->QueryInterface(IID_PPV_ARGS(&context))) ||
           FAILED(dev->CreateBuffer(&d,nullptr,&linear)) || !local.create(dev,context.Get(),capacity) ||
           FAILED(dev->CreateTexture2D(&desc,nullptr,&shared)) || FAILED(shared.As(&mutex)) ||
           FAILED(shared.As(&share)) || FAILED(share->CreateSharedHandle(nullptr,
               DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE,nullptr,&handle->value)) ||
           !handle->value) return false;
        local_=std::move(local);
        shared_=std::move(shared);
        linear_=std::move(linear);
        sourceContext_=ctx;
        mutex_=std::move(mutex);
        device_=dev;
        ctx_=std::move(context);
        handle_=std::move(handle);
        active_.reset();
        return true;
    }
public:
    StreamPublisher()=default;
    StreamPublisher(const StreamPublisher&)=delete;
    StreamPublisher& operator=(const StreamPublisher&)=delete;
    ~StreamPublisher(){ cancel(); }
    static bool supported(ID3D11Device* dev) {
        D3D11_FEATURE_DATA_D3D11_OPTIONS1 options{};
        return dev && SUCCEEDED(dev->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS1,&options,sizeof(options))) &&
               options.TiledResourcesTier>=D3D11_TILED_RESOURCES_TIER_1;
    }
    bool begin(ID3D11DeviceContext* ctx,UINT capacity) {
        if(phase_.load()!=Phase::idle || disabled_ || !ctx || !tiled::validCapacity(capacity) ||
           ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
        ComPtr<ID3D11Device> device;
        ctx->GetDevice(&device);
        UINT64 key=0;
        if(active_) {
            const auto state=active_->state.load();
            if(state==StreamTicket::failed) {disabled_=true;return false;}
            if(state==StreamTicket::reading || state==StreamTicket::writing) return false;
            if(state==StreamTicket::fresh) {
                if(active_.use_count()!=1) return false;
                key=1;
            }
        }
        if(!shared_ || sourceContext_!=ctx || device_.Get()!=device.Get() || handle_->capacity!=capacity) {
            if(!create(device.Get(),ctx,capacity)) {disabled_=true;return false;}
            key=0;
        }
        auto next=std::make_shared<StreamTicket>();
        next->handle=handle_;
        if(mutex_->AcquireSync(key,0)!=S_OK) return false;
        active_=std::move(next);
        phase_.store(Phase::open);
        return true;
    }
private:
    bool copyRange(ID3D11DeviceContext* ctx,ID3D11Buffer* source,UINT first,UINT bytes,UINT& at) {
        if(ctx!=sourceContext_ || !source || !bytes) return false;
        at=(active_->bytes+15u)&~15u;
        D3D11_BUFFER_DESC d{};
        source->GetDesc(&d);
        if(!(d.BindFlags&D3D11_BIND_VERTEX_BUFFER) || d.MiscFlags || first>d.ByteWidth ||
           bytes>d.ByteWidth-first || at>handle_->capacity || bytes>handle_->capacity-at) return false;
        ComPtr<ID3D11Device> owner;
        source->GetDevice(&owner);
        if(owner!=device_) return false;
        const D3D11_BOX box{first,0,0,first+bytes,1,1};
        ctx->CopySubresourceRegion(linear_.Get(),0,at,0,0,source,0,&box);
#ifdef GW2VR_TEST_STREAM_CANCEL
        if(afterCopy) afterCopy(*this);
#endif
        active_->bytes=at+bytes;
        return true;
    }
public:
#ifdef GW2VR_TEST_STREAM_CANCEL
    void (*afterCopy)(StreamPublisher&){};
#endif
    bool append(ID3D11DeviceContext* ctx,ID3D11Buffer* source,UINT first,UINT bytes,UINT& offset) {
        Phase expected=Phase::open;
        if(!phase_.compare_exchange_strong(expected,Phase::copying)) return false;
        UINT at{};
        const bool copied=copyRange(ctx,source,first,bytes,at);
        expected=Phase::copying;
        if(!phase_.compare_exchange_strong(expected,Phase::open)) {
            abandon();
            return false;
        }
        if(!copied) return false;
        offset=at;
        return true;
    }
    std::shared_ptr<StreamTicket> seal(ID3D11DeviceContext* ctx) {
        Phase expected=Phase::open;
        if(ctx!=sourceContext_ || !phase_.compare_exchange_strong(expected,Phase::closing)) return {};
        if(!active_->bytes) {abandon();return {};}
        local_.transfer(ctx_.Get(),linear_.Get(),shared_.Get(),active_->bytes,true);
#ifdef GW2VR_TEST_POST_COST
        PostCost::Scope streamKey(PostCost::SealKey);
#endif
        if(mutex_->ReleaseSync(1)!=S_OK) {
            active_->state=StreamTicket::failed;
            disabled_=true;
            phase_.store(Phase::idle);
            return {};
        }
        active_->state=StreamTicket::fresh;
        phase_.store(Phase::idle);
        return active_;
    }
    void cancel() noexcept {
        auto p=phase_.load();
        while(p==Phase::open || p==Phase::copying) {
            const auto next=p==Phase::copying?Phase::cancelling:Phase::closing;
            if(phase_.compare_exchange_strong(p,next)) {
                if(next==Phase::closing) abandon();
                return;
            }
        }
    }
};

inline ComPtr<ID3D11Buffer> streamDestination(ID3D11Device* dev,UINT bytes) {
    D3D11_BUFFER_DESC d{};
    d.ByteWidth=bytes;
    d.BindFlags=D3D11_BIND_VERTEX_BUFFER;
    ComPtr<ID3D11Buffer> result;
    if(FAILED(dev->CreateBuffer(&d,nullptr,&result))) return {};
    return result;
}
#if defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_TEST_STREAM_CANCEL)
// One speculative, empty VB. The helper never owns a ticket, opens a shared
// handle, touches a context or takes a key. A late allocation is expendable.
class StreamPrebuild {
public:
    struct Request {
        std::weak_ptr<StreamTicket> ticket;
        UINT bytes{};
        explicit Request(const std::shared_ptr<StreamTicket>& source={}) {
            if(!source || source->state!=StreamTicket::fresh || !source->handle ||
               !tiled::validCapacity(source->handle->capacity) || !source->bytes ||
               source->bytes>source->handle->capacity) return;
            ticket=source;
            bytes=source->bytes;
        }
    };
private:
    std::mutex lock_;
    Request ready_;
    ID3D11Device* device_{};
    ComPtr<ID3D11Buffer> buffer_;
public:
    // Single producer. Release any stale allocation before creating another.
    void prepare(ID3D11Device* dev,const Request& request) {
        if(!dev || !request.bytes || request.ticket.expired()) return;
        ComPtr<ID3D11Buffer> stale;
        {
            std::lock_guard guard(lock_);
            stale=std::move(buffer_);
        }
        stale.Reset();
        auto blank=streamDestination(dev,request.bytes);
        if(!blank || request.ticket.expired()) return;
        std::lock_guard guard(lock_);
        ready_=request;
        device_=dev;
        buffer_=std::move(blank);
    }
    // Never wait for preparation. Only the original ticket can use its VB.
    ComPtr<ID3D11Buffer> take(ID3D11Device* dev,const std::shared_ptr<StreamTicket>& ticket) {
        std::unique_lock guard(lock_,std::try_to_lock);
        if(!guard || !buffer_ || device_!=dev || !ticket || ready_.bytes!=ticket->bytes ||
           ready_.ticket.owner_before(ticket) || ticket.owner_before(ready_.ticket)) return {};
        return std::move(buffer_);
    }
};
#endif
class StreamReader {
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11Texture2D> shared_;
    tiled::LocalTiles local_;
    ComPtr<IDXGIKeyedMutex> mutex_;
    std::shared_ptr<const StreamHandle> opened_;
    ComPtr<ID3D11Buffer> scratch_;
    bool open(ID3D11Device* dev,ID3D11DeviceContext2* ctx,const std::shared_ptr<const StreamHandle>& handle) {
        if(opened_==handle && device_.Get()==dev) return true;
        try { if(!sameAdapter(handle->adapter,adapterId(dev))) return false; }
        catch(...) { return false; }
        ComPtr<ID3D11Device1> newer;
        ComPtr<ID3D11Texture2D> shared;
        ComPtr<IDXGIKeyedMutex> mutex;
        if(!StreamPublisher::supported(dev) || FAILED(dev->QueryInterface(IID_PPV_ARGS(&newer))) ||
           FAILED(newer->OpenSharedResource1(handle->value,IID_PPV_ARGS(&shared))) ||
           FAILED(shared.As(&mutex))) return false;
        D3D11_TEXTURE2D_DESC d{};
        shared->GetDesc(&d);
        const auto expected=tiled::descriptor(handle->capacity);
        if(d.Width!=expected.Width || d.Height!=expected.Height || d.Format!=expected.Format ||
           d.MipLevels!=1 || d.ArraySize!=1 || d.SampleDesc.Count!=1 ||
           !(d.MiscFlags&D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX)) return false;
        tiled::LocalTiles local;
        if(!local.create(dev,ctx,handle->capacity)) return false;
        D3D11_BUFFER_DESC linear{};
        linear.ByteWidth=handle->capacity;
        linear.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        ComPtr<ID3D11Buffer> scratch;
        if(FAILED(dev->CreateBuffer(&linear,nullptr,&scratch))) return false;
        local_=std::move(local);
        shared_=std::move(shared);
        mutex_=std::move(mutex);
        scratch_=std::move(scratch);
        opened_=handle;
        device_=dev;
        return true;
    }
public:
#if defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_TEST_STREAM_CANCEL)
    StreamPrebuild* prebuild{};
    struct { bool requested{},hit{}; unsigned long long createUs{}; } cost;
#endif
    // XR immediate context only. The single private VB survives later
    // publications and binds using offsets validated against ticket->bytes.
    ComPtr<ID3D11Buffer> copy(ID3D11Device* dev,ID3D11DeviceContext* ctx,
                             const std::shared_ptr<StreamTicket>& ticket) {
        if(!dev || !ctx || !ticket || !ticket->handle || !ticket->handle->value ||
           ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return {};
        auto expected=StreamTicket::fresh;
        if(!ticket->state.compare_exchange_strong(expected,StreamTicket::reading)) return {};
        auto fail=[&]{ticket->state=StreamTicket::failed;return ComPtr<ID3D11Buffer>{};};
        ComPtr<ID3D11Device> owner;
        ComPtr<ID3D11DeviceContext2> newer;
        ctx->GetDevice(&owner);
        const UINT capacity=ticket->handle->capacity;
        if(!ticket->bytes || ticket->bytes>capacity || !tiled::validCapacity(capacity) ||
           owner.Get()!=dev || FAILED(ctx->QueryInterface(IID_PPV_ARGS(&newer))) ||
           !open(dev,newer.Get(),ticket->handle)) return fail();
#if defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_TEST_STREAM_CANCEL)
        cost={};
        cost.requested=true;
        ComPtr<ID3D11Buffer> result;
        if(prebuild) result=prebuild->take(dev,ticket);
        cost.hit=bool(result);
        if(!result) {
            const auto start=std::chrono::steady_clock::now();
            result=streamDestination(dev,ticket->bytes);
            cost.createUs=std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now()-start).count();
        }
#else
        auto result=streamDestination(dev,ticket->bytes);
#endif
        if(!result || mutex_->AcquireSync(1,0)!=S_OK) return fail();
        // Keep the linear CopyTiles destination for the lifetime of the
        // import. Decoding straight into newly allocated VBs returned zeros
        // on repeated uploads on the test adapter. Freeze only the used span.
        local_.transfer(newer.Get(),scratch_.Get(),shared_.Get(),ticket->bytes,false);
        const D3D11_BOX box{0,0,0,ticket->bytes,1,1};
        ctx->CopySubresourceRegion(result.Get(),0,0,0,0,scratch_.Get(),0,&box);
        if(mutex_->ReleaseSync(0)!=S_OK) return fail();
        ticket->state=StreamTicket::done;
        return result;
    }
};
} // namespace vr
