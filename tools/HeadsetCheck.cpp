#include "Session.h"
#include "ReferenceFrame.h"
#include "good_render.h"
#include <conio.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
using vr::ComPtr;
using namespace std::chrono_literals;
constexpr int W = 1600, H = 900;
constexpr float farPlane = 100.f;

// Draw the chart once. Each lens occupies a separate constant-depth region.
// The labels and alignment rings go into the final image only.
struct Chart {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11RenderTargetView> world;
    ComPtr<ID3D11ShaderResourceView> depth;
    ComPtr<ID3D11Texture2D> color;

    ComPtr<ID3D11Texture2D> texture(const void* data, DXGI_FORMAT format, UINT bind) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = W;
        d.Height = H;
        d.ArraySize = d.MipLevels = d.SampleDesc.Count = 1;
        d.Format = format;
        d.BindFlags = bind;
        D3D11_SUBRESOURCE_DATA pixels{data, W * 4, 0};
        ComPtr<ID3D11Texture2D> t;
        vr::check(device->CreateTexture2D(&d, &pixels, &t), "Create test chart");
        return t;
    }

    Chart() {
        vr::check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
            &device, nullptr, &ctx), "Create test GPU device");
        std::vector<float> z(W * H);
        std::vector<uint32_t> pixels(W * H);
        constexpr float meters[] = {2, 5, 25};
        constexpr int centers[] = {320, 800, 1280};
        constexpr int hues[][3] = {{247,163,81}, {82,224,193}, {127,162,252}};
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                const int i = x < 560 ? 0 : x < 1040 ? 1 : 2;
                const float u = float(x - centers[i]) / 115, v = float(y - 405) / 115;
                const float r = u*u + v*v;
                const int idx = W*y + x;
                z[idx] = meters[i] / farPlane;
                pixels[idx] = 0x0b1525;
                if (r <= 1) {
                    const float light = .62f + .23f*std::sqrt(1-r) - .16f*(u+v);
                    auto channel = [&](int k) { return unsigned(light * hues[i][k]); };
                    pixels[idx] = (channel(0) << 16) | (channel(1) << 8) | channel(2);
                }
            }
        }
        auto rgb = texture(pixels.data(), DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_RENDER_TARGET);
        auto linear = texture(z.data(), DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE);
        vr::check(device->CreateRenderTargetView(rgb.Get(), nullptr, &world), "Create world view");
        vr::check(device->CreateShaderResourceView(linear.Get(), nullptr, &depth), "Create depth view");

        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = W;
        info.bmiHeader.biHeight = -H;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        HDC dc = CreateCompatibleDC(nullptr);
        if (!dc) throw std::runtime_error("Could not create chart canvas");
        void* bits = nullptr;
        HBITMAP image = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!image) {
            DeleteDC(dc);
            throw std::runtime_error("Could not create chart image");
        }
        std::memcpy(bits, pixels.data(), pixels.size() * 4);
        SelectObject(dc, image);
        SetBkMode(dc, TRANSPARENT);
        SetTextAlign(dc, TA_CENTER | TA_TOP);
        auto label = [&](int x, int y, int size, COLORREF ink, const wchar_t* text) {
            auto font = CreateFontW(-size, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
            auto old = SelectObject(dc, font);
            SetTextColor(dc, ink);
            TextOutW(dc, x, y, text, int(wcslen(text)));
            SelectObject(dc, old);
            DeleteObject(font);
        };
        constexpr auto white = RGB(242,248,255), muted = RGB(169,191,215);
        label(800, 47, 27, RGB(82,224,193), L"GW2VR   /   HEADSET CHECK");
        label(800, 90, 53, white, L"Look through the center ring");
        auto pen = CreatePen(PS_SOLID, 3, RGB(111,143,173));
        SelectObject(dc, pen);
        SelectObject(dc, GetStockObject(NULL_BRUSH));
        const wchar_t* names[] = {L"Near   /   2 m", L"Focus   /   5 m", L"Far   /   25 m"};
        for (int i = 0; i < 3; ++i) {
            const int x = centers[i];
            Ellipse(dc, x-149, 256, x+150, 555);
            label(x, 582, 36, white, names[i]);
        }
        label(800, 675, 31, muted, L"In stereo the gold ball should come forward. The rings should stay fixed.");
        label(800, 785, 30, white, L"1   Courtyard        2   Single frame        Space   Depth        C   Recenter        Q   Exit");
        GdiFlush();
        std::memcpy(pixels.data(), bits, pixels.size() * 4);
        DeleteDC(dc);
        DeleteObject(pen);
        DeleteObject(image);
        color = texture(pixels.data(), DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_RENDER_TARGET);
    }

    bool submit(vr::Bridge& bridge) {
        good_render::Camera camera{};
        camera.fov = 1.2f;
        camera.aspect = float(W)/H;
        camera.front[2] = camera.up[1] = 1.f;
        good_render::Moment m{};
        m.moment = good_render::MOMENT_WORLD_FINISHED;
        m.width = W;
        m.height = H;
        m.z_far = farPlane;
        m.camera = &camera;
        m.context = ctx.Get();
        m.linear_depth = depth.Get();
        ctx->OMSetRenderTargets(1, world.GetAddressOf(), nullptr);
        bridge.onWorld(m);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        return bridge.publish(color.Get(), -1, -1);
    }
};

void run(bool smoke) {
    std::puts("GW2VR  |  Headset check\n");
    Chart chart;
    vr::ReferenceFrame reference;
    reference.init(chart.device.Get(),chart.ctx.Get());
    vr::Session session;
    vr::Settings settings;
    settings.staticSource = true;
    settings.demo = settings.immersive = true;
    if (smoke) {
        // Only this process sees the deliberately missing runtime.
        auto file = std::filesystem::absolute("missing-headsetcheck-runtime.json");
        if (std::filesystem::exists(file) || !SetEnvironmentVariableW(L"XR_RUNTIME_JSON", file.c_str()))
            throw std::runtime_error("Could not isolate smoke test");
        if (!chart.submit(session.bridge)) throw std::runtime_error("Chart submission failed");
    } else {
        std::puts("Keep this console focused for keyboard controls. Start seated.\n"
                  "  1   Courtyard    True stereo geometry. Turn, look up, or lean.\n"
                  "  2   Projection   Same view from one fixed frame. Compare with 1 while turned.\n"
                  "  3   Screen       Chart on a panel. Space toggles depth in this mode.\n"
                  "  C   Recenter     Q or Esc to quit.\n");
    }
    session.start(vr::adapterId(chart.device.Get()), settings);
    std::string previous;
    bool submitted = false;
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (session.active()) {
        const auto status = session.status();
        if (status.message != previous) {
            previous = status.message;
            std::puts(previous.c_str());
        }
        // The reference is published once. Session projects that same image
        // into fresh views on every XR frame, including between game updates.
        if (!submitted && session.capturing())
            submitted = settings.immersive ? reference.submit(chart.ctx.Get(), session.bridge)
                                           : chart.submit(session.bridge);
        if (smoke) {
            if (std::chrono::steady_clock::now() > deadline)
                throw std::runtime_error("Missing-runtime check timed out");
        } else if (_kbhit()) {
            const int key = _getch();
            if (key == 'q' || key == 'Q' || key == 27) break;
            if (key == 'c' || key == 'C') session.recenter();
            if (key >= '1' && key <= '3') {
                settings.demo = key == '1';
                settings.immersive = key != '3';
                session.configure(settings);
                submitted = false; // preserve pose to compare the same head turn
            }
            if (key == ' ' && !settings.immersive) {
                settings.stereo = !settings.stereo;
                session.configure(settings);
            }
        }
        std::this_thread::sleep_for(15ms);
    }
    session.requestStop();
    session.join();
    const auto last = session.status();
    if (smoke && last.error && last.message.find("No active OpenXR runtime") != std::string::npos) {
        std::puts("Chart submission and missing-runtime handling passed. No headset tested.");
        return;
    }
    if (last.error || smoke) throw std::runtime_error(last.message);
    std::printf("Submitted %llu display frames.\n", static_cast<unsigned long long>(last.presented));
}
} // namespace

int main(int argc, char** argv) {
    const bool smoke = argc == 2 && std::strcmp(argv[1], "--smoke") == 0;
    try {
        run(smoke);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "\nHeadset check failed. %s\n", e.what());
        if (!smoke) {
            std::puts("Press any key to close.");
            _getch();
        }
        return 1;
    }
}
