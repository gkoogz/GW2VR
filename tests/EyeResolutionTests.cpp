// Exercise the actual widgets in an isolated ImGui context. No OS window,
// real mouse or keyboard, game, headset or user preference file is involved.
#include "EyeResolutionControl.h"
#include "WorldBudget.h"
#include "StereoGpuTime.h"
#include "XrVisibility.h"
#include "XrExtensions.h"
#include "imgui_internal.h"
#include <windows.h>
#include <cmath>
#include <cstring>
#include <fstream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace vr;
void expect(bool ok,const char* message) {
    if(!ok) throw std::runtime_error(message);
}
EyeLimits frameLimits() {
    return {{{3036,3036},{3036,3036}},{{8192,8192},{8192,8192}}};
}

unsigned maskReads[2]{};
void extensionList() {
    const auto read=[](const char*,uint32_t size,uint32_t* n,XrExtensionProperties* p)->XrResult {
        if(!size){*n=3;return XR_SUCCESS;}
        if(size!=3 || p[0].type!=XR_TYPE_EXTENSION_PROPERTIES)return XR_ERROR_VALIDATION_FAILURE;
        *n=2;
        strcpy_s(p[0].extensionName,"XR_KHR_visibility_mask");
        strcpy_s(p[1].extensionName,"XR_EXT_hand_tracking_data_source");
        return XR_SUCCESS;
    };
    const auto names=extensionNames(read);
    expect(names && *names=="XR_EXT_hand_tracking_data_source XR_KHR_visibility_mask" &&
           offersExtension(*names,XR_KHR_VISIBILITY_MASK_EXTENSION_NAME) &&
           offersExtension(*names,"XR_EXT_hand_tracking_data_source") &&
           !offersExtension(*names,"XR_EXT_hand_tracking") && !offersExtension(*names,"mask") &&
           !extensionNames(nullptr),"Runtime extension selection or list length changed");
}
bool maskChanged{};
XrResult XRAPI_PTR lensQuery(XrSession,XrViewConfigurationType type,uint32_t index,
                            XrVisibilityMaskTypeKHR kind,XrVisibilityMaskKHR* mask) {
    if(index>=2 || type!=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO ||
       kind!=XR_VISIBILITY_MASK_TYPE_VISIBLE_TRIANGLE_MESH_KHR ||
       !mask || mask->type!=XR_TYPE_VISIBILITY_MASK_KHR)return XR_ERROR_VALIDATION_FAILURE;
    ++maskReads[index];
    mask->vertexCountOutput=8;mask->indexCountOutput=18;
    if(!mask->vertexCapacityInput || !mask->indexCapacityInput)return XR_SUCCESS;
    if(maskChanged)return XR_ERROR_SIZE_INSUFFICIENT;
    const XrVector2f octagon[]{{-.93f,-.32f},{-.30f,-.93f},{.3f,-.93f},{.93f,-.32f},
                                {.93f,.32f},{.30f,.93f},{-.30f,.93f},{-.93f,.32f}};
    std::copy_n(octagon,8,mask->vertices);
    for(unsigned i=0;i<6;i++){
        mask->indices[3*i]=0;mask->indices[3*i+1]=i+1;mask->indices[3*i+2]=i+2;
    }
    if(index)mask->indices[17]=8; // bad index in the right mesh only
    return XR_SUCCESS;
}
// Headset software that gives no visible mesh: 1 the outline with its list,
// 2 the outline as points in order, 3 only the hidden mesh, 4 nothing.
unsigned lensForm{},formReads[3]{};
XrResult XRAPI_PTR lensOther(XrSession,XrViewConfigurationType,uint32_t index,
                            XrVisibilityMaskTypeKHR kind,XrVisibilityMaskKHR* mask) {
    if(index>=2 || !mask || mask->type!=XR_TYPE_VISIBILITY_MASK_KHR)return XR_ERROR_VALIDATION_FAILURE;
    ++formReads[kind==XR_VISIBILITY_MASK_TYPE_VISIBLE_TRIANGLE_MESH_KHR?0:kind==XR_VISIBILITY_MASK_TYPE_LINE_LOOP_KHR?1:2];
    mask->vertexCountOutput=mask->indexCountOutput=0;
    const XrVector2f octagon[]{{-.93f,-.32f},{-.30f,-.93f},{.3f,-.93f},{.93f,-.32f},
                                {.93f,.32f},{.30f,.93f},{-.30f,.93f},{-.93f,.32f}};
    if(kind==XR_VISIBILITY_MASK_TYPE_LINE_LOOP_KHR && (lensForm==1 || lensForm==2)) {
        mask->vertexCountOutput=8;mask->indexCountOutput=lensForm==1?8:0;
        if(!mask->vertexCapacityInput)return XR_SUCCESS;
        std::copy_n(octagon,8,mask->vertices);
        for(unsigned i=0;i<mask->indexCountOutput;i++)mask->indices[i]=i;
    }
    if(kind==XR_VISIBILITY_MASK_TYPE_HIDDEN_TRIANGLE_MESH_KHR && lensForm==3) {
        // The four corners beyond the lines through the octagon's slanted sides.
        mask->vertexCountOutput=12;mask->indexCountOutput=12;
        if(!mask->vertexCapacityInput)return XR_SUCCESS;
        unsigned n=0;
        for(float sx:{-1.f,1.f})for(float sy:{-1.f,1.f}) {
            mask->vertices[n]={1.5f*sx,-.231905f*sy};mask->vertices[n+1]={-.288689f*sx,1.5f*sy};mask->vertices[n+2]={1.5f*sx,1.5f*sy};
            for(unsigned k=0;k<3;k++)mask->indices[n+k]=n+k;
            n+=3;
        }
    }
    return XR_SUCCESS;
}
void lensForms() {
    XrFovf fov{-.7854f,.7854f,.7854f,-.7854f};
    XrVisibility whole;
    const auto session=reinterpret_cast<XrSession>(&whole);
    whole.bind(lensQuery);
    const auto* seen=whole.forEye(session,0,fov);
    expect(seen && whole.report(0).kind==LensReport::Visible && whole.report(0).given[0]==8 &&
           whole.report(0).given[1]==LensReport::notAsked,"A visible mesh was not taken as before");
    const LensBands visible=*seen;
    for(unsigned form:{1u,2u,3u,4u}) {
        lensForm=form;
        XrVisibility mask;
        mask.bind(lensOther);
        const auto* made=mask.forEye(session,0,fov);
        const auto report=mask.report(0);
        if(form==4) {
            expect(!made && report.result==LensReport::Empty && !report.given[0] && !report.given[1] && !report.given[2],
                   "No mask at all was not reported as empty");
            continue;
        }
        expect(made && made->active() && report.result==LensReport::Used,"Another form of the lens mask was not used");
        expect(report.kind==(form==3?LensReport::Hidden:LensReport::Outline) && !report.given[0] &&
               report.given[1]==(form==3?0:8) && report.given[2]==(form==3?12:LensReport::notAsked),"Forms given not reported");
        float widest=0;
        for(unsigned i=0;i<LensBands::count;i++) {
            const auto& a=visible.rows[i];const auto& b=made->rows[i];
            // Never less than the visible mesh shows.
            expect(b.l<=a.l+1e-4f && b.r>=a.r-1e-4f,"A form of the mask hides what the visible mesh shows");
            widest=std::max({widest,a.l-b.l,b.r-a.r});
        }
        // The outline is the same shape. The hidden corners leave the two
        // upright sides open (7 % of the width with the guard).
        expect(widest<(form==3?.08f:1e-4f),"A form of the mask cuts far less than the visible mesh");
        expect(made->rows[0].l>.2f && made->rows[63].r<.8f && made->fraction<.93f,"Corners not cut");
        std::printf("Lens mask from the %s: %.1f%% of the picture (visible mesh %.1f%%).\n",
                    LensReport::from(report.kind),100.f*made->fraction,100.f*visible.fraction);
    }
    // Switched off, only the visible mesh is asked for.
    lensForm=1;
    const unsigned before=formReads[1]+formReads[2];
    expect(LiveSwitch::set("lens-forms",false),"Switch lens-forms missing");
    XrVisibility off;
    off.bind(lensOther);
    expect(!off.forEye(session,0,fov) && off.report(0).result==LensReport::Empty && formReads[1]+formReads[2]==before,
           "Switched off, another form was still asked for");
    LiveSwitch::set("lens-forms",true);
    // Flipped while a session runs, the trim made from another form goes and
    // comes back, and the headset software is asked again only at the flip.
    lensForm=3;
    XrVisibility running;
    running.bind(lensOther);
    expect(running.forEye(session,0,fov) && running.report(0).kind==LensReport::Hidden,"No trim from the hidden mesh");
    const unsigned asked=formReads[1]+formReads[2];
    for(int i=0;i<3;i++) running.forEye(session,0,fov);
    expect(formReads[1]+formReads[2]==asked,"The headset software was asked again without a change");
    LiveSwitch::set("lens-forms",false);
    expect(!running.forEye(session,0,fov) && !running.forEye(session,0,fov) && running.report(0).result==LensReport::Empty &&
           formReads[1]+formReads[2]==asked,"Switched off while the session runs, the trim stayed");
    LiveSwitch::set("lens-forms",true);
    expect(running.forEye(session,0,fov) && running.report(0).result==LensReport::Used &&
           running.report(0).kind==LensReport::Hidden && formReads[1]+formReads[2]>asked,
           "Switched on again while the session runs, the trim did not come back");
    lensForm=0;
    // A round lens whose four hidden corners come as many thin triangles
    // (100 a corner), listed from the border inwards and the other way round.
    // Listed backwards, each line once needed one pass over all triangles per
    // triangle and gave up after 64. The cover is the same either way, never
    // hides a point of the circle, and takes a few milliseconds. One triangle
    // over the limit is refused.
    struct P {float x,y;};
    for(unsigned slices:{100u,128u,129u}) {
        std::vector<P> points;
        std::vector<uint32_t> indices;
        for(unsigned c=0;c<4;c++) {
            const float sx=c&1?1.f:-1.f,sy=c&2?1.f:-1.f;
            const auto first=uint32_t(points.size());
            points.push_back({sx,sy});
            for(unsigned i=0;i<=slices;i++) {
                const float a=1.5707963f*float(i)/float(slices);
                points.push_back({sx*std::cos(a),sy*std::sin(a)});
            }
            for(unsigned i=0;i<slices;i++) {indices.push_back(first);indices.push_back(first+1+i);indices.push_back(first+2+i);}
        }
        LensBands made[2];
        double ms[2]{};
        for(unsigned back=0;back<2;back++) {
            if(back) for(size_t i=0,n=indices.size()/3;i<n/2;i++) for(unsigned k=0;k<3;k++) std::swap(indices[3*i+k],indices[3*(n-1-i)+k]);
            LARGE_INTEGER f,a,b;
            QueryPerformanceFrequency(&f);QueryPerformanceCounter(&a);
            made[back]=LensBands::projectHidden(points.data(),unsigned(points.size()),indices.data(),unsigned(indices.size()),-1.f,1.f,-1.f,1.f);
            QueryPerformanceCounter(&b);
            ms[back]=1000.*double(b.QuadPart-a.QuadPart)/double(f.QuadPart);
        }
        if(4*slices>LensBands::hiddenLimit) {
            expect(!made[0].active() && !made[1].active(),"A hidden mesh over the limit was not refused");
            continue;
        }
        expect(made[0].active() && made[1].active() && made[0].fraction>.785f && made[0].fraction<.88f,
               "Many thin hidden triangles did not give the circle");
        for(unsigned i=0;i<LensBands::count;i++) {
            const auto& row=made[0].rows[i];const auto& other=made[1].rows[i];
            expect(row.l==other.l && row.r==other.r,"The order of the hidden triangles changed the cover");
            // The widest the circle gets inside this row.
            const float y0=1-2*row.t,y1=1-2*row.b,nearest=y0*y1<=0?0.f:std::min(std::abs(y0),std::abs(y1));
            const float half=std::sqrt(std::max(0.f,1-nearest*nearest));
            expect(row.l<=.5f-.5f*half+1e-4f && row.r>=.5f+.5f*half-1e-4f,"The cover from many hidden triangles hides a point of the lens");
        }
        expect(ms[0]<60 && ms[1]<60,"The cover from a hidden mesh took too long for the headset thread");
        std::printf("Lens mask from %u hidden triangles: %.1f%% of the picture in either order, %.2f and %.2f ms.\n",
                    4*slices,100.f*made[0].fraction,ms[0],ms[1]);
    }
}
void lensMask() {
    XrVisibility mask;
    XrFovf fov{-.7854f,.7854f,.7854f,-.7854f};
    const auto session=reinterpret_cast<XrSession>(&mask);
    expect(!mask.forEye(session,0,fov),"Missing extension clipped a lens");
    expect(mask.report(0).result==LensReport::NoExtension,"Missing extension not reported");
    mask.bind(lensQuery);
    auto* first=mask.forEye(session,0,fov);
    expect(first && first->active() && first->fraction<.91f && maskReads[0]==2,"Expected lens coverage");
    expect(mask.report(0).result==LensReport::Used && mask.report(0).share==first->fraction &&
           mask.report(1).result==LensReport::Waiting,"Lens mask report");
    const float left=first->rows[32].l;
    fov.angleLeft=-.94f;
    const auto* shifted=mask.forEye(session,0,fov);
    expect(shifted && shifted->rows[32].l>left+.08f && maskReads[0]==2,
           "Changed FOV lost tangent projection or re-queried mesh");
    expect(!mask.forEye(session,1,fov) && maskReads[1]==2 && mask.forEye(session,0,fov),
           "Corrupt mesh crossed eyes");
    mask.invalidate(0);
    maskChanged=true;
    expect(!mask.forEye(session,0,fov) && maskReads[0]==4,"Changed mask reused an old crop");
    expect(mask.report(0).result==LensReport::Failed && mask.report(1).result==LensReport::Unusable,
           "Reason for an unused mask lost");
    maskChanged=false;
    mask.invalidate(0);
    expect(mask.forEye(session,0,fov) && maskReads[0]==6,"Valid mask could not recover");
    // A square of tangents. Seen through a wide lens it is no useful cover,
    // through one it fills there is nothing to cut.
    const XrVector2f square[]{{-1,-1},{1,-1},{1,1},{-1,1}};
    const uint32_t both[]{0,1,2,0,2,3};
    const auto whole=LensBands::project(square,4,both,6,-1,1,-1,1),part=LensBands::project(square,4,both,6,-4,4,-4,4);
    expect(!whole.active() && whole.measured>.98f && !part.active() && part.measured>.05f && part.measured<.2f,
           "Rejected masks lost their size");
}
// Simulate the time between actual presented pairs. GPU answers can
// arrive every fourth pair or later without a single gap in playback.
void severeLoad() {
    const auto limits=frameLimits();
    StereoSampleInterval cadence;
    expect(cadence.begin(1000,false) && !cadence.begin(1012,false) && !cadence.begin(1025,false) &&
           !cadence.begin(1037,false) && cadence.begin(1050,false),"Unexpected sampling rate at 80 Hz");
    expect(!cadence.begin(1550,true) && !cadence.begin(2050,true) && cadence.begin(2550,false) &&
           cadence.begin(3050,false),"Slow sampling blocked the next available query");
    unsigned missed=0;
    for(unsigned rate=2;rate<=5;++rate)for(unsigned stride:{4u,7u}) {
        for(unsigned display:{12u,1000u/rate}) {
            WorldBudget b;
            const auto output=limits.resolve(.6f);
            b.configure(output,limits,true,11,0);
            unsigned first=0;
            for(unsigned i=1;i<=stride*4;++i) {
                const auto now=uint64_t(i)*1000/rate;
                b.sample(now,float(display),i%stride ? 0.f : 120.f,b.revision());
                if(!first && b.percent()<100)first=i;
            }
            if(first!=stride*2 || b.percent()!=70 || b.world().eye[0]!=EyeExtent{1275,1275} ||
               b.world().eye[1]!=b.world().eye[0]) ++missed;
        }
    }
    std::printf("World load. 2 through 5 stereo pairs per second, slow responses missed %u of 16.\n",missed);
    expect(!missed,"Repeated GPU overload ignored at low rates");
    {   // Held (LateImage.h): whatever the timings say, the size stays, also over a
        // change of the world. Released: only what was drawn since then counts.
        WorldBudget b;
        const auto output=limits.resolve(1.f);
        b.configure(output,limits,true,11,0);
        uint64_t now=0;
        const auto feed=[&](unsigned pairs,float ms,uint64_t tag) {for(unsigned i=0;i<pairs;++i)b.sample(now+=100,12.f,ms,tag);};
        feed(12,20.f,b.revision());
        const auto before=b.percent();
        expect(before<100,"The load did not lower the size, the test is void");
        const auto tag=b.revision();
        b.hold(true,now);
        feed(60,120.f,b.revision());feed(60,120.f,tag);feed(200,1.f,b.revision());
        b.configure(output,limits,true,12,now);
        feed(60,120.f,b.revision());
        expect(b.percent()==before,"A held size changed");
        const auto during=b.revision();
        b.hold(false,now);
        feed(60,120.f,during);
        expect(b.percent()==before,"Pairs from the held time changed the size afterwards");
        feed(60,120.f,b.revision());
        expect(b.percent()<before,"The size did not follow the load again");
        std::puts("PASS: a held world size stays, and follows the load again afterwards.");
    }
    // The three levels of the menu, under a load that never fits.
    for(unsigned level=1;level<=3;++level) {
        Settings s;s.dynamicLevel=level;
        WorldBudget b;
        const auto output=limits.resolve(1.f);
        b.configure(output,limits,true,11,0,s.leastWorld(),budgetShare(s.level()));
        for(unsigned i=1;i<=60;++i)b.sample(i*500ull,12.f,120.f,b.revision());
        expect(b.percent()==(level==1?80u:level==2?60u:40u),"A dynamic resolution level left its range");
        // Another level counts at once, also when it asks for a larger world.
        b.configure(output,limits,true,11,40000,80);
        expect(b.percent()>=80,"A new level waited for headroom");
        b.configure(output,limits,false,11,40001,80);
        expect(b.percent()==100,"No dynamic resolution must keep the whole size");
    }
    WorldBudget b;
    b.configure(limits.resolve(1.f),limits,true,41,0);
    const auto tag=b.revision();
    // Lengthy CPU work or a missing timestamp does not implicate the GPU.
    for(unsigned i=1;i<=32;++i)b.sample(500*i,500.f,i%4?0.f:3.f,tag);
    expect(b.percent()==100,"Reduced quality on a CPU stall");
    b.sample(16500,500.f,110.f,tag);
    b.sample(18700,500.f,110.f,tag);
    expect(b.percent()==100,"Votes survived a pause");
    for(unsigned i=1;i<=12;++i)b.sample(18700+500*i,500.f,0.f,tag);
    b.sample(25200,500.f,110.f,tag);
    expect(b.percent()==100,"Votes survived an extended loss of timestamps");
    b.sample(25700,500.f,110.f,tag);
    expect(b.percent()==55,"No response to renewed GPU pressure");
    for(unsigned i=1;i<=32;++i)b.sample(25700+500*i,500.f,100.f,tag);
    expect(b.percent()==55,"Pressured a new size with delayed results");
}
// A steady scene with isolated slow pairs, as recorded on a Steam Frame.
// Those spikes used to hold the world at its floor with time to spare.
void spikes() {
    const auto limits=frameLimits();
    for(unsigned every:{0u,33u,12u}) {
        WorldBudget b;
        b.configure(limits.resolve(1.f),limits,true,51,0);
        // Shader preparation when a map opens.
        for(unsigned i=1;i<=8;++i)b.sample(i*90,12.5f,60.f,b.revision());
        expect(b.percent()<=55,"Ignored a sustained overload at map start");
        unsigned lowest=100,changes=0;
        auto revision=b.revision();
        for(unsigned i=9;i<4000;++i) {
            const float scale=b.percent()*.01f;
            const float cost=(3.f+11.f*scale*scale)*(every && i%every==0?2.4f:1.f);
            b.sample(i*90,12.5f,cost,b.revision());
            if(i<700)revision=b.revision();
            else {lowest=std::min(lowest,b.percent());changes+=revision!=b.revision();revision=b.revision();}
        }
        std::printf("World load. Slow pair every %u, settled at %u%%, lowest %u%%, %u later changes.\n",
                    every,b.percent(),lowest,changes);
        expect(lowest>=60 && b.percent()<=75,"Isolated spikes held the world size down");
        expect(changes<=2,"World size oscillated under a steady load");
    }
}
// Costs from a recorded session on the owner's headset, the median over all
// reporting windows of one world size. "Pixels" are light, light tiles,
// recovery, background, mirror and late.
struct Recorded {unsigned side;float whole,pixels;};
constexpr Recorded recorded[]{{1214,10.9f,4.75f},{2125,19.9f,10.32f},{3036,32.7f,18.25f}};
// Windows 162 to 180. The game and the system took the GPU away for a while,
// with an unchanged world size. Mean and peak span of each window.
constexpr float interrupted[][2]{{9.27f,37.92f},{20.54f,63.88f},{27.11f,54.53f},{23.39f,73.51f},{23.42f,55.73f},
    {24.03f,65.63f},{34.99f,138.95f},{26.16f,96.96f},{36.34f,151.34f},{20.13f,44.65f},{24.13f,95.9f},
    {42.24f,208.37f},{23.07f,64.01f},{9.71f,39.16f}};
// A fight that fills the view with blended effects. The other stages are too
// small to help. Then the fight ends, and an ordinary overload follows.
void blendedLoad() {
    const auto limits=frameLimits();
    const auto frame=[](float glass,float effects,float light,float rest,float area) {
        std::array<float,GpuParts::limit> ms{};
        ms[16]=glass*area;ms[17]=effects*area;ms[13]=light*area;ms[0]=rest;
        return ms;
    };
    const auto total=[](const auto& ms) {float sum=0;for(float v:ms)sum+=v;return sum;};
    unsigned lowest[2]{100,100};
    for(bool fallback:{false,true}) {
        WorldBudget b;
        BlendedLoad load;
        std::mt19937 random(5);
        std::uniform_real_distribution<float> unit(0,1);
        b.configure(limits.resolve(1.f),limits,true,71,0);
        unsigned i=0,changes=0;
        const auto play=[&](unsigned pairs,float glass,float effects,float light,float rest) {
            changes=0;
            for(unsigned n=0;n<pairs;++n) {
                const float scale=b.percent()*.01f;
                auto ms=frame(glass,effects,light,rest,scale*scale);
                // Another program takes the GPU during any stage now and then.
                if(unit(random)<.1f) ms[unit(random)<.5f?13:17]+=8;
                const float whole=total(ms);
                const auto was=b.revision();
                b.sample(++i*90,12.5f,whole,was,fallback?load.pixels(ms,whole):GpuParts::pixels(ms));
                lowest[fallback]=std::min(lowest[fallback],b.percent());
                changes+=n>pairs/2 && was!=b.revision();
            }
        };
        play(600,4,12,2,4);
        std::printf("Effects fill the view. World size %u%% %s.\n",b.percent(),fallback?"with the fallback":"by counted stages");
        if(!fallback) continue;
        expect(b.percent()<=75 && b.percent()>=55 && changes<=2,"Heavy effects kept the full world size or made it oscillate");
        play(900,.2f,.4f,2,3);
        expect(b.percent()==100,"The world size did not return after the effects");
        // Work that no size changes. Few effects may not lower the picture.
        play(600,.4f,.8f,1,14);
        expect(b.percent()==100,"A few effects lowered the size without a benefit");
        play(600,.4f,.8f,14,4);
        expect(b.percent()<100,"An ordinary pixel load was ignored");
    }
    expect(lowest[0]==100,"The counted stages alone would have been enough");
    // With much fixed work the effects are a small share of the smaller pair.
    // The size still has to come to rest.
    for(float period:{11.1f,12.5f}) for(float rest:{4.f,8.f,14.f,20.f}) {
        WorldBudget b;
        BlendedLoad load;
        std::mt19937 random(9);
        std::uniform_real_distribution<float> noise(.95f,1.05f);
        b.configure(limits.resolve(1.f),limits,true,72,0);
        unsigned changes=0,late=0;
        for(unsigned i=1;i<=1800;++i) {
            const float scale=b.percent()*.01f;
            auto ms=frame(4,8,2,rest,scale*scale);
            for(auto& v:ms) v*=noise(random);
            const float whole=total(ms);
            const auto was=b.revision();
            b.sample(i*90,period,whole,was,load.pixels(ms,whole));
            if(was!=b.revision()) { ++changes;late+=i>600; }
        }
        std::printf("Effects with %.0f ms of fixed work at %.1f ms: %u%% after %u changes.\n",rest,period,b.percent(),changes);
        expect(b.percent()<100 && changes<=6 && !late,"The world size pumps during heavy effects");
    }
}
void stageCosts() {
    std::array<float,GpuParts::limit> ms{};
    for(auto& v:ms) v=1;
    expect(GpuParts::pixels(ms)==6,"Wrong number of pixel stages");
    const char* counted[]{"light tiles","recovery","light","background","mirror","late"};
    for(unsigned i=0;i<GpuParts::limit;++i) {
        ms={};ms[i]=2;
        const bool pixel=std::any_of(std::begin(counted),std::end(counted),[&](auto* n){return !std::strcmp(n,GpuParts::names[i]);});
        expect(GpuParts::pixels(ms)==(pixel?2.f:0.f),"A stage counts for the wrong cost");
    }
    const auto limits=frameLimits();
    // Lowering the size saves about 1.4 of 20 ms in the first case.
    for(bool heavy:{false,true}) {
        WorldBudget b;
        b.configure(limits.resolve(1.f),limits,true,61,0);
        for(unsigned i=1;i<600;++i)b.sample(i*90,12.5f,20.f,b.revision(),heavy?14.f:2.f);
        expect(heavy ? b.percent()<100 : b.percent()==100,heavy?"Ignored a pixel load":"Lowered the size without a benefit");
    }
    // The size a real overload settles at is steady, and the recorded large
    // sizes still come down.
    const auto load=[](float side) {
        unsigned i=side<=recorded[1].side?0:1;
        const auto& a=recorded[i];
        const auto& b=recorded[i+1];
        const float t=(side*side-float(a.side)*a.side)/(float(b.side)*b.side-float(a.side)*a.side);
        return std::array<float,2>{a.whole+t*(b.whole-a.whole),a.pixels+t*(b.pixels-a.pixels)};
    };
    for(float period:{12.5f,25.f}) {
        WorldBudget b;
        b.configure(limits.resolve(1.f),limits,true,62,0);
        unsigned changes=0;
        for(unsigned i=1;i<4000;++i) {
            const auto cost=load(float(b.world().eye[0].width));
            const auto was=b.revision();
            b.sample(i*90,period==25.f && i==1?25.f:period,cost[0],b.revision(),cost[1]);
            changes+=i>1500 && was!=b.revision();
        }
        std::printf("Recorded load at %.1f ms settled at %u%%.\n",b.period(),b.percent());
        expect(b.percent()<=65 && !changes,"Recorded overload kept or oscillated");
    }
    // A pair is interrupted for a random time, in whichever stage it was. The
    // quiet cost fits, so the size has to stay. Judging the whole time alone
    // takes it to the smallest one.
    unsigned finalSize[2]{};
    for(bool stages:{false,true}) {
        WorldBudget b;
        const auto output=limits.resolve(1.f,1821);
        b.configure(output,limits,true,63,0);
        std::mt19937 random(11);
        std::uniform_real_distribution<float> unit(0,1);
        unsigned lowest=100,i=0;
        for(const auto& w:interrupted) for(unsigned n=0;n<48;++n) {
            const float side=float(b.world().eye[0].width);
            // Cheap enough for the 16.7 ms display used here.
            const float pixels=recorded[0].pixels*.5f*side*side/(1214.f*1214.f),rest=recorded[0].whole-recorded[0].pixels*.9f;
            float gap=0;
            if(unit(random)<.6f) gap=std::min(w[1],-std::log(1-.98f*unit(random))*std::max(0.f,w[0]-9.f)/.6f);
            const bool hit=unit(random)*(pixels+rest)<pixels;
            b.sample(++i*100,16.67f,pixels+rest+gap,b.revision(),stages?pixels+(hit?gap:0.f):0.f);
            lowest=std::min(lowest,b.percent());
        }
        finalSize[stages]=lowest;
    }
    std::printf("Interrupted GPU. Lowest world size %u%% by whole time, %u%% by stage.\n",finalSize[0],finalSize[1]);
    expect(finalSize[0]<=70 && finalSize[1]>=95,"Interruptions lowered the world size");
    // Reduced for a good reason before. The size returns once it stops
    // helping, even while every pair is still late.
    WorldBudget b;
    b.configure(limits.resolve(1.f),limits,true,64,0);
    unsigned t=0;
    for(;t<60;++t)b.sample(++t*90,12.5f,60.f,b.revision(),45.f);
    expect(b.percent()<=55,"Severe pixel load");
    unsigned changes=0;
    for(unsigned i=0;i<4000;++i) {
        const float scale=b.percent()*.01f;
        const auto was=b.percent();
        b.sample((t+=1)*90,12.5f,18.f+3.f*scale*scale,b.revision(),3.f*scale*scale);
        expect(b.percent()>=was || i<100,"Size went down and up again");
        changes+=was!=b.percent();
    }
    expect(b.percent()>=80 && changes<=12,"A size that saves nothing was kept");
    // Pairs without stage times neither vote nor stop the control for good.
    WorldBudget mixed;
    mixed.configure(limits.resolve(1.f),limits,true,65,0);
    for(unsigned i=1;i<200;++i)mixed.sample(i*90,12.5f,20.f,mixed.revision(),i%3?2.f:0.f);
    expect(mixed.percent()==100,"A pair without stage times lowered the size");
    for(unsigned i=200;i<300;++i)mixed.sample(i*90,12.5f,20.f,mixed.revision());
    expect(mixed.percent()<100,"Losing stage times disabled the control");
}
void pressure() {
    auto limits=frameLimits();
    const auto output=limits.resolve(1.f);
    WorldBudget b;
    b.configure(output,limits,true,11,0);
    const auto tag=b.revision();
    expect(b.world().sameSize(output),"startup changed the display size");
    b.sample(100,12.5f,64.f,tag);
    b.sample(400,62.5f,0.f,tag);
    b.sample(500,62.5f,NAN,tag);
    expect(b.percent()==100,"one slow pair reduced detail");
    b.sample(550,62.5f,64.f,tag);
    expect(b.percent()==55 && b.period()==12.5f && b.world().eye[0]==EyeExtent{1670,1670} &&
           b.world().eye[1]==b.world().eye[0],"missed frame incorrectly increased the budget");
    for(unsigned i=10;i<25;++i)b.sample(i*100,37.5f,45.f,tag);
    expect(b.percent()==55,"delayed results changed a different size");
    for(unsigned i=25;i<40;++i)b.sample(i*100,37.5f,16.f,b.revision());
    expect(b.percent()==40 && b.world().eye[0].width==1214,"GPU overload floor");
    for(unsigned i=40;i<80;++i)b.sample(i*100,12.5f,i%2?9.f:5.f,b.revision());
    expect(b.percent()==40,"oscillation during marginal headroom");
    for(unsigned i=80;i<100;++i)b.sample(i*100,12.5f,5.f,b.revision());
    expect(b.percent()==45,"failed to recover after sustained headroom");
    const auto before=b.revision();
    b.configure(output,limits,true,12,10001);
    expect(b.revision()!=before && b.percent()==45,"map load lost safe budget");
    b.configure(output,limits,false,12,10002);
    expect(b.world().sameSize(output),"fixed mode failed to restore full world size");
    b.configure(output,limits,true,13,10010);
    for(unsigned i=101;i<401;++i) {
        const float scale=b.percent()*.01f;
        const auto cost=20.f*scale*scale+2.f;
        b.sample(i*100,12.5f,cost,b.revision());
    }
    expect(b.percent()>=50 && b.percent()<=65,"no steady state under steady load");
    WorldBudget missed;
    missed.configure(output,limits,true,2,0);
    missed.sample(210,50.f,67.f,missed.revision());
    missed.sample(450,62.5f,59.f,missed.revision());
    expect(missed.percent()<100 && missed.period()<=16.67f,"Sluggish runtime disabled recovery at start");
    missed.sample(500,12.5f,0.f,0);
    expect(missed.period()==12.5f,"Retained startup period after recovery");
    const auto smallEye=limits.resolve(1,900);
    b.configure(smallEye,limits,true,13,40100);
    for(unsigned i=402;i<500;++i)b.sample(i*100,12.5f,64.f,b.revision());
    expect(b.world().sameSize(smallEye),"downscaled a small custom size");
    limits.recommended[1]={2400,1800};
    const auto unequal=limits.resolve(1);
    b.configure(unequal,limits,true,14,50100);
    for(unsigned i=502;i<520;++i)b.sample(i*100,12.5f,64.f,b.revision());
    expect(b.percent()==60 && b.world().eye[1]==EyeExtent{1440,1080} &&
           b.world().eye[0]==EyeExtent{1822,1822},"asymmetric FOV lost");
}
void keyedSettings() {
    const auto folder=std::filesystem::current_path()/("keyed-test-"+std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directories(folder);
    const auto ini=folder/"settings.ini",old=folder/"settings.txt";
    expect(!Settings::stored(folder) && Settings::load(folder).mode==Settings{}.mode,"empty folder is not a profile");
    constexpr auto upgrade=Settings::LegacyScreen::Upgrade;
    for(const char* preset:{"1\n2.8 2 -0.1 1 0 0.25 5\n",
                            "2\n2.8 2 -0.1 1 0 0.25 5\n0 1 0.8 1\n",
                            "3\n2.8 2 -0.1 1 0 0.25 5\n0 1 0.8 1\n1 0 1\n"}) {
        {std::ofstream(old)<<preset;}
        expect(Settings::load(folder,upgrade).renderScale==.65f && Settings::load(folder).renderScale==.8f,
               "Legacy screen scale migration affected the wrong host");
    }
    {std::ofstream(old)<<"gw2vr 4\nimmersive=0\nrenderScale=0.9\neyePixels=0\n";}
    expect(Settings::load(folder,upgrade).renderScale==.9f,"A keyed profile in the old file was capped");
    {std::ofstream(old)<<"3\n2.8 2 -0.1 1 0 0.25 5\n1 2 0.65 1\n1 0 1 1 2 15.3 9.2 1 2 1 1 100 1\n";}
    auto s=Settings::load(folder);
    expect(Settings::stored(folder) && s.mode==1 && s.renderScale==.65f && s.arrowTurn,"v3 profile did not migrate");
    s.mode=0;s.autoStart=true;s.quickMenu=false;s.iconX=-12.5f;s.aimLead=1;s.nameSize=133.25f;
    s.keys[size_t(KeyAction::StartStop)]={0x11d,KeyChord::shift};
    s.keys[size_t(KeyAction::NextMode)]={KeyChord::mouse|4,0};
    s.keys[size_t(KeyAction::Menu)]={};
    s.unknown.emplace_back("future.option","a=b");
    expect(s.write(ini),"save keyed settings");
    auto r=Settings::load(folder);
    expect(!r.mode && r.autoStart && !r.quickMenu && r.iconX==-12.5f && r.aimLead==1 && r.nameSize==133.25f &&
           r.keys==s.keys && r.unknown==s.unknown,"keyed settings round trip");
    expect(Settings::read(old).mode==1,"the old profile was changed");
    {
        auto theater=s;
        theater.mode=unsigned(Mode::DepthOrbit);
        theater.cameraOrigin=2;
        theater.depthLayout.curve=31;
        theater.depthLayout.stereoDepth=120;
        expect(theater.playerHeight==0 && theater.playerPitch==0 && theater.orbitSensitivity==100 &&
               theater.depthOrbitSensitivity==100 && theater.controllerRay,"Legacy player camera migrated away from neutral");
        theater.playerHeight=2.5f;theater.playerPitch=-15.f;theater.orbitSensitivity=72;
        theater.depthOrbitSensitivity=140;theater.controllerRay=false;
        expect(theater.write(ini),"save Depth Orbit");
        const auto saved=Settings::load(folder);
        expect(saved.mode==3 && saved.cameraOrigin==2 && saved.depthLayout.curve==31 &&
               saved.depthLayout.stereoDepth==120 && saved.autoStart && saved.unknown==s.unknown,
               "Depth Orbit reset the theater, remembered geometry origin or automatic start");
        expect(saved.playerHeight==2.5f && saved.playerPitch==-15 && saved.orbitSensitivity==72 &&
               saved.depthOrbitSensitivity==140 && !saved.controllerRay,"Mixed player camera preferences");
        for(auto from:{Mode::Fixed,Mode::Orbit,Mode::Depth,Mode::DepthOrbit}) {
            auto hybrid=saved;
            hybrid.selectMode(from);
            hybrid.selectMode(Mode::TrueDepth);
            expect(hybrid.mode==4 && hybrid.cameraOrigin==2 && hybrid.write(ini),"Save True Depth");
            auto resumed=Settings::load(folder);
            expect(resumed.mode==4 && resumed.cameraOrigin==2 && resumed.autoStart &&
                   resumed.unknown==s.unknown && resumed.keys==s.keys,"True Depth profile round trip");
            resumed.selectMode(Mode::TrueDepth); // automatic start after loading
            const auto matched=resumed.playerCamera();
            expect(matched.lift==0 && matched.degrees==0 && matched.percent==100,
                   "True Depth camera is offset from GW2");
            resumed.selectMode(resumed.nextMode());
            const auto camera=resumed.playerCamera();
            expect(resumed.mode==unsigned(orbits(from)?Mode::Orbit:Mode::Fixed) &&
                   resumed.cameraOrigin==(orbits(from)?2u:0u) && camera.lift==2.5f &&
                   camera.degrees==-15 && camera.percent==72 && resumed.depthOrbitSensitivity==140 &&
                   resumed.depthLayout.curve==31 && resumed.depthLayout.stereoDepth==120,
                   "True Depth changed a saved camera, sensitivity or layout");
            resumed.trueDepthOrbitSensitivity=137;
            resumed.selectMode(Mode::TrueDepth);
            resumed.selectMode(Mode::TrueDepthFixed);
            expect(resumed.write(ini),"Save True Depth Fixed");
            auto fixed=Settings::load(folder);
            expect(fixed.mode==5 && !fixed.cameraOrigin && !fixed.trueDepthOrbit &&
                   fixed.orbitBeforeTrueDepth==orbits(from) && fixed.trueDepthOrbitSensitivity==137 &&
                   fixed.depthOrbitSensitivity==140 && fixed.orbitSensitivity==72,"Reload lost camera choice");
            fixed.selectMode(fixed.nextMode());
            fixed.selectMode(fixed.nextMode());
            expect(fixed.write(ini) && Settings::load(folder).nextMode()==Mode::TrueDepthFixed,
                   "Hybrid preference lost while using another renderer");
            fixed.selectMode(Mode::TrueDepth);
            expect(fixed.playerCamera().percent==137 && fixed.playerCamera().degrees==0 &&
                   fixed.trueDepthOrbit && fixed.orbitBeforeTrueDepth==orbits(from),"Wrong camera response on return");
            fixed.trueDepthOrbitSensitivity=INFINITY;
            fixed.clamp();
            expect(fixed.trueDepthOrbitSensitivity==100,"Non-finite True Depth response");
        }
        theater.playerHeight=50;theater.playerPitch=-55;theater.orbitSensitivity=245;theater.depthOrbitSensitivity=5;
        theater.clamp();
        expect(theater.playerHeight==5 && theater.playerPitch==-30 && theater.orbitSensitivity==200 &&
               theater.depthOrbitSensitivity==25,"Unbounded camera settings");
        theater.playerHeight=-50;theater.playerPitch=55;theater.clamp();
        expect(theater.playerHeight==-5 && theater.playerPitch==30,"Asymmetric camera bounds");
        expect(s.write(ini),"restore profile");
    }
    expect(r.sceneryMiB==scenery::SceneryBudget::medium,"initial scenery budget");
    expect(r.sceneryLighting==0,"existing profiles use the original lighting path");
    expect(r.sceneryPace==0,"existing profiles keep full speed scenery captures");
    for(unsigned rate:{1u,2u,3u,UINT_MAX,0u}) {
        s.sceneryLighting=rate;
        s.sceneryPace=rate==1?2:rate==2?1:rate;
        expect(s.write(ini),"save lighting rate");
        r=Settings::load(folder);
        expect(r.sceneryLighting==(rate<=2?rate:0u) && r.unknown==s.unknown,"lighting rate round trip");
        expect(r.sceneryPace==(rate<=2?s.sceneryPace:0u),"scenery timing is independent of lighting");
    }
    for(unsigned cap:{512u,768u,1024u,0u,UINT_MAX}) {
        s.sceneryMiB=cap;
        expect(s.write(ini),"save scenery limit");
        r=Settings::load(folder);
        expect(r.sceneryMiB==scenery::SceneryBudget::valid(cap) && r.unknown==s.unknown,"scenery limit round trip");
    }
    s.sceneryMiB=scenery::SceneryBudget::medium;
    // Windows in VR: on unless the player says otherwise, stored by name.
    expect(r.panes && r.paneAltTab,"windows must be on by default");
    s.panes=s.paneAltTab=s.paneInput=false;expect(s.write(ini),"save without windows");
    r=Settings::load(folder);
    expect(!r.panes && !r.paneAltTab && !r.paneInput,"windows stay off once switched off");
    s.panes=s.paneAltTab=s.paneInput=true;s.keys[size_t(KeyAction::Windows)]={0x12,KeyChord::ctrl};
    expect(s.write(ini),"save the windows");
    r=Settings::load(folder);
    expect(r.panes && r.paneAltTab && r.paneInput && r.keys==s.keys && r.unknown==s.unknown,"windows round trip");
    // A profile from before the feature gets the new key, unless it already
    // uses the same one.
    constexpr KeyChord fresh{0x11,KeyChord::ctrl|KeyChord::alt};
    {std::ofstream(ini)<<"gw2vr 4\nkey.menu=ctrl+alt+sc2f\n";}
    r=Settings::load(folder);
    expect(r.panes && r.keys==Settings{}.keys && r.keys[size_t(KeyAction::Windows)]==fresh,"the new key is missing in an old profile");
    {std::ofstream(ini)<<"gw2vr 4\nkey.performance=ctrl+alt+sc11\n";}
    r=Settings::load(folder);
    expect(r.keys[size_t(KeyAction::Performance)]==fresh && !r.keys[size_t(KeyAction::Windows)],"the new key took one that was in use");
    // A damaged value resets only itself.
    {std::ofstream(ini)<<"gw2vr 9\r\nmode=7\r\nhudSize=wide\r\nautoStart=1\r\nkey.menu=ctrl+sc\r\nkey.recenter=mouse1\r\nnameSize = 120\r\n";}
    r=Settings::load(folder);
    expect(r.mode==Settings{}.mode && r.hudSize==100 && r.autoStart && r.nameSize==120 && r.keys==Settings{}.keys,
           "damaged value spread");
    // The backup takes over when the file itself is unreadable.
    s.immersive=false;s.renderScale=.9f;s.eyePixels=0;
    expect(s.write(ini) && s.write(ini),"save twice");
    {std::ofstream blank(ini);}
    expect(Settings::load(folder).nameSize==133.25f,"backup was not used");
    expect(Settings::load(folder,upgrade).renderScale==.9f,"A keyed backup was capped after a flat session");
    for(const char* text:{"sc00","ctrl+","mouse2","alt+sc1ff","win+sc2f","","sc2g"}) {
        KeyChord c;
        expect(!KeyChord::parse(text,c),"invalid key accepted");
    }
    std::filesystem::remove_all(folder);
}
void persistence() {
    // Non-ASCII Windows user names and Steam folders must survive
    // migration, saving and replacing the backup even on an ANSI locale.
    const auto path=std::filesystem::current_path()/(L"eye-\u8a66\u9a13-"+std::to_wstring(GetCurrentProcessId())+L".txt");
    {std::ofstream(path)<<"3\n2.8 2 -0.1 1 0 0.25 5\n1 2 0.65 1\n1 0 1 1 2 15.3 9.2 1 0 1 1 100 1\n";}
    auto s=Settings::read(path);
    expect(!s.eyePixels && s.renderScale==.65f && s.detail==2 && s.worldScale==2,"legacy v3 preferences");
    expect(s.gameHud && s.worldLabels && s.hudSize==100 && s.skillDrop==51.5f && s.hudCurve==40.f && s.nameSize==100.f,
           "Missing HUD defaults for existing profiles");
    expect(s.adaptiveWorld && s.depthLayout.size==100 && s.depthLayout.down==0 &&
        s.depthLayout.curve==0 && s.depthLayout.worldLabels && s.depthLayout.room,
        "Older profiles need a centred theater with deep names and room light");
    const auto legacy=[&](float size) {
        {std::ofstream(path)<<"3\n2.8 2 -0.1 1 0 0.25 5\n1 2 0.65 1\n1 0 1 1 2 15.3 9.2 1 0 1 1 100 1 0\n"
                            <<"1 1 "<<size<<" 58.5 100 115 0\n";}
        return Settings::read(path);
    };
    auto migrated=legacy(100);
    expect(migrated.skillDrop==51.5f && migrated.hudCurve==40 && migrated.nameSize==115 &&
           !migrated.adaptiveWorld && migrated.renderScale==.65f,"Legacy default HUD migration");
    const auto custom=legacy(95);
    expect(custom.hudSize==95 && custom.skillDrop==58.5f && custom.hudCurve==100,
           "Custom HUD silently migrated");
    migrated.skillDrop=58.5f;migrated.hudCurve=100;
    expect(migrated.write(path) && Settings::read(path).skillDrop==58.5f &&
           Settings::read(path).hudCurve==100,"Explicit legacy layout migrated twice");
    s.adaptiveWorld=false;
    s.depthLayout={119.f,-9.5f,-.2f,68.f,125.f,false};
    s.depthLayout.room=false;
    s.gameHud=false;s.worldLabels=true;s.hudSize=83.f;s.skillDrop=54.f;s.hudCurve=47.f;s.nameSize=170.f;s.cursorSpeed=185.f;
    s.smoothMotion=false;s.keyboard=true;s.keyboardPlace={-.1f,.5f,.6f,.7f,.25f,.33f};
    expect(!s.hudForward && !s.hudLift && !s.hudBulge && !s.depthLayout.lift &&
           !s.depthLayout.bulge,"An older profile must keep its view");
    s.hudLift=.42f;s.hudBulge=76;s.depthLayout.lift=-.63f;s.depthLayout.bulge=41;
    expect(s.fullZoom && !s.hudAspect,"A profile without the new keys had invalid defaults");
    expect(s.stereoDepth==100 && s.depthLayout.stereoDepth==100,"Old profiles must use headset spacing");
    s.stereoDepth=118;s.depthLayout.stereoDepth=106;
    s.hudAspect=ClientAspect::square;s.fullZoom=false;
    s.hudForward=.75f;s.dynamicLevel=3;
    for(int pct=50;pct<=200;pct+=5) {
        s.renderScale=float(pct)/100;
        expect(s.write(path),"save scale");
        s=Settings::read(path);
        const auto pair=frameLimits().resolve(s.renderScale);
        const auto side=unsigned(3036*pct/100);
        expect(!s.eyePixels && !pair.limited && pair.eye[0]==EyeExtent{side,side} &&
            pair.eye[0]==pair.eye[1],"slider scale did not round trip");
    }
    expect(s.stereoDepth==118 && s.depthLayout.stereoDepth==106,"Lost independent stereo depth settings");
    expect(s.hudAspect==ClientAspect::square && !s.fullZoom,"Camera distance and client aspect did not round trip");
    expect(!s.gameHud && s.worldLabels && s.hudSize==83.f && s.skillDrop==54.f && s.hudCurve==47.f && s.nameSize==170.f,
           "HUD settings changed during resolution adjustment");
    s.gameHud=true;s.worldLabels=false;
    s.eyePixels=2161;
    s.iconPlace=2;s.monitorX=.3475f;s.monitorY=.5625f;
    expect(s.write(path),"save custom square");
    s=Settings::read(path);
    std::filesystem::remove(path);
    std::filesystem::remove(path.native()+L".bak");
    expect(s.eyePixels==2161 && s.renderScale==2.f && s.worldScale==2.f && s.detail==2,"lost exact custom side");
    expect(s.gameHud && !s.worldLabels && s.hudSize==83.f && s.skillDrop==54.f && s.hudCurve==47.f,"HUD toggles coupled");
    expect(s.nameSize==170.f,"Nameplate size did not persist");
    expect(s.monitorX==.3475f && s.monitorY==.5625f && s.iconPlace==2,"Dragged performance display was not saved");
    auto broken=s;broken.monitorX=-.5f;broken.clamp();
    expect(broken.monitorX==-1 && broken.monitorY==-1,"A damaged monitor position must fall back beside the icon");
    expect(s.hudForward==.75f && s.dynamicLevel==3,"Alignment did not persist");
    expect(s.hudLift==.42f && s.hudBulge==76 && s.depthLayout.lift==-.63f &&
        s.depthLayout.bulge==41,"Independent height and bulge did not round trip");
    auto wild=s;
    wild.hudForward=50;wild.dynamicLevel=9;wild.clamp();
    expect(wild.hudForward==HudPlacement::farthest && wild.dynamicLevel==2,"Alignment limits");
    wild.skillDrop=200;wild.hudLift=-9;wild.hudBulge=450;wild.depthLayout.lift=7;
    wild.depthLayout.bulge=std::numeric_limits<float>::quiet_NaN();wild.clamp();
    expect(wild.skillDrop==HudPlacement::maxDrop && wild.hudLift==-HudPlacement::liftLimit &&
        wild.hudBulge==100 && wild.depthLayout.lift==HudPlacement::liftLimit && !wild.depthLayout.bulge,
        "Damaged shape input was accepted");
    expect(!s.adaptiveWorld && s.cursorSpeed==185.f,"adaptive or cursor setting lost");
    const auto& depth=s.depthLayout;
    expect(depth.size==119 && depth.down==-9.5f && depth.forward==-.2f && depth.curve==68 &&
        depth.nameSize==125 && !depth.worldLabels && !depth.room,"Independent Depth preferences lost");
    wild.depthLayout={5.f,190.f,7.f,-4.f,400.f,true};wild.clamp();
    expect(wild.depthLayout.size==HudPlacement::minSize && wild.depthLayout.down==Settings::DepthLayout::limit &&
        wild.depthLayout.forward==HudPlacement::farthest && !wild.depthLayout.curve && wild.depthLayout.nameSize==200,"Theater limits");
    {std::ofstream(path)<<"gw2vr 4\nmenus=0\nhudSize=108\ndepth.down=bad\ndepth.size=85\n";}
    const auto retired=Settings::read(path);
    expect(retired.unknown.empty() && retired.hudSize==108 && retired.depthLayout.size==85 &&
        retired.depthLayout.down==0 && retired.depthLayout.worldLabels,"Obsolete menus setting survived or damaged another setting");
    std::filesystem::remove(path);
    expect(!s.smoothMotion && s.keyboard && s.keyboardPlace.right==-.1f && s.keyboardPlace.forward==.5f &&
           s.keyboardPlace.down==.6f && s.keyboardPlace.width==.7f && s.keyboardPlace.turn==.25f && s.keyboardPlace.depth==.33f,"keyboard window lost");
    auto limits=frameLimits();
    expect(limits.resolve(.65f).eye[0]==EyeExtent{1973,1973},"existing Frame size");
    expect(limits.resolve(2.f).eye[0]==EyeExtent{6072,6072},"200% size");
    expect(limits.resolve(1.f,s.eyePixels).eye[0]==EyeExtent{2161,2161},"custom rounded");
    limits.maximum[1].height=3000;
    auto clamped=limits.resolve(2.f,4000);
    expect(clamped.limited && clamped.eye[0]==EyeExtent{3000,3000} && clamped.eye[0]==clamped.eye[1],"both eyes must fit");
    limits.recommended[1]={2000,1700};
    clamped=limits.resolve(2.f);
    expect(clamped.limited && clamped.eye[1]==EyeExtent{4000,3000},"runtime limit");
    expect(limits.resolve(.7f).eye[1]==EyeExtent{1400,1190},"rectangular recommendation");
    s.eyePixels=UINT_MAX;
    s.renderScale=4.f;
    s.clamp();
    expect(!s.eyePixels && s.renderScale==2.f,"invalid resolution");
}

struct Menu {
    EyeResolutionControl control;
    EyeLimits limits=frameLimits();
    Settings settings;
    int changes{};
    float width=338;
    ImGuiIO& io=ImGui::GetIO();

    void frame() {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0,0});
        ImGui::SetNextWindowSize({width,240});
        ImGui::Begin("Test",nullptr,ImGuiWindowFlags_NoTitleBar);
        changes+=control.draw(settings,limits,limits.resolve(.65f),limits.known(),false);
        ImGui::End();
        ImGui::Render();
        expect(ImGui::GetDrawData()->TotalVtxCount>0,"resolution widget missing");
    }
    ImVec2 find(const char* name) {
        const auto id=ImGui::FindWindowByName("Test")->GetIDNoKeepAlive(name);
        for(float y=8;y<213;y+=6) for(float x=16;x<width;x+=32) {
            io.MousePos={x,y};
            frame();
            if(ImGui::GetCurrentContext()->HoveredId==id) return io.MousePos;
        }
        throw std::runtime_error(name);
    }
    void click(const char* name) {
        find(name);
        io.MouseDown[0]=true;frame();
        io.MouseDown[0]=false;frame();
    }
    void submit(const char* digits) {
        click("##EyePixels");
        io.AddInputCharactersUTF8(digits);
        frame();
        io.KeysDown[13]=true;frame();
        io.KeysDown[13]=false;frame();
    }
    void sliders() {
        settings.renderScale=.65f;
        frame();frame();
        const auto mid=find("##EyeScale");
        const auto id=ImGui::GetCurrentContext()->HoveredId;
        const auto edge=[&](float direction) {
            io.MousePos=mid;
            do {
                io.MousePos.x+=direction;frame();
            } while(ImGui::GetCurrentContext()->HoveredId==id && io.MousePos.x>0 && io.MousePos.x<width);
            return io.MousePos.x;
        };
        const float margin=2+ImGui::GetStyle().GrabMinSize*.5f;
        const float left=edge(-1)+1+margin,right=edge(1)-margin;
        expect(right-left>120,"slider unusable at minimum window size");
        for(int pct=50;pct<=200;pct+=5) {
            const int before=changes;
            io.MousePos={right,mid.y};frame();
            io.MouseDown[0]=true;frame();
            // Traverse ticks with the pointer held. Nothing is sent until Apply.
            io.MousePos.x=left;frame();
            io.MousePos.x=left+(right-left)*(pct-50)/150.f;frame();
            io.MouseDown[0]=false;frame();
            expect(changes==before,"resized during drag");
            click("Apply resolution");
            expect(changes==before+1 && !settings.eyePixels &&
                settings.renderScale==float(pct)/100,"wrong tick");
        }
        submit("2160");
        expect(settings.eyePixels==2160 && changes==32,"custom Enter");
        submit("8193");
        expect(settings.eyePixels==2160 && changes==32,"invalid size changed settings");
        click("Cancel##EyeSize");
        expect(changes==32,"cancel changed size");
        click("Scale");
        click("Apply resolution");
        expect(!settings.eyePixels && changes==33,"could not return to scale");
        limits={};
        submit("1927");
        expect(changes==34 && settings.eyePixels==1927,"custom entry before connecting");
        limits=frameLimits();
        frame();
        expect(changes==34 && settings.eyePixels==1927,"connection overwrote custom");
    }
};
}

// The four choices of the menu: each gives up more than the one before,
// and the grey note under the dropdown comes from the same table.
void levels() {
    const auto limits=frameLimits();
    const auto output=limits.resolve(1.f);
    // One load that the card just carries at 80 Hz: 9 of 12.5 ms per pair.
    // Light waits, Medium shrinks the world, Strong shrinks it further.
    unsigned settled[DynamicLevel::count]{};
    for(unsigned level=0;level<DynamicLevel::count;++level) {
        Settings s;s.adaptiveWorld=level!=0;if(level)s.dynamicLevel=level;
        expect(&s.level()==&DynamicLevel::of(level),"The setting names another level");
        WorldBudget b;
        b.configure(output,limits,s.adaptiveWorld,11,0,s.leastWorld(),budgetShare(s.level()));
        // A third of the pair does not depend on the size of the world.
        for(unsigned i=1;i<=120;++i)
            b.sample(i*13ull*4,12.5f,3.f+6.f*b.percent()*b.percent()/10000.f,b.revision());
        settled[level]=b.percent();
    }
    std::printf("Levels under 9.0 of 12.5 ms: none %u%%, light %u%%, medium %u%%, strong %u%%.\n",
                settled[0],settled[1],settled[2],settled[3]);
    expect(settled[0]==100 && settled[1]==100 && settled[2]<100 && settled[2]>=85 && settled[3]<settled[2] && settled[3]>=70,
           "The levels do not leave the game more of the card step by step");
    // The rig can take that saving away: then every level waits like Light.
    switches::levelShare.set("level-share",false);
    expect(budgetShare(DynamicLevel::of(3))==DynamicLevel::plainShare,"The share switch does nothing");
    switches::levelShare.set("level-share",true);
    expect(budgetShare(DynamicLevel::of(3))==.5f,"The share switch stuck");
    // The shaded part of an eye: whole for every level but Strong, a circle there.
    float kept[DynamicLevel::count]{};
    for(unsigned level=0;level<DynamicLevel::count;++level) {
        const auto& l=DynamicLevel::of(level);
        expect(l.name && l.note && std::strlen(l.note)>40 && std::strlen(l.note)<100,"A level without its grey note");
        expect(std::strlen(l.description(true))<100 && l.description(false)==l.note &&
               (std::strstr(l.description(false),"circle")!=nullptr)==(l.rim>0) &&
               !std::strstr(l.description(true),"circle"),"Description disagrees with world coverage");
        for(unsigned other=0;other<level;++other)
            expect(std::strcmp(l.note,DynamicLevel::of(other).note) && l.least<DynamicLevel::of(other).least &&
                   l.share<=DynamicLevel::of(other).share,"Two levels give up the same");
        LevelRim rim;
        const auto* bands=rim.select(l,-1,1,-1,1,nullptr);
        kept[level]=bands?bands->fraction:1;
        if(level<3) {expect(!bands && !(l.rim>0),"Only Strong may leave a part of the eye black");continue;}
        expect(bands && bands->active(),"A level shades the whole eye");
        // Rows are whole, so the cover is a little larger than the circle, never smaller.
        expect(kept[level]>=l.kept() && kept[level]<l.kept()+.04f,"The cover is not the circle of the level");
        // Every pixel inside the circle is drawn, and no pixel twice: the
        // rectangles that carry the cover to the card neither overlap nor
        // leave a hole in it.
        unsigned lost=0,twice=0,holes=0,wide=0;
        const float reach=l.rim;
        for(unsigned y=0;y<512;++y) for(unsigned x=0;x<512;++x) {
            const float u=(x+.5f)/512,v=(y+.5f)/512,tx=2*u-1,ty=1-2*v;
            unsigned hits=0;
            for(const auto& r:bands->rows) hits+=u>=r.l && u<r.r && v>=r.t && v<r.b;
            const auto& row=rim.spans()[unsigned(v*LensBands::count)];
            lost+=tx*tx+ty*ty<reach*reach && !hits;
            holes+=u>=row.l && u<row.r && !hits;
            twice+=hits>1;
        }
        for(const auto& r:bands->rows) wide+=r.r-r.l>.5f;
        expect(!lost && !holes && !twice,"The cover cuts into its own circle or draws a pixel twice");
        // Few rectangles are as wide as the eye: each costs a line of pixels shaded twice.
        expect(wide<=28,"The cover is made of rows as wide as the eye again");
        // The middle half of the picture is never touched.
        for(unsigned i=LensBands::count/4;i<LensBands::count*3/4;++i)
            expect(rim.spans()[i].l<=.25f && rim.spans()[i].r>=.75f,"A level cut into the middle of the eye");
    }
    std::printf("Levels shade %.1f / %.1f / %.1f / %.1f %% of a square eye.\n",100*kept[0],100*kept[1],100*kept[2],100*kept[3]);
    expect(kept[0]==1 && kept[1]==1 && kept[2]==1 && kept[3]<.9f && kept[3]>.6f,
           "Only Strong shades a circle, and no less than three fifths of the eye");
    // An eye whose lens axis is off the middle: the circle follows the axis
    // and reaches the farthest edge, so only far corners go.
    // No level of the table uses a circle beyond the edge today; the route stays.
    LevelRim rim;
    DynamicLevel beyond=DynamicLevel::of(3);
    beyond.rim=1.07f;
    const auto* off=rim.select(beyond,-1.2f,.8f,-1,1,nullptr);
    expect(off && rim.spans()[32].l==0 && rim.spans()[32].r==1 && rim.spans()[0].l>.05f && rim.spans()[0].r>rim.spans()[0].l,
           "The circle is not around the lens axis");
    // Strong's own circle on that eye: its middle is the lens axis, six tenths across the picture.
    expect(rim.select(DynamicLevel::of(3),-1.2f,.8f,-1,1,nullptr) && rim.spans()[32].r==1 && rim.spans()[32].l>0 &&
           rim.spans()[32].l<.1f && std::abs(.5f*(rim.spans()[0].l+rim.spans()[0].r)-.6f)<.01f && rim.spans()[0].r<.9f,
           "Strong's circle is not around the lens axis");
    // A cover the headset reported is never widened.
    LensBands narrow;
    for(unsigned i=0;i<LensBands::count;++i) narrow.rows[i]={.1f,float(i)/LensBands::count,.9f,float(i+1)/LensBands::count};
    narrow.fraction=narrow.measured=.8f;
    const auto* both=rim.select(DynamicLevel::of(3),-1,1,-1,1,&narrow);
    expect(both && both!=&narrow && rim.spans()[32].l==.1f && rim.spans()[32].r==.9f && both->fraction<.8f,
           "The headset's own cover was lost");
    // Without a circle the headset's cover keeps its pixels, in fewer
    // rectangles: here one, where 64 rows as wide as the eye were drawn.
    const auto same=[&](const LensBands* packed) {
        if(!packed || packed==&narrow || std::abs(packed->fraction-.8f)>.001f) return false;
        unsigned pieces=0;
        for(const auto& r:packed->rows) pieces+=r.r>r.l;
        return pieces==1 && packed->rows[0].l==.1f && packed->rows[0].r==.9f && packed->rows[0].t==0 && packed->rows[0].b==1;
    };
    expect(same(rim.select(DynamicLevel::of(0),-1,1,-1,1,&narrow)),"Level 0 changed the headset's cover");
    expect(!rim.select(DynamicLevel::of(0),-1,1,-1,1,nullptr),"A cover from nothing");
    switches::levelRim.set("level-rim",false);
    expect(same(rim.select(DynamicLevel::of(3),-1,1,-1,1,&narrow)) && !rim.select(DynamicLevel::of(3),-1,1,-1,1,nullptr),
           "The rim switch does nothing");
    switches::levelRim.set("level-rim",true);
    // The rig can have the rows back, for the circle and for the headset's cover.
    switches::coverPack.set("cover-pack",false);
    const auto* rows=rim.select(DynamicLevel::of(3),-1,1,-1,1,nullptr);
    unsigned wideRows=0;
    for(const auto& r:rows->rows) wideRows+=r.r-r.l>.5f;
    expect(wideRows>40 && rim.select(DynamicLevel::of(0),-1,1,-1,1,&narrow)==&narrow,"The pack switch does nothing");
    switches::coverPack.set("cover-pack",true);
    // A real lens shape from the runtime's mesh: every pixel of its rows is
    // still drawn, none twice, and at most a few rectangles are wide.
    struct Corner {float x,y;};
    Corner ring[24];
    std::vector<uint32_t> fan;
    for(unsigned i=0;i<24;++i) {
        const float angle=6.2831853f*i/24;
        ring[i]={.95f*std::cos(angle),.95f*std::sin(angle)};
        if(i>1) fan.insert(fan.end(),{0u,i-1,i});
    }
    const auto lens=LensBands::project(ring,24,fan.data(),unsigned(fan.size()),-1,1,-1,1);
    const auto* packed=rim.select(DynamicLevel::of(0),-1,1,-1,1,&lens);
    expect(lens.active() && packed && packed!=&lens,"The runtime's cover was not packed");
    unsigned holes=0,twice=0,wide=0,was=0;
    for(unsigned y=0;y<512;++y) for(unsigned x=0;x<512;++x) {
        const float u=(x+.5f)/512,v=(y+.5f)/512;
        unsigned hits=0;
        for(const auto& r:packed->rows) hits+=u>=r.l && u<r.r && v>=r.t && v<r.b;
        const auto& row=lens.rows[unsigned(v*LensBands::count)];
        holes+=u>=row.l && u<row.r && !hits;
        twice+=hits>1;
    }
    for(const auto& r:packed->rows) wide+=r.r-r.l>.5f;
    for(const auto& r:lens.rows) was+=r.r-r.l>.5f;
    std::printf("Headset cover: %u rectangles wider than half the eye, %u before. Area %.1f %%, %.1f %% before.\n",
                wide,was,100*packed->fraction,100*lens.fraction);
    expect(!holes && !twice && wide*2<was && packed->fraction<lens.fraction+.03f,"The packed cover lost pixels or saves nothing");
    // What the owner called culling: each level leaves out larger kept
    // scenery than the one before, none without a level. The size is the
    // widest angle between two corners of the object's box, seen from the
    // eye. An eye that sees the box's own coordinates, 2 wide at distance 1:
    // the limits are parts of that width.
    struct Planes {float plane[4][4]{{1,0,0,1},{-1,0,0,1},{0,1,0,1},{0,-1,0,1}};bool ready{true};} sides;
    struct Box {float low[4],high[4];};
    // close is 0.5 % wide and high (0.71 % from corner to corner), distant the
    // same twice as far, deep reaches from half the distance to twice, tall is
    // a pole, behind reaches behind the eye.
    const Box close{{-.005f,-.005f,1,1},{.005f,.005f,1,1}},distant{{-.005f,-.005f,1,2},{.005f,.005f,1,2}},
              deep{{-.005f,-.005f,1,.5f},{.005f,.005f,1,2}},behind{{-.005f,-.005f,1,-1},{.005f,.005f,1,2}},
              tall{{-.0005f,-.5f,1,1},{.0005f,.5f,1,1}};
    const auto tiny=[&](const Box& box,float limit,float l=-1,float r=1,float d=-1,float u=1) {
        return smallInEye(sides,box,limit,l,r,d,u);
    };
    unsigned leftOut[DynamicLevel::count]{};
    for(unsigned level=0;level<DynamicLevel::count;++level) {
        const float limit=DynamicLevel::of(level).leastKept;
        if(level) expect(limit>DynamicLevel::of(level-1).leastKept && limit<.03f,"Levels must leave out more, and never large scenery");
        for(const auto* box:{&close,&distant,&deep,&behind,&tall}) leftOut[level]+=tiny(*box,limit);
        expect(!tiny(behind,limit) && !tiny(tall,limit),"A box behind the eye or a pole is not small");
    }
    // Light leaves out only the distant one, Medium also the close one, Strong also the deep one.
    expect(!DynamicLevel::of(0).leastKept && !leftOut[0] && leftOut[1]==1 && leftOut[2]==2 && leftOut[3]==3,
           "Kept scenery left out at the wrong size");
    const float diagonal=2*std::asin(.5f*std::sqrt(widthInEye(sides,close,-1,1,-1,1)));
    expect(std::abs(diagonal-.0141421f)<.00002f && widthInEye(sides,behind,-1,1,-1,1)<0 &&
           tiny(close,.0072f) && !tiny(close,.007f) && tiny(distant,.0036f) && !tiny(distant,.0035f) &&
           !tiny(deep,.014f) && tiny(deep,.0145f),"Size of a box from the eye");
    // The same object at the side of a wide eye: larger on the flat picture
    // (1/cos2), smaller as an angle (it is farther away). Never larger.
    Box aside=close;
    aside.low[0]+=1.5f;aside.high[0]+=1.5f;
    const float atSide=widthInEye(sides,aside,-1,1,-1,1);
    expect(atSide>0 && atSide<widthInEye(sides,close,-1,1,-1,1) && tiny(aside,.0072f),"An object grew towards the side of the eye");
    // The limit is a part of the eye's own field of view: in a narrow eye
    // the same picture stands for half the angle, and half the angle is left out.
    expect(tiny(close,.0145f,-.5f,.5f,-.5f,.5f) && !tiny(close,.007f,-.5f,.5f,-.5f,.5f) && !tiny(close,1,1,-1,-1,1),
           "The limit does not follow the eye's field of view");
    sides.ready=false;
    expect(!tiny(close,1),"Size without an eye");
    Settings pair;
    pair.adaptiveWorld=true;pair.dynamicLevel=2;pair.smoothEdges=true;
    const auto first=PairQuality::from(pair.level(),pair.smoothEdges);
    expect(first.smallest==.008f && first.smooth,"The limit of the level");
    pair.dynamicLevel=3;
    switches::levelSmall.set("level-small",false);
    const auto next=PairQuality::from(pair.level(),pair.smoothEdges);
    expect(first.smallest==.008f && first.smooth && !next.smallest && !next.smooth,
           "Pair changed behind the first eye or failed to update for the next pair");
    switches::levelSmall.set("level-small",true);
    expect(PairQuality::from(pair.level(),true).smallest==.016f,"Strong culling was not restored");
    pair.adaptiveWorld=false;
    expect(!PairQuality::from(pair.level(),false).smooth && !PairQuality::from(pair.level(),true).smallest,
           "Manual edge or culling controls were ignored");
    // Edge smoothing ends at Strong only.
    expect(DynamicLevel::of(0).smoothEdges && DynamicLevel::of(1).smoothEdges && DynamicLevel::of(2).smoothEdges &&
           !DynamicLevel::of(3).smoothEdges,"Edge smoothing at the wrong level");
}
int main() try {
    extensionList();
    persistence();
    keyedSettings();
    pressure();spikes();stageCosts();blendedLoad();severeLoad();lensMask();lensForms();levels();
    ImGui::CreateContext();
    auto& io=ImGui::GetIO();
    io.IniFilename=io.LogFilename=nullptr;
    io.DisplaySize={800,600};
    io.KeyMap[ImGuiKey_Enter]=13;
    unsigned char* pixels{}; int w{},h{};
    io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);
    Menu menu;menu.sliders();
    ImGui::DestroyContext();
    std::puts("PASS: 31 actual slider ticks, single apply, custom square, validation, undo, offline entry, v3 and runtime limits.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Eye resolution: %s\n",e.what());
    return 1;
}
