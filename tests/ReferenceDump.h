#pragma once
// Only in the test rig (GW2VR_RIG). `flag reference-dump 0` writes the pictures
// one light measurement starts from, once, for study on the desk.
#ifdef GW2VR_RIG
#include "../src/LiveSwitch.h"
#include <cstdio>
#include <initializer_list>
#include <string>
#include <utility>
#include <d3d11.h>
#include <wrl/client.h>
namespace vr {
namespace switches { inline LiveSwitch referenceDump{"reference-dump"}; } // off: one dump
struct ReferenceDump {
    static void write(ID3D11DeviceContext* c,std::initializer_list<std::pair<const char*,ID3D11ShaderResourceView*>> pictures) {
        if(switches::referenceDump.on()) return;
        LiveSwitch::set("reference-dump",true);
        using Microsoft::WRL::ComPtr;
        ComPtr<ID3D11Device> device;c->GetDevice(&device);
        for(const auto& [name,view]:pictures) {
            if(!view) continue;
            ComPtr<ID3D11Resource> r;view->GetResource(&r);
            ComPtr<ID3D11Texture2D> t,copy;
            if(FAILED(r.As(&t))) continue;
            D3D11_TEXTURE2D_DESC d{};t->GetDesc(&d);
            d.Usage=D3D11_USAGE_STAGING;d.BindFlags=d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if(d.SampleDesc.Count!=1 || FAILED(device->CreateTexture2D(&d,nullptr,&copy))) continue;
            c->CopyResource(copy.Get(),t.Get());
            D3D11_MAPPED_SUBRESOURCE m{};
            if(FAILED(c->Map(copy.Get(),0,D3D11_MAP_READ,0,&m))) continue;
            const auto file=std::string("D:/GW2VR/Claude/swarm/scratch/motion/light/ref-")+name+".f"+std::to_string(int(d.Format))+"."+
                std::to_string(d.Width)+"x"+std::to_string(d.Height)+".p"+std::to_string(m.RowPitch)+".raw";
            FILE* f=nullptr;
            if(!fopen_s(&f,file.c_str(),"wb") && f) {std::fwrite(m.pData,1,size_t(m.RowPitch)*d.Height,f);std::fclose(f);}
            c->Unmap(copy.Get(),0);
        }
    }
};
}
#endif
