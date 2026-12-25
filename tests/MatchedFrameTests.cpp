// Actual cross-device transfer of two synthetic images on one hardware GPU.
// No game runtime, window, headset or external resources.
#include "MatchedFrame.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
using namespace vr;
void expect(bool ok,const char* reason) {
    if(!ok) throw std::runtime_error(reason);
}
struct Hardware {
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext> ctx;
    bool create(IDXGIAdapter* adapter=nullptr) {
        return SUCCEEDED(D3D11CreateDevice(adapter,adapter?D3D_DRIVER_TYPE_UNKNOWN:D3D_DRIVER_TYPE_HARDWARE,
            nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&gpu,nullptr,&ctx));
    }
    ComPtr<ID3D11Texture2D> make(UINT w,UINT h,DXGI_FORMAT fmt,const void* src) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.Format=fmt;
        d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA initial{src,w*4,0};
        ComPtr<ID3D11Texture2D> result;
        check(gpu->CreateTexture2D(&d,&initial,&result),"Synthetic publisher input");
        return result;
    }
    void verify(ID3D11ShaderResourceView* view,UINT w,UINT h,DXGI_FORMAT format,const void* pixels) {
        expect(view!=nullptr,"Missing local plane");
        ComPtr<ID3D11Device> owner;
        view->GetDevice(&owner);
        expect(owner.Get()==gpu.Get(),"Consumer did not own the local texture");
        ComPtr<ID3D11Resource> resource;
        ComPtr<ID3D11Texture2D> source,staging;
        view->GetResource(&resource);
        check(resource.As(&source),"Read local image");
        D3D11_TEXTURE2D_DESC desc{};
        source->GetDesc(&desc);
        expect(desc.Width==w && desc.Height==h && desc.Format==format && !desc.MiscFlags &&
               desc.ArraySize==1 && desc.MipLevels==1 && desc.SampleDesc.Count==1,
               "Consumer texture has wrong shape, format or sharing flags");
        desc.BindFlags=0;
        desc.Usage=D3D11_USAGE_STAGING;
        desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(gpu->CreateTexture2D(&desc,nullptr,&staging),"Readback texture");
        ctx->CopyResource(staging.Get(),source.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped),"Readback map");
        bool exact=mapped.RowPitch>=w*4;
        for(UINT y=0;y<h && exact;++y)
            exact=std::memcmp(static_cast<const BYTE*>(mapped.pData)+size_t(y)*mapped.RowPitch,
                              static_cast<const BYTE*>(pixels)+size_t(y)*w*4,w*4)==0;
        ctx->Unmap(staging.Get(),0);
        expect(exact,"Image contents changed across device handoff");
    }
};
struct Pair {
    FrameInfo info;
    std::vector<uint32_t> rgb;
    std::vector<float> z;
    DXGI_FORMAT viewFormat;
    ComPtr<ID3D11Texture2D> color,depth;
    Pair(Hardware& producer,UINT w,UINT h,UINT seq,DXGI_FORMAT colorFormat,DXGI_FORMAT depthFormat,
         DXGI_FORMAT expected):rgb(size_t(w)*h),z(size_t(w)*h),viewFormat(expected) {
        info.width=w;info.height=h;
        info.lens={1.f,float(h)/w};
        info.sequence=seq;
        info.zFar=1000.f+seq;
        info.camera.front[2]=1;
        info.camera.up[1]=1;
        info.camera.position[0]=float(seq);
        for(UINT y=0;y<h;++y) for(UINT x=0;x<w;++x) {
            const auto i=size_t(y)*w+x;
            rgb[i]=0xff000000u|((x*11u+y*61u+seq*977u)&0x00ffffffu);
            z[i]=(1.f+float((x*7u+y*19u+seq*13u)%900u))/1024.f;
        }
        color=producer.make(w,h,colorFormat,rgb.data());
        depth=producer.make(w,h,depthFormat,z.data());
    }
    MatchedFrame publish(FramePublisher& publisher,Hardware& producer) const {
        MatchedFrame frame;
        expect(publisher.capture(producer.ctx.Get(),color.Get(),depth.Get(),info,frame),
               "GPU pair publication failed");
        producer.ctx->Flush();
        expect(frame.color && frame.depth && frame.color!=frame.depth,"Incomplete paired handles");
        return frame;
    }
    void verify(Hardware& reader,const Sample& sample) const {
        expect(sample.info.width==info.width && sample.info.height==info.height &&
               sample.info.lens.tanY==info.lens.tanY && sample.info.zFar==info.zFar &&
               sample.info.sequence==info.sequence && sample.info.camera.position[0]==info.camera.position[0] &&
               !sample.color,"Mismatched camera, sequence or unexpected HUD");
        reader.verify(sample.world.Get(),info.width,info.height,viewFormat,rgb.data());
        reader.verify(sample.depth.Get(),info.width,info.height,DXGI_FORMAT_R32_FLOAT,z.data());
    }
};
void receive(Hardware& reader,const MatchedFrame& frame,Sample& current,MatchedFrame::Imports* cache=nullptr) {
    const auto due=GetTickCount64()+3000;
    while(!frame.read(reader.gpu.Get(),reader.ctx.Get(),current,cache)) {
        expect(GetTickCount64()<due,"No paired handoff before timeout");
        Sleep(1);
    }
}
void exercise(Hardware& producer,Hardware& reader) {
    FramePublisher publisher;
    constexpr auto bgra=DXGI_FORMAT_B8G8R8A8_UNORM;
    constexpr auto rgba=DXGI_FORMAT_R8G8B8A8_UNORM;
    constexpr auto depth=DXGI_FORMAT_R32_FLOAT;
    const auto a=Pair(producer,259,137,1,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,DXGI_FORMAT_R32_TYPELESS,bgra);
    const auto b=Pair(producer,259,137,2,bgra,depth,bgra);
    const auto c=Pair(producer,259,137,3,DXGI_FORMAT_R8G8B8A8_TYPELESS,depth,rgba);
    const auto d=Pair(producer,123,79,4,rgba,depth,rgba);
    MatchedFrame::Imports cache;
    Sample current;
    auto first=a.publish(publisher,producer);
    receive(reader,first,current,&cache);
    a.verify(reader,current);
    const auto old=current;
    const auto oldCache=cache;
    expect(!first.read(reader.gpu.Get(),reader.ctx.Get(),current),"Pair readable twice without another publish");
    a.verify(reader,current);

    auto next=b.publish(publisher,producer);
    expect(next.color==first.color && next.depth==first.depth,"Same descriptors failed to reuse the pair");
    auto malformed=next;
    ++malformed.info.width;
    expect(!malformed.read(reader.gpu.Get(),reader.ctx.Get(),current),"Wrong receiver dimensions accepted");
    expect(!next.read(reader.gpu.Get(),producer.ctx.Get(),current),"Wrong consumer context accepted");
    // Fail on the second plane after the first key was acquired. The
    // untouched matching pair must still be readable on a second attempt.
    FramePublisher unrelated;
    auto other=d.publish(unrelated,producer);
    malformed=next;
    malformed.depth=other.depth;
    expect(!malformed.read(reader.gpu.Get(),reader.ctx.Get(),current),"Another frame's depth accepted");
    a.verify(reader,current);
    receive(reader,next,current,&cache);
    b.verify(reader,current);
    expect(oldCache.color.src==cache.color.src && oldCache.depth.src==cache.depth.src,"Repeated import reopened handles");
    a.verify(reader,old);

    auto changed=c.publish(publisher,producer);
    receive(reader,changed,current,&cache);
    c.verify(reader,current);
    expect(oldCache.color.src!=cache.color.src && oldCache.depth.src==cache.depth.src,"Format change retained wrong plane");
    auto resized=d.publish(publisher,producer);
    receive(reader,resized,current,&cache);
    d.verify(reader,current);
    a.verify(reader,old);
    expect(!publisher.capture(producer.ctx.Get(),c.color.Get(),d.depth.Get(),c.info,resized) &&
           !resized.color && !resized.depth,"Mismatched source planes published or stale handles returned");
    auto wrong=d.info;
    ++wrong.height;
    expect(!publisher.capture(producer.ctx.Get(),d.color.Get(),d.depth.Get(),wrong,resized),
           "Mismatched metadata accepted");
    expect(!publisher.capture(reader.ctx.Get(),d.color.Get(),d.depth.Get(),d.info,resized),
           "Wrong producer context accepted");
    const auto recovered=d.publish(publisher,producer);
    receive(reader,recovered,current,&cache);
    d.verify(reader,current);
    // A scene can be replaced before anyone reads it. The surfaces stay
    // and the reader gets the newer picture with the newer camera.
    const auto unread=a.publish(publisher,producer);
    const auto newer=b.publish(publisher,producer);
    expect(newer.color==unread.color && newer.depth==unread.depth && newer.colorTag==unread.colorTag &&
           newer.depthTag==unread.depthTag,"An unread frame forced new shared textures");
    receive(reader,newer,current,&cache);
    b.verify(reader,current);
    expect(!newer.read(reader.gpu.Get(),reader.ctx.Get(),current),"Replaced frame readable twice");
    expect(producer.gpu->GetDeviceRemovedReason()==S_OK && reader.gpu->GetDeviceRemovedReason()==S_OK,
           "Device removed during transfer");
    std::puts("PASS: paired color and depth, full-row checks, handle reuse, format/size changes, old view and rejection.");
}
// A scene's own colour and depth stay in use over several scenes. Their
// private pictures are written again once no scene shows them (src/
// ScenePictures.h): the same bytes for every scene, a held scene is never
// touched, every scene has a view of its own, and the pictures made stop at
// what is held plus one. Then the price on the reading thread at the size of
// a monitor, made anew and written again by turns.
void kept(Hardware& producer,Hardware& reader,bool timing) {
    constexpr auto bgra=DXGI_FORMAT_B8G8R8A8_UNORM;
    constexpr auto depth=DXGI_FORMAT_R32_FLOAT;
    const Pair pairs[3]{Pair(producer,259,137,11,bgra,depth,bgra),Pair(producer,259,137,12,bgra,depth,bgra),
                        Pair(producer,259,137,13,bgra,depth,bgra)};
    FramePublisher publisher;
    MatchedFrame::Imports cache;
    cache.keep(4);
    struct Held {Sample scene;int of;};
    std::vector<Held> held;
    const ID3D11ShaderResourceView* last[2]{};
    auto scene=[&](int i,size_t keepScenes) {
        Sample current;
        receive(reader,pairs[i%3].publish(publisher,producer),current,&cache);
        pairs[i%3].verify(reader,current);
        expect(current.world.Get()!=last[0] && current.depth.Get()!=last[1],"A scene came with the view of the scene before");
        for(auto& h:held) {
            expect(h.scene.world!=current.world && h.scene.depth!=current.depth,"A new scene took the view of a scene still shown");
            ComPtr<ID3D11Resource> mine,theirs;
            h.scene.world->GetResource(&mine);current.world->GetResource(&theirs);
            expect(mine!=theirs,"A new scene was written into the picture of a scene still shown");
            pairs[h.of%3].verify(reader,h.scene);
        }
        last[0]=current.world.Get();last[1]=current.depth.Get();
        held.push_back({std::move(current),i});
        while(held.size()>keepScenes) held.erase(held.begin());
    };
    int i=0;
    for(;i<12;++i) scene(i,3);
    // Three shown and the one being read: four of each, however many scenes.
    expect(cache.color.made==4 && cache.depth.made==4,"Scene pictures were made anew although free ones existed");
    // More scenes in use than places: new pictures, nothing shared, no fault.
    for(;i<20;++i) scene(i,6);
    const auto most=cache.color.made;
    expect(most>4 && most<=4+8 && cache.depth.made==most,"Scenes beyond the kept places did not get pictures of their own");
    for(;i<32;++i) scene(i,2);
    expect(cache.color.made<=most+1 && cache.depth.made==cache.color.made,"Pictures were not written again after the scenes in use became few");
    // Without places every scene has new pictures, as before.
    cache.keep(0);
    expect(!cache.color.keeps() && !cache.depth.keeps(),"Switched off, pictures were still kept");
    const auto before=cache.color.made;
    for(;i<35;++i) scene(i,2);
    expect(cache.color.made==before+3,"Switched off, a picture was still written again");
    held.clear();
    std::printf("Scene pictures on the eye side: %u made for the first 12 scenes with three in use (was 12).\n",4u);
    if(!timing) return;
    constexpr UINT w=2560,h=1440;
    std::vector<uint32_t> rgb(size_t(w)*h,0xff204060u);
    std::vector<float> z(size_t(w)*h,.5f);
    auto colour=producer.make(w,h,bgra,rgb.data()),deep=producer.make(w,h,depth,z.data());
    FrameInfo info{};
    info.width=w;info.height=h;info.lens={1.f,float(h)/w};info.zFar=1000;info.camera.front[2]=info.camera.up[1]=1;
    FramePublisher big;
    MatchedFrame::Imports lane[2];
    lane[1].keep(4);
    std::vector<double> cost[2];
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    for(int round=0;round<4;++round) for(int kind=0;kind<2;++kind) {
        constexpr int reads=30;
        double sum=0;
        std::vector<Sample> shown; // two scenes in use, as on the eye side
        for(int n=0;n<reads;++n) {
            MatchedFrame frame;
            info.sequence=unsigned(1000+n);
            expect(big.capture(producer.ctx.Get(),colour.Get(),deep.Get(),info,frame),"large pair");
            producer.ctx->Flush();
            Sample current;
            LARGE_INTEGER a,b;
            QueryPerformanceCounter(&a);
            // Taking the new scene and letting the oldest go, as the eye
            // side does: a picture made anew is also one thrown away.
            expect(frame.read(reader.gpu.Get(),reader.ctx.Get(),current,&lane[kind]),"large pair read");
            shown.push_back(std::move(current));
            if(shown.size()>2) shown.erase(shown.begin());
            reader.ctx->Flush();
            QueryPerformanceCounter(&b);
            sum+=1e6*double(b.QuadPart-a.QuadPart)/double(f.QuadPart);
        }
        cost[kind].push_back(sum/reads);
    }
    for(auto& c:cost) std::sort(c.begin(),c.end());
    std::printf("Reading a scene's 2560 x 1440 colour and depth, microseconds of the reading thread per scene over 4 turns of 30 each: "
                "made anew least %.0f median %.0f, written again least %.0f median %.0f (%u pictures made for 120 scenes).\n",
                cost[0][0],.5*(cost[0][1]+cost[0][2]),cost[1][0],.5*(cost[1][1]+cost[1][2]),lane[1].color.made);
}
} // namespace

int main(int argc,char** argv) try {
    using namespace vr;
    Hardware producer,reader;
    if(!producer.create()) {
        std::puts("No hardware D3D11 adapter. Skipping paired transfer.");
        return 77;
    }
    ComPtr<IDXGIDevice> dx;
    ComPtr<IDXGIAdapter> adapter;
    check(producer.gpu.As(&dx),"Get producer device");
    check(dx->GetAdapter(&adapter),"Get producer adapter");
    expect(reader.create(adapter.Get()) && producer.gpu.Get()!=reader.gpu.Get() &&
           sameAdapter(adapterId(producer.gpu.Get()),adapterId(reader.gpu.Get())),
           "Failed to create a second device on the producer adapter");
    exercise(producer,reader);
    kept(producer,reader,argc>1 && std::strcmp(argv[1],"--cost")==0);
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Paired frame test failed. %s\n",e.what());
    return 1;
}
