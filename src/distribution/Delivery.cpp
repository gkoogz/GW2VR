#include "Delivery.h"
#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <array>
#include <utility>
#include <vector>

namespace vr::dist {
namespace fs=std::filesystem;
namespace {
using Result=DeliveryResult;
constexpr wchar_t repo[]=L"/gkoogz/GW2VR/releases/";
constexpr wchar_t setup[]=L"GW2VR-Setup.exe";
constexpr wchar_t manifest[]=L"GW2VR.update";
constexpr size_t maxLocation=8192;
constexpr ULONGLONG transferMs=45000;
constexpr DWORD readyMs=10000;
bool stopped(const std::atomic_bool* flag) noexcept {return flag && flag->load();}

struct Handle {
    HANDLE h{};
    explicit Handle(HANDLE value=nullptr):h(value==INVALID_HANDLE_VALUE?nullptr:value) {}
    Handle(Handle&& other) noexcept:h(std::exchange(other.h,nullptr)) {}
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    ~Handle() {if(h)CloseHandle(h);}
    explicit operator bool() const {return h!=nullptr;}
};
struct Http {
    HINTERNET h;
    explicit Http(HINTERNET value):h(value) {}
    Http(const Http&)=delete;
    Http& operator=(const Http&)=delete;
    ~Http() {if(h)WinHttpCloseHandle(h);}
    bool option(DWORD name,DWORD value) const {return WinHttpSetOption(h,name,&value,sizeof(value))!=FALSE;}
};
bool redirect(unsigned status) noexcept {
    return status==301 || status==302 || status==303 || status==307 || status==308;
}
struct Network final:delivery::Source {
    const std::atomic_bool* stop;
    explicit Network(const std::atomic_bool* flag):stop(flag) {}
    bool get(const std::wstring& host,const std::wstring& path,delivery::Response& out) override {
        if(stopped(stop))return false;
        const auto end=GetTickCount64()+transferMs;
        Http session(WinHttpOpen(L"GW2VR-Updater/1",WINHTTP_ACCESS_TYPE_NO_PROXY,
                                 WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
        DWORD tls=WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
        tls|=WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
        if(!session.h || !WinHttpSetTimeouts(session.h,4000,5000,5000,8000) ||
           !session.option(WINHTTP_OPTION_CONNECT_RETRIES,1) ||
           (!session.option(WINHTTP_OPTION_SECURE_PROTOCOLS,tls) &&
            !session.option(WINHTTP_OPTION_SECURE_PROTOCOLS,WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2)))return false;
        if(stopped(stop))return false;
        Http connection(WinHttpConnect(session.h,host.c_str(),INTERNET_DEFAULT_HTTPS_PORT,0));
        if(!connection.h)return false;
        Http request(WinHttpOpenRequest(connection.h,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,
                       WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE|WINHTTP_FLAG_ESCAPE_DISABLE_QUERY));
        if(!request.h || !request.option(WINHTTP_OPTION_AUTOLOGON_POLICY,WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH) ||
           !request.option(WINHTTP_OPTION_DISABLE_FEATURE,
              WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_AUTHENTICATION) ||
           !request.option(WINHTTP_OPTION_MAX_RESPONSE_HEADER_SIZE,32768) ||
           stopped(stop) || !WinHttpSendRequest(request.h,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0) ||
           stopped(stop) || !WinHttpReceiveResponse(request.h,nullptr) || stopped(stop))return false;
        DWORD status{},bytes=sizeof(status);
        if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX,&status,&bytes,WINHTTP_NO_HEADER_INDEX))return false;
        out.status=status;
        if(redirect(status)) {
            std::array<wchar_t,maxLocation+1> location{};
            bytes=DWORD(sizeof(location));
            if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_LOCATION,WINHTTP_HEADER_NAME_BY_INDEX,
                      location.data(),&bytes,WINHTTP_NO_HEADER_INDEX) || bytes%sizeof(wchar_t))return false;
            out.location.assign(location.data(),bytes/sizeof(wchar_t));
            return true;
        }
        if(status!=200)return false;
        std::array<char,16384> block;
        while(!stopped(stop) && GetTickCount64()<end) {
            DWORD count{};
            const auto wanted=std::min<size_t>(block.size(),out.remaining()+1);
            if(!WinHttpReadData(request.h,block.data(),DWORD(wanted),&count))return false;
            if(!count)return true;
            if(!out.append({block.data(),count}))return false;
        }
        return false;
    }
};

std::wstring tagged(pro::Version v) {
    return std::wstring(repo)+L"download/v"+std::to_wstring(v.major)+L"."+std::to_wstring(v.minor)+
           L"."+std::to_wstring(v.patch)+L"."+std::to_wstring(v.build)+L"/";
}
bool manifestRedirect(std::wstring_view path) {
    const std::wstring prefix=std::wstring(repo)+L"download/v";
    if(path.substr(0,prefix.size())!=prefix)return false;
    path.remove_prefix(prefix.size());
    for(unsigned i=0;i<4;++i) {
        const auto n=path.find(i==3?L'/':L'.');
        if(!n || n>5 || (n>1 && path.front()==L'0'))return false;
        unsigned value{};
        for(const auto c:path.substr(0,n)) {
            if(c<L'0' || c>L'9')return false;
            value=value*10+unsigned(c-L'0');
        }
        if(value>65535)return false;
        path.remove_prefix(n+1);
    }
    return path==manifest;
}
bool nextHop(const std::wstring& location,bool latest,std::wstring& host,std::wstring& path) {
    if(location.empty() || location.size()>maxLocation)return false;
    for(const auto c:location)if(c<33 || c>126 || c==L'\\' || c==L'#')return false;
    // GitHub's latest redirect can only select this repository's manifest.
    // Asset URLs may carry GitHub's temporary query. Never log or persist it.
    if(location.front()==L'/') {
        if(host!=L"github.com")return false;
        path=location;
    } else {
        if(location.compare(0,8,L"https://"))return false;
        const auto slash=location.find(L'/',8);
        if(slash==location.npos || slash+1>=location.size())return false;
        host=location.substr(8,slash-8);
        path=location.substr(slash);
    }
    if(host==L"github.com")return latest && manifestRedirect(path);
    return (host==L"release-assets.githubusercontent.com" || host==L"objects.githubusercontent.com" ||
            host==L"github-releases.githubusercontent.com") && path[1]!=L'/';
}
bool fetch(delivery::Source& source,std::wstring path,size_t limit,bool latest,std::string& out,
           const std::atomic_bool* stop) {
    std::wstring host=L"github.com";
    const auto end=GetTickCount64()+transferMs;
    for(unsigned i=0;i<=3 && GetTickCount64()<end;++i) {
        delivery::Response response(limit);
        if(stopped(stop) || !source.get(host,path,response) || stopped(stop) ||
           response.overflow() || GetTickCount64()>end)return false;
        if(response.status==200) {
            out=response.take();
            return true;
        }
        if(!redirect(response.status) || !nextHop(response.location,latest,host,path))return false;
    }
    return false;
}

// File identities and open handles keep aliases, reparse points and ancestor
// swaps out of the interval between checking a setup and starting it.
using Info=BY_HANDLE_FILE_INFORMATION;
bool same(const Info& a,const Info& b) {
    return a.dwVolumeSerialNumber==b.dwVolumeSerialNumber &&
           a.nFileIndexHigh==b.nFileIndexHigh && a.nFileIndexLow==b.nFileIndexLow;
}
bool info(const Handle& file,Info& out,bool directory) {
    return file && GetFileInformationByHandle(file.h,&out) &&
        !(out.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) &&
        bool(out.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)==directory;
}
bool localPath(const fs::path& dir) {
    if(!dir.is_absolute() || dir.root_name().native().size()!=2 || !dir.has_filename() ||
       dir.native().size()>32000 || GetDriveTypeW(dir.root_path().c_str())!=DRIVE_FIXED)return false;
    for(const auto& part:dir.relative_path()) {
        const auto& s=part.native();
        if(s.empty() || s.back()==L' ' || s.back()==L'.' || s.find_first_of(L"<>:\"|?*")!=s.npos ||
           std::any_of(s.begin(),s.end(),[](auto c){return c<32;}))return false;
    }
    return true;
}
Handle directory(const fs::path& dir,DWORD extra=0) {
    return Handle(CreateFileW(dir.c_str(),FILE_TRAVERSE|FILE_READ_ATTRIBUTES|extra,
                  FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,
                  FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
}
struct Folders {
    std::vector<Handle> held;
    bool pin(const fs::path& dir,const Info* excluded=nullptr,const Info* expected=nullptr) {
        auto path=dir.root_path();
        Info entry{};
        for(const auto& part:dir.relative_path()) {
            path/=part;
            auto handle=directory(path);
            if(!info(handle,entry,true) || (excluded && same(*excluded,entry)))return false;
            held.emplace_back(std::move(handle));
        }
        return !expected || same(*expected,entry);
    }
};
Handle openFile(const fs::path& file,DWORD extra=0) {
    return Handle(CreateFileW(file.c_str(),GENERIC_READ|extra,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                  FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
}
bool read(const Handle& file,std::string& out,bool unique) {
    Info entry{};
    if(!info(file,entry,false) || (unique && entry.nNumberOfLinks!=1) ||
       entry.nFileSizeHigh || !entry.nFileSizeLow || entry.nFileSizeLow>maxSetupBytes)return false;
    std::string bytes(entry.nFileSizeLow,'\0');
    DWORD count{};
    if(!ReadFile(file.h,bytes.data(),entry.nFileSizeLow,&count,nullptr) || count!=entry.nFileSizeLow)return false;
    out.swap(bytes);
    return true;
}
void discard(const Handle& file) {
    FILE_DISPOSITION_INFO remove{TRUE};
    SetFileInformationByHandle(file.h,FileDispositionInfo,&remove,sizeof(remove));
}
bool writeNew(const fs::path& path,std::string_view bytes) {
    Handle file(CreateFileW(path.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
                            FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(!file)return false;
    DWORD count{};
    if(WriteFile(file.h,bytes.data(),DWORD(bytes.size()),&count,nullptr) && count==bytes.size() &&
       FlushFileBuffers(file.h))return true;
    discard(file);
    return false;
}
fs::path stageFolder(const fs::path& root,const std::string& digest) {
    return root/(L"GW2VR-Update-"+std::wstring(digest.begin(),digest.end()));
}
// Remove only the prior staged copy matching the installed setup byte for
// byte. Never enumerate the user's files or follow a link during cleanup.
void retire(const fs::path& root,const std::string& base,const std::string& target) {
    const auto hash=sha256(base);
    if(hash.size()!=64 || hash==target)return;
    const auto path=stageFolder(root,hash);
    auto dir=directory(path,DELETE);
    Info entry{};
    if(!info(dir,entry,true))return;
    {
        const auto file=openFile(path/setup,DELETE);
        std::string bytes;
        if(!read(file,bytes,true) || bytes!=base)return;
        discard(file);
    }
    discard(dir); // succeeds only when empty
}

struct Attributes {
    LPPROC_THREAD_ATTRIBUTE_LIST list{};
    ~Attributes() {if(list)DeleteProcThreadAttributeList(list);}
};
Result start(const fs::path& exe,std::wstring command,const std::atomic_bool* stop) {
    SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};
    Handle ready(CreateEventW(&security,TRUE,FALSE,nullptr)),accept(CreateEventW(&security,TRUE,FALSE,nullptr));
    if(!ready || !accept)return Result::LaunchFailed;
    HANDLE pass[]={ready.h,accept.h};
    SIZE_T size{};
    InitializeProcThreadAttributeList(nullptr,1,0,&size);
    if(!size || size>65536)return Result::LaunchFailed;
    std::vector<unsigned char> buffer(size);
    Attributes attributes;
    auto* list=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());
    if(!InitializeProcThreadAttributeList(list,1,0,&size))return Result::LaunchFailed;
    attributes.list=list;
    if(!UpdateProcThreadAttribute(list,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,pass,sizeof(pass),nullptr,nullptr))
        return Result::LaunchFailed;
    // Only these two anonymous handles and a minimal private environment cross
    // into the helper. No global environment change or named event races.
    std::wstring env=L"GW2VR_UPDATE_HANDOFF="+std::to_wstring(reinterpret_cast<uintptr_t>(ready.h))+
                     L":"+std::to_wstring(reinterpret_cast<uintptr_t>(accept.h));
    for(auto name:{L"SystemRoot",L"TEMP",L"TMP"}) {
        std::wstring value(32768,L'\0');
        const DWORD n=GetEnvironmentVariableW(name,value.data(),DWORD(value.size()));
        if(!n || n>=value.size())return Result::LaunchFailed;
        env+=L'\0';
        env+=name;env+=L'=';
        env.append(value,0,n);
    }
    env+=L'\0'; // std::wstring supplies the second terminal NUL
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb=sizeof(startup);
    startup.lpAttributeList=list;
    wchar_t system[MAX_PATH]{};
    const auto count=GetSystemDirectoryW(system,DWORD(std::size(system)));
    if(!count || count>=std::size(system))return Result::LaunchFailed;
    PROCESS_INFORMATION process{};
    if(stopped(stop) || !CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,TRUE,
                       CREATE_UNICODE_ENVIRONMENT|EXTENDED_STARTUPINFO_PRESENT|CREATE_NO_WINDOW,
                       env.data(),system,&startup.StartupInfo,&process))return Result::LaunchFailed;
    Handle child(process.hProcess),thread(process.hThread);
    const HANDLE signals[]={child.h,ready.h};
    const auto deadline=GetTickCount64()+readyMs;
    for(;;) {
        if(stopped(stop) || GetTickCount64()>=deadline)return Result::Unconfirmed;
        const auto status=WaitForMultipleObjects(2,signals,FALSE,100);
        if(status==WAIT_TIMEOUT)continue;
        if(status!=WAIT_OBJECT_0+1 || WaitForSingleObject(child.h,0)!=WAIT_TIMEOUT ||
           stopped(stop) || !SetEvent(accept.h))return Result::Unconfirmed;
        break;
    }
    return Result::Scheduled;
}

Result stage(const delivery::Launch& launch,const Manifest& release,const fs::path& game,
             const fs::path& user,std::string& bytes,const std::atomic_bool* stop) {
    const auto path=stageFolder(user,release.digest()),exe=path/setup;
    const bool fresh=CreateDirectoryW(path.c_str(),nullptr)!=FALSE;
    if(!fresh && GetLastError()!=ERROR_ALREADY_EXISTS)return Result::StageFailed;
    auto dir=directory(path,fresh?DELETE:0);
    Info entry{};
    if(!info(dir,entry,true))return Result::StageFailed;
    // A prior attempt may have already staged this signed target. It must
    // verify in place. Never truncate, follow or replace an existing file.
    if(fresh && !writeNew(exe,bytes)) {
        discard(dir);
        return Result::StageFailed;
    }
    std::string().swap(bytes);
    const auto locked=openFile(exe);
    if(!read(locked,bytes,true) || !release.full(bytes))return Result::StageFailed;
    std::string().swap(bytes);
    auto command=L"\""+exe.wstring()+L"\" /quiet /dir \""+game.wstring()+L"\" /waitpid "+
                 std::to_wstring(GetCurrentProcessId());
    if(command.size()>=32767)return Result::StageFailed;
    // All ancestors and the verified read-only image stay pinned through
    // CreateProcessW and until the child acknowledges the live game.
    if(stopped(stop))return Result::LaunchFailed;
    return launch?launch(exe,command):start(exe,std::move(command),stop);
}

Result download(delivery::Source& source,const Manifest& release,const fs::path& game,
                const fs::path& user,std::string& bytes,const std::atomic_bool* stop) {
    const auto prefix=tagged(release.version());
    {
        std::string base;
        Folders setupPath;
        const auto folder=game/L"addons"/L"GW2VR"/L"setup";
        if(setupPath.pin(folder) && read(openFile(folder/setup),base,false)) {
            if(stopped(stop))return Result::DownloadFailed;
            retire(user,base,release.digest());
            if(const auto* patch=release.select(base)) {
                std::string data;
                const auto name=patch->filename();
                if(fetch(source,prefix+std::wstring(name.begin(),name.end()),patch->length,false,data,stop)) {
                    if(!release.apply(base,data,bytes))return Result::Invalid;
                    return Result::Available;
                }
            }
        }
    }
    if(!fetch(source,prefix+setup,release.length(),false,bytes,stop))return Result::DownloadFailed;
    return release.full(bytes)?Result::Available:Result::Invalid;
}
} // namespace

bool delivery::Response::append(std::string_view bytes) {
    if(overflow_ || bytes.size()>remaining()) {
        overflow_=true;
        return false;
    }
    data_.append(bytes);
    return true;
}
Result delivery::check(Source& source,Authority key,pro::Version installed,Manifest& out,
                       const std::atomic_bool* stop) noexcept {
    out={};
    if(stopped(stop))return Result::DownloadFailed;
    if(!key.valid())return Result::NoAuthority;
    if(!installed.valid())return Result::Invalid;
    try {
        std::string data;
        if(!fetch(source,std::wstring(repo)+L"latest/download/"+manifest,maxManifestBytes,true,data,stop))
            return Result::DownloadFailed;
        switch(readManifest(key,data,installed,out)) {
        case ManifestResult::Available:return Result::Available;
        case ManifestResult::Current:return Result::Current;
        case ManifestResult::NoAuthority:return Result::NoAuthority;
        default:return Result::Invalid;
        }
    } catch(...) {return Result::DownloadFailed;}
}
Result delivery::install(Source& source,const Launch& launch,const Manifest& release,
                         const fs::path& game,const fs::path& user,const std::atomic_bool* stop) noexcept {
    if(stopped(stop))return Result::DownloadFailed;
    if(!release.version().valid() || !release.length() || release.digest().size()!=64)return Result::Invalid;
    try {
        if(!localPath(game) || !localPath(user))return Result::StageFailed;
        Info gameId{},userId{};
        Folders roots;
        if(!info(directory(game),gameId,true) || !info(directory(user),userId,true) ||
           !roots.pin(user,&gameId,&userId) || !roots.pin(game,&userId,&gameId))return Result::StageFailed;
        std::string bytes;
        const auto result=download(source,release,game,user,bytes,stop);
        if(result!=Result::Available)return result;
        if(stopped(stop))return Result::DownloadFailed;
        return stage(launch,release,game,user,bytes,stop);
    } catch(...) {return Result::StageFailed;}
}
Result checkUpdate(Authority issuer,pro::Version installed,Manifest& out,const std::atomic_bool* untilStop) noexcept {
    Network source(untilStop);
    return delivery::check(source,issuer,installed,out,untilStop);
}
Result installOnExit(const Manifest& release,const fs::path& game,const fs::path& user,
                     const std::atomic_bool* untilStop) noexcept {
    Network source(untilStop);
    return delivery::install(source,{},release,game,user,untilStop);
}
} // namespace vr::dist
