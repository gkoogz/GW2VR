// Optional, separate Nexus test target. Never link this panel into the
// real add-on, the standalone host or the installer.
#include "WalkGuard.h"
#include "imgui.h"
#include <initializer_list>

namespace {
AddonAPI_t* host{};
trial::WalkGuard guard;
trial::Avatar start;
using Count=int(*)();
Count framesLeft() {
    // The standalone loader keeps its add-on loaded for the process lifetime.
    const HMODULE rig=GetModuleHandleW(L"GW2VR.dll");
    return rig?reinterpret_cast<Count>(GetProcAddress(rig,"GW2VRRigRemainingPairs")):nullptr;
}
void panel() {
    static const auto remaining=framesLeft();
    if(!remaining) return;
    const auto* link=static_cast<const NexusLinkData_t*>(host->DataLink_Get(DL_NEXUS_LINK));
    const auto& io=ImGui::GetIO();
    const auto now=GetTickCount64();
    trial::Avatar avatar;
    const bool game=link && link->IsGameplay && avatar.read(host);
    const bool free=game && !link->IsMoving && !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt &&
        !io.KeySuper && !io.KeyShift;
    const int frames=remaining();
    const bool ready=guard.ready(now,avatar,free,frames);
    if(!game) {start={};return;}
    if(!start.tick) start=avatar;
    ImGui::SetNextWindowPos({26,228},ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(.95f);
    if(ImGui::Begin("GW2VR motion test###GW2VRMotion",nullptr,ImGuiWindowFlags_NoDecoration|
        ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoSavedSettings|
        ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoNav)) {
        ImGui::TextColored({.37f,.98f,.84f,1},"Lion's Arch   /   test rig   /   %.2f m",avatar.moved(start));
        ImGui::TextUnformatted("Check the path. One move per recording.");
        if(!ready) ImGui::TextUnformatted("Waiting for stationary play on foot.");
        else if(!frames) ImGui::TextUnformatted("Start an exact recording to enable a move.");
        else ImGui::Text("%d pairs left",frames);
        for(auto key:{GB_MoveForward,GB_MoveBackward,GB_MoveLeft,GB_MoveRight}) {
            const char* title=key==GB_MoveForward?"Forward":key==GB_MoveBackward?"Back":
                              key==GB_MoveLeft?"Left":"Right";
            ImGui::TextUnformatted(title);
            ImGui::PushID(static_cast<int>(key));
            const bool bound=host->GameBinds_IsBound(key);
            for(int ms:{500,1200}) {
                ImGui::SameLine(ms==500?90.f:0.f);
                const bool available=ready && bound && frames>=ms*90/1000+20;
                if(!available) ImGui::PushStyleVar(ImGuiStyleVar_Alpha,.38f);
                if(ImGui::Button(ms==500?"0.5 s":"1.2 s",{84,34}) && available &&
                   guard.click(host,now,avatar,free,remaining(),key,ms)) {
                    start=avatar;
                    if(const HMODULE rig=GetModuleHandleW(L"GW2VR.dll")) {
                        const auto resume=reinterpret_cast<void(*)()>(GetProcAddress(rig,"GW2VRRigResumeView"));
                        if(resume)resume();
                    }
                }
                if(!available) ImGui::PopStyleVar();
            }
            if(!bound) {ImGui::SameLine();ImGui::TextUnformatted("Unbound");}
            ImGui::PopID();
        }
    }
    ImGui::End();
}
void load(AddonAPI_t* api) {
    if(!api || !api->DataLink_Get || !api->GUI_Register || !api->GUI_Deregister ||
       !api->ImguiContext || !api->ImguiMalloc || !api->ImguiFree ||
       !api->GameBinds_IsBound || !api->GameBinds_InvokeAsync || !framesLeft())return;
    host=api;
    ImGui::SetCurrentContext(static_cast<ImGuiContext*>(api->ImguiContext));
    ImGui::SetAllocatorFunctions(reinterpret_cast<void*(*)(size_t,void*)>(api->ImguiMalloc),
                                reinterpret_cast<void(*)(void*,void*)>(api->ImguiFree));
    host->GUI_Register(RT_Render,panel);
}
void unload() {
    if(!host) return;
    host->GUI_Deregister(panel);
    ImGui::SetCurrentContext(nullptr);
    host=nullptr;
}
}
extern "C" __declspec(dllexport) AddonDefinition_t* GetAddonDef() {
    static AddonDefinition_t def{
        0x47565257,NEXUS_API_VERSION,"GW2VR motion test",{0,1,0,0},"GW2VR",
        "One attended press for a desk rig recording in Lion's Arch.",
        load,unload,AF_DisableHotloading,UP_None,nullptr
    };
    return &def;
}
