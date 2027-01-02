// Compile the HUD stages before loading the DLL. Independent of video.lib
// so both the game and headset can use the same generated header.
#include <windows.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

using Microsoft::WRL::ComPtr;
int wmain(int argc,wchar_t** argv) try {
    const bool blankOnly=argc==6 && std::wstring(argv[5])==L"--test-blank";
    if(argc!=5 && !blankOnly)return 2;
    std::ofstream out(std::filesystem::path(argv[4]),std::ios::binary|std::ios::trunc);
    out.exceptions(std::ios::badbit|std::ios::failbit);
    const bool eyes=argc==5 && std::wstring(argv[3])==L"--eyes";
    out<<"#pragma once\nnamespace vr::"<<(eyes?"eyeProgram":"hudProgram")<<" {\n";
    auto bake=[&](const wchar_t* path,const char* entry,const char* target,const std::string* source=nullptr,bool witness=false,bool panel=false) {
        ComPtr<ID3DBlob> shader,error;
        constexpr UINT flags=D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3;
        constexpr D3D_SHADER_MACRO trial[]={{"GW2VR_TEST_HUD_BLANK","1"},{nullptr,nullptr}};
        constexpr D3D_SHADER_MACRO marked[]={{"GW2VR_TEST_HUD_BLANK","1"},{"GW2VR_VERIFY_HUD_BRANCH","1"},{nullptr,nullptr}};
        constexpr D3D_SHADER_MACRO completion[]={{"GW2VR_PANEL_COMPLETION","1"},{nullptr,nullptr}};
        const HRESULT result=source ?
            D3DCompile(source->data(),source->size(),"Theater pointer",nullptr,nullptr,entry,target,flags,0,&shader,&error) :
            D3DCompileFromFile(path,panel?completion:witness?marked:blankOnly?trial:nullptr,eyes?D3D_COMPILE_STANDARD_FILE_INCLUDE:nullptr,entry,target,flags,0,&shader,&error);
        if(error)std::fwrite(error->GetBufferPointer(),1,error->GetBufferSize(),stderr);
        if(FAILED(result))throw std::runtime_error("Cannot compile HUD shader");
        auto data=static_cast<const unsigned char*>(shader->GetBufferPointer());
        const char* name=panel?"csPanel":witness?"csWitness":blankOnly && std::string(entry)=="cs" ? "csBlank" : entry;
        out<<"inline constexpr unsigned char "<<name<<"[]={\n";
        for(size_t i=0;i<shader->GetBufferSize();++i){
            out<<unsigned(data[i])<<',';
            if(i%32==31)out<<'\n';
        }
        out<<"};\n";
    };
    if(eyes) {
        bake(argv[1],"screen","vs_5_0");
        for(auto name:{"warp","summary","spread","keep"})bake(argv[1],name,"ps_5_0");
        bake(argv[2],"trueDepth","ps_5_0");
        bake(argv[2],"liveOver","ps_5_0");
        out<<"}\n";out.close();return 0;
    }
    bake(argv[1],"cs","cs_5_0");
    if(blankOnly) {
        if(std::wstring(argv[2])!=L"-") {
            bake(argv[2],"csHudProof","cs_5_0");
            bake(argv[1],"cs","cs_5_0",nullptr,true);
        }
        out<<"}\n";out.close();return 0;
    }
    bake(argv[1],"cs","cs_5_0",nullptr,false,true);
    bake(argv[2],"vs","vs_5_0");
    bake(argv[2],"ps","ps_5_0");
    bake(argv[2],"theaterVs","vs_4_0");
    bake(argv[2],"rimVs","vs_4_0");
    bake(argv[2],"rimPs","ps_4_0");
    const auto room=std::filesystem::path(argv[2]).parent_path()/L"TheaterRoom.hlsl";
    bake(room.c_str(),"roomSample","cs_5_0");
    bake(room.c_str(),"roomVs","vs_4_0");
    bake(room.c_str(),"roomPs","ps_4_0");
    // One projection for the screen, labels and ray. Use the exact same
    // emitter, ring and beam artwork as the native stereo renderer.
    std::ifstream hud(std::filesystem::path(argv[2]),std::ios::binary);
    if(!hud)throw std::runtime_error("Missing theater surface shader");
    std::string ray="#define GW2VR_THEATER_RAY 1\n";
    ray.append(std::istreambuf_iterator<char>(hud),std::istreambuf_iterator<char>());
    ray+="\n"
#include "../src/Wedge.hlsli"
#include "../src/GoldRay.hlsli"
    ;
    bake(nullptr,"pointerVS","vs_5_0",&ray);
    bake(nullptr,"pointerPS","ps_5_0",&ray);
    bake(argv[3],"shadowDepth","cs_5_0");
    bake(argv[3],"sunShadow","cs_5_0");
    bake(argv[3],"lampPattern","cs_5_0");
    out<<"}\n";
    out.close();
    return 0;
} catch(const std::exception& error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
