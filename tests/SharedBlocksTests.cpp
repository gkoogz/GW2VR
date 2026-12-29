#include "MaterialCapture.h"
#include "NativeStereo.h"
#include <cstdio>

namespace {
using namespace vr;
void expect(bool ok,const char* reason) {
    if(!ok) throw std::runtime_error(reason);
}
struct Device {
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Query> event;
    bool create(IDXGIAdapter* adapter=nullptr) {
        UINT flags=D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        if(!adapter) flags|=D3D11_CREATE_DEVICE_SINGLETHREADED;
        D3D11_QUERY_DESC d{D3D11_QUERY_EVENT,0};
        return SUCCEEDED(D3D11CreateDevice(adapter,adapter?D3D_DRIVER_TYPE_UNKNOWN:D3D_DRIVER_TYPE_HARDWARE,
            nullptr,flags,nullptr,0,D3D11_SDK_VERSION,&gpu,nullptr,&ctx)) &&
            SUCCEEDED(gpu->CreateQuery(&d,&event));
    }
    void fence() {
        ctx->End(event.Get());
        ctx->Flush();
        const auto end=GetTickCount64()+3000;
        HRESULT hr;
        while((hr=ctx->GetData(event.Get(),nullptr,0,0))==S_FALSE) {
            expect(GetTickCount64()<end,"Device fence timed out");
            SwitchToThread();
        }
        check(hr,"Device fence");
    }
    ComPtr<ID3D11Texture2D> staging(const TransientImage& t) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=t.w;d.Height=t.h;d.Format=t.format;
        d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Usage=D3D11_USAGE_STAGING; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> result;
        check(gpu->CreateTexture2D(&d,nullptr,&result),"Staging texture");
        return result;
    }
    void read(ID3D11Texture2D* stage,const TransientImage& t,BYTE* result) {
        D3D11_MAPPED_SUBRESOURCE m{};
        check(ctx->Map(stage,0,D3D11_MAP_READ,0,&m),"Read staging");
        expect(m.RowPitch>=t.pitch,"Short staging pitch");
        const UINT rows=blockSize(t.format,t.format)?t.h/4:t.h;
        for(UINT y=0;y<rows;++y)
            std::memcpy(result+y*t.pitch,static_cast<const BYTE*>(m.pData)+size_t(y)*m.RowPitch,t.pitch);
        ctx->Unmap(stage,0);
    }
    void verify(const BlockViews::Record& r,const std::vector<BYTE>& expected) {
        expect(r.texture && r.texture->view,"Missing private texture");
        ComPtr<ID3D11Device> owner;
        r.texture->view->GetDevice(&owner);
        expect(owner.Get()==gpu.Get(),"Private texture belongs to another device");
        const auto& image=*r.image;
        D3D11_TEXTURE2D_DESC d{};
        r.texture->surface->GetDesc(&d);
        expect(d.Format==image.format && d.Width==image.w && d.Height==image.h && !d.MiscFlags &&
               r.texture->size==expected.size(),"Wrong private texture descriptor");
        auto stage=staging(image);
        ctx->CopyResource(stage.Get(),r.texture->surface.Get());
        fence();
        std::vector<BYTE> actual(expected.size());
        read(stage.Get(),image,actual.data());
        expect(actual==expected,"Image bytes changed across the GPU handoff");
    }
};
struct Source {
    TransientImage info;
    ComPtr<ID3D11Texture2D> texture;
    UINT level;
    std::vector<BYTE> bytes;
    Source(Device& device,DXGI_FORMAT format,DXGI_FORMAT storage,UINT w,UINT h,UINT mip):level(mip) {
        info.format=format;info.w=w;info.h=h;info.pitch=w/4*blockSize(format,storage);info.level=mip;
        bytes.resize(info.pitch*h/4);
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w<<mip;d.Height=h<<mip;d.Format=storage;
        d.ArraySize=d.SampleDesc.Count=1;d.MipLevels=mip+1;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        check(device.gpu->CreateTexture2D(&d,nullptr,&texture),"Source BC texture");
        write(device,1);
    }
    void write(Device& game,unsigned seed) {
        for(size_t i=0;i<bytes.size();++i) bytes[i]=BYTE((i*137+seed)^(i>>6));
        game.ctx->UpdateSubresource(texture.Get(),level,nullptr,bytes.data(),info.pitch,0);
    }
};
// Hold an older draw throughout, change the atlas ordering, skip the
// import of a changed version and mutate a tile at the same address.
void deltas(Device& game,Device& eyes) {
    expect(LiveSwitch::set("compare-blocks",true),"Enable exact block deltas");
    BlockPublisher publisher;
    BlockReader reader;
    Source a(game,DXGI_FORMAT_BC1_UNORM,DXGI_FORMAT_BC1_TYPELESS,256,256,0);
    Source b(game,DXGI_FORMAT_BC1_UNORM,DXGI_FORMAT_BC1_TYPELESS,128,256,0);
    Source c(game,DXGI_FORMAT_BC5_SNORM,DXGI_FORMAT_BC5_TYPELESS,128,128,0);
    const auto send=[&](bool rotate,bool receive=true) {
        publisher.next();
        std::vector<std::shared_ptr<TransientImage>> images;
        for(auto* item: {rotate?&b:&a,rotate?&a:&b,&c}) {
            auto image=std::make_shared<TransientImage>(item->info);
            expect(publisher.stage(game.ctx.Get(),item->texture.Get(),item->level,*image),"Delta capture");
            images.push_back(image);
        }
        publisher.seal(game.ctx.Get());
        game.fence();
        // The fixture wants a positive hit, even on drivers that make a
        // staging allocation available slightly later than its fence.
        Sleep(3);
        publisher.resolveDeltas(game.ctx.Get());
        if(!receive)return BlockViews{};
        auto views=reader.read(eyes.gpu.Get(),eyes.ctx.Get(),images);
        expect(!views.failures && views.tiles.size()==3,"Delta import");
        eyes.verify(views.tiles[rotate?1:0],a.bytes);
        eyes.verify(views.tiles[rotate?0:1],b.bytes);
        eyes.verify(views.tiles[2],c.bytes);
        return views;
    };
    const auto original=a.bytes;
    auto old=send(false);
    auto same=send(true);
    expect(same.tiles[1].resident && same.tiles[1].texture==old.tiles[0].texture &&
           same.tiles[0].resident && same.tiles[2].resident,"Relocation reuploaded identical BC blocks");
    a.write(game,17);c.write(game,19);
    auto changed=send(false);
    expect(!changed.tiles[0].resident && changed.tiles[1].resident && !changed.tiles[2].resident,
           "A mutable binding kept stale data or an untouched neighbor was lost");
    a.write(game,20);
    send(true,false);
    auto skipped=send(false);
    expect(!skipped.tiles[0].resident,"Skipped upload was not recovered");
    eyes.verify(old.tiles[0],original);
    publisher.clear();
    auto reset=send(false);
    expect(!reset.tiles[0].resident && !reset.tiles[1].resident && !reset.tiles[2].resident,
           "A reset revived a past version");
    LiveSwitch::set("compare-blocks",false);
    auto off=send(true);
    expect(!off.tiles[1].resident,"Deltas remained active");
}
void immutableBlocks(Device& game,Device& eyes,bool paired) {
    BlockPublisher publisher;
    bcDelta.pair=paired;
    bcDelta.immutable=true;
    LiveSwitch::set("compare-blocks",paired);
    const auto format=DXGI_FORMAT_BC1_UNORM;
    Source wide(game,format,format,32,32,0),narrow(game,format,format,16,32,0);
    Source moving(game,format,format,64,64,0);
    // Changing the width of a short preceding tile moves only the tail.
    // A new reader forces an actual transfer from this physical atlas.
    auto frozen=[&](BYTE value) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=64;d.MipLevels=2;d.ArraySize=d.SampleDesc.Count=1;
        d.Format=format;d.Usage=D3D11_USAGE_IMMUTABLE;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        std::vector<BYTE> base(2048,value),mip(512,BYTE(value+1));
        const D3D11_SUBRESOURCE_DATA data[]{{base.data(),128,0},{mip.data(),64,0}};
        ComPtr<ID3D11Texture2D> tex;
        check(game.gpu->CreateTexture2D(&d,data,&tex),"Immutable BC source");
        return tex;
    };
    auto a=frozen(41),b=frozen(86);
    const auto send=[&](Source& pad,ID3D11Texture2D* tex,bool hit) {
        publisher.next();
        auto first=pad.info;
        expect(publisher.stage(game.ctx.Get(),pad.texture.Get(),0,first),"Padding");
        auto t=std::make_shared<TransientImage>(moving.info);
        const bool fixed=tex!=moving.texture.Get() && bcDelta.immutable.load();
        const auto n=bcDelta.immutableTiles.load(),hits=bcDelta.immutableHits.load();
        const auto bytes=bcDelta.immutableBytes.load(),saved=bcDelta.immutableSaved.load();
        expect(publisher.stage(game.ctx.Get(),tex,0,*t,0,2),"BC placement");
        expect(bcDelta.immutableTiles==n+fixed && bcDelta.immutableHits==hits+hit &&
               bcDelta.immutableBytes==bytes+fixed*t->blockBytes() &&
               bcDelta.immutableSaved==saved+hit*t->blockBytes(),"Incorrect physical reuse");
        publisher.seal(game.ctx.Get());game.fence();publisher.resolveDeltas(game.ctx.Get());
        BlockReader reader;
        auto got=reader.read(eyes.gpu.Get(),eyes.ctx.Get(),{t});
        expect(!got.failures && got.tiles.size()==1 && !got.tiles[0].resident,"Fresh reader");
        if(tex==moving.texture.Get()) {eyes.verify(got.tiles[0],moving.bytes);return;}
        expect(t->tailCount==1,"Lost immutable tail");
        for(UINT i=0;i<2;++i) {
            TransientImage slice{};
            slice.w=slice.h=64u>>i;slice.format=format;slice.pitch=128u>>i;
            auto stage=eyes.staging(slice);
            eyes.ctx->CopySubresourceRegion(stage.Get(),0,0,0,0,got.tiles[0].texture->surface.Get(),i,nullptr);
            eyes.fence();
            std::vector<BYTE> actual(slice.pitch*slice.h/4);
            eyes.read(stage.Get(),slice,actual.data());
            expect(actual==std::vector<BYTE>(actual.size(),BYTE((tex==a.Get()?41:86)+i)),"Stale BC mip");
        }
    };
    send(wide,a.Get(),false);
    if(paired)send(wide,b.Get(),false);
    send(wide,a.Get(),true);
    if(paired)send(wide,b.Get(),true);
    send(narrow,a.Get(),false);
    if(paired)send(wide,b.Get(),true);
    send(narrow,a.Get(),true);
    moving.write(game,17);
    send(narrow,moving.texture.Get(),false);
    if(paired)send(narrow,a.Get(),true);
    send(narrow,a.Get(),false); // overwritten by the mutable texture
    publisher.clear();
    send(narrow,a.Get(),false);
    bcDelta.immutable=false;
    send(narrow,a.Get(),false);
    bcDelta.pair=false;
    LiveSwitch::set("compare-blocks",false);
}
void guardedCopies(Device& game,Device& eyes) {
    auto suppress=[](Device& dev) {
        ComPtr<ID3D11Predicate> p;
        const D3D11_QUERY_DESC q{D3D11_QUERY_OCCLUSION_PREDICATE,0};
        check(dev.gpu->CreatePredicate(&q,&p),"Occlusion predicate");
        dev.ctx->Begin(p.Get());dev.ctx->End(p.Get());dev.fence();
        BOOL visible=TRUE;
        expect(dev.ctx->GetData(p.Get(),&visible,sizeof visible,0)==S_OK && !visible,"Empty occlusion");
        return p;
    };
    const auto restored=[](Device& dev,ID3D11Predicate* expected) {
        ComPtr<ID3D11Predicate> p;
        BOOL value=TRUE;dev.ctx->GetPredication(&p,&value);
        expect(p.Get()==expected && !value,"Caller predicate lost");
        dev.ctx->SetPredication(nullptr,FALSE);
    };
    auto producer=suppress(game),consumer=suppress(eyes);
    Source src(game,DXGI_FORMAT_BC3_UNORM,DXGI_FORMAT_BC3_TYPELESS,128,128,0);
    BlockPublisher publisher;
    BlockReader reader;
    bcDelta.unpredicate=true;
    LiveSwitch::set("compare-blocks",true);
    for(unsigned i=0;i<3;++i) {
        if(i==1)src.write(game,71);
        publisher.next();
        auto tile=std::make_shared<TransientImage>(src.info);
        if(i==1)game.ctx->SetPredication(producer.Get(),FALSE);
        expect(publisher.stage(game.ctx.Get(),src.texture.Get(),0,*tile),"Predicated export");
        if(i==1)restored(game,producer.Get());
        publisher.seal(game.ctx.Get());game.fence();Sleep(3);publisher.resolveDeltas(game.ctx.Get());
        if(i==1)eyes.ctx->SetPredication(consumer.Get(),FALSE);
        auto views=reader.read(eyes.gpu.Get(),eyes.ctx.Get(),{tile});
        if(i==1)restored(eyes,consumer.Get());
        expect(!views.failures && views.tiles.size()==1 && views.tiles[0].resident==(i==2),"Predicate visibility");
        eyes.verify(views.tiles[0],src.bytes);
    }
    LiveSwitch::set("compare-blocks",false);
    bcDelta.unpredicate=false;
}
void exercise(Device& game,Device& eyes) {
    static_assert(!TransferBudget::allow(false,-1,0,9000,0,8000));
    static_assert(!TransferBudget::allow(false,9000,4000,9000,0,8000));
    static_assert(TransferBudget::allow(false,9200,4000,9300,4000,5300));
    static_assert(TransferBudget::allow(true,9000,4000,9000,0,8000));
    static_assert(!TransferBudget::allow(true,9000,5000,9000,0,8000));
    static_assert(!TransferBudget::allow(true,9000,0,9000,5000,8000));
    static_assert(!TransferBudget::allow(true,9000,0,9000,0,4000));
    BlockPublisher publisher;
    BlockReader reader;
    std::vector<Source> sources;
    const DXGI_FORMAT formats[][2]={
        {DXGI_FORMAT_BC1_UNORM,DXGI_FORMAT_BC1_UNORM},
        {DXGI_FORMAT_BC1_UNORM_SRGB,DXGI_FORMAT_BC1_TYPELESS},
        {DXGI_FORMAT_BC2_UNORM,DXGI_FORMAT_BC2_UNORM},
        {DXGI_FORMAT_BC2_UNORM_SRGB,DXGI_FORMAT_BC2_TYPELESS},
        {DXGI_FORMAT_BC3_UNORM,DXGI_FORMAT_BC3_UNORM},
        {DXGI_FORMAT_BC3_UNORM_SRGB,DXGI_FORMAT_BC3_TYPELESS},
        {DXGI_FORMAT_BC4_UNORM,DXGI_FORMAT_BC4_TYPELESS},
        {DXGI_FORMAT_BC4_SNORM,DXGI_FORMAT_BC4_SNORM},
        {DXGI_FORMAT_BC5_UNORM,DXGI_FORMAT_BC5_UNORM},
        {DXGI_FORMAT_BC5_SNORM,DXGI_FORMAT_BC5_TYPELESS}
    };
    for(const auto& f:formats) sources.emplace_back(game,f[0],f[1],76,52,1);
    expect(blockSize(DXGI_FORMAT_BC7_UNORM,DXGI_FORMAT_BC7_UNORM)==0 &&
           blockSize(DXGI_FORMAT_BC5_UNORM,DXGI_FORMAT_BC3_TYPELESS)==0,"Accepted unverified conversion");
    std::vector<std::vector<BYTE>> expected;
    auto send=[&](UINT seed) {
        publisher.next();
        expected.clear();
        Snapshot draw;
        draw.material=std::make_shared<Material>();
        UINT i=0;
        for(auto& s:sources) {
            s.write(game,seed+i*87);
            expected.push_back(s.bytes);
            auto& t=draw.material->textures[i++];
            t=std::make_shared<TransientImage>(s.info);
            expect(publisher.stage(game.ctx.Get(),s.texture.Get(),s.level,*t) && t->pixels.empty(),
                   "Compressed publication unexpectedly fell back");
            s.write(game,seed+i*223);
        }
        game.fence();
        publisher.seal();
        return std::vector<Snapshot>{draw,draw};
    };
    auto first=send(1);
    auto saved=expected;
    publisher.next();
    auto t=sources[0].info;
    expect(!publisher.stage(game.ctx.Get(),sources[0].texture.Get(),1,t),"Overwrote an outstanding publication");
    std::vector<std::shared_ptr<TransientImage>> excess(BlockTicket::maxBlocks+1,first.front().material->textures[0]);
    expect(reader.read(eyes.gpu.Get(),eyes.ctx.Get(),excess).failures==excess.size(),
           "Compressed tiles borrowed the displacement budget");
    auto old=NativeStereo::acquireLights(eyes.gpu.Get(),eyes.ctx.Get(),first,nullptr,&reader);
    expect(old.blocks.tiles.size()==sources.size() && !old.blocks.failures,"Repeated bindings or failed import");
    for(size_t i=0;i<sources.size();++i) eyes.verify(old.blocks.tiles[i],saved[i]);
    auto stale=NativeStereo::acquireLights(eyes.gpu.Get(),eyes.ctx.Get(),first,nullptr,&reader);
    expect(stale.blocks.tiles.empty() && stale.blocks.failures==sources.size(),"Accepted a stale ticket");
    auto second=send(227);
    auto fresh=NativeStereo::acquireLights(eyes.gpu.Get(),eyes.ctx.Get(),second,nullptr,&reader);
    expect(!fresh.blocks.reuses && fresh.blocks.tiles.size()==sources.size(),"Reused private views still in flight");
    for(size_t i=0;i<sources.size();++i) {
        eyes.verify(fresh.blocks.tiles[i],expected[i]);
        eyes.verify(old.blocks.tiles[i],saved[i]);
    }
    // A long-lived scene should release reusable storage, not force
    // allocation of another set. Keep both batches pinned for six turns.
    for(unsigned n=0;n<6;++n) {
        auto duplicate=NativeStereo::acquireLights(eyes.gpu.Get(),eyes.ctx.Get(),second,nullptr,&reader);
        expect(duplicate.blocks.tiles.empty(),"Consumed ticket revived during a long lease");
    }
    old={};
    auto third=send(23);
    auto reused=NativeStereo::acquireLights(eyes.gpu.Get(),eyes.ctx.Get(),third,nullptr,&reader);
    expect(reused.blocks.reuses==sources.size(),"Available private views did not recycle");
    for(size_t i=0;i<sources.size();++i) eyes.verify(reused.blocks.tiles[i],expected[i]);
    NativeStereo native;
    native.init(eyes.gpu.Get(),third,{},std::move(reused));
    expect(native.blockImports()==sources.size() && !native.blockFailures(),"Private batch builder lost textures");
    // The larger allowance delays idle retirement only. Revoking it
    // frees idle storage without invalidating current draw leases.
    TransferBudget::extra=true;
    auto fourth=send(71);
    auto retained=NativeStereo::acquireLights(eyes.gpu.Get(),eyes.ctx.Get(),fourth,nullptr,&reader);
    expect(retained.blocks.tiles.size()==sources.size(),"Missing texture lease");
    std::weak_ptr<BlockTexture> idle=retained.blocks.tiles.front().texture;
    retained={};
    for(unsigned n=0;n<6;++n)
        (void)NativeStereo::acquireLights(eyes.gpu.Get(),eyes.ctx.Get(),fourth,nullptr,&reader);
    expect(!idle.expired(),"Did not keep idle storage with spare capacity");
    TransferBudget::extra=false;
    (void)NativeStereo::acquireLights(eyes.gpu.Get(),eyes.ctx.Get(),fourth,nullptr,&reader);
    expect(idle.expired(),"Did not reclaim idle storage under pressure");
    auto fifth=send(79);
    auto latest=NativeStereo::acquireLights(eyes.gpu.Get(),eyes.ctx.Get(),fifth,nullptr,&reader);
    expect(latest.blocks.tiles.size()==sources.size(),"Discarded a fresh import after shrinking");
    for(size_t j=0;j<sources.size();++j) eyes.verify(latest.blocks.tiles[j],expected[j]);
    std::puts("PASS: all 10 BC1-5 views, full mip-byte comparison, mutable sources, stale and busy rejection, reuse.");
}

void mutableFields(Device& game,Device& eyes) {
    BlockPublisher publisher;
    BlockReader reader;
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=512;d.Format=DXGI_FORMAT_R16G16_FLOAT;
    d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> surface;
    check(game.gpu->CreateTexture2D(&d,nullptr,&surface),"Generated field");
    auto field=[&] {
        auto t=std::make_shared<TransientImage>();
        t->w=d.Width;t->h=d.Height;t->pitch=t->w*4;t->format=d.Format;
        return t;
    };
    auto stamp=[&](unsigned n) {
        std::vector<BYTE> data(size_t(d.Width)*d.Height*4);
        for(size_t k=0;k<data.size();++k) data[k]=BYTE((k*53+(k>>9)+n*31) & 255u);
        return data;
    };
    const UINT capacity=64;
    std::vector<std::shared_ptr<TransientImage>> images;
    auto take=[&](unsigned n) {
        auto t=field();
        const auto data=stamp(n);
        game.ctx->UpdateSubresource(surface.Get(),0,nullptr,data.data(),t->pitch,0);
        expect(publisher.stageField(game.ctx.Get(),surface.Get(),*t),"Field transfer failed");
        images.push_back(t);
    };
    // Same resource, 64 different versions across four keyed pages.
    for(unsigned i=0;i<capacity;++i) take(i);
    auto extra=field();
    expect(!publisher.stageField(game.ctx.Get(),surface.Get(),*extra) && !extra->blocks &&
           publisher.fieldBytes()==(64u<<20) && publisher.fieldCount()==capacity &&
           !publisher.count() && !publisher.bytes(),"Field page ceiling or BC budget");
    publisher.seal();
    game.fence();
    publisher.next();
    expect(!publisher.stageField(game.ctx.Get(),surface.Get(),*extra),"Outstanding field overwritten");
    const std::vector<std::shared_ptr<TransientImage>> excess(BlockTicket::maxFields+1,images[0]);
    expect(reader.read(eyes.gpu.Get(),eyes.ctx.Get(),excess).failures==excess.size(),
           "Displacement tiles borrowed the compressed budget");
    auto first=reader.read(eyes.gpu.Get(),eyes.ctx.Get(),images);
    expect(first.tiles.size()==capacity && !first.failures && first.bytes==(64u<<20),"Field import");
    auto stale=reader.read(eyes.gpu.Get(),eyes.ctx.Get(),images);
    expect(stale.tiles.empty() && stale.failures==capacity,"Consumed fields replayed");
    publisher.next();images.clear();
    take(capacity);
    publisher.seal();
    game.fence();
    auto fresh=reader.read(eyes.gpu.Get(),eyes.ctx.Get(),images);
    expect(!fresh.reuses && fresh.tiles.size()==1,"New snapshot borrowed an in-flight field");
    eyes.verify(fresh.tiles[0],stamp(capacity));
    for(UINT i=0;i<capacity;++i) eyes.verify(first.tiles[i],stamp(i));
    first={};publisher.next();images.clear();
    take(capacity+1);
    publisher.seal();
    game.fence();
    auto reuse=reader.read(eyes.gpu.Get(),eyes.ctx.Get(),images);
    expect(reuse.reuses==1 && reuse.tiles.size()==1,"Private field did not recycle");
    eyes.verify(reuse.tiles[0],stamp(capacity+1));
    publisher.next();images.clear();
    take(capacity+2);
    publisher.cancel();
    VertexSample cancelled;
    cancelled.field=images[0];
    expect(!cancelled.complete(),"Cancelled field still counted as ready");
    expect(reader.read(eyes.gpu.Get(),eyes.ctx.Get(),images).failures==1,"Cancelled field accepted");
    std::puts("PASS: 64 distinct versions of a changing field, page limits, stale rejection, reuse and cancellation.");
}

void fullColourAtlas(Device& game,Device& eyes) {
    // The late BC5 map must survive even when this view has more
    // materials than the colour atlas can hold. Test both block widths.
    BlockPublisher publisher;
    BlockReader reader;
    for(auto f:{DXGI_FORMAT_BC5_UNORM,DXGI_FORMAT_BC4_UNORM}) {
        Source tex(game,f,f,512,512,0),map(game,f,f,256,256,0);
        const unsigned full=f==DXGI_FORMAT_BC5_UNORM?192:128;
        for(unsigned turn=0;turn<2;++turn) {
            publisher.next();
            tex.write(game,13+turn);
            map.write(game,71+turn);
            std::shared_ptr<TransientImage> last;
            for(unsigned i=0;i<full;++i) {
                last=std::make_shared<TransientImage>(tex.info);
                expect(publisher.stage(game.ctx.Get(),tex.texture.Get(),0,*last),"Lost ordinary colour space");
            }
            auto overflow=tex.info;
            expect(!publisher.stage(game.ctx.Get(),tex.texture.Get(),0,overflow),"Colour borrowed normal space");
            auto normal=std::make_shared<TransientImage>(map.info);
            auto oversized=tex.info;
            expect(!publisher.stageNormal(game.ctx.Get(),tex.texture.Get(),0,oversized,1),
                   "Oversized normal accepted");
            expect(publisher.stageNormal(game.ctx.Get(),map.texture.Get(),0,*normal,1),
                   "A full colour atlas discarded the normal map");
            expect(last->blocks==normal->blocks,"Normal map required another keyed handoff");
            for(unsigned i=1;i<128;++i) {
                auto extra=map.info;
                expect(publisher.stageNormal(game.ctx.Get(),map.texture.Get(),0,extra,1),
                       "Normal band filled early");
            }
            auto over=map.info;
            expect(!publisher.stageNormal(game.ctx.Get(),map.texture.Get(),0,over,1),
                   "Normal wrote beyond the shared allocation");
            publisher.seal();
            game.fence();
            auto got=reader.read(eyes.gpu.Get(),eyes.ctx.Get(),{last,normal});
            expect(!got.failures && got.tiles.size()==2,"Full atlas import lost a map");
            eyes.verify(got.tiles[0],tex.bytes);
            eyes.verify(got.tiles[1],map.bytes);
        }
    }
    std::puts("PASS: independent bounded colour and normal bands, both block sizes, shared ticket and page reuse.");
}

void colourLevels(Device& game,Device& eyes) {
    BlockPublisher publisher;
    BlockReader reader;
    for(auto f:{DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,
               DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB}) {
        const bool bgra=BlockTicket::colourFormat(f)==DXGI_FORMAT_B8G8R8A8_UNORM;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=bgra?512:474;d.Height=bgra?512:182;
        d.Format=bgra?DXGI_FORMAT_B8G8R8A8_TYPELESS:DXGI_FORMAT_R8G8B8A8_TYPELESS;
        d.MipLevels=8;d.ArraySize=d.SampleDesc.Count=1;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> src;
        check(game.gpu->CreateTexture2D(&d,nullptr,&src),"Colour chain");
        std::vector<std::vector<BYTE>> expected(d.MipLevels);
        for(UINT i=0;i<d.MipLevels;++i) {
            const UINT pitch=(d.Width>>i)*4;
            auto& bytes=expected[i];bytes.resize(size_t(pitch)*(d.Height>>i));
            for(size_t j=0;j<bytes.size();++j) bytes[j]=BYTE(i*31+j*27+(j>>5));
            game.ctx->UpdateSubresource(src.Get(),i,nullptr,bytes.data(),pitch,0);
        }
        TransientImage shape;
        shape.w=d.Width>>1;shape.h=d.Height>>1;shape.pitch=shape.w*4;shape.format=f;shape.level=1;
        for(const UINT end:{8u,4u,3u}) {
            publisher.next();
            std::vector<std::shared_ptr<TransientImage>> group;
            expect(!publisher.stageColour(game.ctx.Get(),src.Get(),1,shape,2) && !shape.blocks,
                   "Copied outside a single mip view");
            for(UINT n=0;n<2;++n) {
                auto map=std::make_shared<TransientImage>(shape);
                expect(publisher.stageColour(game.ctx.Get(),src.Get(),1,*map,end),"Colour range was refused");
                group.push_back(std::move(map));
            }
            publisher.seal();game.fence();
            auto got=reader.read(eyes.gpu.Get(),eyes.ctx.Get(),group);
            expect(!got.failures && got.tiles.size()==2,"Colour range missing after import");
            const UINT levels=std::min(end-1,6u);
            size_t total=0;
            for(const auto& item:got.tiles) {
                const auto& t=*item.image;
                expect(t.tailCount+1==levels && item.texture && !item.texture->field,
                       "Wrong mip count or colour mistaken for displacement");
                size_t bytes=0;
                for(UINT i=0;i<levels;++i) {
                    TransientImage slice;
                    slice.w=t.w>>i;slice.h=t.h>>i;slice.format=f;slice.pitch=slice.w*4;
                    auto stage=eyes.staging(slice);
                    eyes.ctx->CopySubresourceRegion(stage.Get(),0,0,0,0,item.texture->surface.Get(),i,nullptr);
                    eyes.fence();
                    std::vector<BYTE> data(expected[i+1].size());
                    eyes.read(stage.Get(),slice,data.data());
                    expect(data==expected[i+1],"Authored colour mip was corrupted");
                    bytes+=data.size();
                }
                expect(bytes==t.blockBytes() && bytes==item.texture->size,"Colour import counted the wrong size");
                total+=bytes;
            }
            expect(total==publisher.bytes() && total==got.bytes && !publisher.fieldBytes(),
                   "Colour mips leaked into the displacement budget");
        }
    }
    std::puts("PASS: Authored BGRA and RGBA mip views, odd extents, sRGB, range limits and byte counts.");
}

void filtered(Device& game,Device& eyes) {
    BlockPublisher publisher;
    BlockReader reader;
    for(auto f:{DXGI_FORMAT_BC1_UNORM,DXGI_FORMAT_BC3_UNORM}) {
        const UINT stride=blockSize(f,f);
        D3D11_TEXTURE2D_DESC d{};
        d.Width=1024;d.Height=512;d.Format=f;
        d.ArraySize=d.SampleDesc.Count=1;d.MipLevels=8;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> src;
        check(game.gpu->CreateTexture2D(&d,nullptr,&src),"BC chain");
        std::vector<std::vector<BYTE>> expected(d.MipLevels);
        for(UINT i=0;i<d.MipLevels;++i) {
            const UINT pitch=(d.Width>>i)/4*stride;
            auto& data=expected[i];data.resize(size_t(pitch)*((d.Height>>i)/4));
            for(size_t k=0;k<data.size();++k) data[k]=BYTE(i*71+k*31+(k>>5));
            game.ctx->UpdateSubresource(src.Get(),i,nullptr,data.data(),pitch,0);
        }
        for(auto end:{8u,3u,5u,8u}) {
            publisher.next();
            auto tile=std::make_shared<TransientImage>();
            tile->format=f;tile->w=256;tile->h=128;tile->pitch=64*stride;
            tile->level=1; // the view starts at mip one
            expect(publisher.stage(game.ctx.Get(),src.Get(),2,*tile,0,end),"Mip atlas");
            publisher.seal();
            auto views=reader.read(eyes.gpu.Get(),eyes.ctx.Get(),{tile});
            expect(views.tiles.size()==1 && views.failures==0,"Missing mip chain");
            const auto& out=views.tiles[0].texture;
            D3D11_TEXTURE2D_DESC actual{};out->surface->GetDesc(&actual);
            expect(actual.MipLevels==end-2 && tile->tailCount+1==actual.MipLevels,"Wrong BC view range");
            size_t bytes=0;
            for(UINT i=0;i<actual.MipLevels;++i) {
                TransientImage slice{};
                slice.format=f;slice.w=tile->w>>i;slice.h=tile->h>>i;slice.pitch=tile->pitch>>i;
                auto stage=eyes.staging(slice);
                eyes.ctx->CopySubresourceRegion(stage.Get(),0,0,0,0,out->surface.Get(),i,nullptr);
                eyes.fence();
                std::vector<BYTE> data(expected[i+2].size());
                eyes.read(stage.Get(),slice,data.data());
                expect(data==expected[i+2],"Authored BC mip changed in transit");
                bytes+=data.size();
            }
            expect(bytes==publisher.bytes() && bytes==views.bytes && out->size==bytes,"BC mip budget");
        }
    }
    std::puts("PASS: Authored BC levels, SRV-limited chains, pool reuse and byte accounting.");
}

// A real captured PS, one selected mip, both private eyes. The producer
// context issues only uploads, state setup and copies, never a draw.
void material(Device& game,Device& eyes) {
    const char pixel[]=R"(
        Texture2D<float4> colour:register(t0);
        SamplerState sampler0:register(s0);
        float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0):SV_Target {
            return colour.Sample(sampler0,uv);
        })";
    const char vertex[]=R"(
        cbuffer Camera:register(b0) { float4 proj; }
        struct V { float4 clip:SV_Position; float2 uv:TEXCOORD0; };
        V main(float3 p:POSITION) {
            V v; v.clip=float4(p.xy,p.z*proj.x+proj.y,p.z);
            v.uv=proj.zw; return v;
        })";
    ComPtr<ID3DBlob> ps,vs;
    check(D3DCompile(pixel,sizeof(pixel)-1,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&ps,nullptr),"Fixture PS");
    check(D3DCompile(vertex,sizeof(vertex)-1,nullptr,nullptr,nullptr,"main","vs_5_0",0,0,&vs,nullptr),"Fixture VS");
    ComPtr<ID3D11PixelShader> shader;
    check(game.gpu->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&shader),"Fixture program");
    Source source(game,DXGI_FORMAT_BC1_UNORM,DXGI_FORMAT_BC1_UNORM,256,256,1);
    std::vector<uint64_t> red(64*64,0xf800); // every selector uses the first RGB565 endpoint
    std::vector<uint64_t> green(128*128,0x07e0);
    game.ctx->UpdateSubresource(source.texture.Get(),0,nullptr,green.data(),1024,0);
    game.ctx->UpdateSubresource(source.texture.Get(),1,nullptr,red.data(),512,0);
    ComPtr<ID3D11ShaderResourceView> srv;
    check(game.gpu->CreateShaderResourceView(source.texture.Get(),nullptr,&srv),"BC fixture SRV");
    D3D11_SAMPLER_DESC sd{};
    sd.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc=D3D11_COMPARISON_NEVER;sd.MaxAnisotropy=1;
    ComPtr<ID3D11SamplerState> sampler;
    check(game.gpu->CreateSamplerState(&sd,&sampler),"BC fixture sampler");
    game.ctx->PSSetShader(shader.Get(),nullptr,0);
    game.ctx->PSSetShaderResources(0,1,srv.GetAddressOf());
    game.ctx->PSSetSamplers(0,1,sampler.GetAddressOf());
    MaterialCapture capture;
    capture.program(shader.Get(),ps->GetBufferPointer(),ps->GetBufferSize());
    auto stage=[&](UINT expectedLevel) {
        capture.nextFrame();
        MaterialCapture::Pending pending;
        capture.sample(game.ctx.Get(),pending);
        game.fence();
        expect(pending.data && pending.data->textures[0],"No BC fixture texture");
        const auto& image=pending.data->textures[0];
        capture.mapReadback(game.ctx.Get());
        // A nonblocking CPU fallback map can still return WAS_STILL_DRAWING
        // just after the event. Only this single-plane fixture waits. Never
        // remap a successful view or enter this loop for a GPU publication.
        const auto deadline=GetTickCount64()+1000;
        while(!capture.retryBusy(game.ctx.Get())) {
            expect(GetTickCount64()<deadline,"Busy material staging timeout");
            Sleep(1);
        }
        expect(image->blocks || image->pendingCopy,"No usable material copy");
        auto data=capture.take(game.ctx.Get(),pending,[](auto*,auto*,auto&){return false;});
        capture.copyReadback();
        capture.unmapReadback(game.ctx.Get());
        if(!data || !data->textures[0] || data->textures[0]->level!=expectedLevel) {
            std::fprintf(stderr,"BC material read state: %s\n",capture.finish().c_str());
        }
        expect(data && data->textures[0] && data->textures[0]->level==expectedLevel,"Lost the selected BC mip");
        return data;
    };
    std::vector<Snapshot> draws(1);
    auto& s=draws[0];
    const unsigned savedQuality=textureQuality.exchange(0);
    s.material=stage(1);
    expect(s.material->textures[0]->blocks && s.material->textures[0]->pixels.empty(),"Unnecessary CPU readback");
    textureQuality=1;
    auto fallback=stage(1); // The GPU publication has not been consumed yet.
    expect(!fallback->textures[0]->blocks && fallback->textures[0]->pixels.size()==red.size()*8 &&
           !std::memcmp(red.data(),fallback->textures[0]->pixels.data(),red.size()*8),"Busy-page fallback failed");
    s.vs=std::make_shared<Program>();
    const auto* code=static_cast<const BYTE*>(vs->GetBufferPointer());
    s.vs->code.assign(code,code+vs->GetBufferSize());
    s.layout={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0}};
    const auto lens=ClipSource::perspective({1,1},1,.1f,100);
    const float xyz[]={-1,-1,2,1,-1,2,0,1,2}, projection[]={lens.zScale,lens.zBias,.5f,.5f};
    s.stride=12;s.indices={0,1,2};
    s.vb.resize(sizeof(xyz));s.cb.resize(sizeof(projection));
    std::memcpy(s.vb.data(),xyz,sizeof(xyz));std::memcpy(s.cb.data(),projection,sizeof(projection));
    SurfaceMesh mesh;mesh.parts.push_back({0,lens});
    NativeStereo native;
    native.init(eyes.gpu.Get(),draws,mesh,NativeStereo::acquireLights(eyes.gpu.Get(),eyes.ctx.Get(),draws));
    expect(native.count()==1 && native.blockImports()==1 && native.mipViews()==1,"BC material not bound");
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=128;
    d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    d.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target;
    ComPtr<ID3D11RenderTargetView> view;
    check(eyes.gpu->CreateTexture2D(&d,nullptr,&target),"Private target");
    check(eyes.gpu->CreateRenderTargetView(target.Get(),nullptr,&view),"Private RTV");
    TransientImage point;point.w=point.h=1;point.format=d.Format;
    auto probe=eyes.staging(point);
    auto verifyPair=[&](UINT color) {
      for(float x:{-.032f,.032f}) {
        Eye eye;eye.position[0]=x;
        native.draw(eyes.ctx.Get(),view.Get(),128,128,eye);
        const D3D11_BOX centre{64,64,0,65,65,1};
        eyes.ctx->CopySubresourceRegion(probe.Get(),0,0,0,0,target.Get(),0,&centre);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(eyes.ctx->Map(probe.Get(),0,D3D11_MAP_READ,0,&mapped),"Read eye pixel");
        UINT actual{};
        std::memcpy(&actual,mapped.pData,sizeof(actual));
        eyes.ctx->Unmap(probe.Get(),0);
        expect(actual==color,"BC pixel changed in an eye");
      }
    };
    verifyPair(0xff0000ff);
    auto next=[&](UINT width,UINT color) {
        s.material=stage(0);
        const auto& image=*s.material->textures[0];
        expect(image.blocks && image.pixels.empty() && image.w==width && image.h==width &&
               image.pitch==width*2,"Wrong GPU detail size or CPU fallback");
        native.init(eyes.gpu.Get(),draws,mesh,NativeStereo::acquireLights(eyes.gpu.Get(),eyes.ctx.Get(),draws));
        expect(native.count()==1 && native.blockImports()==1 && !native.mipViews(),"Wrong selected BC view");
        verifyPair(color);
    };
    next(512,0xff00ff00);
    textureQuality=2;
    next(512,0xff00ff00);
    // The resource has green mip 0, but the new SRV exposes only red mip 1.
    D3D11_SHADER_RESOURCE_VIEW_DESC limited{};
    srv->GetDesc(&limited);
    limited.Texture2D.MostDetailedMip=1;
    limited.Texture2D.MipLevels=1;
    ComPtr<ID3D11ShaderResourceView> lower;
    check(game.gpu->CreateShaderResourceView(source.texture.Get(),&limited,&lower),"Restricted mip view");
    game.ctx->PSSetShaderResources(0,1,lower.GetAddressOf());
    next(256,0xff0000ff);
    game.ctx->ClearState();
    textureQuality=savedQuality;
    std::puts("PASS: GPU BC1 adaptive detail in both eyes, busy-page CPU fallback and SRV mip restriction.");
}
using Clock=std::chrono::steady_clock;
double millis(Clock::time_point start) {return std::chrono::duration<double,std::milli>(Clock::now()-start).count();}
double median(std::vector<double> x) {std::sort(x.begin(),x.end());return x[x.size()/2];}
#include "ResidentFeedTests.inl"
void fieldCost(Device& game,Device& eyes) {
    // Same number of bindings, dimensions and format as a recorded
    // instanced scene. Measure only transport, without shaders or scene
    // geometry. Both lanes complete all 56 snapshots before recycling.
    constexpr unsigned count=56;
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=512;d.Format=DXGI_FORMAT_R16G16_FLOAT;
    d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> src;
    check(game.gpu->CreateTexture2D(&d,nullptr,&src),"Timing source");
    TransientImage field;
    field.w=d.Width;field.h=d.Height;field.pitch=d.Width*4;field.format=d.Format;
    std::vector<ComPtr<ID3D11Texture2D>> stages;
    std::vector<std::shared_ptr<TransientImage>> images;
    std::vector<std::vector<BYTE>> data;
    for(unsigned i=0;i<count;++i) {
        stages.push_back(game.staging(field));
        images.push_back(std::make_shared<TransientImage>(field));
        data.emplace_back(size_t(field.pitch)*field.h,BYTE(i+1));
    }
    game.ctx->UpdateSubresource(src.Get(),0,nullptr,data[0].data(),field.pitch,0);
    BlockPublisher publisher;
    BlockReader reader;
    BlockViews previous;
    std::vector<double> cpuRead,gpuSubmit,gpuImport,stagedTotal,sharedTotal;
    for(unsigned i=0;i<11;++i) {
        auto start=Clock::now();
        for(auto& t:stages) game.ctx->CopyResource(t.Get(),src.Get());
        game.fence();
        auto read=Clock::now();
        for(unsigned n=0;n<count;++n) game.read(stages[n].Get(),field,data[n].data());
        const double copy=millis(read),elapsed=millis(start);
        publisher.next();
        start=Clock::now();
        for(auto& t:images) {
            t=std::make_shared<TransientImage>(field);
            expect(publisher.stageField(game.ctx.Get(),src.Get(),*t),"Field timing publish");
        }
        publisher.seal();
        const auto submit=millis(start);
        game.fence();
        auto current=reader.read(eyes.gpu.Get(),eyes.ctx.Get(),images);
        eyes.fence();
        const double full=millis(start);
        expect(current.tiles.size()==count && !current.failures,"Missing field during timing");
        if(i>=2) {
            expect(current.reuses==count,"Field pool did not stabilize after two copies");
            cpuRead.push_back(copy);gpuSubmit.push_back(submit);gpuImport.push_back(current.ms);
            stagedTotal.push_back(elapsed);sharedTotal.push_back(full);
        }
        previous=std::move(current);
    }
    std::printf("Fields %u MiB. Median CPU read %.3f ms, GPU submit/import %.3f/%.3f ms. "
                "Including fences, CPU to bytes %.3f ms, GPU to private textures %.3f ms.\n",
                count,median(cpuRead),median(gpuSubmit),median(gpuImport),median(stagedTotal),median(sharedTotal));
}
void benchmark(Device& game,Device& eyes) {
    constexpr unsigned count=960;
    BlockPublisher publisher;
    BlockReader reader;
    std::vector<Source> sources;
    for(auto f:{DXGI_FORMAT_BC1_UNORM,DXGI_FORMAT_BC3_UNORM,DXGI_FORMAT_BC5_UNORM,DXGI_FORMAT_BC3_UNORM}) {
        const auto i=sources.size();
        sources.emplace_back(game,f,f,i==3?128:256,i>=2?128:256,0);
    }
    std::vector<ComPtr<ID3D11Texture2D>> stages;
    std::vector<std::shared_ptr<TransientImage>> images;
    std::vector<std::vector<BYTE>> cpu;
    size_t total=0;
    for(unsigned i=0;i<count;++i) {
        auto& s=sources[i%4];
        stages.push_back(game.staging(s.info));
        images.push_back(std::make_shared<TransientImage>(s.info));
        cpu.emplace_back(s.bytes.size());
        total+=s.bytes.size();
    }
    std::vector<double> gpuSubmit,gpuImport,cpuSubmit,cpuRead;
    BlockViews previous[2];
    for(unsigned frame=0;frame<13;++frame) {
        auto start=Clock::now();
        for(unsigned i=0;i<count;++i) game.ctx->CopyResource(stages[i].Get(),sources[i%4].texture.Get());
        const double stage=millis(start);
        game.fence();
        start=Clock::now();
        for(unsigned i=0;i<count;++i) game.read(stages[i].Get(),sources[i%4].info,cpu[i].data());
        const double read=millis(start);
        publisher.next();
        start=Clock::now();
        for(unsigned i=0;i<count;++i) {
            images[i]->blocks.reset();
            expect(publisher.stage(game.ctx.Get(),sources[i%4].texture.Get(),0,*images[i]),"Benchmark stage");
        }
        const auto submit=millis(start);
        game.fence();
        start=Clock::now();
        publisher.seal();
        const double release=millis(start);
        auto result=reader.read(eyes.gpu.Get(),eyes.ctx.Get(),images);
        expect(result.bytes==total && result.tiles.size()==count && !result.failures,"Incomplete benchmark import");
        if(frame>=4) {
            expect(result.reuses==count,"Benchmark did not reuse every private texture");
            gpuSubmit.push_back(submit+release);gpuImport.push_back(result.ms);
            cpuSubmit.push_back(stage);cpuRead.push_back(read);
        }
        eyes.fence();
        previous[frame%2]=std::move(result);
    }
    std::printf("Median CPU submit/read %.3f/%.3f ms, GPU submit/import %.3f/%.3f ms, %u views, %zu bytes, fences excluded.\n",
        median(cpuSubmit),median(cpuRead),median(gpuSubmit),median(gpuImport),count,total);
}
}
int main(int argc,char** argv) try {
    Device game,eyes;
    if(!game.create()) return 77;
    vr::ComPtr<IDXGIDevice> dx;
    vr::ComPtr<IDXGIAdapter> adapter;
    vr::check(game.gpu.As(&dx),"Game DXGI device");
    vr::check(dx->GetAdapter(&adapter),"Game adapter");
    expect(eyes.create(adapter.Get()) && game.gpu.Get()!=eyes.gpu.Get(),"Private eye device");
    if(argc==2 && std::strcmp(argv[1],"--resident-feed")==0) {
        testResidentFeed(game,eyes);
        vr::check(game.gpu->GetDeviceRemovedReason(),"Source device lost");
        vr::check(eyes.gpu->GetDeviceRemovedReason(),"Eye device lost");
        return 0;
    }
    exercise(game,eyes);
    deltas(game,eyes);
    bcDelta.pair=true;
    deltas(game,eyes);
    expect(bcDelta.paired.load()>=10,"Paired path not exercised");
    bcDelta.pair=false;
    immutableBlocks(game,eyes,false);
    immutableBlocks(game,eyes,true);
    guardedCopies(game,eyes);
    mutableFields(game,eyes);
    fullColourAtlas(game,eyes);
    filtered(game,eyes);
    colourLevels(game,eyes);
    material(game,eyes);
    fieldCost(game,eyes);
    benchmark(game,eyes);
    vr::check(game.gpu->GetDeviceRemovedReason(),"Game device removed");
    vr::check(eyes.gpu->GetDeviceRemovedReason(),"Private eye device removed");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Shared block test failed. %s\n",e.what());
    return 1;
}
