// Stands in for Gw2-64.exe in the setup tests. Sleeps for the given milliseconds,
// with any DLLs named after that loaded.
#include <cstdlib>
#include <filesystem>
#include <string>
#include <fstream>
#include <string_view>
#include <windows.h>

namespace {
namespace fs=std::filesystem;
// Only the private setup fixture may be started. Its process handle stays
// open until the harness has read the PID, even when setup rejects the call.
int handoff(const fs::path& self,const fs::path& testSetup,const fs::path& game) {
    const auto games=self.parent_path().parent_path();
    if(self.filename()!=L"Gw2-64.exe" || games.filename()!=L"games" || game.parent_path()!=games ||
       !testSetup.is_absolute() || testSetup.filename()!=L"SetupTestB.exe" ||
       fs::file_size(game/L"Gw2.dat")>1<<20) return 2;
    const auto pid=std::to_wstring(GetCurrentProcessId());
    const auto ready=games/(L"handoff-"+pid+L".pid");
    auto command=L"\""+testSetup.wstring()+L"\" /quiet /dir \""+game.wstring()+L"\" /waitpid "+pid;
    Sleep(64); // ensure this process predates setup even on a coarse clock
    STARTUPINFOW start{sizeof start};
    PROCESS_INFORMATION process{};
    if(!CreateProcessW(testSetup.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
                       nullptr,nullptr,&start,&process)) return 3;
    CloseHandle(process.hThread);
    std::ofstream(ready)<<process.dwProcessId<<"\n";
    for(int i=0;i<400 && fs::exists(ready);++i) Sleep(25);
    CloseHandle(process.hProcess);
    return fs::exists(ready)?4:0;
}
}
int wmain(int argc,wchar_t** argv) {
    if(argc==4 && std::wstring_view(argv[1])==L"--test-update") return handoff(argv[0],argv[2],argv[3]);
    for(int i=2;i<argc;++i) if(!LoadLibraryW(argv[i])) return 2;
    Sleep(argc>1?DWORD(_wtoi(argv[1])):0);
}
