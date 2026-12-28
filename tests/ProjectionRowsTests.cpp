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
    // A camera matrix can be shared between several placements. Prove
    // the three *other* rows by how they feed that camera, even when
    // the lighting and colour shaders use different register numbers.
    auto transformed=[&](const char* extra,const char* y="r2.xyzw",const char* z="8") {
        auto p=program;
        p.replace(p.find("CB0[8]"),6,"CB0[12]");
        p.replace(p.find("mov r1.xyz"),p.find("dp4 o3.x")-p.find("mov r1.xyz"),std::string(
            "mov r2.xyz, v1.xyzx\n"
            "mov r2.w, l(0x3f800000)\n"
            "dp4 r1.x, r2.xyzw, cb0[6].xyzw\n"
            "dp4 r1.y, ")+y+", cb0[7].xyzw\n"
            "dp4 r1.z, r2.xyzw, cb0["+z+"].xyzw\n"
            "mov r1.w, l(0x3f800000)\n"+extra);
        return ProjectionRows::parse(p);
    };
    auto local=transformed("dp3 r2.x, r1.xyzx, r1.xyzx\n");
    expect(local.placed() && local.first==2 && local.object==6,"Lost the ordered object rows");
    expect(!layout.placed() && !transformed("mov r1.x, v0.x\n").placed() &&
           !transformed("","r3.xyzw").placed() && !transformed("","r2.xyzw","9").placed() &&
           !transformed("","r2.yxzw").placed(),"Ambiguous vertex transform");
    expect(transformed("mov r1.xy, v0.xyxx\n").first==2,"Losing an object matrix destroyed the lens");
    // The disassembler prints float arguments in hex. The two letters
    // in "cb" occur in ordinary constants, including packed wind values.
    auto extra=[&](const char* operation) {
        auto p=program;
        p.insert(p.find("dp4 o3.x"),std::string(operation)+"\n");
        return ProjectionRows::parse(p);
    };
    expect(extra("add r1.x, r1.x, l(0x3ecb0abc)").first==2,"Hex float mistaken for a constant buffer");
    expect(extra("mad r1.xy, l(0x3ecb0abc,0x423fcb00,0x00000000,0x00000000), -cb0[0].xyxx, r1.xyxx").first==2,
           "Failed to read a negated constant after a literal");
    expect(!extra("mad r1.xy, l(0x3ecb0abc,0x423fcb00,0x00000000,0x00000000), -cb0[4].xyxx, r1.xyxx"),
           "Missed a later read of the projection");
    expect(!extra("add r1.x, r1.x, -|cb0[4].x|"),"Missed an absolute projection read");
    expect(!extra("add r1.x, r1.x, cb1[1].x"),"Accepted a second buffer");
    expect(!extra("add r1.x, r1.x, cb0[8].x"),"Accepted a register outside the declaration");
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
    const std::string wind=
        "dcl_resource_texture2d (float,float,float,float) t3\n"
        "dcl_sampler s3, mode_default\n";
    auto displaced=[&](const std::string& declaration,const std::string& dst,const std::string& uv) {
        auto p=program;
        p.insert(p.find("dcl_output"),declaration);
        p.insert(p.find("dp4 o3.x"),"sample_l_indexable(texture2d)(float,float,float,float) "+dst+
                                     ", "+uv+", t3.xyzw, s3, l(0x00000000)\n");
        return ProjectionRows::parse(p);
    };
    expect(displaced(wind,"r1.x","r1.xyxx").first==2,"Rejected a displaced point");
    expect(!displaced(wind,"r1.w","r1.xyxx"),"A sampled w need not be a point");
    expect(!displaced(wind,"r1.x","cb0[3].xyxx"),"Wind read used camera rows");
    expect(!displaced(wind,"o3.x","r1.xyxx"),"Texture wrote position directly");
    expect(!displaced(wind+wind,"r1.x","r1.xyxx"),"Repeated field declarations");
    expect(!displaced("","r1.x","r1.xyxx"),"Unbound field");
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
// One common lens fit is learned from many single-precision vertices.
// During a turn the world origin crosses the camera plane. The fitted
// intercept error does not vanish when the translation changes sign.
void turnAcrossOrigin() {
    const ClipSource camera{{1.24517047f,.7004084f},39.370079f,1.000425935f,-10.46785927f};
    Matrix point{.73893970f,.31513870f,0,-12667.169f,
                 .06515893f,-.15278515f,-1.41845608f,-16140.777f,
                 -.38979268f,.91398889f,-.11635354f,266.44763f,
                 -.38962671f,.91359973f,-.11630400f,276.79736f};
    expect(ProjectionPage::pointProjection(point,camera),"Calibrated point rejected on turn");
    for(float slope:{1.00042486f,1.000425935f,1.00042665f})
    for(float offset:{-10.468648f,-10.46786f,-10.46694f}) {
        auto fitted=camera;
        fitted.zScale=slope;
        fitted.zBias=offset;
        for(float w:{-50000.f,-207.820068f,-59.944092f,-39.528564f,-.05f,0.f,.05f,41.83447f,50000.f}) {
            point[15]=w;
            point[11]=camera.zScale*w-10.467626f;
            expect(ProjectionPage::pointProjection(point,fitted),"Point coverage depended on heading");
            auto custom=point;
            custom[11]+=.2f;
            expect(!ProjectionPage::pointProjection(custom,fitted),"Depth offset passed on turn");
            custom=point;
            custom[10]+=.00001f;
            expect(!ProjectionPage::pointProjection(custom,fitted),"Nonparallel depth passed on turn");
            custom=point;
            for(unsigned i=0;i<4;++i) custom[8+i]+=.001f*custom[12+i];
            expect(!ProjectionPage::pointProjection(custom,fitted),"Different depth slope passed on turn");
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
    auto same=[&](auto range){ return page.unchanged(range,input.data(),input.size()); };
    expect(same(one) && same(again) && same(padded) &&
           !page.unchanged(one,nullptr,input.size()) && !page.unchanged(padded,input.data(),16*16) &&
           !same(ProjectionPage::Range{one.first,padded.count,one.entry}) &&
           !same(ProjectionPage::Range{padded.first,padded.count,one.entry}),"Wrong source binding");
    for(size_t i=0;i<input.size();++i) {
        input[i]^=1;
        expect(same(one)==(i>=16*16) && same(padded)==(i>=17*16),"Missed changed or padded byte");
        input[i]^=1;
    }
    expect(!add({1,16}).count,"Reused block for other rows");
    auto other=c;
    other.unitsPerMeter=41;
    expect(!page.add({2,16},input,other,0).count,"Mixed camera");
    expect(input==original,"Source constants changed");
    expect(!page.upload(nullptr,Eye{}),"Invalid context");
    page.reset(true);
    expect(!same(one) && !same(again) && !same(padded),"A discarded page identified the next pose");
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
    turnAcrossOrigin();
    packing();
    std::puts("PASS isolated eye projection, asymmetric views, finite points and bounded packing");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL %s\n",e.what());
    return 1;
}
