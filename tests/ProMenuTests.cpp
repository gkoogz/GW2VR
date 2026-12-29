// Private ImGui context. No game window, system input, file dialog or service.
#include "VrMenu.h"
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
    settings();reminders();
    std::puts("PASS: gated Pro menu, update and activation requests, safe reminder controls.");
}
