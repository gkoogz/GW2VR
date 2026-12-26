// Compile fixed compositor shaders at build time, off the XR frame thread.
#include "ShaderCache.h"
#define D3DCompile vr::cache::compile
#include "LitStereo.h"
#include "HistoryBounds.h"
#include "WorldParity.h"
#include "PanoramaStereo.h"
#include "TargetOutline.h"
#include <cstdio>
#include <fstream>
#include <future>
#include <initializer_list>
#include <vector>
#include <stdexcept>
#include <string>

int main(int argc,char** argv) try {
    if(argc!=2) return 2;
    std::ofstream out(argv[1],std::ios::binary|std::ios::trunc);
    out.exceptions(std::ios::badbit|std::ios::failbit);
    out<<"#pragma once\n#include <cstring>\nnamespace vr::baked {\n";
    struct Stage {
        const char* profile;
        std::initializer_list<const char*> entries;
    };
    auto pass=[&](const char* group,auto compile,std::initializer_list<Stage> stages) {
        out<<"inline Microsoft::WRL::ComPtr<ID3DBlob> "<<group<<"(const char* name,const char* profile) {\n";
        // The compiler takes minutes for the lighting programs. They do not
        // depend on each other, and the file keeps its order.
        std::vector<std::future<Microsoft::WRL::ComPtr<ID3DBlob>>> blobs;
        for(const auto& stage:stages) for(const auto entry:stage.entries)
            blobs.push_back(std::async(std::launch::async,compile,entry,stage.profile));
        size_t next=0;
        for(const auto& stage:stages) for(const auto entry:stage.entries) {
            const auto profile=stage.profile;
            auto blob=blobs[next++].get();
            if(!blob || !blob->GetBufferSize())
                throw std::runtime_error(std::string("No bytecode for ")+group+"."+entry);
            out<<"if(!std::strcmp(name,\""<<entry<<"\") && !std::strcmp(profile,\""<<profile<<"\")) {\n"
                  "static constexpr unsigned char bytes[]={\n";
            auto bytes=static_cast<const unsigned char*>(blob->GetBufferPointer());
            for(size_t i=0;i<blob->GetBufferSize();++i) {
                out<<unsigned(bytes[i])<<',';
                if(i%32==31) out<<'\n';
            }
            out<<"};\nMicrosoft::WRL::ComPtr<ID3DBlob> result;\n"
                  "if(FAILED(D3DCreateBlob(sizeof(bytes),&result))) throw std::bad_alloc();\n"
                  "std::memcpy(result->GetBufferPointer(),bytes,sizeof(bytes));return result;}\n";
        }
        out<<"throw std::runtime_error(\"Missing fixed stereo shader\");}\n";
    };
    pass("sceneryLight",vr::scenery::SceneryLight::compile,{{"ps_5_0",{"recordScenery","readScenery"}}});
    pass("outline",vr::TargetOutline::compile,{
        {"vs_5_0",{"corner"}},{"ps_5_0",{"draw"}},
        {"cs_5_0",{"peek","measure","choose","copy","spread","clear","find"}}
    });
    pass("parity",vr::ledger::WorldParity::compile,{{"vs_5_0",{"seedVS"}},{"ps_5_0",{"seedPS","labelPS"}},{"cs_5_0",{"parity"}}});
    pass("bounds",vr::scenery::HistoryBounds::compile,{{"cs_5_0",{"reduce"}}});
    pass("lighting",vr::LitStereo::compile,{
        {"vs_5_0",{"vs","recoverVS","pointerVS","poseVS","lensVS"}},
        {"ps_5_0",{"ps","opaquePS","opaqueFirstPS","firstPS","opaqueHalfPS","halfPS","keepLight","gatherSky","skySolidity","measureGain","recoverPS","resolveCoverage","finishEye","pointerPS","posePS"}},
        {"cs_5_0",{"paintSky","reduceSky","scatter","separateSurface","linearEyeDepth",
                   "mirrorEye","projectMirror","closeMirror","fitDisplay","measureResponse","reducePlanes","refinePlanes","settleLight","adjustShine","steadyPicture","markMixed","clearCount","clearResolve"}}
    });
    pass("panorama",vr::PanoramaStereo::compile,{{"vs_5_0",{"vs"}},{"ps_5_0",{"ps","skyPS"}}});
    out<<"}\n";
    out.close();
    std::printf("Shaders: %u read from the cache, %u translated.\n",vr::cache::hits.load(),vr::cache::misses.load());
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Shader preparation failed. %s\n",e.what());return 1;
}
