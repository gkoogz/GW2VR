#pragma once
#include <openxr/openxr.h>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace vr {
// What the active runtime offers to this process, for the log. Names only.
inline std::shared_ptr<const std::string> extensionNames(PFN_xrEnumerateInstanceExtensionProperties enumerate) noexcept {
    uint32_t count{};
    if(!enumerate || enumerate(nullptr,0,&count,nullptr)!=XR_SUCCESS || !count || count>4096)return nullptr;
    try {
        std::vector<XrExtensionProperties> props(count,{XR_TYPE_EXTENSION_PROPERTIES});
        if(enumerate(nullptr,count,&count,props.data())!=XR_SUCCESS)return nullptr;
        std::vector<std::string> names;
        for(const auto& p:props)names.emplace_back(p.extensionName);
        std::sort(names.begin(),names.end());
        auto text=std::make_shared<std::string>();
        for(const auto& name:names) {
            if(!text->empty())*text+=' ';
            *text+=name;
        }
        return text;
    } catch(...) {return nullptr;}
}
} // namespace vr
