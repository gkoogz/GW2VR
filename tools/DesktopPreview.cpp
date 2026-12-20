// Explore the same calibration scene on a monitor. No OpenXR or game required.
#include "Scene.h"
#include "Project.h"
#include "ReferenceFrame.h"
#include "Surround.h"
#include <windowsx.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <stdexcept>

namespace {
using Microsoft::WRL::ComPtr;
constexpr wchar_t controls[] = L"Tab 3D / frame   R recent views   Drag look   WASD lean   Space center   Esc exit";
enum class Mode { World, Frame, Recent };
Mode mode = Mode::World;

struct Camera {
    float yaw = 0, pitch = 0, x = 0, z = 0;

    void lean(float right, float forward) {
        x += .05f * (right * std::cos(yaw) - forward * std::sin(yaw));
        z -= .05f * (right * std::sin(yaw) + forward * std::cos(yaw));
        const float scale = std::max(1.f, std::hypot(x, z) / .4f);
        x /= scale;
        z /= scale;
    }

    vr::Eye view(float aspect) const {
        const float sy = std::sin(yaw * .5f), cy = std::cos(yaw * .5f);
        const float sp = std::sin(pitch * .5f), cp = std::cos(pitch * .5f);
        constexpr float up = .63707026f; // tan(65 degrees / 2)
        return {{cy*sp, sy*cp, -sy*sp, cy*cp}, {x, 1.8f, z}, -up*aspect, up*aspect, -up, up};
    }
} camera;

LRESULT CALLBACK procedure(HWND window, UINT msg, WPARAM key, LPARAM data) {
    static POINT last{};
    switch (msg) {
    case WM_LBUTTONDOWN:
        last = {GET_X_LPARAM(data), GET_Y_LPARAM(data)};
        SetCapture(window);
        return 0;
    case WM_MOUSEMOVE:
        if (GetCapture() == window && (key & MK_LBUTTON)) {
            const POINT next{GET_X_LPARAM(data), GET_Y_LPARAM(data)};
            camera.yaw = std::remainder(camera.yaw - .005f * (next.x - last.x), 6.2831853f);
            camera.pitch = std::clamp(camera.pitch - .005f * (next.y - last.y), -1.56f, 1.56f);
            last = next;
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
    case WM_KILLFOCUS:
        if (GetCapture() == window) ReleaseCapture();
        return 0;
    case WM_KEYDOWN:
        switch (key) {
        case VK_ESCAPE: DestroyWindow(window); return 0;
        case VK_TAB:
            if (!(data & (1L << 30))) mode = mode==Mode::World ? Mode::Frame : Mode::World;
            break;
        case 'R':
            if (!(data & (1L << 30))) mode = mode==Mode::Recent ? Mode::Frame : Mode::Recent;
            break;
        case VK_SPACE: camera = {}; break;
        case 'W': camera.lean(0, 1); break;
        case 'S': camera.lean(0, -1); break;
        case 'A': camera.lean(-1, 0); break;
        case 'D': camera.lean(1, 0); break;
        default: return DefWindowProcW(window, msg, key, data);
        }
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_EXITSIZEMOVE:
        // The system can consume WM_PAINT in its modal resize loop.
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(window, msg, key, data);
}

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Preview {
    ComPtr<IDXGISwapChain> swap;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11RenderTargetView> target;
    vr::Scene scene;
    vr::Project project;
    vr::ReferenceFrame reference;
    vr::Surround history;
    bool initialized = false;
    ULONGLONG captured = 0;
    UINT width = 0, height = 0;
    int coverage = -2;

    explicit Preview(HWND window) {
        DXGI_SWAP_CHAIN_DESC desc{};
        desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 1;
        desc.OutputWindow = window;
        desc.Windowed = TRUE;
        for (auto driver : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
            if (SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr, driver, nullptr, 0, nullptr, 0,
                    D3D11_SDK_VERSION, &desc, &swap, &device, nullptr, &ctx))) break;
        }
        require(swap != nullptr, "Could not start Direct3D 11.");
        scene.init(device.Get());
        project.init(device.Get());
        reference.init(device.Get(), ctx.Get());
    }

    void caption(HWND window, int percent) {
        if (coverage == percent) return;
        coverage = percent;
        wchar_t text[192]{};
        if (percent == -3)
            swprintf_s(text, L"GW2 VR  |  Recent views (auto-refresh demo)  |  %ls", controls);
        else if (percent < 0)
            swprintf_s(text, L"GW2 VR  |  Full 3D courtyard  |  %ls", controls);
        else
            swprintf_s(text, L"GW2 VR  |  Single frame  |  %d%% view coverage  |  %ls", percent, controls);
        SetWindowTextW(window, text);
    }

    // Only R mode requests this synthetic sweep. Five other level headings
    // and two rear tilts supplement the restored forward view in Project.
    // The scene is static, so refresh on demand before the 10-second fade.
    void prime(ULONGLONG now) {
        if (!initialized) {
            history.init(device.Get());
            initialized = true;
        }
        if (history.count() && now-captured<9000) return;
        history.reset();
        constexpr float radians=3.14159265f/180.f;
        auto observe=[&](float heading,float pitch) {
            reference.capture(ctx.Get(),scene,heading*radians,pitch*radians);
            history.remember(ctx.Get(),reference.sample(),now);
        };
        for (int i=1;i<6;++i) observe(60.f*i,0);
        observe(180,40);
        observe(180,-40);
        reference.capture(ctx.Get(),scene,0);
        captured = now;
    }

    // Hidden smoke only. Read one pixel before Present discards the buffer.
    unsigned centerLight() {
        ComPtr<ID3D11Texture2D> back, stage;
        vr::check(swap->GetBuffer(0,IID_PPV_ARGS(&back)), "Preview readback");
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        d.Usage=D3D11_USAGE_STAGING;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        vr::check(device->CreateTexture2D(&d,nullptr,&stage), "Preview staging pixel");
        D3D11_BOX box{width/2,height/2,0,width/2+1,height/2+1,1};
        ctx->CopySubresourceRegion(stage.Get(),0,0,0,0,back.Get(),0,&box);
        D3D11_MAPPED_SUBRESOURCE m{};
        vr::check(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&m), "Preview sample");
        const auto* rgb=static_cast<const BYTE*>(m.pData);
        unsigned result=rgb[0]+rgb[1]+rgb[2];
        ctx->Unmap(stage.Get(),0);
        return result;
    }

    void draw(HWND window, unsigned* sampleLight=nullptr) {
        RECT rect{};
        GetClientRect(window, &rect);
        if (IsIconic(window) || rect.right <= 0 || rect.bottom <= 0) return;
        if (width != UINT(rect.right) || height != UINT(rect.bottom)) {
            width = rect.right;
            height = rect.bottom;
            target.Reset();
            require(SUCCEEDED(swap->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0)),
                    "Could not resize the courtyard window.");
            ComPtr<ID3D11Texture2D> back;
            require(SUCCEEDED(swap->GetBuffer(0, IID_PPV_ARGS(&back))), "Could not get the display surface.");
            D3D11_RENDER_TARGET_VIEW_DESC view{};
            view.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
            view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
            require(SUCCEEDED(device->CreateRenderTargetView(back.Get(), &view, &target)),
                    "Could not create the sRGB display view.");
        }
        auto eye = camera.view(float(width)/height);
        if (mode!=Mode::World) {
            // Project expects displacement from the original camera in metres.
            eye.position[1] -= 1.8f;
            const auto now = GetTickCount64();
            if (mode==Mode::Recent) prime(now);
            else history.reset();
            const auto& sample = reference.sample();
            const bool layers = mode==Mode::Recent &&
                history.draw(ctx.Get(),target.Get(),width,height,eye,sample,now);
            project.draw(ctx.Get(), target.Get(), width, height, eye, sample, false, false, layers);
            caption(window, layers ? -3 : int(std::round(100.f * vr::rotationCoverage(eye, sample.info.lens))));
        } else {
            history.reset();
            scene.draw(ctx.Get(), target.Get(), width, height, eye);
            caption(window, -1);
        }
        if (sampleLight) *sampleLight = centerLight();
        require(SUCCEEDED(swap->Present(1, 0)), "Could not present the courtyard.");
    }
};

void run(HINSTANCE instance, int show, bool smoke) {
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = procedure;
    wc.lpszClassName = L"GW2VRDesktopPreview";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    require(RegisterClassW(&wc) != 0, "Could not register preview window.");
    HWND window = CreateWindowExW(0, wc.lpszClassName, L"GW2 VR", WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 1152, 700, nullptr, nullptr, instance, nullptr);
    require(window != nullptr, "Could not create preview window.");
    Preview app(window);
    if (smoke) {
        app.draw(window);
        const auto initialWidth = app.width;
        camera.yaw = 1.5707963f;
        SendMessageW(window, WM_KEYDOWN, 'W', 0);
        SetWindowPos(window, nullptr, 0, 0, 800, 560, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        app.draw(window);
        require(app.width && app.height && app.width != initialWidth && camera.x < 0 &&
                !IsWindowVisible(window), "Hidden preview failed.");
        const auto side = camera;
        SendMessageW(window, WM_KEYDOWN, VK_TAB, 0);
        app.draw(window);
        const int sideCoverage = app.coverage;
        require(sideCoverage >= 0 && camera.x == side.x && camera.yaw == side.yaw,
                "Switching to reconstruction changed the viewpoint.");
        camera.yaw = 3.14159265f;
        unsigned empty=0, rear=0, refreshed=0;
        app.draw(window,&empty);
        SendMessageW(window, WM_KEYDOWN, 'R', 0);
        app.draw(window,&rear);
        require(app.coverage==-3 && app.history.count()==7 && empty<90 && rear>100 &&
                camera.x==side.x && !IsWindowVisible(window), "Recent views did not reveal the rear landmark.");
        app.captured-=9001;
        app.draw(window,&refreshed);
        require(refreshed==rear && app.history.count()==7, "Recent views refresh failed.");
        camera.pitch=40.f*3.14159265f/180.f;
        unsigned sky=0;
        app.draw(window,&sky);
        require(sky>100, "Missing tilted rear view.");
        camera.pitch=0;
        SendMessageW(window, WM_KEYDOWN, 'R', 0);
        app.draw(window,&refreshed);
        require(refreshed==empty && !app.history.count(), "Could not turn off recent views.");
        SendMessageW(window, WM_KEYDOWN, VK_SPACE, 0);
        require(camera.x == 0 && camera.yaw == 0, "Recenter failed.");
        app.draw(window);
        require(app.coverage > sideCoverage, "Centering failed to restore source coverage.");
        SendMessageW(window, WM_KEYDOWN, VK_TAB, 0);
        app.draw(window);
        require(app.coverage == -1, "Could not return to the full courtyard.");
        DestroyWindow(window);
        return;
    }
    ShowWindow(window, show);
    InvalidateRect(window, nullptr, FALSE);
    MSG msg{};
    // The scene is static. Only render after input, resizing or exposure.
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.hwnd == window && msg.message == WM_PAINT) {
            ValidateRect(window, nullptr);
            app.draw(window);
        } else {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    bool smoke = args && count == 2 && std::wcscmp(args[1], L"--smoke") == 0;
    LocalFree(args);
    try {
        run(instance, show, smoke);
        return 0;
    } catch (const std::exception& e) {
        if (smoke) std::fprintf(stderr, "%s\n", e.what());
        else MessageBoxA(nullptr, e.what(), "GW2 VR preview", MB_ICONERROR);
        return 1;
    }
}
