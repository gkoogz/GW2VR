#pragma once
#include "LensBands.h"
#include <openxr/openxr.h>
#include <cstring>
#include <vector>

namespace vr {
// Owned by the OpenXR thread. A runtime can change either view's mesh
// during a session. Forget that view before trying to fetch it again.
class XrVisibility {
    struct View {
        std::vector<XrVector2f> points;
        std::vector<uint32_t> triangles;
        XrFovf fov{};
        LensBands bands;
        bool fetched{},projected{};
        LensReport report;
    } eye_[2];
    PFN_xrGetVisibilityMaskKHR read_{};
    void fetch(View& view,XrSession session,unsigned index) noexcept {
        view.fetched=true;
        constexpr auto type=XR_VISIBILITY_MASK_TYPE_VISIBLE_TRIANGLE_MESH_KHR;
        constexpr auto stereo=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        XrVisibilityMaskKHR mask{XR_TYPE_VISIBILITY_MASK_KHR};
        view.report={LensReport::Failed};
        if(read_(session,stereo,index,type,&mask)!=XR_SUCCESS)return;
        if(!mask.vertexCountOutput || !mask.indexCountOutput){view.report={LensReport::Empty};return;}
        if(mask.vertexCountOutput>8192 || mask.indexCountOutput>49152){view.report={LensReport::TooLarge};return;}
        try {
            view.points.resize(mask.vertexCountOutput);
            view.triangles.resize(mask.indexCountOutput);
        } catch(...) {view.points.clear();view.triangles.clear();return;}
        mask.vertexCapacityInput=mask.vertexCountOutput;
        mask.indexCapacityInput=mask.indexCountOutput;
        mask.vertices=view.points.data();
        mask.indices=view.triangles.data();
        if(read_(session,stereo,index,type,&mask)!=XR_SUCCESS ||
           mask.vertexCountOutput!=mask.vertexCapacityInput || mask.indexCountOutput!=mask.indexCapacityInput){
            view.points.clear();view.triangles.clear();
        }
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
        if(!v.fetched)fetch(v,session,index);
        if(v.points.empty() || v.triangles.empty())return nullptr;
        if(!v.projected || std::memcmp(&v.fov,&fov,sizeof fov)) {
            v.fov=fov;v.projected=true;
            v.bands=LensBands::project(v.points.data(),unsigned(v.points.size()),v.triangles.data(),
                unsigned(v.triangles.size()),std::tan(fov.angleLeft),std::tan(fov.angleRight),
                std::tan(fov.angleDown),std::tan(fov.angleUp));
        }
        const bool used=v.bands.active();
        v.report={used?LensReport::Used:v.bands.measured>=.98f?LensReport::Full:LensReport::Unusable,v.bands.measured};
        return used?&v.bands:nullptr;
    }
    LensReport report(unsigned index) const noexcept {
        if(!read_)return {LensReport::NoExtension};
        return index<2?eye_[index].report:LensReport{};
    }
};
} // namespace vr
