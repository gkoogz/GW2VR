#pragma once
#include "LensBands.h"
#include "LiveSwitch.h"
#include <openxr/openxr.h>
#include <algorithm>
#include <cstring>
#include <vector>

namespace vr {
namespace switches {
// On: headset software that gives no visible mesh for a lens is also asked
// for the outline and the hidden mesh, and the corners are cut from whichever
// it gives. Off: only the visible mesh, as before. Read when a mesh is
// fetched (session start, or after the runtime says the mask changed).
inline LiveSwitch lensForms{"lens-forms"};
}
// Owned by the OpenXR thread. A runtime can change either view's mesh
// during a session. Forget that view before trying to fetch it again.
class XrVisibility {
    struct View {
        std::vector<XrVector2f> points;
        std::vector<uint32_t> triangles;
        XrFovf fov{};
        LensBands bands;
        LensReport::Kind kind{};
        bool fetched{},projected{},forms{};
        LensReport report;
    } eye_[2];
    PFN_xrGetVisibilityMaskKHR read_{};
    // One form of the mask into the view. Returns its result; the number of
    // points the runtime named goes to the report either way.
    LensReport::Result read(View& view,XrSession session,unsigned index,LensReport::Kind kind) noexcept {
        constexpr XrVisibilityMaskTypeKHR types[]{XR_VISIBILITY_MASK_TYPE_VISIBLE_TRIANGLE_MESH_KHR,
            XR_VISIBILITY_MASK_TYPE_LINE_LOOP_KHR,XR_VISIBILITY_MASK_TYPE_HIDDEN_TRIANGLE_MESH_KHR};
        constexpr auto stereo=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        const auto type=types[kind];
        XrVisibilityMaskKHR mask{XR_TYPE_VISIBILITY_MASK_KHR};
        view.points.clear();view.triangles.clear();
        view.report.given[kind]=0;
        if(read_(session,stereo,index,type,&mask)!=XR_SUCCESS)return LensReport::Failed;
        view.report.given[kind]=uint16_t(std::min<uint32_t>(mask.vertexCountOutput,LensReport::notAsked-1));
        // An outline may come as points in order, without a list of its own.
        const bool loop=kind==LensReport::Outline;
        if(!mask.vertexCountOutput || (!mask.indexCountOutput && !loop))return LensReport::Empty;
        if(mask.vertexCountOutput>8192 || mask.indexCountOutput>(loop?16383u:49152u))return LensReport::TooLarge;
        try {
            view.points.resize(mask.vertexCountOutput);
            view.triangles.resize(mask.indexCountOutput);
            mask.vertexCapacityInput=mask.vertexCountOutput;
            mask.indexCapacityInput=mask.indexCountOutput;
            mask.vertices=view.points.data();
            mask.indices=view.triangles.data();
            if(read_(session,stereo,index,type,&mask)!=XR_SUCCESS ||
               mask.vertexCountOutput!=mask.vertexCapacityInput || mask.indexCountOutput!=mask.indexCapacityInput){
                view.points.clear();view.triangles.clear();
                return LensReport::Failed;
            }
            if(loop) {
                // Each edge of the outline as a triangle without area: the
                // cover of a row is the span of the outline's edges in it.
                auto order=std::move(view.triangles);
                if(order.empty()) for(uint32_t i=0;i<mask.vertexCountOutput;i++) order.push_back(i);
                if(order.size()<3){view.points.clear();view.triangles.clear();return LensReport::Empty;}
                view.triangles.clear();
                view.triangles.reserve(3*order.size());
                for(size_t i=0;i<order.size();i++) {
                    const uint32_t next=order[(i+1)%order.size()];
                    view.triangles.insert(view.triangles.end(),{order[i],next,next});
                }
            }
        } catch(...) {view.points.clear();view.triangles.clear();return LensReport::Failed;}
        view.kind=kind;
        return LensReport::Waiting; // read; forEye decides whether it is used
    }
    // The visible mesh first, as always. Headset software that gives none
    // (the owner's reports "empty") is asked for the outline and then for the
    // hidden mesh: the standard offers all three forms of the same answer.
    void fetch(View& view,XrSession session,unsigned index) noexcept {
        view.fetched=true;
        view.forms=switches::lensForms.on();
        view.report={LensReport::Failed};
        const auto first=read(view,session,index,LensReport::Visible);
        if(!view.points.empty() || !switches::lensForms.on()){view.report.result=first;return;}
        for(auto kind:{LensReport::Outline,LensReport::Hidden}) {
            read(view,session,index,kind);
            if(!view.points.empty())break;
        }
        view.report.result=first;
    }
public:
    static bool available(PFN_xrEnumerateInstanceExtensionProperties enumerate) noexcept {
        uint32_t count{};
        if(!enumerate || enumerate(nullptr,0,&count,nullptr)!=XR_SUCCESS || !count || count>4096)return false;
        try {
            std::vector<XrExtensionProperties> props(count,{XR_TYPE_EXTENSION_PROPERTIES});
            if(enumerate(nullptr,count,&count,props.data())!=XR_SUCCESS)return false;
            for(const auto& p:props)
                if(!std::strcmp(p.extensionName,XR_KHR_VISIBILITY_MASK_EXTENSION_NAME))return true;
        } catch(...) {}
        return false;
    }
    void bind(PFN_xrGetVisibilityMaskKHR read) noexcept {read_=read;eye_[0]={};eye_[1]={};}
    void invalidate(unsigned index) noexcept {if(index<2)eye_[index]={};}
    const LensBands* forEye(XrSession session,unsigned index,const XrFovf& fov) noexcept {
        if(!read_ || index>=2 || !session)return nullptr;
        auto& v=eye_[index];
        // The switch for the other forms is flipped while the session runs:
        // ask the headset software again, so that the trim made from an
        // outline or a hidden mesh goes and comes back in the same minute.
        if(v.fetched && v.forms!=switches::lensForms.on())v={};
        if(!v.fetched)fetch(v,session,index);
        if(v.points.empty() || v.triangles.empty())return nullptr;
        if(!v.projected || std::memcmp(&v.fov,&fov,sizeof fov)) {
            v.fov=fov;v.projected=true;
            const auto make=v.kind==LensReport::Hidden?&LensBands::projectHidden<XrVector2f>:&LensBands::project<XrVector2f>;
            v.bands=make(v.points.data(),unsigned(v.points.size()),v.triangles.data(),
                unsigned(v.triangles.size()),std::tan(fov.angleLeft),std::tan(fov.angleRight),
                std::tan(fov.angleDown),std::tan(fov.angleUp));
        }
        const bool used=v.bands.active();
        v.report.result=used?LensReport::Used:v.bands.measured>=.98f?LensReport::Full:LensReport::Unusable;
        v.report.share=v.bands.measured;
        v.report.kind=v.kind;
        return used?&v.bands:nullptr;
    }
    LensReport report(unsigned index) const noexcept {
        if(!read_)return {LensReport::NoExtension};
        return index<2?eye_[index].report:LensReport{};
    }
};
} // namespace vr
