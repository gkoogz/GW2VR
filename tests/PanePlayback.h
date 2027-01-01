// Optional PW-01 (not a CTest). One disposable local Chromium instance,
// silent clip and a plain game stand-in. Restrict WGC to the new process.
// Must be launched from the guarded test directory, never on a user profile.
namespace playback {
BrowserCover hint;
LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
    if(hint.message(w,msg))return 0;
    if(msg==WM_CLOSE)std::exit(2);
    return DefWindowProcW(w,msg,wp,lp);
}
void pump() {
    MSG msg{};
    while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
        TranslateMessage(&msg);DispatchMessageW(&msg);
    }
}
struct Example {
    HANDLE job{};
    PROCESS_INFORMATION browser{};
    HWND video{},game{};
    DWORD pid{};
    Example() {
        wchar_t exe[1024]{},cwd[1024]{};
        const auto n=GetEnvironmentVariableW(L"GW2VR_TEST_CHROMIUM",exe,1024);
        const auto len=GetCurrentDirectoryW(1024,cwd);
        require(n && n<1024 && len && len<1024 && GetFileAttributesW(L"screen.html")!=INVALID_FILE_ATTRIBUTES &&
                GetFileAttributesW(L"silent.webm")!=INVALID_FILE_ATTRIBUTES &&
                CreateDirectoryW(L"empty-profile",nullptr),"Need a fresh scratch directory, local browser and test film");
        std::wstring url=cwd;
        std::replace(url.begin(),url.end(),L'\\',L'/');
        std::wstring line=std::wstring(L"\"")+exe+L"\" --no-first-run --no-default-browser-check --disable-sync "
                L"--disable-background-networking --disable-component-update --host-resolver-rules=\"MAP * ~NOTFOUND\" "
                L"--window-size=760,500 --window-position=80,80 --user-data-dir=\""+cwd+L"\\empty-profile\" "
                L"--new-window \"file:///"+url+L"/screen.html\"";
        job=CreateJobObjectW(nullptr,nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
        limit.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        require(SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limit,sizeof limit)!=FALSE,"Isolate browser");
        STARTUPINFOW si{sizeof si};
        require(CreateProcessW(exe,line.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED,nullptr,cwd,&si,&browser)!=FALSE,"Browser fixture");
        if(!AssignProcessToJobObject(job,browser.hProcess)) {
            TerminateProcess(browser.hProcess,1);require(false,"Own test browser lifetime");
        }
        ResumeThread(browser.hThread);
        for(int i=0;i<400 && !video;++i) {
            Sleep(20);
            for(HWND w=nullptr;(w=FindWindowExW(nullptr,w,L"Chrome_WidgetWin_1",nullptr))!=nullptr;) {
                DWORD p{};
                GetWindowThreadProcessId(w,&p);
                RECT r{};
                if(p==browser.dwProcessId && IsWindowVisible(w) && !IsIconic(w) && GetWindowRect(w,&r) &&
                    r.right-r.left>=400 && r.bottom-r.top>=260) {video=w;pid=p;break;}
            }
        }
        require(video,"No visible window from this test");
        Sleep(550);
        RECT r{};
        require(GetWindowRect(video,&r)!=0,"Browser bounds");
        WNDCLASSW wc{};
        wc.lpfnWndProc=proc;wc.hInstance=GetModuleHandleW(nullptr);
        wc.lpszClassName=L"GW2VR.Pinned.Video.Test";
        wc.hbrBackground=HBRUSH(GetStockObject(DKGRAY_BRUSH));
        require(RegisterClassW(&wc)!=0,"Cover class");
        game=CreateWindowExW(0,wc.lpszClassName,L"GW2VR local video check",WS_POPUP,
                              r.left-15,r.top-15,r.right-r.left+30,r.bottom-r.top+30,
                              nullptr,nullptr,wc.hInstance,nullptr);
        require(game!=nullptr,"Cover");
        // Match GW2's top-level window. Chromium deliberately ignores
        // generic WS_POPUP covers, even when opaque and in front.
        SetWindowLongPtrW(game,GWL_STYLE,WS_CLIPSIBLINGS);
        checkStyle();
        hub.game=game;hint.start();
    }
    void checkStyle() {
        RECT browserRect{},gameRect{},overlap{};
        require(!(GetWindowLongPtrW(game,GWL_STYLE)&WS_POPUP) &&
                GetWindowRect(video,&browserRect) && GetWindowRect(game,&gameRect) &&
                IntersectRect(&overlap,&browserRect,&gameRect) && EqualRect(&overlap,&browserRect),"Opaque coverage");
    }
    ~Example() {
        hint.stop();hub.game=nullptr;
        DestroyWindow(game);
        CloseHandle(job);
        WaitForSingleObject(browser.hProcess,3000);
        CloseHandle(browser.hThread);CloseHandle(browser.hProcess);
    }
};
int run() {
    Card card(true);
    require(card.hardware,"No hardware on interactive desktop");
    Example x;
    auto desk=std::make_shared<OnlyMine>();
    desk->mine={x.video};
    WindowCapture capture;WindowCapture::Reader reader;
    require(capture.start(card.id,desk),"Start isolated capture");
    auto w=wish(x.video,1,30);
    require(w.pid==x.pid,"Wrong process");
    capture.wish(&w,1);
    const auto sample=[&](const char* name,bool cover,bool request,int warm=900) {
        const auto start=ms();
        int early=0;
        int fresh=0,changes=0,previous=-1,min=255,max=0;
        int64_t stamp=0;
        bool seen=false;
        while(ms()-start<warm+2300.) {
            pump();
            DWORD pid{};
            require(GetWindowThreadProcessId(x.video,&pid)==w.tid && pid==w.pid && !IsIconic(x.video),"Browser closed");
            const HWND focus=GetForegroundWindow();
            if(ms()-start>400)require(focus==(cover?x.game:x.video),"Foreground changed");
            reader.update(capture,card.device.Get(),card.ctx.Get(),0);card.ctx->Flush();
            auto picture=reader.window(1);
            hint.update(x.game,request && picture.browser,GetTickCount64());
            if(picture.view && !picture.stale && picture.time!=stamp) {
                if(ms()-start<=warm) {++early;stamp=picture.time;Sleep(11);continue;}
                stamp=picture.time;
                ++fresh;
                const auto shot=read(card,picture,2);
                const int level=int(shot.at(shot.width/2,shot.height/2)&255);
                min=std::min(min,level);max=std::max(max,level);
                if(previous>=0 && std::abs(previous-level)>=3)++changes;
                previous=level;
            }
            seen|=picture.browser;
            Sleep(11);
        }
        if(cover)x.checkStyle();
        RECT r{};
        const bool shaped=GetWindowRgnBox(x.game,&r)==COMPLEXREGION;
        std::printf("%-19s 2300 ms | fresh %d | changed %d | range %d..%d | eligible %d | shape %d\n",
                    name,fresh,changes,min,max,seen,shaped);
        wchar_t label[96]{};
        GetWindowTextW(x.video,label,96);
        std::printf("  During %d ms warmup %d updates, page reports %s.\n",warm,early,
            wcsstr(label,L"fixture-hidden")?"hidden":wcsstr(label,L"fixture-visible")?"visible":"unknown");
        require(shaped==request,"Window region did not follow capture");
        return changes;
    };
    const int visible=sample("Visible",false,false,1350);
    require(visible>=20,"Local video did not animate");
    ShowWindow(x.game,SW_SHOW);
    SetForegroundWindow(x.game);
    const int covered=sample("Covered",true,false,7200);
    const int resumed=sample("Already covered",true,true,3500);
    ShowWindow(x.game,SW_HIDE);
    const int again=sample("Uncovered",false,true);
    ShowWindow(x.game,SW_SHOW);
    SetForegroundWindow(x.game);
    const int back=sample("Click back to play",true,true,6500);
    const int restored=sample("Released",true,false,2300);
    hint.stop();capture.stop();
    require(again>=20 && back>=20 && resumed>=20,"Inactive playback did not survive");
    std::printf("Recovered from covered stall: %s. Control after removal: %s.\n",
                covered<4?"yes":"no initial stall",restored<4?"stalled":"moving");
    return 0;
}
} // namespace playback
