// Offline end-to-end comparison. Only Scene draws geometry. The other two
// paths consume the same synthetic world and axial depth as the XR worker.
#include "Heading.h"
#include "Project.h"
#include "ReferenceFrame.h"
#include "Scene.h"
#include "Surround.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
using namespace vr;
constexpr float rad=.01745329252f;
struct Pixel {
    uint8_t r,g,b,a;
    bool operator==(const Pixel& b2) const { return r==b2.r && g==b2.g && b==b2.b && a==b2.a; }
};
using Image=std::vector<Pixel>;

void expect(bool condition,const char* message) {
    if(!condition) throw std::runtime_error(message);
}

Eye turn(float degrees,float eyeOffset) {
    // A pure rightward turn. Both eye centres rotate around one fixed
    // observer, independent of the character or camera zoom distance.
    const float yaw=degrees*rad;
    Eye eye;
    eye.orientation[1]=-std::sin(.5f*yaw);
    eye.orientation[3]= std::cos(.5f*yaw);
    eye.position[0]=eyeOffset*std::cos(yaw);
    eye.position[2]=eyeOffset*std::sin(yaw);
    return eye;
}

struct Lab {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Texture2D> output,readback;
    ComPtr<ID3D11RenderTargetView> target;
    Scene scene;
    ReferenceFrame source;
    Heading heading;
    Project project;
    Surround history;
    const UINT width,height;
    const float tanX;

    Lab(UINT w,UINT h,float horizontal)
        :width(w),height(h),tanX(std::tan(.5f*horizontal*rad)) {
        check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_SINGLETHREADED,
            nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&ctx),"Turn test WARP");
        scene.init(device.Get());
        source.init(device.Get(),ctx.Get());
        project.init(device.Get());
        history.init(device.Get());
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=width; desc.Height=height;
        desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        desc.BindFlags=D3D11_BIND_RENDER_TARGET;
        check(device->CreateTexture2D(&desc,nullptr,&output),"Turn target");
        check(device->CreateRenderTargetView(output.Get(),nullptr,&target),"Turn RTV");
        desc.BindFlags=0;
        desc.Usage=D3D11_USAGE_STAGING;
        desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(device->CreateTexture2D(&desc,nullptr,&readback),"Turn staging");
    }
    Eye pose(float degrees,float side) const {
        auto eye=turn(degrees,side);
        eye.right=tanX; eye.left=-eye.right;
        eye.up=tanX*height/width; eye.down=-eye.up;
        return eye;
    }
    Image read() {
        Image result(width*height);
        ctx->CopyResource(readback.Get(),output.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        check(ctx->Map(readback.Get(),0,D3D11_MAP_READ,0,&map),"Turn readback");
        for(UINT y=0;y<height;++y)
            std::memcpy(&result[y*width],static_cast<const BYTE*>(map.pData)+y*map.RowPitch,
                        width*sizeof(Pixel));
        ctx->Unmap(readback.Get(),0);
        return result;
    }
    Image fresh(Eye eye) {
        eye.position[1]+=1.8f;
        scene.draw(ctx.Get(),target.Get(),width,height,eye);
        return read();
    }
    Image projectView(Eye eye,uint64_t now,bool useHistory) {
        const auto& sample=source.sample();
        expect(heading.align(sample.info.camera,eye),"Heading rejected a valid source");
        const bool filled=useHistory && history.draw(ctx.Get(),target.Get(),width,height,eye,sample,now);
        project.draw(ctx.Get(),target.Get(),width,height,eye,sample,false,false,filled);
        return read();
    }
    void observe(int cameraDegrees,uint64_t now,int pitchDegrees=0) {
        const float yaw=float(cameraDegrees)*rad,pitch=float(pitchDegrees)*rad;
        if(now) source.capture(ctx.Get(),scene,yaw,pitch);
        const auto& sample=source.sample();
        history.remember(ctx.Get(),sample,now);
        // Check the fixed forward gaze in the current camera's view while
        // panning the source independently. The centre must not orbit.
        Eye gaze=pose(0,0);
        expect(heading.align(sample.info.camera,gaze),"Heading acquisition failed");
        const auto* q=gaze.orientation;
        const float x=-2*(q[0]*q[2]+q[1]*q[3]);
        const float y=-2*(q[1]*q[2]-q[0]*q[3]);
        const float d=1-2*(q[0]*q[0]+q[1]*q[1]);
        expect(std::abs(x+std::sin(yaw))<.0001f &&
               std::abs(y+std::cos(yaw)*std::sin(pitch))<.0001f &&
               std::abs(d-std::cos(yaw)*std::cos(pitch))<.0001f &&
               gaze.position[0]==0 && gaze.position[1]==0 && gaze.position[2]==0,
               "Observer followed the source turn or moved off centre");
    }
};

int distance(Pixel a,Pixel b) {
    return std::abs(a.r-b.r)+std::abs(a.g-b.g)+std::abs(a.b-b.b);
}
struct Score {
    double current{},combined{},singleError{},historyError{},filledError{},restored{};
    double top{},bottom{};
    void add(const Image& native,const Image& single,const Image& history,Pixel blank) {
        for(size_t i=0;i<native.size();++i) {
            // Allow one code value per channel for clear vs shader rounding.
            const bool a=distance(single[i],blank)>3;
            const bool b=distance(history[i],blank)>3;
            current+=a;
            combined+=b;
            if(i<native.size()/2) top+=b;
            else bottom+=b;
            singleError+=distance(native[i],single[i]);
            historyError+=distance(native[i],history[i]);
            if(!a && b) {
                filledError+=distance(native[i],history[i]);
                ++restored;
            }
        }
    }
    void normalize(double n) {
        current=100*current/n;
        combined=100*combined/n;
        top=200*top/n;
        bottom=200*bottom/n;
        singleError/=3*n;
        historyError/=3*n;
        if(restored) filledError/=3*restored;
        restored=100*restored/n;
    }
};
Score compare(Lab& lab,int degrees,uint64_t now,Pixel blank) {
    Score score;
    for(float side:{-.032f,.032f}) {
        const auto eye=lab.pose(float(degrees),side);
        auto native=lab.fresh(eye);
        auto single=lab.projectView(eye,now,false);
        auto history=lab.projectView(eye,now,true);
        score.add(native,single,history,blank);
    }
    score.normalize(2.0*lab.width*lab.height);
    std::printf("%3d deg | live %5.1f%% | combined %5.1f%% | recovered %5.1f%% | "
                "MAE %5.1f -> %5.1f | recovered MAE %5.1f\n",
                degrees,score.current,score.combined,score.restored,
                score.singleError,score.historyError,score.filledError);
    return score;
}

void run(bool wide) {
    Lab lab(wide ? 320 : 384,wide ? 320 : 240,wide ? 100.f : 90.f);
    std::printf("\n%ux%u per eye | %.1f x %.1f degrees\n",lab.width,lab.height,
                2*std::atan(lab.tanX)/rad,2*std::atan(lab.tanX*lab.height/lab.width)/rad);
    lab.observe(0,0);
    auto blankFrame=lab.projectView(lab.pose(180,0),0,true);
    const Pixel blank=blankFrame.front();
    expect(blank.r<25 && blank.g<25 && blank.b<25 &&
           std::all_of(blankFrame.begin(),blankFrame.end(),[=](Pixel p){return distance(p,blank)==0;}),
           "Unseen rear direction was not empty");
    const auto initial=lab.projectView(lab.pose(0,0),0,false);
    if(wide) {
        std::puts("Rear unseen before any sweep");
        const auto unseen=compare(lab,180,0,blank);
        expect(unseen.combined<.1,"First rear look was already filled");
    }
    for(int i=1;i<=5;++i) {
        lab.observe(60*i,200*i);
        if(i==2) {
            std::puts("Unseen direction with only 0, 60 and 120 degrees captured");
            auto unseen=compare(lab,240,400,blank);
            expect(unseen.combined<.1,"Unseen scenery counted as covered");
        }
        if(i==3) {
            std::puts("Source camera facing away, headset holding its original heading");
            auto hold=compare(lab,0,600,blank);
            expect(hold.current<.1 && hold.restored>40 && hold.historyError<hold.singleError,
                   "Failed to preserve the original direction during the camera sweep");
        }
    }
    lab.observe(0,1200);
    expect(lab.history.count()==6,"Source did not return to the original heading");
    expect(lab.projectView(lab.pose(0,0),1200,false)==initial,"Return to centre changed the live view");
    std::puts("Source camera back at centre, headset turning right");
    Score first,rear;
    for(int degrees=0;degrees<=360;degrees+=45) {
        const auto score=compare(lab,degrees,1400+degrees*10,blank);
        if(!degrees) first=score;
        if(degrees==0 || degrees==360) {
            expect(score.current>(wide ? 50 : 95) && score.historyError<(wide ? 70 : 10),
                   "Forward view fidelity");
            expect(std::abs(score.historyError-first.historyError)<.1,"Full turn failed to return to centre");
        } else {
            expect(score.combined>score.current+10 && score.historyError<score.singleError,
                   "History did not improve off-axis coverage and error");
        }
        if(degrees==180) {
            rear=score;
            expect(score.current<.1 && score.combined>(wide ? 45 : 85) && score.filledError<35,
                   "Rear view was absent or materially unlike fresh geometry");
        }
    }
    if(wide) {
        // Add the two views separately, keeping the six horizontal headings.
        // Each comparison uses the same forward live source, age below fade.
        lab.observe(180,5200,40);
        lab.observe(0,5400);
        expect(lab.history.count()==7,"Upper view displaced a horizontal heading");
        std::puts("Extra rear view pitched up 40 degrees");
        const auto upper=compare(lab,180,5500,blank);
        lab.observe(180,5600,-40);
        lab.observe(0,5800);
        expect(lab.history.count()==8,"Lower view displaced a previous heading");
        expect(lab.projectView(lab.pose(0,0),5800,false)==initial,"Tilt leaked into the live camera");
        std::puts("Extra rear views pitched up and down 40 degrees");
        const auto both=compare(lab,180,5900,blank);
        std::printf("Upper/lower halves at 180 deg: %.1f/%.1f -> %.1f/%.1f -> %.1f/%.1f%%\n",
                    rear.top,rear.bottom,upper.top,upper.bottom,both.top,both.bottom);
        expect(upper.top>rear.top+25 && both.bottom>upper.bottom+25 &&
               both.combined>95 && both.filledError<20 &&
               upper.historyError<rear.historyError && both.historyError<upper.historyError,
               "Tilted views did not improve rear coverage and fidelity");
        for(int side:{90,270}) {
            const auto checkSide=compare(lab,side,6000,blank);
            expect(checkSide.combined>60,"Lost previous side view");
        }
    }
    lab.history.remember(lab.ctx.Get(),lab.source.sample(),19000);
    expect(!lab.history.count(),"Expired source views retained");
    std::puts("After expiry");
    auto expired=compare(lab,180,19000,blank);
    expect(expired.combined<.1 && expired.restored==0,"Expired rear view still visible");
}
} // namespace

int main() try {
    run(false);
    run(true);
    std::puts("PASS: WARP fixed observer, camera sweep, stereo 360 turn, return and expiry.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
