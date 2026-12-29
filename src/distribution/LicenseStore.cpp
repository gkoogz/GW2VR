#include "LicenseStore.h"
#include <windows.h>
#include <bcrypt.h>
#include <objbase.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <optional>
#include <utility>
#include <vector>

namespace vr::dist {
namespace {
namespace fs=std::filesystem;
using Status=StoreResult;
constexpr wchar_t savedName[]=L"Pro.gw2vrlicense";
constexpr DWORD inaccessible=FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_OFFLINE|
                             FILE_ATTRIBUTE_RECALL_ON_OPEN|FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS;

struct Handle {
    HANDLE h;
    explicit Handle(HANDLE value):h(value) {}
    Handle(Handle&& other) noexcept:h(std::exchange(other.h,INVALID_HANDLE_VALUE)) {}
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    ~Handle(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
    explicit operator bool() const {return h!=INVALID_HANDLE_VALUE;}
};
struct Contents {
    std::array<char,licenseBytes> data{};
    ~Contents(){SecureZeroMemory(data.data(),data.size());}
};

// Walk from a local drive, retaining each directory without delete sharing.
// No child is opened until the parent has passed its reparse-point check.
struct Directory {
    std::vector<Handle> locks;
    bool pin(const fs::path& path,bool saving) {
        if(!path.is_absolute() || path.root_name().native().size()!=2 || path.native().size()>32000 ||
           (saving && !path.has_filename()))return false;
        auto here=path.root_path();
        const auto drive=GetDriveTypeW(here.c_str());
        if(drive!=DRIVE_FIXED && (saving || drive!=DRIVE_REMOVABLE))return false;
        for(const auto& part:path.relative_path()) {
            if(!plain(part.native()))return false;
            here/=part;
            Handle dir(CreateFileW(here.c_str(),FILE_TRAVERSE|FILE_READ_ATTRIBUTES,
                FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_OPEN_NO_RECALL,nullptr));
            BY_HANDLE_FILE_INFORMATION info{};
            if(!dir || !GetFileInformationByHandle(dir.h,&info) || (info.dwFileAttributes&inaccessible) ||
               !(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))return false;
            locks.emplace_back(std::move(dir));
        }
        return true;
    }
    static bool plain(const std::wstring& part) {
        return !part.empty() && part.back()!=L'.' && part.back()!=L' ' &&
            part.find_first_of(L"<>:\"|?*")==part.npos &&
            std::none_of(part.begin(),part.end(),[](auto c){return c<32;});
    }
};
Status inspect(Authority key,const fs::path& path,Contents& bytes) {
    Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_OPEN_NO_RECALL,nullptr));
    if(!file)return GetLastError()==ERROR_FILE_NOT_FOUND?Status::Missing:Status::ReadError;
    BY_HANDLE_FILE_INFORMATION info{};
    if(GetFileType(file.h)!=FILE_TYPE_DISK || !GetFileInformationByHandle(file.h,&info) ||
       (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|inaccessible)) || info.nNumberOfLinks!=1)
        return Status::ReadError;
    if(info.nFileSizeHigh || !info.nFileSizeLow || info.nFileSizeLow>licenseBytes)return Status::Invalid;
    DWORD n{};
    if(!ReadFile(file.h,bytes.data.data(),info.nFileSizeLow,&n,nullptr) || n!=info.nFileSizeLow)
        return Status::ReadError;
    const std::string_view text(bytes.data.data(),n);
    constexpr std::string_view prefix="GW2VR-PRO-1\n";
    if(n==prefix.size()+32+1 && text.substr(0,prefix.size())==prefix &&
       hex(text.substr(prefix.size(),32),32) && text.back()=='\n')return Status::Unsigned;
    switch(license(key,text)) {
    case LicenseResult::Verified:return Status::Verified;
    case LicenseResult::NoAuthority:return Status::NoAuthority;
    default:return Status::Invalid;
    }
}
struct Pending {
    Handle file;
    bool committed{};
    ~Pending() {
        if(!committed && file) {
            FILE_DISPOSITION_INFO remove{TRUE};
            SetFileInformationByHandle(file.h,FileDispositionInfo,&remove,sizeof(remove));
        }
    }
};
Status save(Authority key,const fs::path& dir,const Contents& verified) {
    Directory parent;
    if(!parent.pin(dir,true))return Status::SaveError;
    const auto target=dir/savedName;
    Contents prior;
    const auto old=inspect(key,target,prior);
    if(old==Status::ReadError || old==Status::NoAuthority)return Status::SaveError;
    if(old==Status::Verified && prior.data==verified.data)return Status::Verified;

    std::array<UCHAR,16> random{};
    if(BCryptGenRandom(nullptr,random.data(),ULONG(random.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)
        return Status::SaveError;
    std::wstring name=L".gw2vr-license-";
    constexpr wchar_t alphabet[]=L"0123456789abcdef";
    for(auto c:random) {name+=alphabet[c>>4];name+=alphabet[c&15];}
    const auto temp=dir/(name+L".tmp");
    Pending pending{Handle(CreateFileW(temp.c_str(),GENERIC_WRITE|GENERIC_READ|DELETE,0,nullptr,
                             CREATE_NEW,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr))};
    if(!pending.file)return Status::SaveError;
    const auto h=pending.file.h;
    DWORD n{};
    Contents copy;
    if(!WriteFile(h,verified.data.data(),DWORD(licenseBytes),&n,nullptr) || n!=licenseBytes ||
       !FlushFileBuffers(h) || !SetFilePointerEx(h,{},nullptr,FILE_BEGIN) ||
       !ReadFile(h,copy.data.data(),DWORD(licenseBytes),&n,nullptr) || n!=licenseBytes ||
       copy.data!=verified.data)return Status::SaveError;

    // One same-directory rename commits the flushed bytes. The original
    // file is never truncated or removed first. Do not fall back to copying.
    const auto size=DWORD(target.native().size()*sizeof(wchar_t));
    std::vector<unsigned char> storage(sizeof(FILE_RENAME_INFO)+size);
    auto* rename=reinterpret_cast<FILE_RENAME_INFO*>(storage.data());
    rename->ReplaceIfExists=old!=Status::Missing;
    rename->FileNameLength=size;
    std::memcpy(rename->FileName,target.c_str(),size);
    if(!SetFileInformationByHandle(h,FileRenameInfo,rename,DWORD(storage.size())))return Status::SaveError;
    pending.committed=true;
    return Status::Verified;
}

struct Apartment {
    HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
    ~Apartment(){if(SUCCEEDED(hr))CoUninitialize();}
};
struct DialogTimer {
    IFileOpenDialog* dialog;
    const std::atomic_bool& stopping;
    HWND window{};
    UINT_PTR timer{};
    bool closing{};
    static void CALLBACK tick(HWND source,UINT,UINT_PTR,DWORD) noexcept {
        auto* state=reinterpret_cast<DialogTimer*>(GetWindowLongPtrW(source,GWLP_USERDATA));
        if(!state || state->closing || !state->stopping.load())return;
        state->closing=true;
        state->dialog->Close(HRESULT_FROM_WIN32(ERROR_CANCELLED));
        state->closing=false;
    }
    bool begin() {
        window=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!window)return false;
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(this));
        if(GetWindowLongPtrW(window,GWLP_USERDATA)!=reinterpret_cast<LONG_PTR>(this))return false;
        timer=SetTimer(window,1,100,tick);
        return timer!=0;
    }
    ~DialogTimer() {
        if(!window)return;
        SetWindowLongPtrW(window,GWLP_USERDATA,0);
        if(timer)KillTimer(window,timer);
        // KillTimer does not remove queued WM_TIMER callbacks. Drain ours
        // before the stack frame or the module containing tick can go away.
        MSG message{};
        std::optional<int> quit;
        while(PeekMessageW(&message,window,WM_TIMER,WM_TIMER,PM_REMOVE))
            if(message.message==WM_QUIT)quit=int(message.wParam);
        DestroyWindow(window);
        if(quit)PostQuitMessage(*quit);
    }
};
struct Selected {
    PWSTR path{};
    ~Selected(){CoTaskMemFree(path);}
};
std::optional<Status> choose(const std::atomic_bool& stopping,fs::path& result) {
    Apartment apartment;
    if(FAILED(apartment.hr))return Status::PickerError;
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    if(FAILED(CoCreateInstance(__uuidof(FileOpenDialog),nullptr,CLSCTX_INPROC_SERVER,
                               IID_PPV_ARGS(dialog.GetAddressOf()))))return Status::PickerError;
    FILEOPENDIALOGOPTIONS options{};
    const COMDLG_FILTERSPEC filter{L"GW2VR license",L"*.gw2vrlicense"};
    if(FAILED(dialog->GetOptions(&options)) ||
       FAILED(dialog->SetOptions(options|FOS_DONTADDTORECENT|FOS_NOCHANGEDIR|FOS_NODEREFERENCELINKS|
               FOS_FILEMUSTEXIST|FOS_PATHMUSTEXIST|FOS_FORCEFILESYSTEM|FOS_NOTESTFILECREATE)) ||
       FAILED(dialog->SetFileTypes(1,&filter)) || FAILED(dialog->SetTitle(L"Choose your GW2VR license")))
        return Status::PickerError;
    {
        // The ownerless dialog pumps this worker's messages. No cross-thread
        // COM calls, game-window ownership, detached threads or persistent UI.
        DialogTimer timer{dialog.Get(),stopping};
        if(!timer.begin())return Status::PickerError;
        if(stopping.load())return Status::Cancelled;
        const auto hr=dialog->Show(nullptr);
        if(stopping.load() || hr==HRESULT_FROM_WIN32(ERROR_CANCELLED))return Status::Cancelled;
        if(FAILED(hr))return Status::PickerError;
    }
    Microsoft::WRL::ComPtr<IShellItem> selected;
    Selected path;
    if(FAILED(dialog->GetResult(selected.GetAddressOf())) || !selected ||
       FAILED(selected->GetDisplayName(SIGDN_FILESYSPATH,&path.path)) || !path.path)return Status::ReadError;
    result=path.path;
    return std::nullopt;
}
}

StoreResult loadLicense(Authority key,const fs::path& userDir) noexcept {
    if(!key.valid())return Status::NoAuthority;
    try {
        Directory parent;
        if(!parent.pin(userDir,true))return Status::ReadError;
        Contents data;
        return inspect(key,userDir/savedName,data);
    } catch(...) {return Status::ReadError;}
}
StoreResult activateLicense(Authority key,const fs::path& userDir,const fs::path& selectedFile) noexcept {
    if(!key.valid())return Status::NoAuthority;
    Contents data;
    try {
        if(!Directory::plain(selectedFile.filename().native()) ||
           CompareStringOrdinal(selectedFile.extension().c_str(),-1,L".gw2vrlicense",-1,TRUE)!=CSTR_EQUAL)
            return Status::Invalid;
        Directory source;
        if(!source.pin(selectedFile.parent_path(),false))return Status::ReadError;
        const auto result=inspect(key,selectedFile,data);
        if(result!=Status::Verified)return result==Status::Missing?Status::ReadError:result;
    } catch(...) {return Status::ReadError;}
    try {return save(key,userDir,data);}
    catch(...) {return Status::SaveError;}
}
StoreResult pickLicense(Authority key,const fs::path& userDir,const std::atomic_bool& stopping) noexcept {
    if(stopping.load())return Status::Cancelled;
    if(!key.valid())return Status::NoAuthority;
    try {
        fs::path selected;
        const auto error=choose(stopping,selected);
        if(stopping.load())return Status::Cancelled;
        return error?*error:activateLicense(key,userDir,selected);
    } catch(...) {return Status::PickerError;}
}
pro::Activation activationStatus(StoreResult result) noexcept {
    using State=pro::Activation;
    switch(result) {
    case Status::Missing:case Status::Verified:case Status::Cancelled:return State::Idle;
    case Status::Unsigned:return State::Unsigned;
    case Status::Invalid:return State::Invalid;
    case Status::ReadError:return State::ReadError;
    default:return State::Unavailable;
    }
}
} // namespace vr::dist
