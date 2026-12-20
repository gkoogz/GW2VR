#include "Scene.h"
#include "Project.h"
#include "ReferenceFrame.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;
using Pixels = std::vector<uint32_t>;
constexpr unsigned w = 960, h = 640;

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

void save(const char* filename, const Pixels& pixels) {
    BITMAPFILEHEADER hdr{};
    hdr.bfType = 0x4d42;
    hdr.bfOffBits = sizeof(BITMAPFILEHEADER)+sizeof(BITMAPINFOHEADER);
    hdr.bfSize = hdr.bfOffBits+w*h*4;
    BITMAPINFOHEADER info{};
    info.biSize = sizeof(info);
    info.biWidth = w;
    info.biHeight = -int(h);
    info.biPlanes = 1;
    info.biBitCount = 32;
    std::ofstream stream(filename,std::ios::binary);
    stream.write(reinterpret_cast<const char*>(&hdr),sizeof(hdr));
    stream.write(reinterpret_cast<const char*>(&info),sizeof(info));
    stream.write(reinterpret_cast<const char*>(pixels.data()),w*h*4);
    check(stream.good(), "Write scene preview BMP");
}

struct Test {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Texture2D> color, staging;
    ComPtr<ID3D11RenderTargetView> target;
    vr::Scene scene;
    vr::Project project;
    vr::ReferenceFrame reference;
    Test() {
        check(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
              D3D11_SDK_VERSION,&device,nullptr,&ctx)), "Create WARP device");
        scene.init(device.Get());
        project.init(device.Get());
        reference.init(device.Get(),ctx.Get());
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;
        d.Height=h;
        d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        d.BindFlags=D3D11_BIND_RENDER_TARGET;
        check(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&color)), "Create color buffer");
        check(SUCCEEDED(device->CreateRenderTargetView(color.Get(),nullptr,&target)), "Create target");
        d.Usage=D3D11_USAGE_STAGING;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        d.BindFlags=0;
        check(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&staging)), "Create staging buffer");
    }

    Pixels render(vr::Eye eye, const char* path = nullptr, bool reconstructed = false) {
        if (reconstructed) {
            eye.position[1]-=1.8f;
            project.draw(ctx.Get(),target.Get(),w,h,eye,reference.sample(),false,false);
        } else scene.draw(ctx.Get(),target.Get(),w,h,eye);
        ComPtr<ID3D11RenderTargetView> bound;
        ctx->OMGetRenderTargets(1,&bound,nullptr);
        check(!bound,"XR target left bound");
        ctx->CopyResource(staging.Get(),color.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m)), "Read scene");
        Pixels out(w*h);
        for (unsigned i=0;i<h;++i)
            std::memcpy(out.data()+i*w,static_cast<char*>(m.pData)+i*m.RowPitch,w*4);
        ctx->Unmap(staging.Get(),0);
        for (auto c : out) check(c>>24==255,"Incomplete scene coverage");
        if (path) save(path,out);
        return out;
    }
};

// Measure the actual silhouette of the traveler's red hood on the GPU.
// A simple image inequality would also pass if the eyes were reversed.
float hood(const Pixels& pixels) {
    int count = 0, sum = 0;
    for (int x = 380; x < 580; ++x) {
        auto pixel = pixels[(h/2+60)*w+x];
        const int r=(pixel>>16)&255, g=(pixel>>8)&255, b=pixel&255;
        if (r>90 && r>2*g && r>2*b) {
            ++count;
            sum+=x;
        }
    }
    check(count>52 && count<80,"Could not identify the traveler's hood");
    return float(sum)/count;
}

void run(bool preview) {
    Test t;
    vr::Eye eye;
    eye.position[1]=1.8f;
    eye.down=-float(h)/w;
    eye.up=-eye.down;
    auto center=t.render(eye,preview?"forward.bmp":nullptr);
    eye.position[0]=-.032f;
    auto left=t.render(eye,preview?"eye-left.bmp":nullptr);
    auto fromLeft=t.render(eye,preview?"projected-left.bmp":nullptr,true);
    eye.position[0]=.032f;
    auto right=t.render(eye,preview?"eye-right.bmp":nullptr);
    auto fromRight=t.render(eye,preview?"projected-right.bmp":nullptr,true);
    // 64 mm separation, 3 m depth, 90 degree horizontal field of view.
    float expected=.064f*(w/2)/3;
    check(std::abs(hood(left)-hood(right)-expected)<1.f,"Incorrect stereo parallax");
    float nativeShift=hood(left)-hood(right);
    float reconstructedShift=hood(fromLeft)-hood(fromRight);
    std::printf("Hood disparity at 3 m: %.2f px native, %.2f px from depth (expected %.2f px)\n",
                nativeShift,reconstructedShift,expected);
    check(std::abs(reconstructedShift-expected)<1.5f,"Depth reprojection disagrees with geometry");
    eye.position[0]=0;
    auto turn = eye;
    constexpr float halfYaw=0.2617994f; // thirty degrees right
    turn.orientation[1]=-std::sin(halfYaw);
    turn.orientation[3]=std::cos(halfYaw);
    auto native=t.render(turn,preview?"turn-geometry.bmp":nullptr);
    auto limited=t.render(turn,preview?"turn-reprojected.bmp":nullptr,true);
    unsigned uncovered=0;
    for (unsigned i=0;i<w*h;++i)
        if ((limited[i]&255u)<25 && ((limited[i]>>8)&255u)<25 && ((limited[i]>>16)&255u)<25) ++uncovered;
    auto coverage=vr::rotationCoverage(turn,t.reference.sample().info.lens);
    std::printf("Thirty degree turn: %.1f%% estimated coverage, %.1f%% non-dark pixels\n",
                coverage*100,100.f*(1-float(uncovered)/(w*h)));
    check(native!=limited && uncovered>w*h/5 && uncovered<w*h/2,"Missing-angle mask");
    vr::Eye asymmetric = eye;
    asymmetric.left+=.08f;
    asymmetric.right+=.08f;
    check(std::abs(hood(center)-hood(t.render(asymmetric))-.08f*w/2)<1.f,
          "Asymmetric FOV lost the camera offset");
    eye.orientation[1]=1;
    eye.orientation[3]=0;
    auto behind=t.render(eye,preview?"behind.bmp":nullptr);
    check(center!=behind,"Missing head rotation");
    eye.orientation[3]=std::sqrt(.5f);
    eye.orientation[1]=eye.orientation[3];
    auto west=t.render(eye,preview?"west.bmp":nullptr);
    eye.orientation[1]=-eye.orientation[1];
    auto east=t.render(eye,preview?"east.bmp":nullptr);
    check(west!=east && east!=center,"Missing side views");
    eye.orientation[1]=0;
    eye.orientation[0]=-eye.orientation[3];
    auto floor=t.render(eye,preview?"floor.bmp":nullptr);
    eye.orientation[0]=eye.orientation[3];
    auto sky=t.render(eye,preview?"sky.bmp":nullptr);
    check(floor!=sky && sky!=center,"Missing vertical views");
    eye.orientation[0]=0;
    eye.orientation[3]=1;
    check(t.render(eye)==center,"Drift after recenter");
}
} // namespace

int main(int argc, char** argv) {
    try {
        run(argc>1 && std::strcmp(argv[1],"--preview")==0);
        std::puts("D3D11 WARP courtyard views and parallax passed.");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"Scene test failed. %s\n",e.what());
        return 1;
    }
}

