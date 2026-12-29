#include "Probe.h"
#include <algorithm>
#include <bcrypt.h>
#include <tlhelp32.h>
#include <memory>
#include <shlobj.h>

namespace setup {
namespace {
struct Handle {
    HANDLE h{};
    explicit Handle(HANDLE v):h(v==INVALID_HANDLE_VALUE?nullptr:v) {}
    ~Handle() { if(h) CloseHandle(h); }
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    explicit operator bool() const { return h!=nullptr; }
};
struct Hasher {
    BCRYPT_ALG_HANDLE algorithm{};
    BCRYPT_HASH_HANDLE hash{};
    bool ok{};
    Hasher() {
        ok=BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0 &&
            BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
    }
    ~Hasher() { if(hash) BCryptDestroyHash(hash); if(algorithm) BCryptCloseAlgorithmProvider(algorithm,0); }
    void add(const void* data,size_t size) {
        auto p=static_cast<const unsigned char*>(data);
        while(ok && size) {
            const auto n=ULONG(std::min<size_t>(size,1<<20));
            ok=BCryptHashData(hash,const_cast<PUCHAR>(p),n,0)>=0;
            p+=n; size-=n;
        }
    }
    std::string text() {
        unsigned char raw[32];
        if(!ok || BCryptFinishHash(hash,raw,sizeof raw,0)<0) return {};
        std::string out;
        for(const auto b:raw) { out+="0123456789abcdef"[b>>4]; out+="0123456789abcdef"[b&15]; }
        return out;
    }
};
HANDLE openRead(const fs::path& path) {
    return CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
}
constexpr uint64_t largest=256ull<<20;
bool readAll(const fs::path& path,std::string& out,uint64_t limit) {
    Handle file(openRead(path));
    LARGE_INTEGER size{};
    if(!file || !GetFileSizeEx(file.h,&size) || uint64_t(size.QuadPart)>limit) return false;
    out.resize(size_t(size.QuadPart));
    for(size_t at=0;at<out.size();) {
        DWORD got{};
        if(!ReadFile(file.h,out.data()+at,DWORD(std::min<size_t>(out.size()-at,1<<20)),&got,nullptr) || !got) return false;
        at+=got;
    }
    return true;
}
std::wstring regText(HKEY hive,const std::wstring& key,const wchar_t* name,DWORD view=0) {
    wchar_t text[2048];
    DWORD size=sizeof text;
    if(RegGetValueW(hive,key.c_str(),name,RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ|view,nullptr,text,&size)) return {};
    return text;
}
fs::path known(REFKNOWNFOLDERID id) {
    PWSTR text{};
    fs::path out;
    if(SUCCEEDED(SHGetKnownFolderPath(id,0,nullptr,&text))) out=text;
    CoTaskMemFree(text);
    return out;
}
bool identity(const fs::path& path,BY_HANDLE_FILE_INFORMATION& info) {
    Handle file(CreateFileW(path.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr));
    return file && GetFileInformationByHandle(file.h,&info);
}
bool sameId(const BY_HANDLE_FILE_INFORMATION& x,const BY_HANDLE_FILE_INFORMATION& y) {
    return x.dwVolumeSerialNumber==y.dwVolumeSerialNumber &&
        x.nFileIndexHigh==y.nFileIndexHigh && x.nFileIndexLow==y.nFileIndexLow;
}
}
std::string sha256(const void* data,size_t size) { Hasher h; h.add(data,size); return h.text(); }
std::string hashFile(const fs::path& path) {
    Handle file(openRead(path));
    if(!file) return {};
    Hasher h;
    std::vector<char> block(1<<18);
    for(;;) {
        DWORD got{};
        if(!ReadFile(file.h,block.data(),DWORD(block.size()),&got,nullptr)) return {};
        if(!got) return h.text();
        h.add(block.data(),got);
    }
}
std::optional<std::string> readText(const fs::path& path,size_t limit) {
    std::string out;
    if(!readAll(path,out,limit)) return {};
    return out;
}

Image readImage(std::string_view b) {
    Image out;
    const auto at=[&](size_t offset,auto& value) {
        if(offset>b.size() || b.size()-offset<sizeof value) return false;
        memcpy(&value,b.data()+offset,sizeof value);
        return true;
    };
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS64 nt;
    if(!at(0,dos) || dos.e_magic!=IMAGE_DOS_SIGNATURE || dos.e_lfanew<0 || !at(size_t(dos.e_lfanew),nt) ||
        nt.Signature!=IMAGE_NT_SIGNATURE || nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64 ||
        nt.OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC || nt.FileHeader.NumberOfSections>96) return out;
    std::vector<IMAGE_SECTION_HEADER> sections(nt.FileHeader.NumberOfSections);
    const size_t table=size_t(dos.e_lfanew)+offsetof(IMAGE_NT_HEADERS64,OptionalHeader)+nt.FileHeader.SizeOfOptionalHeader;
    for(size_t i=0;i<sections.size();++i) if(!at(table+i*sizeof(IMAGE_SECTION_HEADER),sections[i])) return out;
    // A cut-off download still has good headers, so the data must be there too.
    for(const auto& s:sections) if(uint64_t(s.PointerToRawData)+s.SizeOfRawData>b.size()) return out;
    const auto offset=[&](uint32_t rva)->size_t {
        for(const auto& s:sections)
            if(rva>=s.VirtualAddress && rva-s.VirtualAddress<s.SizeOfRawData) return size_t(s.PointerToRawData)+(rva-s.VirtualAddress);
        return b.npos;
    };
    const auto name=[&](uint32_t rva) {
        const auto from=offset(rva);
        if(from>=b.size()) return std::string{};
        const auto end=b.find('\0',from);
        return end==b.npos || end-from>512?std::string{}:std::string(b.substr(from,end-from));
    };
    out.valid=true;
    out.linker=nt.OptionalHeader.MajorLinkerVersion*100u+nt.OptionalHeader.MinorLinkerVersion;
    const auto dir=[&](unsigned i){return i<nt.OptionalHeader.NumberOfRvaAndSizes?nt.OptionalHeader.DataDirectory[i].VirtualAddress:0u;};
    IMAGE_EXPORT_DIRECTORY ex;
    if(const auto rva=dir(IMAGE_DIRECTORY_ENTRY_EXPORT); rva && at(offset(rva),ex)) {
        const auto names=offset(ex.AddressOfNames);
        for(uint32_t i=0;names!=b.npos && i<std::min<uint32_t>(ex.NumberOfNames,20000);++i) {
            uint32_t text;
            if(!at(names+size_t(i)*4,text)) break;
            if(auto n=name(text);!n.empty()) out.exports.push_back(std::move(n));
        }
    }
    if(const auto rva=dir(IMAGE_DIRECTORY_ENTRY_IMPORT)) {
        IMAGE_IMPORT_DESCRIPTOR d;
        for(uint32_t i=0;i<1000 && at(offset(rva+i*uint32_t(sizeof d)),d) && d.Name;++i) out.imports.push_back(name(d.Name));
    }
    return out;
}
FileFacts inspect(const fs::path& path) {
    FileFacts f;
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&data)) {
        const auto e=GetLastError();
        // Present but unreadable still occupies the name.
        f.exists=e!=ERROR_FILE_NOT_FOUND && e!=ERROR_PATH_NOT_FOUND;
        return f;
    }
    f.exists=true;
    if(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) return f;
    f.size=uint64_t(data.nFileSizeHigh)<<32|data.nFileSizeLow;
    std::string bytes;
    if(!readAll(path,bytes,largest)) return f;
    f.sha=sha256(bytes.data(),bytes.size());
    auto image=readImage(bytes);
    f.pe64=image.valid;
    if(!image.valid) return f;
    f.exports=std::move(image.exports);
    f.oldMarker=bytes.find("GW2 VR Material Lab")!=bytes.npos ||
        bytes.find("Head-tracked OpenXR projection with optional GW2 Good Render")!=bytes.npos;
    DWORD unused{};
    const auto size=GetFileVersionInfoSizeExW(FILE_VER_GET_NEUTRAL,path.c_str(),&unused);
    std::vector<unsigned char> info(size);
    if(!size || !GetFileVersionInfoExW(FILE_VER_GET_NEUTRAL,path.c_str(),0,size,info.data())) return f;
    VS_FIXEDFILEINFO* fixed{};
    UINT n{};
    if(VerQueryValueW(info.data(),L"\\",reinterpret_cast<void**>(&fixed),&n) && n>=sizeof *fixed)
        f.version=std::to_wstring(HIWORD(fixed->dwFileVersionMS))+L"."+std::to_wstring(LOWORD(fixed->dwFileVersionMS))+L"."+
            std::to_wstring(HIWORD(fixed->dwFileVersionLS))+L"."+std::to_wstring(LOWORD(fixed->dwFileVersionLS));
    struct Language { WORD language,page; }* languages{};
    if(!VerQueryValueW(info.data(),L"\\VarFileInfo\\Translation",reinterpret_cast<void**>(&languages),&n) || n<sizeof(Language)) return f;
    const auto text=[&](const wchar_t* key) {
        wchar_t query[80];
        swprintf_s(query,L"\\StringFileInfo\\%04x%04x\\%s",languages->language,languages->page,key);
        wchar_t* value{};
        UINT chars{};
        if(!VerQueryValueW(info.data(),query,reinterpret_cast<void**>(&value),&chars) || !chars) return std::wstring{};
        return std::wstring(value,wcsnlen(value,std::min<UINT>(chars,256)));
    };
    f.product=text(L"ProductName"); f.description=text(L"FileDescription"); f.company=text(L"CompanyName");
    return f;
}

Snapshot look(const fs::path& root,const std::vector<Payload>& payloads) {
    Snapshot s;
    if(auto text=readText(root/manifestPath)) s.manifestText=std::move(*text);
    const auto manifest=Manifest::read(s.manifestText).value_or(Manifest{});
    const auto add=[&](const std::wstring& path) {
        if(!matters(path,manifest,payloads) || s.files.count(path)) return;
        auto f=inspect(root/path);
        if(f.exists) s.files.emplace(path,std::move(f));
    };
    for(const auto* slot:slots) { add(slot); add(nextOf(slot)); }
    for(const auto& p:payloads) if(!p.path.empty()) add(p.path);
    for(const auto& f:manifest.files) add(f.path);
    for(const auto& m:manifest.moved) { add(m.from); add(m.to); }
    BY_HANDLE_FILE_INFORMATION top{};
    identity(root,top);
    for(const auto* dir:{addons,home,runtimeDir,setupDir}) {
        const auto attributes=GetFileAttributesW((root/dir).c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES || !(attributes&FILE_ATTRIBUTE_DIRECTORY)) continue;
        s.dirs.push_back(dir);
        s.link=s.link || (attributes&FILE_ATTRIBUTE_REPARSE_POINT);
        BY_HANDLE_FILE_INFORMATION info{};
        s.otherDrive=s.otherDrive || !identity(root/dir,info) || info.dwVolumeSerialNumber!=top.dwVolumeSerialNumber;
    }
    std::error_code e;
    for(fs::directory_iterator it(root/addons,e),end;!e && it!=end;it.increment(e)) {
        const auto name=std::wstring(addons)+L"\\"+it->path().filename().wstring(),ext=lower(it->path().extension().wstring());
        std::error_code ignored;
        // Old renamed backups stay unread. There can be a hundred megabytes of them.
        if((ext==L".dll" || lower(name).find(L".nexus.disabled")!=name.npos) && !it->is_directory(ignored)) add(name);
    }
    e.clear();
    int seen=0;
    for(fs::recursive_directory_iterator it(root/home,fs::directory_options::skip_permission_denied,e),end;
        !e && it!=end && ++seen<50000;it.increment(e)) {
        std::error_code ignored;
        const auto rel=std::wstring(home)+L"\\"+it->path().lexically_relative(root/home).wstring();
        if(!it->is_directory(ignored)) add(rel);
        else if(same(rel,std::wstring(runtimeDir)+L"\\GoodRender")) s.dirs.push_back(rel);
    }
    return s;
}

bool sameFile(const fs::path& a,const fs::path& b) {
    BY_HANDLE_FILE_INFORMATION x{},y{};
    return identity(a,x) && identity(b,y) && sameId(x,y);
}
bool isGame(const fs::path& root) {
    std::error_code e;
    if(!root.is_absolute() || !fs::is_regular_file(root/L"Gw2.dat",e)) return false;
    // The header is enough. The game is far larger than any add-on.
    Handle file(openRead(root/L"Gw2-64.exe"));
    char head[4096]{};
    DWORD got{};
    if(!file || !ReadFile(file.h,head,sizeof head,&got,nullptr)) return false;
    IMAGE_DOS_HEADER dos;
    memcpy(&dos,head,sizeof dos);
    IMAGE_NT_HEADERS64 nt;
    if(dos.e_magic!=IMAGE_DOS_SIGNATURE || dos.e_lfanew<0 || size_t(dos.e_lfanew)+sizeof nt>got) return false;
    memcpy(&nt,head+dos.e_lfanew,sizeof nt);
    return nt.Signature==IMAGE_NT_SIGNATURE && nt.FileHeader.Machine==IMAGE_FILE_MACHINE_AMD64;
}
namespace {
// A handoff must come directly from the live game. Any uncertainty about
// other copies of the game blocks an unattended update.
bool processBusy(const fs::path& root,bool strict,DWORD parent=0) {
    Handle list(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));
    if(!list) return strict;
    bool direct=!parent;
    PROCESSENTRY32W entry{sizeof entry};
    for(BOOL more=Process32FirstW(list.h,&entry);more;more=Process32NextW(list.h,&entry)) {
        if(parent && entry.th32ProcessID==GetCurrentProcessId()) direct=entry.th32ParentProcessID==parent;
        if(entry.th32ProcessID==parent || !same(entry.szExeFile,L"Gw2-64.exe")) continue;
        Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|(strict?SYNCHRONIZE:0),FALSE,entry.th32ProcessID));
        wchar_t path[32768];
        DWORD size=DWORD(std::size(path));
        // A game we cannot look at may be the one in this folder.
        if(!process) { if(GetLastError()==ERROR_INVALID_PARAMETER) continue; return true; }
        if(strict && WaitForSingleObject(process.h,0)==WAIT_OBJECT_0) continue;
        if(!QueryFullProcessImageNameW(process.h,0,path,&size)) return true;
        BY_HANDLE_FILE_INFORMATION a{},b{};
        if(!identity(path,a) || !identity(root/L"Gw2-64.exe",b)) { if(strict) return true; }
        else if(sameId(a,b)) return true;
    }
    return !direct || (strict && GetLastError()!=ERROR_NO_MORE_FILES);
}
bool filesInUse(const fs::path& root) {
    // Windows lets a loaded DLL be renamed, but not be opened for writing.
    for(const auto& path:{fs::path(slots[0]),fs::path(slots[1]),fs::path(slots[2]),fs::path(corePath)}) {
        if(GetFileAttributesW((root/path).c_str())==INVALID_FILE_ATTRIBUTES) continue;
        Handle file(CreateFileW((root/path).c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr));
        if(!file && GetLastError()==ERROR_SHARING_VIOLATION) return true;
    }
    return false;
}
bool created(HANDLE process,FILETIME& stamp) {
    FILETIME end{},kernel{},user{};
    return GetProcessTimes(process,&stamp,&end,&kernel,&user)!=FALSE;
}
bool acknowledge(HANDLE parent) {
    // Main requires this private environment entry for all shipped helpers.
    // Handle values are inherited through a two-entry process attribute list.
    wchar_t text[64]{};
    const DWORD length=GetEnvironmentVariableW(L"GW2VR_UPDATE_HANDOFF",text,DWORD(std::size(text)));
    if(!length) return GetLastError()==ERROR_ENVVAR_NOT_FOUND;
    if(length>=std::size(text)) return false;
    size_t at{};
    const auto event=[&](wchar_t delimiter)->HANDLE {
        uintptr_t value{};
        while(at<length && text[at]>=L'0' && text[at]<=L'9') {
            const auto n=uintptr_t(text[at++]-L'0');
            if(value>(UINTPTR_MAX-n)/10) return nullptr;
            value=value*10+n;
        }
        if(!value || text[at++]!=delimiter) return nullptr;
        const auto handle=reinterpret_cast<HANDLE>(value);
        DWORD flags{};
        return GetHandleInformation(handle,&flags) && (flags&HANDLE_FLAG_INHERIT) &&
               WaitForSingleObject(handle,0)==WAIT_TIMEOUT?handle:nullptr;
    };
    const auto ready=event(L':');
    if(!ready) return false;
    const auto accepted=event(L'\0');
    if(!accepted || accepted==ready) return false;
    const Handle first(ready),second(accepted);
    const HANDLE signals[]={accepted,parent};
    // A host timeout, an early parent exit or a lost acknowledgment cancels
    // the update rather than leaving a helper that may later change files.
    return SetEvent(ready) && WaitForMultipleObjects(2,signals,FALSE,10000)==WAIT_OBJECT_0;
}
}
bool gameRunning(const fs::path& root) {
    return processBusy(root,false) || filesInUse(root);
}
GameExit::~GameExit() { if(image_!=INVALID_HANDLE_VALUE) CloseHandle(image_); }
bool GameExit::wait(const fs::path& root,DWORD parent) {
    if(!parent || parent==GetCurrentProcessId() || image_!=INVALID_HANDLE_VALUE) return false;
    Handle process(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,parent));
    FILETIME game{},started{};
    if(!process || !created(process.h,game) || !created(GetCurrentProcess(),started) ||
       CompareFileTime(&game,&started)>=0) return false;
    std::wstring path(32768,L'\0');
    DWORD size=DWORD(path.size());
    if(!QueryFullProcessImageNameW(process.h,0,path.data(),&size)) return false;
    path.resize(size);
    const fs::path actual(path),expected=root/L"Gw2-64.exe";
    BY_HANDLE_FILE_INFORMATION folder{},file{};
    if(!same(actual.filename().wstring(),L"Gw2-64.exe") || !identity(actual.parent_path(),folder_) ||
       !identity(root,folder) || !sameId(folder_,folder) || !identity(actual,file_) ||
       !identity(expected,file) || !sameId(file_,file) || processBusy(root,true,parent)) return false;
    // A PID is reusable. Only the exact pre-existing, still-live parent
    // process may signal this wait. Never terminate it or wait by image name.
    if(WaitForSingleObject(process.h,0)!=WAIT_TIMEOUT || !acknowledge(process.h) ||
       WaitForSingleObject(process.h,INFINITE)!=WAIT_OBJECT_0 || !isGame(root)) return false;
    // All reads of the game header are done. Briefly deny another open of
    // this executable while installing. Setup only needs metadata from now on.
    image_=CreateFileW(expected.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    return image_!=INVALID_HANDLE_VALUE && GetFileInformationByHandle(image_,&file) &&
        !(file.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) && sameId(file_,file) && !busy(root);
}
bool GameExit::busy(const fs::path& root) const {
    BY_HANDLE_FILE_INFORMATION folder{},file{};
    return image_==INVALID_HANDLE_VALUE || !identity(root,folder) || !sameId(folder_,folder) ||
        !identity(root/L"Gw2-64.exe",file) || !sameId(file_,file) ||
        processBusy(root,true) || filesInUse(root);
}
DWORD writeError(const fs::path& root) {
    for(const auto& dir:{root,root/addons,root/home,root/setupDir}) {
        const auto attributes=GetFileAttributesW(dir.c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES) continue;
        const auto probe=dir/(L"gw2vr-setup-"+std::to_wstring(GetCurrentProcessId())+L".probe");
        Handle file(CreateFileW(probe.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,FILE_FLAG_DELETE_ON_CLOSE,nullptr));
        if(!file) return GetLastError();
    }
    return 0;
}
bool elevated() {
    HANDLE raw{};
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&raw)) return false;
    Handle token(raw);
    TOKEN_ELEVATION state{};
    DWORD size{};
    return GetTokenInformation(raw,TokenElevation,&state,sizeof state,&size) && state.TokenIsElevated;
}

std::vector<fs::path> findGames(const std::wstring& ownKey) {
    std::vector<fs::path> out;
    const auto add=[&](const fs::path& dir) {
        if(dir.empty() || !isGame(dir)) return;
        for(const auto& have:out) if(sameFile(have/L"Gw2-64.exe",dir/L"Gw2-64.exe")) return;
        auto clean=dir.lexically_normal();
        out.push_back(clean.has_filename()?clean:clean.parent_path());
    };
    wchar_t self[32768]{};
    GetModuleFileNameW(nullptr,self,DWORD(std::size(self)));
    const fs::path here=fs::path(self).parent_path();
    add(here);
    if(here.has_parent_path()) add(here.parent_path().parent_path().parent_path());   // from addons\GW2VR\setup
    std::error_code e;
    for(fs::directory_iterator it(known(FOLDERID_RoamingAppData)/L"Guild Wars 2",e),end;!e && it!=end;it.increment(e)) {
        const auto name=lower(it->path().filename().wstring());
        if(name.compare(0,11,L"gfxsettings")==0 && it->path().extension()==L".xml")
            if(const auto text=readText(it->path())) add(gameFromSettings(*text));
    }
    for(const fs::path steam:{fs::path(regText(HKEY_CURRENT_USER,L"Software\\Valve\\Steam",L"SteamPath")),
            fs::path(regText(HKEY_LOCAL_MACHINE,L"SOFTWARE\\WOW6432Node\\Valve\\Steam",L"InstallPath"))}) {
        if(steam.empty()) continue;
        std::vector<std::wstring> libraries{steam.wstring()};
        if(const auto text=readText(steam/L"steamapps\\libraryfolders.vdf"))
            for(auto& l:steamLibraries(*text)) libraries.push_back(std::move(l));
        for(const fs::path library:libraries)
            if(const auto text=readText(library/L"steamapps\\appmanifest_1284210.acf"))
                if(const auto name=steamInstallDir(*text);!name.empty()) add(library/L"steamapps\\common"/name);
    }
    const auto entries=[&](HKEY hive,const std::wstring& base,REGSAM view,DWORD flag) {
        HKEY key{};
        if(RegOpenKeyExW(hive,base.c_str(),0,KEY_READ|view,&key)) return;
        wchar_t name[256];
        for(DWORD i=0,size=256;!RegEnumKeyExW(key,i,name,&size,nullptr,nullptr,nullptr,nullptr);++i,size=256) {
            const auto sub=base+L"\\"+name;
            if(lower(name).compare(0,6,L"gw2vr-")==0 || same(name,L"Steam App 1284210") ||
                lower(regText(hive,sub,L"DisplayName",flag)).compare(0,12,L"guild wars 2")==0)
                add(regText(hive,sub,L"InstallLocation",flag));
        }
        RegCloseKey(key);
    };
    entries(HKEY_CURRENT_USER,ownKey,0,0);
    entries(HKEY_LOCAL_MACHINE,uninstallKey,KEY_WOW64_64KEY,RRF_SUBKEY_WOW6464KEY);
    entries(HKEY_LOCAL_MACHINE,uninstallKey,KEY_WOW64_32KEY,RRF_SUBKEY_WOW6432KEY);
    // Not confirmed on a real install of the ArenaNet or Epic launcher.
    for(const DWORD view:{RRF_SUBKEY_WOW6464KEY,RRF_SUBKEY_WOW6432KEY}) {
        const fs::path path=regText(HKEY_LOCAL_MACHINE,L"SOFTWARE\\ArenaNet\\Guild Wars 2",L"Path",view);
        add(path);
        add(path.parent_path());
    }
    e.clear();
    for(fs::directory_iterator it(known(FOLDERID_ProgramData)/L"Epic\\EpicGamesLauncher\\Data\\Manifests",e),end;!e && it!=end;it.increment(e))
        if(it->path().extension()==L".item")
            if(const auto text=readText(it->path())) add(gameFromEpic(*text));
    add(known(FOLDERID_ProgramFiles)/L"Guild Wars 2");
    add(known(FOLDERID_ProgramFilesX86)/L"Guild Wars 2");
    return out;
}

VrRuntime readVrRuntime() {
    return vrRuntime(regText(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Khronos\\OpenXR\\1",L"ActiveRuntime",RRF_SUBKEY_WOW6464KEY),
        GetEnvironmentVariableW(L"XR_RUNTIME_JSON",nullptr,0)!=0,
        [](const std::wstring& path){return readText(path);},
        [](const std::wstring& path){std::error_code e;return fs::is_regular_file(path,e);});
}
std::wstring runtimeNotice(unsigned linker) {
    const auto system=known(FOLDERID_System);
    std::wstring oldest;
    for(const auto* name:{L"msvcp140.dll",L"vcruntime140.dll",L"vcruntime140_1.dll"}) {
        const auto f=inspect(system/name);
        const auto version=f.version.empty()?std::wstring(L"0"):f.version;
        if(oldest.empty() || compareVersions(version,oldest)<0) oldest=version;
    }
    if(compareVersions(oldest,std::to_wstring(linker/100)+L"."+std::to_wstring(linker%100))>=0) return {};
    return std::wstring(L"The Microsoft Visual C++ runtime on this PC is ")+(oldest==L"0"?L"missing":L"too old")+
        L". GW2VR needs it to draw into the game world. <a href=\"runtime\">Get it from Microsoft</a>";
}

std::wstring folderId(const fs::path& root) {
    std::error_code e;
    auto full=fs::canonical(root,e).wstring();
    if(e) full=root.lexically_normal().wstring();
    while(!full.empty() && full.back()==L'\\') full.pop_back();
    const auto text=utf8(lower(full));
    return wide(sha256(text.data(),text.size()).substr(0,8));
}
LSTATUS registerApp(const Registration& r,const fs::path& root,const std::wstring& version,uint64_t bytes) {
    HKEY key{};
    const auto name=r.base+L"\\GW2VR-"+folderId(root);
    if(const auto e=RegCreateKeyExW(r.hive,name.c_str(),0,nullptr,0,KEY_WRITE|KEY_WOW64_64KEY,nullptr,&key,nullptr)) return e;
    LSTATUS error=0;
    const auto text=[&](const wchar_t* value,const std::wstring& data) {
        if(!error) error=RegSetValueExW(key,value,0,REG_SZ,reinterpret_cast<const BYTE*>(data.c_str()),DWORD((data.size()+1)*sizeof(wchar_t)));
    };
    const auto numberValue=[&](const wchar_t* value,DWORD data) {
        if(!error) error=RegSetValueExW(key,value,0,REG_DWORD,reinterpret_cast<const BYTE*>(&data),sizeof data);
    };
    const auto exe=quoteArg((root/setupCopy).wstring()),remove=exe+L" /uninstall /dir "+quoteArg(root.wstring());
    text(L"DisplayName",L"GW2VR"); text(L"DisplayVersion",version); text(L"Publisher",L"GW2VR");
    text(L"InstallLocation",root.wstring()); text(L"DisplayIcon",(root/setupCopy).wstring());
    text(L"UninstallString",remove); text(L"QuietUninstallString",remove+L" /quiet");
    text(L"ModifyPath",exe+L" /repair /dir "+quoteArg(root.wstring()));
    numberValue(L"EstimatedSize",DWORD(std::min<uint64_t>(bytes>>10,0x7fffffff))); numberValue(L"NoRepair",1);
    RegCloseKey(key);
    if(error) unregisterApp(r,root);
    return error;
}
void unregisterApp(const Registration& r,const fs::path& root) {
    RegDeleteKeyExW(r.hive,(r.base+L"\\GW2VR-"+folderId(root)).c_str(),KEY_WOW64_64KEY,0);
}
}
