#include "ReferenceFrame.h"
#include "Scene.h"
#include "good_render.h"
#include <cmath>

namespace vr {
namespace {
constexpr float vertical = 1.2f, farPlane = 400.f;
constexpr unsigned width = 1920, height = 1080;
constexpr float aspect = float(width) / height;
}

void ReferenceFrame::init(ID3D11Device* device, ID3D11DeviceContext* ctx) {
    sample_ = {};
    D3D11_TEXTURE2D_DESC d{};
    d.Width = width;
    d.Height = height;
    d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    d.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS;
    check(device->CreateTexture2D(&d, nullptr, color_.ReleaseAndGetAddressOf()), "Reference color");
    D3D11_RENDER_TARGET_VIEW_DESC rt{};
    rt.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    rt.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    check(device->CreateRenderTargetView(color_.Get(), &rt, world_.ReleaseAndGetAddressOf()), "Reference target");
    D3D11_SHADER_RESOURCE_VIEW_DESC view{};
    view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    view.Texture2D.MipLevels = 1;
    view.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    check(device->CreateShaderResourceView(color_.Get(), &view, &sample_.world), "Reference source");
    sample_.color = sample_.world;
    d.Format = DXGI_FORMAT_R32_FLOAT;
    ComPtr<ID3D11Texture2D> z;
    check(device->CreateTexture2D(&d, nullptr, &z), "Reference depth");
    check(device->CreateRenderTargetView(z.Get(), nullptr, depth_.ReleaseAndGetAddressOf()), "Reference depth target");
    check(device->CreateShaderResourceView(z.Get(), nullptr, &sample_.depth), "Reference depth source");
    auto& info = sample_.info;
    info.width = width;
    info.height = height;
    info.lens = Lens::perspective(vertical, aspect);
    info.zFar = farPlane;
    info.camera.fov = vertical;
    info.camera.aspect = aspect;
    info.camera.position[1] = 1.8f;
    Scene scene;
    scene.init(device);
    capture(ctx, scene, 0);
    ctx->ClearState(); // private preview device
}

void ReferenceFrame::capture(ID3D11DeviceContext* ctx, Scene& scene, float heading, float pitch) {
    auto& info = sample_.info;
    ++info.sequence;
    // Pitch about the camera right axis. Rebuild both LH axes on each
    // capture so returning to a horizontal view also clears the tilt.
    const float sh=std::sin(heading), ch=std::cos(heading);
    const float sp=std::sin(pitch), cp=std::cos(pitch);
    info.camera.front[0] = sh*cp;
    info.camera.front[1] = sp;
    info.camera.front[2] = ch*cp;
    info.camera.up[0] = -sh*sp;
    info.camera.up[1] = cp;
    info.camera.up[2] = -ch*sp;
    // Scene uses XR -Z forward. Apply local pitch then world yaw.
    const float s=std::sin(heading*.5f), c=std::cos(heading*.5f);
    const float u=std::sin(pitch*.5f), v=std::cos(pitch*.5f);
    Eye eye;
    eye.orientation[0] = c*u;
    eye.orientation[1] = -s*v;
    eye.orientation[2] = s*u;
    eye.orientation[3] = c*v;
    eye.position[1] = info.camera.position[1];
    eye.right = info.lens.tanX; eye.left = -eye.right;
    eye.up = info.lens.tanY; eye.down = -eye.up;
    scene.draw(ctx, world_.Get(), width, height, eye, depth_.Get());
}

bool ReferenceFrame::submit(ID3D11DeviceContext* ctx, Bridge& bridge) {
    good_render::Moment moment{};
    moment.moment = good_render::MOMENT_WORLD_FINISHED;
    moment.context = ctx;
    moment.camera = &sample_.info.camera;
    moment.linear_depth = sample_.depth.Get();
    moment.width = width; moment.height = height;
    moment.z_far = farPlane;
    ctx->OMSetRenderTargets(1, world_.GetAddressOf(), nullptr);
    bridge.onWorld(moment);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    return bridge.publish(color_.Get(), -1, -1);
}
} // namespace vr
