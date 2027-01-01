#pragma once
#include <atomic>
#include <windows.h>

// A pinned Chromium window can be throttled as soon as the game covers it.
// Chromium ignores a covering window whose GetWindowRgnBox is COMPLEXREGION.
// This hint belongs only to our OWN window. Its extra point is OUTSIDE the
// original bounds so not even the last game pixel is cut away. See PW-01.
namespace vr::pane {
class BrowserCover {
    struct Shape {
        int width{},height{};
        HRGN make() const noexcept {
            if(width<=0 || height<=0 || width>65535 || height>65535)return nullptr;
            HRGN full=CreateRectRgn(0,0,width,height);
            if(!full)return nullptr;
            HRGN tail=CreateRectRgn(width-1,height,width,height+1);
            const bool ok=tail && CombineRgn(full,full,tail,RGN_OR)==COMPLEXREGION;
            if(tail)DeleteObject(tail);
            if(ok)return full;
            DeleteObject(full);
            return nullptr;
        }
    };
    static bool own(HWND w) noexcept {
        DWORD pid{};
        return w && GetWindowThreadProcessId(w,&pid) && pid==GetCurrentProcessId() &&
               GetAncestor(w,GA_ROOT)==w && !(GetWindowLongPtrW(w,GWL_STYLE)&WS_CHILD);
    }
    // Present posts transitions, never waits for the game's message loop.
    UINT command_{};
    std::atomic<HWND> target_{};
    std::atomic<ULONGLONG> until_{};
    std::atomic<bool> pending_{},applied_{},refused_{};
    // Window thread only. SetWindowRgn sends nested window position messages.
    Shape installed_{};
    bool changing_{};
    void remove(HWND w) noexcept {
        if(!installed_.width)return;
        HRGN actual=CreateRectRgn(0,0,0,0);
        HRGN ours=installed_.make();
        if(!actual || !ours) {
            if(actual)DeleteObject(actual);
            if(ours)DeleteObject(ours);
            return;
        }
        const bool match=GetWindowRgn(w,actual)==COMPLEXREGION && EqualRgn(ours,actual);
        DeleteObject(actual);
        DeleteObject(ours);
        // A later change by another component takes precedence.
        if(match && !SetWindowRgn(w,nullptr,TRUE))return;
        installed_={};
        applied_=false;
    }
    bool install(HWND w) noexcept {
        RECT r{};
        // Don't replace a mask owned by the game or another add-on.
        if(GetWindowRgnBox(w,&r)!=ERROR || !GetWindowRect(w,&r))return false;
        Shape shape{int(r.right-r.left),int(r.bottom-r.top)};
        HRGN region=shape.make();
        if(!region)return false;
        if(!SetWindowRgn(w,region,TRUE)) {DeleteObject(region);return false;}
        // User32 owns region now. Never keep or reuse that handle.
        installed_=shape;
        applied_=true;
        return true;
    }
public:
    enum class Status { Idle, Applied, Refused };
    Status status() const noexcept {
        return applied_ ? Status::Applied : refused_ ? Status::Refused : Status::Idle;
    }
    void start() noexcept {
        command_=RegisterWindowMessageW(L"GW2VR.PinnedBrowser.1");
        target_=nullptr;until_=0;pending_=applied_=refused_=false;
        installed_={};changing_=false;
    }
    void update(HWND game,bool request,ULONGLONG now) noexcept {
        if(!command_)return;
        HWND w=target_.load(std::memory_order_relaxed);
        if(w && game!=w && !own(w)) {
            until_=0;target_=nullptr;pending_=applied_=refused_=false;w=nullptr;
        }
        if(w && game!=w && !pending_ && !applied_) {
            target_=nullptr;refused_=false;w=nullptr;
        }
        if(!w) {
            if(!request || !own(game))return;
            target_=w=game;
        }
        const bool want=request && game==w;
        until_=want?now+1000:0;
        if(!want)refused_=false;
        if(pending_)return;
        if(want==applied_) {
            if(!want)target_=nullptr;
            return;
        }
        if(want && refused_)return;
        pending_=true;
        if(!PostMessageW(w,command_,0,0))pending_=false;
    }
    bool message(HWND w,UINT m) noexcept {
        if(!w || target_.load(std::memory_order_relaxed)!=w)return false;
        if(m==WM_NCDESTROY) {
            installed_={};pending_=applied_=refused_=false;target_=nullptr;
            return false;
        }
        if(changing_)return false;
        if(m!=command_) {
            if(applied_ && (m==WM_SIZE || m==WM_DPICHANGED || m==WM_DISPLAYCHANGE)) {
                changing_=true;
                remove(w);
                changing_=false;
            }
            return false;
        }
        if(!command_ || !own(w))return false;
        changing_=true;
        const auto deadline=until_.load();
        if(deadline && GetTickCount64()<=deadline && !IsIconic(w)) {
            if(!applied_)refused_=!install(w);
        } else remove(w);
        changing_=false;
        pending_=false;
        return true;
    }
    void stop() noexcept {
        until_=0;
        const HWND w=target_;
        if(command_ && own(w) && (applied_ || pending_))
            SendMessageTimeoutW(w,command_,0,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,1000,nullptr);
        target_=nullptr;
    }
};
} // namespace vr::pane
