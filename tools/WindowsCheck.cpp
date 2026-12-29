// Developer bundle only. WindowsCheck.ps1 compiles an exact list of files,
// tests and hashes into this program. No local script policy changes, SDK,
// installs, headset, game, elevation, capture or network access required.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs=std::filesystem;
struct File {const wchar_t* name; const char* hash;};
struct Check {const char* label; const wchar_t* exe; const wchar_t* args;};
#include "WindowsCheckFiles.h"

namespace {
struct Handle {
    HANDLE value{};
    ~Handle() {if(value && value!=INVALID_HANDLE_VALUE) CloseHandle(value);}
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    explicit Handle(HANDLE h):value(h) {}
};

void verify(const fs::path& path,const char* expected) {
    std::ifstream f(path,std::ios::binary|std::ios::ate);
    const std::streamoff n=f.tellg();
    if(!f || n<1 || n>128*1024*1024)throw std::runtime_error("Missing or invalid file");
    std::vector<UCHAR> data(static_cast<size_t>(n));
    f.seekg(0);
    if(!f.read(reinterpret_cast<char*>(data.data()),n))throw std::runtime_error("Cannot read file");
    UCHAR digest[32]{};
    if(BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,data.data(),ULONG(data.size()),digest,sizeof digest)<0)
        throw std::runtime_error("Cannot calculate checksum");
    constexpr char hex[]="0123456789ABCDEF";
    for(auto b:digest)if(hex[b>>4]!=*expected++ || hex[b&15]!=*expected++)
        throw std::runtime_error("Copy does not match this build");
}

DWORD run(const fs::path& root,const fs::path& work,const fs::path& log,const Check& check) {
    // Use absolute paths for every executable and all the loader arguments.
    const auto exe=root/check.exe;
    std::wstring cmd=L"\""+exe.wstring()+L"\" "+check.args;
    size_t at=0;
    while((at=cmd.find(L"@/",at))!=std::wstring::npos) {
        const auto path=root.wstring()+L"\\";
        cmd.replace(at,2,path);at+=path.size();
    }
    SECURITY_ATTRIBUTES sa{sizeof sa,nullptr,TRUE};
    Handle out(CreateFileW(log.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&sa,CREATE_NEW,0,nullptr));
    Handle in(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr));
    if(out.value==INVALID_HANDLE_VALUE || in.value==INVALID_HANDLE_VALUE)
        throw std::runtime_error("Cannot open local test log");
    STARTUPINFOW si{sizeof si};
    si.dwFlags=STARTF_USESTDHANDLES|STARTF_USESHOWWINDOW;
    si.wShowWindow=SW_HIDE;
    si.hStdOutput=si.hStdError=out.value;si.hStdInput=in.value;
    PROCESS_INFORMATION p{};
    if(!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,
                       work.c_str(),&si,&p))return GetLastError();
    Handle thread(p.hThread),child(p.hProcess);
    DWORD code{};
    if(WaitForSingleObject(p.hProcess,INFINITE)!=WAIT_OBJECT_0 || !GetExitCodeProcess(p.hProcess,&code))
        throw std::runtime_error("Cannot confirm child process exit");
    return code;
}

int checkBundle() {
    wchar_t file[32768]{};
    const DWORD n=GetModuleFileNameW(nullptr,file,DWORD(std::size(file)));
    if(!n || n>=std::size(file))throw std::runtime_error("Cannot find test directory");
    const auto root=fs::path(file).parent_path();
    for(auto& f:files)try {verify(root/f.name,f.hash);}
    catch(const std::exception&) {
        std::fprintf(stderr,"Check %s in the extracted folder.\n",fs::path(f.name).string().c_str());
        throw;
    }

    SYSTEMTIME t{};GetLocalTime(&t);
    char id[96]{};
    sprintf_s(id,"check-%04u%02u%02u-%02u%02u%02u-%lu",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,GetCurrentProcessId());
    const auto work=root/id;
    if(!fs::create_directory(work))throw std::runtime_error("Cannot create a fresh check directory");
    std::ofstream summary(work/"summary.txt");
    summary.exceptions(std::ios::badbit|std::ios::failbit);
    auto report=[&](const std::string& line) {
        summary<<line<<std::endl;
        std::puts(line.c_str());std::fflush(stdout);
    };
    constexpr auto key="SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    char build[32]="unknown";
    DWORD nb=sizeof build,ubr=0,nu=sizeof ubr;
    RegGetValueA(HKEY_LOCAL_MACHINE,key,"CurrentBuildNumber",RRF_RT_REG_SZ,nullptr,build,&nb);
    RegGetValueA(HKEY_LOCAL_MACHINE,key,"UBR",RRF_RT_REG_DWORD,nullptr,&ubr,&nu);
    report(std::string("GW2VR ")+version+" | Windows x64 "+build+"."+std::to_string(ubr)+" | software and hidden-window tests");
    unsigned index=0,passed=0;
    for(auto& c:checks) {
        char prefix[16]{};sprintf_s(prefix,"%02u",++index);
        DWORD code=run(root,work,work/(std::string(prefix)+".txt"),c);
        passed+=code==0;
        report(std::string(prefix)+(code?"  INCOMPLETE (exit "+std::to_string(code)+")  ":"  PASS  ")+c.label);
    }
    report(std::to_string(passed)+" of "+std::to_string(index)+" passed. Live game and headset tests are separate.");
    std::printf("Saved %s\\summary.txt next to this program.\n",id);
    return passed==index?0:1;
}
} // namespace

int wmain() {
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    DWORD id{},mode{};
    const bool opened=GetConsoleProcessList(&id,1)==1 && GetConsoleWindow()!=nullptr &&
                      GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE),&mode) &&
                      GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE),&mode);
    int result=2;
    try {result=checkBundle();}
    catch(const std::exception& e) {std::fprintf(stderr,"INCOMPLETE. %s\n",e.what());}
    if(opened) {std::puts("Press Enter to close.");std::getchar();}
    return result;
}
