#include "ImmutableImages.h"
#include <cstdio>
#include <stdexcept>
#include <array>

using namespace vr;
using Microsoft::WRL::ComPtr;
void expect(bool v,const char* message) {
    if(!v) throw std::runtime_error(message);
}
int main() try {
    ComPtr<ID3D11Device> dev;
    expect(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&dev,nullptr,nullptr)),"device");
    auto create=[&](D3D11_USAGE usage) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=8;
        d.SampleDesc.Count=d.MipLevels=d.ArraySize=1;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.Usage=usage;
        std::array<uint32_t,64> p{};
        D3D11_SUBRESOURCE_DATA data{p.data(),32,0};
        ComPtr<ID3D11Texture2D> t;
        ComPtr<ID3D11ShaderResourceView> v;
        expect(SUCCEEDED(dev->CreateTexture2D(&d,&data,&t)) &&
               SUCCEEDED(dev->CreateShaderResourceView(t.Get(),nullptr,&v)),"resource");
        return v;
    };
    auto fixed=create(D3D11_USAGE_IMMUTABLE),other=create(D3D11_USAGE_IMMUTABLE),mutableView=create(D3D11_USAGE_DEFAULT);
    auto image=std::make_shared<TransientImage>();
    image->w=image->h=8; image->pitch=32; image->pixels.resize(256);
    ImmutableImages cache;
    cache.add(fixed.Get(),image);cache.add(mutableView.Get(),image);cache.advance();
    expect(!cache.find(mutableView.Get()) && !cache.find(other.Get()),"incorrect resource reuse");
    expect(!cache.find(fixed.Get(),255) && !cache.saved(),"capture limit");
    expect(cache.find(fixed.Get(),256)==image && cache.find(fixed.Get(),0)==image,"missing cache");
    expect(cache.hits()==1 && cache.saved()==256,"double counting");
    cache.advance();cache.advance();
    expect(!cache.find(fixed.Get()),"retained obsolete texture");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());return 1;
}
