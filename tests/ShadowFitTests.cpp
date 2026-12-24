#include "CapturedBatch.h"
#include "ShadowFit.h"
#include "ShadowAffine.h"
#include "ShadowBounds.h"
#include "WarpReplay.h"
#include <algorithm>
#include <chrono>
#include <thread>
#include <d3dcompiler.h>
#include <cstdio>
#include <cstring>
#include <stdexcept>
namespace {
using namespace vr;
void expect(bool cond,const char* msg){if(!cond) throw std::runtime_error(msg);}
std::shared_ptr<Program> program(bool instanced=false) {
    const char* text=instanced?R"(
        cbuffer Uniforms:register(b0){row_major float4x4 m;}
        float4 main(float3 p:POSITION,float3 t:TEXCOORD0):SV_Position {return mul(float4(p+t,1),m);}
    )":R"(
        cbuffer Uniforms:register(b0){row_major float4x4 m;}
        float4 main(float3 p:POSITION):SV_Position {return mul(float4(p,1),m);}
    )";
    Microsoft::WRL::ComPtr<ID3DBlob> code;
    expect(SUCCEEDED(D3DCompile(text,std::strlen(text),nullptr,nullptr,nullptr,"main","vs_5_0",
                               D3DCOMPILE_ENABLE_STRICTNESS,0,&code,nullptr)),"Shader compile");
    auto vs=std::make_shared<Program>();
    auto data=static_cast<const uint8_t*>(code->GetBufferPointer());
    vs->code.assign(data,data+code->GetBufferSize());
    return vs;
}
Snapshot make(std::shared_ptr<Program> vs,unsigned key,unsigned tile,bool mismatch=false) {
    Snapshot s;
    s.shadowId=key;
    s.cascade=tile;
    s.vs=vs;
    s.stride=36;
    s.layout={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0}};
    s.indices={0,1,2,1,2,3};
    const float x=3.f*key-10.f;
    const float y=2.f*float(key%3);
    const float z=key==10 ? -16.f : key+7.f;
    const float points[4][9]{{x,y,z},{x+2,y,z},{x,y+2,z},{x,y,z+3}};
    const float projection[16]={20,0,0,0, 0,40,0,0, 0,0,40.04f,40, 0,0,-4.004f,0};
    const float scale=tile==1?.01f:.025f;
    const float ortho[16]={0,scale,0,0, -scale,0,0,0, 0,0,-.001f,0,
                           mismatch?.7f:.2f,-.25f,.5f,1};
    s.vb.resize(sizeof(points));std::memcpy(s.vb.data(),points,sizeof(points));
    s.cb.resize(64);std::memcpy(s.cb.data(),tile?ortho:projection,64);
    return s;
}
Snapshot copies(const std::shared_ptr<Program>& vs,unsigned key,unsigned tile,std::initializer_list<float> offsets) {
    auto s=make(vs,key,tile);
    s.layout.push_back({"TEXCOORD",0,DXGI_FORMAT_R32G32B32_FLOAT,0,1,1});
    s.instanceStride=12;
    s.instanceCount=UINT(offsets.size());
    s.instances.resize(s.instanceStride*offsets.size());
    size_t i=0;
    for(float x:offsets) {
        std::memcpy(s.instances.data()+i,&x,sizeof(x));
        i+=s.instanceStride;
    }
    s.extendedShadow=tile!=0;
    return s;
}
void testInstances() {
    const auto vs=program(),instanced=program(true);
    CapturedBatch f;
    const ClipSource src{{2,1},40,1.001f,-4.004f};
    for(unsigned i=1;i<=7;++i) f.draws.push_back(make(vs,i,0));
    f.draws.push_back(copies(instanced,8,0,{4,0}));
    f.draws.push_back(copies(instanced,9,0,{8}));
    for(unsigned i=0;i<f.draws.size();++i) f.mesh.parts.push_back({i,src});
    for(unsigned tile:{1u,2u}) {
        for(unsigned i=1;i<=7;++i) f.shadows.push_back(make(vs,i,tile));
        // Different instance order and multiplicity. The camera supplies
        // two of these placements, and both light tiles share the rest.
        f.shadows.push_back(copies(instanced,8,tile,{0,19,4,19}));
        f.shadows.push_back(make(vs,9,tile));
        f.shadows.push_back(copies(instanced,10,tile,{7}));
        auto broken=copies(instanced,11,tile,{0});
        broken.instances.pop_back();
        f.shadows.push_back(std::move(broken));
    }
    const auto text=calibrateShadows(f);
    std::puts(text.c_str());
    const auto& points=f.supplement.points;
    expect(points.size()==18 && f.supplement.indices.size()==18,"Incorrect placement count");
    expect(f.supplement.baselineCorners==18,"Short batch should have no extra tier");
    expect(text.find("missing output 1")!=std::string::npos,"Malformed stream not diagnosed");
    expect(std::abs(points[0].x-33)<.001 && std::abs(points[6].x-17)<.001 &&
           std::abs(points[12].x-27)<.001,"Mixed indexed and instanced placements");
    expect(text.find("distinct from camera 2 | instanced 2 | extended 2")!=std::string::npos,"Placement accounting");
    // No placement agrees with the camera, so a previously unverified
    // instanced program cannot supply a new placement or a hidden family.
    f.draws[7]=copies(instanced,8,0,{9});
    const auto unknown=calibrateShadows(f);
    expect(unknown.find("no shader fit 6")!=std::string::npos,"Missing shader support not diagnosed");
    expect(points.size()==6 && std::abs(points[0].x-17)<.001,"Unverified instance shader accepted");
    // If the camera family's input is unavailable, do not guess its copy.
    f.draws[8].instances.pop_back();
    const auto rejected=calibrateShadows(f);
    expect(rejected.find("missing camera 1")!=std::string::npos,"Camera mismatch not diagnosed");
    expect(points.empty(),"Unverified camera placement accepted");
}
void testTiers() {
    auto vs=program();
    CapturedBatch f;
    for(unsigned i=1;i<=6;++i) {
        f.draws.push_back(make(vs,i,0));
        f.mesh.parts.push_back({i-1,{{2,1},40,1.001f,-4.004f}});
        f.shadows.push_back(make(vs,i,1));
    }
    // Each slice crosses the budget as a whole. Do not split a placement,
    // even if the rest of the tier could hold some of its triangles.
    constexpr size_t corners=192000;
    for(unsigned i=10;i<39;++i) {
        auto s=make(vs,i,1);
        s.indices.resize(corners);
        for(size_t j=6;j<corners;++j) s.indices[j]=s.indices[j%6];
        f.shadows.push_back(std::move(s));
    }
    const auto first=calibrateShadows(f);
    expect(f.supplement.points.size()==9*corners && f.supplement.baselineCorners==9*corners,
           "Ordinary capture changed budget or cut a placement");
    expect(first.find("cap 20")!=std::string::npos,"Ordinary cap count");
    f.expandedShadow=true;
    const auto expanded=calibrateShadows(f);
    std::puts(expanded.c_str());
    expect(f.supplement.points.size()==28*corners && f.supplement.indices.size()==28*corners &&
           f.supplement.baselineCorners==9*corners,"Expanded tier boundary");
    expect(expanded.find("cap 1")!=std::string::npos &&
           expanded.find("extra triangles 1216000")!=std::string::npos,"Expanded capture accounting");
}
void testBounds() {
    CapturedBatch frame;
    frame.sequence=17;
    frame.avatar={{104,6,89},true};
    frame.camera={{100,7,90},{.8f,-.6f,0},{.6f,.8f,0},1.2f,1.7f};
    shadow::Fit fit{};
    fit.valid=true;
    fit.model={{{0,2,0},{-3,0,0},{0,0,5}},{.125,-.25,.5},{1,2,3}};
    shadow::Bounds b;
    expect(b.measure(frame,fit.model),"Missing light planes");
    // Looking back along -world X, gate right is +world Z. The point
    // (3,5,10) lies (-8.8,5.9,2) from the source camera before rotation.
    const double expected[]{-2.,-.56,-10.58};
    double v[3]{1,2,3};
    for(int i=0;i<3;++i) {
        const auto* p=b.planes[i];
        const double light=3*p[0]+5*p[1]+10*p[2]+p[3]-fit.model.origin[i];
        for(int j=0;j<3;++j) v[j]+=light*fit.model.m[i][j];
    }
    for(int i=0;i<3;++i) expect(std::abs(v[i]-expected[i])<1.e-5,"Unexpected clip coordinates");
    std::ostringstream log;
    shadow::logBounds(log,frame,3,fit);
    expect(log.str().find("Shadow bounds | source 17 | tile 3 | X ")!=std::string::npos,"Bounds schema");
    expect(!b.measure(frame,{}),"Singular matrix accepted");
    frame.avatar.valid=false;
    expect(!b.measure(frame,fit.model),"Missing anchor accepted");
}
void run() {
    auto vs=program();
    CapturedBatch frame;
    const ClipSource src{{2,1},40,1.001f,-4.004f};
    for(unsigned i=1;i<=7;++i) {
        frame.draws.push_back(make(vs,i,0));
        frame.mesh.parts.push_back({i-1,src});
    }
    for(unsigned tile:{1u,2u}) {
        for(unsigned i=1;i<=7;++i) frame.shadows.push_back(make(vs,i,tile,i==4));
        frame.shadows.push_back(make(vs,10,tile));
    }
    auto verify=[&] {
        const auto& out=frame.supplement;
        expect(out.indices.size()==6 && out.points.size()==6,"Either duplicate or missing triangle");
        const auto& p=out.points[0];
        expect(std::hypot(p.x-20,p.y-2,p.z+16)<.001,"Signed rear point failed calibration");
    };
    const auto text=calibrateShadows(frame);
    std::puts(text.c_str());
    expect(text.find("light fits 1")!=std::string::npos,"Shadow shader fit not used");
    verify();
    for(auto& s:frame.shadows) s.vs.reset();
    const auto raw=calibrateShadows(frame);
    std::puts(raw.c_str());
    expect(raw.find("vertex fits 1")!=std::string::npos,"Static vertex fit not used");
    verify();
    // The raw path must not borrow a transform from a different b0.
    for(auto& s:frame.shadows) if(s.shadowId==10) s.cb[0]^=1;
    calibrateShadows(frame);
    expect(frame.supplement.points.empty(),"Raw vertex fit accepted unmatched transform");
    frame.shadows.clear();
    for(unsigned i:{1u,2u,3u,10u}) frame.shadows.push_back(make(vs,i,1));
    calibrateShadows(frame);
    expect(frame.supplement.points.empty(),"Fit without independent control");
    std::vector<shadow::Group> groups(6);
    for(size_t i=0;i<groups.size();++i) for(unsigned j=0;j<3;++j) {
        const SurfacePoint p{float(i),float(j),0.f};
        groups[i].points.push_back({p,p});
    }
    expect(!shadow::Fit::solve(groups).valid,"Coplanar calibration was accepted");
}
bool same(const ShadowSurface& a,const ShadowSurface& b) {
    return a.indices==b.indices && a.points.size()==b.points.size() && !a.points.empty() &&
        !std::memcmp(a.points.data(),b.points.data(),a.points.size()*sizeof(a.points[0]));
}
// The software device outlives a call. Whatever ran on it before, a batch must
// give the very same bytes as on a device of its own.
void testReuse() {
    const auto vs=program(),instanced=program(true);
    auto pack=[&] {
        CapturedBatch f;
        for(unsigned i=1;i<=7;++i) { f.draws.push_back(make(vs,i,0));f.mesh.parts.push_back({i-1,{{2,1},40,1.001f,-4.004f}}); }
        for(unsigned i=1;i<=7;++i) f.shadows.push_back(make(vs,i,1));
        f.shadows.push_back(make(vs,10,1));
        return f;
    };
    std::vector<Snapshot> scene;
    for(unsigned i=1;i<=7;++i) scene.push_back(make(vs,i,0));
    std::vector<Snapshot> other{copies(instanced,8,0,{4,0}),copies(instanced,9,0,{8})};
    auto broken=copies(instanced,11,0,{0});
    broken.cb.resize(16); // reads past its constants
    other.push_back(broken);
    // Drawn on a device that has never seen anything else.
    releaseReplayDevices();
    SurfaceMesh first;
    const auto text=replaySnapshots(scene,&first);
    releaseReplayDevices();
    auto lit=pack();
    const auto shadow=calibrateShadows(lit);
    releaseReplayDevices();
    const auto made=replayDevicesCreated();
    for(int round=0;round<3;++round) {
        SurfaceMesh mesh,mixed;
        replaySnapshots(other,&mixed);
        replaySnapshots(other,&mixed,ReplayPurpose::DepthFit);
        expect(replaySnapshots(scene,&mesh)==text,"A used device changed the result");
        auto again=pack();
        expect(calibrateShadows(again)==shadow && same(again.supplement,lit.supplement),"A used device changed the shadow fit");
    }
    expect(replayDevicesCreated()==made+1,"A replay still creates its own device");
    // Reported, not judged: the clock depends on what else the PC does.
    auto median=[&](bool fresh) {
        std::vector<double> ms;
        for(int i=0;i<9;++i) {
            SurfaceMesh mesh;
            if(fresh) releaseReplayDevices();
            const auto start=std::chrono::steady_clock::now();
            replaySnapshots(scene,&mesh);
            ms.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
        }
        std::sort(ms.begin(),ms.end());
        return ms[ms.size()/2];
    };
    std::printf("Small replay, median of 9 | new device %.2f ms | kept device %.2f ms\n",median(true),median(false));
    releaseReplayDevices();
    const auto before=replayDevicesCreated();
    // Two at the same time need two devices, and never more.
    auto work=[&](bool& good) {
        good=true;
        for(int i=0;i<6;++i) { SurfaceMesh mesh;good&=replaySnapshots(scene,&mesh)==text; }
    };
    bool left{},right{};
    std::thread a(work,std::ref(left)),b(work,std::ref(right));
    a.join();b.join();
    expect(left && right,"Replays on two threads disturbed each other");
    expect(replayDevicesCreated()<=before+2,"Idle devices were not used again");
    releaseReplayDevices();
}
}
int main() {
    try {run();testInstances();testTiers();testBounds();testReuse();}
    catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
    std::puts("Shadow fit validated against two cascades, indexed and instanced placements, signed depth and degeneracy");
}

