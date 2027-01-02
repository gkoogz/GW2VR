#include "Bridge.h"
#include "HudHandoff.h"
#include "good_render.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace vr {
void check(HRESULT hr, const char* operation) {
    if (FAILED(hr)) {
        char msg[256];
        snprintf(msg, sizeof(msg), "%s (0x%08lX)", operation, static_cast<unsigned long>(hr));
        throw std::runtime_error(msg);
    }
}
LUID adapterId(ID3D11Device* device) {
    ComPtr<IDXGIDevice> dx;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC desc{};
    check(device->QueryInterface(IID_PPV_ARGS(&dx)), "Query DXGI device");
    check(dx->GetAdapter(&adapter), "Get game adapter");
    check(adapter->GetDesc(&desc), "Get adapter ID");
    return desc.AdapterLuid;
}
bool sameAdapter(LUID a, LUID b) {
    return a.LowPart == b.LowPart && a.HighPart == b.HighPart;
}

namespace {
using Texture = ComPtr<ID3D11Texture2D>;
constexpr uint64_t maxFrameAgeMs = 1000;

D3D11_TEXTURE2D_DESC descriptor(ID3D11Texture2D* tex) {
    D3D11_TEXTURE2D_DESC d{};
    tex->GetDesc(&d);
    return d;
}

// Panel pixels cover the whole client. Only open windows can use
// the lower copy, and world labels are clamped to their own boxes in
// HudDraw. Send a single bounding box around the active name rectangles
// in each direction. Give linear filtering a one-pixel guard.
void copyHud(ID3D11DeviceContext* c,ID3D11Texture2D* dst,ID3D11Texture2D* src,
             const HudFrame& f) noexcept {
    auto copy=[&](UINT l,UINT t,UINT r,UINT b) {
        const D3D11_BOX box{l,t,0,r,b,1};
        c->CopySubresourceRegion(dst,0,l,t,0,src,0,&box);
    };
    const UINT base=f.height+f.extraRows;
    copy(0,0,f.width,f.height);
    if(f.lowerWindow && f.extraRows){
        const auto a=f.windowArea();
        copy(a.l,a.t+f.extraRows,a.r,a.b+f.extraRows);
    }
    if(f.letterWidth && f.namePass)
        copy(0,base+f.nameRows,f.letterWidth,base+f.nameRows+f.letterRows);
    if(!f.namePass)return;
    UINT l=f.width,t=f.height,r=0,b=0;
    for(const auto& label:f.labels){
        if(!label.isolated || label.unseen || label.left>=label.right || label.top>=label.bottom ||
           label.right>f.width || label.bottom>f.height)continue;
        l=std::min(l,label.left);t=std::min(t,label.top);
        r=std::max(r,label.right);b=std::max(b,label.bottom);
    }
    if(l<r && t<b)copy(l?l-1:0,base+(t?t-1:0),std::min(r+1,f.width),base+std::min(b+1,f.height));
}

DXGI_FORMAT sdr(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8A8_UNORM;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

bool simple(const D3D11_TEXTURE2D_DESC& d) {
    return d.ArraySize == 1 && d.MipLevels == 1 && d.SampleDesc.Count == 1;
}

bool matches(ID3D11Texture2D* tex, ID3D11Device* device, const D3D11_TEXTURE2D_DESC& d) {
    if (!tex) return false;
    ComPtr<ID3D11Device> owner;
    tex->GetDevice(&owner);
    auto t = descriptor(tex);
    return owner.Get() == device && t.Width == d.Width && t.Height == d.Height && t.Format == d.Format;
}

Texture make(ID3D11Device* device, D3D11_TEXTURE2D_DESC d, bool shared) {
    d.Usage = D3D11_USAGE_DEFAULT;
    d.CPUAccessFlags = 0;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | (shared ? D3D11_BIND_RENDER_TARGET : 0u);
    d.MiscFlags = shared ? D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX : 0u;
    Texture tex;
    check(device->CreateTexture2D(&d, nullptr, &tex), "Create D3D11 frame copy");
    return tex;
}

struct Surface {
    Texture tex;
    ComPtr<IDXGIKeyedMutex> gate;
    HANDLE handle = nullptr; // Legacy DXGI handle, valid while the texture lives. No CloseHandle.
    void create(ID3D11Device* device, D3D11_TEXTURE2D_DESC d) {
        tex = make(device, d, true);
        check(tex.As(&gate), "Get producer keyed mutex");
        ComPtr<IDXGIResource> dx;
        check(tex.As(&dx), "Query shared texture");
        check(dx->GetSharedHandle(&handle), "Share game texture");
    }
    void open(ID3D11Device* device, HANDLE h) {
        check(device->OpenSharedResource(h, IID_PPV_ARGS(&tex)), "Open frame on XR GPU");
        check(tex.As(&gate), "Get consumer keyed mutex");
    }
};

// Theater: final, pre-HUD, linear depth, optional split HUD.
// True VR: just the pointer depth tile and the split HUD.
// True Depth: pre-HUD, full linear depth, optional split HUD.
// Game panels: final colour and optionally the matching stacked snapshots.
using Surfaces = std::array<Surface, 4>;
struct Locks {
    Surfaces& planes;
    size_t first=0,acquired=0;
    bool take(detail::TransferPlanes range) {
        first=acquired=range.first;
        while (acquired < range.last) {
            HRESULT hr = planes[acquired].gate->AcquireSync(0, 0);
            if (hr == WAIT_TIMEOUT) return false;
            if (hr != S_OK) throw std::runtime_error("Lost shared GPU frame. Restart VR.");
            ++acquired;
        }
        return true;
    }
    ~Locks() { while (acquired>first) planes[--acquired].gate->ReleaseSync(0); }
};
} // namespace

struct SharedFrames {
    Surfaces planes;
    FrameInfo info;
    std::shared_ptr<const HudFrame> hud;
    DrawCamera::Ticket registration;
    bool ready = false;
};
struct ReadState {
    std::weak_ptr<SharedFrames> generation,other;
    std::weak_ptr<const HudFrame> copiedHud;
    Surfaces input,alternate;
    std::array<Texture, 4> local;
    std::array<ComPtr<ID3D11ShaderResourceView>, 4> views;
};

void Bridge::onWorld(const good_render::Moment& m,const DrawCamera::Ticket& registration) {
    discardWorld();
    if (m.moment != good_render::MOMENT_WORLD_FINISHED || m.map || !m.camera ||
        !m.linear_depth || !m.context || !std::isfinite(m.z_far) || m.z_far <= 0) return;
    ComPtr<ID3D11RenderTargetView> target;
    m.context->OMGetRenderTargets(1, &target, nullptr);
    if (!target) return;
    ComPtr<ID3D11Resource> rgb, z;
    target->GetResource(&rgb);
    m.linear_depth->GetResource(&z);
    Texture color, depth;
    if (FAILED(rgb.As(&color)) || FAILED(z.As(&depth))) return;
    auto c = descriptor(color.Get()), d = descriptor(depth.Get());
    c.Format = sdr(c.Format);
    if (!simple(c) || !simple(d) || c.Format == DXGI_FORMAT_UNKNOWN ||
        (d.Format != DXGI_FORMAT_R32_FLOAT && d.Format != DXGI_FORMAT_R32_TYPELESS)) return;
    d.Format = DXGI_FORMAT_R32_FLOAT;
    ComPtr<ID3D11Device> device;
    m.context->GetDevice(&device);
    if (!matches(world_.Get(), device.Get(), c)) world_ = make(device.Get(), c, false);
    if (!matches(depth_.Get(), device.Get(), d)) depth_ = make(device.Get(), d, false);
    m.context->CopyResource(world_.Get(), color.Get());
    m.context->CopyResource(depth_.Get(), depth.Get());
    pendingLens_ = Lens::perspective(m.camera->fov, m.camera->aspect);
    // Render sampling scales the scene separately from the window. Keep
    // the projection's own aspect, allowing a pixel of rounding per axis.
    matchedRaster_=c.Width==d.Width && c.Height==d.Height && c.Width==m.width && c.Height==m.height &&
        pendingLens_.valid() && std::abs(double(c.Width)-double(c.Height)*m.camera->aspect)<=1.+m.camera->aspect;
    pendingCamera_ = *m.camera;
    pendingView_ = registration;
    pending_ = m.z_far;
    depthCamera_=pendingCamera_;depthLens_=pendingLens_;depthView_=registration;covered_=false;
}
bool Bridge::coverWorld(const good_render::Moment& m) {
    discardWorld();
    if(m.moment!=good_render::MOMENT_WORLD_FINISHED || m.map || !m.camera || !m.context ||
       !world_ || !depth_ || !std::isfinite(m.z_far) || m.z_far<=0) return false;
    ComPtr<ID3D11RenderTargetView> target;
    m.context->OMGetRenderTargets(1,&target,nullptr);
    if(!target) return false;
    ComPtr<ID3D11Resource> rgb;target->GetResource(&rgb);
    Texture color;
    if(FAILED(rgb.As(&color))) return false;
    ComPtr<ID3D11Device> device;m.context->GetDevice(&device);
    auto c=descriptor(color.Get());
    c.Format=sdr(c.Format);
    if(!simple(c) || !matches(world_.Get(),device.Get(),c)) return false;
    m.context->CopyResource(color.Get(),world_.Get());
    pendingLens_=Lens::perspective(m.camera->fov,m.camera->aspect);
    pendingCamera_=*m.camera;
    pending_=m.z_far;
    covered_=true;
    return true;
}

// Only when starting an automatic orbit. Compare the central drag area
// before and after the game's UI, from the same frame. Do not arm over a
// window, a missing scene, or a failed capture. No per-frame
// readback is needed once the camera responds.
bool Bridge::clearOrbitStart(ID3D11Texture2D* back,POINT* offset,OrbitSites* attempts) {
    if(offset) *offset={};
    if(!back || !world_ || !(pending_>0)) return false;
    auto b=descriptor(back),a=descriptor(world_.Get());
    if(!simple(a) || !simple(b) || a.Width<480 || a.Height<320 ||
       b.Width<480 || b.Height<320 || sdr(a.Format)==DXGI_FORMAT_UNKNOWN ||
       sdr(b.Format)==DXGI_FORMAT_UNKNOWN) return false;
    const bool scaled=a.Width!=b.Width || a.Height!=b.Height;
    if(a.Width>2*b.Width || a.Height>2*b.Height || b.Width>2*a.Width || b.Height>2*a.Height) return false;
    ComPtr<ID3D11Device> owner;world_->GetDevice(&owner);
    ComPtr<ID3D11Device> dev;back->GetDevice(&dev);
    if(owner.Get()!=dev.Get()) return false;
    ComPtr<ID3D11DeviceContext> c;dev->GetImmediateContext(&c);
    const UINT x=b.Width/2,y=b.Height/2;
    // Names, target bars and events often cover the exact center. Compare
    // the whole proposed press and its first motion at each alternate site.
    // Pack the samples before mapping so we wait for the GPU only once.
    const auto sites=OrbitSites::pattern(b.Width,b.Height);
    static_assert(OrbitSites::count<=32);
    const UINT count=offset?UINT(std::size(sites)):1u;
    // A maximized window may present a 1400-row scene on a 1440-row
    // desktop. Compare the same normalized rays in both grids. Include
    // the two neighboring texels needed to reproduce bilinear sampling.
    const UINT sw=scaled?(48*a.Width+b.Width-1)/b.Width+2:48;
    const UINT sh=scaled?(16*a.Height+b.Height-1)/b.Height+2:16;
    const float rx=float(a.Width)/b.Width,ry=float(a.Height)/b.Height;
    struct Tile {float u,v;};
    Tile tiles[OrbitSites::count]{};
    auto stage=[&](ID3D11Texture2D* source,D3D11_TEXTURE2D_DESC desc,Texture& out,bool scene) {
        const UINT w=scene?sw:48,h=scene?sh:16;
        desc.Width=w;desc.Height=h*count;desc.Format=sdr(desc.Format);
        desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        desc.BindFlags=desc.MiscFlags=0;
        if(!matches(out.Get(),dev.Get(),desc) && FAILED(dev->CreateTexture2D(&desc,nullptr,out.ReleaseAndGetAddressOf()))) return false;
        for(UINT i=0;i<count;++i) {
            UINT left=UINT(LONG(x)+sites[i].x)-24,top=UINT(LONG(y)+sites[i].y)-8;
            if(scene && scaled) {
                float u=(left+.5f)*rx-.5f,v=(top+.5f)*ry-.5f;
                left=UINT(u);top=UINT(v);
                if(left+w>a.Width || top+h>a.Height) return false;
                tiles[i]={u-left,v-top};
            }
            D3D11_BOX region{left,top,0,left+w,top+h,1};
            c->CopySubresourceRegion(out.Get(),0,0,h*i,0,source,0,&region);
        }
        return true;
    };
    auto& before=orbitBefore_;
    auto& after=orbitAfter_;
    if(!stage(world_.Get(),a,before,true) || !stage(back,b,after,false)) return false;
    D3D11_MAPPED_SUBRESOURCE first{},last{};
    if(FAILED(c->Map(before.Get(),0,D3D11_MAP_READ,0,&first))) return false;
    if(FAILED(c->Map(after.Get(),0,D3D11_MAP_READ,0,&last))) {c->Unmap(before.Get(),0);return false;}
    unsigned changed[OrbitSites::count]{};
    const bool swap=sdr(a.Format)!=sdr(b.Format);
    for(unsigned row=0;row<16*count;++row) {
        const auto tile=row/16;
        const float v=tiles[tile].v+(row%16)*ry;
        const UINT sy=UINT(v);
        auto p=static_cast<const BYTE*>(first.pData)+(sh*tile+sy)*first.RowPitch;
        auto q=static_cast<const BYTE*>(last.pData)+row*last.RowPitch;
        for(unsigned i=0;i<48;++i,q+=4) {
            const float u=tiles[tile].u+i*rx;
            const UINT sx=UINT(u);
            auto color=[&](UINT channel) {
                const BYTE* top=p+4*sx+channel;
                if(!scaled) return int(*top);
                const BYTE* bottom=top+first.RowPitch;
                float firstRow=top[0]+(top[4]-top[0])*(u-sx);
                float secondRow=bottom[0]+(bottom[4]-bottom[0])*(u-sx);
                return int(firstRow+(secondRow-firstRow)*(v-sy)+.5f);
            };
            if(std::abs(color(0)-q[swap?2:0])>3 || std::abs(color(1)-q[1])>3 ||
               std::abs(color(2)-q[swap?0:2])>3) ++changed[tile];
        }
    }
    c->Unmap(after.Get(),0);c->Unmap(before.Get(),0);
    unsigned clear=0;
    for(UINT i=0;i<count;++i) if(changed[i]<=4) clear|=1u<<i;
    const unsigned allowed=attempts?attempts->choose(clear):clear;
    for(UINT i=0;i<count;++i) if(allowed&(1u<<i)) {
        if(offset) *offset={sites[i].x,sites[i].y};
        return true;
    }
    return false;
}

bool Bridge::publish(ID3D11Texture2D* game, float x, float y, DeskDrag drag,bool mapped,PointerContact contact,
                     ViewMotion motion,GamePanel panel) {
    const auto pendingFar=std::exchange(pending_,0.f);
    const bool nativeDepth=motion.trueDepth && motion.nativePair;
    const float farPlane=nativeDepth && panel!=GamePanel::Ordinary ? 0.f : pendingFar;
    // Invalidate even when a paused headset still owns the preceding packet.
    const auto now=GetTickCount64();
    if ((hadWorld_ && !(farPlane>0)) || (previousMs_ && now-previousMs_>=maxFrameAgeMs))
        ++generation_;
    previousMs_=now;
    hadWorld_=farPlane>0;
    const auto display=desk_.present(drag,hadWorld_?pendingCamera_.front:nullptr,
                                     motion.confirmed,motion.turn,motion.mousePan);
    const auto deskYaw=display.angle;
    const auto hand=hadWorld_ && mapped && contact.z && x>=0 && x<1 && y>=0 && y<1
                    ? motion.grid:PointerGrid{};
    if(hand) pointer_.sample(now,generation_.load(),hand.x,hand.y,hand.width,hand.height);
    FrameInfo::Pivot pivot{};
    {
        std::lock_guard lock(poseLock_);
        hand_=hand;
        handEdge_=hand?pointer_.at(now):PointerFlash{};
        const auto sampled=CameraTrack::now();
        track_.record(generation_.load(),sampled,hadWorld_?pendingCamera_.position:nullptr,
                      deskYaw,x,y,motion.feet,now,pendingCamera_.front,display.pan);
        if(nativeDepth && hadWorld_ && motion.feet) {
            pivot.clock=track_.sourceClock();
            std::copy_n(motion.feet,3,pivot.feet);
            if(matchedRaster_ && !covered_)
                pivot.sweep=sweep_.record(generation_.load(),sampled,pivot.clock,pendingCamera_.position,
                                          pendingCamera_.front,pivot.feet);
            else sweep_.clear();
        } else sweep_.clear();
    }
    flatFrames_=hadWorld_ ? 0u : (flatFrames_<90 ? flatFrames_+1 : 90);
    const bool matched=nativeDepth && hadWorld_ && matchedRaster_ && !covered_;
    // The very first full copy can be busy before the reader has a
    // camera-only packet. Announce that path before taking the writer lock.
    fullNative_.store(matched,std::memory_order_release);
    std::unique_lock guard(lock_, std::try_to_lock);
    if(!guard) { ++skipped; return false; }
    // A queued crop and a queued full world have different plane layouts.
    // Neither is a valid fallback after switching between those modes.
    if(slot_ && slot_->ready && slot_->info.cameraOnly && slot_->info.trueDepth!=matched) {
        slot_->ready=false;
        if(standby_)standby_->ready=false;
    }
    const bool pending=slot_ && slot_->ready;
    // Under load an entire newly decoded label frame can expire behind an
    // older one. Bound supersession to one newer True VR layout. Never
    // displace a click-only packet, flat screen or previous generation.
    if(pending && (!motion.nativePair || !hadWorld_ || panel!=GamePanel::Ordinary ||
        !slot_->info.cameraOnly || slot_->info.generation!=generation_.load() ||
        !slot_->hud || !motion.hud.layout || motion.hud.layout->sequence<=slot_->hud->sequence ||
        now<retryStandby_)) { ++skipped; return false; }
    // A slow or paused headset can leave both transfers undelivered.
    // Keep the newer one as fallback until its successor is fully written.
    // Limit redundant copies while the newest still has 90 ms before expiry.
    if(pending && standby_ && standby_->ready &&
       slot_->hud->current(now+90,generation_.load())) { ++skipped; return false; }
    auto d = descriptor(game);
    d.Format = sdr(d.Format);
    if (!simple(d) || d.Format == DXGI_FORMAT_UNKNOWN)
        throw std::runtime_error("Use an 8-bit SDR game window with no multisampling.");
    ComPtr<ID3D11Device> device;
    game->GetDevice(&device);
    bool stereo = farPlane > 0;
    if (stereo) {
        ComPtr<ID3D11Device> owner;
        world_->GetDevice(&owner);
        stereo = device.Get() == owner.Get();
    }
    const bool camera=motion.nativePair && stereo && panel==GamePanel::Ordinary;
    const bool trueDepth=camera && matched;
    auto layers=PanelLayers::None;
    D3D11_TEXTURE2D_DESC atlas{};
    if(!stereo && motion.panelAtlas && validLayers(motion.layers,panel,d.Width,d.Height)) {
        atlas=descriptor(motion.panelAtlas);
        if(simple(atlas) && atlas.Width==d.Width && atlas.Height==d.Height*unsigned(motion.layers) &&
           atlas.Format==DXGI_FORMAT_B8G8R8A8_UNORM && matches(motion.panelAtlas,device.Get(),atlas))
            layers=motion.layers;
    }
    const bool pointing=camera && x>=0 && x<1 && y>=0 && y<1;
    auto transfer=d;
    D3D11_TEXTURE2D_DESC grid{};
    PointerRect tile{};
    if(camera) {
        grid=descriptor(depth_.Get());
        if(trueDepth) {
            transfer=descriptor(world_.Get());
            // LitStereo uses this rectangle to find the same depth texel.
            // The full image already contains the pick, even at its edges.
            tile={int(grid.Width),int(grid.Height),0,0,int(grid.Width),int(grid.Height)};
        } else {
            const auto u=pointing ? std::min(UINT(x*grid.Width),grid.Width-1):0;
            const auto v=pointing ? std::min(UINT(y*grid.Height),grid.Height-1):0;
            tile=PointerRect::tile(int(grid.Width),int(grid.Height),int(u),int(v));
            transfer.Width=UINT(tile.cols);
            transfer.Height=UINT(tile.rows);
            transfer.Format=DXGI_FORMAT_R32_FLOAT;
        }
    }
    const auto& overlay=motion.hud;
    const unsigned uiPlane=trueDepth?2:camera?1:3;
    bool hud=stereo && panel==GamePanel::Ordinary && overlay.color && overlay.layout &&
        overlay.layout->current(now,generation_.load()) &&
        overlay.layout->width==d.Width && overlay.layout->height==d.Height;
    D3D11_TEXTURE2D_DESC ui{};
    if(hud) {
        ui=descriptor(overlay.color);
        hud=simple(ui) && ui.Width==d.Width && overlay.layout->extraRows<=d.Height &&
            (overlay.layout->nameRows==0 || overlay.layout->nameRows==d.Height) &&
            (!overlay.layout->namePass || overlay.layout->nameRows==d.Height) &&
            (overlay.layout->letterRows==0 || overlay.layout->letterRows==HudFrame::pageSide) &&
            overlay.layout->letterWidth<=d.Width &&
            (!overlay.layout->letterWidth || (overlay.layout->namePass && overlay.layout->letterRows)) &&
            ui.Height==overlay.layout->rows() &&
            ui.Format==DXGI_FORMAT_R8G8B8A8_UNORM && matches(overlay.color,device.Get(),ui);
    }
    // Only identical surfaces can share the XR reader's private texture.
    // Charge both full image planes to the optional 64 MiB standby budget.
    const auto scenePixels=trueDepth ? 2ull*grid.Width*grid.Height:0ull;
    if(pending && (!hud || uint64_t(ui.Width)*ui.Height+scenePixels>16u*1024*1024 ||
        !matches(slot_->planes[0].tex.Get(),device.Get(),transfer) ||
        (trueDepth && !matches(slot_->planes[1].tex.Get(),device.Get(),grid)) ||
        !matches(slot_->planes[uiPlane].tex.Get(),device.Get(),ui))) { ++skipped; return false; }
    auto& out=pending?standby_:slot_;
    const bool trim=flatFrames_==90 && !stereo;
    if(trim) { world_.Reset(); depth_.Reset(); pendingCamera_={}; }
    if (!out || out->info.trueDepth!=trueDepth || (trim && layers==PanelLayers::None && out->planes[1].tex) ||
        (layers!=PanelLayers::None && !matches(out->planes[1].tex.Get(),device.Get(),atlas)) ||
        !matches(out->planes[0].tex.Get(), device.Get(), transfer) ||
        (trueDepth && !matches(out->planes[1].tex.Get(),device.Get(),grid)) ||
        (hud && !matches(out->planes[uiPlane].tex.Get(),device.Get(),ui)) ||
        (stereo && !camera && (!matches(out->planes[1].tex.Get(), device.Get(), descriptor(world_.Get())) ||
                    !matches(out->planes[2].tex.Get(), device.Get(), descriptor(depth_.Get()))))) {
        if(!pending)standby_.reset();
        try {
            auto next = std::make_shared<SharedFrames>();
            next->planes[0].create(device.Get(), transfer);
            if(trueDepth) next->planes[1].create(device.Get(),grid);
            if(layers!=PanelLayers::None) {
                // A failed optional allocation must not take the primary
                // picture, or the rest of the headset session, with it.
                try {next->planes[1].create(device.Get(),atlas);}
                catch(const std::exception&) {next->planes[1]={};layers=PanelLayers::None;}
            }
            if (stereo && !camera) {
                next->planes[1].create(device.Get(), descriptor(world_.Get()));
                next->planes[2].create(device.Get(), descriptor(depth_.Get()));
            }
            if(hud)next->planes[uiPlane].create(device.Get(),ui);
            out = std::move(next);
        } catch(const std::exception&) {
            if(!pending)throw;
            // The optional slot must never prevent the primary from rendering.
            retryStandby_=now+30000;
            ++skipped;
            return false;
        }
    }
    const bool uploadHud=hud && out->hud!=overlay.layout;
    const auto copies=trueDepth ? detail::TransferPlanes{0,uploadHud?3u:2u} :
                      layers!=PanelLayers::None ? detail::TransferPlanes{0,2} :
                      detail::transferPlanes(camera,stereo,pointing,uploadHud);
    Locks locks{out->planes};
    if (!locks.take(copies)) { ++skipped; return false; }
    ComPtr<ID3D11DeviceContext> ctx;
    if(!copies.empty()) device->GetImmediateContext(&ctx);
    if(trueDepth) {
        ctx->CopyResource(out->planes[0].tex.Get(),world_.Get());
        ctx->CopyResource(out->planes[1].tex.Get(),depth_.Get());
    } else if(pointing) {
        const D3D11_BOX region{UINT(tile.left),UINT(tile.top),0,
                               UINT(tile.left+tile.cols),UINT(tile.top+tile.rows),1};
        ctx->CopySubresourceRegion(out->planes[0].tex.Get(),0,0,0,0,depth_.Get(),0,&region);
    } else if(!camera) ctx->CopyResource(out->planes[0].tex.Get(), game);
    if(layers!=PanelLayers::None)ctx->CopyResource(out->planes[1].tex.Get(),motion.panelAtlas);
    if (stereo && !camera) {
        ctx->CopyResource(out->planes[1].tex.Get(), world_.Get());
        ctx->CopyResource(out->planes[2].tex.Get(), depth_.Get());
    }
    if(uploadHud)
        copyHud(ctx.Get(),out->planes[uiPlane].tex.Get(),overlay.color,*overlay.layout);
    out->hud=hud ? overlay.layout:nullptr;
    if(!copies.empty()) ctx->Flush();
    out->info = {d.Width, d.Height, stereo ? farPlane : 0.f, x, y, ++copied,
                   stereo ? pendingLens_ : Lens{}, stereo ? pendingCamera_ : good_render::Camera{},
                   generation_.load(),now,stereo ? deskYaw : DeskTurn::unset};
    if(stereo) {
        out->info.grid=hand;
        out->info.mousePitch=motion.elevation.at(pendingCamera_.front);
    }
    if(!hand) pointer_.sample(now,generation_.load(),x,y,d.Width,d.Height);
    out->info.edge=pointer_.at(now);
    out->info.mapped=mapped;
    out->info.panel=stereo?GamePanel::Ordinary:panel;
    out->info.layers=layers;
    out->info.panelOpen=std::isfinite(motion.panelOpen)?std::clamp(motion.panelOpen,0.f,1.f):1.f;
    out->info.cameraOnly=camera;
    out->info.trueDepth=trueDepth;
    if(trueDepth) {
        out->info.pivot=pivot;
        out->registration=std::move(pendingView_);
    }
    if(pointing) out->info.pointerTile=tile;
    out->info.cursorContact=stereo && mapped && std::isfinite(contact.z) ? contact:PointerContact{};
    out->ready = true;
    if(pending) {slot_.swap(standby_);++hudQueued;}
    return true;
}

// A matrix vote may finish after the texture transfer. Accept it only
// for the retained packet, once per pair and never from a different lens.
void Bridge::Reader::registerWorld() noexcept {
    if(!frame.info.trueDepth) {registration_.reset();return;}
    good_render::Camera draw;
    if(!registration_ || registration_->apply(draw)==DrawCamera::Result::Unavailable)return;
    const auto& report=frame.info.camera;
    if(draw.fov==report.fov && draw.aspect==report.aspect)frame.info.camera=draw;
    registration_.reset();
}

bool Bridge::Reader::update(Bridge& bridge, ID3D11Device* device, ID3D11DeviceContext* ctx,
                            bool staticSource, bool keepFlat) {
    // A driver stall in the producer's Flush must not block head tracking.
    // While True VR has a valid source, keep the last atomic transfer until
    // the next pair. True Depth also skips a busy initial full transfer.
    std::unique_lock guard(bridge.lock_,std::defer_lock);
    if(!keepFlat || staticSource || (!frame.info.cameraOnly && !bridge.fullNative_.load(std::memory_order_acquire)))guard.lock();
    else if(!guard.try_lock())++bridge.busyWriter;
    const auto generation=bridge.generation_.load(), now=GetTickCount64();
    auto stale=[&](const FrameInfo& f) {
        return f.generation!=generation || (f.trueDepth && !bridge.fullNative_.load(std::memory_order_acquire)) ||
               (!staticSource && now-f.capturedMs>=maxFrameAgeMs);
    };
    // Loading can stall Present for seconds. Only retain a previously
    // displayed colour-only screen, never depth, a pending old packet,
    // or anything from a previous generation.
    const bool panel=keepFlat && !frame.depth && !frame.world && frame.info.zFar==0 &&
                     frame.info.generation==generation;
    if((frame.color && !panel && stale(frame.info)) ||
       (frame.info.cameraOnly && (!keepFlat || stale(frame.info)))) frame={};
    if(registration_)registerWorld();
    if(!guard)return false;
    auto& packet = bridge.slot_;
    if (!packet || !packet->ready) return false;
    auto& older=bridge.standby_;
    if(stale(packet->info) || (packet->info.cameraOnly && !keepFlat)) {
        packet->ready=false;
        if(older)older->ready=false;
        return false;
    }
    if(older && older->ready && (stale(older->info) || !older->hud || !older->hud->current(now,generation)))
        older->ready=false;
    const auto result=detail::pickup(packet,older,[&](const auto& pick,const auto& other) {
        return transfer(pick,other,device,ctx);
    });
    if(result==detail::Pickup::Advanced)++bridge.hudAdvanced;
    if(result==detail::Pickup::Fallback)++bridge.hudFallback;
    return result!=detail::Pickup::Busy;
}

bool Bridge::Reader::transfer(const std::shared_ptr<SharedFrames>& packet,
                              const std::shared_ptr<SharedFrames>& other,
                              ID3D11Device* device,ID3D11DeviceContext* ctx) {
    const bool camera=packet->info.cameraOnly;
    const bool trueDepth=packet->info.trueDepth;
    const unsigned uiPlane=trueDepth?2:camera?1:3;
    const bool hud=bool(packet->hud);
    if(camera && !trueDepth && !hud && !(packet->info.cursorX>=0 && packet->info.cursorX<1 &&
                   packet->info.cursorY>=0 && packet->info.cursorY<1)) {
        frame={};
        registration_.reset();
        frame.info=packet->info;
        return true;
    }
    // Shared input handles can alternate. Keep the private shader views and
    // the identity of their actual contents together on the single XR device.
    if(source_ && other && source_->other.lock()==packet) {
        source_->generation.swap(source_->other);
        source_->input.swap(source_->alternate);
    }
    if(!source_ || source_->generation.lock()!=packet) {
        const bool reuse=source_ && other && source_->generation.lock()==other;
        Surfaces input{};
        for(size_t i=0;i<input.size() && packet->planes[i].handle;++i)
            input[i].open(device,packet->planes[i].handle);
        if(reuse) {
            source_->other=other;
            source_->alternate=std::move(source_->input);
        } else {
            auto next=std::make_shared<ReadState>();
            for(size_t i=0;i<input.size() && input[i].tex;++i) {
                next->local[i]=make(device,descriptor(input[i].tex.Get()),false);
                check(device->CreateShaderResourceView(next->local[i].Get(),nullptr,&next->views[i]),
                      "Create VR source view");
            }
            source_=std::move(next);
        }
        source_->input=std::move(input);
        source_->generation=packet;
    }
    const bool stereo = !camera && packet->info.zFar > 0;
    // A hidden mouse must not disable HUD updates or touch old pointer data.
    const bool pointer=camera && !trueDepth && packet->info.pointerTile.cols>0;
    const bool downloadHud=hud && source_->copiedHud.lock()!=packet->hud;
    const bool panels=packet->info.layers!=PanelLayers::None;
    const auto copies=trueDepth ? detail::TransferPlanes{0,downloadHud?3u:2u} :
                      panels ? detail::TransferPlanes{0,2} :
                      detail::transferPlanes(camera,stereo,pointer,downloadHud);
    Locks locks{source_->input};
    if (!locks.take(copies)) return false;
    for (size_t i=copies.first;i<copies.last;++i) {
        auto* dst=source_->local[i].Get();
        auto* src=source_->input[i].tex.Get();
        if(hud && i==uiPlane){
            copyHud(ctx,dst,src,*packet->hud);
            source_->copiedHud=packet->hud;
        } else ctx->CopyResource(dst,src);
    }
    if(!copies.empty())ctx->Flush();
    frame.info = packet->info;
    registration_=std::move(packet->registration);
    if(registration_)registerWorld();
    frame.color = camera ? nullptr : source_->views[0].Get();
    frame.world = trueDepth ? source_->views[0].Get() : stereo ? source_->views[1].Get() : nullptr;
    frame.depth = trueDepth ? source_->views[1].Get() : pointer ? source_->views[0].Get() :
                  stereo ? source_->views[2].Get() : nullptr;
    frame.hud=hud?packet->hud:nullptr;
    frame.hudColor=hud?source_->views[uiPlane].Get():nullptr;
    frame.panelAtlas=panels?source_->views[1].Get():nullptr;
    return true;
}

TrackedView Bridge::latest(FrameInfo& frame) {
    std::lock_guard lock(poseLock_);
    auto view=track_.at(frame.generation,CameraTrack::now());
    // A busy transfer may hold an older camera. Advance the physical
    // hand through it, including its button count. The stereo worker
    // projects it after locating both eyes. A compensated pixel from
    // the newer camera would apply the same motion twice.
    if(!view.valid || view.x<0 || view.y<0) frame.cursorX=frame.cursorY=-1.f;
    else if(frame.mapped && frame.grid) {
        const auto& g=frame.grid;
        if(hand_ && g.width==hand_.width && g.height==hand_.height &&
           g.epoch==hand_.epoch && g.orbit==hand_.orbit) {
            frame.grid=hand_;
            frame.edge=handEdge_;
        } else frame.cursorX=frame.cursorY=-1.f;
    }
    else if(!frame.mapped && !frame.cameraOnly) {frame.cursorX=view.x;frame.cursorY=view.y;}
    return view;
}
void Bridge::reset() {
    desk_.reset();
    pointer_={};
    {std::lock_guard pose(poseLock_);track_={};sweep_.clear();hand_={};handEdge_={};}
    std::lock_guard guard(lock_);
    slot_.reset();standby_.reset();retryStandby_=0;
    world_.Reset();
    depth_.Reset();
    orbitBefore_.Reset();orbitAfter_.Reset();
    discardWorld();
    fullNative_.store(false,std::memory_order_release);
    pendingLens_ = {};
    pendingCamera_ = {};
    ++generation_;
    hadWorld_=false;
    previousMs_=0;
    flatFrames_=0;
    copied = skipped = 0;
    hudQueued=hudAdvanced=hudFallback=busyWriter=0;
}
} // namespace vr
