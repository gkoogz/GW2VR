// A tiny add-on in place of GW2VR, linked with the real host. It records in
// which order, on which thread and with what the host calls it.
#include "../src/host/Abi.h"
#include "../src/host/HostLink.h"
#include "HostProbe.h"
#include <imgui.h>
#include <cstdio>
#include <string>
namespace {
HostProbe probe{};
AddonAPI_t* api{};
bool rendered{};
bool flag(const char* name) {
    const std::string path=std::string(api->Paths_GetAddonDirectory("GW2VR"))+"\\"+name;
    return GetFileAttributesA(path.c_str())!=INVALID_FILE_ATTRIBUTES;
}
void render() {
    if(!probe.thread) probe.thread=GetCurrentThreadId();
    if(rendered || probe.thread!=GetCurrentThreadId()) ++probe.outOfOrder;
    rendered=true;
    ++probe.render;
    probe.swap=api->SwapChain;
    if(auto gate=probe.inputGate.load()) {
        auto& io=ImGui::GetIO();
        io.WantCaptureMouse=io.WantTextInput=true;
        const auto inspect=[&] {
            auto& q=io.InputQueueCharacters;
            return HostProbe::Input{io.MouseWheel,io.MouseWheelH,q.Size,q.Size?int(q[0]):0,
                                    io.KeysDown['M'],io.MouseDown[0],probe.escapeOpen};
        };
        probe.during=inspect();
        gate(); // Deliver window messages while the menu is reading its input.
        probe.after=inspect();
    }
    if(probe.capture) ImGui::CaptureMouseFromApp(true);
    if(ImGui::IsMouseClicked(0)) ++probe.clicks;
    if(ImGui::IsMouseReleased(0)) ++probe.releases;
    probe.buttonHeld=ImGui::IsMouseDown(0);
    ImGui::SetNextWindowPos({0,0});
    ImGui::SetNextWindowSize({120,90});
    ImGui::PushStyleColor(ImGuiCol_WindowBg,{1,0,0,1});
    ImGui::Begin("probe",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoSavedSettings);
    ImGui::End();
    ImGui::PopStyleColor();
}
void post() {
    const auto* d=ImGui::GetDrawData();
    if(!rendered || probe.thread!=GetCurrentThreadId() || !d || !d->Valid || !d->TotalVtxCount) ++probe.outOfOrder;
    rendered=false;
    ++probe.post;
}
UINT message(HWND w,UINT m,WPARAM,LPARAM) {
    ++probe.messages;
    probe.last=w;
    if(m!=probeSwallowed) return 1;
    ++probe.swallowed;
    return 0;
}
void shortcut(const char*,bool released) { ++(released?probe.shortcutUp:probe.shortcutDown); }
void load(AddonAPI_t* a) {
    api=a;
    ++probe.loads;
    rendered=false;
    probe.thread=0;
    api->GUI_Register(RT_Render,render);
    api->GUI_Register(RT_PostRender,post);
    api->WndProc_Register(message);
    if(flag("crash")) *reinterpret_cast<volatile int*>(8)=1;
    api->InputBinds_RegisterWithString("probe",shortcut,"CTRL+ALT+V");
    api->GUI_RegisterCloseOnEscape("probe",&probe.escapeOpen);
    probe.sendToGame=api->WndProc_SendToGameOnly;
    gw2vr::hostlink::ownDrawing=[](bool on){if(on) ++probe.drawing;};
    gw2vr::hostlink::saveSettings=[]{++probe.saved;};
}
void unload() {
    ++probe.unloads;
    api->GUI_Deregister(render);
    api->GUI_Deregister(post);
    api->WndProc_Deregister(message);
    api->InputBinds_Deregister("probe");
    api->GUI_DeregisterCloseOnEscape("probe");
    gw2vr::hostlink::ownDrawing=nullptr;
    gw2vr::hostlink::saveSettings=nullptr;
    ImGui::SetCurrentContext(nullptr); // as GW2VR does
}
}
extern "C" AddonDefinition_t* GetAddonDef() {
    static AddonDefinition_t def{0x47575652,NEXUS_API_VERSION,"probe",{0,0,0,1},"","",load,unload,AF_None,UP_None,""};
    return &def;
}
extern "C" __declspec(dllexport) HostProbe* Probe() { return &probe; }
