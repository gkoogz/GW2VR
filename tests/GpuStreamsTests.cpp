#include "GeometryPages.h"
#include "TestDevice.h"
#include <cstdio>
#include <vector>
#include <cstring>
#include <thread>

namespace {
using namespace vr;
void expect(bool pass,const char* why) { if(!pass) throw std::runtime_error(why); }
struct Device {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    bool create(bool warp,IDXGIAdapter* adapter=nullptr) {
        const auto flags=adapter?0u:UINT(D3D11_CREATE_DEVICE_SINGLETHREADED);
        return vr::test::create(warp,adapter,flags,&dev,&ctx);
    }
    void fence() {
        D3D11_QUERY_DESC desc{D3D11_QUERY_EVENT,0};
        ComPtr<ID3D11Query> query;
        check(dev->CreateQuery(&desc,&query),"fixture fence");
        ctx->End(query.Get());
        ctx->Flush();
        const auto end=GetTickCount64()+3000;
        HRESULT result;
        while((result=ctx->GetData(query.Get(),nullptr,0,0))==S_FALSE) {
            expect(GetTickCount64()<end,"fixture fence timeout");
            Sleep(1);
        }
        check(result,"fixture fence failed");
    }
    void verify(ID3D11Buffer* buffer,const std::vector<UINT>& data,UINT offset) {
        D3D11_BUFFER_DESC desc{};
        buffer->GetDesc(&desc);
        expect(desc.ByteWidth>=offset+data.size()*4 && !desc.MiscFlags &&
               desc.BindFlags==D3D11_BIND_VERTEX_BUFFER,"not a private vertex buffer");
        desc.BindFlags=0;
        desc.Usage=D3D11_USAGE_STAGING;
        desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Buffer> read;
        check(dev->CreateBuffer(&desc,nullptr,&read),"fixture staging");
        ctx->CopyResource(read.Get(),buffer);
        D3D11_MAPPED_SUBRESOURCE m{};
        check(ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&m),"fixture read");
        bool good=std::memcmp(static_cast<const BYTE*>(m.pData)+offset,data.data(),data.size()*4)==0;
        ctx->Unmap(read.Get(),0);
        expect(good,"mismatch in shared buffer");
    }
};
#ifdef GW2VR_TEST_STREAM_CANCEL
void prebuild(Device& game,Device& xr) {
    auto handle=std::make_shared<StreamHandle>();
    handle->capacity=2*tiled::rowBytes;
    auto source=[&] {
        auto ticket=std::make_shared<StreamTicket>();
        ticket->handle=handle;
        ticket->bytes=123456;
        ticket->state=StreamTicket::fresh;
        return ticket;
    };
    auto a=source(),b=source();
    StreamPrebuild slot;
    using Request=StreamPrebuild::Request;
    const Request expired(source());
    expect(expired.ticket.expired(),"prebuild extended source lifetime");
    slot.prepare(xr.dev.Get(),expired);
    a->state=StreamTicket::reading;
    expect(!Request(a).bytes,"claimed ticket allowed");
    a->state=StreamTicket::fresh;
    a->bytes=handle->capacity+4;
    expect(!Request(a).bytes,"oversize prebuild allowed");
    a->bytes=b->bytes;
    std::thread([&slot,device=xr.dev.Get(),request=Request(a)]{slot.prepare(device,request);}).join();
    expect(!slot.take(game.dev.Get(),a) && !slot.take(xr.dev.Get(),b),"wrong device or ticket matched");
    a->bytes+=4;
    expect(!slot.take(xr.dev.Get(),a),"wrong byte count matched");
    a->bytes=b->bytes;
    auto blank=slot.take(xr.dev.Get(),a);
    expect(blank && !slot.take(xr.dev.Get(),a),"prebuild missing or consumed twice");
    D3D11_BUFFER_DESC d{};
    blank->GetDesc(&d);
    expect(d.ByteWidth==a->bytes && d.BindFlags==D3D11_BIND_VERTEX_BUFFER &&
           d.Usage==D3D11_USAGE_DEFAULT && !d.MiscFlags && !d.CPUAccessFlags,"prebuilt VB descriptor");
    slot.prepare(xr.dev.Get(),Request(a));
    slot.prepare(xr.dev.Get(),Request(b));
    expect(!slot.take(xr.dev.Get(),a) && slot.take(xr.dev.Get(),b),"new request failed to replace old slot");
    std::puts("PASS: speculative VB identity, lifetime, descriptor, replacement and one-shot handoff.");
}
#endif
void restart(Device& game,Device& xr) {
    constexpr UINT mib=1024u*1024;
    static_assert(!tiled::validCapacity(mib));
    static_assert(tiled::validCapacity(2*mib) && tiled::validCapacity(3*mib));
    static_assert(!tiled::validCapacity(2*mib+1));
    // Destroy both endpoints between cycles while keeping the same devices.
    // Two consecutive 65,568-byte slices exposed the single-row restart bug.
    // A full 1 MiB payload must still work in a larger allocation.
    for(UINT cycle=0;cycle<4;++cycle) {
        StreamPublisher publisher;
        StreamReader reader;
        expect(!publisher.begin(game.ctx.Get(),mib),"single-row pool accepted");
        for(UINT slice:{65568u,mib/2}) {
            expect(publisher.begin(game.ctx.Get(),GeometryPages::streamCapacity),"production pool restart failed");
            D3D11_BUFFER_DESC d{};
            d.BindFlags=D3D11_BIND_VERTEX_BUFFER;
            d.ByteWidth=slice;
            ComPtr<ID3D11Buffer> vb;
            check(game.dev->CreateBuffer(&d,nullptr,&vb),"restart source");
            std::vector<UINT> expected(2*slice/sizeof(UINT));
            for(UINT i=0;i<expected.size();++i) expected[i]=i*517477u+cycle*65537u+slice;
            for(UINT part=0;part<2;++part) {
                const UINT start=part*slice;
                game.ctx->UpdateSubresource(vb.Get(),0,nullptr,expected.data()+start/sizeof(UINT),0,0);
                UINT offset{};
                expect(publisher.append(game.ctx.Get(),vb.Get(),0,slice,offset) && offset==start,
                       "restart slice placement");
            }
            auto ticket=publisher.seal(game.ctx.Get());
            expect(ticket && ticket->bytes==2*slice,"restart publication");
            game.fence();
            auto local=reader.copy(xr.dev.Get(),xr.ctx.Get(),ticket);
            expect(local.Get()!=nullptr,"restart private import");
            xr.verify(local.Get(),expected,0);
        }
    }
}
void fullStream(Device& game,Device& xr) {
    constexpr UINT mib=1024u*1024,chunk=2*mib;
    constexpr UINT cap=GeometryPages::streamCapacity,count=cap/chunk;
    static_assert(cap==48*mib && cap%chunk==0 && cap<=tiled::maxBytes);
    const auto descriptor=tiled::descriptor(cap);
    expect(descriptor.Width==2048 && descriptor.Height==6144,"unexpected tile extent");
    GeometryPages pages;
    StagePool pool;
    GeometryPages::Indices indices;
    StreamReader reader;
    D3D11_BUFFER_DESC d{};
    d.ByteWidth=chunk;
    d.BindFlags=D3D11_BIND_VERTEX_BUFFER;
    ComPtr<ID3D11Buffer> vb,ib;
    check(game.dev->CreateBuffer(&d,nullptr,&vb),"capacity VB");
    const uint16_t faces[]{0,1,2,2,1,UINT16_MAX};
    d.ByteWidth=sizeof(faces);
    d.BindFlags=D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA initial{faces,0,0};
    check(game.dev->CreateBuffer(&d,&initial,&ib),"capacity IB");
    pages.enableGpu(true);
    std::vector<GeometryPages::Slice> slices(count+1);
    std::vector<Snapshot> draws(count+1);
    std::vector<UINT> expected(cap/4),data(chunk/4);
    for(UINT i=0;i<=count;++i) {
        for(UINT j=0;j<data.size();++j) data[j]=517477u*j+i*65537u;
        game.ctx->UpdateSubresource(vb.Get(),0,nullptr,data.data(),0,0);
        if(i<count) std::memcpy(expected.data()+i*(chunk/4),data.data(),chunk);
        draws[i].stride=32;
        expect(pages.stage(game.ctx.Get(),pool,192*mib,{ib.Get(),0,sizeof(faces)},2,
                           {vb.Get(),0,chunk},{},slices[i]),"stream or fallback staging failed");
    }
    pages.sealGpu(game.ctx.Get());
    game.fence();
    pages.map(game.ctx.Get());
    const auto rejected=pages.resolve(draws,slices,indices);
    pages.unmap(game.ctx.Get(),pool);
    indices.finish(draws);
    expect(!rejected && pages.stats.gpuPacked==cap && pages.stats.gpuDraws==count &&
           pages.stats.gpuBytes==cap && pages.stats.payload==chunk+(count+1)*sizeof(faces),
           "48 MiB split or fallback accounting");
    const auto ticket=draws.front().streamedVB;
    expect(ticket && ticket->bytes==cap,"wrong stream extent");
    for(UINT i=0;i<count;++i)
        expect(draws[i].streamedVB==ticket && draws[i].vb.empty() &&
               draws[i].vbOffset==i*chunk && draws[i].vbBytes==chunk,"incorrect span");
    expect(!draws.back().streamedVB && draws.back().vb.size()==chunk &&
           !std::memcmp(draws.back().vb.data(),data.data(),chunk),"overflow data did not survive staging");
    auto local=reader.copy(xr.dev.Get(),xr.ctx.Get(),ticket);
    expect(local.Get()!=nullptr,"full stream failed import");
    xr.verify(local.Get(),expected,0);
}
void packed(Device& game,Device& xr) {
    using Pages=GeometryPages;
    Pages pages;
    StagePool pool;
    Pages::Indices indices;
    StreamReader reader;
    // Two draws with nonzero slot offsets, a third with an out-of-range
    // index. The last draw gets rejected identically in both paths.
    const UINT verts[]{88,11,22,33,44,55,66,77};
    const uint16_t ib[]{99,2,3,4,4,2,5,2,3,4,4,2,UINT16_MAX};
    auto source=[&](UINT bind,UINT size,const void* data) {
        D3D11_BUFFER_DESC d{};
        d.BindFlags=bind;
        d.ByteWidth=size;
        D3D11_SUBRESOURCE_DATA initial{data,0,0};
        ComPtr<ID3D11Buffer> result;
        check(game.dev->CreateBuffer(&d,&initial,&result),"geometry test input");
        return result;
    };
    auto vb=source(D3D11_BIND_VERTEX_BUFFER,sizeof(verts),verts);
    auto index=source(D3D11_BIND_INDEX_BUFFER,sizeof(ib),ib);
    for(UINT k=0;k<5;++k) {
        pages.enableGpu(k>0);
        std::vector<Snapshot> draws(3);
        std::vector<Pages::Slice> slices(3);
        for(UINT i=0;i<3;++i) {
            draws[i].stride=4;
            if(i==1) {
                draws[i].splitVertices=true;
                draws[i].instanceStride=4;
                draws[i].layout={{"POSITION",0,DXGI_FORMAT_R32_FLOAT,0,0,0},
                                 {"TEXCOORD",0,DXGI_FORMAT_R32_FLOAT,0,1,0}};
            }
            const UINT start=i==1?8u:4u;
            expect(pages.stage(game.ctx.Get(),pool,192*1024*1024,{index.Get(),i==2?14u:2u,12},2,
                               {vb.Get(),start,UINT(sizeof(verts))-start},{vb.Get(),4,i==1?24u:8u},slices[i]),
                   "stage packed vertex streams");
        }
        pages.sealGpu(game.ctx.Get());
        game.fence();
        pages.map(game.ctx.Get());
        expect(pages.resolve(draws,slices,indices)==1,"invalid index not rejected");
        pages.unmap(game.ctx.Get(),pool);
        indices.finish(draws);
        expect(draws.size()==2 && draws[0].indices==std::vector<UINT>({0,1,2,2,0,3}) &&
               draws[1].indices==draws[0].indices && draws[0].instances.size()==8 &&
               std::memcmp(draws[0].instances.data(),verts+1,8)==0,"rebase or instances changed");
        expect(draws[1].validInputRows() && draws[1].instances.size()==16 &&
               !std::memcmp(draws[1].instances.data(),verts+3,16),"companion and primary vertices misaligned");
        if(!k) {
            expect(!draws[0].streamedVB && draws[0].vb.size()==16 &&
                   std::memcmp(draws[0].vb.data(),verts+3,16)==0,"lost CPU calibration");
        } else {
            expect(draws[0].streamedVB && draws[1].streamedVB==draws[0].streamedVB &&
                   draws[0].vb.empty() && draws[1].vb.empty() && pages.stats.gpuDraws==2 &&
                   pages.stats.gpuBytes==32 && pages.stats.payload==68,"primary vertex bytes read by CPU");
            auto local=reader.copy(xr.dev.Get(),xr.ctx.Get(),draws[0].streamedVB);
            expect(local && draws[0].vbBytes==16 && draws[1].vbBytes==16,"packed stream failed import");
            xr.verify(local.Get(),{33,44,55,66},draws[0].vbOffset);
            xr.verify(local.Get(),{44,55,66,77},draws[1].vbOffset);
        }
        pages.reset();
        pool.nextFrame();
    }
    pages.clearGpu();
}
}
int main(int argc,char** argv) try {
    using namespace vr;
    const bool warp=vr::test::software(argc,argv);
    Device game,xr;
    if(!game.create(warp)) {std::puts("SKIP: selected D3D11 driver unavailable");return 77;}
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    check(game.dev.As(&dxgi),"DXGI device");
    check(dxgi->GetAdapter(&adapter),"DXGI adapter");
    expect(xr.create(warp,adapter.Get()),"second device creation failed");
#ifdef GW2VR_TEST_STREAM_CANCEL
    prebuild(game,xr);
#endif
    if(!StreamPublisher::supported(game.dev.Get()) || !StreamPublisher::supported(xr.dev.Get())) {
        std::puts("SKIP: no D3D11.2 tiled resources");
        return 77;
    }
    restart(game,xr);
    fullStream(game,xr);
    constexpr UINT extent=4*1024*1024;
    std::vector<UINT> bytes(extent/4);
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth=extent;
    desc.BindFlags=D3D11_BIND_VERTEX_BUFFER;
    ComPtr<ID3D11Buffer> source;
    check(game.dev->CreateBuffer(&desc,nullptr,&source),"fixture source");
    StreamPublisher publisher;
#ifdef GW2VR_TEST_STREAM_CANCEL
    for(unsigned retry=0;retry<32;++retry) {
        expect(publisher.begin(game.ctx.Get(),extent),"cancelled pool not reusable");
        if(retry%2) publisher.afterCopy=[](StreamPublisher& writer){writer.cancel();};
        else publisher.afterCopy=[](StreamPublisher& writer){
            std::thread signal([&]{writer.cancel();writer.cancel();});
            signal.join();
        };
        UINT offset=UINT_MAX;
        expect(!publisher.append(game.ctx.Get(),source.Get(),0,60984,offset) && offset==UINT_MAX,
               "cancelled slice leaked to caller");
        expect(!publisher.seal(game.ctx.Get()),"cancelled copy published a ticket");
    }
    publisher.afterCopy=nullptr;
    std::puts("PASS: cancellation at the vertex-copy return boundary, 16 nested and 16 concurrent.");
#endif
    StreamReader reader;
    ComPtr<ID3D11Buffer> previous;
#ifdef GW2VR_TEST_STREAM_CANCEL
    StreamPrebuild slot;
    reader.prebuild=&slot;
#endif
    std::vector<UINT> old;
    for(UINT k=0;k<100;++k) {
        expect(publisher.begin(game.ctx.Get(),extent),"begin keyed tile transport");
        for(UINT j=0;j<bytes.size();++j) bytes[j]=(k+41)*1331+j*517477;
        game.ctx->UpdateSubresource(source.Get(),0,nullptr,bytes.data(),0,0);
        UINT a{},b{},ignored{};
        expect(!publisher.append(game.ctx.Get(),source.Get(),extent-4,8,ignored),"invalid source accepted");
        expect(publisher.append(game.ctx.Get(),source.Get(),52,2262156,a) && a==0,"first range");
        std::vector<UINT> first(bytes.begin()+13,bytes.begin()+13+2262156/4);
        for(auto& v:bytes) v^=0xdeadbeefu;
        game.ctx->UpdateSubresource(source.Get(),0,nullptr,bytes.data(),0,0);
        expect(publisher.append(game.ctx.Get(),source.Get(),68,1424484,b) && b>=2262156,"second range");
        std::vector<UINT> second(bytes.begin()+17,bytes.begin()+17+1424484/4);
        expect(!publisher.append(game.ctx.Get(),source.Get(),0,extent,ignored),"pool overflow");
        auto ticket=publisher.seal(game.ctx.Get());
        expect(ticket && ticket->bytes==b+1424484,"shared texture publication");
        game.fence();
        expect(!publisher.begin(game.ctx.Get(),extent),"overwrote unconsumed ticket");
#ifdef GW2VR_TEST_STREAM_CANCEL
        if(k%2) slot.prepare(xr.dev.Get(),StreamPrebuild::Request(ticket));
#endif
        auto acquired=reader.copy(xr.dev.Get(),xr.ctx.Get(),ticket);
        expect(acquired.Get()!=nullptr,"failed private import");
#ifdef GW2VR_TEST_STREAM_CANCEL
        expect(reader.cost.requested && reader.cost.hit==bool(k%2) && (!reader.cost.hit || !reader.cost.createUs),
               "wrong allocation path in alternating prebuild and fallback");
#endif
        expect(!reader.copy(xr.dev.Get(),xr.ctx.Get(),ticket),"one-shot import repeated");
        xr.verify(acquired.Get(),first,a);
        xr.verify(acquired.Get(),second,b);
        if(previous) xr.verify(previous.Get(),old,0);
        old=first;
        previous=acquired;
    }
    packed(game,xr);
    std::puts("PASS: rejected 1 MiB pools, verified 4 production stream starts, full 48 MiB import and CPU overflow, 100 exact CopyTiles transfers, private copies, CPU calibration, rebasing and malformed indices.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
