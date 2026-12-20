// Exercise the diagnostic DLL in its own host process. No running game, headset,
// registered OpenXR runtime or installed Good Render service is involved.
#include "Nexus.h"
#include "imgui.h"
#include "good_render.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
constexpr UINT width = 640, height = 360;
std::string folder;
std::map<ERenderType, GUI_RENDER> callbacks;
NexusLinkData_t nexus{width, height, 1.f, false, false, true};

void expect(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

struct Window {
    HWND handle = CreateWindowExW(0, L"STATIC", L"GW2VRSim test host", WS_POPUP, 0, 0,
        width, height, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ~Window() { if (handle) DestroyWindow(handle); }
};

AddonAPI_t makeApi(IDXGISwapChain* swap) {
    AddonAPI_t api{};
    api.SwapChain = swap;
    api.ImguiContext = ImGui::GetCurrentContext();
    api.ImguiMalloc = reinterpret_cast<void*>(+[](size_t n, void*) { return ImGui::MemAlloc(n); });
    api.ImguiFree = reinterpret_cast<void*>(+[](void* p, void*) { ImGui::MemFree(p); });
    api.Log = [](ELogLevel, const char* tag, const char* msg) { std::printf("[%s] %s\n",tag,msg); };
    api.GUI_SendAlert = [](const char* msg) { std::puts(msg); };
    api.Paths_GetAddonDirectory = [](const char* name) -> const char* {
        return name && !std::strcmp(name, "GW2VRSim") ? folder.c_str() : nullptr;
    };
    api.DataLink_Get = [](const char* name) -> void* {
        return name && !std::strcmp(name, DL_NEXUS_LINK) ? &nexus : nullptr;
    };
    api.GUI_Register = [](ERenderType type, GUI_RENDER callback) {
        expect(callback && callbacks.emplace(type, callback).second, "invalid callback registration");
    };
    api.GUI_Deregister = [](GUI_RENDER callback) {
        for (auto it = callbacks.begin(); it != callbacks.end();) {
            if (it->second == callback) it = callbacks.erase(it);
            else ++it;
        }
    };
    return api;
}

struct Source {
    ComPtr<ID3D11Texture2D> color;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11ShaderResourceView> depth;
    good_render::Camera camera{};

    explicit Source(ID3D11Device* device) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = width;
        d.Height = height;
        d.ArraySize = d.MipLevels = d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.BindFlags = D3D11_BIND_RENDER_TARGET;
        std::vector<UINT> stripes(width * height);
        for (UINT i = 0; i < width * height; ++i)
            stripes[i] = ((i % width) / 24) % 2 ? 0xff20ddffu : 0xffffdd20u;
        D3D11_SUBRESOURCE_DATA rgb{stripes.data(), width * 4, 0};
        expect(SUCCEEDED(device->CreateTexture2D(&d, &rgb, &color)) &&
               SUCCEEDED(device->CreateRenderTargetView(color.Get(), nullptr, &target)), "world target");
        d.Format = DXGI_FORMAT_R32_FLOAT;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        std::vector<float> z(width * height, 4.f / 1000.f);
        D3D11_SUBRESOURCE_DATA distances{z.data(), width * 4, 0};
        ComPtr<ID3D11Texture2D> linear;
        expect(SUCCEEDED(device->CreateTexture2D(&d, &distances, &linear)) &&
               SUCCEEDED(device->CreateShaderResourceView(linear.Get(), nullptr, &depth)), "depth view");

        // Identity view, left-handed +Z forward, axial depth at four metres.
        camera.fov = 1.2f;
        camera.aspect = float(width) / height;
        camera.up[1] = camera.front[2] = 1;
        for (int i = 0; i < 16; i += 5) camera.view[i] = 1;
        auto& p = camera.projection;
        p[5] = 1.f / std::tan(camera.fov * .5f);
        p[0] = p[5] / camera.aspect;
        p[10] = 10000.f / (10000.f - .1f);
        p[11] = 1;
        p[14] = -.1f * p[10];
        std::memcpy(camera.view_projection, p, sizeof(p));
    }

    void frame(ID3D11DeviceContext* ctx, IDXGISwapChain* swap, good_render::Block& service) {
        good_render::Moment m{};
        m.context = ctx;
        m.width = width;
        m.height = height;
        m.camera = &camera;
        m.z_far = 1000;
        m.pixels_per_window_pixel = 1;
        m.linear_depth = depth.Get();
        ctx->OMSetRenderTargets(1, target.GetAddressOf(), nullptr);
        for (m.moment = good_render::MOMENT_AFTER_OPAQUE; m.moment <= good_render::MOMENT_UI_FINISHED; ++m.moment) {
            // This process is the synthetic Good Render publisher. It hosts a single
            // subscriber, and loading, dispatch and unloading are serialized here.
            for (auto& slot : service.slots) {
                if (slot.version.load() != good_render::MOMENT_VERSION) continue;
                ++slot.calls;
                if (auto cb = slot.callback.load()) cb(&m);
                --slot.calls;
            }
        }
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ComPtr<ID3D11Texture2D> back;
        expect(SUCCEEDED(swap->GetBuffer(0, IID_PPV_ARGS(&back))), "backbuffer");
        ctx->CopyResource(back.Get(), color.Get());
        back.Reset();
        if (callbacks.count(RT_PreRender)) callbacks.at(RT_PreRender)();
        ImGui::NewFrame();
        if (callbacks.count(RT_Render)) callbacks.at(RT_Render)();
        ImGui::Render();
        callbacks.at(RT_PostRender)();
    }
};

void validate(const fs::path& path) {
    std::ifstream input(path);
    expect(input.good(), "missing GW2VRSim/report.txt");
    std::ostringstream contents;
    contents << input.rdbuf();
    const auto text = contents.str();
    std::puts(text.c_str());
    expect(text.find("Completed") != std::string::npos, "diagnostic did not complete");
    expect(text.find("XR validation OK") != std::string::npos, "XR validation failed");
    const auto start = text.find("Frames ");
    expect(start != std::string::npos, "missing frame totals");
    std::istringstream totals(text.substr(start));
    std::string frames, mode;
    int total = 0, projected = 0;
    expect((totals >> frames >> total >> mode >> projected) && frames == "Frames" && mode == "projection"
           && projected > 0 && projected <= total, "missing or invalid projection count");
}
} // namespace

int wmain(int argc, wchar_t** argv) try {
    expect(argc == 2, "pass GW2VRSim.dll as the only argument");
    Window window;
    expect(window.handle != nullptr, "hidden window");
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferDesc.Width = width;
    sd.BufferDesc.Height = height;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = sd.BufferCount = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = window.handle;
    sd.Windowed = TRUE;
    ComPtr<IDXGISwapChain> swap;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    auto hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &sd, &swap, &device, nullptr, &ctx);
    if (hr == DXGI_ERROR_UNSUPPORTED) {
        std::puts("No hardware D3D11 adapter. Skipping simulated host.");
        return 77;
    }
    expect(SUCCEEDED(hr), "hardware D3D11 swapchain");
    Source source(device.Get());
    const auto root = fs::current_path() / ("simhost-" + std::to_string(GetCurrentProcessId()));
    expect(fs::create_directory(root) && fs::create_directory(root / "GW2VRSim"), "isolated report directory");
    folder = (root / "GW2VRSim").u8string();

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(float(width), float(height));
    unsigned char* data;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&data, &w, &h);
    auto api = makeApi(swap.Get());
    auto service = good_render::open();
    expect(service.block != nullptr, "mock Good Render block");
    service.block->oldest_served = service.block->newest_served = good_render::MOMENT_VERSION;
    auto module = LoadLibraryW(fs::absolute(argv[1]).c_str());
    expect(module != nullptr, "load diagnostic DLL");
    const auto symbol = GetProcAddress(module, "GetAddonDef");
    expect(symbol != nullptr, "addon export missing");
    AddonDefinition_t* (*get)() = nullptr;
    static_assert(sizeof(get) == sizeof(symbol));
    std::memcpy(&get, &symbol, sizeof(get));
    auto* def = get();
    expect(def && def->APIVersion == NEXUS_API_VERSION && def->Load && def->Unload, "Nexus API mismatch");
    def->Load(&api);
    expect(callbacks.count(RT_PostRender) != 0, "no post-render callback");

    const auto deadline = GetTickCount64() + 12500;
    unsigned posts = 0;
    while (GetTickCount64() < deadline) {
        source.frame(ctx.Get(), swap.Get(), *service.block);
        ++posts;
        Sleep(16);
    }
    def->Unload();
    expect(callbacks.empty(), "render callback retained after unload");
    for (auto& slot : service.block->slots)
        expect(!slot.callback.load() && !slot.claimed.load() && !slot.calls.load(), "Good Render slot retained");
    good_render::close(service);
    expect(FreeLibrary(module) != FALSE, "DLL unload");
    ImGui::DestroyContext();
    ctx->ClearState();
    expect(SUCCEEDED(swap->ResizeBuffers(0, 800, 450, DXGI_FORMAT_UNKNOWN, 0)), "backbuffer retained");
    validate(root / "GW2VRSim" / "report.txt");
    fs::remove_all(root);
    std::printf("PASS: GW2VRSim DLL through %u mock Nexus posts, projection report and cleanup.\n", posts);
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "SimHost failed: %s\n", e.what());
    return 1;
}
