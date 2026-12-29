// Runs the real setup programs, quiet, against synthetic game folders.
#include "InstallerFixture.h"
#include <algorithm>

using namespace setup;
using namespace fixture;
namespace {
fs::path setupA,setupB,shipped;
const std::wstring testKey=L"Software\\GW2VR-Test\\e2e-"+std::to_wstring(GetCurrentProcessId());
struct Program {
    PROCESS_INFORMATION p{};
    explicit Program(DWORD pid) {
        p.hProcess=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
        CHECK(p.hProcess);
    }
    Program(const fs::path& exe,const std::wstring& args,const wchar_t* desktop=nullptr) {
        auto line=quoteArg(exe.wstring())+L" "+args;
        STARTUPINFOW start{sizeof start};
        start.lpDesktop=const_cast<wchar_t*>(desktop);
        CHECK(CreateProcessW(exe.c_str(),line.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&start,&p));
    }
    int wait() {
        DWORD code=DWORD(-1);
        if(WaitForSingleObject(p.hProcess,60000)==WAIT_OBJECT_0) GetExitCodeProcess(p.hProcess,&code);
        else CHECK(!"the program ends in time");
        return int(code);
    }
    void stop() { TerminateProcess(p.hProcess,0); WaitForSingleObject(p.hProcess,5000); }
    ~Program() { if(p.hThread) CloseHandle(p.hThread); if(p.hProcess) CloseHandle(p.hProcess); }
};
fs::path logFile;
int runSetup(const fs::path& exe,const fs::path& root,const std::wstring& args) {
    // Always an explicit folder, never the search for a real one.
    return Program(exe,args+L" /quiet /dir "+quoteArg(root.wstring())+L" /log "+quoteArg(logFile.wstring())).wait();
}
bool registered(const fs::path& root) {
    HKEY key{};
    const bool there=!RegOpenKeyExW(HKEY_CURRENT_USER,(testKey+L"\\GW2VR-"+folderId(root)).c_str(),0,KEY_READ,&key);
    if(there) RegCloseKey(key);
    return there;
}
const Shape shapes[]={{},{true},{false,true},{false,false,true},{true,false,true},{false,false,false,true},{false,false,false,false,true}};

void rounds(const fs::path& root) {
    const auto entry=L" /testregistry "+quoteArg(testKey);
    for(const auto& s:shapes) {
        makeGame(root,s);
        const auto before=digest(root);
        const std::wstring chain=s.nexus && s.reshade?L" /chain":L"";
        CHECK(runSetup(setupA,root,L"/install"+chain+entry)==Done);
        CHECK(registered(root) && !fs::exists(root/work));
        const auto installed=digest(root);
        for(const auto& [name,value]:before) if(const auto it=installed.find(name); it!=installed.end()) CHECK(it->second==value || lower(name)==L"dxgi.dll");
        CHECK(runSetup(setupA,root,L"/repair"+entry)==Done && equal(installed,digest(root),"repair"));
        CHECK(runSetup(setupB,root,L"/install"+entry)==Done && inspect(root/corePath).version==L"1.1.0.0");
        CHECK(runSetup(setupA,root,L"/install"+entry)==NewerInstalled);
        CHECK(runSetup(setupB,root,L"/uninstall"+entry)==Done);
        CHECK(!registered(root) && equal(before,digest(root),"round trip"));
    }
    // The copy in the game folder removes itself as well.
    makeGame(root,{false,false,false,true});
    const auto before=digest(root);
    CHECK(runSetup(setupA,root,L"/install"+entry)==Done);
    CHECK(runSetup(root/setupCopy,root,L"/uninstall"+entry)==Done);
    for(int i=0;i<100 && (registered(root) || fs::exists(root/work));++i) Sleep(100);
    CHECK(!registered(root) && equal(before,digest(root),"own copy"));
    RegDeleteKeyW(HKEY_CURRENT_USER,testKey.c_str());
    RegDeleteKeyW(HKEY_CURRENT_USER,L"Software\\GW2VR-Test");
}
// The program is killed at every single change, like a power cut.
void crash(const fs::path& root) {
    struct { const wchar_t* args; const fs::path& exe; bool installed; } cases[]={{L"/install",setupA,false},{L"/install",setupB,true},{L"/uninstall",setupA,true}};
    for(const auto& c:cases) {
        int n=1;
        for(;;++n) {
            makeGame(root,{true,false,true,true});
            const auto before=digest(root);
            if(c.installed) CHECK(runSetup(setupA,root,L"/install /chain")==Done);
            const auto code=runSetup(c.exe,root,std::wstring(c.args)+L" /chain /dieat "+std::to_wstring(n));
            if(code==Done) break;
            CHECK(code==99);
            if(failures) return;
            // The game must start without us, or with a complete copy of us.
            if(!fs::exists(root/corePath)) CHECK(identify(inspect(root/L"dxgi.dll"))!=Kind::Ours);
            CHECK(runSetup(c.exe,root,L"/install /chain")==Done);
            CHECK(!fs::exists(root/work) && inspect(root/corePath).exists);
            CHECK(runSetup(c.exe,root,L"/uninstall")==Done);
            CHECK(equal(before,digest(root),"after a kill"));
        }
        std::printf("%ls: killed at %d places\n",c.args,n-1);
        CHECK(n>15);
    }
    makeGame(root,{true,false,true});
    const auto before=digest(root);
    CHECK(runSetup(setupA,root,L"/install /chain /failat 12")==Failed && equal(before,digest(root),"failure"));
}
void guard(const fs::path& root) {
    makeGame(root,{});
    const auto before=digest(root);
    {
        Program game(root/L"Gw2-64.exe",L"30000");
        Sleep(200);
        CHECK(runSetup(setupA,root,L"/install")==GameRunning && equal(before,digest(root),"running game"));
        game.stop();
    }
    CHECK(runSetup(setupA,root,L"/install")==Done);
    {
        // A loaded DLL counts too, whatever the program is called.
        const auto other=root.parent_path()/L"games-other.exe";
        fs::copy_file(root/L"Gw2-64.exe",other,fs::copy_options::overwrite_existing);
        Program user(other,L"30000 "+quoteArg((root/corePath).wstring()));
        Sleep(500);
        CHECK(runSetup(setupB,root,L"/install")==GameRunning);
        user.stop();
        fs::remove(other);
    }
    CHECK(runSetup(setupA,root,L"/uninstall")==Done && equal(before,digest(root),"guard"));
    CHECK(runSetup(setupA,root,L"/uninstall")==Done && equal(before,digest(root),"nothing to remove"));
    CHECK(runSetup(setupA,root/L"bin64",L"/install")==NoGame);
    CHECK(runSetup(setupA,root,L"/install /nonsense")==BadCommand);
    {
        const auto mutex=CreateMutexW(nullptr,TRUE,(L"Global\\GW2VR-Setup-"+folderId(root)).c_str());
        CHECK(runSetup(setupA,root,L"/install")==Busy);
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    // No right to create files in the folder.
    CHECK(Program(L"C:\\Windows\\System32\\icacls.exe",quoteArg(root.wstring())+L" /deny *S-1-1-0:(WD,AD)").wait()==0);
    CHECK(runSetup(setupA,root,L"/install")==NeedsAdmin);
    CHECK(Program(L"C:\\Windows\\System32\\icacls.exe",quoteArg(root.wstring())+L" /remove:d *S-1-1-0").wait()==0);
    CHECK(equal(before,digest(root),"no rights"));
    // A setup file that lost or changed bytes on the way.
    const auto copy=root.parent_path()/L"damaged.exe";
    auto data=bytes(setupA);
    const auto at=data.find(stub(L"TestCoreA.dll"));
    CHECK(at!=data.npos);
    if(at!=data.npos) data[at+700]^=1;
    std::ofstream(copy,std::ios::binary) << data;
    CHECK(runSetup(copy,root,L"/install")==Damaged && equal(before,digest(root),"damaged"));
    fs::remove(copy);
    // Test files never go into a folder with a real archive.
    put(root/L"Gw2.dat",std::string((1<<20)+1,'x'));
    CHECK(runSetup(setupA,root,L"/install")==Damaged && !fs::exists(root/addons));
    put(root/L"Gw2.dat","small");
    makeGame(root,{true,false,true});
    const auto both=digest(root);
    CHECK(runSetup(setupA,root,L"/install")==NeedsChain && equal(both,digest(root),"consent"));
}
// Only SetupTestA/B and the synthetic game participate. No Windows app
// registration, no real game, no forced shutdown and no interactive setup.
void waitPid(const fs::path& root) {
    const auto other=root.parent_path()/L"other waitpid game";
    makeGame(root,{false,false,false,false,true});
    makeGame(other,{});
    const auto clean=digest(root),untouched=digest(other);
    CHECK(runSetup(setupA,root,L"/install")==Done);
    const auto installed=digest(root);
    const auto request=[&](DWORD pid) {
        return Program(setupB,L"/quiet /dir "+quoteArg(root.wstring())+L" /waitpid "+std::to_wstring(pid)).wait();
    };
    CHECK(Program(setupB,L"/quiet /dir relative /waitpid 42").wait()==BadCommand);
    CHECK(request(GetCurrentProcessId())==GameRunning); // wrong executable
    {
        Program unrelated(root/L"Gw2-64.exe",L"1000");
        CHECK(request(unrelated.p.dwProcessId)==GameRunning); // correct image, wrong parent
        CHECK(unrelated.wait()==0);
        CHECK(request(unrelated.p.dwProcessId)==GameRunning); // stale PID
    }
    const auto direct=[&](const fs::path& target,bool relaunch) {
        Program game(root/L"Gw2-64.exe",L"--test-update "+quoteArg(setupB.wstring())+L" "+quoteArg(target.wstring()));
        const auto ready=root.parent_path()/(L"handoff-"+std::to_wstring(game.p.dwProcessId)+L".pid");
        DWORD id{};
        for(int i=0;i<200 && !id;++i) {
            Sleep(25);
            std::ifstream(ready)>>id;
        }
        CHECK(id);
        if(!id) { CHECK(game.wait()==0); return; }
        Program updater(id);
        if(target==root) CHECK(WaitForSingleObject(updater.p.hProcess,750)==WAIT_TIMEOUT);
        CHECK(equal(installed,digest(root),"while waiting"));
        if(relaunch) {
            Program second(root/L"Gw2-64.exe",L"2000");
            CHECK(fs::remove(ready) && game.wait()==0);
            CHECK(updater.wait()==GameRunning);
            CHECK(second.wait()==0);
        } else {
            if(target!=root) CHECK(updater.wait()==GameRunning); // live parent, different folder
            CHECK(fs::remove(ready) && game.wait()==0);
            if(target==root) CHECK(updater.wait()==Done);
        }
    };
    direct(other,false);
    direct(root,true);
    CHECK(equal(installed,digest(root),"aborted updates") && equal(untouched,digest(other),"other game"));
    direct(root,false);
    CHECK(inspect(root/corePath).version==L"1.1.0.0" && !fs::exists(root/work));
    CHECK(runSetup(setupB,root,L"/uninstall")==Done && equal(clean,digest(root),"update on game exit"));
    wipe(other);
}
// The windows, from the first page to the last, on a desktop nobody sees.
void windows(const fs::path& root) {
    const wchar_t name[]=L"GW2VR-Setup-Windows";
    const auto hidden=CreateDesktopW(name,nullptr,nullptr,0,GENERIC_ALL,nullptr);
    CHECK(hidden);
    if(!hidden) return;
    const auto args=L"/answer /dir "+quoteArg(root.wstring())+L" /log "+quoteArg(logFile.wstring());
    makeGame(root,{false,false,false,true});
    const auto before=digest(root);
    {
        // Setup waits for the game to close, then carries on.
        Program game(root/L"Gw2-64.exe",L"3000");
        Sleep(200);
        Program setup(setupA,args,name);
        Sleep(1000);
        CHECK(!fs::exists(root/slots[0]));
        CHECK(setup.wait()==Done);
    }
    CHECK(identify(inspect(root/slots[0]))==Kind::Ours);
    CHECK(Program(setupB,args,name).wait()==Done && inspect(root/corePath).version==L"1.1.0.0");
    CHECK(Program(setupA,args,name).wait()==Cancelled);          // older than installed: the default is no
    CHECK(Program(setupB,L"/uninstall "+args,name).wait()==Done && equal(before,digest(root),"windows"));
    makeGame(root,{true,false,true});
    const auto both=digest(root);
    CHECK(Program(setupA,args,name).wait()==Cancelled && equal(both,digest(root),"no consent"));
    CloseDesktop(hidden);
}
// The program players get. Stand-in or real contents, the rules are the same.
void shippedTest(const fs::path& root) {
    CHECK(Program(shipped,L"/verify").wait()==Done);
    const auto banned=[](const std::vector<std::string>& imports,bool program) {
        for(const auto& i:imports) {
            const auto name=utf8(lower(wide(i)));
            for(const auto* bad:{"msvcp","vcruntime","api-ms-win-crt","ucrtbase"}) if(name.find(bad)==0) { std::printf("needs %s\n",name.c_str()); return true; }
            if(program) for(const auto* bad:{"winhttp","wininet","urlmon","ws2_32"}) if(name.find(bad)==0) { std::printf("uses %s\n",name.c_str()); return true; }
        }
        return false;
    };
    const auto image=readImage(bytes(shipped));
    CHECK(image.valid && !image.imports.empty() && !banned(image.imports,true));
    makeGame(root,{false,false,false,true});
    const auto before=digest(root);
    CHECK(runSetup(shipped,root,L"/install /noregister")==Done);
    for(const auto* path:{slots[0],corePath}) {
        const auto f=inspect(root/path);
        CHECK(identify(f)==Kind::Ours && !f.version.empty());
        CHECK(std::find(f.exports.begin(),f.exports.end(),"GetAddonDef")==f.exports.end());
        CHECK(!banned(readImage(bytes(root/path)).imports,false));
    }
    CHECK(inspect(root/slots[0]).exports.size()>=2 && bytes(root/L"addons/GW2VR/LICENSES.txt").find("Haskha")!=std::string::npos);
    CHECK(runSetup(shipped,root,L"/uninstall /noregister")==Done && equal(before,digest(root),"shipped"));
    std::printf("%llu bytes\n",static_cast<unsigned long long>(fs::file_size(shipped)));
}
}

int wmain(int argc,wchar_t** argv) {
    if(argc<7) return 2;
    const std::wstring part=argv[1];
    const fs::path root=argv[2];
    fakeGame=argv[3]; setupA=argv[4]; setupB=argv[5]; shipped=argv[6];
    fs::create_directories(root.parent_path());
    logFile=root.parent_path()/(part+L".log");
    if(part==L"rounds") rounds(root);
    else if(part==L"crash") crash(root);
    else if(part==L"guard") guard(root);
    else if(part==L"waitpid") waitPid(root);
    else if(part==L"windows") windows(root);
    else if(part==L"shipped") shippedTest(root);
    else return 2;
    wipe(root);
    std::printf("%d failures\n",failures);
    return failures!=0;
}
