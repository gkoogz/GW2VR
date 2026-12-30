#pragma once
#include <openxr/openxr.h>
#include <algorithm>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace vr {
// One snapshot for instance creation, lens masks and the session log.
inline std::shared_ptr<const std::string> extensionNames(PFN_xrEnumerateInstanceExtensionProperties enumerate) noexcept {
    uint32_t count{};
    if(!enumerate || enumerate(nullptr,0,&count,nullptr)!=XR_SUCCESS || !count || count>4096)return nullptr;
    try {
        std::vector<XrExtensionProperties> props(count,{XR_TYPE_EXTENSION_PROPERTIES});
        if(enumerate(nullptr,count,&count,props.data())!=XR_SUCCESS || !count || count>props.size())return nullptr;
        std::vector<std::string> names;
        names.reserve(count);
        for(uint32_t i=0;i<count;++i) {
            const auto& name=props[i].extensionName;
            const auto end=std::find(std::begin(name),std::end(name),'\0');
            if(end==std::end(name) || end==name || std::find(name,end,' ')!=end)return nullptr;
            names.emplace_back(name,end);
        }
        std::sort(names.begin(),names.end());
        auto text=std::make_shared<std::string>();
        for(const auto& name:names) {
            if(!text->empty())*text+=' ';
            *text+=name;
        }
        return text;
    } catch(...) {return nullptr;}
}
inline bool offersExtension(std::string_view list,std::string_view name) noexcept {
    while(!list.empty()) {
        const auto next=list.find(' ');
        if(list.substr(0,next)==name)return true;
        if(next==list.npos)break;
        list.remove_prefix(next+1);
    }
    return false;
}
} // namespace vr
