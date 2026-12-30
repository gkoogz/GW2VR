// The parts of the host that need no desktop: the table's layout, shortcuts,
// position data, hooks shared with another add-on, and what becomes of Good
// Render when something is wrong.
#include "../src/host/GrLoader.h"
#include "../src/host/Hooks.h"
#include "../src/host/Instance.h"
#include "../src/host/Mumble.h"
#include "../src/host/Window.h"
#include "../src/host/MenuInput.h"
#include <imgui.h>
#include "HostLayout.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <thread>
using namespace gw2vr;
#define NEED(x) do { if(!(x)) { std::fprintf(stderr,"FAILED line %d: %s\n",__LINE__,#x); std::exit(1); } } while(0)
extern "C" AddonDefinition_t* GetAddonDef() { return nullptr; } // the host objects expect one
std::vector<size_t> hostLayout() { return HOST_LAYOUT; }

static void layout() {
    const auto ours=hostLayout(),older=olderLayout();
    NEED(ours.size()==older.size() && ours.size()>40);
    for(size_t i=0;i<ours.size();++i) if(ours[i]!=older[i]) { std::fprintf(stderr,"entry %zu: %zu, not %zu\n",i,ours[i],older[i]); std::exit(1); }
}
static void chords() {
    auto c=window::parseChord("CTRL+ALT+V");
    NEED(c.ctrl && c.alt && !c.shift && c.scan==MapVirtualKeyW(LOBYTE(VkKeyScanA('v')),MAPVK_VK_TO_VSC));
    c=window::parseChord("shift+q");
    NEED(c.shift && !c.ctrl && c.scan);
    NEED(!window::parseChord("").scan && !window::parseChord(nullptr).scan && !window::parseChord("CTRL+BANANA").scan);
}
// A message-only window can exercise the actual host procedure without
// taking focus, moving the pointer or posting any system input.
static void menuCamera() {
    const auto before=GetCapture();
    const auto client=CreateWindowExW(0,L"STATIC",L"",0,0,0,1,1,HWND_MESSAGE,nullptr,nullptr,nullptr);
    NEED(client);
    const auto context=ImGui::CreateContext();
    auto& io=ImGui::GetIO();
    io.IniFilename=nullptr;io.BackendPlatformName="test";io.WantCaptureMouse=true;
    window::attach(client);
    // A handler can unregister itself and replace another while delivering
    // a message. Only the following message can use the new registration.
    static constexpr UINT marker=WM_APP+42;
    static unsigned order=0;
    static const WNDPROC_CALLBACK later=[](HWND,UINT m,WPARAM,LPARAM) -> UINT {
        if(m==marker)order=order*10+2;
        return 1;
    };
    static const WNDPROC_CALLBACK first=[](HWND,UINT m,WPARAM,LPARAM) -> UINT {
        if(m==marker) {
            order=order*10+1;
            window::removeCallback(first);
            window::removeCallback(later);
            window::addCallback(later);
        }
        return 1;
    };
    const auto last=[](HWND,UINT m,WPARAM,LPARAM) -> UINT {
        if(m==marker)order=order*10+3;
        return 1;
    };
    window::addCallback(first);window::addCallback(later);window::addCallback(last);
    SendMessageW(client,marker,0,0);
    NEED(order==13);
    window::addCallback(later); // duplicate registration is a no-op
    SendMessageW(client,marker,0,0);
    NEED(order==1332);
    window::removeCallback(later);window::removeCallback(last);
    window::frameInput();window::publishInput();
    auto& menu=hostlink::settings;
    NEED(window::current()==client && menu.widget);
    menu.owner=client;menu.hover=true;
    for(int i=0;i<2;++i) {
        const UINT down=i?WM_RBUTTONDOWN:WM_LBUTTONDOWN,up=i?WM_RBUTTONUP:WM_LBUTTONUP;
        NEED(menu.widget(client,down,0,0));
        NEED(menu.buttons==(1u<<i) && !io.MouseDown[i] && GetCapture()==before);
        // The unrelated camera's down and up pass straight through.
        for(const UINT code:{WM_LBUTTONDOWN,WM_MOUSEMOVE,WM_LBUTTONUP}) {
            const MSG press{client,code,0,MAKELPARAM(7,8)};
            hostlink::cameraDispatch.mark(press);
            SendMessageW(client,code,press.wParam,press.lParam);
            NEED(!hostlink::cameraDispatch.window && menu.buttons==(1u<<i));
            NEED(!io.MouseDown[i] && !io.MouseDown[0]);
        }
        io.WantCaptureMouse=false;menu.hover=false;window::publishInput();
        NEED(menu.widget(client,up,0,0));
        NEED(!menu.buttons && GetCapture()==before);
        window::frameInput();NEED(io.MouseDown[i]);
        window::frameInput();NEED(!io.MouseDown[i]);
        NEED(!menu.widget(client,down,0,0));
        io.WantCaptureMouse=true;menu.hover=true;window::publishInput();
    }
    for(int i=0;i<2;++i) {
        NEED(menu.widget(client,WM_LBUTTONDOWN,0,0));
        NEED(menu.widget(client,WM_LBUTTONUP,0,0));
    }
    for(int i=0;i<5;++i) {window::frameInput();NEED(io.MouseDown[0]==(i==0 || i==2));}
    // A drag the game owns must not be interrupted when the overlay
    // starts demanding wheel input during it.
    io.WantCaptureMouse=false;window::publishInput();
    SendMessageW(client,WM_RBUTTONDOWN,0,0);
    io.WantCaptureMouse=true;window::publishInput();
    NEED(!menu.widget(client,WM_MOUSEWHEEL,MAKEWPARAM(0,120),0));
    NEED(!menu.widget(client,WM_RBUTTONUP,0,0));
    SendMessageW(client,WM_RBUTTONUP,0,0);
    window::frameInput();NEED(!io.MouseWheel && io.MouseDown[1]);
    window::frameInput();NEED(!io.MouseDown[1] && GetCapture()==before);
    // A manual resolution edit can be confirmed or corrected entirely
    // between two render ticks. Auto-repeat is not another physical tap.
    io.WantTextInput=true;window::publishInput();
    const auto tap=[&](WPARAM key) {
        SendMessageW(client,WM_KEYDOWN,key,1);
        SendMessageW(client,WM_KEYDOWN,key,(1L<<30)|1);
        SendMessageW(client,WM_KEYUP,key,(3LL<<30)|1);
    };
    tap(VK_RETURN);
    NEED(!io.KeysDown[VK_RETURN]);
    window::frameInput();NEED(io.KeysDown[VK_RETURN]);
    window::frameInput();NEED(!io.KeysDown[VK_RETURN]);
    tap(VK_BACK);tap(VK_BACK);
    for(int i=0;i<5;++i) {window::frameInput();NEED(io.KeysDown[VK_BACK]==(i==0 || i==2));}
    io.WantTextInput=false;window::publishInput();
    tap('A'); // A complete game tap must not reappear in the menu.
    io.WantTextInput=true;window::publishInput();
    window::frameInput();NEED(!io.KeysDown['A']);
    // No delayed UTF-16 surrogate, keyboard tap or pending click may cross a focus loss.
    tap(VK_DELETE);
    SendMessageW(client,WM_CHAR,0xd800,0);window::frameInput();
    NEED(io.KeysDown[VK_DELETE] && io.InputQueueSurrogate && menu.widget(client,WM_LBUTTONDOWN,0,0));
    tap(VK_RETURN);
    SendMessageW(client,WM_KILLFOCUS,0,0);window::frameInput();
    NEED(!io.KeysDown[VK_RETURN] && !io.KeysDown[VK_DELETE]);
    NEED(!io.InputQueueSurrogate && !io.MouseDown[0] && !menu.buttons);
    window::detach();
    NEED(!menu.active(client) && !menu.buttons && !menu.widget(client,WM_LBUTTONDOWN,0,0));
    io.BackendPlatformName=nullptr;
    ImGui::DestroyContext(context);
    DestroyWindow(client);
}
static void mumble() {
    NEED(mumbleName(L"\"C:\\Games\\Gw2-64.exe\" -provider Steam")==L"MumbleLink");
    NEED(mumbleName(L"Gw2-64.exe -mumble second -windowed")==L"second");
    NEED(mumbleName(L"Gw2-64.exe /mumble \"my link\"")==L"my link");
    NEED(mumbleName(L"Gw2-64.exe -mumble 0")==L"0");
    NEED(mumbleName(L"Gw2-64.exe -mumbler x")==L"MumbleLink" && mumbleName(L"Gw2-64.exe -mumble")==L"MumbleLink");

    alignas(8) unsigned char page[mumbleBytes]{};
    auto put=[&](size_t at,auto v){std::memcpy(page+at,&v,sizeof v);};
    Presence p;
    put(1108+80,uint32_t(77));
    put(4,uint32_t(5));
    uint32_t tick=5;
    float x=0;
    auto step=[&](uint64_t now,bool ticks,float dx){ if(ticks) put(4,++tick); x+=dx; put(8,x); p.sample(page,77,now); };
    step(1000,false,0);
    NEED(!p.gameplay); // one look tells nothing, the page may be old
    step(1016,false,0);
    NEED(!p.gameplay);
    step(1033,true,0);
    NEED(p.gameplay && !p.moving);
    step(1050,true,.05f);
    NEED(p.moving);
    step(1100,true,0);
    NEED(p.moving); // two frames without a step are still a walk
    step(1200,true,0);
    NEED(p.gameplay && !p.moving);
    step(1449,false,0);
    NEED(p.gameplay);
    step(1450,false,0);
    NEED(!p.gameplay); // loading screen
    step(1500,true,3.f);
    NEED(p.gameplay);
    put(1108+80,uint32_t(78));
    step(1510,true,1.f);
    NEED(!p.gameplay && !p.moving); // another copy of the game owns the page
    MumblePage off;
    off.open(L"Gw2-64.exe -mumble 0");
    NEED(!off.live() && off.data());
    MumblePage a,b;
    const auto own=L"Gw2-64.exe -mumble GW2VR.test."+std::to_wstring(GetCurrentProcessId());
    a.open(own.c_str());
    b.open(own.c_str());
    static_cast<char*>(a.data())[100]=42;
    NEED(a.live() && b.live() && static_cast<char*>(b.data())[100]==42);
}
static void instance() {
    Instance a,b;
    NEED(a.claim() && a.claim() && !b.claim());
    a.release();
    NEED(b.claim() && !a.claim());
    b.release();
}
static void worldDrawing() {
    namespace fs=std::filesystem;
    const auto folder=fs::current_path()/("host-unit-"+std::to_string(GetCurrentProcessId()));
    fs::create_directory(folder);
    const auto file=folder/"GoodRender.dll",marker=folder/"host.txt";
    std::ofstream(file)<<"abc";
    NEED(fileSha256(file)=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    NEED(fileSha256(folder/"absent").empty() && programIdentity().size()==17);
    AddonAPI_t api{};
    auto config=[&](const char* hash){GrLoader::Config c;c.file=file;c.marker=marker;c.sha256=hash;c.program="here";return c;};
    auto says=[](const GrLoader& g,const char* text){return g.status() && std::strstr(g.status(),text);};
    {
        GrLoader g;
        g.open(config("00"));
        NEED(says(g,"starting"));
        g.tick(&api,false,false,1000);
        NEED(g.state()==GrLoader::State::Failed && says(g,"changed") && !fs::exists(marker));
        g.stop();
    }
    const char* good="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    {
        // The right bytes that Windows cannot load. Nothing ran, so nothing counts.
        GrLoader g;
        g.open(config(good));
        g.tick(&api,false,false,1000);
        std::string text;
        std::getline(std::ifstream(marker)>>std::ws,text);
        NEED(g.state()==GrLoader::State::Failed && text=="good-render here 0");
        g.stop();
    }
    {
        std::ofstream(marker)<<"good-render here 2\n";
        GrLoader g;
        g.open(config(good));
        g.tick(&api,false,false,1000);
        NEED(says(g,"stopped the game twice"));
        std::string text;
        std::getline(std::ifstream(marker)>>std::ws,text);
        NEED(text=="good-render here 0"); // the next start tries again
        g.stop();
        std::ofstream(marker)<<"good-render before-the-update 2\n";
        GrLoader h;
        h.open(config(good));
        h.tick(&api,false,false,1000);
        NEED(!says(h,"twice")); // an updated game starts with a clean slate
        h.stop();
    }
    {
        // Another add-on brings its own copy while we still wait for that.
        auto link=good_render::open();
        GrLoader g;
        auto c=config("00");
        c.patient=true;
        g.open(std::move(c));
        g.tick(&api,true,false,1000);
        g.tick(&api,true,false,5000);
        NEED(g.state()==GrLoader::State::Waiting);
        link.block->oldest_served=link.block->newest_served=good_render::MOMENT_VERSION;
        g.tick(&api,true,false,5500);
        NEED(g.state()==GrLoader::State::Running && !g.status());
        // It serves but no world picture ever comes while the player is in the world.
        uint64_t now=5500;
        for(int i=0;i<500;++i) g.tick(&api,true,false,now+=16);
        NEED(g.state()==GrLoader::State::Failed && says(g,"has stopped"));
        for(int i=0;i<10;++i) g.tick(&api,true,true,now+=16); // the map is open, silence is normal
        NEED(g.state()==GrLoader::State::Running);
        good_render::Moment m{};
        m.moment=good_render::MOMENT_WORLD_FINISHED;
        unsigned heard=0;
        for(auto& slot:link.block->slots) if(auto call=slot.callback.load()) { call(&m); ++heard; }
        NEED(heard==1);
        // It leaves. After the same patience ours is due, and here it is not usable.
        link.block->oldest_served=link.block->newest_served=0;
        g.tick(&api,true,false,now+=16);
        NEED(g.state()==GrLoader::State::Waiting);
        g.tick(&api,true,false,now+=5001);
        NEED(g.state()==GrLoader::State::Failed && says(g,"changed"));
        g.stop();
        for(auto& slot:link.block->slots) NEED(!slot.claimed);
        good_render::close(link);
    }
    std::error_code ec;
    fs::remove_all(folder,ec);
}
namespace hooked {
using Cursor=BOOL(WINAPI*)(POINT*);
Cursor ours{},theirs{};
unsigned first{},second{},other{};
BOOL WINAPI oursFirst(POINT* p) { ++first; return ours(p); }
BOOL WINAPI oursSecond(POINT* p) { ++second; return ours(p); }
BOOL WINAPI others(POINT* p) { ++other; return theirs(p); }
}
// Another add-on with its own MinHook hooks a function after us. Whatever we
// do afterwards, its hook stays and every way still ends at the original.
static void foreignHook(const char* file) {
    using namespace hooked;
    const HMODULE dll=LoadLibraryA(file);
    NEED(dll);
    const auto hook=reinterpret_cast<int(*)(void*,void*,void**)>(GetProcAddress(dll,"OtherHook"));
    const auto turn=reinterpret_cast<int(*)(void*,bool)>(GetProcAddress(dll,"OtherSwitch"));
    const auto unhook=reinterpret_cast<int(*)(void*)>(GetProcAddress(dll,"OtherUnhook"));
    NEED(hook && turn && unhook);
    void* target=reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetCursorPos"));
    const auto call=reinterpret_cast<Cursor>(target);
    BYTE clean[16];
    std::memcpy(clean,target,sizeof clean);
    const auto untouched=[&]{return !std::memcmp(clean,target,sizeof clean);};
    const auto put=[&](BOOL(WINAPI* detour)(POINT*)){
        return hooks::create(target,reinterpret_cast<void*>(detour),reinterpret_cast<void**>(&ours))==MH_OK && hooks::enable(target)==MH_OK;
    };
    const auto take=[&]{return hooks::disable(target)==MH_OK && hooks::remove(target)==MH_OK;};
    // Calls once and tells who saw it: 1 our first hook, 2 our second, 4 theirs.
    const auto seen=[&]{
        first=second=other=0;
        POINT p;
        SetLastError(0);
        const BOOL done=call(&p);
        NEED((done || GetLastError()) && first<2 && second<2 && other<2); // a locked desktop refuses
        return first+2*second+4*other;
    };
    NEED(hooks::init()==MH_OK && hooks::init()==MH_OK);
    NEED(hooks::enable(target)==MH_ERROR_NOT_CREATED && hooks::disable(nullptr)==MH_ERROR_NOT_CREATED);
    // Alone, everything is as MinHook does it.
    NEED(put(&oursFirst) && seen()==1);
    NEED(hooks::create(target,reinterpret_cast<void*>(&oursSecond),nullptr)==MH_ERROR_ALREADY_CREATED && hooks::enable(target)==MH_ERROR_ENABLED);
    NEED(take() && seen()==0 && untouched() && hooks::remove(target)==MH_ERROR_NOT_CREATED);
    NEED(put(&oursSecond) && seen()==2);

    NEED(hook(target,reinterpret_cast<void*>(&others),reinterpret_cast<void**>(&theirs))==MH_OK && turn(target,true)==MH_OK);
    NEED(seen()==6);
    NEED(take() && seen()==4); // ours is out, theirs is not
    NEED(put(&oursFirst) && seen()==5); // and ours comes back beneath it
    NEED(hooks::disable(target)==MH_OK && seen()==4 && hooks::enable(target)==MH_OK && seen()==5);
    NEED(take() && seen()==4);
    NEED(turn(target,false)==MH_OK && seen()==0); // this writes our jump back
    NEED(turn(target,true)==MH_OK && seen()==4);
    NEED(unhook(target)==MH_OK && seen()==0);
    NEED(put(&oursSecond) && seen()==2 && take() && seen()==0 && untouched());

    // Theirs is switched off while we leave, and on again later.
    NEED(put(&oursFirst) && hook(target,reinterpret_cast<void*>(&others),reinterpret_cast<void**>(&theirs))==MH_OK);
    NEED(turn(target,true)==MH_OK && seen()==5 && turn(target,false)==MH_OK && seen()==1);
    NEED(take() && seen()==0 && untouched());
    NEED(turn(target,true)==MH_OK && seen()==4);
    NEED(put(&oursSecond) && seen()==6 && take() && seen()==4);
    NEED(unhook(target)==MH_OK && seen()==0);

    // Another function. Theirs came while ours was only prepared or between
    // two lives of ours. Neither may wipe it.
    target=reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetCaretPos"));
    NEED(target);
    const auto call2=reinterpret_cast<Cursor>(target);
    const auto seen2=[&]{first=second=other=0;POINT p;call2(&p);return first+2*second+4*other;};
    std::memcpy(clean,target,sizeof clean);
    NEED(hooks::create(target,reinterpret_cast<void*>(&oursFirst),reinterpret_cast<void**>(&ours))==MH_OK);
    NEED(hook(target,reinterpret_cast<void*>(&others),reinterpret_cast<void**>(&theirs))==MH_OK && turn(target,true)==MH_OK);
    NEED(hooks::enable(target)!=MH_OK && seen2()==4);
    NEED(hooks::remove(target)==MH_OK && seen2()==4);
    NEED(put(&oursSecond) && seen2()==6 && take() && seen2()==4);
    NEED(unhook(target)==MH_OK && seen2()==0 && untouched());
    // They came and went under ours. The bare function can be hooked again.
    NEED(put(&oursFirst) && seen2()==1);
    // Theirs is off while we look, and on again before we come back. It leads
    // to our old relay, so that must stay whole even if we get no hook.
    NEED(hook(target,reinterpret_cast<void*>(&others),reinterpret_cast<void**>(&theirs))==MH_OK && turn(target,true)==MH_OK && turn(target,false)==MH_OK);
    NEED(take() && seen2()==0 && turn(target,true)==MH_OK && seen2()==4);
    NEED(!put(&oursSecond) && seen2()==4);
    NEED(unhook(target)==MH_OK && seen2()==0);

    // Theirs is first, ours on top. They leave without looking and take our
    // jump along. No success may be reported for a hook that is never called.
    target=reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetClipCursor"));
    NEED(target);
    const auto call3=reinterpret_cast<Cursor>(target);
    const auto seen3=[&]{first=second=other=0;POINT p[2];call3(p);return first+2*second+4*other;};
    std::memcpy(clean,target,sizeof clean);
    NEED(hook(target,reinterpret_cast<void*>(&others),reinterpret_cast<void**>(&theirs))==MH_OK && turn(target,true)==MH_OK);
    NEED(put(&oursFirst) && seen3()==5);
    NEED(unhook(target)==MH_OK && seen3()==0 && untouched());
    NEED(take() && !put(&oursSecond) && seen3()==0 && untouched());
}
int main(int argc,char** argv) {
    NEED(argc==2);
    layout();chords();menuCamera();mumble();instance();foreignHook(argv[1]);worldDrawing();
    std::puts("PASS: table layout, shortcuts, position data, single instance, shared hooks and world drawing states.");
}
