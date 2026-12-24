// Compiled once for each setup program, with its own generated table.
#include "Payloads.h"
#include "Probe.h"
#include <PayloadTable.h>

namespace setup {
std::optional<Package> openPackage() {
    Package p;
    p.version=GW2VR_SETUP_VERSION;
    p.test=GW2VR_SETUP_STANDIN!=0;
    const auto module=GetModuleHandleW(nullptr);
    for(const auto& row:payloadTable) {
        const auto found=FindResourceW(module,MAKEINTRESOURCEW(row.id),RT_RCDATA);
        const auto size=found?SizeofResource(module,found):0;
        const auto data=found?LockResource(LoadResource(module,found)):nullptr;
        if(!data || size!=row.size || sha256(data,size)!=row.sha) return {};
        p.files.push_back({row.path,row.sha,data,size});
        const std::string_view bytes(static_cast<const char*>(data),size);
        if(same(row.path,std::wstring(runtimeDir)+L"\\GoodRender.dll")) p.linker=readImage(bytes).linker;
        if(same(row.path,std::wstring(home)+L"\\LICENSES.txt")) p.licences=bytes;
    }
    return p;
}
}
