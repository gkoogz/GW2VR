// Included by DragAxis.h inside vr::axis. Runs only on the client's
// message thread except for cancelling a route from enableFor(). Pointer
// movement stays local. We never push a button or move the Windows mouse.
struct TriggerPress {
    HWND window{};
    LPARAM pixel{};
    POINT screen{};
    bool widget{};
};
inline std::atomic<TriggerPress> trigger{};
inline void releaseTrigger(MSG* next=nullptr) noexcept {
    const auto owed=trigger.exchange(TriggerPress{});
    controllers.gameButton=false;
    if(!owed.window)return;
    if(owed.widget) {
        if(panelInput.widget)panelInput.widget(owed.window,WM_LBUTTONUP,0,owed.pixel);
    } else if(GetForegroundWindow()==owed.window) {
        // Same target, same mapped pixel. A later pose, including a
        // controller on the desk, cannot turn a click into a camera drag.
        if(next && next->hwnd==owed.window) {
            next->message=WM_LBUTTONUP;next->wParam=0;
            next->lParam=owed.pixel;next->pt=owed.screen;
        } else PostMessageW(owed.window,WM_LBUTTONUP,0,owed.pixel);
    }
}
inline void controllerMessage(HWND w,MSG& msg) noexcept {
    const auto id=msg.lParam;
    msg.message=WM_NULL;msg.wParam=0;msg.lParam=0;
    ControllerRay::Item item{};
    if(!w || w!=msg.hwnd || !controllers.take(w,id,item))return;
    struct Resume {~Resume(){controllers.resume();}} resume;
    auto& at=item.at;
    const auto now=GetTickCount64();
    const auto down=trigger.load();
    if(item.release || !at || !active(w) || now<at.time || now-at.time>ControllerRay::lifetime ||
       at.mouse!=controllers.mouse() || !controllers.active() ||
       surface.away() || manualDrag || grip.owns(w) || physicalButtons ||
       pendingMouse.first.hwnd || settleDue || pickDue || held(VK_RBUTTON) || held(VK_MBUTTON) ||
       held(VK_LBUTTON) || held(VK_MENU) || held(VK_LWIN) || held(VK_RWIN) ||
       !(worldPointer || sheetInput || panelInput.active(w) || menuPointer)) {
        controllers.displayed=HandContact{};
        if(!item.release)controllers.physical();
        releaseTrigger(&msg);
        return;
    }
    if(down.window && !at.down) {releaseTrigger(&msg);return;}
    if(down.window && !down.widget) {
        // While a game click is held the ray stays on the original
        // point. Refresh only its evidence of continuing tracking.
        auto aim=controllers.displayed.load();
        if(aim && aim.side==at.side && aim.surface==at.surface && aim.mouse==at.mouse) {
            aim.time=at.time;controllers.displayed=aim;
        } else {
            controllers.physical();releaseTrigger(&msg);
        }
        return;
    }
    RECT rc{};
    if(!GetClientRect(w,&rc) || rc.right<=0 || rc.bottom<=0 || rc.right>32767 || rc.bottom>32767 ||
       !(at.u>=0 && at.u<1 && at.v>=0 && at.v<1)) {
        controllers.physical();releaseTrigger(&msg);return;
    }
    const POINT p{LONG(at.u*rc.right),LONG(at.v*rc.bottom)};
    auto screen=p;
    if(!PtInRect(&rc,p) || !ClientToScreen(w,&screen) || !hand.menu(w,screen)) {
        controllers.physical();releaseTrigger(&msg);return;
    }
    const auto prior=controllers.displayed.load();
    const bool arrived=!prior || prior.side!=at.side || prior.surface!=at.surface;
    if(hand.place(w,screen,true,arrived) || arrived) {
        actions.clear();clickAnchor=ClickAnchor{};castPoint.clear();hand.ignore();
    }
    POINT claimed{};
    if(!hand.at(w,claimed) || claimed.x!=screen.x || claimed.y!=screen.y) {
        controllers.physical();releaseTrigger(&msg);return;
    }
    if(sheetInput)controllers.sheetHand=w;
    controllers.displayed=at;
    if(down.widget)return; // Host reads the same hand before ImGui::NewFrame.
    const WPARAM flags=(held(VK_SHIFT)?MK_SHIFT:0)|(held(VK_CONTROL)?MK_CONTROL:0);
    MSG hover=msg;
    hover.message=WM_MOUSEMOVE;hover.wParam=flags;hover.pt=screen;hover.lParam=MAKELPARAM(p.x,p.y);
    const bool button=at.down;
    const bool moved=arrived || LONG(prior.u*rc.right)!=p.x || LONG(prior.v*rc.bottom)!=p.y;
    pane::Menus boxes;
    const bool onMenu=pane::hub.menus.load(boxes) && pane::Lease::fresh(boxes.time,now,500) &&
                      boxes.holds((p.x+.5f)/rc.right,(p.y+.5f)/rc.bottom);
    if(button && onMenu) {
        // A press over an add-on window must never pass through. Wait
        // for the host to observe this same pixel instead of trusting the
        // hover from the preceding mouse frame.
        if(moved || !panelInput.widget ||
           !panelInput.widget(w,WM_LBUTTONDOWN,flags|MK_LBUTTON,hover.lParam)) {
            controllers.retry(at,true);return;
        }
        trigger=TriggerPress{w,hover.lParam,screen,true};
        return;
    }
    if(onMenu)return;
    if(button && panelInput.widget && panelInput.widget(w,WM_MOUSEMOVE,flags,hover.lParam)) {
        controllers.retry(at,true);return;
    }
    if(!sheetInput && !worldPointer)return;
    if(button) {
        manualUntil=now+75;
        if(finishOrbit(w)) {
            cameraUp(msg);controllers.retry(at,false);return;
        }
        if(releaseQueued || heldWindow || splitHand || GetCapture()) {
            controllers.retry(at,true);return;
        }
    }
    if(worldPointer && !mapHover(w,hover)) {
        if(button)controllers.retry(at,true);
        return;
    }
    POINT mapped{short(LOWORD(hover.lParam)),short(HIWORD(hover.lParam))};
    if(!PtInRect(&rc,mapped) || !ClientToScreen(w,&mapped))return;
    hover.pt=mapped;
    const auto old=lastHover.load();
    if(!button || arrived || (worldPointer && hover.lParam!=MAKELPARAM(old.x,old.y))) {
        msg=hover;
        if(button)controllers.retry(at,arrived);
        return;
    }
    if(!active(w) || at.mouse!=controllers.mouse())return;
    msg=hover;msg.message=WM_LBUTTONDOWN;msg.wParam=flags|MK_LBUTTON;
    trigger=TriggerPress{w,msg.lParam,msg.pt,false};
    controllers.gameButton=true;
}
