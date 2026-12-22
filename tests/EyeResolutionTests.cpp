// Exercise the actual widgets in an isolated ImGui context. No OS window,
// real mouse or keyboard, game, headset or user preference file is involved.
#include "EyeResolutionControl.h"
#include "imgui_internal.h"
#include <windows.h>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {
using namespace vr;
void expect(bool ok,const char* message) {
    if(!ok) throw std::runtime_error(message);
}
EyeLimits frameLimits() {
    return {{{3036,3036},{3036,3036}},{{8192,8192},{8192,8192}}};
}

void persistence() {
    const auto path=std::filesystem::current_path()/("eye-test-"+std::to_string(GetCurrentProcessId())+".txt");
    {std::ofstream(path)<<"3\n2.8 2 -0.1 1 0 0.25 5\n1 2 0.65 1\n1 0 1 1 2 15.3 9.2 1 0 1 1 100 1\n";}
    auto s=Settings::read(path);
    expect(!s.eyePixels && s.renderScale==.65f && s.detail==2 && s.worldScale==2,"legacy v3 preferences");
    expect(s.gameHud && s.worldLabels && s.hudSize==100 && s.skillDrop==58.5f && s.hudCurve==100.f && s.nameSize==100.f,
           "Missing HUD defaults for existing profiles");
    s.gameHud=false;s.worldLabels=true;s.hudSize=83.f;s.skillDrop=54.f;s.hudCurve=47.f;s.nameSize=170.f;
    for(int pct=50;pct<=200;pct+=5) {
        s.renderScale=float(pct)/100;
        expect(s.write(path),"save scale");
        s=Settings::read(path);
        const auto pair=frameLimits().resolve(s.renderScale);
        const auto side=unsigned(3036*pct/100);
        expect(!s.eyePixels && !pair.limited && pair.eye[0]==EyeExtent{side,side} &&
            pair.eye[0]==pair.eye[1],"slider scale did not round trip");
    }
    expect(!s.gameHud && s.worldLabels && s.hudSize==83.f && s.skillDrop==54.f && s.hudCurve==47.f && s.nameSize==170.f,
           "HUD settings changed during resolution adjustment");
    s.gameHud=true;s.worldLabels=false;
    s.eyePixels=2161;
    expect(s.write(path),"save custom square");
    s=Settings::read(path);
    std::filesystem::remove(path);
    expect(s.eyePixels==2161 && s.renderScale==2.f && s.worldScale==2.f && s.detail==2,"lost exact custom side");
    expect(s.gameHud && !s.worldLabels && s.hudSize==83.f && s.skillDrop==54.f && s.hudCurve==47.f,"HUD toggles coupled");
    expect(s.nameSize==170.f,"Nameplate size did not persist");
    auto limits=frameLimits();
    expect(limits.resolve(.65f).eye[0]==EyeExtent{1973,1973},"existing Frame size");
    expect(limits.resolve(2.f).eye[0]==EyeExtent{6072,6072},"200% size");
    expect(limits.resolve(1.f,s.eyePixels).eye[0]==EyeExtent{2161,2161},"custom rounded");
    limits.maximum[1].height=3000;
    auto clamped=limits.resolve(2.f,4000);
    expect(clamped.limited && clamped.eye[0]==EyeExtent{3000,3000} && clamped.eye[0]==clamped.eye[1],"both eyes must fit");
    limits.recommended[1]={2000,1700};
    clamped=limits.resolve(2.f);
    expect(clamped.limited && clamped.eye[1]==EyeExtent{4000,3000},"runtime limit");
    expect(limits.resolve(.7f).eye[1]==EyeExtent{1400,1190},"rectangular recommendation");
    s.eyePixels=UINT_MAX;
    s.renderScale=4.f;
    s.clamp();
    expect(!s.eyePixels && s.renderScale==2.f,"invalid resolution");
}

struct Menu {
    EyeResolutionControl control;
    EyeLimits limits=frameLimits();
    Settings settings;
    int changes{};
    float width=338;
    ImGuiIO& io=ImGui::GetIO();

    void frame() {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0,0});
        ImGui::SetNextWindowSize({width,240});
        ImGui::Begin("Test",nullptr,ImGuiWindowFlags_NoTitleBar);
        changes+=control.draw(settings,limits,limits.resolve(.65f),limits.known(),false);
        ImGui::End();
        ImGui::Render();
        expect(ImGui::GetDrawData()->TotalVtxCount>0,"resolution widget missing");
    }
    ImVec2 find(const char* name) {
        const auto id=ImGui::FindWindowByName("Test")->GetIDNoKeepAlive(name);
        for(float y=8;y<213;y+=6) for(float x=16;x<width;x+=32) {
            io.MousePos={x,y};
            frame();
            if(ImGui::GetCurrentContext()->HoveredId==id) return io.MousePos;
        }
        throw std::runtime_error(name);
    }
    void click(const char* name) {
        find(name);
        io.MouseDown[0]=true;frame();
        io.MouseDown[0]=false;frame();
    }
    void submit(const char* digits) {
        click("##EyePixels");
        io.AddInputCharactersUTF8(digits);
        frame();
        io.KeysDown[13]=true;frame();
        io.KeysDown[13]=false;frame();
    }
    void sliders() {
        settings.renderScale=.65f;
        frame();frame();
        const auto mid=find("##EyeScale");
        const auto id=ImGui::GetCurrentContext()->HoveredId;
        const auto edge=[&](float direction) {
            io.MousePos=mid;
            do {
                io.MousePos.x+=direction;frame();
            } while(ImGui::GetCurrentContext()->HoveredId==id && io.MousePos.x>0 && io.MousePos.x<width);
            return io.MousePos.x;
        };
        const float margin=2+ImGui::GetStyle().GrabMinSize*.5f;
        const float left=edge(-1)+1+margin,right=edge(1)-margin;
        expect(right-left>120,"slider unusable at minimum window size");
        for(int pct=50;pct<=200;pct+=5) {
            const int before=changes;
            io.MousePos={right,mid.y};frame();
            io.MouseDown[0]=true;frame();
            // Traverse ticks with the pointer held. Nothing is sent until Apply.
            io.MousePos.x=left;frame();
            io.MousePos.x=left+(right-left)*(pct-50)/150.f;frame();
            io.MouseDown[0]=false;frame();
            expect(changes==before,"resized during drag");
            click("Apply resolution");
            expect(changes==before+1 && !settings.eyePixels &&
                settings.renderScale==float(pct)/100,"wrong tick");
        }
        submit("2160");
        expect(settings.eyePixels==2160 && changes==32,"custom Enter");
        submit("8193");
        expect(settings.eyePixels==2160 && changes==32,"invalid size changed settings");
        click("Cancel##EyeSize");
        expect(changes==32,"cancel changed size");
        click("Scale");
        click("Apply resolution");
        expect(!settings.eyePixels && changes==33,"could not return to scale");
        limits={};
        submit("1927");
        expect(changes==34 && settings.eyePixels==1927,"custom entry before connecting");
        limits=frameLimits();
        frame();
        expect(changes==34 && settings.eyePixels==1927,"connection overwrote custom");
    }
};
}

int main() try {
    persistence();
    ImGui::CreateContext();
    auto& io=ImGui::GetIO();
    io.IniFilename=io.LogFilename=nullptr;
    io.DisplaySize={800,600};
    io.KeyMap[ImGuiKey_Enter]=13;
    unsigned char* pixels{}; int w{},h{};
    io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);
    Menu menu;menu.sliders();
    ImGui::DestroyContext();
    std::puts("PASS: 31 actual slider ticks, single apply, custom square, validation, undo, offline entry, v3 and runtime limits.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Eye resolution: %s\n",e.what());
    return 1;
}
