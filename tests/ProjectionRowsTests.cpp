#include "ProjectionRows.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string>

namespace {
using namespace vr;
using Matrix=std::array<float,16>;
void expect(bool ok,const char* msg) {
    if(!ok) throw std::runtime_error(msg);
}
void signatures() {
    const std::string program=
        "// example\r\nvs_5_0\n"
        "dcl_constantbuffer CB0[8], immediateIndexed\n"
        "dcl_output_siv o3.xyzw, position\n"
        "mov r1.xyz, v0.xyzx\n"
        "mov r1.w, l(0x3f800000)\n"
        "dp4 o3.x, r1.xyzw, cb0[2].xyzw\n"
        "dp4 o3.y, r1.xyzw, cb0[3].xyzw\n"
        "dp4 o3.z, r1.xyzw, cb0[4].xyzw\n"
        "dp4 o3.w, r1.xyzw, cb0[5].xyzw\n"
        "mov o1.xy, cb0[0].xyxx\nret\n";
    const auto layout=ProjectionRows::parse(program);
    expect(layout.first==2 && layout.count==8,"Isolated position rows");
    auto reject=[&](const char* from,const char* to) {
        auto p=program;
        p.replace(p.find(from),std::strlen(from),to);
        expect(!ProjectionRows::parse(p),from);
    };
    reject("vs_5_0","ps_5_0");
    reject("CB0[8]","CB0[65]");
    reject("CB0[8]","CB0[5]");
    reject("immediateIndexed","dynamicIndexed");
    reject("o3.xyzw","o3.xyz");
    reject("cb0[4]","cb0[3]");
    reject("cb0[0]","cb0[4]");
    reject("cb0[0]","cb0[r0.x + 0]");
    reject("mov r1.w","mov r2.w");
    reject("0x3f800000","0x3f800001");
    reject("dp4 o3.x","mov r1.w, v0.x\ndp4 o3.x");
    reject("dp4 o3.y","mov r1.x, v0.x\ndp4 o3.y");
    reject("o3.w, r1","o3.w, r2");
    reject("o3.z, r1.xyzw","o3.z, r1.wzyx");
    reject("dp4 o3.x","dp4_sat o3.x");
    reject("mov o1.xy","mov o3.xy");
    reject("mov r1.xyz","if_nz v0.x\nmov r1.xyz");
    reject("ret","ret\nmov o3.x, r0.x");
    reject("ret","");
    expect(!ProjectionRows::inspect(nullptr,0),"Missing shader");
}

Matrix sourceMatrix(const ClipSource& c) {
    return {36,0,8,95, 2,75,0,14, 0,0,40*c.zScale,15*c.zScale+c.zBias, 0,0,40,15};
}
void compose(bool reversed) {
    const auto c=ClipSource::perspective({1.2f,.7f},40,4,40000,reversed);
    auto rows=sourceMatrix(c);
    expect(ProjectionPage::pointProjection(rows,c),"Canonical points");
    for(int i=0;i<16;++i) {
        auto invalid=rows;
        invalid[i]=std::numeric_limits<float>::quiet_NaN();
        expect(!ProjectionPage::pointProjection(invalid,c),"Invalid float");
    }
    for(unsigned i=8;i<12;++i) {
        auto biased=rows;
        biased[i]+=.01f;
        expect(!ProjectionPage::pointProjection(biased,c),"Custom depth passed");
    }
    for(float yaw:{0.f,.47f,1.6f,3.1f,5.2f}) for(float side:{-.032f,.032f}) {
        Eye eye;
        eye.orientation[1]=std::sin(yaw/2);
        eye.orientation[3]=std::cos(yaw/2);
        eye.position[0]=side;
        eye.position[1]=1.75f;
        eye.position[2]=4.95f;
        eye.left=-.82f;
        eye.right=1.29f;
        eye.up=.9f;
        eye.down=-1.25f;
        float t[16];
        expect(eyePointMatrix(c,eye,t),"Eye projection");
        const auto joined=ProjectionPage::compose(rows,t);
        for(float z:{-20.f,0.f,15.f,150.f}) {
            const float p[]{3.f,-2.f,z,1};
            float clip[4]{};
            for(int i=0;i<4;++i) for(int j=0;j<4;++j) clip[i]+=rows[4*i+j]*p[j];
            clip[2]=1;
            for(unsigned k=0;k<4;++k) {
                double a=0,b=0;
                for(int i=0;i<4;++i) {
                    a+=double(clip[i])*t[i*4+k];
                    b+=double(joined[4*k+i])*p[i];
                }
                expect(std::abs(a-b)<.0008,"Direct and geometry projections disagree");
            }
        }
    }
}
void packing() {
    ProjectionPage page;
    const auto c=ClipSource::perspective({1,.6f},40,4,40000);
    const auto matrix=sourceMatrix(c);
    std::vector<uint8_t> input(18*16);
    std::memcpy(input.data()+2*16,matrix.data(),sizeof(matrix));
    const auto original=input;
    expect(!page.add({2,16},input,c,0).count,"Disabled page");
    page.reset(true);
    auto add=[&](ProjectionRows r) {return page.add(r,input,c,0);};
    expect(!add({0,3}).count && !add({3,6}).count && !add({2,19}).count,"Invalid block span");
    expect(!add({2,65}).count && !add({~0u,8}).count,"Out of bounds rows");
    const auto one=add({2,16}),again=add({2,16}),padded=add({2,17});
    expect(one.first==0 && one.count==16 && again.first==0 && again.count==16 &&
           padded.first==16 && padded.count==32 && page.bytes()==768 && page.size()==2,"Aliased layout");
    expect(!add({1,16}).count,"Reused block for other rows");
    auto other=c;
    other.unitsPerMeter=41;
    expect(!page.add({2,16},input,other,0).count,"Mixed camera");
    expect(input==original,"Source constants changed");
    expect(!page.upload(nullptr,Eye{}),"Invalid context");
    page.reset(true);
    input.resize(64*16,0);
    for(unsigned i=0;i<ProjectionPage::limit/1024;++i)
        expect(page.add({2,64},input,c,64*i).count==64,"Premature cap");
    expect(!page.add({2,64},input,c,ProjectionPage::limit/16).count,"Page overflow");
    expect(add({2,64}).count==64,"Valid duplicate at cap");
    page.reset(false);
    expect(page.size()==0 && page.bytes()==0 && !add({2,64}).count,"Reset failed");
}
}

int main() try {
    signatures();
    compose(false);
    compose(true);
    packing();
    std::puts("PASS isolated eye projection, asymmetric views, finite points and bounded packing");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL %s\n",e.what());
    return 1;
}
