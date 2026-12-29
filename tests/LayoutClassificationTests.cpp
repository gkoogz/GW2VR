#include "RigidScene.h"
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace {
using namespace vr;

void expect(bool value,const char* why) {
    if(!value) throw std::runtime_error(why);
}

void check(const Snapshot& draw) {
    bool control=false;
    for(const auto& a:draw.layout)control|=scenery::skinSemantic(a.semantic.c_str());
    expect(scenery::skinned(draw)==control,"Guard disagrees with the original classifier");
}

Snapshot capture(std::vector<Attribute> fields) {
    Snapshot s;
    s.layout=std::move(fields);
    return s;
}

void layouts() {
    expect(LiveSwitch::set("classify-layout",true),"Missing layout switch");
    for(const char* stem:{"BLENDIND","BLENDWEIGHT","BONE","JOINT","SKIN","BINORMAL","POSITION"}) {
        std::string name=stem;
        // All case combinations and one-byte mutations of each prefix.
        for(size_t bits=0;bits<(size_t(1)<<name.size());++bits) {
            for(size_t i=0;i<name.size();++i)
                name[i]=char(stem[i]|(((bits>>i)&1)?32:0));
            expect(scenery::skinSemantic(name.c_str())==scenery::skinCandidate(name.c_str()),"Case mismatch");
        }
        for(size_t i=0;i<name.size();++i)for(unsigned b=0;b<=255;++b) {
            name=stem;
            name[i]=char(b);
            expect(scenery::skinSemantic(name.c_str())==scenery::skinCandidate(name.c_str()),"Byte mismatch");
        }
    }
    for(const auto* name:{"blendindices","BlendWeight","bOnETransform","JOINTS","SkIn","BLENDIND"}) {
        auto draw=capture({{"TEXCOORD"},{"POSITION"},{name}});
        expect(scenery::skinned(draw),"Missed a recognized prefix");
        check(draw);
    }
    for(const auto* name:{"","S","SK","SKI","BLENDIN","BLENDWEIGH","BLEND","BOND",
                          "BINORMAL","POSITION","COLOR","JOIN","BOUNDS","JOYSTICK"}) {
        auto draw=capture({{"NORMAL"},{name}});
        expect(!scenery::skinned(draw),"Accepted an unrelated semantic");
        check(draw);
    }
    for(size_t n:{0u,1u,16u,32u,33u}) {
        std::vector<Attribute> fields(n,Attribute{"POSITION"});
        if(n)fields.back().semantic="joint_arm";
        auto s=capture(fields);
        check(s);
        expect(scenery::skinned(s)==bool(n),"Incorrect declaration length handling");
    }
}

void mutations() {
    auto original=capture({{"POSITION"},{"NORMAL"},{"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,1,1},{"BINORMAL"}});
    auto split=original;
    split.splitVertices=true;
    for(auto& a:split.layout)a.step=0;
    check(split);
    for(auto& a:split.layout) {
        a.semantic="SKINNING";
        check(split);
        a.semantic.clear();
        check(split);
    }
    auto draw=capture({{"POSITION"},{"JOINTS"},{"BONE"}});
    draw.layout[1].semantic="JOIN";
    check(draw);
    draw.layout.pop_back();
    check(draw);
    draw.layout.resize(1);
    check(draw);
    draw.layout={{"TEXCOORD"},{"BONE"}};
    check(draw);
    draw.layout.clear();
    check(draw);
    draw.layout={{"SKILL"},{"BLEND"}};
    draw.layout[0].semantic="SKIN";
    check(draw);
    draw.layout[0].semantic="SKILL";
    draw.layout[1].semantic="BLENDWEIGHTS";
    check(draw);
    std::swap(draw.layout[0],draw.layout[1]);
    check(draw);
    check(original);
}

// A small synthetic comparison only. Report costs without asserting a
// speedup or making this a substitute for a matched moving-view trial.
void timing() {
    std::vector<Snapshot> draws;
    for(unsigned i=0;i<512;++i)
        draws.push_back(capture({{"POSITION"},{"NORMAL"},{"TEXCOORD"},{"TEXCOORD"},
                                 {"BINORMAL"},{"TANGENT"},{i%8?"COLOR":"BLENDINDICES"}}));
    using Clock=std::chrono::steady_clock;
    constexpr unsigned rounds=96,passes=4;
    double us[2]{};
    for(unsigned i=0;i<rounds;++i) for(unsigned j=0;j<2;++j) {
        const unsigned trial=(i+j)%2;
        LiveSwitch::set("classify-layout",trial!=0);
        unsigned skinned=0;
        const auto begin=Clock::now();
        for(unsigned k=0;k<passes;++k) for(const auto& draw:draws)
            skinned+=scenery::skinned(draw);
        us[trial]+=std::chrono::duration<double,std::micro>(Clock::now()-begin).count();
        expect(skinned==64*passes,"Synthetic skin count changed");
    }
    std::printf("Four scans of 512 synthetic layouts averaged %.2f us original, %.2f us guarded.\n",
                us[0]/rounds,us[1]/rounds);
}
}

int main() try {
    layouts();
    mutations();
    timing();
    std::puts("Layout classification checks passed.");
} catch(const std::exception& e) {
    std::fprintf(stderr,"Layout classification failed. %s\n",e.what());
    return 1;
}
