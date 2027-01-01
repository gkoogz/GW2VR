// Compile the exact study reduction without opening a request or a file.
#include "PanelMap.cpp"
#include <memory>
#include <vector>
#include <stdexcept>

int main() try {
    using namespace vr::paneltest;
    auto check=[](bool ok,const char* failure){if(!ok)throw std::runtime_error(failure);};
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> c;
    check(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
                                   &device,nullptr,&c)),"software device");
    ComPtr<ID3DBlob> shader,errors;
    auto result=D3DCompile(reduce,sizeof(reduce)-1,"PanelMap",nullptr,nullptr,"main","cs_5_0",
              D3DCOMPILE_OPTIMIZATION_LEVEL2,0,&shader,&errors);
    if(errors)std::printf("%s",static_cast<char*>(errors->GetBufferPointer()));
    check(SUCCEEDED(result),"reduction compiler");
    auto obj=std::make_unique<Pass>();
    auto& p=*obj;
    check(p.setup(c.Get()),"study setup");
    constexpr unsigned w=130,h=49;
    auto image=[&](unsigned rows,std::initializer_list<unsigned> tiles,bool pages=false) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=rows;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        std::vector<unsigned> data(w*rows);
        unsigned j=0;
        for(unsigned i:tiles){
            const auto off=pages?h*j++:0;
            for(unsigned y=off;y<off+h;y++)for(unsigned x=i*16;x<(i+1)*16 && x<w;x++)
                data[y*w+x]=0xffffffff;
        }
        ComPtr<Image> t;
        D3D11_SUBRESOURCE_DATA sub{data.data(),w*4,0};
        check(SUCCEEDED(device->CreateTexture2D(&d,&sub,&t)),"test input");
        return t;
    };
    auto view=[&](ComPtr<Image> texture){
        ComPtr<View> v;
        check(SUCCEEDED(device->CreateShaderResourceView(texture.Get(),nullptr,&v)),"test source");
        return v;
    };
    auto a=view(image(h,{})),b=view(image(h,{1,2,3,5,8})),fixed=view(image(h,{1,3,5,8}));
    auto back=image(h,{1,2,3,4,5,8}),atlas=image(h*3,{1,2,3},true);
    for(int i=0;i<3;++i){
        check(!p.eligible(atlas.Get(),a.Get(),b.Get(),nullptr,w,h,76),"unpaired fixed layer");
        check(p.eligible(atlas.Get(),a.Get(),b.Get(),fixed.Get(),w,h,76),"offer");
        check(p.issue(back.Get()) && !p.issue(back.Get()),"exactly one pending read");
        p.detach();c->Flush();
        HRESULT hr=DXGI_ERROR_WAS_STILL_DRAWING;
        auto start=GetTickCount64();
        while(hr==DXGI_ERROR_WAS_STILL_DRAWING && GetTickCount64()-start<4000){
            hr=p.collect();if(hr==DXGI_ERROR_WAS_STILL_DRAWING)SwitchToThread();
        }
        check(hr==S_OK,"readback");
        auto* r=p.result.rows[0];
        check(p.result.header.nx==9 && p.result.header.ny==4 && !r[0].n[0],"geometry");
        check(r[1].n[4]==255 && !r[1].n[3] && r[2].n[5]==255 && r[2].n[3]==255,"base and windows");
        check(r[3].n[6]==255 && !r[3].n[10],"label phase");
        check(r[4].n[2]==255 && !r[4].n[1] && r[4].n[10]==255 && !r[4].n[11],"after UI");
        check(r[5].n[7]==255 && r[5].n[11]==255 && r[5].n[2]==0,"missing page");
        check(r[8].n[0]==32 && p.result.rows[3][8].n[0]==2,"partial edges");
    }
    std::printf("Panel coverage maps verified, 3 visits. Maximum %llu bytes.\n",maxBytes);
    return 0;
} catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
