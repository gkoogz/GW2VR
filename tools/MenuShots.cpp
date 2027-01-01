// Draws every page of the menu, the icon, the quick menu and the small
// performance display into PNG files. Software graphics only.
#include "VrMenu.h"
#include "WorldBudget.h"
#include "host/MenuFonts.h"
#include "panes/InputThread.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <vector>

using namespace vr;
using Microsoft::WRL::ComPtr;
namespace {
void need(HRESULT r,const char* what) {if(FAILED(r)) throw std::runtime_error(what);}
constexpr char program[]=R"(
cbuffer P:register(b0){float4 k;};
struct V{float4 p:SV_Position;float4 c:COLOR0;float2 t:TEXCOORD0;};
V vs(float2 p:POSITION,float2 t:TEXCOORD0,float4 c:COLOR0){V o;o.p=float4(p*k.xy+float2(-1,1),0,1);o.c=c;o.t=t;return o;}
SamplerState s:register(s0);Texture2D i:register(t0);
float4 ps(V v):SV_Target{return v.c*i.Sample(s,v.t);})";

struct Canvas {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11ShaderResourceView> font;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<ID3D11Buffer> buffer(const void* data,size_t bytes,UINT bind) {
        D3D11_BUFFER_DESC d{UINT((bytes+15)&~size_t(15)),D3D11_USAGE_DEFAULT,bind,0,0,0};
        std::vector<unsigned char> padded(d.ByteWidth);
        std::memcpy(padded.data(),data,bytes);
        const D3D11_SUBRESOURCE_DATA init{padded.data(),0,0};
        ComPtr<ID3D11Buffer> b;
        need(device->CreateBuffer(&d,&init,&b),"Buffer");
        return b;
    }
    Canvas() {
        need(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&ctx),"Software device");
        ComPtr<ID3DBlob> v,p;
        need(D3DCompile(program,sizeof program-1,nullptr,nullptr,nullptr,"vs","vs_4_0",0,0,&v,nullptr),"Vertex shader");
        need(D3DCompile(program,sizeof program-1,nullptr,nullptr,nullptr,"ps","ps_4_0",0,0,&p,nullptr),"Pixel shader");
        need(device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs),"Vertex shader");
        need(device->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&ps),"Pixel shader");
        const D3D11_INPUT_ELEMENT_DESC in[]{{"POSITION",0,DXGI_FORMAT_R32G32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,8,D3D11_INPUT_PER_VERTEX_DATA,0},{"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,16,D3D11_INPUT_PER_VERTEX_DATA,0}};
        need(device->CreateInputLayout(in,3,v->GetBufferPointer(),v->GetBufferSize(),&layout),"Layout");
        D3D11_BLEND_DESC b{};
        b.RenderTarget[0]={TRUE,D3D11_BLEND_SRC_ALPHA,D3D11_BLEND_INV_SRC_ALPHA,D3D11_BLEND_OP_ADD,D3D11_BLEND_ONE,D3D11_BLEND_INV_SRC_ALPHA,D3D11_BLEND_OP_ADD,15};
        need(device->CreateBlendState(&b,&blend),"Blend");
        D3D11_RASTERIZER_DESC r{};r.FillMode=D3D11_FILL_SOLID;r.CullMode=D3D11_CULL_NONE;r.ScissorEnable=r.DepthClipEnable=TRUE;
        need(device->CreateRasterizerState(&r,&raster),"Raster");
        D3D11_SAMPLER_DESC s{};s.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_WRAP;s.MaxLOD=D3D11_FLOAT32_MAX;
        need(device->CreateSamplerState(&s,&sampler),"Sampler");
        need(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"COM");
        need(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&wic)),"Image writer");
    }
    void atlas() {
        unsigned char* px;int w,h;
        auto& io=ImGui::GetIO();
        io.Fonts->GetTexDataAsRGBA32(&px,&w,&h);
        D3D11_TEXTURE2D_DESC d{};d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA init{px,UINT(w*4),0};
        ComPtr<ID3D11Texture2D> t;
        need(device->CreateTexture2D(&d,&init,&t),"Font");
        need(device->CreateShaderResourceView(t.Get(),nullptr,font.ReleaseAndGetAddressOf()),"Font view");
        io.Fonts->TexID=font.Get();
    }
    // Part of the finished picture, enlarged by whole pixels.
    void save(const std::filesystem::path& file,unsigned x,unsigned y,unsigned w,unsigned h,unsigned zoom) {
        const auto* data=ImGui::GetDrawData();
        const UINT W=UINT(data->DisplaySize.x),H=UINT(data->DisplaySize.y);
        D3D11_TEXTURE2D_DESC d{};d.Width=W;d.Height=H;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.BindFlags=D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> image,copy;
        ComPtr<ID3D11RenderTargetView> target;
        need(device->CreateTexture2D(&d,nullptr,&image),"Image");
        need(device->CreateRenderTargetView(image.Get(),nullptr,&target),"Target");
        const float ground[]{.27f,.31f,.29f,1};
        ctx->ClearRenderTargetView(target.Get(),ground);
        ctx->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
        const float scale[]{2.f/W,-2.f/H,0,0};
        const auto params=buffer(scale,sizeof scale,D3D11_BIND_CONSTANT_BUFFER);
        const D3D11_VIEWPORT vp{0,0,float(W),float(H),0,1};
        ctx->RSSetViewports(1,&vp);ctx->RSSetState(raster.Get());ctx->OMSetBlendState(blend.Get(),nullptr,~0u);
        ctx->IASetInputLayout(layout.Get());ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->VSSetConstantBuffers(0,1,params.GetAddressOf());ctx->PSSetSamplers(0,1,sampler.GetAddressOf());
        for(int i=0;i<data->CmdListsCount;++i) {
            const auto& l=*data->CmdLists[i];
            if(l.VtxBuffer.empty() || l.IdxBuffer.empty()) continue;
            const auto vb=buffer(l.VtxBuffer.Data,l.VtxBuffer.size_in_bytes(),D3D11_BIND_VERTEX_BUFFER);
            const auto ib=buffer(l.IdxBuffer.Data,l.IdxBuffer.size_in_bytes(),D3D11_BIND_INDEX_BUFFER);
            const UINT stride=sizeof(ImDrawVert),zero=0;
            ctx->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&zero);
            ctx->IASetIndexBuffer(ib.Get(),sizeof(ImDrawIdx)==2?DXGI_FORMAT_R16_UINT:DXGI_FORMAT_R32_UINT,0);
            for(const auto& c:l.CmdBuffer) {
                const D3D11_RECT clip{LONG(c.ClipRect.x),LONG(c.ClipRect.y),LONG(c.ClipRect.z),LONG(c.ClipRect.w)};
                auto* view=static_cast<ID3D11ShaderResourceView*>(c.TextureId);
                ctx->RSSetScissorRects(1,&clip);ctx->PSSetShaderResources(0,1,&view);
                ctx->DrawIndexed(c.ElemCount,c.IdxOffset,int(c.VtxOffset));
            }
        }
        d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        need(device->CreateTexture2D(&d,nullptr,&copy),"Copy");
        ctx->CopyResource(copy.Get(),image.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        need(ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&m),"Read");
        w=std::min(w,W-x);h=std::min(h,H-y);
        std::vector<uint32_t> out(size_t(w)*h*zoom*zoom);
        for(unsigned v=0;v<h*zoom;++v) for(unsigned u=0;u<w*zoom;++u)
            out[size_t(v)*w*zoom+u]=0xff000000u|reinterpret_cast<const uint32_t*>(static_cast<const char*>(m.pData)+size_t(y+v/zoom)*m.RowPitch)[x+u/zoom];
        ctx->Unmap(copy.Get(),0);
        ComPtr<IWICStream> stream;ComPtr<IWICBitmapEncoder> encoder;ComPtr<IWICBitmapFrameEncode> frame;
        need(wic->CreateStream(&stream),"Stream");
        need(stream->InitializeFromFilename(file.c_str(),GENERIC_WRITE),"PNG file");
        need(wic->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder),"Encoder");
        need(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache),"Encoder");
        need(encoder->CreateNewFrame(&frame,nullptr),"Frame");
        need(frame->Initialize(nullptr),"Frame");
        need(frame->SetSize(w*zoom,h*zoom),"Size");
        auto format=GUID_WICPixelFormat32bppBGRA;
        need(frame->SetPixelFormat(&format),"Format");
        need(frame->WritePixels(h*zoom,w*zoom*4,UINT(out.size()*4),reinterpret_cast<BYTE*>(out.data())),"Pixels");
        need(frame->Commit(),"Frame");need(encoder->Commit(),"PNG");
    }
};

struct Scene {
    VrMenu menu;
    Settings s;
    MenuView v;
    Hotkeys keys;
    IconRect at{38,33,38,38};
    bool open=true,quick=false,monitor=false;
    ImVec2 mouse{-1,-1};
};
// Apply the selected quality rule to the sample timings after the page
// has set its mode. The preview used to hard-code 40% even for Light,
// Medium and the fixed-resolution option.
void previewSize(Scene& x) {
    auto& v=x.v;
    if(!v.perf.valid || !v.perf.trueVr)return;
    WorldBudget budget;
    budget.configure(v.state.submitted,v.state.eyeLimits,x.s.adaptiveWorld,1,0,x.s.leastWorld(),x.s.level().share);
    for(unsigned t=50;t<=4000;t+=50)
        budget.sample(t,v.perf.budgetMs,v.perf.gpuMs,budget.revision());
    v.state.worldSize=budget.world();
    v.perf.world=v.state.worldSize.eye[0].width;
    if(v.perf.share()<x.s.level().least || v.perf.share()>100)
        throw std::runtime_error("World resolution outside the selected range");
}
// The game's own icons and the other host's bar, drawn from measured places.
void desk(bool bar) {
    auto& d=*ImGui::GetBackgroundDrawList();
    for(int i=0;i<11;++i) d.AddCircleFilled({16.5f+33.3f*i,16.f},10,IM_COL32(190,186,158,235),7);
    d.AddRect({2,71},{43,112},IM_COL32(20,20,24,255));
    d.AddRectFilled({3,72},{42,111},IM_COL32(60,66,70,255));
    if(!bar) return;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(0,0));
    ImGui::SetNextWindowPos({0,33});ImGui::SetNextWindowSize({38,38});
    ImGui::Begin("QuickAccess",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoBackground|ImGuiWindowFlags_NoSavedSettings);
    ImGui::GetWindowDrawList()->AddRectFilled({6,39},{32,65},IM_COL32(120,150,190,255),5);
    ImGui::End();
    ImGui::PopStyleVar();
}
void frame(Scene& x,bool bar) {
    auto& io=ImGui::GetIO();
    io.MousePos=x.mouse;io.DeltaTime=1.f/60;
    ImGui::NewFrame();
    desk(bar);
    IconInput in;
    in.width=io.DisplaySize.x;in.height=io.DisplaySize.y;in.scale=1.11f;
    in.other=VrMenu::sharedBar(in.bar)==VrMenu::Bar::Shown;
    x.at=placeIcon(in);
    MenuWish wish;
    x.menu.icon(x.at,1.11f,x.open,x.s,x.v,wish);
    if(x.quick) x.menu.quick(x.at,x.s,x.v,wish);
    if(x.monitor) x.menu.monitor(x.at,x.v.perf,x.s,wish);
    if(x.open) x.menu.window(x.open,x.s,x.v,x.keys,wish);
    ImGui::Render();
}
ImGuiWindow* find(const char* name) {
    auto* w=ImGui::FindWindowByName(name);
    if(!w || !w->Active) throw std::runtime_error(name);
    return w;
}
} // namespace

int wmain(int argc,wchar_t** argv) try {
    const bool displays=argc==3 && std::wcscmp(argv[2],L"--displays")==0;
    if(argc!=2 && !displays) return 2;
    const std::filesystem::path out=argv[1];
    std::filesystem::create_directories(out);
    Canvas canvas;
    unsigned written=0,wide=0;
    // The plain font of ImGui and a large one, as the two hosts may differ.
    for(const bool large:{false,true}) {
        ImGui::CreateContext();
        auto& io=ImGui::GetIO();
        io.IniFilename=nullptr;io.DisplaySize={1000,1000};
        wchar_t windows[MAX_PATH]{};
        const UINT length=GetWindowsDirectoryW(windows,MAX_PATH);
        const auto file=length && length<MAX_PATH ?
            std::filesystem::path(windows)/"Fonts"/"segoeui.ttf":std::filesystem::path{};
        const std::string face=std::filesystem::is_regular_file(file)?file.u8string():std::string{};
        gw2vr::host::MenuFonts fonts;
        if(displays)fonts.prepare(*io.Fonts,face.empty()?nullptr:face.c_str());
        else if(large && !face.empty())io.Fonts->AddFontFromFileTTF(face.c_str(),19);
        canvas.atlas();
        const std::wstring suffix=large?L"-large":L"";
        const auto shoot=[&](Scene& x,const std::wstring& name,const char* only,unsigned zoom,bool bar=true) {
            for(int i=0;i<4;++i) frame(x,bar);
            if(only) {
                const auto* w=find(only);
                if(w->Pos.x<0 || w->Pos.y<0 || w->Pos.x+w->Size.x>io.DisplaySize.x+1 ||
                   w->Pos.y+w->Size.y>io.DisplaySize.y+1)
                    throw std::runtime_error("Menu escaped the viewport");
                // Nothing may be cut off on either side.
                if(w->ContentSize.x>w->SizeFull.x-2*w->WindowPadding.x+1.f)
                    std::printf("Too wide: %ls%ls, %.0f of %.0f\n",name.c_str(),suffix.c_str(),w->ContentSize.x,w->SizeFull.x-2*w->WindowPadding.x),++wide;
                if(w->ScrollbarY) std::printf("Scrolls: %ls%ls\n",name.c_str(),suffix.c_str());
                canvas.save(out/(name+suffix+L".png"),unsigned(std::max(0.f,w->Pos.x-8)),unsigned(std::max(0.f,w->Pos.y-8)),
                            unsigned(w->Size.x+16),unsigned(w->Size.y+16),zoom);
            } else canvas.save(out/(name+suffix+L".png"),0,0,460,x.quick?320:200,zoom);
            ++written;
        };
        const auto playing=[](Scene& x) {
            auto& v=x.v;
            v.busy=v.served=true;v.running=1;v.title="True VR Orbit is on";v.text="Right-drag to turn. Ctrl+Alt+B shows the whole game screen.";
            v.state.projected=v.state.worldReady=true;v.state.width=v.state.height=3036;v.state.presented=32165;
            v.state.headset="Test headset";
            v.state.submitted={{{3036,3036},{3036,3036}}};
            v.state.eyeLimits.recommended[0]=v.state.eyeLimits.recommended[1]={3036,3036};
            v.state.eyeLimits.maximum[0]=v.state.eyeLimits.maximum[1]={8192,8192};
            v.canRebuild=v.canLearn=true;v.copied=11111;v.drift=.02f;
            v.perf={true,true,true,true,30.1f,80,8.7f,31,17.5f,12.5f,173,0,v.state.width,PerfView::Hint::Heavy};
        };
        // Values the owner uses today.
        const auto owner=[](Settings& s) {
            s.immersive=true;s.mode=1;s.cameraOrigin=2;s.renderScale=1;s.arrowTurn=true;s.turnSensitivity=130;
            s.hudSize=100;s.skillDrop=51.5f;s.hudCurve=40;s.keyboard=true;s.smoothMotion=false;
        };
        const auto page=[&](const char* tab,const std::wstring& name,const std::function<void(Scene&)>& prepare,const std::function<void()>& before={}) {
            Scene x;
            owner(x.s);
            x.v.pro.preview=true;
            x.v.pro.installed={GW2VR_PREVIEW_VERSION};
            x.v.title="Ready";x.v.text="Choose a mode to start VR.";
            if(prepare) prepare(x);
            previewSize(x);
            for(int i=0;i<2;++i) frame(x,false);
            auto* w=find("GW2 VR");
            auto* bar=ImGui::GetCurrentContext()->TabBars.GetByKey(ImHashStr("##Tabs",0,w->ID));
            if(!bar) throw std::runtime_error("No tabs");
            const auto requested=ImHashStr(tab,0,bar->ID);
            bar->NextSelectedTabId=requested;
            w->DC.StateStorage->Clear();
            if(before) before();
            shoot(x,name,"GW2 VR",1,false);
            bar=ImGui::GetCurrentContext()->TabBars.GetByKey(ImHashStr("##Tabs",0,w->ID));
            if(!bar || bar->VisibleTabId!=requested)throw std::runtime_error(std::string("Missing tab ")+tab);
        };
        if(displays) {
            // Select the production fonts and visit the pages as the same
            // open menu moves between monitors and client shapes.
            struct Display {unsigned w,h,dpi;};
            for(const Display d:std::initializer_list<Display>{{1920,1080,96},{1082,1080,144},
                    {1442,1440,120},{3840,2160,96},{2162,2160,192},{2162,2160,288}}) {
                io.DisplaySize={float(d.w),float(d.h)};
                io.FontDefault=fonts.select(d.w,d.h,d.dpi);
                const auto prefix=std::to_wstring(d.w)+L"x"+std::to_wstring(d.h)+L"-"+std::to_wstring(d.dpi);
                const auto prepare=[&](Scene& x){
                    playing(x);
                    x.s.mode=unsigned(Mode::Fixed);x.s.cameraOrigin=0;
                    x.v.title="True VR Fixed is on";x.v.running=int(Mode::Fixed);
                    x.s.hudAspect=d.w==d.h+2 ? ClientAspect::square : 1u;
                    x.v.aspectState=ClientAspect::State::Applied;
                    x.v.clientWidth=d.w;x.v.clientHeight=d.h;
                };
                page("Interface",prefix+L"-interface",prepare);
                page("Picture",prefix+L"-picture",prepare);
                page("Update / Pro Mode",prefix+L"-update",prepare);
                const auto saveHeader=[&](const wchar_t* name) {
                    const auto* menu=find("GW2 VR");
                    auto* bar=ImGui::GetCurrentContext()->TabBars.GetByKey(ImHashStr("##Tabs",0,menu->ID));
                    canvas.save(out/(prefix+name+L".png"),unsigned(menu->Pos.x),unsigned(menu->Pos.y),
                                unsigned(menu->Size.x),unsigned(bar->BarRect.Max.y-menu->Pos.y+6),1);
                    ++written;
                };
                saveHeader(L"-title");
                page("Update / Pro Mode",prefix+L"-licensed",[&](Scene& x){
                    prepare(x);x.v.pro.access=pro::Access::ProForever;
                });
                saveHeader(L"-title-licensed");
            }
            ImGui::DestroyContext();
            break;
        }
        const auto unfold=[](const char* header) {
            auto* w=find("GW2 VR");
            const auto id=ImHashStr(header,0,ImHashStr("Advanced",0,ImHashStr("##Tabs",0,w->ID)));
            w->DC.StateStorage->SetInt(id,1);
        };
        page("Start",L"1-start",{});
        page("Start",L"1-start-running",playing);
        page("Start",L"1-start-problem",[](Scene& x){x.v.tone=MenuView::Tone::Warn;x.v.title="VR stopped";
            x.v.text="Headset unavailable. Connect it to the PC, wake it, then try again.";});
        page("Picture",L"2-picture",playing);
        page("Picture",L"2-picture-custom",[&](Scene& x){playing(x);x.s.adaptiveWorld=false;});
        page("Picture",L"2-picture-light",[&](Scene& x){playing(x);x.s.dynamicLevel=1;});
        page("Picture",L"2-picture-strong",[&](Scene& x){playing(x);x.s.dynamicLevel=3;});
        page("Interface",L"3-interface",playing);
        page("Interface",L"3-depth",[&](Scene& x){
            playing(x);x.v.running=0;x.v.perf.trueVr=false;
            x.s.depthLayout.size=115;x.s.depthLayout.down=-4;x.s.depthLayout.curve=20;
        });
        page("Interface",L"3-interface-windows",[&](Scene& x){playing(x);x.s.panes=true;});
        page("Interface",L"3-interface-windows-alttab",[&](Scene& x){playing(x);x.s.panes=x.s.paneAltTab=true;x.v.altTab=pane::AltTab::GameReads;});
        page("Mouse",L"4-mouse",playing);
        page("Keys",L"5-keys",[](Scene& x){x.s.keys[2]={0x31,0};x.s.keys[4]={KeyChord::mouse|4,KeyChord::shift};});
        page("Advanced",L"6-advanced",playing);
        page("Advanced",L"6-animated",[&](Scene& x){
            playing(x); x.s.sceneryPace=x.s.sceneryLighting=2;
            x.v.scenerySupply=768;x.s.keepScenery=true;
            x.v.scenery={true,true,SceneryFeedback::Light::Reused};
        });
        page("Advanced",L"6-custom",[&](Scene& x){
            playing(x); x.s.sceneryPace=2;x.s.sceneryLighting=1;x.v.scenerySupply=768;
        });
        page("Advanced",L"6-trial",[&](Scene& x){
            playing(x); x.s.sceneryPace=2;x.s.sceneryLighting=1;x.v.scenerySupply=768;
        },[&]{unfold("Adjust scenery and lighting separately");});
        page("Advanced",L"6-other",[&](Scene& x){
            playing(x); x.s.headThread=x.s.sceneSlots=true;
        },[&]{unfold("Other experiments");});
        page("Advanced",L"6-advanced-open",playing,[&]{unfold("Picture details");unfold("Flat game screen");unfold("Rendering");});
        page("Update / Pro Mode",L"7-update",playing);
        page("Update / Pro Mode",L"7-licensed",[&](Scene& x){
            playing(x);x.v.pro.access=pro::Access::ProForever;
        });
        {
            Scene x;
            x.open=false;x.monitor=true;playing(x);previewSize(x);
            shoot(x,L"7-icon-monitor",nullptr,2);
            x.monitor=false;x.v.busy=false;
            shoot(x,L"7-icon",nullptr,2);
            x.v.tone=MenuView::Tone::Warn;x.v.title="VR stopped";x.mouse={57,52};
            shoot(x,L"7-icon-hover",nullptr,2);
            x.mouse={-1,-1};x.v.tone=MenuView::Tone::Good;
            shoot(x,L"7-icon-alone",nullptr,2,false);
            x.quick=true;x.s.mode=1;
            shoot(x,L"8-quick",nullptr,2);
            x.v.pro.access=pro::Access::ProForever;
            shoot(x,L"8-quick-licensed","##GW2VRQuick",2);
            x.v.pro.access=pro::Access::Unknown;
            x.v.countdown=2.4f;
            shoot(x,L"8-quick-countdown",nullptr,2);
            x.v.countdown=0;x.v.busy=true;x.v.title="Waiting for the world";
            shoot(x,L"8-quick-running",nullptr,2);
        }
        // Resize an open, busy menu, including the longest footer. The
        // screenshot should show the whole shell and the inner scrollbar.
        for(const auto viewport:{ImVec2{1920,1080},ImVec2{1280,720}}){
            io.DisplaySize=viewport;
            page("Interface",viewport.y==1080?L"9-interface-1080p":L"9-interface-720p",[&](Scene& x){
                playing(x);
                x.s.performance=x.s.panes=x.s.paneAltTab=true;
                x.s.iconPlace=2;
                x.v.altTab=pane::AltTab::GameReads;
            });
        }
        ImGui::DestroyContext();
    }
    std::printf("%s: %u pictures.\n",wide?"FAILED":"PASS",written);
    return wide?1:0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAILED: %s\n",e.what());
    return 1;
}
