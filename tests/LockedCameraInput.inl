// Exercise the two window filters together under the in-memory platform
// in StrafeTests.cpp. No Win32 input, desktop or live client.
namespace replay::locked_input {
static void run() {
    using namespace vr;
    const HANDLE mouse=reinterpret_cast<HANDLE>(uintptr_t(31));
    unsigned trials=0;
    for(bool useRight:{true,false})for(int channel:{1,2})for(unsigned age:{0u,1u,2u}) {
        Rig r({"native horizontal lock"});
        r.control.depthCamera(DepthDrive::Mouse);
        ax::level=true;
        ax::grip.allow(false);
        auto& pipe=ax::pitchStep;
        LockedPitch lock;
        lock.reset(pipe);
        float pitch=-13.f;
        const auto tick=[&] {
            g.time+=16;ax::validThrough=g.time+300;
            const bool drag=lock.returning() && ax::manualDrag && !ax::orbitWindow &&
                !ax::grip.owns(window) && (g.right!=g.left) && ax::hidden();
            check(lock.scope(pipe,Mode::TrueDepthFixed,true,{50,1,3,0}),"No world");
            lock.observe(pipe,g.time,pitch,drag,r.control.nativePitchGain());
        };
        for(int i=0;i<22;++i)tick();
        pitch=-45;
        for(int i=0;i<40;++i)tick();
        check(lock.returning() && !pipe.offered() && !g.look && !g.tries,"Idle camera action");
        const auto press=[&](bool hold) {
            if(useRight)right(hold);
            else {
                g.left=hold;
                raw(0,0,hold?RI_MOUSE_LEFT_BUTTON_DOWN:RI_MOUSE_LEFT_BUTTON_UP,0,mouse);
                event(hold?WM_LBUTTONDOWN:WM_LBUTTONUP,hold?MK_LBUTTON:0);
                drain();
            }
            g.hidden=hold;
        };
        const auto move=[&](int x,int y) {
            return dispatch({window,WM_MOUSEMOVE,WPARAM(useRight?MK_RBUTTON:MK_LBUTTON),
                             MAKELPARAM(1280+x,720+y),DWORD(g.time),{1280+x,720+y}});
        };
        const auto before=pipe.sent();
        press(true);tick();move(0,0);tick();
        for(int i=0;i<10;++i) {
            raw(i%2?1:-1,0,0,0,mouse);tick();
        }
        press(false);
        check(pipe.sent()==before && !pipe.offered() && !pipe.mirrored(),"Wobbling tap carried motion");
        press(true);tick();
        strafe(useRight?1:-1);
        float queued[3]{};
        unsigned i=0;
        for(;i<210 && lock.returning();++i) {
            pitch+=queued[i%3];queued[i%3]=0;tick();
            const auto x=i<18?-11:9;
            const auto got=raw(x,0,0,0,mouse);
            const auto client=move(x,0);
            const int y=int(HIWORD(client.lParam))-720;
            check(got.lLastX==x && int(LOWORD(client.lParam))==1280+x && !g.key,
                  "Return changed X or sent a key");
            check(got.lLastY==y,"Client and relative turn differ");
            queued[(i+1+age)%3]=-.2394f*float(channel==1?got.lLastY:y);
        }
        strafe(0);
        press(false);
        if(lock.returning())std::printf("Button %d, path %d, delay %u, pitch %.3f, steps %u\n",
            int(useRight),channel,age,pitch,pipe.sent()-before);
        check(!lock.returning() && std::abs(pitch+13)<.56f && pipe.sent()>before,
              "Native horizontal hold did not return to prior pitch");
        check(!pipe.offered() && !pipe.mirrored() && !g.key && !g.look &&
              g.tags.empty() && g.queue.empty() && !g.downs,"Return leaked control");
        ++trials;
    }
    std::printf("PASS %u native return paths. Click wobble, release, regrip, A/D, X reversal, raw and client, 0-2 delayed frames.\n",trials);
}
} // namespace replay::locked_input
