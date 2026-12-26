// Compile the HUD stages before loading the DLL. Independent of video.lib
// so both the game and headset can use the same generated header.
#include <windows.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>

using Microsoft::WRL::ComPtr;
int wmain(int argc,wchar_t** argv) try {
    if(argc!=5)return 2;
    std::ofstream out(std::filesystem::path(argv[4]),std::ios::binary|std::ios::trunc);
    out.exceptions(std::ios::badbit|std::ios::failbit);
    out<<"#pragma once\nnamespace vr::hudProgram {\n";
    auto bake=[&](const wchar_t* path,const char* entry,const char* target) {
        ComPtr<ID3DBlob> shader,error;
        const HRESULT result=D3DCompileFromFile(path,nullptr,nullptr,entry,target,
            D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&shader,&error);
        if(error)std::fwrite(error->GetBufferPointer(),1,error->GetBufferSize(),stderr);
        if(FAILED(result))throw std::runtime_error("Cannot compile HUD shader");
        auto data=static_cast<const unsigned char*>(shader->GetBufferPointer());
        out<<"inline constexpr unsigned char "<<entry<<"[]={\n";
        for(size_t i=0;i<shader->GetBufferSize();++i){
            out<<unsigned(data[i])<<',';
            if(i%32==31)out<<'\n';
        }
        out<<"};\n";
    };
    bake(argv[1],"cs","cs_5_0");
    bake(argv[2],"vs","vs_5_0");
    bake(argv[2],"ps","ps_5_0");
    bake(argv[2],"theaterVs","vs_4_0");
    bake(argv[3],"shadowDepth","cs_5_0");
    bake(argv[3],"sunShadow","cs_5_0");
    out<<"}\n";
    out.close();
    return 0;
} catch(const std::exception& error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
