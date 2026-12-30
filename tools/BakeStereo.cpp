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

// A cache lookup is one step of a longer draw. The rest of that draw
// still needs its original pixel shader views and constant buffers.
// Check the actual compiled entry points, including arrays and macros,
// rather than relying on the register spelling in the source files.
static void checkLightingBindings(const char* entry,ID3DBlob* code,bool carry=false) {
    using Cache=vr::scenery::SceneryLight;
    Microsoft::WRL::ComPtr<ID3D11ShaderReflection> shader;
    D3D11_SHADER_DESC desc{};
    if(FAILED(D3DReflect(code->GetBufferPointer(),code->GetBufferSize(),IID_PPV_ARGS(&shader))) ||
       FAILED(shader->GetDesc(&desc))) throw std::runtime_error("Cannot inspect eye lighting shader");
    bool found=false;
    for(UINT i=0;i<desc.BoundResources;++i) {
        D3D11_SHADER_INPUT_BIND_DESC b{};
        if(FAILED(shader->GetResourceBindingDesc(i,&b))) throw std::runtime_error("Missing eye binding");
        const bool view=b.Type==D3D_SIT_TEXTURE || b.Type==D3D_SIT_STRUCTURED ||
                        b.Type==D3D_SIT_BYTEADDRESS || b.Type==D3D_SIT_TBUFFER;
        const bool buffer=b.Type==D3D_SIT_CBUFFER;
        if(carry) {
            const bool writer=!std::strcmp(entry,"writer");
            if(!std::strcmp(b.Name,"savedTap")) {
                if(found || b.Type!=(writer?D3D_SIT_UAV_RWTYPED:D3D_SIT_TEXTURE) ||
                   b.BindPoint!=(writer?4u:124u) || b.BindCount!=1 || b.Dimension!=D3D_SRV_DIMENSION_TEXTURE2D ||
                   b.ReturnType!=D3D_RETURN_TYPE_UINT)throw std::runtime_error("Invalid lighting carry binding");
                found=true;
            } else if((!view && !buffer && b.Type!=D3D_SIT_SAMPLER) ||
                      (view && b.BindPoint<=124 && b.BindPoint+b.BindCount>124))
                throw std::runtime_error("Unexpected lighting carry resource");
        }
        if(!view && !buffer) continue;
        const UINT start=view?Cache::firstView:Cache::bufferSlot;
        const UINT count=view?Cache::viewCount:1u;
        if(b.BindPoint<start+count && b.BindPoint+b.BindCount>start)
            throw std::runtime_error(std::string(entry)+"."+b.Name+" overlaps private scenery lighting slots");
    }
    if(carry && !found)throw std::runtime_error("Missing lighting carry record");
}

int main(int argc,char** argv) try {
    const bool carry=argc==3 && !std::strcmp(argv[1],"--carry");
    if(argc!=2 && !carry) return 2;
    std::ofstream out(argv[carry?2:1],std::ios::binary|std::ios::trunc);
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
            if((carry || !std::strcmp(group,"lighting") || !std::strcmp(group,"effectTrial") ||
                !std::strcmp(group,"surfaceTrial")) && !std::strcmp(profile,"ps_5_0"))
                checkLightingBindings(entry,blob.Get(),carry);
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
    if(carry) {
        // Keep experimental bytecode out of the release header. A failed
        // optional compile must never leave a partly usable shader family.
        try {
            pass("motionCarry",vr::LitStereo::compileCarry,{{"ps_5_0",{"writer","read","readOpaque"}}});
            out<<"}\n";
            out.close();
            std::printf("Motion carry shaders: %u cached, %u translated.\n",
                        vr::cache::hits.load(),vr::cache::misses.load());
        } catch(const std::exception& e) {
            if(!out.good())throw;
            std::fprintf(stderr,"Motion carry unavailable, using ordinary lighting: %s\n",e.what());
            out.close();
            out.open(argv[2],std::ios::binary|std::ios::trunc);
            out<<"#pragma once\nnamespace vr::baked {\n"
                 "inline Microsoft::WRL::ComPtr<ID3DBlob> motionCarry(const char*,const char*) noexcept {return {};}\n}\n";
            out.close();
        }
        return 0;
    }
    pass("sceneryLight",vr::scenery::SceneryLight::compile,{{"ps_5_0",{"recordScenery","readScenery"}}});
    pass("outline",vr::TargetOutline::compile,{
        {"vs_5_0",{"corner"}},{"ps_5_0",{"draw"}},
        {"cs_5_0",{"peek","measure","choose","copy","spread","clear","find"}}
    });
    pass("parity",vr::ledger::WorldParity::compile,{{"vs_5_0",{"seedVS"}},{"ps_5_0",{"seedPS","labelPS"}},{"cs_5_0",{"parity"}}});
    pass("bounds",vr::scenery::HistoryBounds::compile,{{"cs_5_0",{"reduce"}}});
    pass("eyeBloom",vr::EyeBloom::compile,{
        {"cs_5_0",{"gameLight","eyeLight","spreadLight","surveySpread","detectSpread"}}
    });
    pass("lighting",vr::LitStereo::compile,{
        {"vs_5_0",{"vs","recoverVS","pointerVS","poseVS","lensVS"}},
        {"ps_5_0",{"ps","opaquePS","opaqueFirstPS","firstPS","opaqueHalfPS","halfPS","keepLight","gatherSky","skySolidity","measureGain","measureNeutralGain","measureRowGain","recoverPS","resolveCoverage","finishEye","pointerPS","posePS"}},
        {"cs_5_0",{"paintSky","reduceSky","scatter","effectScatter","separateSurface","linearEyeDepth",
                   "mirrorEye","projectMirror","closeMirror","fitDisplay","measureResponse","measureHalo","reducePlanes","refinePlanes","settleLight","adjustShine","steadyPicture","markMixed","clearCount","clearResolve"}}
    });
    pass("panorama",vr::PanoramaStereo::compile,{{"vs_5_0",{"vs"}},{"ps_5_0",{"ps","skyPS"}}});
    out<<"#ifdef GW2VR_TEST_EFFECT_ROUTE\n";
    pass("effectTrial",vr::LitStereo::compile,{{"ps_5_0",{"effectResolve"}}});
    out<<"#endif\n";
    out<<"#if defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_TEST_GAIN_COST)\n";
    pass("columnTrial",vr::LitStereo::compile,{{"cs_5_0",{"measureColumns"}}});
    out<<"#endif\n";
    out<<"#if defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_TEST_SPARSE_LIGHT) || defined(GW2VR_TEST_DENSE_LIGHT)\n";
    pass("surfaceTrial",vr::LitStereo::compile,{{"ps_5_0",{
        "surfaceFirst","surfaceRest","surfaceOpaqueFirst","surfaceOpaqueRest"}}});
    out<<"#endif\n";
    out<<"}\n";
    out.close();
    std::printf("Shaders: %u read from the cache, %u translated.\n",vr::cache::hits.load(),vr::cache::misses.load());
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Shader preparation failed. %s\n",e.what());return 1;
}
