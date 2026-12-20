// A hidden desktop swapchain and the Windows software renderer, with no Nexus or GW2 process.
#include "Survey.h"
#include "good_render.h"
#include <d3d11_1.h>
#include <wrl/client.h>
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace {
using Microsoft::WRL::ComPtr;

void expect(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}
bool contains(const vr::Survey& survey, const char* text) {
    return survey.report().find(text) != std::string::npos;
}

struct Window {
    HWND hwnd = CreateWindowExW(0, L"STATIC", L"Survey test", WS_POPUP, 0, 0, 640, 360,
                                nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ~Window() { if (hwnd) DestroyWindow(hwnd); }
};

void run() {
    vr::Survey survey;
    good_render::Moment m{};
    survey.observe(m);
    survey.finish(nullptr);
    expect(!survey.armed() && survey.report().empty(), "idle survey");
    survey.arm();
    for (int i = 0; i < 119; ++i) survey.finish(nullptr);
    expect(survey.armed(), "early timeout");
    survey.finish(nullptr);
    expect(!survey.armed() && contains(survey, "No Good Render") &&
           contains(survey, "Swapchain unavailable"), "timeout handling");

    good_render::Camera camera{};
    camera.position[0] = 1234567.f;
    camera.fov = std::numeric_limits<float>::quiet_NaN();
    m.camera = &camera;
    survey.arm();
    survey.observe(m);
    survey.finish(nullptr);
    expect(!survey.armed() && contains(survey, "context unavailable") &&
           contains(survey, "Camera unavailable") && contains(survey, "Z=-"), "missing data");

    Window window;
    expect(window.hwnd != nullptr, "hidden window");
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferDesc.Width = 640;
    sd.BufferDesc.Height = 360;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = sd.BufferCount = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = window.hwnd;
    sd.Windowed = TRUE;
    ComPtr<IDXGISwapChain> swap;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    expect(SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &sd, &swap, &device,
        nullptr, &ctx)), "WARP swapchain");
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = 640; desc.Height = 360;
    desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.MipLevels = 2;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> world, depth;
    expect(SUCCEEDED(device->CreateTexture2D(&desc, nullptr, &world)), "color target");
    D3D11_RENDER_TARGET_VIEW_DESC rtv{};
    rtv.Format = desc.Format;
    rtv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    rtv.Texture2D.MipSlice = 1;
    ComPtr<ID3D11RenderTargetView> target;
    expect(SUCCEEDED(device->CreateRenderTargetView(world.Get(), &rtv, &target)), "RTV");
    desc.Width = 320; desc.Height = 180; desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R32_FLOAT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    expect(SUCCEEDED(device->CreateTexture2D(&desc, nullptr, &depth)), "depth texture");
    ComPtr<ID3D11ShaderResourceView> srv;
    expect(SUCCEEDED(device->CreateShaderResourceView(depth.Get(), nullptr, &srv)), "depth view");
    ctx->OMSetRenderTargets(1, target.GetAddressOf(), nullptr);
    ComPtr<ID3D11Buffer> cb[4];
    constexpr UINT sizes[] = {208, 16464, 1024, 48};
    for (unsigned i = 0; i < 4; ++i) {
        D3D11_BUFFER_DESC bd{};
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.ByteWidth = sizes[i];
        expect(SUCCEEDED(device->CreateBuffer(&bd, nullptr, &cb[i])), "constant buffer");
    }
    ID3D11Buffer* slots[] = {cb[0].Get(), nullptr, cb[1].Get(), cb[2].Get()};
    ctx->VSSetConstantBuffers(0, 4, slots);
    ctx->PSSetConstantBuffers(0, 1, cb[3].GetAddressOf());

    camera.fov = 75.f * 3.14159265f / 180.f;
    camera.aspect = 16.f / 9.f;
    m.context = ctx.Get();
    m.z_far = 5000.f;
    m.width = 320;
    m.height = 180;
    survey.arm();
    survey.finish(swap.Get()); // The post callback in the same frame as the button press.
    expect(survey.armed(), "empty initial post");
    m.moment = good_render::MOMENT_AFTER_OPAQUE;
    survey.observe(m);
    m.linear_depth = srv.Get();
    m.moment = good_render::MOMENT_WORLD_FINISHED;
    survey.observe(m);
    survey.finish(swap.Get());
    std::puts(survey.report().c_str());
    expect(!survey.armed() && contains(survey, "1. After opaque") && contains(survey, "2. World finished") &&
           !contains(survey, "No Good Render"), "ordered frame");
    expect(contains(survey, "75.00 deg V, 107.51 deg H") && contains(survey, "aspect 1.7778") &&
           contains(survey, "far=5000.0 m") && !contains(survey, "1234567"), "lens only");
    expect(contains(survey, "RT0=320x180 BGRA8") && contains(survey, "Z=320x180 R32F") &&
           contains(survey, "Swapchain 640x360 RGBA8"), "target, depth and swapchain descriptors");
    expect(contains(survey, "VS b0..3=208,-,16464,1024") && contains(survey, "PS b0=48"), "buffer sizes");
    const auto first = survey.report();
    survey.observe(m);
    survey.finish(nullptr);
    expect(survey.report() == first, "one-shot report changed");

    ComPtr<ID3D11RenderTargetView> bound;
    ctx->OMGetRenderTargets(1, &bound, nullptr);
    expect(bound.Get() == target.Get(), "render target changed");
    for (UINT i = 0; i < 4; ++i) {
        ComPtr<ID3D11Buffer> actual;
        ctx->VSGetConstantBuffers(i, 1, &actual);
        expect(actual.Get() == slots[i], "vertex state changed");
    }
    ComPtr<ID3D11Buffer> pixel;
    ctx->PSGetConstantBuffers(0, 1, &pixel);
    expect(pixel.Get() == cb[3].Get(), "pixel state changed");

    ComPtr<ID3D11DeviceContext1> ctx1;
    D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
    if (SUCCEEDED(ctx.As(&ctx1)) && SUCCEEDED(device->CheckFeatureSupport(
        D3D11_FEATURE_D3D11_OPTIONS, &options, sizeof(options))) && options.ConstantBufferOffsetting) {
        const UINT start = 16, count = 16;
        ctx1->VSSetConstantBuffers1(3, 1, cb[2].GetAddressOf(), &start, &count);
        survey.arm();
        survey.observe(m);
        survey.finish(swap.Get());
        expect(contains(survey, "1024[256+256]"), "D3D11.1 constant range");
    }

    // A retained backbuffer or view would prevent the resize.
    ComPtr<ID3D11Texture2D> back;
    ComPtr<ID3D11RenderTargetView> backRtv;
    expect(SUCCEEDED(swap->GetBuffer(0, IID_PPV_ARGS(&back))) &&
           SUCCEEDED(device->CreateRenderTargetView(back.Get(), nullptr, &backRtv)), "backbuffer RTV");
    ctx->OMSetRenderTargets(1, backRtv.GetAddressOf(), nullptr);
    survey.arm();
    m.moment = good_render::MOMENT_UI_FINISHED;
    survey.observe(m);
    survey.finish(swap.Get());
    expect(contains(survey, "1. UI finished") && !contains(survey, "After opaque"), "reset");
    ctx->ClearState();
    backRtv.Reset();
    back.Reset();
    expect(SUCCEEDED(swap->ResizeBuffers(0, 800, 450, DXGI_FORMAT_UNKNOWN, 0)), "backbuffer retained");
}
} // namespace

int main() {
    try {
        run();
        std::puts("PASS: metadata, order, state preservation, resize, timeout and rearm.");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what());
        return 1;
    }
}
