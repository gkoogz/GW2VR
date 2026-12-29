#include "Flow.h"
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <objbase.h>
#include <shellapi.h>
#include <thread>

#ifndef GW2VR_SETUP_TEST
#define GW2VR_SETUP_TEST 0
#endif
using namespace setup;
namespace {
fs::path tempDir() {
    wchar_t text[MAX_PATH+1]{};
    const auto n=GetTempPathW(DWORD(std::size(text)),text);
    return n && n<std::size(text)?fs::path(text):fs::path();
}
fs::path self() {
    std::wstring text(32768,L'\0');
    text.resize(GetModuleFileNameW(nullptr,text.data(),DWORD(text.size())));
    return text;
}
struct Log {
    HANDLE file{INVALID_HANDLE_VALUE};
    fs::path path;
    void open(const std::wstring& wanted) {
        path=wanted.empty()?tempDir()/L"GW2VR-Setup.log":fs::path(wanted);
        std::error_code e;
        const bool big=fs::file_size(path,e)>(1<<20) && !e;
        file=CreateFileW(path.c_str(),FILE_APPEND_DATA|(big?GENERIC_WRITE:0),FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,big?CREATE_ALWAYS:OPEN_ALWAYS,0,nullptr);
    }
    void line(const std::wstring& text) {
        if(file==INVALID_HANDLE_VALUE) return;
        SYSTEMTIME t;
        GetLocalTime(&t);
        wchar_t when[40];
        swprintf_s(when,L"%04u-%02u-%02u %02u:%02u:%02u  ",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond);
        const auto bytes=utf8(when+text+L"\r\n");
        DWORD done{};
        WriteFile(file,bytes.data(),DWORD(bytes.size()),&done,nullptr);
    }
};
Log journal;
void print(const std::wstring& text) {
    const auto out=GetStdHandle(STD_OUTPUT_HANDLE);
    const auto bytes=utf8(text+L"\r\n");
    DWORD done{};
    if(out && out!=INVALID_HANDLE_VALUE) WriteFile(out,bytes.data(),DWORD(bytes.size()),&done,nullptr);
}
#if GW2VR_SETUP_TEST
// Fails or dies at one chosen change, to test the way back.
struct Faults:Files {
    int failAt,dieAt,at{};
    Faults(int fail,int die):failAt(fail),dieAt(die) {}
    DWORD hit() { ++at; if(at==dieAt) TerminateProcess(GetCurrentProcess(),99); return at==failAt?ERROR_WRITE_FAULT:0; }
    DWORD makeDir(const fs::path& p) override { const auto e=hit(); return e?e:Files::makeDir(p); }
    DWORD removeDir(const fs::path& p) override { const auto e=hit(); return e?e:Files::removeDir(p); }
    DWORD write(const fs::path& p,const void* d,uint64_t n) override { const auto e=hit(); return e?e:Files::write(p,d,n); }
    DWORD move(const fs::path& a,const fs::path& b) override { const auto e=hit(); return e?e:Files::move(a,b); }
    DWORD remove(const fs::path& p) override { const auto e=hit(); return e?e:Files::remove(p); }
};
#endif
std::wstring commandLine(const Options& o,const fs::path& root) {
    std::wstring out=o.mode==Mode::Uninstall?L"/uninstall":o.mode==Mode::Repair?L"/repair":L"/install";
    out+=L" /dir "+quoteArg(root.wstring())+L" /log "+quoteArg(journal.path.wstring());
    if(o.quiet) out+=L" /quiet";
    if(o.choices.chain) out+=L" /chain";
    if(o.choices.downgrade) out+=L" /allowdowngrade";
    if(o.choices.deleteSettings) out+=L" /deletesettings";
    if(o.choices.keepOldDisabled) out+=L" /keepolddisabled";
    if(!o.registerApp) out+=L" /noregister";
    if(!o.testRegistry.empty()) out+=L" /testregistry "+quoteArg(o.testRegistry);
    return out;
}
void openLicences(const Package& package) {
    const auto path=tempDir()/L"GW2VR-Licences.txt";
    const auto file=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,0,nullptr);
    if(file==INVALID_HANDLE_VALUE) return;
    DWORD done{};
    WriteFile(file,package.licences.data(),DWORD(package.licences.size()),&done,nullptr);
    CloseHandle(file);
    ShellExecuteW(nullptr,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
}
// A running program cannot delete itself, so removing starts from a copy.
bool continueFromTemp(const Options& o,const fs::path& root) {
    const auto me=self();
    if(o.mode!=Mode::Uninstall || !sameFile(me,root/setupCopy)) return false;
    GUID id{};
    wchar_t name[48]{};
    if(FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id,name,int(std::size(name)))) return false;
    const auto dir=tempDir()/(L"GW2VR-Setup-"+std::wstring(name));
    if(!CreateDirectoryW(dir.c_str(),nullptr)) return false;
    const auto copy=dir/L"GW2VR-Setup.exe";
    if(!CopyFileW(me.c_str(),copy.c_str(),TRUE)) { RemoveDirectoryW(dir.c_str()); return false; }
    auto line=quoteArg(copy.wstring())+L" "+commandLine(o,root)+L" /after "+std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW start{sizeof start};
    PROCESS_INFORMATION process{};
    if(!CreateProcessW(copy.c_str(),line.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&start,&process)) {
        DeleteFileW(copy.c_str());
        RemoveDirectoryW(dir.c_str());
        return false;
    }
    AllowSetForegroundWindow(process.dwProcessId);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}
void removeOldCopies() {
    std::error_code e;
    const auto here=self().parent_path();
    for(fs::directory_iterator it(tempDir(),e),end;!e && it!=end;it.increment(e)) {
        const auto name=lower(it->path().filename().wstring());
        if(name.compare(0,13,L"gw2vr-setup-{")!=0 || sameFile(it->path(),here)) continue;
        DeleteFileW((it->path()/L"GW2VR-Setup.exe").c_str());
        RemoveDirectoryW(it->path().c_str());
    }
}

int quiet(Job& job) {
    if(job.root.empty()) {
        const auto found=findGames(job.registry.base);
        if(found.size()!=1) {
            journal.line(found.empty()?L"Guild Wars 2 was not found.":L"Several game folders were found. Choose one with /dir.");
            for(const auto& f:found) print(f.wstring());
            return NoGame;
        }
        job.root=found[0];
    }
    if(continueFromTemp(job.options,job.root)) return Done;
    Watch watch;
    watch.log=[](const std::wstring& s){journal.line(s);};
    GameExit handoff;
    if(job.options.waitPid) {
        // Check the install's scope and existing directory permissions without
        // creating probe files while GW2 runs. The transaction repeats its
        // authoritative checks under the setup mutex after the game closes.
        if(GetFileAttributesW((job.root/work).c_str())!=INVALID_FILE_ATTRIBUTES) return Failed;
        for(const auto& dir:{job.root,job.root/addons,job.root/home,job.root/runtimeDir,job.root/setupDir}) {
            const auto h=CreateFileW(dir.c_str(),FILE_ADD_FILE|FILE_ADD_SUBDIRECTORY,
                FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
            if(h==INVALID_HANDLE_VALUE) {
                const auto error=GetLastError();
                if(dir!=job.root && (error==ERROR_FILE_NOT_FOUND || error==ERROR_PATH_NOT_FOUND))continue;
                return error==ERROR_ACCESS_DENIED?NeedsAdmin:Failed;
            }
            CloseHandle(h);
        }
        const auto plan=preview(job);
        if(plan.block)return Failed;
        if(plan.machine && job.options.registerApp && !job.options.choices.elevated)return NeedsAdmin;
        if(!handoff.wait(job.root,job.options.waitPid)) {
            journal.line(L"Update cancelled. The game process or folder could not be confirmed, or the game reopened.");
            return GameRunning;
        }
        // Check again under the setup mutex and immediately before committing.
        watch.running=[&]{return handoff.busy(job.root);};
    }
    const auto out=carryOut(job,watch);
    const auto m=explain(out,job.options.mode);
    journal.line(m.title+L" (code "+std::to_wstring(out.code)+L")");
    print(m.title+(m.text.empty()?L"":L". "+m.text));
    return out.code;
}
Outcome withProgress(const Job& job) {
    std::atomic_int percent{};
    std::atomic_bool cancel{},done{};
    Outcome out;
    Watch watch;
    watch.log=[](const std::wstring& s){journal.line(s);};
    watch.progress=[&](int p){percent=p;};
    watch.cancelled=[&]{return cancel.load();};
    std::thread worker([&]{out=carryOut(job,watch);done=true;});
    show(progressPage(job.options.mode,[&]{return percent.load();},[&]{return done.load();},[&]{cancel=true;}));
    worker.join();
    return out;
}
int interactive(Job& job) {
    const auto link=[&](const std::wstring& what){
        if(what==L"licences") openLicences(*job.package);
        if(what==L"runtime") ShellExecuteW(nullptr,L"open",runtimeLink,nullptr,nullptr,SW_SHOWNORMAL);
    };
    const auto openLog=[]{ShellExecuteW(nullptr,L"open",journal.path.c_str(),nullptr,nullptr,SW_SHOWNORMAL);};
    auto& o=job.options;
    std::vector<fs::path> found;
    if(job.root.empty()) {
        found=findGames(job.registry.base);
        if(found.size()==1) job.root=found[0];
    }
    const auto browse=[&] {
        const fs::path dir=chooseGameFolder();
        if(!dir.empty() && isGame(dir)) job.root=dir;
        else if(!dir.empty()) show(resultPage({Page::Icon::Warning,L"This is not a complete Guild Wars 2 folder",
            L"Choose the folder that holds both Gw2-64.exe and Gw2.dat."},openLog));
    };
    for(;;) {
        while(job.root.empty()) {
            const auto a=show(folderPage(found));
            if(a.button==Go && size_t(a.radio)<found.size()) job.root=found[size_t(a.radio)];
            else if(a.button==Browse) browse();
            else return Cancelled;
        }
        if(continueFromTemp(o,job.root)) return Done;
        auto plan=preview(job);
        if(!o.go && o.mode!=Mode::Uninstall && plan.block!=Block::Newer) {
            auto page=welcomePage(job,plan,readVrRuntime(),runtimeNotice(job.package->linker));
            page.link=link;
            const auto a=show(page);
            if(a.button==Browse) { browse(); continue; }
            if(a.button==Remove) { o.mode=Mode::Uninstall; continue; }
            if(a.button!=Go) return Cancelled;
        }
        if(!o.go && o.mode==Mode::Uninstall && (plan.installed || !plan.ops.empty())) {
            const auto a=show(removePage(job,plan));
            if(a.button!=Go) return Cancelled;
            o.choices.deleteSettings=a.radio==1;
            o.choices.keepOldDisabled=!plan.restored.empty() && !a.checked && plan.restored.end()!=
                std::find_if(plan.restored.begin(),plan.restored.end(),[](const auto& p){return lower(p).compare(0,7,L"addons\\")==0;});
        }
        if(plan.block==Block::NeedsChain) {
            if(show(chainPage(plan)).button!=Go) return Cancelled;
            o.choices.chain=true;
        }
        if(plan.block==Block::Newer) {
            if(show(newerPage(plan,job.package->version)).button!=Go) return Cancelled;
            o.choices.downgrade=true;
            continue;
        }
        break;
    }
    for(;;) {
        const auto out=withProgress(job);
        if(out.code==GameRunning) {
            bool closed{};
            auto next=std::chrono::steady_clock::now();
            show(waitPage([&] {
                const auto now=std::chrono::steady_clock::now();
                if(closed || now<next) return closed;
                next=now+std::chrono::seconds(1);
                return closed=!gameRunning(job.root);
            }));
            if(!closed) return Cancelled;
            continue;
        }
        if(out.code==NeedsChain && !o.choices.chain) {
            if(show(chainPage(out.plan)).button!=Go) return Cancelled;
            o.choices.chain=true;
            continue;
        }
        if(out.code==NeedsAdmin && !o.choices.elevated) {
            if(show(adminPage()).button!=Go) return Cancelled;
            const auto me=self().wstring(),line=commandLine(o,job.root)+L" /go";
            SHELLEXECUTEINFOW run{sizeof run};
            run.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC;
            run.lpVerb=L"runas"; run.lpFile=me.c_str(); run.lpParameters=line.c_str(); run.nShow=SW_SHOWNORMAL;
            if(!ShellExecuteExW(&run) || !run.hProcess) return Cancelled;
            WaitForSingleObject(run.hProcess,INFINITE);
            DWORD code=Failed;
            GetExitCodeProcess(run.hProcess,&code);
            CloseHandle(run.hProcess);
            return int(code);
        }
        const auto m=explain(out,o.mode);
        journal.line(m.title+L" (code "+std::to_wstring(out.code)+L")");
        show(resultPage(m,openLog));
        return out.code;
    }
}
}

int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int) {
    // Load system files from Windows only, never from the downloads folder.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    int count{};
    const auto raw=CommandLineToArgvW(GetCommandLineW(),&count);
    const std::vector<std::wstring> args(raw?raw+1:nullptr,raw?raw+count:nullptr);
    std::wstring wrong;
    const auto options=parseArgs(args,GW2VR_SETUP_TEST!=0,wrong);
    if(!options) { print(L"Unknown or incomplete option: "+wrong); return BadCommand; }
    if(options->waitPid) {
        if(!fs::path(options->dir).is_absolute()) return BadCommand;
#if !GW2VR_SETUP_TEST
        // Production handoffs always require the game's two private signals.
        // The isolated fixture can also exercise the PID guard on its own.
        if(!GetEnvironmentVariableW(L"GW2VR_UPDATE_HANDOFF",nullptr,0)) return BadCommand;
#endif
    } else CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
    Job job;
    job.options=*options;
    job.options.choices.elevated=elevated();
    std::error_code e;
    if(!job.options.dir.empty()) job.root=fs::absolute(job.options.dir,e).lexically_normal();
    if(job.options.waitPid && (e || job.root.empty())) return BadCommand;
    if(!job.root.empty() && !job.root.has_filename()) job.root=job.root.parent_path();
    if(!job.options.log.empty()) job.options.log=fs::absolute(job.options.log,e).wstring();
    // An automatic update must not create or truncate a shared temp log.
    if(!job.options.waitPid)journal.open(job.options.log);
    // Stay out of the folder that may have to be removed.
    wchar_t windows[MAX_PATH]{};
    if(GetSystemDirectoryW(windows,DWORD(std::size(windows)))) SetCurrentDirectoryW(windows);
    if(job.options.after) if(const auto before=OpenProcess(SYNCHRONIZE,FALSE,DWORD(job.options.after))) {
        WaitForSingleObject(before,15000);
        CloseHandle(before);
    }
    const auto package=openPackage();
    if(job.options.verify) {
        const bool ok=package && modernControls();
        print(!package?L"This setup file is damaged.":!ok?L"Windows dialogs are not available.":L"OK "+package->version+(package->test?L" (test files)":L""));
        return ok?Done:Damaged;
    }
    const auto refuse=[&](int code) {
        Outcome out;
        out.code=code;
        const auto m=explain(out,job.options.mode);
        journal.line(m.title);
        if(job.options.quiet) print(m.title+L". "+m.text);
        else show(resultPage(m,[]{}));
        return code;
    };
    if(!package) return refuse(Damaged);
    if(job.options.licences) { openLicences(*package); return Done; }
    journal.line(L"GW2VR setup "+package->version);
    if(!job.options.waitPid) removeOldCopies();
    if(!job.root.empty() && !isGame(job.root)) {
        journal.line(L"No Guild Wars 2 in the chosen folder.");
        if(job.options.quiet) { print(L"No Guild Wars 2 in that folder"); return NoGame; }
        job.root.clear();
    }
    const auto own=readText(self(),256u<<20);
    if(!own) return refuse(Damaged);
    job.package=&*package;
    job.files=package->files;
    job.files.push_back({setupCopy,sha256(own->data(),own->size()),own->data(),own->size()});
    job.registry.base=job.options.testRegistry.empty()?uninstallKey:job.options.testRegistry;
#if GW2VR_SETUP_TEST
    Faults disk(job.options.failAt,job.options.dieAt);
    // Test builds do not look for games and do not touch the real app list.
    if(job.root.empty()) return NoGame;
    if(job.options.testRegistry.empty()) job.options.registerApp=false;
    answerPages=job.options.answer;
#else
    Files disk;
#endif
    job.disk=&disk;
    return job.options.quiet?quiet(job):interactive(job);
}
