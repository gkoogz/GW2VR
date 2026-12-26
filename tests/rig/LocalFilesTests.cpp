#include "LocalFiles.h"
#include <fstream>
#include <iostream>
using namespace vr::rigfiles;
#define CHECK(e) do { if(!(e)){std::cerr<<"Failed on line "<<__LINE__<<"\n";return 1;} } while(false)
int main(){
    CHECK(!casts.on() && !detail.on());
    CHECK(!append("disabled.txt"));
    CHECK(create(fs::path{} ,L"anything").empty());
    CHECK(create(L"relative",L"anything").empty());
    auto where=fs::temp_directory_path()/(L"gw2vr-rig-files-"+std::to_wstring(GetCurrentProcessId())+
        L"-"+std::to_wstring(GetTickCount64())+L"-\u00e9");
    CHECK(fs::create_directory(where));
    CHECK(create(where,L"..").empty());
    CHECK(create(where,L"invalid/sub").empty());
    auto a=create(where,L"same");
    CHECK(!a.empty());
    { std::ofstream f(a/L"keep");f<<"evidence"; }
    auto b=create(where,L"same");
    CHECK(!b.empty() && a!=b && fs::is_directory(b/L"outline") && fs::file_size(a/L"keep")==8);
    CHECK(local(a,"../raw").empty() && local(a,"C:\\other").empty() && local(a,"/root").empty());
    CHECK(local(a,"light/ref.raw")==a/L"light"/L"ref.raw");
    CHECK(SetEnvironmentVariableW(L"GW2VR_RIG_DIR",where.c_str()));
    CHECK(session().base==where && session().output.parent_path()==where/L"diagnostics");
    CHECK(directory("outline/1/") && !directory("outline/1/"));
    FILE* f=nullptr;
    CHECK(!open(&f,"outline/1/frame.txt",L"wb") && f);
    std::fputs("sample",f);std::fclose(f);
    CHECK(fs::file_size(session().output/L"outline"/L"1"/L"frame.txt")==6);
    CHECK(fs::remove(session().output/L"outline"/L"1"/L"frame.txt"));
    CHECK(fs::remove(session().output/L"outline"/L"1"));
    CHECK(fs::remove(a/L"keep"));
    for(auto& folder:{a,b,session().output}){
        for(auto sub:{L"light",L"skydump",L"outline"})CHECK(fs::remove(folder/sub));
        CHECK(fs::remove(folder));
    }
    CHECK(fs::remove(where/L"diagnostics") && fs::remove(where));
    std::puts("Distinct session folders, no current-directory fallback, detail off by default.");
}
