#pragma once
#include "ClientAspect.h"
#include <atomic>
#include <windows.h>

namespace vr {
// Keep GW2's window on its own monitor. In True VR the unused part of
// that window becomes a black frame. Windows, GW2 and the ray all see
// the same native client coordinates. Nothing changes on other monitors.
class AspectWindow {
    using State=ClientAspect::State;
    static constexpr LONG_PTR frame=WS_CAPTION|WS_THICKFRAME;
    struct Window {
        HWND hwnd{};
        RECT before{},screen{};
        LONG_PTR original{};
        ClientAspect::Box box{};
        ULONGLONG settleUntil{};
        UINT dpi=96;
        WINDOWPLACEMENT placement{sizeof(WINDOWPLACEMENT)};
    };
    // Only the game window's thread touches this snapshot, including
    // re-entrant WM_NCCALCSIZE calls during SetWindowPos.
    Window current{};
    bool changing{},paintQueued{};
    // Only dimensions cross between the window thread and Present.
    // Do not accept a smaller backbuffer just because the ratio matches.
    std::atomic<uint64_t> expected{};
    static constexpr uint64_t pixels(unsigned x,unsigned y) noexcept {
        return (uint64_t(x)<<32)|y;
    }
    std::atomic<HWND> target{};
    std::atomic<unsigned> pending{};
    std::atomic<State> phase{State::Original};
    std::atomic<bool> closed{},monitorChanged{};
    // These fields belong to Present. Never wait on the game thread in Present.
    unsigned chosen{};
    HWND last{};
    uint64_t issued{},mismatch{};
    bool failed{},presented{},alreadyFits{};
    UINT command{};
    static bool own(HWND w) noexcept {
        DWORD pid{};
        return w && GetWindowThreadProcessId(w,&pid) && pid==GetCurrentProcessId() && GetAncestor(w,GA_ROOT)==w;
    }
    // The GW2 Full Screen option can report DXGI.Windowed=TRUE but
    // ignores WM_SIZE. Do not shrink that client's existing picture.
    // Look again while waiting so choosing Window works without a restart.
    static bool canResize(HWND w) noexcept {
        if(GetWindowLongPtrW(w,GWL_STYLE)&frame) return true;
        RECT g{};
        MONITORINFO m{sizeof m};
        return GetWindowRect(w,&g) && GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&m) &&
               !EqualRect(&g,&m.rcMonitor);
    }
    static bool move(HWND w,const RECT& r) noexcept {
        return SetWindowPos(w,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,
            SWP_FRAMECHANGED|SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOOWNERZORDER)!=FALSE;
    }
    static bool style(HWND w,LONG_PTR bits) noexcept {
        const LONG_PTR now=GetWindowLongPtrW(w,GWL_STYLE);
        if((now&frame)==(bits&frame)) return true;
        SetLastError(0);
        return SetWindowLongPtrW(w,GWL_STYLE,(now&~frame)|(bits&frame))!=0 || GetLastError()==0;
    }
    void paint() const noexcept {
        const auto& b=current.box;
        const int w=current.screen.right-current.screen.left,h=current.screen.bottom-current.screen.top;
        if(b.full(w,h) || IsIconic(current.hwnd))return;
        if(const HDC dc=GetWindowDC(current.hwnd)) {
            const auto black=static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
            const RECT strips[]={{0,0,b.x,h},{b.x+b.width,0,w,h},{b.x,0,b.x+b.width,b.y},{b.x,b.y+b.height,b.x+b.width,h}};
            for(const auto& r:strips) if(!IsRectEmpty(&r)) FillRect(dc,&r,black);
            ReleaseDC(current.hwnd,dc);
        }
    }
    bool install(HWND w,unsigned pick) noexcept {
        if(!own(w) || IsIconic(w) || GetWindowThreadProcessId(w,nullptr)!=GetCurrentThreadId())return false;
        MONITORINFO monitor{sizeof monitor};
        if(!GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&monitor))return false;
        unsigned dpi=std::max(96u,GetDpiForWindow(w));
#ifdef GW2VR_TEST_CLIENT_DISPLAY
        if(testScreen.right>testScreen.left){monitor.rcMonitor=testScreen;dpi=testDpi;}
#endif
        if(!current.hwnd) {
            RECT original{};
            if(!GetWindowRect(w,&original))return false;
            current={w,original,monitor.rcMonitor,GetWindowLongPtrW(w,GWL_STYLE)};
            current.dpi=dpi;
            if(!GetWindowPlacement(w,&current.placement))current.placement.length=0;
        }
        if(current.hwnd!=w)return false;
        current.screen=monitor.rcMonitor;
        current.dpi=dpi;
        const auto& r=current.screen;
        auto box=ClientAspect::native(pick,r.right-r.left,r.bottom-r.top);
#ifdef GW2VR_FRAME_AUDIT
        // Render a smaller *actual* GW2 client inside this monitor, without
        // switching the user's desktop mode. No scaling of the back buffer.
        if(preview1080 && r.right-r.left>=1920 && r.bottom-r.top>=1080) {
            box=ClientAspect::native(pick,1920,1080);
            box.x+=(r.right-r.left-1920)/2;box.y+=(r.bottom-r.top-1080)/2;
        }
#endif
        if(box.width<800 || box.height<600)return false;
        current.box=box;
        // The game acknowledges WM_SIZE by fitting a frame around its
        // new client. Keep our existing frame during that handshake only.
        current.settleUntil=GetTickCount64()+1500;
        if(!style(w,0) || !move(w,r))return false;
        RECT c{};
        POINT p{};
        if(!GetClientRect(w,&c) || !ClientToScreen(w,&p) ||
            c.right!=box.width || c.bottom!=box.height || p.x!=r.left+box.x || p.y!=r.top+box.y)return false;
        expected=pixels(box.width,box.height);
        paint();
        return true;
    }
    void restore() noexcept {
        const auto old=current;
        current={};paintQueued=false;expected=0;monitorChanged=false;
        if(!old.hwnd || !own(old.hwnd))return;
        style(old.hwnd,old.original);
        if(!IsIconic(old.hwnd)) {
            RECT restored=old.before;
            // The original monitor may have been unplugged in VR.
            if(!MonitorFromRect(&restored,MONITOR_DEFAULTTONULL)) {
                MONITORINFO info{sizeof info};
                if(GetMonitorInfoW(MonitorFromWindow(old.hwnd,MONITOR_DEFAULTTONEAREST),&info)) {
                    const auto& r=info.rcWork;
                    const LONG width=std::min(restored.right-restored.left,r.right-r.left);
                    const LONG height=std::min(restored.bottom-restored.top,r.bottom-r.top);
                    const LONG x=r.left+(r.right-r.left-width)/2,y=r.top+(r.bottom-r.top-height)/2;
                    restored={x,y,x+width,y+height};
                }
            }
            move(old.hwnd,restored);
        }
        else {
            // Stopping VR while minimized must not bring GW2 forward.
            // Restore the normal rectangle for the next unminimize.
            WINDOWPLACEMENT p{sizeof p};
            if(old.placement.length && GetWindowPlacement(old.hwnd,&p)) {
                p.rcNormalPosition=old.placement.rcNormalPosition;
                p.showCmd=SW_SHOWMINNOACTIVE;
                SetWindowPlacement(old.hwnd,&p);
            }
            SetWindowPos(old.hwnd,nullptr,0,0,0,0,SWP_FRAMECHANGED|SWP_NOSIZE|SWP_NOMOVE|SWP_NOACTIVATE|SWP_NOZORDER);
        }
    }
    bool post(HWND w,unsigned pick,uint64_t now) noexcept {
        if(!command || !own(w))return false;
        target=w;
        pending=pick;
        issued=now;
        mismatch=0;
        presented=false;
        phase=State::Waiting;
        if(PostMessageW(w,command,0,0))return true;
        pending=0;phase=State::Refused;
        return false;
    }
public:
#ifdef GW2VR_FRAME_AUDIT
    std::atomic<bool> preview1080{};
#endif
#ifdef GW2VR_TEST_CLIENT_DISPLAY
    // Hidden native HWND and real swap chain. Only the monitor description
    // is substituted. Never change the desktop mode or Windows DPI.
    RECT testScreen{};
    unsigned testDpi=96;
#endif
    void start() noexcept {
        command=RegisterWindowMessageW(L"GW2VR.ClientAspect.1");
        phase=State::Original;pending=0;target=nullptr;closed=false;monitorChanged=false;
        chosen=0;last=nullptr;failed=presented=alreadyFits=false;issued=mismatch=expected=0;
    }
    State state() const noexcept {
        const auto s=phase.load();
        if(failed)return State::Refused;
        if(alreadyFits)return State::Applied;
        return s==State::Applied && !presented?State::Waiting:s;
    }
    // Call from the normal window callback. A handled message returns zero.
    bool message(HWND w,UINT m,WPARAM wp,LPARAM lp) noexcept {
        if(w!=target.load(std::memory_order_relaxed) || !w)return false;
        if(m==command && command && wp==1) {
            paintQueued=false;
            if(current.hwnd==w && current.box.width)paint();
            return true;
        }
        if(m==command && command) {
            if(changing || phase!=State::Waiting || closed)return true;
            changing=true;
            const unsigned n=pending;
            const bool ok=n && install(w,n);
            if(!ok)restore();
            if(pending==n)phase=ok?State::Applied:n?State::Refused:State::Original;
            changing=false;
            return true;
        }
        if(m==WM_CLOSE || m==WM_DESTROY || m==WM_NCDESTROY) {
            closed=true;
            if(!changing && m==WM_CLOSE)restore();
            else current={};
            target=nullptr;
            phase=State::Original;
            return false;
        }
        if(w!=current.hwnd || !current.box.width)return false;
        // The system can paint a caption into the margins after the
        // game changes its title on entering the world. Paint the frame
        // once after default processing. Never draw in the game client.
        if((m==WM_NCACTIVATE || m==WM_SETTEXT || m==WM_STYLECHANGED || m==WM_THEMECHANGED) &&
           !paintQueued && !changing)paintQueued=PostMessageW(w,command,1,0)!=FALSE;
        if(m==WM_NCHITTEST) {
            const auto& r=current.screen;
            const auto& b=current.box;
            const LONG x=short(LOWORD(lp))-r.left,y=short(HIWORD(lp))-r.top;
            // HTNOWHERE. A click in a black band is neither a resize
            // nor a click on the HUD clamped to its nearest edge.
            if(x>=0 && y>=0 && x<r.right-r.left && y<r.bottom-r.top &&
               (x<b.x || y<b.y || x>=b.x+b.width || y>=b.y+b.height))return true;
        }
        if(m==WM_ENTERSIZEMOVE || m==WM_SYSCOMMAND || m==WM_DISPLAYCHANGE || m==WM_DPICHANGED)
            current.settleUntil=0;
        // Windows can move a borderless window to a different monitor
        // without changing its client size. Let GW2 process its DPI and
        // display messages first, then measure the new monitor once.
        if(!changing && (m==WM_DISPLAYCHANGE || m==WM_DPICHANGED)) monitorChanged=true;
        if(!changing && m==WM_WINDOWPOSCHANGED && lp && !IsIconic(w)) {
            const auto& p=*reinterpret_cast<const WINDOWPOS*>(lp);
            if(!(p.flags&SWP_NOMOVE) && (p.x!=current.screen.left || p.y!=current.screen.top)) {
                MONITORINFO info{sizeof info};
                if(GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&info) &&
                   !EqualRect(&info.rcMonitor,&current.screen))monitorChanged=true;
            }
        }
        if((m==WM_WINDOWPOSCHANGING || m==WM_STYLECHANGING) && lp &&
           GetTickCount64()<=current.settleUntil && !IsIconic(w)) {
            if(m==WM_STYLECHANGING && int(wp)==GWL_STYLE) {
                auto& s=*reinterpret_cast<STYLESTRUCT*>(lp);
                s.styleNew&=~DWORD(frame);
            } else if(m==WM_WINDOWPOSCHANGING) {
                auto& p=*reinterpret_cast<WINDOWPOS*>(lp);
                const auto& b=current.box;
                const auto& r=current.screen;
                // Only the resize to our own content plus the game's
                // title bar and frame. Leave activation, Z order, and
                // unrelated changes (such as a new video mode) alone.
                const auto px=[&](int value){return MulDiv(value,int(current.dpi),96);};
                if(!(p.flags&SWP_NOSIZE) && p.cx>=b.width-px(48) && p.cx<=b.width+px(96) &&
                   p.cy>=b.height-px(96) && p.cy<=b.height+px(128)) {
                    p.x=r.left;p.y=r.top;p.cx=r.right-r.left;p.cy=r.bottom-r.top;
                    p.flags&=~UINT(SWP_NOMOVE);
                }
            }
        }
        if(m==WM_NCCALCSIZE && lp) {
            auto& r=wp ? reinterpret_cast<NCCALCSIZE_PARAMS*>(lp)->rgrc[0]:*reinterpret_cast<RECT*>(lp);
            if(!EqualRect(&r,&current.screen))return false;
            const auto b=current.box;
            r.left+=b.x;r.top+=b.y;r.right=r.left+b.width;r.bottom=r.top+b.height;
            return true;
        }
        if(m==WM_NCPAINT && !IsIconic(w)) {paint();return true;}
        return false;
    }
    // The selected ratio is a request. Publish success only after GW2
    // presents a back buffer matching the new client, and roll back once
    // if it has kept drawing at the old size. Never fight a manual resize.
    void update(HWND w,unsigned pick,bool windowed,bool focused,unsigned width,unsigned height,uint64_t now) noexcept {
        pick=ClientAspect::valid(pick);
        if((!pick && !chosen && !last) || !w || closed)return;
        const auto s=phase.load();
        // A delayed command must not apply an obsolete request after Stop.
        if(s==State::Waiting) {
            if(!pick || !windowed || now-issued>=2500) {
                if(pending.exchange(0))PostMessageW(target,command,0,0);
                if(pick && windowed && now-issued>=2500)failed=true;
                if(!pick){failed=false;chosen=0;}
            }
            return;
        }
        if(!pick) {
            alreadyFits=failed=false;chosen=0;last=nullptr;
            if(s==State::Applied)post(w,0,now);
            else phase=State::Original;
            return;
        }
        if(failed && w==last && pick==chosen)return;
        if(w!=last || chosen!=pick)failed=false;
        if(s==State::Applied && (!windowed || w!=last)) {
            if(last && own(last))post(last,0,now);
            else phase=State::Original;
            last=nullptr;chosen=0;return;
        }
        if(!focused || IsIconic(w)) {mismatch=0;return;}
        const bool moved=s==State::Applied && monitorChanged.exchange(false);
        if(s!=State::Applied || w!=last || chosen!=pick || moved) {
            if(s==State::Refused && w==last && chosen==pick)return;
            last=w;chosen=pick;alreadyFits=false;
            if(!windowed || (s!=State::Applied && !canResize(w))) {
                phase=State::NeedsWindow;
                if(width && height && ClientAspect::native(pick,int(width),int(height)).full(int(width),int(height))) {
                    RECT c{};
                    alreadyFits=GetClientRect(w,&c) && unsigned(c.right)==width && unsigned(c.bottom)==height;
                }
                return;
            }
            if(!post(w,pick,now))failed=true;
            return;
        }
        if(!width || !height)return;
        RECT c{};
        if(!GetClientRect(w,&c) || !c.right || !c.bottom)return;
        if(expected==pixels(width,height) && unsigned(c.right)==width && unsigned(c.bottom)==height) {
            mismatch=0;presented=true;
            return;
        }
        if(!mismatch)mismatch=now;
        if(now-mismatch>1800) {post(w,0,now);failed=true;}
    }
    void stop() noexcept {
        const HWND w=target;
        if(!closed && w && own(w) && command && (phase==State::Waiting || phase==State::Applied)) {
            pending=0;phase=State::Waiting;
            SendMessageTimeoutW(w,command,0,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,1000,nullptr);
        }
        closed=true;
        target=nullptr;
    }
};
} // namespace vr
