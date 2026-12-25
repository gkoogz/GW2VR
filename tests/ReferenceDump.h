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
    static void bytes(const char* name,const void* data,size_t size) {
        FILE* f=nullptr;
        if(!fopen_s(&f,(std::string("D:/GW2VR/Claude/swarm/scratch/motion/light/ref-")+name).c_str(),"wb") && f) {
            std::fwrite(data,1,size,f);std::fclose(f);
        }
    }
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
// `flag sky-dump 0`: the next 40 scenes, 64 rows of each (the very rows the colour
// fit reads): the game's picture before and after its transparent pass, finished,
// its depth, what the separation made of it, and the curve. Waits for the card.
namespace switches { inline LiveSwitch skyDump{"sky-dump"}; }
struct SkyDump {
    static bool wanted() {return !switches::skyDump.on();}
    static void write(ID3D11DeviceContext* c,uint64_t sequence,uint64_t ms,const float* camera,
                      std::initializer_list<std::pair<const char*,ID3D11ShaderResourceView*>> pictures) {
        static int left=0;
        if(!wanted()) return;
        if(!left) left=40;
        using Microsoft::WRL::ComPtr;
        ComPtr<ID3D11Device> device;c->GetDevice(&device);
        const std::string folder="D:/GW2VR/Claude/swarm/scratch/motion/skydump/"+std::to_string(40-left)+"-";
        FILE* list=nullptr;
        if(!fopen_s(&list,"D:/GW2VR/Claude/swarm/scratch/motion/skydump/scenes.txt",left==40?"w":"a") && list) {
            std::fprintf(list,"%d %llu %llu",40-left,static_cast<unsigned long long>(sequence),static_cast<unsigned long long>(ms));
            for(int i=0;i<9;++i) std::fprintf(list," %.5f",camera[i]);
            std::fputc('\n',list);std::fclose(list);
        }
        for(const auto& [name,view]:pictures) {
            if(!view) continue;
            ComPtr<ID3D11Resource> r;view->GetResource(&r);
            ComPtr<ID3D11Texture2D> t,copy;
            if(FAILED(r.As(&t))) continue;
            D3D11_TEXTURE2D_DESC d{};t->GetDesc(&d);
            const UINT height=d.Height,rows=height<64?height:64;
            d.Height=rows;d.MipLevels=1;
            d.Usage=D3D11_USAGE_STAGING;d.BindFlags=d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if(d.SampleDesc.Count!=1 || FAILED(device->CreateTexture2D(&d,nullptr,&copy))) continue;
            for(UINT y=0;y<rows;++y) {
                const UINT from=UINT((y+.5f)*float(height)/float(rows));
                const D3D11_BOX box{0,from,0,d.Width,from+1,1};
                c->CopySubresourceRegion(copy.Get(),0,0,y,0,t.Get(),0,&box);
            }
            D3D11_MAPPED_SUBRESOURCE m{};
            if(FAILED(c->Map(copy.Get(),0,D3D11_MAP_READ,0,&m))) continue;
            const auto file=folder+name+".f"+std::to_string(int(d.Format))+"."+std::to_string(d.Width)+"x"+std::to_string(rows)+".p"+std::to_string(m.RowPitch)+".raw";
            FILE* f=nullptr;
            if(!fopen_s(&f,file.c_str(),"wb") && f) {std::fwrite(m.pData,1,size_t(m.RowPitch)*rows,f);std::fclose(f);}
            c->Unmap(copy.Get(),0);
        }
        if(!--left) LiveSwitch::set("sky-dump",true);
    }
};
}
#endif
