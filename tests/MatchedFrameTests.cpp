// Actual cross-device transfer of two synthetic images on one hardware GPU.
// No game runtime, window, headset or external resources.
#include "MatchedFrame.h"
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
} // namespace

int main() try {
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
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Paired frame test failed. %s\n",e.what());
    return 1;
}
