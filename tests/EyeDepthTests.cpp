// Simulated private depth planes on WARP. Neither an installed XR runtime
// nor an active game device is involved.
#include "EyeDepth.h"
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace {
using namespace vr;
using Microsoft::WRL::ComPtr;
constexpr UINT W=250,H=101;
void expect(bool ok,const char* message) {
    if(!ok) throw std::runtime_error(message);
}
struct Fixture {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    EyeDepthPair pair;
    Fixture() {
        expect(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
               D3D11_SDK_VERSION,&device,nullptr,&ctx)),"Depth WARP device");
    }
    void capture(unsigned index,const Eye& eye,const std::vector<float>& pixels,UINT w=W,UINT h=H) {
        expect(pixels.size()==size_t(w)*h,"Input depth shape");
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;
        d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R32_TYPELESS;
        d.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{pixels.data(),w*4,0};
        ComPtr<ID3D11Texture2D> texture;
        expect(SUCCEEDED(device->CreateTexture2D(&d,&data,&texture)),"Depth input texture");
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format=DXGI_FORMAT_R32_FLOAT;
        view.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipLevels=1;
        ComPtr<ID3D11ShaderResourceView> depth;
        expect(SUCCEEDED(device->CreateShaderResourceView(texture.Get(),&view,&depth)),"Depth input view");
        expect(pair.capture(device.Get(),ctx.Get(),depth.Get(),index,eye),"Depth capture");
    }
};
unsigned value(const std::string& report,const char* tag) {
    const auto start=report.find(tag,report.find(" bins "));
    expect(start!=std::string::npos,"Missing depth metric");
    return unsigned(std::stoul(report.substr(start+std::strlen(tag))));
}
void front(Fixture& f) {
    Eye l,r;
    l.position[0]=-.032f;r.position[0]=.032f;
    const std::vector<float> one(W*H,.08f);
    f.capture(0,l,one);
    expect(f.pair.describe().find("incomplete")!=std::string::npos,"One eye looked complete");
    f.capture(1,r,one);
    auto result=f.pair.describe();
    std::puts(result.c_str());
    for(const char* eye:{"L->R","R->L"}) {
        const auto row=result.substr(result.find(eye));
        expect(value(row," | shared ")==(W-8)*H && value(row," | matched ")==(W-8)*H &&
               row.find("predicted L-R px on matches 8.000")!=std::string::npos,
               "1 m plane, 64 mm IPD and 125 px focal length must give 8 px");
    }
    f.capture(1,r,std::vector<float>(W*H,.08f/4));
    result=f.pair.describe();
    expect(value(result," | covered ")==(W-8)*H && !value(result," | matched ") &&
           !value(result.substr(result.find("R->L"))," | matched "),"Wrong depth accepted in either eye");

    // Different lens centers cancel the physical shift in screen coordinates.
    // Reported parallax should still be the same eight physical pixels.
    l.left+=.032f;l.right+=.032f;
    r.left-=.032f;r.right-=.032f;
    f.capture(0,l,one);
    f.capture(1,r,one);
    result=f.pair.describe();
    expect(value(result," | shared ")==W*H && value(result," | matched ")==W*H &&
           result.find("predicted L-R px on matches 8.000")!=std::string::npos,
           "Asymmetric eye bounds contaminated physical disparity");
}
void rotated(Fixture& f) {
    // The same z=-1 plane, observed from a second eye yawed +0.25 radians.
    // Its axial distance varies horizontally. A direct comparison at the
    // original pixel coordinates would fail over most of this plane.
    Eye l,r;
    l.position[0]=-.032f;r.position[0]=.032f;
    constexpr float yaw=.25f;
    r.orientation[1]=std::sin(.5f*yaw);
    r.orientation[3]=std::cos(.5f*yaw);
    std::vector<float> plane(W*H);
    for(UINT x=0;x<W;++x) for(UINT y=0;y<H;++y) {
        const float slope=-1+2*(x+.5f)/W;
        plane[y*W+x]=.08f*(std::cos(yaw)+slope*std::sin(yaw));
    }
    f.capture(0,l,std::vector<float>(W*H,.08f));
    f.capture(1,r,plane);
    const auto result=f.pair.describe();
    std::puts(result.c_str());
    for(const char* eye:{"L->R","R->L"}) {
        const auto row=result.substr(result.find(eye));
        const auto overlap=value(row," | shared ");
        expect(overlap>W*H/2 && overlap<W*H && overlap==value(row," | matched "),
               "Relative eye rotation or projection inconsistent");
    }
}
void ranges(Fixture& f) {
    const std::vector<float> bins{0,-1,2,std::numeric_limits<float>::quiet_NaN(),
        1,.08f/1.5f,.08f/2,.08f/12,.08f/200,.08f/300};
    f.capture(0,{},bins,UINT(bins.size()),1);
    f.capture(1,{},bins,UINT(bins.size()),1);
    auto result=f.pair.describe();
    expect(result.find("L->R bins 4 2 1 1 1 1")!=std::string::npos && value(result," | matched ")==6,
           "Invalid, near-plane or distant depth bins");
    expect(!f.pair.capture(f.device.Get(),f.ctx.Get(),nullptr,0,{}) &&
           f.pair.describe().find("incomplete")!=std::string::npos,"Missing input retained stale eye");
}
} // namespace

int main() try {
    Fixture f;
    front(f);rotated(f);ranges(f);
    expect(f.device->GetDeviceRemovedReason()==S_OK,"Depth test lost WARP device");
    std::puts("PASS: eye-depth agreement, bad plane rejection, asymmetric lenses, distinct rotations and bins.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Eye depth test failed. %s\n",e.what());
    return 1;
}
