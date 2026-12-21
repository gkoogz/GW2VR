#pragma once
#include "EyeResolution.h"
#include "Settings.h"
#include "imgui.h"
#include <cstdio>

namespace vr {
// Keep edits local to the menu. A single Apply publishes a resolution to the
// worker, even when the slider crossed every step or a number was pasted.
class EyeResolutionControl {
    bool editing_{}, manual_{};
    float scale_{};
    char text_[16]{};

    void writeSide(unsigned n) {
        if(n) std::snprintf(text_,sizeof(text_),"%u",n);
        else text_[0]=0;
    }
    unsigned readSide() const {
        unsigned n=0;
        for(const char* p=text_;*p;++p) {
            if(*p<'0' || *p>'9') return 0;
            n=10*n+unsigned(*p-'0');
            if(n>maxEyeSide) return 0;
        }
        return n>=minCustomSide ? n : 0;
    }
    static void sizeText(const char* label,const EyeSizePair& size,ImVec4 color) {
        const auto& l=size.eye[0];
        const auto& r=size.eye[1];
        if(l==r) ImGui::TextColored(color,"%s  %u x %u per eye",label,l.width,l.height);
        else ImGui::TextColored(color,"%s  L %u x %u   R %u x %u",label,l.width,l.height,r.width,r.height);
    }
public:
    void cancel() { editing_=false; }

    bool draw(Settings& settings,const EyeLimits& limits,const EyeSizePair& submitted,
              bool projecting,bool failed) {
        const ImVec4 mint{.40f,.88f,.78f,1.f},amber{1.f,.71f,.39f,1.f};
        if(!editing_) {
            manual_=settings.eyePixels!=0;
            scale_=settings.renderScale;
            writeSide(manual_ ? settings.eyePixels : limits.resolve(scale_).eye[0].width);
        }
        ImGui::TextUnformatted("Eye resolution");
        if(projecting && submitted.eye[0].valid()) {
            ImGui::SameLine();
            if(ImGui::GetContentRegionAvail().x<ImGui::GetFontSize()*13.f ||
               submitted.eye[0]!=submitted.eye[1]) ImGui::NewLine();
            sizeText("Now",submitted,mint);
        }
        if(limits.known()) {
            const EyeSizePair base{{limits.recommended[0],limits.recommended[1]}};
            sizeText("OpenXR 100%",base,ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            if(ImGui::IsItemHovered())
                ImGui::SetTooltip("The runtime accounts for the headset lenses.\nIts recommended image can be larger than the display.");
        } else ImGui::TextDisabled("Start VR to see the OpenXR size.");

        const float inputX=ImGui::GetCursorPosX()+ImGui::GetFrameHeight()+
                           ImGui::CalcTextSize("Custom").x+2*ImGui::GetStyle().ItemInnerSpacing.x;
        int step=std::clamp(int(std::lround(scale_*100/eyeStepPercent)),minEyeStep,maxEyeStep);
        const bool dimScale=manual_;
        if(dimScale) ImGui::PushStyleVar(ImGuiStyleVar_Alpha,ImGui::GetStyle().Alpha*.65f);
        bool setScale=ImGui::RadioButton("Scale",!manual_) && manual_;
        ImGui::SameLine(inputX);
        ImGui::SetNextItemWidth(-ImGui::CalcTextSize("200%").x-ImGui::GetStyle().ItemSpacing.x);
        setScale |= ImGui::SliderInt("##EyeScale",&step,minEyeStep,maxEyeStep,"",
                                     ImGuiSliderFlags_NoInput|ImGuiSliderFlags_AlwaysClamp);
        setScale |= ImGui::IsItemActivated() && (manual_ || float(step*eyeStepPercent)/100.f!=scale_);
        if(setScale) {
            editing_=true;
            manual_=false;
            scale_=float(step*eyeStepPercent)/100.f;
            writeSide(limits.resolve(scale_).eye[0].width);
        }
        if(ImGui::IsItemHovered())
            ImGui::SetTooltip("50%% to 200%% in 5%% steps. Scales width and height.\n200%% requests four times as many pixels as 100%%.");
        ImGui::SameLine();
        ImGui::Text("%.0f%%",scale_*100.f);
        if(dimScale) ImGui::PopStyleVar();

        if(ImGui::RadioButton("Custom",manual_) && !manual_) {
            editing_=manual_=true;
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SameLine(inputX);
        ImGui::SetNextItemWidth(ImGui::GetFontSize()*5.f);
        const bool enter=ImGui::InputTextWithHint("##EyePixels","Pixels",text_,sizeof(text_),
            ImGuiInputTextFlags_AutoSelectAll|ImGuiInputTextFlags_CharsDecimal|
            ImGuiInputTextFlags_CharsNoBlank|ImGuiInputTextFlags_EnterReturnsTrue);
        if(ImGui::IsItemEdited() || enter) editing_=manual_=true;
        const unsigned side=manual_ ? readSide() : 0;
        ImGui::SameLine();
        const auto rec=limits.recommended[0];
        if(side && rec.valid() && rec.width==rec.height && rec==limits.recommended[1])
            ImGui::Text("px per side (%.1f%%)",100.*side/rec.width);
        else ImGui::TextUnformatted("px per side");

        const bool valid=!manual_ || side!=0;
        const auto request=limits.resolve(scale_,side);
        if(!valid) ImGui::TextColored(amber,"Enter %u to %u pixels.",minCustomSide,maxEyeSide);
        else if(projecting && failed && !editing_)
            ImGui::TextColored(amber,"Resize failed. Choose a smaller size.");
        else if(request.limited) sizeText("Limit",request,amber);
        else if(request.eye[0].valid() && (!projecting || editing_ || !request.sameSize(submitted)))
            sizeText(editing_ ? "Preview" : "Selected",request,mint);

        if(!editing_) return false;
        if(valid && (ImGui::Button("Apply resolution") || enter)) {
            settings.eyePixels=side;
            settings.renderScale=scale_;
            cancel();
            return true;
        }
        if(valid) ImGui::SameLine();
        if(ImGui::Button("Cancel##EyeSize")) cancel();
        return false;
    }
};
}
