#include "WindowList.h"
#include "../host/SystemD3D.h"
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj_core.h>
#include <cwctype>

namespace vr::pane {
namespace {
struct Handle{
    HANDLE h{};
    ~Handle() {if(h)CloseHandle(h);}
    explicit operator bool() const noexcept {return h!=nullptr;}
};
// The window that Alt+Tab shows for this one and everything it owns.
// After Raymond Chen, 8 October 2007. Bounded, since windows come and go.
HWND standsFor(HWND window) noexcept {
    HWND walk=GetAncestor(window,GA_ROOTOWNER);
    for(int i=0;i<32 && walk;++i) {
        const HWND next=GetLastActivePopup(walk);
        if(next==walk || IsWindowVisible(next))return next;
        walk=next;
    }
    return walk;
}
DWORD level(HANDLE process) noexcept {     // integrity. 0: Windows does not tell
    Handle token;
    if(!OpenProcessToken(process,TOKEN_QUERY,&token.h))return 0;
    alignas(TOKEN_MANDATORY_LABEL) BYTE data[128];
    DWORD size=0;
    if(!GetTokenInformation(token.h,TokenIntegrityLevel,data,sizeof data,&size))return 0;
    const auto sid=reinterpret_cast<TOKEN_MANDATORY_LABEL*>(data)->Label.Sid;
    return *GetSidSubAuthority(sid,DWORD(*GetSidSubAuthorityCount(sid)-1));
}
bool elevated(DWORD pid) noexcept {
    static const DWORD own=level(GetCurrentProcess());
    const Handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid)};
    if(!process)return GetLastError()==ERROR_ACCESS_DENIED;
    const DWORD theirs=level(process.h);
    return !theirs || theirs>own;
}
bool program(DWORD pid,wchar_t (&path)[MAX_PATH]) noexcept {
    const Handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid)};
    DWORD size=MAX_PATH;
    return process && QueryFullProcessImageNameW(process.h,0,path,&size);
}
bool steam(DWORD pid) noexcept {           // a mirror of the headset inside the headset
    wchar_t path[MAX_PATH];
    if(!program(pid,path))return false;
    const wchar_t* name=wcsrchr(path,L'\\');
    name=name?name+1:path;
    for(const auto* n:{L"vrmonitor.exe",L"vrcompositor.exe",L"vrserver.exe",L"vrdashboard.exe",L"vrstartup.exe",
                       L"vrprismhost.exe",L"vrwebhelper.exe"})if(!_wcsicmp(name,n))return true;
    return false;
}
// How much Windows enlarges things where this window is. A program that
// knows nothing of it is enlarged as a picture, so its own number is wrong.
unsigned scaling(HWND window) noexcept {
    using Ask=HRESULT(WINAPI*)(HMONITOR,int,UINT*,UINT*);
    static const auto ask=[] {
        const auto module=gw2vr::systemModule(L"shcore.dll");
        return reinterpret_cast<Ask>(module?reinterpret_cast<void*>(GetProcAddress(module,"GetDpiForMonitor")):nullptr);
    }();
    UINT x=0,y=0;
    if(!ask || FAILED(ask(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),0,&x,&y)) || !x)x=GetDpiForWindow(window);
    return x?x:96;
}
RECT bounds(HWND window,bool iconic) noexcept {
    RECT r{};
    if(!iconic) {
        if(FAILED(DwmGetWindowAttribute(window,DWMWA_EXTENDED_FRAME_BOUNDS,&r,sizeof r)))GetWindowRect(window,&r);
        return r;
    }
    WINDOWPLACEMENT p{sizeof p};
    if(!GetWindowPlacement(window,&p))return r;
    r=p.rcNormalPosition;
    MONITORINFO m{sizeof m};
    if((p.flags&WPF_RESTORETOMAXIMIZED) && GetMonitorInfoW(MonitorFromRect(&r,MONITOR_DEFAULTTONEAREST),&m))r=m.rcWork;
    return r;
}
}

bool listed(const Facts& f) noexcept {
    if(!f.window || f.ours || !f.visible || f.shell || f.cloaked || !f.titled || f.steamvr)return false;
    if(f.ex&WS_EX_APPWINDOW)return true;
    // Windows neither shows nor captures those that must not be activated.
    return !(f.ex&(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE)) && f.rootLast;
}

Recent::Key Recent::key(HWND window) noexcept {
    Key k{window};
    k.tid=GetWindowThreadProcessId(window,&k.pid);
    return k;
}
Recent::Mark Recent::mark(HWND window) noexcept {
    const HWND root=GetAncestor(window,GA_ROOTOWNER);
    const auto self=key(window);
    return {self,root && root!=window?key(root):self};
}
void Recent::front(HWND window) noexcept {
    if(!window)return;
    try {
        const auto m=mark(window);
        // The same handle with another process is another window.
        marks_.erase(std::remove_if(marks_.begin(),marks_.end(),[&](const Mark& old) {
            return old.self.window==m.self.window || old.root==m.root;
        }),marks_.end());
        marks_.insert(marks_.begin(),m);
        if(marks_.size()>256)marks_.resize(256);
    } catch(...) {}
}
void Recent::seed(const std::vector<HWND>& topFirst) {
    std::vector<Mark> fresh,above;
    for(const HWND window:topFirst) {
        if(!window)continue;
        const auto m=mark(window);
        marks_.erase(std::remove_if(marks_.begin(),marks_.end(),[&](const Mark& old) {
            return old.self.window==window && !(old.self==m.self);
        }),marks_.end());
        if(std::any_of(marks_.begin(),marks_.end(),[&](const Mark& old) {return old.self==m.self || old.root==m.root;}))continue;
        // Always on top says nothing about when it was used.
        if(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST)above.push_back(m);
        else {
            fresh.push_back(m);
            if(!above.empty()) {
                fresh.insert(fresh.end(),above.begin(),above.end());
                above.clear();
            }
        }
    }
    marks_.insert(marks_.end(),fresh.begin(),fresh.end());
    marks_.insert(marks_.end(),above.begin(),above.end());
    if(marks_.size()>256)marks_.resize(256);
}
void Recent::sort(std::vector<Entry>& entries) const {
    const auto rank=[&](const Entry& e) {
        const Key k{e.window,e.pid,e.tid};
        size_t i=0;
        while(i<marks_.size() && !(marks_[i].self==k) && !(marks_[i].root==k))++i;
        return i;
    };
    std::vector<std::pair<size_t,size_t>> order;
    for(size_t i=0;i<entries.size();++i)order.emplace_back(rank(entries[i]),i);
    std::sort(order.begin(),order.end());
    std::vector<Entry> sorted;
    sorted.reserve(entries.size());
    for(const auto& o:order)sorted.push_back(std::move(entries[o.second]));
    entries=std::move(sorted);
}

std::vector<HWND> topFirst() {
    std::vector<HWND> all;
    EnumWindows([](HWND window,LPARAM to) -> BOOL {
        auto& out=*reinterpret_cast<std::vector<HWND>*>(to);
        try {out.push_back(window);} catch(...) {return FALSE;}
        return out.size()<4096;
    },LPARAM(&all));
    return all;
}
bool examine(HWND window,Facts& f) noexcept {
    f={};
    f.window=window;
    f.tid=GetWindowThreadProcessId(window,&f.pid);
    if(!f.tid)return false;
    // First of all: asking a window of our own process for its title sends a
    // message to its thread and can wait forever.
    f.ours=f.pid==GetCurrentProcessId();
    f.visible=IsWindowVisible(window)!=FALSE;
    if(f.ours || !f.visible)return true;
    f.style=GetWindowLongPtrW(window,GWL_STYLE);
    f.ex=GetWindowLongPtrW(window,GWL_EXSTYLE);
    f.iconic=IsIconic(window)!=FALSE;
    f.rootLast=standsFor(window)==window;
    f.titled=GetWindowTextLengthW(window)>0;
    DWORD cloaked=0;
    f.cloaked=SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_CLOAKED,&cloaked,sizeof cloaked)) && cloaked;
    wchar_t name[64]{};
    GetClassNameW(window,name,64);
    f.shell=window==GetShellWindow();
    for(const auto* n:{L"Progman",L"WorkerW",L"Shell_TrayWnd",L"Shell_SecondaryTrayWnd",L"Windows.UI.Core.CoreWindow"})
        f.shell=f.shell || !wcscmp(name,n);
    // The dearest question comes last, and only if the answer matters.
    if(listed(f))f.steamvr=steam(f.pid);
    return true;
}
bool protectedPicture(HWND window) noexcept {
    DWORD affinity=0;                      // a failure means unknown, not forbidden
    return GetWindowDisplayAffinity(window,&affinity) && affinity!=WDA_NONE;
}
bool describe(const Facts& f,Entry& e) {
    e={};
    e.window=f.window;e.pid=f.pid;e.tid=f.tid;e.iconic=f.iconic;
    wchar_t text[256]{};
    const int length=f.ours?0:GetWindowTextW(f.window,text,256);
    e.title.assign(text,size_t(std::max(0,length)));
    for(auto& c:e.title)if(std::iswcntrl(c))c=L' ';
    e.elevated=elevated(f.pid);
    e.guarded=protectedPicture(f.window);
    e.dpi=scaling(f.window);
    const RECT r=bounds(f.window,f.iconic);
    const float width=float(r.right-r.left),height=float(r.bottom-r.top);
    if(width>=1 && height>=1) {
        e.aspect=width/height;
        e.logicalWidth=width*96/e.dpi;
    }
    return IsWindow(f.window)!=FALSE;
}
bool iconOf(HWND window,unsigned& width,unsigned& height,std::vector<uint32_t>& pixels) {
    HICON icon{},own{};
    DWORD_PTR answer=0;
    for(const WPARAM size:{WPARAM(ICON_BIG),WPARAM(ICON_SMALL2)}) {
        if(icon)break;
        if(!SendMessageTimeoutW(window,WM_GETICON,size,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,40,&answer))break;
        icon=HICON(answer);
    }
    if(!icon)icon=HICON(GetClassLongPtrW(window,GCLP_HICON));
    if(!icon) {
        // Store programs live in a frame that belongs to Windows. Its icon
        // would say nothing.
        wchar_t name[32]{},path[MAX_PATH];
        DWORD pid=0;
        GetClassNameW(window,name,32);
        GetWindowThreadProcessId(window,&pid);
        if(wcscmp(name,L"ApplicationFrameWindow") && program(pid,path) &&
           SHDefExtractIconW(path,0,0,&own,nullptr,64)!=S_OK)own=nullptr;
        icon=own;
    }
    struct Clean{HICON i;~Clean(){if(i)DestroyIcon(i);}} clean{own};
    ICONINFO info{};
    if(!icon || !GetIconInfo(icon,&info))return false;
    BITMAP shape{};
    const bool colour=info.hbmColor!=nullptr;
    GetObjectW(colour?info.hbmColor:info.hbmMask,sizeof shape,&shape);
    if(info.hbmColor)DeleteObject(info.hbmColor);
    if(info.hbmMask)DeleteObject(info.hbmMask);
    const int w=int(std::clamp<LONG>(shape.bmWidth,16,128)),h=int(std::clamp<LONG>(colour?shape.bmHeight:shape.bmHeight/2,16,128));
    // On black and on white. The difference is what the icon leaves open,
    // whatever kind of icon it is.
    BITMAPINFO b{};
    b.bmiHeader.biSize=sizeof b.bmiHeader;b.bmiHeader.biWidth=w;b.bmiHeader.biHeight=-2*h;
    b.bmiHeader.biPlanes=1;b.bmiHeader.biBitCount=32;
    uint32_t* bits=nullptr;
    const HDC dc=CreateCompatibleDC(nullptr);
    if(!dc)return false;
    const HBITMAP sheet=CreateDIBSection(dc,&b,DIB_RGB_COLORS,reinterpret_cast<void**>(&bits),nullptr,0);
    bool done=false;
    if(sheet && bits) {
        const auto before=SelectObject(dc,sheet);
        const size_t count=size_t(w)*h;
        std::fill_n(bits,count,0u);
        std::fill_n(bits+count,count,0xffffffu);
        done=DrawIconEx(dc,0,0,icon,w,h,0,nullptr,DI_NORMAL) && DrawIconEx(dc,0,h,icon,w,h,0,nullptr,DI_NORMAL);
        GdiFlush();
        if(done) {
            pixels.resize(count);
            for(size_t i=0;i<count;++i) {
                const int open=int(bits[count+i]>>8&255)-int(bits[i]>>8&255);
                pixels[i]=(bits[i]&0xffffff)|uint32_t(255-std::clamp(open,0,255))<<24;
            }
            width=unsigned(w);height=unsigned(h);
        }
        SelectObject(dc,before);
    }
    if(sheet)DeleteObject(sheet);
    DeleteDC(dc);
    return done;
}
} // namespace vr::pane
