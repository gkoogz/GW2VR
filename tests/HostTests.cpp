// Exercise the built DLL through the Nexus API, with the host's real ImGui 1.80
// context. Only --missing-runtime creates a hidden D3D11 window and exercises
// the OpenXR loader. Neither mode needs GW2, a headset or an installed runtime.
#include "Nexus.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <d3d11.h>
#include "../third_party/good_render/good_render.h"
#include <wrl/client.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <thread>

namespace {
namespace fs = std::filesystem;

void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "Host test failed: %s\n", message);
        std::exit(EXIT_FAILURE);
    }
}

fs::path root;
std::map<std::string, std::string> paths;
std::set<WNDPROC_CALLBACK> windowProcs;
std::map<ERenderType, GUI_RENDER> render;
std::map<std::string, bool*> escape;
std::map<std::string, GUI_RENDER> contextMenus;
std::map<std::string, EVENT_CONSUME> events;

AddonAPI_t makeApi() {
    AddonAPI_t api{};
    api.ImguiContext = ImGui::GetCurrentContext();
    api.ImguiMalloc = reinterpret_cast<void*>(+[](size_t n, void*) { return ImGui::MemAlloc(n); });
    api.ImguiFree = reinterpret_cast<void*>(+[](void* p, void*) { ImGui::MemFree(p); });
    api.Log = [](ELogLevel, const char* channel, const char* msg) { std::printf("[%s] %s\n", channel, msg); };
    api.GUI_SendAlert = [](const char* msg) { std::puts(msg); };
    api.Paths_GetAddonDirectory = [](const char* name) {
        const char* key = name ? name : "";
        return paths.emplace(key, (root / key).string()).first->second.c_str();
    };
    api.DataLink_Get = [](const char* id) -> void* {
        static NexusLinkData_t link{1920, 1080, 1.f, false, false, true};
        return std::strcmp(id, DL_NEXUS_LINK) == 0 ? &link : nullptr;
    };
    api.GUI_Register = [](ERenderType type, GUI_RENDER cb) {
        check(cb && render.emplace(type, cb).second, "missing or duplicate render callback");
    };
    api.GUI_Deregister = [](GUI_RENDER cb) {
        for (auto it = render.begin(); it != render.end();) {
            if (it->second == cb) it = render.erase(it);
            else ++it;
        }
    };
    api.GUI_RegisterCloseOnEscape = [](const char* title, bool* open) { escape.emplace(title, open); };
    api.GUI_DeregisterCloseOnEscape = [](const char* title) { escape.erase(title); };
    // Shortcuts are the add-on's own. A bind left in the host would fire twice.
    api.InputBinds_RegisterWithString = [](const char*, INPUTBINDS_PROCESS, const char*) { check(false, "registered a host keybind"); };
    api.InputBinds_Deregister = [](const char*) {};
    api.WndProc_Register = [](WNDPROC_CALLBACK cb) { check(cb && windowProcs.insert(cb).second, "missing or duplicate window callback"); };
    api.WndProc_Deregister = [](WNDPROC_CALLBACK cb) { check(windowProcs.erase(cb) == 1, "mismatched window callback"); };
    api.QuickAccess_AddContextMenu = [](const char* id, const char*, GUI_RENDER cb) { contextMenus.emplace(id, cb); };
    api.QuickAccess_RemoveContextMenu = [](const char* id) { contextMenus.erase(id); };
    api.Events_Subscribe = [](const char* id, EVENT_CONSUME cb) { events.emplace(id, cb); };
    api.Events_Unsubscribe = [](const char* id, EVENT_CONSUME cb) {
        check(events.count(id) && events.at(id) == cb, "mismatched event callback");
        events.erase(id);
    };
    api.Localization_Set = [](const char*, const char*, const char*) {};
    return api;
}

// Ctrl+Alt and a letter, as the game window receives it. Returns whether the
// add-on kept the message from the game.
bool key(UINT vk, UINT scan, bool released) {
    bool taken = false;
    // The window has its own thread, with its own view of held modifiers.
    std::thread([&] {
        BYTE state[256]{};
        state[VK_CONTROL] = state[VK_MENU] = 0x80;
        check(SetKeyboardState(state) != FALSE, "cannot set the test thread's key state");
        const LPARAM l = 1 | (scan << 16) | (1u << 29) | (released ? 3u << 30 : 0u);
        for (auto cb : windowProcs)
            if (!cb(nullptr, released ? WM_SYSKEYUP : WM_SYSKEYDOWN, vk, l)) { taken = true; break; }
    }).join();
    return taken;
}

bool menuOpen() {
    const auto* window = ImGui::FindWindowByName("GW2 VR");
    return window && window->Active;
}

int frame(bool options = false) {
    if (render.count(RT_PreRender)) render.at(RT_PreRender)();
    ImGui::NewFrame();
    render.at(RT_Render)();
    if (options) {
        ImGui::SetNextWindowSize(ImVec2(700, 700));
        check(ImGui::Begin("Nexus Configure"), "options container hidden");
        const float before = ImGui::GetCursorPosY();
        render.at(RT_OptionsRender)();
        check(ImGui::GetCursorPosY() > before, "empty options panel");
        ImGui::End();
    }
    ImGui::Render();
    if (render.count(RT_PostRender)) render.at(RT_PostRender)();
    return ImGui::GetDrawData()->TotalVtxCount;
}

// Find a mode button on the first page. Probe for hover before clicking so
// that wrapped error text can move the button between attempts.
void clickButton(const char* label, bool modes) {
    auto* window = ImGui::FindWindowByName("GW2 VR");
    check(window && window->Active, "missing VR panel");
    const auto page = ImHashStr("Start", 0, ImHashStr("##Tabs", 0, window->ID));
    const auto id = ImHashStr(label, 0, page);
    auto& io = ImGui::GetIO();
    for (float y = 4; y < window->Size.y; y += 6) {
        auto hover = [&](float x) {
            io.MousePos = {window->Pos.x + window->Size.x * x, window->Pos.y + y};
            frame();
            return ImGui::GetCurrentContext()->HoveredId;
        };
        // Two columns in the main menu, one on a narrow panel. The
        // center of either half also reaches a full-width button.
        if (std::strcmp(label,"Orbit")==0 ? hover(.08f)!=id :
            modes ? hover(.25f)!=id && hover(.75f)!=id : hover(.5f)!=id) continue;
        io.MouseDown[0] = true;
        frame();
        check(ImGui::GetCurrentContext()->ActiveId == id, "button did not accept mouse down");
        io.MouseDown[0] = false;
        frame();
        return;
    }
    check(false, label);
}

std::atomic<int> missingReports{0};

void missingRuntimeLog(ELogLevel level, const char* channel, const char* msg) {
    std::printf("[%s] %s\n", channel, msg);
    if (level == LOGL_WARNING && std::strstr(msg, "No active OpenXR runtime")) ++missingReports;
}

void exerciseRetry(IDXGISwapChain* swap,bool lab,bool light) {
    check(!missingReports.load(), "attempted to start XR while idle");
    good_render::Link service{};
    for (int attempt = 1; attempt <= (lab?4:2); ++attempt) {
        if(attempt==3) {
            // This isolated host stands in for the service in its own PID.
            // No active runtime or game process is involved.
            service=good_render::open();
            check(service.block && !good_render::served(*service.block),"unexpected active service in test");
            service.block->oldest_served=good_render::MOMENT_VERSION;
            service.block->newest_served=good_render::MOMENT_VERSION;
            frame();
        }
        // The last start stays selected for the unload check.
        if (!lab) clickButton("Start VR", false);
        else {
            // Each seeded profile starts with Orbit off. Exercise all four
            // combinations via the actual two buttons and shared checkbox.
            if(attempt==2 || (attempt==3 && !light) || attempt==4) {
                clickButton("Orbit",false);
                frame();
                check(missingReports.load()==attempt-1,"changing Orbit while stopped launched VR");
            }
            clickButton(attempt<=2?"Depth":"True VR",true);
        }
        const auto deadline = GetTickCount64() + 4000;
        while (missingReports.load() < attempt && GetTickCount64() < deadline) {
            Sleep(2);
            frame(); // PostRender collects the worker result and logs the error.
        }
        check(missingReports.load() == attempt, "missing runtime was not reported exactly once");
        check(SUCCEEDED(swap->ResizeBuffers(0, 640 + 16 * attempt, 360, DXGI_FORMAT_UNKNOWN, 0)),
              "addon retained a back buffer after failed startup");
    }
    if (service.block) {
        service.block->newest_served=0;
        service.block->oldest_served=0;
        good_render::close(service);
    }
}

enum class Profile { LegacyScreen, LegacyLight, LegacySharp, SavedScreen };
void cycle(const fs::path& dll, IDXGISwapChain* swap = nullptr, bool inactive = false, Profile profile=Profile::LegacyScreen) {
    const bool light=profile==Profile::LegacyLight;
    const bool sharp=profile==Profile::LegacySharp || profile==Profile::SavedScreen;
    HMODULE module = LoadLibraryW(dll.c_str());
    check(module != nullptr, "cannot load addon DLL");
    using GetDef = AddonDefinition_t* (*)();
    auto get = reinterpret_cast<GetDef>(GetProcAddress(module, "GetAddonDef"));
    check(get != nullptr, "missing GetAddonDef export");
    auto* def = get();
    check(def && def == get() && def->APIVersion == NEXUS_API_VERSION, "invalid Nexus API definition");
    check(def->Signature && def->Signature != 0x777911, "invalid signature or collides with TexRip");
    check(def->Name && *def->Name && def->Author && *def->Author && def->Description && *def->Description
          && def->Load && def->Unload, "incomplete addon metadata or lifecycle");
    auto api = makeApi();
    if (swap) {
        api.SwapChain = swap;
        api.Log = missingRuntimeLog;
    }
    const bool labRetry = swap && std::strstr(def->Name, "Material Lab") != nullptr;
    const auto settings = root / "GW2VR" / "settings.txt";
    if (labRetry) {
        // Test both the older, expensive Screen preset and a lighter choice.
        check(fs::create_directory(settings.parent_path()), "cannot create Lab settings folder");
        const bool current=profile==Profile::SavedScreen;
        std::ofstream out(current ? settings.parent_path()/"settings.ini" : settings);
        if(current) out << "gw2vr 4\nimmersive=0\nrenderScale=0.9\neyePixels=0\n";
        else out << "3\n2.8 2 -0.1 1 0 0.25 5\n" << int(sharp) << " 1 "
                 << (light ? .42f : sharp ? .9f : .8f) << " 1\n1 0 1";
        if(light) out << " 1 2 15.3 9.2 1 1 1 1 100 1"; // old Steady zoom
        out << '\n';
        out.close();
        check(out.good(), "cannot seed Lab settings");
    }
    {
        // While our own host runs GW2VR in this process, this copy stays off.
        const auto name=L"Local\\GW2VR.instance."+std::to_wstring(GetCurrentProcessId());
        const HANDLE running=CreateMutexW(nullptr,FALSE,name.c_str());
        check(running && GetLastError()!=ERROR_ALREADY_EXISTS,"the last cycle kept its claim on the process");
        def->Load(&api);
        check(render.empty() && windowProcs.empty() && escape.empty() && events.empty(),"a second copy of GW2VR started");
        def->Unload();
        CloseHandle(running);
    }
    def->Load(&api);
    if(inactive) {
        check(render.empty() && windowProcs.empty() && escape.empty() && contextMenus.empty() && events.empty(),
              "Recorder attached hooks without an unused launch request");
        def->Unload();
        check(FreeLibrary(module) != FALSE,"cannot unload inactive recorder");
        return;
    }
    check(render.count(RT_Render) && render.count(RT_OptionsRender), "missing menu or options registration");
    check(render.count(RT_PreRender) || render.count(RT_PostRender), "no capture callback");
    check(windowProcs.size() == 1, "no window callback for the shortcuts");
    for (UINT code : {WM_KILLFOCUS, WM_CANCELMODE})
        check((*windowProcs.begin())(GetDesktopWindow(), code, 0, 0) == code, "the game must still hear that it lost the focus");
    frame(); frame();
    check(!menuOpen(), "menu should start closed");
    check(key('V', 0x2f, false), "the game also received the menu key");
    frame(); // ImGui may hide an auto-sized window for one frame to measure it.
    check(frame() > 0 && menuOpen(), "menu did not open on key down");
    check(key('V', 0x2f, true), "the game received the release of a key it never saw pressed");
    check(frame() > 0 && menuOpen(), "key release toggled the menu");
    check(key('C', 0x2e, false) && key('C', 0x2e, true), "recenter key was not handled");
    check(!key('K', 0x25, false) && !key('K', 0x25, true), "a key without a function was kept from the game");
    check(frame() > 0 && menuOpen(), "recenter disturbed the idle menu");
    if (swap) exerciseRetry(swap, labRetry, light);
    key('V', 0x2f, false);
    frame();
    frame();
    check(!menuOpen(), "menu did not close on second key down");
    key('V', 0x2f, true);
    frame();
    check(!menuOpen(), "key release reopened the menu");
    check(frame(true) > 0, "options produced no draw data");
    def->Unload();
    if (labRetry) {
        // Normal unload flushes the preset even if its save timer hasn't fired.
        std::ifstream in(settings.parent_path()/"settings.ini");
        std::string line;
        std::map<std::string,std::string> saved;
        check(std::getline(in,line) && line=="gw2vr 4","settings were not saved by name");
        while(std::getline(in,line)) if(const auto at=line.find('=');at!=line.npos) saved[line.substr(0,at)]=line.substr(at+1);
        const auto value=[&](const char* key) {
            check(saved.count(key)!=0,"a setting is missing from the file");
            return std::strtof(saved[key].c_str(),nullptr);
        };
        const float renderScale=value("renderScale");
        check(value("immersive")==1 && renderScale==(light ? .42f : sharp ? .9f : .65f), "True VR Mode replaced the selected eye resolution");
        check(value("lockHeading")==1 && value("desk")==1,
              "True VR Mode did not select headset steering with separate desk heading");
        check(value("cameraOrigin")==(light ? 0 : 2) && value("wheelZoom")==1, "Camera choice failed to migrate or lost legacy wheel flag");
        check(value("mode")==(light ? 2 : 1), "The last mode was not remembered for the next start");
        if(light) check(value("behind")==15.3f && value("above")==9.2f && value("detail")==2 && value("arrowTurn")==1,"lost legacy camera preferences");
        std::printf("PASS: Depth and True VR started XR independently. True VR uses automatic steering at %.0f%%.\n",renderScale*100);
    }
    check(render.empty() && windowProcs.empty() && escape.empty() && contextMenus.empty() && events.empty(),
          "unload left Nexus callbacks registered");
    check(FreeLibrary(module) != FALSE, "cannot unload addon DLL");
}

void missingRuntime(const fs::path& dll, Profile profile) {
    // Process-local override, set before loading the addon. No registry writes.
    const auto missing = root / "nonexistent-openxr-runtime.json";
    check(!fs::exists(missing) && SetEnvironmentVariableW(L"XR_RUNTIME_JSON", missing.c_str()),
          "could not isolate the OpenXR loader");
    HWND window = CreateWindowExW(0, L"STATIC", L"GW2VR test", WS_POPUP, 0, 0, 640, 360,
                                  nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    check(window != nullptr, "cannot create hidden test window");
    DXGI_SWAP_CHAIN_DESC desc{};
    desc.BufferDesc.Width = 640;
    desc.BufferDesc.Height = 360;
    desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = desc.BufferCount = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.OutputWindow = window;
    desc.Windowed = TRUE;
    Microsoft::WRL::ComPtr<IDXGISwapChain> swap;
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    check(SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr,
                    0, D3D11_SDK_VERSION, &desc, &swap, &device, nullptr, nullptr)),
          "cannot create WARP swap chain");
    cycle(dll,swap.Get(),false,profile);
    swap.Reset();
    device.Reset();
    DestroyWindow(window);
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    const bool light = argc == 3 && std::wcscmp(argv[2], L"--missing-runtime-light") == 0;
    const bool sharp = argc == 3 && std::wcscmp(argv[2], L"--missing-runtime-sharp") == 0;
    const bool keyed = argc == 3 && std::wcscmp(argv[2], L"--missing-runtime-keyed") == 0;
    const bool testMissing = keyed || sharp || light || (argc == 3 && std::wcscmp(argv[2], L"--missing-runtime") == 0);
    const bool once = argc == 3 && std::wcscmp(argv[2], L"--one-audit") == 0;
    const bool idle = argc == 3 && std::wcscmp(argv[2], L"--inactive-audit") == 0;
    check(argc == 2 || testMissing || once || idle,
          "pass the addon DLL path and optionally --missing-runtime, --missing-runtime-light, --missing-runtime-sharp, --missing-runtime-keyed, --one-audit or --inactive-audit");
    const fs::path dll = fs::absolute(argv[1]);
    root = fs::current_path() / ("host-test-" + std::to_string(GetCurrentProcessId()));
    check(fs::create_directory(root), "could not create an isolated settings folder");
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1920, 1080);
    unsigned char* pixels;
    int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    if (once || idle) {
        cycle(dll,nullptr,idle);
        cycle(dll,nullptr,true);
    } else if (testMissing) {
        missingRuntime(dll,keyed ? Profile::SavedScreen : light ? Profile::LegacyLight :
                           sharp ? Profile::LegacySharp : Profile::LegacyScreen);
    } else {
        cycle(dll);
        cycle(dll); // Nexus itself and the ImGui context survive addon reloads.
    }
    ImGui::DestroyContext();
    fs::remove_all(root);
    std::puts(idle ? "PASS: Recorder stayed inactive on both loads." :
              once ? "PASS: Recorder consumed its request and refused a second load." :
              testMissing ? "PASS: DLL Start VR, missing runtime, Try again, resize and cleanup."
                          : "PASS: DLL load/reload, idle frames, menu, keybinds, options and cleanup.");
    return EXIT_SUCCESS;
}
