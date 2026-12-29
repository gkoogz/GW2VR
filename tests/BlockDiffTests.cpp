#include "BlockDiff.h"
#include "TestDevice.h"
#include <algorithm>
#include <dxgi1_2.h>

namespace {
using Microsoft::WRL::ComPtr;
using Diff=vr::BlockDiff;
using Flags=std::array<UINT,2048>;
using Rect=Diff::Rect;
void expect(bool ok,const char* why) {if(!ok) throw std::runtime_error(why);}
struct Fixture {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Query> event;
    UINT retried{},reads{};
    bool init(bool warp) {
        if(!vr::test::create(warp,nullptr,D3D11_CREATE_DEVICE_SINGLETHREADED,&device,&ctx) ||
           (!warp && !vr::test::hardware(device.Get()))) return false;
        const D3D11_QUERY_DESC spec{D3D11_QUERY_EVENT,0};
        expect(SUCCEEDED(device->CreateQuery(&spec,&event)),"Fence");
        return true;
    }
    void finish() {
        ctx->End(event.Get());
        ctx->Flush();
        const auto end=GetTickCount64()+4000;
        HRESULT hr{};
        while((hr=ctx->GetData(event.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH))==S_FALSE) {
            expect(GetTickCount64()<end,"Fence timeout");
            SwitchToThread();
        }
        expect(hr==S_OK,"Device error");
    }
    void complete(Diff& diff,Flags& flags) {
        finish();
        ++reads;
        if(diff.poll(ctx.Get(),flags)) return;
        ++retried;
        const auto end=GetTickCount64()+2000;
        do {
            expect(std::all_of(flags.begin(),flags.end(),[](UINT v){return v!=0;}),"Busy read reported hits");
            expect(GetTickCount64()<end,"Read after fence");
            SwitchToThread();
        } while(!diff.poll(ctx.Get(),flags));
    }
    ComPtr<ID3D11Texture2D> page(UINT w,UINT h,UINT stride,bool shared=false) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        if(shared) d.MiscFlags=D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX|D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
        d.Format=stride==8 ? DXGI_FORMAT_R16G16B16A16_UINT : DXGI_FORMAT_R32G32B32A32_UINT;
        ComPtr<ID3D11Texture2D> atlas;
        expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&atlas)),"Atlas");
        return atlas;
    }
};
void compare(Fixture& gpu,UINT stride) {
    constexpr UINT w=137,h=133;
    auto atlas=gpu.page(w,h,stride);
    auto* ctx=gpu.ctx.Get();
    Diff diff;
    Flags flags{};
    const auto changed=[](UINT n){return n!=0;};
    const auto allChanged=[&] {return std::all_of(flags.begin(),flags.end(),changed);};
    std::vector<BYTE> previous(w*h*stride);
    for(size_t i=0;i<previous.size();++i) previous[i]=BYTE((i*173)^(i>>12)^(i>>3));
    ctx->UpdateSubresource(atlas.Get(),0,nullptr,previous.data(),w*stride,0);
    std::vector<Rect> rects{{0,0,7,8,37,51,0},{100,77,51,40,37,56,2047},
                            {50,60,30,20,5,7,0},{20,76,20,76,43,33,3}};
    expect(!diff.submit(ctx,atlas.Get(),rects),"Accepted unseeded comparisons");
    expect(!diff.poll(ctx,flags) && allChanged(),"Unseeded poll");
    expect(diff.submit(ctx,atlas.Get(),{}),"Seed");
    expect(diff.poll(ctx,flags) && allChanged(),"Empty seed reported hits");
    // Repack the textures, then flip one bit in each byte of the smallest
    // mip in turn. The other rectangles should still compare equal.
    for(UINT iteration=0;iteration<stride+2;++iteration) {
        auto current=previous;
        for(const auto& r:rects) for(UINT y=0;y<r.h;++y)
            std::memcpy(&current[((r.y+y)*w+r.x)*stride],&previous[((r.oldY+y)*w+r.oldX)*stride],r.w*stride);
        const bool different=iteration>0 && iteration<=stride;
        if(different) current[(66*w+54)*stride+iteration-1]^=0x80;
        current[(52*w+4)*stride]^=0x01; // Outside all compared rectangles.
        ctx->UpdateSubresource(atlas.Get(),0,nullptr,current.data(),w*stride,0);
        expect(diff.submit(ctx,atlas.Get(),rects),"Compare");
        gpu.complete(diff,flags);
        expect(bool(flags[0])==different && !flags[2047] && !flags[3] && flags[42],"Moved or changed mip");
        expect(!diff.poll(ctx,flags) && allChanged(),"Consumed a stale report twice");
        previous.swap(current);
    }
    // A later success for the same id must never mask a failed comparison.
    rects.clear();
    for(UINT level=0;level<6;++level) for(UINT id=0;id<2048;++id) {
        auto x=id%64,y=id/64+(level ? 32u:0u);
        rects.push_back({x,y,x,y,1,1,id});
    }
    previous[0]^=1;
    previous[(31*w+63)*stride]^=2;
    ctx->UpdateSubresource(atlas.Get(),0,nullptr,previous.data(),w*stride,0);
    expect(diff.submit(ctx,atlas.Get(),rects),"Full batch");
    gpu.complete(diff,flags);
    for(UINT id=0;id<2048;++id) expect(bool(flags[id])==(id==0 || id==2047),"Wrong id");
    for(auto bad:std::vector<Rect>{{w,0,0,0,1,1,0},{1,2,3,~0u,1,1,0},{0,0,0,0,1,1,2048},
                                   {0,0,0,0,0,3,7},{0,0,0,0,~0u,4,0}}) {
        expect(diff.submit(ctx,atlas.Get(),{}),"Reseed");
        expect(!diff.submit(ctx,atlas.Get(),{bad}),"Invalid rectangle");
        expect(!diff.poll(ctx,flags) && allChanged(),"Invalid rectangle kept confirmations");
    }
    diff.reset();
    expect(!diff.submit(ctx,atlas.Get(),rects),"Reset kept old texture");
    std::printf("Exact %u-byte blocks, moved rectangles, tails and 2048 ids passed.\n",stride);
}
void state(Fixture& gpu) {
    Diff diff;
    Flags flags{};
    auto* device=gpu.device.Get();
    auto* ctx=gpu.ctx.Get();
    auto atlas=gpu.page(64,64,8);
    auto game=gpu.page(32,32,8);
    auto other=gpu.page(16,16,8);
    std::vector<BYTE> data(64*64*8,127);
    ctx->UpdateSubresource(atlas.Get(),0,nullptr,data.data(),64*8,0);
    expect(diff.submit(ctx,atlas.Get(),{}),"Seed state check");
    const std::vector<Rect> rects{{0,0,0,0,64,64,3}};

    // A caller-supplied compute shader uses a dynamic class and a structured
    // UAV with a nonzero hidden counter. Both have to survive the comparison.
    static const char code[]=R"(
interface Operation { uint value(); };
class Known : Operation { uint value() {return 91;} };
class Other : Operation { uint value() {return 101;} };
Operation op;
RWStructuredBuffer<uint> dest : register(u0);
[numthreads(1,1,1)]
void main() { uint index=dest.IncrementCounter();dest[index]=op.value(); }
)";
    ComPtr<ID3DBlob> blob;
    ComPtr<ID3D11ClassLinkage> link;
    ComPtr<ID3D11ComputeShader> shader;
    ComPtr<ID3D11ClassInstance> instance;
    expect(SUCCEEDED(D3DCompile(code,sizeof(code)-1,nullptr,nullptr,nullptr,"main","cs_5_0",
                               0,0,&blob,nullptr)),"Game shader compile");
    expect(SUCCEEDED(device->CreateClassLinkage(&link)) &&
           SUCCEEDED(device->CreateComputeShader(blob->GetBufferPointer(),blob->GetBufferSize(),link.Get(),&shader)) &&
           SUCCEEDED(link->CreateClassInstance("Known",0,0,0,0,&instance)),"Game shader link");
    D3D11_BUFFER_DESC d{};
    d.ByteWidth=64;d.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
    d.StructureByteStride=4;d.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    ComPtr<ID3D11Buffer> counter,stage;
    expect(SUCCEEDED(device->CreateBuffer(&d,nullptr,&counter)),"Counter buffer");
    d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    d.BindFlags=d.StructureByteStride=d.MiscFlags=0;
    expect(SUCCEEDED(device->CreateBuffer(&d,nullptr,&stage)),"Counter staging");
    D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
    u.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
    u.Buffer.NumElements=16;u.Buffer.Flags=D3D11_BUFFER_UAV_FLAG_COUNTER;
    ComPtr<ID3D11UnorderedAccessView> output;
    ComPtr<ID3D11ShaderResourceView> input;
    ComPtr<ID3D11RenderTargetView> target;
    expect(SUCCEEDED(device->CreateUnorderedAccessView(counter.Get(),&u,&output)) &&
           SUCCEEDED(device->CreateShaderResourceView(game.Get(),nullptr,&input)) &&
           SUCCEEDED(device->CreateRenderTargetView(other.Get(),nullptr,&target)),"Game views");
    UINT initial=9;
    ctx->CSSetShader(shader.Get(),instance.GetAddressOf(),1);
    ctx->CSSetUnorderedAccessViews(0,1,output.GetAddressOf(),&initial);
    ctx->CSSetShaderResources(0,1,input.GetAddressOf());
    ctx->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
    expect(diff.submit(ctx,atlas.Get(),rects),"State comparison");
    gpu.complete(diff,flags);
    expect(!flags[3],"State comparison mismatch");
    ComPtr<ID3D11ShaderResourceView> savedInput;
    ComPtr<ID3D11UnorderedAccessView> savedOutput;
    ComPtr<ID3D11RenderTargetView> savedTarget;
    ComPtr<ID3D11ClassInstance> savedClass;
    ComPtr<ID3D11ComputeShader> savedShader;
    UINT count=1;
    ctx->CSGetShader(&savedShader,&savedClass,&count);
    ctx->CSGetShaderResources(0,1,&savedInput);
    ctx->CSGetUnorderedAccessViews(0,1,&savedOutput);
    ctx->OMGetRenderTargets(1,&savedTarget,nullptr);
    expect(count==1 && savedClass==instance && savedShader==shader && savedInput==input &&
           savedOutput==output && savedTarget==target,"Lost game bindings");
    ctx->Dispatch(1,1,1);
    ctx->CopyResource(stage.Get(),counter.Get());
    D3D11_MAPPED_SUBRESOURCE map{};
    expect(SUCCEEDED(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&map)),"Read counter");
    const auto value=static_cast<const UINT*>(map.pData)[initial];
    ctx->Unmap(stage.Get(),0);
    expect(value==91,"Counter value or dynamic shader lost");
    ctx->ClearState();

    D3D11_QUERY_DESC q{D3D11_QUERY_OCCLUSION_PREDICATE,0};
    ComPtr<ID3D11Predicate> predicate,saved;
    expect(SUCCEEDED(device->CreatePredicate(&q,&predicate)),"Predicate");
    ctx->Begin(predicate.Get());
    ctx->End(predicate.Get());
    ctx->SetPredication(predicate.Get(),TRUE);
    expect(!diff.submit(ctx,atlas.Get(),rects) && !diff.poll(ctx,flags),"Predicated comparison");
    BOOL expected{};
    ctx->GetPredication(&saved,&expected);
    expect(saved==predicate && expected,"Predicate lost");
    ctx->SetPredication(nullptr,FALSE);
    expect(!diff.submit(ctx,atlas.Get(),rects),"Skipped copy kept history");
    expect(diff.submit(ctx,atlas.Get(),{}),"Seed after predicate");
    expect(diff.submit(ctx,atlas.Get(),rects),"Unread comparison");
    data.back()^=1;
    ctx->UpdateSubresource(atlas.Get(),0,nullptr,data.data(),64*8,0);
    expect(diff.submit(ctx,atlas.Get(),rects),"Superseding comparison");
    gpu.complete(diff,flags);
    expect(flags[3],"Stale success accepted");
    std::puts("Compute class, UAV counter, graphics bindings, predicate and superseded results passed.");
}
void paired(Fixture& gpu,UINT stride,bool warp) {
    auto* ctx=gpu.ctx.Get();
    ComPtr<ID3D11Device> other;
    ComPtr<ID3D11DeviceContext> reader;
    ComPtr<ID3D11Device1> eyes;
    {
        ComPtr<IDXGIDevice> dx;
        ComPtr<IDXGIAdapter> adapter;
        expect(SUCCEEDED(gpu.device.As(&dx)) && SUCCEEDED(dx->GetAdapter(&adapter)) &&
               vr::test::create(warp,adapter.Get(),0,&other,&reader) && SUCCEEDED(other.As(&eyes)),
               "Second device");
    }
    ComPtr<ID3D11Texture2D> page[2],opened[2],read;
    ComPtr<IDXGIKeyedMutex> lock[2],eye[2];
    for(UINT i=0;i<2;++i) {
        page[i]=gpu.page(64,64,stride,true);
        ComPtr<IDXGIResource1> resource;
        HANDLE handle{};
        expect(SUCCEEDED(page[i].As(&lock[i])) && lock[i]->AcquireSync(0,0)==S_OK &&
               SUCCEEDED(page[i].As(&resource)) && SUCCEEDED(resource->CreateSharedHandle(nullptr,
                   DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE,nullptr,&handle)),"Keyed page");
        auto hr=eyes->OpenSharedResource1(handle,IID_PPV_ARGS(&opened[i]));
        CloseHandle(handle);
        expect(SUCCEEDED(hr) && SUCCEEDED(opened[i].As(&eye[i])),"Second-device open");
        if(!read) {
            D3D11_TEXTURE2D_DESC d{};
            page[i]->GetDesc(&d);
            d.BindFlags=d.MiscFlags=0;
            d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            expect(SUCCEEDED(eyes->CreateTexture2D(&d,nullptr,&read)),"Second-device staging");
        }
    }
    Diff diff;
    Flags flags{};
    const std::vector<Rect> rects{{0,0,0,0,64,32,0},{0,32,0,32,64,32,1}};
    std::vector<BYTE> data(64*64*stride,76);
    for(UINT i=0;i<16;++i) {
        const UINT next=i%2,old=1-next;
        const bool seed=!i || i==8;
        const bool changed=i%3==0;
        if(changed) data.back()^=1;
        ctx->UpdateSubresource(page[next].Get(),0,nullptr,data.data(),64*stride,0);
        bool ok=seed ? diff.submitPair(ctx,page[next].Get(),nullptr,{}) :
                      diff.submitPair(ctx,page[next].Get(),page[old].Get(),rects);
        expect(ok,"Submit two pages");
        expect(lock[next]->ReleaseSync(1)==S_OK,"Publish");
        gpu.complete(diff,flags);
        expect(bool(flags[0])==seed && bool(flags[1])==(changed || seed),"Wrong page history");
        const bool filtered=i%5==3;
        if(!filtered) {
            expect(eye[next]->AcquireSync(1,0)==S_OK,"Eye acquire");
            reader->CopyResource(read.Get(),opened[next].Get());
            expect(eye[next]->ReleaseSync(0)==S_OK,"Eye release");
            D3D11_MAPPED_SUBRESOURCE m{};
            expect(SUCCEEDED(reader->Map(read.Get(),0,D3D11_MAP_READ,0,&m)),"Eye map");
            for(UINT y=0;y<64;++y)
                expect(!std::memcmp(data.data()+64*stride*y,static_cast<BYTE*>(m.pData)+y*m.RowPitch,
                    64*stride),"Published blocks altered");
            reader->Unmap(read.Get(),0);
        }
        expect(lock[next]->AcquireSync(filtered?1:0,0)==S_OK,"Producer reacquire");
    }
    expect(!diff.submitPair(ctx,page[0].Get(),page[0].Get(),rects),"Page aliases predecessor");
    expect(diff.submitPair(ctx,page[0].Get(),nullptr,{}),"Reseed");
    expect(!diff.submitPair(ctx,page[1].Get(),nullptr,rects),"Accepted missing predecessor");
    auto wrong=gpu.page(64,64,stride);
    expect(diff.submitPair(ctx,page[0].Get(),nullptr,{}),"Reseed");
    expect(!diff.submitPair(ctx,page[1].Get(),wrong.Get(),rects),"Accepted wrong lane");
    expect(!diff.poll(ctx,flags),"Invalid pair kept results");
    for(auto& l:lock) expect(l->ReleaseSync(0)==S_OK,"Producer release");
    std::printf("Alternating %u-byte pages across two keyed devices passed.\n",stride);
}
}
int main(int argc,char** argv) try {
    const bool warp=vr::test::software(argc,argv,vr::test::Devices::paired);
    Fixture gpu;
    if(!gpu.init(warp)) return 77;
    expect(Diff::warmup(),"Shader compilation");
    for(UINT stride:{8u,16u}) compare(gpu,stride);
    state(gpu);
    for(UINT stride:{8u,16u}) paired(gpu,stride,warp);
    std::printf("Staging readbacks busy at first probe after query %u of %u.\n",gpu.retried,gpu.reads);
    expect(SUCCEEDED(gpu.device->GetDeviceRemovedReason()),"Device lost");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Block comparison test failed. %s\n",e.what());
    return 1;
}
