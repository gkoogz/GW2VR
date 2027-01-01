// Late-window ownership and lifetime. Use the game-facing D3D11 bindings
// and production draw observer, without screen capture, input or a headset.
#include "HudQuads.h"
#include "HudProjection.h"
#include "PanelLocator.h"
#include "WindowReplay.h"
#include "TestDevice.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace {
using namespace vr;
using Microsoft::WRL::ComPtr;
using panels::Box;
using panels::Draw;
using panels::Proof;
void require(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}
void check(HRESULT h) {require(SUCCEEDED(h),"D3D fixture failed");}

constexpr Box screen{0,0,2560,1440};
constexpr Box owner{240,100,2112,1200},menu{1200,600,1440,800},child{1300,710,1540,910};
Draw sprite(Box a,unsigned stride=80,unsigned tw=1024,unsigned th=1024,
            float scale=1,bool rotate=false,bool flip=false) {
    Draw d{stride,6,screen,tw,th,true,{}};
    auto& v=d.vs;
    v[0]=scale/1280;v[5]=scale/720;v[15]=1;
    v[19]=9;v[23]=-3;v[3]=(flip?a.r:a.l)/1280-1-v[0]*v[19];v[7]=1-a.b/720-v[5]*v[23];
    v[rotate?17:16]=a.width()/scale*(flip?-1:1);v[rotate?20:21]=a.height()/scale;
    return d;
}
std::vector<Draw> card(Box b,bool list=false,float scale=1) {
    const float pad=8*scale;
    // The masked paint extends well past the visible body. Four centred
    // strokes carry the true dimensions, including flipped upright sprites.
    const Box backing{b.l-30*scale,b.t-23*scale,b.r+65*scale,b.b+64*scale};
    return {
        list?sprite(b,56,16,16,scale):sprite(backing,80,1024,1024,scale),
        sprite({b.l,b.t-pad,b.r,b.t+pad},56,512,16,scale),
        sprite({b.l,b.b-pad,b.r,b.b+pad},56,512,16,scale,false,true),
        sprite({b.l-pad,b.t,b.l+pad,b.b},56,512,16,scale,true),
        sprite({b.r-pad,b.t,b.r+pad,b.b},56,512,16,scale,true,true),
        {32,6,list?b:screen,256,256}
    };
}
void detect() {
    // Minimal numeric slices of a previously observed dropdown and a map
    // tooltip. These samples lack matrices. Only the list has a content clip.
    auto list=card({1264,1026,1520,1173},true),tip=card(menu);
    for(auto p:{&list,&tip})for(auto& d:*p)d.read=false;
    panels::Body out[4]{};
    panels::Seen seen{};
    const auto count=[&](const auto& draws) {
        return locate(draws.data(),unsigned(draws.size()),2560,1440,out,&seen);
    };
    require(count(list)==1 && out[0].proof==Proof::Clip && out[0].at.t==1026 && out[0].at.r==1520,
            "Dropdown without geometry lost its clip");
    require(count(tip)==0 && seen.tips==1,"Bare tooltip signature fabricated a location");
    for(float scale:{.75f,1.f,1.2f,1.61f,2.f}){
        auto p=card(menu,false,scale);
        require(count(p)==1 && out[0].proof==Proof::Edges && menu.inside(out[0].at,.01f) &&
                out[0].at.inside(menu,.01f),"The tooltip boundary must come from its visible strokes");
        p[2].vs[17]=.7f;
        require(count(p)==0,"A sheared sprite became a valid border");
        p=card(menu,false,scale);p[2]=p[1];
        require(count(p)==0,"Two top edges substituted for a bottom");
        p=card(menu,false,scale);p[0].inkW=512;p[0].inkH=256;
        require(count(p)==0 && seen.controls==1,"Button lifted");
        p=card(menu,true,scale);p[0].inkH=32;
        require(count(p)==0 && seen.controls==1,"Bar lifted");
        p=card(menu,true,scale);p[0].vs[16]=0;
        require(count(p)==0,"Invalid matrix was silently treated as unavailable");
        // Validate allowable corner tolerance independently from scale.
        for(float thick:{8.f,16.f})for(float border:{0.f,.25f,.5f}){
            const float outside=thick*border*scale,in=thick*scale-outside;
            const auto a=menu;
            p=card(a,false,scale);
            p[1]=sprite({a.l,a.t-outside,a.r,a.t+in},56,512,16,scale);
            p[2]=sprite({a.l,a.b-in,a.r,a.b+outside},56,512,16,scale,false,true);
            p[3]=sprite({a.l-outside,a.t,a.l+in,a.b},56,512,16,scale,true);
            p[4]=sprite({a.r-in,a.t,a.r+outside,a.b},56,512,16,scale,true,true);
            if(in-outside>4+4*std::max(1.f,scale)+.01f)
                require(count(p)==0,"Disjoint stroke ends accepted");
            else
                require(count(p)==1 && out[0].proof==Proof::Edges,"Soft border rejected");
            p[3]=p[4];
            require(count(p)==0,"Duplicate soft stroke accepted");
            p[3]=sprite({1300,a.t,1300+thick*scale,a.b},56,512,16,scale,true);
            require(count(p)==0,"Interior divider mistaken for a side");
        }
    }
    auto field=card(menu,true);
    field.insert(field.begin(),sprite(owner));
    field.push_back({32,6,{388,850,1580,990},256,256});
    require(count(field)==2 && out[1].field && out[1].parent==0,
            "An ordinary field gained depth while its parent was still painting");
    field.erase(field.begin());
    require(count(field)==1 && out[0].field,"A partial inventory lifted a search field");
    auto slot=card(menu,true);
    for(unsigned k=1;k<=4;++k)slot[k].inkW=256;
    require(!count(slot),"A bordered slot lifted as a list");
    field.back().clip={100,100,2600,1440};
    require(count(field)==panels::refused,"Invalid clip produced partial relief");
    std::printf("Paint lists, four sides, control exclusions and field ownership passed.\n");
}

void delayedRead() {
    WindowReadback slot;
    unsigned calls=0;
    auto read=[&]() noexcept {return ++calls<=2?DXGI_ERROR_WAS_STILL_DRAWING:S_OK;};
    require(slot.prepare(read) && !calls && !slot.consume(),"Empty slot attempted a read");
    slot.submit(true);
    require(!slot.prepare(read) && calls==1 && !slot.consume() && slot.pending(),"Busy window was consumed or polled");
    require(!slot.prepare(read) && calls==2 && slot.pending(),"Second busy pass lost the slot");
    require(slot.prepare(read) && calls==3 && !slot.pending(),"Window did not recover");
    require(slot.prepare(read) && calls==3 && slot.consume() && !slot.consume(),"Quad delay reread a ready menu");
    slot.submit(true);
    require(slot.prepare([]{return E_FAIL;}) && !slot.pending() && !slot.consume(),"Permanent failure held the HUD");
    slot.submit(true);
    require(!slot.prepare([]{return DXGI_ERROR_WAS_STILL_DRAWING;}),"Pending check");
    slot.submit(false);
    require(slot.prepare(read) && calls==3 && !slot.consume(),"Canceled menu leaked into next generation");
    slot.submit(true);
    require(slot.prepare(read),"New slot should be ready");
    slot.submit(false);
    require(!slot.consume(),"Retired ready slot published");
    std::puts("Readback deferral, retry, quad delay, error and replacement passed.");
}
struct Device {
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext> c;
    ComPtr<ID3D11Texture2D> screenImage,other;
    ComPtr<ID3D11RenderTargetView> rt,rt2;
    ComPtr<ID3D11Buffer> vb,vs;
    HudQuads hooks;
    HudQuadBatch queued;
    static constexpr unsigned pitch=648;
    std::vector<uint32_t> stats=std::vector<uint32_t>(pitch*360,16u<<21);
    std::vector<uint32_t> primary=std::vector<uint32_t>(pitch*360,1u<<30);
    explicit Device(bool warp) {
        const bool created=test::create(warp,nullptr,0,&d,&c);
        if(!warp && (!created || !test::hardware(d.Get()))){d.Reset();return;}
        require(created,"Cannot create software adapter");
        D3D11_TEXTURE2D_DESC b{};
        b.Width=2560;b.Height=1440;b.MipLevels=b.ArraySize=b.SampleDesc.Count=1;
        b.Format=DXGI_FORMAT_B8G8R8A8_UNORM;b.BindFlags=D3D11_BIND_RENDER_TARGET;
        check(d->CreateTexture2D(&b,nullptr,&screenImage));check(d->CreateTexture2D(&b,nullptr,&other));
        check(d->CreateRenderTargetView(screenImage.Get(),nullptr,&rt));check(d->CreateRenderTargetView(other.Get(),nullptr,&rt2));
        D3D11_BUFFER_DESC v{};v.ByteWidth=4*80;v.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        check(d->CreateBuffer(&v,nullptr,&vb));
        v.ByteWidth=208;v.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        check(d->CreateBuffer(&v,nullptr,&vs));
    }
    void begin(){
        c->OMSetRenderTargets(1,rt.GetAddressOf(),nullptr);
        hooks.begin(c.Get());hooks.stop();hooks.beforeWindows(c.Get(),2560,1440);
    }
    void paint(const Draw& q) {
        const auto a=q.clip;
        D3D11_VIEWPORT port{a.l,a.t,a.width(),a.height(),0,1};
        c->RSSetViewports(1,&port);
        UINT offset=0;
        c->IASetVertexBuffers(0,1,vb.GetAddressOf(),&q.stride,&offset);
        float data[52]{};std::copy_n(q.vs,24,data);
        c->UpdateSubresource(vs.Get(),0,nullptr,data,0,0);
        ID3D11Buffer* value=q.read?vs.Get():nullptr;
        c->VSSetConstantBuffers(0,1,&value);
        D3D11_TEXTURE2D_DESC t{};
        t.Width=q.inkW;t.Height=q.inkH;t.MipLevels=t.ArraySize=t.SampleDesc.Count=1;
        t.Format=DXGI_FORMAT_BC3_UNORM;t.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> ink;ComPtr<ID3D11ShaderResourceView> texture;
        check(d->CreateTexture2D(&t,nullptr,&ink));check(d->CreateShaderResourceView(ink.Get(),nullptr,&texture));
        c->PSSetShaderResources(0,1,texture.GetAddressOf());
        if(q.indices==6)HudQuads::observe(c.Get(),0,0);
        else HudQuads::boundary(c.Get(),q.indices);
    }
    void paint(const std::vector<Draw>& run) {for(const auto& q:run)paint(q);}
    void close(bool valid=true){
        hooks.stop();hooks.endWindows(valid?screenImage.Get():nullptr);
        hooks.transfer(c.Get(),2500,queued);
    }
    void ready(){
        // Only the test waits. The production reader never polls or flushes.
        D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
        ComPtr<ID3D11Query> fence;
        check(d->CreateQuery(&q,&fence));c->End(fence.Get());c->Flush();
        auto t=GetTickCount64();
        while(c->GetData(fence.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK){
            require(GetTickCount64()-t<4000,"GPU not ready");Sleep(1);
        }
        // The event may be signaled while a nonblocking Map still reports
        // WAS_STILL_DRAWING. Model later collection attempts on this slot.
        unsigned busy=0;
        while(!queued.windows.prepare(c.Get())){
            ++busy;
            require(GetTickCount64()-t<4000,"Window transform buffer never became readable");
            Sleep(1);
        }
        if(busy)std::printf("Window read deferred %u times and recovered.\n",busy);
    }
    HudFrame finish(bool valid=true,bool modal=false,bool shortStrip=false){
        close(valid);ready();
        HudFrame f;f.width=2560;f.height=1440;f.extraRows=shortStrip?480:1440;
        f.lowerWindow=true;f.window={200,shortStrip?960u:80u,2200,1300};f.modal=modal;
        if(modal)f.relief.modal(970,600,1430,900,true);
        queued.windows.resolve(f,primary.data(),pitch,stats.data());
        return f;
    }
};

// An item can paint its own tooltip above a separate action list. Its
// glow crosses the border, but the two actions at the top of an inventory
// are not the inventory search field. Use round, synthetic desktop pixels.
void shortcuts(Device& d) {
    using Array=std::vector<Draw>;
    const auto make=[](unsigned rows,float scale,bool tip=true) {
        const Box list{420,737,420+(rows==2?144.f:260.f),737+28.f*rows-5};
        Array draws{sprite({32,360,860,1220})};
        auto field=card({80,389,736,420},true,scale);
        draws.insert(draws.end(),field.begin(),field.end());
        draws.push_back({32,6,{80,475,736,1140},256,256});
        auto action=card(list,true,scale);
        action[0]=sprite(list,56,4,4,scale);
        draws.insert(draws.end(),action.begin(),action.end()-1);
        for(unsigned row=0;row<rows;row++){
            const float y=list.t+row*28;
            draws.push_back(sprite({list.l,y,list.r,y+23},80,256,32,scale));
            draws.push_back(sprite({list.l+6,y+3,list.l+24,y+21},56,16,16,scale));
            draws.push_back({32,18,screen,256,256});
        }
        if(tip){
            auto top=card({420,520,800,692},false,scale);
            draws.insert(draws.end(),top.begin(),top.end()-1);
            draws.push_back(sprite({426,525,462,561},56,64,64,scale));
            draws.push_back(sprite({399,499,489,588},56,128,128,scale));
            draws.push_back({32,24,screen,256,256});
        }
        return draws;
    };
    const auto show=[&](const Array& draws) {
        d.begin();d.paint(draws);return d.finish();
    };
    for(unsigned rows:{2u,6u})for(float scale:{.75f,1.f,1.11f,1.5f,2.f}){
        auto draws=make(rows,scale);
        auto f=show(draws);
        require(f.relief.count==2,"Action menu or tooltip omitted above a painted inventory");
        const auto& a=f.relief.regions[0];
        const auto& t=f.relief.regions[1];
        require(a.shortcut && std::abs(int(a.l)-420)<=1 && std::abs(int(a.t)-737)<=1 &&
                std::abs(int(a.b)-int(732+rows*28))<=1,"Action list not anchored to its painted rows");
        require(!t.shortcut && t.t==520 && t.l==420,"Tooltip treated as action menu or shifted by glow");
        auto alone=make(rows,scale,false);
        const auto only=show(alone);
        require(only.relief.count==1 && only.relief.regions[0].shortcut,"Standalone list not detected");
        // These have exactly the same fill and border, without a valid row.
        const size_t first=1+6+1+5;
        auto broken=alone;
        broken[first].inkW=512;
        require(!show(broken).relief.count,"Unknown row raised its parent");
        broken=alone;
        broken[first]=sprite({461,737,680,760},80,256,32,scale);
        require(!show(broken).relief.count,"Offset row proved an unrelated popup");
        broken=alone;
        broken.resize(first);
        require(!show(broken).relief.count,"Empty frame was mistaken for an action menu");
    }
    // The game can paint a short caption on a fill identical to the
    // inventory below. The unpainted half still belongs to this action.
    // Compare against the same draws over a contrasting background.
    unsigned tested=0,wrong=0,seams=0,dips=0;
    for(unsigned rows:{2u,6u})for(float scale:{.75f,1.f,1.11f,1.5f,2.f}){
        const unsigned width=rows==2?144:260,height=28*rows-5;
        const auto stack=make(rows,scale,false);
        std::fill(d.stats.begin(),d.stats.end(),16u<<21);
        const auto bright=show(stack);
        std::fill(d.stats.begin(),d.stats.end(),0);
        for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){
            const bool rim=!y || !x || y+1==height || x+1==width;
            const bool caption=x>=11 && x<66 && y%28>=7 && y%28<16;
            if(rim || caption)d.stats[(737+y)/4*Device::pitch+(420+x)/4]+=1u<<21;
        }
        auto dark=show(stack);
        // This fixture resolves window geometry independently from the
        // full HUD decoder. Supply a complete, empty difference mask so
        // a missing feed is distinct from a proven unchanged pixel.
        dark.coverage.resize(640*360);
        require(dark.relief.count==1 && dark.relief.regions[0].shortcut,
                "The action frame itself was lost on black");
        for(unsigned row=0;row<rows;++row){
            const unsigned y=737+row*28+11;
            for(unsigned x=420+88;x<420+width-20;x+=4){
                const float u=(x+.5f)/2560,v=(y+.5f)/1440;
                const float target=bright.contactScale(u,v);
                require(!dark.front.present(x,y) && target<.99f,"The control must be unpainted but supported");
                require(dark.over(u,v)==HudPlane::Panel,"A confirmed action routed to a ground pick");
                ++tested;
                wrong+=std::abs(dark.contactScale(u,v)-target)>.00001f;
            }
        }
        auto missing=stack;
        missing[1+6+1+5+3].inkW=512; // the second bar has a different texture family
        auto gap=show(missing);gap.coverage.resize(640*360);
        require(gap.over(520.5f/2560,776.5f/1440)==HudPlane::None,"An absent row stole the terrain");
        require(gap.relief.count==1 && gap.contactScale(520.5f/2560,776.5f/1440)==1,
                "A first action covered an unproven second row");
        for(unsigned i=0;i+1<rows;++i)for(unsigned j=23;j<28;++j){
            const float u=520.5f/2560,v=(737.5f+i*28+j)/1440;
            ++seams;
            require(dark.over(u,v)==HudPlane::Panel && !dark.actionButton(520,737+i*28+j),
                    "A proven seam lost the panel or became a button");
            dips+=std::abs(dark.contactScale(u,v)-bright.contactScale(u,v))>.00001f;
        }
        require(gap.contactScale(520.5f/2560,763.5f/1440)==1,
                "Joined a gap without a supported second row");
        if(rows==6){
            auto tall=stack;
            tall[1+6+1+5+3]=sprite({420,765,680,844},80,256,32,scale);
            const auto stretched=show(tall);
            require(stretched.relief.count==1 && !stretched.front.onAction(520,776),
                    "Stretched bar was mistaken for a group of actions");
        }
        // A tooltip covers the far end only. Its own surface owns that
        // end, but must not suppress the exposed portion of an action.
        auto overlap=stack;
        auto tip=card({544,692,786,784},false,scale);
        overlap.insert(overlap.end(),tip.begin(),tip.end());
        for(unsigned y=692/4;y<784/4;++y)for(unsigned x=544/4;x<786/4;++x)
            d.stats[y*Device::pitch+x]=16u<<21;
        auto partial=show(overlap);partial.coverage.resize(640*360);
        require(partial.over(520.5f/2560,748.5f/1440)==HudPlane::Panel &&
                partial.over(552.5f/2560,748.5f/1440)==HudPlane::None,"Covered button was still targeted");
        require(partial.relief.count==2 && partial.front.onAction(520,748) &&
                !partial.front.onAction(552,748) && partial.contactScale(520.5f/2560,748.5f/1440)<.99f,
                "A higher card interrupted the wrong part of a menu row");
    }
    // Numeric geometry from two observed list layouts. Vary actual pixel
    // dimensions as well as the UI transform. In particular the first
    // bar can start one pixel above its body. No item image or text.
    unsigned scanned=0;
    for(unsigned rows:{2u,6u})for(float scale:{.75f,1.f,1.25f,1.5f,2.f}){
        const float left=421,top=737;
        const auto px=[&](int a){return std::round(scale*a);};
        const Box list{left,top,left+px(rows==2?139:262),top+px(rows==2?50:162)};
        auto stack=card(list,true,scale);
        stack.pop_back();
        stack.front()=sprite(list,56,4,4,scale);
        const int positions[]={0,28,56,84,111,139};
        std::fill(d.stats.begin(),d.stats.end(),16u<<21);
        for(unsigned i=0;i<rows;++i){
            const float y=top+px(positions[i]-(rows==2?1:0));
            stack.push_back(sprite({left,y,list.r,y+px(23)},80,256,32,scale));
            stack.push_back({32,18,screen,256,256});
        }
        const auto dense=show(stack);
        std::fill(d.stats.begin(),d.stats.end(),0);
        for(unsigned y=unsigned(top);y<unsigned(list.b);++y)
            for(unsigned x=unsigned(left);x<unsigned(list.r);++x){
                const bool rim=x==left || x+1==list.r || y==top || y+1==list.b;
                bool letters=false;
                for(unsigned i=0;i<rows;++i){
                    const float line=top+px(positions[i]+6);
                    letters|=x>left+px(10) && x<left+px(55) && y>=line && y<line+px(10);
                }
                if(rim || letters)d.stats[y/4*Device::pitch+x/4]+=1u<<21;
            }
        auto sparse=show(stack);sparse.coverage.resize(640*360);
        require(dense.relief.count==1 && sparse.relief.count==1 && sparse.front.actions.size()==1,
                "Supported actions did not form one surface at the new scale");
        const float u=(list.r-px(25)+.5f)/2560;
        for(unsigned y=unsigned(top)+1;y+1<unsigned(list.b);++y){
            const float v=(y+.5f)/1440;
            if(sparse.front.onAction(unsigned(u*2560),y))
                require(sparse.over(u,v)==HudPlane::Panel,"A supported surface routed to terrain");
            require(std::abs(dense.contactScale(u,v)-sparse.contactScale(u,v))<.00001f,
                    "Moving down the right edge of the action list changed depth with background");
            ++scanned;
        }
        require(!sparse.front.onAction(unsigned(list.l)-1,unsigned(top)+5) &&
                !sparse.front.onAction(unsigned(list.r),unsigned(top)+5) &&
                !sparse.front.onAction(unsigned(list.r)-7,unsigned(list.b)),
                "Action ownership extended beyond the menu");
    }
    std::fill(d.stats.begin(),d.stats.end(),16u<<21);
    std::printf("Scaled list sweep, %u contact checks.\n",scanned);
    std::printf("Shortcut blank area depth mismatches %u/%u.\n",wrong,tested);
    std::printf("Shortcut inter-row depth mismatches %u/%u.\n",dips,seams);
    require(seams && !dips,"The pointer fell between proven adjacent actions");
    require(tested && !wrong,"The gold contact dropped between the icon and the end of the same action");
    std::puts("Shortcut rows, inflated icon, tooltip, field and unproven row cases passed.");
}

// An unplaceable card and an explicitly rejected card need different
// treatment. Four-pixel rounding can enlarge the latter beyond both minima.
void tipFallback(Device& d) {
    const auto test=[&](unsigned left,unsigned top,bool matrices) {
        auto list=card({float(left),float(top),1224,615});
        if(!matrices)for(auto& q:list)q.read=false;
        d.begin();d.paint(list);d.close();d.ready();
        HudFrame f;
        f.width=2560;f.height=f.extraRows=1440;f.lowerWindow=true;f.tileStats=true;
        f.window={left&~3u,top&~3u,1224,616};
        std::vector<uint32_t> cells(Device::pitch*360),stats(cells.size());
        for(unsigned y=top;y<615;++y)for(unsigned x=left;x<1224;++x) {
            const auto i=(y/4)*Device::pitch+x/4;
            cells[i]=1u<<30;
            stats[i]+=1u<<21;
        }
        d.queued.windows.resolve(f,cells.data(),Device::pitch,stats.data());
        return f.relief;
    };
    const auto placed=test(1199,601,true),unknown=test(1199,601,false);
    require(placed.count==1 && placed.regions[0].l==1199 && placed.regions[0].t==601,
            "Measured edges lost to a rounded bound");
    require(unknown.count==1 && unknown.regions[0].l==1196 && unknown.regions[0].t==600,
            "Six-draw single-tip fallback disappeared");
    require(!test(1201,601,true).count,"Measured 23-pixel body bypassed the width veto");
    require(!test(1199,605,true).count,"Measured 10-pixel body bypassed the height veto");
}

// The distance of a triangle's plane from the seat is also the smallest
// physical eye displacement that can reverse its winding. Test all four
// edges of an upper-left popup on an unclipped parent.
void leaning() {
    using P=HudPlacement::Point;
    const auto edge=[](P a,P b){return P{b.x-a.x,b.y-a.y,b.z-a.z};};
    const auto distance=[&](P a,P b,P c){
        const auto u=edge(a,b),v=edge(a,c);
        const P n{u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x};
        return (n.x*a.x+n.y*a.y+n.z*a.z)/std::sqrt(n.x*n.x+n.y*n.y+n.z*n.z);
    };
    HudFrame f;
    f.width=2048;f.height=f.extraRows=1152;f.lowerWindow=true;
    f.window={0,0,f.width,f.height};
    f.relief.popup(64,108,448,342);
    for(const auto& panel:{HudPlacement::fit(16.f/9,100,51.5f),
                          HudPlacement::fit(16.f/9,70,45,0,-.6f,1.25f,100),
                          HudPlacement::fit(16.f/9,70,45,40,-.6f,1.25f,100)}) {
        HudProjection p{};
        p.raise(f.profile(),panel);
        float least=100;
        const auto corner=[&](int i,int j,bool raised){
            const float u=i/96.f,v=j/64.f;
            const auto a=panel.placed(u,v);
            const float q=raised?1-p.relief.strength(u,v,1):1;
            return P{q*a.x,q*a.y,q*a.z};
        };
        for(int j=3;j<=21;++j)for(int i=0;i<=23;++i)for(int d:{1,-1}){
            if(!i && d<0)continue;
            const auto depth=[&](bool up) {return distance(corner(i,j,up),corner(i+d,j,up),corner(i,j+d,up));};
            const float base=depth(false),next=depth(true);
            require(base*next>0,"Shoulder flips at rest");
            least=std::min(least,std::abs(next));
        }
        std::printf("Popup %g, plane margin %.4f m\n",p.relief.rise[0],least);
        require(least>.34f,"A seated lean can reverse popup winding");
        require(p.relief.rise[0]>.005f && (panel.lift!=0 || p.relief.rise[0]==.03f),
                "Guard removed normal popup depth");
        require(std::abs(f.contactScale(.1f,.2f,&panel)-(1-p.relief.rise[0]))<.00001f,
                "Ray and guarded surface disagree");
    }
}
void dialogAccounting() {
    using R=WindowResult;
    DialogEvidence a{};
    const auto raised=[&](unsigned i,unsigned g=1) {a.observe(g,i,true,true,true,R::Placed);};
    const auto flat=[&](unsigned i,R r,unsigned g=1) {a.observe(g,i,true,true,false,r);};
    raised(1);flat(2,R::NoInk);raised(3);
    require(a.oneFrame==1 && a.dropped==1 && a.byShape==2 && a.ink==1,"Lost a one-picture dip");
    flat(5,R::Bounds); // skipped a source picture
    raised(6);flat(7,R::MissingList,2); // generation changed
    raised(8);a.observe(1,9,false,false,false,R::WrongPage);flat(10,R::WrongPage);
    a.observe(1,11,true,false,false,R::MissingList); // owned by the primary page
    a.observe(1,12,true,false,true,R::MissingList);  // lifted by the tile pass alone
    flat(13,R::NoShape);flat(14,R::NoShape);raised(15);
    require(a.oneFrame==1 && a.dropped==2 && a.byShape==5 && a.byTiles==1 &&
            a.primary==1 && a.missing==1 && a.page==1 && a.shape==2 && a.bounds==1 && a.ink==1,
            "Counted the wrong dialog owner or joined a stale or long gap");
    DialogEvidence b{};
    using S=DecisionShape;
    b.observe(1,1,false,false,false,R::NoShape,S::Matched);
    b.observe(1,2,true,true,false,R::NoInk,S::Matched);
    b.observe(1,3,true,true,true,R::Placed,S::Matched);
    b.observe(1,5,true,true,false,R::NoShape,S::Other);
    b.observe(1,6,true,true,false,R::NoShape,S::Other);
    b.observe(2,7,true,false,false,R::MissingList);
    b.observe(2,8,false,false,false,R::MissingList);
    b.observe(2,9,true,true,true,R::Placed,S::Matched);
    require(b.listed==6 && b.plainShape==1 && b.dimmedShape==3 &&
            b.flatEntry==1 && b.flatUnknown==2 && !b.dropped && !b.oneFrame,
            "Independent frame evidence or entry adjacency conflated with placement");
}
// A dark, streaked prompt can have no continuous solid line across its
// centre. Its inner frame still has a complete nine-slice and its own
// row of action buttons. No pixels, exact account data or translations.
void confirmations(Device& d) {
    const auto make=[](float unit,unsigned buttons) {
        const float half=310*unit,high=92*unit,step=8*unit;
        const float x[]={1280-half,1280-half+step,1280+half-step,1280+half};
        const float y[]={720-high,720-high+step,720+high-step,720+high};
        std::vector<Draw> p{sprite(owner),{32,6,screen,4,4},
            sprite({x[0]-28*unit,y[0]-29*unit,x[3]+61*unit,y[3]+60*unit},80,1024,1024,unit)};
        for(unsigned j=0;j<3;++j)for(unsigned i=0;i<3;++i)
            p.push_back(sprite({x[i],y[j],x[i+1],y[j+1]},56,512,512,unit));
        p.push_back(sprite({x[0]+16*unit,704,x[3]-16*unit,742},56,512,128,unit));
        p.push_back({32,24,screen,256,256});
        for(unsigned i=0;i<buttons;++i) {
            const float l=1280+unit*(142.f*(i+.5f-buttons*.5f)-59);
            const Box button{l,720+48*unit,l+118*unit,720+68*unit};
            auto strokes=card(button,false,unit);
            strokes[0]=sprite({l,button.t,l+248*unit,button.b},80,512,256,unit);
            if(i==1)p.push_back(strokes[0]); // highlight coat
            p.insert(p.end(),strokes.begin(),strokes.end());
        }
        return p;
    };
    auto outcome=WindowResult::MissingList;
    DecisionShape shape{};
    const auto submit=[&](const std::vector<Draw>& p,bool modal=true,bool late=true,unsigned rows=1440) {
        d.begin();d.paint(p);d.close();d.ready();
        HudFrame f;f.width=2560;f.height=1440;f.extraRows=rows;
        f.lowerWindow=f.separateWindows=true;f.window={0,0,2560,1440};
        f.modal=modal;f.windowModal=late && modal;
        outcome=d.queued.windows.resolve(f,d.primary.data(),Device::pitch,d.stats.data(),&shape);
        return f;
    };
    for(float unit:{.75f,1.f,1.11f,1.5f,2.f})for(unsigned n:{1u,2u,3u}) {
        const auto a=submit(make(unit,n));
        require(outcome==WindowResult::Placed && a.relief.count==1 && a.modal && a.contactScale(.50f,.50f)<.956f &&
            a.contactScale(.05f,.22f)==1 && !a.relief.regions[0].shortcut,
            "Accepted nine-slice dialog did not rise as one unit");
        const auto& box=a.relief.regions[0];
        require(std::abs(box.l-(1280-334*unit))<=1 &&
            std::abs(box.b-(720+116*unit))<=1 &&
            a.contactScale((1280+321*unit)/2560,.5f)<.96f,
            "The painted rim curled back or the oversized masked texture defined the dialog");
    }
    const auto base=make(1,3);
    auto tip=base;
    auto coat=card({400,288,660,414});
    tip.insert(tip.end(),coat.begin(),coat.end());
    require(submit(tip).contactScale(.5f,.5f)<.956f,"A tooltip flattened the accepted prompt");
    require(!submit(base,false).relief.count && shape==DecisionShape::Matched,
        "A complete frame without a dimmer must be counted but left flat");
    require(!submit(base,true,false).relief.count && outcome==WindowResult::WrongPage &&
        shape==DecisionShape::Matched,"A different dimmer owned the late frame");
    require(!submit(make(1,0)).relief.count && shape==DecisionShape::Other,"Background without a decision rose");
    require(!submit(base,true,true,720).relief.count && outcome==WindowResult::Bounds,
            "Half a prompt was accepted from a cut late strip");
    HudFrame byTiles;
    byTiles.width=2560;byTiles.height=1440;byTiles.modal=byTiles.windowModal=true;
    require(byTiles.relief.modal(970,628,1590,812,true),"Tile fixture");
    require(byTiles.contactScale(.5f,.5f)==1,"A late body without its atlas rose");
    DialogEvidence report{};
    require(!report.record(byTiles,WindowResult::MissingList,DecisionShape::NoList) && report.bounds==1 && !report.byTiles,
            "Counted a detected rectangle on an unavailable page as raised");
    byTiles.lowerWindow=byTiles.separateWindows=true;
    byTiles.extraRows=480;
    require(!report.record(byTiles,WindowResult::MissingList,DecisionShape::NoList) && report.bounds==2,
            "Counted a tile body crossing the page boundary as raised");
    byTiles.extraRows=byTiles.height;
    require(byTiles.contactScale(.5f,.5f)<.956f,"Tile fixture has no late contact");
    const auto empty=d.queued.windows.resolve(byTiles,d.primary.data(),Device::pitch,d.stats.data(),&shape);
    require(empty==WindowResult::MissingList && shape==DecisionShape::NoList,"The previous window list was consumed twice");
    require(byTiles.relief.count==1 && byTiles.contactScale(.5f,.5f)<.956f,"Missing later evidence deleted the earlier tile result");
    require(report.record(byTiles,empty,shape)==1 && report.byTiles==1 && !report.missing,
            "Could not distinguish surviving tile proof from a lost late list");
    auto cut=base;cut[6].vs[19]+=9;
    require(!submit(cut).relief.count && outcome==WindowResult::NoShape && shape==DecisionShape::Other,
        "Broken nine-slice accepted");
    auto clip=base;clip[8].clip=owner;
    require(!submit(clip).relief.count,"A partial viewport proved a frame");
    auto later=base;later.push_back(sprite(owner));
    require(!submit(later).relief.count,"A later window inherited a hidden prompt");
    // A dimmer over an already dark rectangle can produce very few
    // differences in its interior even while the surrounding veil is
    // unambiguous. Exercise the exact 20% boundary (16 pixels/tile).
    std::fill(d.stats.begin(),d.stats.end(),3u<<21);
    require(!submit(base).relief.count && outcome==WindowResult::NoInk,
            "Sparse paint gate for an otherwise measurable prompt failed");
    std::fill(d.stats.begin(),d.stats.end(),4u<<21);
    require(submit(base).relief.count==1 && outcome==WindowResult::Placed,
            "A measured prompt with enough current paint was lost");
    std::fill(d.stats.begin(),d.stats.end(),0);
    require(!submit(base).relief.count && outcome==WindowResult::NoInk,"A layer without window ink rose");
    std::fill(d.stats.begin(),d.stats.end(),16u<<21);
    std::puts("PASS: late prompts, 1/2/3 decisions, five scales, cuts, cover, dimmer and window ownership.");
}
// Use the same packed pixel counts as HudExtract. Fractional poses, short
// captions and one-pixel strokes are especially sensitive to the 4x4 grid.
void fractionalPaint(){
    HudFrame f;f.width=432;f.extraRows=f.height=212;
    constexpr unsigned pitch=112;
    std::vector<uint32_t> grid(pitch*((f.height+3)/4));
    enum class Drawn { Short, Long, Blank, TextOnly, ThreeSides, BorderOnly, Distant };
    struct Size {unsigned w;float h;};
    constexpr Size cases[]={{92,28.5f},{240,28.5f},{138,51},{376,127.5f},{261,162.5f}};
    unsigned accepts=0,places=0,negative=0,controls=0;
    for(const auto box:cases)for(unsigned x=0;x<8;++x)for(unsigned y=0;y<8;++y){
        const float l=16+.5f*x,t=16+.5f*y,r=l+box.w,b=t+box.h;
        const auto covered=[&](Drawn kind,unsigned rim){
            std::fill(grid.begin(),grid.end(),0);
            for(unsigned j=12;j<b+4;++j)for(unsigned i=12;i<r+4;++i){
                const float cx=i+.5f,cy=j+.5f;
                const bool line=kind!=Drawn::TextOnly && cx>=l-rim && cx<=r+rim &&
                    cy>=t-rim && cy<=b+rim && (cx<l+rim || cx>r-rim || cy<t+rim ||
                    (kind!=Drawn::ThreeSides && cy>b-rim));
                const bool word=kind!=Drawn::BorderOnly && cx>l+10 &&
                    cx<l+(kind==Drawn::Long?.60f:.35f)*box.w && cy>t+9 && cy<b-8 &&
                    (unsigned(cy-t-9)%18)<10 && (7*i+3*j)%10<3;
                if((line || word) && kind!=Drawn::Blank && kind!=Drawn::Distant)
                    grid[j/4*pitch+i/4]+=1u<<21;
            }
            if(kind==Drawn::Distant)std::fill_n(grid.begin(),pitch*2,16u<<21);
            return panels::painted(f,grid.data(),pitch,true,unsigned(l),unsigned(t),
                unsigned(std::ceil(r)),unsigned(std::ceil(b)),true);
        };
        for(unsigned rim:{1u,2u,3u})for(auto style:{Drawn::Short,Drawn::Long}){
            ++places;accepts+=covered(style,rim);
        }
        // Test the sparse fallback with a one-pixel rim. A thick enough
        // rim can meet the dense rule by itself on a tiny panel.
        for(auto style:{Drawn::Blank,Drawn::TextOnly,Drawn::ThreeSides,
                        Drawn::BorderOnly,Drawn::Distant}){
            ++controls;
            negative+=covered(style,1);
        }
    }
    std::printf("Fractional dark tooltip %u/%u, false promotions %u/%u.\n",accepts,places,negative,controls);
    require(places==1920 && controls==1600 && accepts==places && !negative,
            "Dark tooltip still depends on glyph position or extends beyond its surface");
    std::fill(grid.begin(),grid.end(),16u<<21);
    require(!panels::painted(f,nullptr,pitch,true,0,0,92,29,true) &&
            !panels::painted(f,grid.data(),pitch,true,0,0,433,29,true) &&
            !panels::painted(f,grid.data(),pitch,true,0,0,92,213,true) &&
            !panels::painted(f,grid.data(),pitch-8,true,0,0,92,29,true) &&
            !panels::painted(f,grid.data(),pitch,true,92,0,0,29,true),
            "Invalid paint evidence was accepted");
    f.extraRows-=6;
    require(!panels::painted(f,grid.data(),pitch,true,0,5,92,29,true) &&
             panels::painted(f,grid.data(),pitch,true,0,6,92,29,true),
            "The first retained strip row was ambiguous");
}
void darkBacking(Device& d) {
    // A black surface can coincide exactly with the menu fill. Keep the
    // visible rim and glyphs at one depth across all grid alignments.
    enum class Paint { Label, Blank, Dots, Rim, Three, Field, NoEdge, Row, Column };
    unsigned count=0;
    const auto check=[&](unsigned l,unsigned t,Paint p,int alpha,bool list){
        const unsigned w=144,h=108;
        const Box a{float(l),float(t),float(l+w),float(t+h)};
        auto strokes=card(a,list);
        if(p==Paint::NoEdge)for(auto& draw:strokes)draw.read=false;
        d.begin();d.paint(strokes);
        std::fill(d.stats.begin(),d.stats.end(),0);
        for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x){
            const bool side=x==0 || x==w-1 || y==0 || (p!=Paint::Three && y==h-1);
            const bool dots=x%4==0 && y%4==0;
            const bool text=x>=10 && x<108 && (y-20<4 || y-38<4 || y-64<4);
            const bool body=p==Paint::Dots?dots:p==Paint::Row?y==24:p==Paint::Column?x==24:
                            p==Paint::Rim?false:text;
            if(alpha && p!=Paint::Blank && (body || (side && p!=Paint::Field)))
                d.stats[(t+y)/4*Device::pitch+(l+x)/4]+=1u<<21;
        }
        const auto f=d.finish();
        const bool up=p==Paint::Label && alpha;
        if(up)++count;
        if(f.relief.count!=unsigned(up))
            std::printf("Dark backing at %u,%u kind %u alpha %d list %u, raised %u.\n",
                l,t,unsigned(p),alpha,unsigned(list),f.relief.count);
        require(f.relief.count==unsigned(up),"Changing alignment changed a window or raised sparse unrelated ink");
        if(up){
            require(f.relief.regions[0].l==l && f.relief.regions[0].t==t &&
                    f.contactScale(float(l+60)/2560,float(t+22)/1440)<.98f,
                    "Contact not on the same dark label");
        }
    };
    for(unsigned x=800;x<804;++x)for(unsigned y=452;y<456;++y){
        check(x,y,Paint::Label,1,false);
        check(x,y,Paint::Label,1,true);
    }
    for(auto p:{Paint::Blank,Paint::Dots,Paint::Rim,Paint::Three,Paint::Field,Paint::NoEdge,
                Paint::Row,Paint::Column})
        check(800,452,p,1,true);
    check(800,452,Paint::Label,0,false);
    check(801,455,Paint::Label,0,true);
    std::fill(d.stats.begin(),d.stats.end(),16u<<21);
    std::printf("Dark body, %u placements and ten negatives passed.\n",count);
}
void lifetime(Device& device) {
    auto& d=device;
    const auto at=[](const HudFrame& f,float x,float y){return f.contactScale(x/2560,y/1440);};
    const auto closeTo=[](float a,float b){return std::abs(a-b)<.00001f;};
    d.begin();d.paint(sprite(owner));d.paint(card(menu,true));d.paint(card(child));
    const auto a=d.finish();
    require(a.relief.count==2 && closeTo(at(a,700,500),1) && closeTo(at(a,1260,680),.97f) &&
            closeTo(at(a,1370,750),.96f),"Nested menu depths were not ordered");
    // Same delayed slot. Lack of draws is evidence that the old popup closed.
    d.begin();require(!d.finish().relief.count,"Windows survived an empty phase");
    d.begin();d.paint(card(menu));require(!d.finish(false).relief.count,"Missing end carried a window");
    d.begin();d.paint(sprite(owner));require(!d.finish().relief.count,"Inventory rose by itself");
    d.begin();d.paint(card(menu));d.paint(sprite(owner));
    require(!d.finish().relief.count,"Later owner inherited the hidden popup");
    d.begin();d.paint(card(menu));d.c->OMSetRenderTargets(1,d.rt2.GetAddressOf(),nullptr);
    d.paint(card(child));require(!d.finish().relief.count,"Two matching target sizes were mistaken for one");
    d.begin();d.paint(card(menu));d.hooks.clear();
    require(!d.finish().relief.count,"Cleared callback still owned a region");
    d.begin();d.paint(card(menu));auto dialog=d.finish(true,true);
    require(dialog.relief.count==1 && closeTo(at(dialog,1200,760),.955f),"Popup displaced a confirmation");
    d.begin();d.paint(card({1200,880,1440,1056}));
    require(!d.finish(true,false,true).relief.count,"A cut region split between pages");
    d.begin();d.paint(card(menu));
    std::fill(d.stats.begin(),d.stats.end(),0); // primary bit 30 still set
    require(!d.finish().relief.count,"Between-name continuation passed as a window");
    std::fill(d.stats.begin(),d.stats.end(),16u<<21);
    auto cut=card(menu);
    cut[3].clip={1200,600,1250,800};
    d.begin();d.paint(cut);
    require(!d.finish().relief.count,"A controls-only viewport became a popup");
    d.begin();
    for(unsigned j=0;j<5;++j)d.paint(card({400.f+260*j,400,600.f+260*j,540}));
    require(!d.finish().relief.count,"Excess menus published a partial stack");
    d.begin();d.paint(card(child));
    for(unsigned i=0;i<HudWindows::drawLimit;++i)HudQuads::boundary(d.c.Get(),12);
    require(!d.finish().relief.count,"Window overflow published a truncated list");
    d.begin();d.paint(card(menu));
    for(unsigned j=0;j<360;++j)d.stats[j*Device::pitch+364]=0;
    const auto clean=d.finish();
    require(clean.relief.count==1 && closeTo(at(clean,1456,700),1) && closeTo(at(clean,1300,700),.97f),
            "A new menu changed the depth of adjacent base pixels");
    // After lockout, use the old, still-registered frame. A recycled
    // buffer must never edit the pose of an already submitted HUD.
    require(closeTo(at(a,1370,750),.96f),"Previously published placement mutated");
    d.begin();d.paint(card(menu));d.paint(card(menu));
    const auto twice=d.finish();
    require(twice.relief.count==1 && closeTo(at(twice,1260,680),.97f),
            "Duplicate paint was treated as another level");
    std::printf("Nested menus, target, partial strip, overflow, reseat and stale owner checks passed.\n");
}
}
int main(int argc,char** argv) try {
    if(argc==2 && std::string_view(argv[1])=="--shapes")return replay::windows();
    detect();
    leaning();
    delayedRead();
    dialogAccounting();
    fractionalPaint();
    if(argc==2 && std::string_view(argv[1])=="--cpu")return 0;
    Device d{vr::test::software(argc,argv)};
    if(!d.d){std::puts("Physical D3D11 adapter unavailable.");return 77;}
    lifetime(d);
    tipFallback(d);
    shortcuts(d);
    darkBacking(d);
    confirmations(d);
    return 0;
} catch(const std::exception& e){
    std::fprintf(stderr,"Window check failed: %s\n",e.what());return 1;
}
