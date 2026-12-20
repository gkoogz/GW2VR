#include "Blit.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;
using Pixels = std::vector<uint32_t>;
constexpr UINT width = 800, height = 48;
constexpr uint32_t gray = 0xff707070, red = 0xff0000ff, green = 0xff00ff00;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Fixture {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    vr::Blit blit;

    Fixture() {
        check(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr,
              0, D3D11_SDK_VERSION, &device, nullptr, &ctx)), "WARP device creation");
        blit.init(device.Get());
    }

    ComPtr<ID3D11Texture2D> texture(DXGI_FORMAT format, UINT bind, const void* data = nullptr) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = width;
        desc.Height = height;
        desc.ArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
        desc.Format = format;
        desc.BindFlags = bind;
        if (!bind) {
            desc.Usage = D3D11_USAGE_STAGING;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        }
        D3D11_SUBRESOURCE_DATA initial{data, width * 4, 0};
        ComPtr<ID3D11Texture2D> t;
        check(SUCCEEDED(device->CreateTexture2D(&desc, data ? &initial : nullptr, &t)), "texture creation");
        return t;
    }

    ComPtr<ID3D11ShaderResourceView> input(const void* data, DXGI_FORMAT fmt = DXGI_FORMAT_R8G8B8A8_UNORM) {
        auto t = texture(fmt, D3D11_BIND_SHADER_RESOURCE, data);
        ComPtr<ID3D11ShaderResourceView> view;
        check(SUCCEEDED(device->CreateShaderResourceView(t.Get(), nullptr, &view)), "input view");
        return view;
    }

    Pixels render(const vr::BlitParams& p, ID3D11ShaderResourceView* color,
                  ID3D11ShaderResourceView* depth = nullptr, ID3D11ShaderResourceView* world = nullptr) {
        auto format = p.outputSrgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
        auto out = texture(format, D3D11_BIND_RENDER_TARGET);
        ComPtr<ID3D11RenderTargetView> rtv;
        check(SUCCEEDED(device->CreateRenderTargetView(out.Get(), nullptr, &rtv)), "output view");
        blit.draw(ctx.Get(), rtv.Get(), width, height, color, depth, world, p);

        ComPtr<ID3D11RenderTargetView> bound;
        ctx->OMGetRenderTargets(1, &bound, nullptr);
        check(!bound, "render target still bound");
        for (UINT i = 0; i < 3; ++i) {
            ComPtr<ID3D11ShaderResourceView> view;
            ctx->PSGetShaderResources(i, 1, &view);
            check(!view, "source still bound");
        }

        auto staging = texture(format, 0);
        ctx->CopyResource(staging.Get(), out.Get());
        Pixels pixels(width * height);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(SUCCEEDED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)), "output readback");
        for (UINT y = 0; y < height; ++y)
            std::memcpy(pixels.data() + y * width,
                        static_cast<const char*>(mapped.pData) + y * mapped.RowPitch, width * 4);
        ctx->Unmap(staging.Get(), 0);
        return pixels;
    }
};

void run() {
    Fixture f;
    Pixels scene(width * height, gray);
    std::vector<float> z(width * height);
    for (UINT y = 0; y < height; ++y) {
        const UINT row = y * width;
        scene[row + 130] = scene[row + 380] = scene[row + 670] = red;
        for (UINT x = 0; x < width; ++x)
            z[row + x] = (x < 300 ? 1.f : x < 500 ? 3.f : 18.f) / 100;
    }
    auto frame = scene;
    for (UINT y = 0; y < height; ++y) frame[y * width + 200] = green;
    auto world = f.input(scene.data());
    auto color = f.input(frame.data());
    auto depth = f.input(z.data(), DXGI_FORMAT_R32_FLOAT);
    auto render = [&](vr::BlitParams p) { return f.render(p, color.Get(), depth.Get(), world.Get()); };

    vr::BlitParams p{0, 1, 3, 100};
    check(render(p) == frame, "mono color mismatch");
    p.eye = -1;
    check(f.render(p, color.Get(), nullptr, world.Get()) == frame, "missing depth fallback");
    check(f.render(p, color.Get(), depth.Get()) == frame, "missing world fallback");
    auto left = render(p);
    p.eye = 1;
    auto right = render(p);
    check(left[136] == red && right[124] == red, "near disparity");
    check(left[380] == red && right[380] == red, "convergence plane");
    check(left[665] == red && right[675] == red, "far disparity");
    check(left[200] == green && right[200] == green, "HUD drift");
    check(left[206] == gray && right[194] == gray, "HUD ghost");
    p.strength = 0.5f;
    check(render(p)[127] == red, "strength scaling");
    p.strength = 2;
    check(render(p) == right, "maximum disparity");
    p.strength = 0;
    check(render(p) == frame, "zero strength");

    p.cursorX = 100.5f / width;
    p.cursorY = 20.5f / height;
    const UINT origin = 20 * width + 100;
    auto marker = render(p);
    check(marker[origin] == gray && marker[origin + 5] == 0xffffffff &&
          marker[origin + 7] == 0xff000000, "pointer hotspot, ring or outline");

    for (UINT i = 0; i < width * height; ++i)
        scene[i] = 0xff000000u | ((i % 256) * 0x010101u);
    p = {};
    p.outputSrgb = true;
    auto gamma = f.render(p, f.input(scene.data()).Get());
    for (UINT i = 0; i < width * height; ++i) {
        int diff = int(gamma[i] & 255) - int(scene[i] & 255);
        check(diff >= -1 && diff <= 1, "sRGB round trip");
    }
}
} // namespace

int main() {
    try {
        run();
        std::puts("D3D11 WARP blit, stereo, HUD, cursor and sRGB tests passed.");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Blit test failed: %s\n", e.what());
        return 1;
    }
}
