#include "CaptureStorage.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>

namespace vr::audit::storage {
namespace {
namespace fs=std::filesystem;
struct File {
    HANDLE value{INVALID_HANDLE_VALUE};
    ~File() {close();}
    bool valid() const noexcept {return value!=INVALID_HANDLE_VALUE;}
    void close() noexcept {
        if(valid()) CloseHandle(value);
        value=INVALID_HANDLE_VALUE;
    }
};
struct Search {
    HANDLE value;
    ~Search() {if(value!=INVALID_HANDLE_VALUE) FindClose(value);}
};

// Compare actual volumes as well as drive letters. Junctions, subst
// drives and alternate mount points must not send recordings back to
// the Windows volume.
bool volume(const fs::path& dir,std::wstring& identity) {
    File handle;
    handle.value=CreateFileW(dir.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                             nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(!handle.valid()) return false;
    wchar_t buf[1024]{};
    DWORD n=GetFinalPathNameByHandleW(handle.value,buf,DWORD(std::size(buf)),VOLUME_NAME_GUID);
    if(!n || n>=std::size(buf)) return false;
    identity.assign(buf,n);
    auto p=identity.find(L'}');
    if(p==std::wstring::npos) return false;
    identity.resize(p+1);
    return true;
}
bool safeRoot(const fs::path& root,const fs::path& run,bool nested) {
    if(!root.is_absolute() || root.root_name().native().size()!=2 ||
       root==root.root_path() || root!=root.lexically_normal() || run!=run.lexically_normal() ||
       GetDriveTypeW(root.root_path().c_str())!=DRIVE_FIXED) return false;
    if(!run.is_absolute() || run==run.root_path()) return false;
    bool inside=false;
    for(auto path=run; path!=path.root_path(); path=path.parent_path()) {
        if(path!=run && (nested || path==run.parent_path()) &&
           _wcsicmp(path.c_str(),root.c_str())==0) inside=true;
        if(path.filename()==L"." || path.filename()==L"..") return false;
        auto a=GetFileAttributesW(path.c_str());
        if(a==INVALID_FILE_ATTRIBUTES || !(a&FILE_ATTRIBUTE_DIRECTORY) || a&FILE_ATTRIBUTE_REPARSE_POINT)
            return false;
    }
    if(!inside) return false;
    wchar_t win[MAX_PATH]{};
    auto count=GetWindowsDirectoryW(win,MAX_PATH);
    std::wstring os,where;
    return count && count<MAX_PATH && volume(win,os) && volume(root,where) &&
           _wcsicmp(os.c_str(),where.c_str())!=0;
}

// Count every file and every retained take, even after a directory
// rename. Counting hard links conservatively can only reduce headroom.
bool inventory(const fs::path& folder,Bytes& total,Bytes limit,unsigned depth=0) {
    if(depth>128) return false;
    WIN32_FIND_DATAW d{};
    Search it{FindFirstFileExW((folder/L"*").c_str(),FindExInfoBasic,&d,
                                FindExSearchNameMatch,nullptr,FIND_FIRST_EX_LARGE_FETCH)};
    if(it.value==INVALID_HANDLE_VALUE) return GetLastError()==ERROR_FILE_NOT_FOUND;
    do {
        if(d.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) return false;
        if(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) {
            if(!wcscmp(d.cFileName,L".") || !wcscmp(d.cFileName,L"..")) continue;
            if(!inventory(folder/d.cFileName,total,limit,depth+1)) return false;
        } else {
            const Bytes size=(Bytes(d.nFileSizeHigh)<<32)|d.nFileSizeLow;
            if(size>=limit-total) {total=limit;return false;}
            total+=size;
        }
    } while(FindNextFileW(it.value,&d));
    return GetLastError()==ERROR_NO_MORE_FILES;
}

struct Session {
    std::mutex lock;
    std::atomic<bool> blocked{true};
    File lease;
    std::wstring drive;
    Budget budget{};
    Bytes floor{},initialWrites{},charged{},untilCheck{},checkAt{};
    bool stop() noexcept {
        if(!blocked.exchange(true))
            OutputDebugStringA("GW2VR stopped the diagnostic recording at the storage limit.\n");
        return false;
    }
} state;
constexpr Bytes interval=32ULL<<20;
} // namespace

static const char* openBudget(const char* root,const char* run,Bytes limit,Bytes floor,bool nested) noexcept {
    try {
        std::lock_guard<std::mutex> guard(state.lock);
        if(state.lease.valid()) return "An active capture already owns the storage budget.";
        if(!root || !*root || !run || !*run)
            return "Configure GW2VR_CAPTURE_ROOT on a separate drive to enable recording.";
        fs::path base(root),output(run);
        if(!output.has_filename()) output=output.parent_path();
        base.make_preferred();
        output.make_preferred();
        if(!safeRoot(base,output,nested))
            return "Choose an existing folder under GW2VR_CAPTURE_ROOT on a non-system data drive.";
        limit=(std::min)(limit,rootLimit);
        floor=(std::max)(floor,freeFloor);
        File claim;
        claim.value=CreateFileW((base/L".gw2vr-recording.lock").c_str(),GENERIC_READ|GENERIC_WRITE,
            0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(!claim.valid()) return "Capture directory busy or inaccessible.";
        Bytes total=0;
        if(!limit || !inventory(base,total,limit))
            return total>=limit ? "GW2VR recording folder is at its storage limit." :
                                  "Unable to count recording storage safely. Check permissions and links.";
        ULARGE_INTEGER available{};
        IO_COUNTERS counters{};
        state.drive=base.root_path().native();
        if(!GetDiskFreeSpaceExW(state.drive.c_str(),&available,nullptr,nullptr) ||
           !GetProcessIoCounters(GetCurrentProcess(),&counters) ||
           !state.budget.reset(limit,total,available.QuadPart,floor))
            return "Insufficient recording budget or free disk reserve.";
        state.floor=floor;
        state.initialWrites=counters.WriteTransferCount;
        state.charged=0;
        state.untilCheck=interval;
        state.checkAt=GetTickCount64()+1000;
        state.lease.value=claim.value;
        claim.value=INVALID_HANDLE_VALUE;
        state.blocked=false;
        return nullptr;
    } catch(...) {return "Could not establish a recording storage budget.";}
}

const char* begin(const char* root,const char* run,Bytes limit,Bytes floor) noexcept {
    return openBudget(root,run,limit,floor,false);
}
const char* beginReplay(const char* root,const char* run) noexcept {
    return openBudget(root,run,rootLimit,freeFloor,true);
}
bool reserve(Bytes bytes) noexcept {
    if(state.blocked.load()) return false;
    std::lock_guard<std::mutex> guard(state.lock);
    if(state.blocked.load() || !state.lease.valid()) return false;
    const auto now=GetTickCount64();
    if(now>=state.checkAt || bytes>=state.untilCheck) {
        // The process write counter also covers small text logs and
        // auxiliary exports without charging every line individually.
        ULARGE_INTEGER available{};
        IO_COUNTERS counters{};
        if(!GetDiskFreeSpaceExW(state.drive.c_str(),&available,nullptr,nullptr) ||
           available.QuadPart<=state.floor || available.QuadPart-state.floor<=margin ||
           !GetProcessIoCounters(GetCurrentProcess(),&counters) ||
           counters.WriteTransferCount<state.initialWrites) return state.stop();
        const Bytes actual=counters.WriteTransferCount-state.initialWrites;
        if(actual>state.charged) {
            if(!state.budget.debit(actual-state.charged)) return state.stop();
            state.charged=actual;
        }
        state.budget.disk=(std::min)(state.budget.disk,Bytes(available.QuadPart-state.floor-margin));
        state.checkAt=now+1000;
        state.untilCheck=interval;
    }
    if(!state.budget.debit(bytes)) return state.stop();
    state.charged+=bytes;
    state.untilCheck-= (std::min)(state.untilCheck,bytes);
    return true;
}
bool stopped() noexcept {return state.blocked.load();}
void release() noexcept {
    std::lock_guard<std::mutex> guard(state.lock);
    state.blocked=true;
    state.lease.close();
}
} // namespace vr::audit::storage
