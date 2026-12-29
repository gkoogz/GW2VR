#include "Host.h"
#include "GrLoader.h"
#include "Hooks.h"
#include "HostLink.h"
#include "MenuInput.h"
#include "Instance.h"
#include "Log.h"
#include "Mumble.h"
#include "Window.h"
#include "MenuFonts.h"
#include <d3d11.h>
#include <psapi.h>
#include <dxgi1_2.h>
#include <imgui.h>
#include <backends/imgui_impl_dx11.h>
#include <backends/imgui_impl_win32.h>
#include <wrl/client.h>
#include <atomic>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <vector>
namespace gw2vr::host {
namespace {
using Microsoft::WRL::ComPtr;
namespace fs=std::filesystem;
constexpr const char* olderText="The older GW2VR add-on is still installed. Remove GW2VRLab.dll from the addons folder, or run the GW2VR installer.";
constexpr const char* goodRenderHash="57a692230480ddcef854c6d232764f18018e23e5c359b1c6771d71a5b0ca78e5"; // 1.14.1

struct Callback { ERenderType type; GUI_RENDER draw; int order; bool dead; };
struct State {
    AddonAPI_t api{};
    NexusLinkData_t link{};
    MenuFonts fonts{};
    Instance instance;
    GrLoader goodRender;
    MumblePage mumble;
    Presence presence;
    fs::path game,files;
    std::string ini;

    std::mutex lists;
    std::vector<Callback> callbacks;
    std::map<std::string,std::string> paths;
    std::atomic<GUI_RENDER> running{};
    bool loadingGoodRender{};

    IDXGISwapChain* swap{};    // borrowed. The game must be free to replace it
    ID3D11Device* device{};    // kept alive by the menu renderer
    HWND window{},gone{};
    DWORD thread{};
    std::atomic<uint64_t> lastFrame{};
    uint64_t checkOlder{},noticeUntil{};
    IDXGISwapChain* candidate{};
    unsigned candidateFrames{};
    bool up{},addonUp{},lost{},blocked{},wrongThread{};
    const char* notice{};

    std::atomic<bool> stopRequested{};
    HANDLE stopped{};
};
State* s{}; // never deleted. The process may end at any moment

// ---- The table

void* nothing() { return nullptr; } // for members nobody here uses
const char* same(const char* id) { return id; }
void addRender(ERenderType type,GUI_RENDER draw) {
    if(!draw) return;
    std::lock_guard guard(s->lists);
    // Good Render takes the device in its callback, so it goes first.
    const Callback c{type,draw,s->loadingGoodRender?0:1,false};
    auto at=s->callbacks.begin();
    while(at!=s->callbacks.end() && at->order<=c.order) ++at;
    s->callbacks.insert(at,c);
}
void removeRender(GUI_RENDER draw) {
    {
        std::lock_guard guard(s->lists);
        for(auto i=s->callbacks.begin();i!=s->callbacks.end();) i=i->draw==draw?s->callbacks.erase(i):i+1;
    }
    for(int i=0;i<100 && s->running==draw && GetCurrentThreadId()!=s->thread;++i) Sleep(1);
}
void run(ERenderType type) noexcept {
    std::vector<GUI_RENDER> now;
    try {
        std::lock_guard guard(s->lists);
        for(auto& c:s->callbacks) if(c.type==type && !c.dead) now.push_back(c.draw);
    } catch(...) { return; }
    for(auto draw:now) {
        {
            // An earlier callback of this frame may have removed it.
            std::lock_guard guard(s->lists);
            bool listed=false;
            for(auto& c:s->callbacks) listed|=c.draw==draw && c.type==type;
            if(!listed) continue;
            s->running=draw;
        }
        try { draw(); }
        catch(...) {
            log::line(LOGL_CRITICAL,"A drawing callback failed and is switched off.");
            std::lock_guard guard(s->lists);
            for(auto& c:s->callbacks) if(c.draw==draw && c.type==type) c.dead=true;
        }
        s->running=nullptr;
    }
}
const char* path(const char* name) noexcept try {
    const std::string key=name?name:"";
    std::lock_guard guard(s->lists);
    if(const auto i=s->paths.find(key);i!=s->paths.end()) return i->second.c_str();
    fs::path p=s->game/"addons";
    if(key=="GoodRender") {
        p=s->files/"runtime"/"GoodRender"; // our copy must not share settings with another one
        std::error_code ec;
        fs::create_directories(p,ec);
    } else if(!key.empty()) p/=fs::u8path(key);
    return s->paths.emplace(key,p.u8string()).first->second.c_str(); // nodes never move
} catch(...) { return ""; }
void writeLog(ELogLevel level,const char* channel,const char* text) {
    log::write(level,channel,text);
    if(channel && !std::strcmp(channel,"GW2 Good Render")) s->goodRender.heard(level,text);
}
void* data(const char* id) {
    if(!id) return nullptr;
    if(!std::strcmp(id,DL_MUMBLE_LINK)) return s->mumble.data();
    return std::strcmp(id,DL_NEXUS_LINK)?nullptr:&s->link;
}
template<class T> void put(T& member,void* f) { member=reinterpret_cast<T>(f); }
void fill() {
    auto& a=s->api;
    // Any call through a member we do not offer returns zero and does nothing.
    for(auto** m=reinterpret_cast<void**>(&a.GUI_Register);m<reinterpret_cast<void**>(&a+1);++m) *m=reinterpret_cast<void*>(&nothing);
    a.ImguiMalloc=reinterpret_cast<void*>(+[](size_t n,void*){return std::malloc(n);});
    a.ImguiFree=reinterpret_cast<void*>(+[](void* p,void*){std::free(p);});
    a.GUI_Register=&addRender;
    a.GUI_Deregister=&removeRender;
    a.Log=&writeLog;
    a.GUI_SendAlert=[](const char* text){log::write(LOGL_INFO,"Alert",text);};
    a.GUI_RegisterCloseOnEscape=&window::addEscape;
    a.GUI_DeregisterCloseOnEscape=&window::removeEscape;
    a.Paths_GetGameDirectory=[]{static const std::string p=s->game.u8string();return p.c_str();};
    a.Paths_GetAddonDirectory=&path;
    a.Paths_GetCommonDirectory=[]{return path("common");};
    put(a.MinHook_Create,reinterpret_cast<void*>(&hooks::create));
    put(a.MinHook_Remove,reinterpret_cast<void*>(&hooks::remove));
    put(a.MinHook_Enable,reinterpret_cast<void*>(&hooks::enable));
    put(a.MinHook_Disable,reinterpret_cast<void*>(&hooks::disable));
    a.WndProc_Register=&window::addCallback;
    a.WndProc_Deregister=&window::removeCallback;
    a.WndProc_SendToGameOnly=&window::sendToGame;
    a.InputBinds_RegisterWithString=&window::addShortcut;
    a.InputBinds_Deregister=&window::removeShortcut;
    a.DataLink_Get=&data;
    a.Localization[0]=a.Localization[1]=reinterpret_cast<void*>(&same);
    // Callers test these to learn whether the game's keys can be pressed.
    a.GameBinds_PressAsync=a.GameBinds_ReleaseAsync=a.GameBinds_Press=a.GameBinds_Release=nullptr;
    a.GameBinds_InvokeAsync=nullptr;
    a.GameBinds_IsBound=nullptr;
}

// ---- Up and down

// Builds without the once-per-process check. Newer ones stay idle by themselves.
bool olderCopy() {
    const auto old=[](HMODULE m){return m && !GetProcAddress(m,"GW2VR_InstanceGuard");};
    return old(GetModuleHandleW(L"GW2VRLab.dll")) || old(GetModuleHandleW((s->game/"addons"/"GW2VR.dll").c_str()));
}
// Another loader in the game folder may bring its own Good Render.
bool otherLoader() {
    wchar_t system[MAX_PATH]{};
    const UINT n=GetSystemDirectoryW(system,MAX_PATH);
    HMODULE list[1024];
    DWORD bytes{};
    if(!K32EnumProcessModules(GetCurrentProcess(),list,sizeof list,&bytes)) return true;
    for(DWORD i=0;i<bytes/sizeof(HMODULE) && i<1024;++i) {
        wchar_t file[MAX_PATH]{};
        if(!GetModuleFileNameW(list[i],file,MAX_PATH)) continue;
        const wchar_t* name=wcsrchr(file,L'\\');
        if(!name || !_wcsnicmp(file,system,n)) continue;
        if((!_wcsicmp(name+1,L"d3d11.dll") || !_wcsicmp(name+1,L"dxgi.dll") || wcsstr(name+1,L"_gw2vr_next")) &&
           !GetProcAddress(list[i],hostAbiName)) return true;
    }
    return false;
}
bool guardedLoad(AddonDefinition_t* d) noexcept {
    __try { d->Load(&s->api); return true; } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void loadAddon() {
    // The older add-on would hook the same functions. Both together is worse
    // than either alone.
    if(s->blocked) return;
    if(olderCopy()) {
        s->blocked=true;
        s->notice=olderText;
        s->noticeUntil=GetTickCount64()+60000;
        log::line(LOGL_WARNING,"%s",olderText);
        return;
    }
    hostlink::worldStatus=[]{return s->goodRender.status();};
    if(!guardedLoad(GetAddonDef())) {
        // Whatever it registered may be half ready. The game matters more.
        { std::lock_guard guard(s->lists); s->callbacks.clear(); }
        window::clear();
        s->blocked=true;
        s->notice="GW2VR could not start. The game runs without VR. The file addons\\GW2VR\\GW2VR.log says more.";
        s->noticeUntil=GetTickCount64()+30000;
        log::line(LOGL_CRITICAL,"GW2VR could not start.");
        return;
    }
    s->addonUp=true;
    GrLoader::Config c;
    c.file=s->files/"runtime"/"GoodRender.dll";
    c.marker=s->files/"host.txt";
    c.sha256=goodRenderHash;
    c.program=programIdentity();
    c.loading=[](bool on){std::lock_guard guard(s->lists);s->loadingGoodRender=on;};
    c.patient=otherLoader();
    s->goodRender.open(std::move(c));
}
void unloadAddon() noexcept {
    if(!s->addonUp) return;
    s->addonUp=false;
    try { GetAddonDef()->Unload(); }
    catch(...) { log::line(LOGL_CRITICAL,"GW2VR did not stop cleanly."); }
    ImGui::SetCurrentContext(static_cast<ImGuiContext*>(s->api.ImguiContext)); // Unload clears it
    s->goodRender.stop();
}
void bringUp(IDXGISwapChain* swap,ID3D11Device* device,HWND w) {
    s->swap=swap;
    s->device=device;
    s->window=w;
    s->thread=GetCurrentThreadId();
    s->lost=s->wrongThread=false;
    s->checkOlder=GetTickCount64()+2000;
    s->api.SwapChain=swap;
    IMGUI_CHECKVERSION();
    ImGui::SetAllocatorFunctions(reinterpret_cast<void*(*)(size_t,void*)>(s->api.ImguiMalloc),
                                 reinterpret_cast<void(*)(void*,void*)>(s->api.ImguiFree));
    s->api.ImguiContext=ImGui::CreateContext();
    auto& io=ImGui::GetIO();
    io.IniFilename=s->ini.c_str();
    io.ConfigFlags|=ImGuiConfigFlags_NoMouseCursorChange; // the game owns the cursor
    wchar_t windows[MAX_PATH]{};
    std::string fontPath;
    const auto length=GetWindowsDirectoryW(windows,MAX_PATH);
    if(length && length<MAX_PATH) {
        const auto font=fs::path(windows)/"Fonts"/"segoeui.ttf";
        std::error_code ec;
        if(fs::is_regular_file(font,ec))fontPath=font.u8string();
    }
    s->fonts.prepare(*io.Fonts,fontPath.empty()?nullptr:fontPath.c_str());
    s->link.Font=s->link.FontUI=s->fonts.normal.front();
    s->link.FontBig=s->fonts.large;
    s->link.Scaling=1.f;
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    ImGui_ImplWin32_Init(w);
    ImGui_ImplDX11_Init(device,context.Get());
    window::attach(w);
    s->up=true;
    log::line(LOGL_INFO,"Running in the game window. Device level %x. The window and its picture use %s thread.",
        unsigned(device->GetFeatureLevel()),GetWindowThreadProcessId(w,nullptr)==s->thread?"the same":"a different");
    loadAddon();
}
void tearDown() noexcept {
    if(!s->up) return;
    if(hostlink::stopVr) hostlink::stopVr();
    unloadAddon();
    window::detach();
    {
        std::lock_guard guard(window::inputLock());
        ImGui::SetCurrentContext(static_cast<ImGuiContext*>(s->api.ImguiContext));
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        s->api.ImguiContext=nullptr;
    }
    s->fonts={};
    s->link.Font=s->link.FontBig=s->link.FontUI=nullptr;
    s->link.IsGameplay=s->link.IsMoving=false;
    s->swap=nullptr;
    s->device=nullptr;
    s->window=nullptr;
    s->up=false;
    log::line(LOGL_INFO,"Stopped.");
}

// ---- One frame

struct KeepOutputs {
    ID3D11DeviceContext* c;
    ID3D11RenderTargetView* targets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
    ComPtr<ID3D11DepthStencilView> depth;
    ComPtr<ID3D11HullShader> hull;
    ComPtr<ID3D11DomainShader> domain;
    ComPtr<ID3D11ComputeShader> compute;
    // The menu renderer restores the rest of the state itself.
    explicit KeepOutputs(ID3D11DeviceContext* context):c(context) {
        c->OMGetRenderTargets(UINT(std::size(targets)),targets,&depth);
        c->HSGetShader(&hull,nullptr,nullptr);
        c->DSGetShader(&domain,nullptr,nullptr);
        c->CSGetShader(&compute,nullptr,nullptr);
    }
    ~KeepOutputs() {
        c->OMSetRenderTargets(UINT(std::size(targets)),targets,depth.Get());
        for(auto* t:targets) if(t) t->Release();
        c->HSSetShader(hull.Get(),nullptr,0);
        c->DSSetShader(domain.Get(),nullptr,0);
        c->CSSetShader(compute.Get(),nullptr,0);
    }
};
void showNotice(uint64_t now) {
    if(!s->notice || now>s->noticeUntil) return;
    ImGui::SetNextWindowPos({ImGui::GetIO().DisplaySize.x*.5f,40.f},ImGuiCond_Always,{.5f,0.f});
    if(ImGui::Begin("GW2VR##notice",nullptr,ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoCollapse|ImGuiWindowFlags_NoMove|
            ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoNav)) {
        ImGui::PushTextWrapPos(520.f);
        ImGui::TextUnformatted(s->notice);
        ImGui::PopTextWrapPos();
    }
    ImGui::End();
}
void drawFrame(IDXGISwapChain* swap,uint64_t now) {
    // Older hosts load their add-ons late. Give way when one turns up.
    if(now>=s->checkOlder && s->addonUp) {
        s->checkOlder=now+2000;
        if(olderCopy()) {
            if(hostlink::stopVr) hostlink::stopVr();
            unloadAddon();
            loadAddon();
        }
    }
    s->presence.sample(s->mumble.data(),GetCurrentProcessId(),now);
    s->link.IsGameplay=s->presence.gameplay;
    s->link.IsMoving=s->presence.moving;
    if(s->addonUp) {
        uint32_t ui{};
        std::memcpy(&ui,static_cast<const std::byte*>(s->mumble.data())+1108+48,4);
        s->goodRender.tick(&s->api,s->presence.gameplay,(ui&1)!=0,now);
    }
    ImGui::SetCurrentContext(static_cast<ImGuiContext*>(s->api.ImguiContext));
    run(RT_PreRender);
    ImGui_ImplDX11_NewFrame();
    {
        std::lock_guard guard(window::inputLock());
        ImGui_ImplWin32_NewFrame();
        auto& io=ImGui::GetIO();
        POINT hand{};
        if(hostlink::mouseAway)io.MousePos={-FLT_MAX,-FLT_MAX};
        else if(hostlink::settings.active(s->window) && hostlink::settings.position &&
                hostlink::settings.position(s->window,hand))
            io.MousePos={float(hand.x),float(hand.y)};
        s->link.Width=uint32_t(io.DisplaySize.x);
        s->link.Height=uint32_t(io.DisplaySize.y);
        io.FontDefault=s->fonts.select(s->link.Width,s->link.Height,GetDpiForWindow(s->window));
        s->link.Font=s->link.FontUI=io.FontDefault;
        // GetKeyState answers for the calling thread only, and the game may
        // read its messages on another one.
        const bool active=GetForegroundWindow()==s->window;
        const auto held=[&](int key){return active && (GetAsyncKeyState(key)&0x8000)!=0;};
        io.KeyCtrl=held(VK_CONTROL);
        io.KeyShift=held(VK_SHIFT);
        io.KeyAlt=held(VK_MENU);
        window::frameButtons();
        ImGui::NewFrame();
    }
    run(RT_Render);
    showNotice(now);
    ImGui::Render();
    if(ImGui::GetDrawData()->TotalVtxCount>0) {
        ComPtr<ID3D11Texture2D> back;
        ComPtr<ID3D11RenderTargetView> target;
        if(SUCCEEDED(swap->GetBuffer(0,IID_PPV_ARGS(&back))) && SUCCEEDED(s->device->CreateRenderTargetView(back.Get(),nullptr,&target))) {
            ComPtr<ID3D11DeviceContext> context;
            s->device->GetImmediateContext(&context);
            if(hostlink::ownDrawing) hostlink::ownDrawing(true);
            {
                const KeepOutputs keep(context.Get());
                context->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
                ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            }
            if(hostlink::ownDrawing) hostlink::ownDrawing(false);
        }
    }
    run(RT_PostRender);
}

// ---- Which swap chain is the game's

bool gameWindow(const DXGI_SWAP_CHAIN_DESC& d,IDXGISwapChain* swap) {
    DWORD pid{};
    if(!d.OutputWindow || d.OutputWindow==s->gone || !GetWindowThreadProcessId(d.OutputWindow,&pid) || pid!=GetCurrentProcessId() ||
       GetAncestor(d.OutputWindow,GA_ROOT)!=d.OutputWindow) return false;
    wchar_t name[64]{};
    GetClassNameW(d.OutputWindow,name,64);
    if(!wcsncmp(name,L"ArenaNet",8)) return true;
    // Another class name after a game update. Overlays test with small hidden
    // windows, so ask for a real one that keeps presenting.
    if(!IsWindowVisible(d.OutputWindow) || d.BufferDesc.Width<320 || d.BufferDesc.Height<240) return false;
    if(s->candidate!=swap) { s->candidate=swap; s->candidateFrames=0; }
    return ++s->candidateFrames>=3;
}
void closing() { if(hostlink::stopVr) hostlink::stopVr(); }
// The game window is going away, on its own thread.
void destroyed() {
    if(!s->up) return;
    s->gone=s->window;
    if(GetCurrentThreadId()==s->thread) { tearDown(); log::flush(); return; }
    if(GetTickCount64()-s->lastFrame<250) {
        // The game still draws. Let that thread do it between two frames, but
        // keep answering messages it may send us meanwhile.
        ResetEvent(s->stopped);
        s->stopRequested=true;
        const auto until=GetTickCount64()+1500;
        for(uint64_t now=GetTickCount64();now<until;now=GetTickCount64()) {
            const DWORD r=MsgWaitForMultipleObjectsEx(1,&s->stopped,DWORD(until-now),QS_SENDMESSAGE,0);
            if(r!=WAIT_OBJECT_0+1) break;
            MSG m;
            PeekMessageW(&m,nullptr,0,0,PM_NOREMOVE|PM_QS_SENDMESSAGE);
        }
    }
    if(s->up) {
        // Too late to stop in good order. Windows cleans up the rest.
        if(hostlink::stopVr) hostlink::stopVr();
        if(hostlink::saveSettings) hostlink::saveSettings();
        log::line(LOGL_INFO,"The game closed before GW2VR could stop. Settings are saved.");
    }
    log::flush();
}
} // namespace

void beforePresent(IDXGISwapChain* swap,UINT flags) noexcept try {
    if(!s || !swap || (flags&DXGI_PRESENT_TEST)) return;
    if(s->stopRequested) {
        if(GetCurrentThreadId()==s->thread) { tearDown(); s->stopRequested=false; SetEvent(s->stopped); }
        return;
    }
    DXGI_SWAP_CHAIN_DESC d{};
    ComPtr<ID3D11Device> device;
    if(swap!=s->swap || !s->up) {
        const uint64_t now=GetTickCount64();
        if(s->up && now-s->lastFrame<1000 && IsWindow(s->window)) {
            // While the known picture is alive only its own window can replace it.
            if(FAILED(swap->GetDesc(&d)) || d.OutputWindow!=s->window) return;
        }
        if(FAILED(swap->GetDesc(&d)) || !gameWindow(d,swap)) return;
        if(FAILED(swap->GetDevice(IID_PPV_ARGS(&device))) || device->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0) return;
    } else {
        // The address may belong to a new object. Compare what matters.
        if(FAILED(swap->GetDesc(&d)) || FAILED(swap->GetDevice(IID_PPV_ARGS(&device)))) return;
    }
    // Good Render and the capture code belong to one thread. Leave a stray
    // frame alone, and move only when the old thread has clearly stopped.
    const bool moved=s->up && GetCurrentThreadId()!=s->thread;
    if(moved && GetTickCount64()-s->lastFrame<2000) {
        if(!s->wrongThread) log::line(LOGL_WARNING,"The game drew from another thread. Those frames are left alone.");
        s->wrongThread=true;
        return;
    }
    if(s->up && (moved || device.Get()!=s->device || d.OutputWindow!=s->window)) {
        log::line(LOGL_INFO,"The game changed its window, thread or graphics device. Starting again.");
        tearDown();
    }
    if(!s->up) bringUp(swap,device.Get(),d.OutputWindow);
    else if(swap!=s->swap) {
        // Same device, new picture. The add-on reads the table every frame,
        // Good Render keeps what it got at the start.
        log::line(LOGL_INFO,"The game replaced its swap chain.");
        s->swap=swap;
        s->api.SwapChain=swap;
        s->goodRender.restart();
    }
    if(s->lost) return;
    const auto now=GetTickCount64();
    s->lastFrame=now;
    drawFrame(swap,now);
} catch(...) { log::line(LOGL_CRITICAL,"A frame was skipped after an error."); }

void afterPresent(IDXGISwapChain* swap,HRESULT hr) noexcept {
    if(!s || !s->up || swap!=s->swap || s->lost || (hr!=DXGI_ERROR_DEVICE_REMOVED && hr!=DXGI_ERROR_DEVICE_RESET)) return;
    s->lost=true;
    if(hostlink::stopVr) hostlink::stopVr();
    log::line(LOGL_CRITICAL,"The graphics device was lost, reason %08lx. GW2VR draws nothing more on it.",
        static_cast<unsigned long>(s->device->GetDeviceRemovedReason()));
}

int start(const HostStart& info) noexcept try {
    if(info.size<sizeof(HostStart) || info.abi!=hostAbi || !info.swap || !info.game || !info.files) return HostRefused;
    if(!s) {
        auto* state=new State;
        if(!state->instance.claim()) { delete state; return HostRefused; } // another copy of GW2VR runs already
        state->game=info.game;
        state->files=info.files;
        std::error_code ec;
        fs::create_directories(state->files,ec);
        state->ini=(state->files/"windows.ini").u8string();
        state->stopped=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        s=state;
        log::open(s->files/"GW2VR.log");
        log::line(LOGL_INFO,"GW2VR " GW2VR_VERSION " starts on its own.");
        fill();
        s->mumble.open(GetCommandLineW());
        if(!s->mumble.live()) log::line(LOGL_WARNING,"The game's position data is switched off or unavailable.");
        window::onClose=&closing;
        window::onDestroy=&destroyed;
        if(hooks::init()!=MH_OK) { log::line(LOGL_CRITICAL,"The hook library could not start."); return HostRefused; }
    }
    if(hookPresent(info.swap)) return HostRunning;
    log::line(LOGL_WARNING,"The game's picture could not be reached. Trying again with the next one.");
    return HostRetry;
} catch(...) { return HostRefused; }
}

extern "C" __declspec(dllexport) int __cdecl GW2VR_Start(const gw2vr::HostStart* info) {
    return info?gw2vr::host::start(*info):gw2vr::HostRefused;
}
