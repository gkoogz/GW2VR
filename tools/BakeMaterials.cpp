#include "ShaderLink.h"
#include "MaterialLayouts.h"

#include <fstream>
#include <iostream>
#include <map>

// Build the same links as the dynamic path. The tool itself never links
// video or loads the generated table. Publishing via CMake's rename keeps
// an interrupted build from leaving a usable-looking partial header.
int main(int argc,char** argv) {
    if(argc!=2) return 1;
    using Cache=vr::MaterialLinkCache;
    std::map<std::string,vr::ShaderLink> sorted;
    std::size_t bytes=0;
    for(auto shape:samples::shapes) {
        const auto v=samples::makeVertex(shape);
        for(auto use:{Cache::Use::CurrentOnly,Cache::Use::History}) {
            Cache cache;
            vr::ShaderLink link;
            if(!v || !cache.get(v->GetBufferPointer(),v->GetBufferSize(),link,use) || cache.layouts()!=1) {
                std::cerr<<"Cannot build layout "<<shape<<'\n';
                return 2;
            }
            cache.layoutNames([&](const std::string& key) { sorted.emplace(key,link); });
            bytes+=link.bytecode->GetBufferSize();
        }
    }
    if(sorted.size()!=2*std::size(samples::shapes)) {
        std::cerr<<"Material interface collision\n";
        return 3;
    }
    std::ofstream out(argv[1],std::ios::binary|std::ios::trunc);
    out<<"#pragma once\n#include <string_view>\nnamespace vr::materials {\n";
    size_t id=0;
    for(const auto& item:sorted) {
        const auto& code=item.second.bytecode;
        const auto p=static_cast<const unsigned char*>(code->GetBufferPointer());
        out<<"static constexpr unsigned char data"<<id++<<"[]={";
        for(size_t n=0;n<code->GetBufferSize();++n) {
            if(n%32==0) out<<'\n';
            out<<unsigned(p[n])<<',';
        }
        out<<"\n};\n";
    }
    out<<"struct Program {std::string_view key;const unsigned char* data;std::size_t size;};\n"
         "static constexpr Program programs[]={\n";
    id=0;
    for(const auto& item:sorted) {
        // Reflection admits only the linker's fixed semantic/type names and integers.
        out<<"{\""<<item.first<<"\",data"<<id<<",sizeof(data"<<id<<")},\n";
        ++id;
    }
    out<<"};\n} // namespace vr::materials\n";
    out.close();
    if(!out) return 4;
    std::cout<<sorted.size()<<" verified material programs, "<<bytes<<" bytes\n";
    return 0;
}
