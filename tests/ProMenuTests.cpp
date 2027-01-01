// Private ImGui context. No game window, system input, file dialog or service.
#include "VrMenu.h"
#include "Brand.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

namespace {
using namespace vr;
using pro::Action;
constexpr const char* title="GW2 VR";
constexpr const char* card="##GW2VRPro";
constexpr const char* page="Update / Pro Mode";
void require(bool ok,const char* why) {
    if(!ok) {std::fprintf(stderr,"FAILED: %s\n",why);std::exit(1);}
}

struct Desk {
    VrMenu menu;
    MenuView view;
    MenuWish wish;
    Settings settings;
    Hotkeys keys;
    bool open=true;
    Desk() {
        ImGui::CreateContext();
        auto& io=ImGui::GetIO();
        io.IniFilename=nullptr;
        io.DisplaySize={1920,1080};
        io.DeltaTime=1.f/60;
        unsigned char* pixels;
        int w,h;
        io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);
        view.title="Ready";
        settle();
    }
    ~Desk() {ImGui::DestroyContext();}
    void frame() {
        wish={};
        ImGui::NewFrame();
        if(open)menu.window(open,settings,view,keys,wish);
        else {menu.closed(keys);menu.reminder(view,wish);}
        ImGui::Render();
        require(!wish.changed && !wish.start && !wish.stop && !wish.toggle && !wish.windows &&
                !wish.restore && !wish.recenter && wish.mode<0,"Pro UI changed a normal control");
    }
    void settle() {for(unsigned i=0;i<6;++i)frame();}
    ImGuiTabBar* tabs() {
        auto* root=ImGui::FindWindowByName(title);
        require(root && root->Active,"Settings is missing");
        auto* bar=ImGui::GetCurrentContext()->TabBars.GetByKey(ImHashStr("##Tabs",0,root->ID));
        require(bar!=nullptr,"Settings tabs are missing");
        return bar;
    }
    bool point(const char* name,std::initializer_list<const char*> path) {
        auto* window=ImGui::FindWindowByName(name);
        require(window && window->Active,"The requested window isn't visible");
        auto id=window->ID;
        for(const auto* part:path)id=ImHashStr(part,0,id);
        auto& io=ImGui::GetIO();
        for(float y=3;y<window->Size.y;y+=7)for(float x=4;x<window->Size.x;x+=16) {
            io.MousePos={window->Pos.x+x,window->Pos.y+y};
            frame();
            if(ImGui::GetCurrentContext()->HoveredId==id)return true;
        }
        return false;
    }
    void click(const char* name,std::initializer_list<const char*> path,Action expected) {
        require(point(name,path),"The requested button isn't reachable");
        auto& io=ImGui::GetIO();
        io.MouseDown[0]=true;frame();
        io.MouseDown[0]=false;frame();
        require(wish.pro==expected,"Wrong menu action");
        io.MousePos={-1,-1};
    }
};

void branding() {
    Desk d;
    auto& v=d.view.pro;
    auto& io=ImGui::GetIO();
    auto& style=ImGui::GetStyle();
    style.WindowTitleAlign={1,.75f}; // an external host can right-align its titles
    const auto pad=style.FramePadding;
    auto* w=ImGui::FindWindowByName(title);
    require(w && w->Active,"Missing branded window");
    const auto id=w->ID;
    v.preview=true;
    d.settle();
    const auto size=w->Size;
    for(auto access:{pro::Access::Unknown,pro::Access::Free,pro::Access::Existing,
                     pro::Access::ProForever,pro::Access::Free,pro::Access::ProForever}) {
        v.access=access;
        d.frame();
        require(w->ID==id && w->Active && w->Size.x==size.x && w->Size.y==size.y,"Brand moved a control");
        require(style.FramePadding.x==pad.x && style.FramePadding.y==pad.y &&
                style.WindowTitleAlign.x==1 && style.WindowTitleAlign.y==.75f,"Brand changed the host style");
        float last=0,first=io.DisplaySize.x;
        int game=0,cyan=0,gold=0,dark=0;
        for(const auto& vertex:w->DrawList->VtxBuffer) {
            const auto c=vertex.col;
            if(c==brand::gameColor || c==brand::vrColor) {
                last=std::max(last,vertex.pos.x);
                game+=c==brand::gameColor;cyan+=c==brand::vrColor;
            } else if(c==brand::plateColor || c==brand::lettersColor) {
                first=std::min(first,vertex.pos.x);
                gold+=c==brand::plateColor;dark+=c==brand::lettersColor;
            } else continue;
            require(vertex.pos.x>w->Pos.x && vertex.pos.x<w->Pos.x+w->Size.x-3*io.Fonts->Fonts[0]->FontSize &&
                    vertex.pos.y>w->Pos.y && vertex.pos.y<w->InnerRect.Min.y,"Wordmark escaped the title bar");
        }
        require(game && cyan && last<first,"Missing wordmark or overlapping tag");
        if(access==pro::Access::ProForever)require(gold && dark,"License did not display the whole tag");
        else require(!gold && !dark,"Preview or legacy access claimed Pro Forever");
    }
    const auto pos=w->Pos;
    io.MousePos={pos.x+35,pos.y+14};d.frame();
    io.MouseDown[0]=true;d.frame();
    io.MousePos.x+=26;io.MousePos.y+=18;d.frame();
    io.MouseDown[0]=false;d.frame();
    require(w->Pos.x==pos.x+26 && w->Pos.y==pos.y+18,"Dragging the logo no longer moves the window");
    d.click(title,{"#CLOSE"},Action::None);
    require(!d.open,"The close button was covered");
}

void launchers() {
    Desk d;
    auto& io=ImGui::GetIO();
    const IconRect icon{20,30,38,38};
    const auto draw=[&] {
        MenuWish wish{};
        ImGui::NewFrame();
        d.menu.icon(icon,1,false,d.settings,d.view,wish);
        d.menu.quick(icon,d.settings,d.view,wish);
        ImGui::Render();
        require(!wish.toggle && !wish.changed && !wish.start && wish.pro==Action::None,"Launcher took action on hover");
    };
    const auto check=[](ImGuiWindow* w,bool gold) {
        require(w && w->Active && !w->Hidden,"Launcher surface missing");
        bool word=false,vr=false,badge=false;
        for(const auto& v:w->DrawList->VtxBuffer) {
            word|=v.col==brand::gameColor;
            vr|=v.col==brand::vrColor;
            badge|=v.col==brand::plateColor;
        }
        require(word && vr && badge==gold,"Incorrect launcher artwork or entitlement");
    };
    const auto headset=[](bool lit) {
        const auto* w=ImGui::FindWindowByName("##GW2VRIcon");
        require(w && w->Active && !w->Hidden,"Headset launcher missing");
        bool body=false,outline=false;
        for(const auto& v:w->DrawList->VtxBuffer) {
            body|=v.col==(lit?IM_COL32(250,244,214,255):IM_COL32(190,186,158,245));
            outline|=v.col==IM_COL32(18,20,20,235);
            require(v.col!=brand::vrColor && v.col!=brand::plateColor,"Brand covered the headset icon");
        }
        require(body && outline,"Original headset shading or hover state missing");
    };
    io.MousePos={200,300};
    for(int i=0;i<3;++i)draw();
    headset(false);
    io.MousePos={39,49};
    d.view.pro.access=pro::Access::ProForever;
    for(int i=0;i<5;++i)draw();
    headset(true);
    check(ImGui::FindWindowByName("##GW2VRQuick"),true);
    ImGuiWindow* tip=nullptr;
    for(auto* w:ImGui::GetCurrentContext()->Windows)
        if(w->Active && !w->Hidden && (w->Flags&ImGuiWindowFlags_Tooltip))tip=w;
    check(tip,true);
    io.MouseDown[1]=true;draw();
    io.MouseDown[1]=false;draw();draw();draw();
    auto& stack=ImGui::GetCurrentContext()->OpenPopupStack;
    require(stack.Size==1,"Right-click menu was lost");
    check(stack[0].Window,true);
    d.view.pro.access=pro::Access::Free;draw();draw();
    require(stack.Size==1,"Changing a badge closed the context menu");
    check(stack[0].Window,false);
    check(ImGui::FindWindowByName("##GW2VRQuick"),false);
}

void settings() {
    Desk d;
    auto& v=d.view.pro;
    require(d.tabs()->Tabs.Size==6,"Disabled mode changed the tab list");
    v.preview=true;v.canActivate=true;v.access=pro::Access::Free;
    v.installed={0,9,51,25};
    d.settle();
    d.click(title,{"##Tabs",page},Action::None);
    d.settle();
    require(d.tabs()->SelectedTabId==ImHashStr(page,0,d.tabs()->ID),"Cannot select Pro tab");
    require(!d.point(title,{"##Tabs",page,"Get Pro Forever"}),"Preview offered to sell Pro");
    d.click(title,{"##Tabs",page,"Activate from file..."},Action::Activate);
    v.activation=pro::Activation::Unsigned;
    d.settle();
    d.click(title,{"##Tabs",page,"Activate from file..."},Action::Activate);
    v.activation=pro::Activation::Invalid;v.canCheck=true;
    d.settle();
    d.click(title,{"##Tabs",page,"Check for updates"},Action::CheckUpdate);
    v.latest={0,9,51,26};v.update=pro::Update::Available;v.canInstall=true;
    d.settle();
    d.click(title,{"##Tabs",page,"Install when I exit GW2"},Action::InstallOnExit);
    v.update=pro::Update::Unverified;
    d.settle();
    require(!d.point(title,{"##Tabs",page,"Install when I exit GW2"}),"Offered an unverified update");
    v.preview=false;v.platformApproved=v.signedLicensing=v.canPurchase=true;
    v.activation=pro::Activation::Idle;
    d.settle();
    d.click(title,{"##Tabs",page,"Get Pro Forever"},Action::Purchase);
    v.access=pro::Access::Existing;
    d.settle();
    require(!d.point(title,{"##Tabs",page,"Get Pro Forever"}),"Asked an existing user to pay");
    v.access=pro::Access::ProForever;
    d.settle();
    require(!d.point(title,{"##Tabs",page,"Activate from file..."}),"Asked an owner to reactivate");
    v={};v.canCheck=true;
    d.settle();
    d.click(title,{"##Tabs","Update"},Action::None);
    d.settle();
    d.click(title,{"##Tabs","Update","Check for updates"},Action::CheckUpdate);
}
void reminders() {
    Desk d;
    auto& v=d.view.pro;
    v.reminder=true;
    d.open=false;d.settle();
    require(!ImGui::FindWindowByName(card),"Hidden release showed a prompt");
    v.access=pro::Access::Free;
    v.platformApproved=v.signedLicensing=v.canPurchase=v.canActivate=true;
    d.settle();
    auto* window=ImGui::FindWindowByName(card);
    require(window && window->Active && (window->Flags&ImGuiWindowFlags_NoFocusOnAppearing) &&
            (window->Flags&ImGuiWindowFlags_NoSavedSettings) && !ImGui::GetIO().WantTextInput &&
            window!=ImGui::GetCurrentContext()->NavWindow,"Reminder took focus");
    d.click(card,{"Dismiss"},Action::Dismiss);
    v.reminder=false;d.settle();
    require(!window->Active && !d.open,"Dismiss opened Settings");
    v.reminder=true;d.settle();
    d.click(card,{"Details"},Action::Details);
    v.reminder=false;d.open=true;d.settle();
    require(!window->Active && d.tabs()->SelectedTabId==ImHashStr(page,0,d.tabs()->ID),
            "Details did not open the requested page");

    auto& io=ImGui::GetIO();
    io.DisplaySize={1024,600};io.FontGlobalScale=1.5f;
    d.settle();
    auto* root=ImGui::FindWindowByName(title);
    require(root && root->Pos.x>=0 && root->Pos.y>=0 && root->Pos.x+root->Size.x<=io.DisplaySize.x &&
            root->Pos.y+root->Size.y<=io.DisplaySize.y && root->ScrollMax.x<=2,"Settings clipped");
    for(const auto& tab:d.tabs()->Tabs)
        require(tab.Width+1>=tab.ContentWidth,"A tab title was cut off");
    v.access=pro::Access::ProForever;v.reminder=true;
    d.open=false;d.settle();
    require(!window->Active,"A stale reminder reached an owner");
}
} // namespace

int main() {
    branding();launchers();settings();reminders();
    std::puts("PASS: gated Pro menu, update and activation requests, safe reminder controls.");
}
