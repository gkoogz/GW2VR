#pragma once
// The finite, explicitly armed fifth take has no timing score. Re-evaluate
// the very same world and display pose on a smaller independent test target.
// Neither the final texture, the HUD, nor the desktop is read.
#if !defined(GW2VR_MOTION_AUDIT) || !defined(GW2VR_CAPTURE_ROOT)
#error "This contact check needs the guarded recording host"
#endif
#include "CaptureStorage.h"
#include "EyeWarp.h"
#include <cstdio>

namespace vr::audit {
struct CenterProof {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    static constexpr unsigned side=640;
    static constexpr double marks[]{6.,9.56,10.12,11.94,15.41,21.38,22.63,27.72};
    static constexpr unsigned count=sizeof(marks)/sizeof(double);
    static constexpr uint64_t budget=108ull<<20;
    static_assert((16ull*side*side+256)*2*count<budget);
    unsigned take{},slot{},seen{};
    double seconds{};
    bool arm(const char* root,unsigned number) noexcept {
        *this={};
        if(!root || !*root || !number || number>6 || !storage::reserve(budget))return false;
        take=number;
        return true;
    }
    struct Header {
        uint32_t magic=0x31504454,extent=side,mark{},eye{};
        double time{};
        EyeWarp::Projection game{};
        float tangents[4]{};
    };
    static_assert(sizeof(Header)==104);

    static bool evaluate(FILE* file,ID3D11Device* device,ID3D11DeviceContext* ctx,const Eye& eye,
                         const EyeWarp::Picture& surround,const EyeWarp::Center& live) noexcept {
        EyeWarp warp;
        EyeWarp::Reached depth;
        if(!warp.init(device) || !depth.fit(device,side,side))return false;
        Ptr<ID3D11Resource> resource;
        live.depth->GetResource(&resource);
        Ptr<ID3D11Texture2D> texture;
        if(!resource || FAILED(resource.As(&texture)))return false;
        D3D11_TEXTURE2D_DESC grid{};
        texture->GetDesc(&grid);
        if(!grid.Width || !grid.Height || grid.Width>4096 || grid.Height>4096)return false;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=grid.Width;d.Height=grid.Height;
        d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        d.ArraySize=d.SampleDesc.Count=d.MipLevels=1;
        Ptr<ID3D11Texture2D> dye,output,read;
        Ptr<ID3D11ShaderResourceView> substitute;
        Ptr<ID3D11RenderTargetView> fill,gamma,linear;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&dye)) ||
           FAILED(device->CreateShaderResourceView(dye.Get(),nullptr,&substitute)) ||
           FAILED(device->CreateRenderTargetView(dye.Get(),nullptr,&fill)))return false;
        d.Width=d.Height=side;
        d.BindFlags=D3D11_BIND_RENDER_TARGET;d.Format=DXGI_FORMAT_R8G8B8A8_TYPELESS;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&output)))return false;
        D3D11_RENDER_TARGET_VIEW_DESC view{};
        view.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;view.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        if(FAILED(device->CreateRenderTargetView(output.Get(),&view,&gamma)))return false;
        view.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        if(FAILED(device->CreateRenderTargetView(output.Get(),&view,&linear)))return false;
        d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.Usage=D3D11_USAGE_STAGING;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&read)))return false;
        // Ordered layers: unmodified surround, actual hybrid, black center,
        // white center. White minus black is the real linear mixing weight.
        auto current=live;
        for(int i=0;i<4;++i) {
            if(i>=2) {
                const float value=float(i==3),c[]{value,value,value,1};
                ctx->ClearRenderTargetView(fill.Get(),c);
                current.color=substitute.Get();
            }
            if(!warp.draw(ctx,i<2?gamma.Get():linear.Get(),side,side,eye,surround,depth.target.Get(),i?&current:nullptr) ||
               warp.usedCenter()!=(i!=0))return false;
            ctx->CopyResource(read.Get(),output.Get());
            D3D11_MAPPED_SUBRESOURCE data{};
            if(FAILED(ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&data)))return false;
            bool ok=true;
            for(unsigned row=0;ok && row<side;++row)
                ok=std::fwrite(static_cast<const unsigned char*>(data.pData)+row*data.RowPitch,4,side,file)==side;
            ctx->Unmap(read.Get(),0);
            if(!ok)return false;
        }
        return true;
    }
    void examine(unsigned index,ID3D11Device* d,ID3D11DeviceContext* c,const Eye& eye,
                 const EyeWarp::Picture& surround,const EyeWarp::Center& live) noexcept {
        if(!take || slot>=count || seconds<marks[slot] || index!=seen || storage::stopped())return;
        Header header;
        header.mark=slot;header.eye=index;header.time=seconds;
        header.tangents[0]=eye.left;header.tangents[1]=eye.right;header.tangents[2]=eye.down;header.tangents[3]=eye.up;
        char path[260]{};
        const int n=std::snprintf(path,sizeof path,GW2VR_AUDIT_DIR "center-%02u-%02u-%u.tdp",take,slot,index);
        FILE* file=nullptr;
        if(!EyeWarp::project(eye,live,header.game) || n<=0 || n>=int(sizeof path) ||
           fopen_s(&file,path,"wbx") || !file) {take=0;return;}
        const bool ok=std::fwrite(&header,sizeof header,1,file)==1 && evaluate(file,d,c,eye,surround,live);
        if(std::fclose(file) || !ok) {take=0;return;}
        if(++seen==2){++slot;seen=0;}
    }
};
inline CenterProof centerProof;
}
