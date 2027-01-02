// Included in the opt-in StageTests variant. The driver sees two independent
// ImGui contexts. Only the unrelated producer uses imgui_impl_dx11.
namespace windowtest {
struct Producer {
    Gpu& game;
    Gui gui;
    unsigned callbacks{};
    ImVec2 origin{};
    bool decoy{},overflow{};
    Producer(Gpu& g,unsigned w,unsigned h):game(g),gui(g,float(w),float(h)) {
        expect(ImGui_ImplDX11_Init(g.device.Get(),g.ctx.Get()),"Independent renderer");
        ImGui_ImplDX11_NewFrame();
    }
    ~Producer() {
        ImGui::SetCurrentContext(gui.own);
        ImGui_ImplDX11_Shutdown();
    }
    // Give the observer the real backend's currently bound state just
    // before a draw. No process hook or dependency on the live host.
    static void before(const ImDrawList* list,const ImDrawCmd* marker) {
        auto& owner=*static_cast<Producer*>(marker->UserCallbackData);
        ++owner.callbacks;
        const auto index=marker-list->CmdBuffer.Data;
        expect(index>=0 && index+1<list->CmdBuffer.Size,"Missing test draw");
        const auto& d=list->CmdBuffer[int(index+1)];
        expect(d.ElemCount && !d.UserCallback,"Empty test draw");
        auto* c=owner.game.ctx.Get();
        D3D11_RECT r{LONG(d.ClipRect.x-owner.origin.x),LONG(d.ClipRect.y-owner.origin.y),
                     LONG(d.ClipRect.z-owner.origin.x),LONG(d.ClipRect.w-owner.origin.y)};
        c->RSSetScissorRects(1,&r);
        auto* image=static_cast<ID3D11ShaderResourceView*>(d.TextureId);
        c->PSSetShaderResources(0,1,&image);
        if(owner.decoy) {
            AddonWindows::observe(c,d.ElemCount,~0u,0);
            AddonWindows::observe(c,d.ElemCount,d.IdxOffset,-1);
            AddonWindows::observe(c,d.ElemCount-1,d.IdxOffset,0);
            ComPtr<ID3D11BlendState> bs;float factor[4]{};UINT mask{};
            c->OMGetBlendState(&bs,factor,&mask);
            c->OMSetBlendState(nullptr,nullptr,mask);
            AddonWindows::observe(c,d.ElemCount,d.IdxOffset,0);
            c->OMSetBlendState(bs.Get(),factor,mask);
            return;
        }
        for(unsigned j=0;j<(owner.overflow?AddonWindows::packetLimit+1:1u);++j)
            AddonWindows::observe(c,d.ElemCount,d.IdxOffset,int(d.VtxOffset));
    }
    ImDrawData* paint(float x=0) {
        auto* data=gui.frame([&]{
            auto* l=ImGui::GetForegroundDrawList();
            l->PushClipRect({120+x,110},{360+x,245});
            l->AddCallback(before,this);
            l->AddRectFilled({80+x,120},{380+x,240},IM_COL32(0,80,240,128));
            l->AddCallback(before,this);
            l->AddRectFilled({130+x,166},{282+x,189},IM_COL32(240,25,15,189));
            l->AddText({132+x,167},IM_COL32_WHITE,"Team meter");
            l->PopClipRect();
        });
        expect(data->CmdListsCount==1,"Expected one independent test draw list");
        data->DisplayPos=origin;
        auto& list=*data->CmdLists[0];
        for(auto& v:list.VtxBuffer){v.pos.x+=origin.x;v.pos.y+=origin.y;}
        for(auto& cmd:list.CmdBuffer) {
            cmd.ClipRect.x+=origin.x;cmd.ClipRect.z+=origin.x;
            cmd.ClipRect.y+=origin.y;cmd.ClipRect.w+=origin.y;
        }
        ImGui_ImplDX11_RenderDrawData(data);
        return data;
    }
};

void test(Gpu& game,Gpu& headset) {
    constexpr unsigned w=960,h=540;
    Gui host(game,float(w),float(h));
    Producer other(game,w,h);
    Target monitor(game,w,h),wrong(game,w,h);
    monitor.clear(.05f,.12f,.22f);
    const auto plain=monitor.read();
    game.ctx->OMSetRenderTargets(1,monitor.view.GetAddressOf(),nullptr);
    MenuCapture menus;
    MenuFeed feed;
    MenuFeed::Reader reader;
    CurvedScreen::Sheet sheet;
    auto& windows=menus.windows;
    auto observed=[&](uint64_t now,bool local=false,unsigned width=960) {
        const auto calls=other.callbacks;
        auto* data=host.frame([&]{
            if(!local)return;
            auto* l=ImGui::GetForegroundDrawList();
            l->AddRectFilled({260,205},{610,332},IM_COL32(26,196,57,255));
        });
        menus.update(game.device.Get(),game.ctx.Get(),data,width,h,feed,now);
        expect(ImGui::GetCurrentContext()==host.own && other.callbacks==calls,"Re-entered another context");
        ComPtr<ID3D11RenderTargetView> target;
        game.ctx->OMGetRenderTargets(1,&target,nullptr);
        expect(target==monitor.view,"Displaced the active render target");
        reader.update(feed,headset.device.Get(),headset.ctx.Get());
        sheet={};
        const bool shown=reader.sheet(sheet);
        expect(shown==(reader.revision()!=0),"Hidden menu advertised a revision");
        if(shown)expect(reader.revision()==menus.updates(),"Reader revision drift");
        return shown;
    };
    auto pixels=[&] {
        ComPtr<ID3D11Resource> raw;sheet.image->GetResource(&raw);
        ComPtr<ID3D11Texture2D> mips;expect(SUCCEEDED(raw.As(&mips)),"Invalid menu sheet");
        const auto out=headset.texture(w,h,DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_BIND_SHADER_RESOURCE);
        headset.ctx->CopySubresourceRegion(out.Get(),0,0,0,0,mips.Get(),0,nullptr);
        return headset.read(out.Get());
    };
    auto begin=[&](uint64_t now,bool panel=false) {
        windows.begin(game.ctx.Get(),monitor.texture.Get(),panel,menus.due(now));
    };
    other.paint();
    expect(!observed(500),"Picked up a draw before the measured window");
    begin(550);other.decoy=true;other.paint();other.decoy=false;windows.seal();
    expect(!observed(550),"Accepted a wrong blend, invalid index or vertex address");
    windows.begin(game.ctx.Get(),wrong.texture.Get(),false,true);other.paint();windows.seal();
    expect(!observed(610),"Captured a different target of the same size");
    windows.begin(headset.ctx.Get(),monitor.texture.Get(),false,true);other.paint();windows.seal();
    expect(!observed(675),"Crossed graphics devices");
    begin(730);other.paint();windows.requireSealed();
    expect(!observed(730) && windows.counts.aborted==1,"Published an interrupted group");
    monitor.clear(.05f,.12f,.22f);
    begin(800,true);
    auto* expected=other.paint();
    windows.seal();
    auto* native=windows.nativeImage(monitor.texture.Get());
    expect(native && native!=monitor.texture.Get() && game.read(native)==plain &&
        monitor.read()!=plain && !windows.nativeImage(wrong.texture.Get()),"Double-painted a delayed native panel");
    const auto reference=game.texture(w,h,DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> view;
    expect(SUCCEEDED(game.device->CreateRenderTargetView(reference.Get(),nullptr,&view)),"Reference view");
    constexpr float zero[4]{};
    game.ctx->ClearRenderTargetView(view.Get(),zero);
    MenuCapture localPainter;
    localPainter.onto(game.device.Get(),game.ctx.Get(),view.Get(),*expected,w,h);
    const auto control=game.read(reference.Get());
    other.paint(400); // Backend rewrites the buffers after seal.
    expect(observed(800) && menus.extraRevision()==reader.revision() &&
           sheet.transparent && sheet.bounds[0]>=.12f && sheet.bounds[2]<.38f,
           "Foreign-only sheet missing or wrong clip");
    const auto actual=pixels();
    unsigned changed=0,visible=0;
    for(size_t i=0;i<actual.size();++i){changed+=actual[i]!=control[i];visible+=actual[i]!=0;}
    std::printf("Independent producer: %u covered pixels, %u different from direct ImGui.\n",visible,changed);
    expect(!changed && visible==240*120 && channel(actual[150*w+170],3)==128 &&
           !actual[150*w+110],"Lost ink, alpha or scissoring");
    CurvedScreen screen;
    expect(screen.init(headset.device.Get()),"Menu stereo initialization");
    sheet.panel=HudPlacement::fit(float(w)/h,100,HudPlacement::defaultDrop);
    Target left(headset,624,624),right(headset,624,624);
    auto eyePixels=[&](Target& target,float shift){
        target.clear(1,1,1);
        expect(screen.sheet(headset.ctx.Get(),target.view.Get(),624,624,eye(0,-.25f,shift),sheet),
               "Eye missed independent sheet");
        return target.read();
    };
    auto l=eyePixels(left,-.032f),r=eyePixels(right,.032f);
    for(const auto* v:{&l,&r}) {
        const auto covered=std::count_if(v->begin(),v->end(),[](auto p){return channel(p,0)<215;});
        expect(covered>1200 && covered<624*624/3,"Meter outside eye or occluding world");
    }
    expect(l!=r,"Identical stereo views");
    mapstudy::extraRevision=menus.extraRevision();
    mapstudy::menuDrawn(0,reader.revision());
    mapstudy::menuDrawn(1,reader.revision());
    expect(mapstudy::extraPairs.load()==1,"Lost a matching stereo receipt");
    mapstudy::leftRevision=0;
    mapstudy::menuDrawn(0,reader.revision());
    mapstudy::menuDrawn(1,reader.revision()+1);
    expect(mapstudy::extraPairs.load()==1,"Credited mismatched stereo receipts");
    auto sent=menus.updates(),packets=windows.counts.packets;
    begin(806);other.paint(10);windows.seal();
    expect(observed(806) && menus.updates()==sent && windows.counts.packets==packets && pixels()==actual,
           "Throttled frame flashed or copied buffers");
    begin(830);other.paint();other.paint(400);windows.seal();
    expect(observed(830,true) && windows.counts.packets==packets+2,"Missing re-used dynamic buffer");
    auto both=pixels();
    expect(both[150*w+170]==control[150*w+170] && both[150*w+570]==control[150*w+170] &&
           both[220*w+290]==IM_COL32(26,196,57,255),"Lost meter or wrong local z-order");
    begin(832);windows.seal();
    expect(observed(832,true) && !menus.extraRevision() && !pixels()[150*w+170] &&
           pixels()[220*w+290]==IM_COL32(26,196,57,255),
           "Closed meter remained under identical host settings");
    mapstudy::leftRevision=0;
    mapstudy::extraRevision=menus.extraRevision();
    mapstudy::menuDrawn(0,reader.revision());
    mapstudy::menuDrawn(1,reader.revision());
    expect(mapstudy::extraPairs.load()==1,"Credited a local-only menu");
    begin(865);other.paint();windows.seal();
    expect(observed(865),"Meter did not reopen");
    begin(866);windows.seal();
    expect(!observed(866),"Meter did not close immediately");
    begin(910);other.paint();windows.seal();
    expect(!observed(910,false,w/2),"Reused a stale size");
    begin(945);other.overflow=true;other.paint();other.overflow=false;windows.seal();
    expect(windows.counts.overflow==1 && observed(945,true) && !pixels()[150*w+170],
           "Over-budget windows leaked a partial pass or suppressed local menus");
    begin(989);other.paint();windows.discard();
    expect(!observed(989),"Map inherited extra windows");
    begin(1040);other.paint(4);windows.seal();
    expect(observed(1040),"A rejected frame poisoned later windows");
    // Position offsets belong to the emitting context, independently
    // of the host's origin. A full-window overlay can have a nonzero origin.
    other.origin=ImVec2(-327,153);
    begin(1100);other.paint();windows.seal();
    expect(observed(1100) && pixels()==control,"Foreign viewport origin moved a meter");
    // A busy reader may postpone a new group but cannot keep its
    // commands alive or suppress a later retry.
    auto* lock=feed.begin(game.device.Get(),w,h);
    expect(lock!=nullptr,"Could not reserve menu writer");
    begin(1150);other.paint();windows.seal();
    const auto prior=menus.updates();
    menus.update(game.device.Get(),game.ctx.Get(),nullptr,w,h,feed,1150);
    expect(windows.counts.busy==1 && menus.updates()==prior && !windows.present() && menus.due(1151),
           "Busy sheet retained borrowed draws or blocked retry");
    feed.end(game.ctx.Get(),sheet.bounds);
    menus.stop(feed);
    reader.update(feed,headset.device.Get(),headset.ctx.Get());
    expect(!reader.sheet(sheet),"Stopped feed left stale windows");
    game.ctx->OMSetRenderTargets(0,nullptr,nullptr);
    std::printf("PASS: independent D3D menus, two eyes, late native HUD, clipping, reuse, close, map, bounds. %u publications.\n",
                windows.counts.sent);
}
} // namespace windowtest
