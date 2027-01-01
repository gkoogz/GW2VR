// Game-side capture, worker calibration, shared D3D11 transfers and native
// stereo run together here. Only GW2, Nexus and the OpenXR runtime are fake.
// No input hooks, window, headset or game process are involved.
#include "Session.h"
#include "TestDevice.h"
#include "HudProbe.h"
#include "SessionResources.h"
#include "FakeXR.h"
#include "VrStage.h"
#include "LabControl.h"
#include "DrawFixture.h"
#include <dxgi1_2.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace {
using namespace vr;
using drawfixture::expect;
using drawfixture::width;
using drawfixture::height;
using drawfixture::fixtureCount;
NexusLinkData_t linkData{};
void* links(const char* key) {
    return std::strcmp(key,DL_NEXUS_LINK)==0 ? &linkData : nullptr;
}
void logLine(ELogLevel,const char*,const char* line) {std::puts(line);}

// On a default Windows clock Sleep(5) can round up to a full 15.6 ms
// tick. Each synthetic frame polls asynchronous work, so coarse sleeps
// multiply across several polls and starve the independent XR worker of
// recent test scenes. Use a local timer without changing system timing.
void postInterval(unsigned micros=5000) {
    struct Timer {
        HANDLE handle=CreateWaitableTimerExW(nullptr,nullptr,0x2,TIMER_MODIFY_STATE|SYNCHRONIZE);
        ~Timer() { if(handle) CloseHandle(handle); }
    };
    thread_local Timer interval;
    LARGE_INTEGER due{};
    due.QuadPart=-10LL*micros;
    if(interval.handle && SetWaitableTimer(interval.handle,&due,0,nullptr,nullptr,FALSE)) {
        WaitForSingleObject(interval.handle,micros/1000+25);
    } else Sleep((micros+999)/1000);
}

#include "VisiblePlayer.inl"

// Synthetic timing only. Never record game frames or user input.
struct PairTrace {
    struct Sample {double elapsed{};unsigned changed{},parts{},animated{};bool fresh{};};
    static constexpr unsigned limit=4096;
    std::array<Sample,limit> rows{};
    unsigned count{};
    void exportTiming(unsigned expected) const {
        expect(count && count==expected && count<=rows.size(),"Incomplete movement trace");
        for(unsigned i=0;i<count;++i) {
            const auto& entry=rows[i];
            std::printf("Pose sample %.3f %u %u %u %u\n",entry.elapsed,entry.changed,
                        unsigned(entry.fresh),entry.parts,entry.animated);
        }
    }
};
PairTrace trace;
bool headThread=false; // the world on its own thread
bool edges=false;
void observePair(unsigned interval,double elapsed,bool fresh,const scenery::PlayerEvidence& value) noexcept {
    // The single stereo writer records the second full interval. The
    // test reads only after join, with no disk access during the run.
    if(interval!=1)return;
    // With the head thread one pair fills several refreshes.
    if(!value.pairs)return;
    if(visible.enabled)visible.sample(value);
    if(trace.count<trace.rows.size())
        trace.rows[trace.count]={elapsed,value.changed,value.parts,value.animated,fresh};
    ++trace.count;
}

// Submit a synthetic character through the same capture and worker
// as a world. Immutable body meshes and independently rewritten
// attachments have to arrive together. No game process is needed.
struct Outfit {
    UINT skins{},streamed{};
    bool sparse{};
    UINT backgroundSkins{},backgroundProps{};
    bool armed{}; // a sword the pose capture knows nothing about
    unsigned parts() const {return skins+streamed;}
};

struct TestActor {
    unsigned updates{},active{},calibrated{},overlap{};
    ComPtr<ID3D11InputLayout> skin;
    ComPtr<ID3D11VertexShader> second;
    // Rigid world transforms in sixteen distinct draw bindings give
    // the production camera verifier an independent world-space basis.
    std::array<ComPtr<ID3D11Buffer>,16> witnesses;
    struct Stream {
        ComPtr<ID3D11Buffer> part,triangles;
        UINT vertices{};
        std::vector<uint16_t> indices;
    };
    std::vector<ComPtr<ID3D11Buffer>> torso,bystanders,props;
    std::vector<Stream> streams;
    ComPtr<ID3D11Buffer> faces,bodyCB,partCB,sword;
    static constexpr UINT count=6,step=56;
    UINT streamBytes{};
    bool strips{};

    TestActor(drawfixture::Fixture& f,Outfit outfit)
        :torso(outfit.skins),bystanders(outfit.backgroundSkins),props(outfit.backgroundProps),
         streams(outfit.streamed),strips(outfit.parts()>2 && !outfit.sparse) {
        D3D11_INPUT_ELEMENT_DESC layout[]{drawfixture::element,
            {"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0}};
        expect(SUCCEEDED(f.device->CreateInputLayout(layout,2,f.code->GetBufferPointer(),
                         f.code->GetBufferSize(),&skin)),"Actor input");
        drawsurvey::graphics().batch.layout(skin.Get(),layout,2);
        const auto make=[&](UINT bind,UINT bytes,D3D11_USAGE usage,const void* initial=nullptr) {
            D3D11_BUFFER_DESC desc{};
            desc.Usage=usage;desc.ByteWidth=bytes;desc.BindFlags=bind;
            if(usage==D3D11_USAGE_DYNAMIC) desc.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
            D3D11_SUBRESOURCE_DATA data{initial};
            ComPtr<ID3D11Buffer> result;
            expect(SUCCEEDED(f.device->CreateBuffer(&desc,initial?&data:nullptr,&result)),"Actor buffer");
            return result;
        };
        const float body[4][4]={{-.18f,0,2.8f,0},{.18f,0,2.8f,0},{-.18f,-.52f,2.8f,0},{.18f,-.52f,2.8f,0}};
        const uint16_t ids[]{0,1,2,2,1,3};
        auto code=drawfixture::compile("cbuffer Camera : register(b0) { row_major float4x4 view; };"
            "float4 main(float3 p : POSITION) : SV_Position { return mul(float4(p,1),view); }","vs_5_0");
        expect(SUCCEEDED(f.device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&second)),
            "Second actor shader");
        drawsurvey::graphics().batch.program(second.Get(),code->GetBufferPointer(),code->GetBufferSize());
        for(auto& vb:witnesses) vb=make(D3D11_BIND_VERTEX_BUFFER,sizeof body,D3D11_USAGE_IMMUTABLE,body);
        for(auto* set:{&torso,&bystanders,&props}) for(auto& piece:*set)
            piece=make(D3D11_BIND_VERTEX_BUFFER,sizeof body,D3D11_USAGE_IMMUTABLE,body);
        if(outfit.armed) sword=make(D3D11_BIND_VERTEX_BUFFER,sizeof body,D3D11_USAGE_IMMUTABLE,body);
        faces=make(D3D11_BIND_INDEX_BUFFER,sizeof ids,D3D11_USAGE_IMMUTABLE,ids);
        bodyCB=make(D3D11_BIND_CONSTANT_BUFFER,16656,D3D11_USAGE_DEFAULT);
        partCB=make(D3D11_BIND_CONSTANT_BUFFER,400,D3D11_USAGE_DEFAULT);
        // Different draw ranges and live indices give every attachment
        // its own stream key. The number of parts comes from the log.
        // Vertex counts and shapes are synthetic. Each uses fresh data.
        for(UINT j=0;j<outfit.streamed;++j) {
            auto& row=streams[j];
            row.vertices=666+j*555;
            if(strips) {
                // An indexed ribbon with a fresh position at every vertex.
                row.indices.reserve(3*(row.vertices-2));
                for(UINT k=0;k+2<row.vertices;++k)
                    row.indices.insert(row.indices.end(),{uint16_t(k+(k%2)),uint16_t(k+1-(k%2)),uint16_t(k+2)});
            } else {
                // A short draw can legally reach the tail of a much
                // larger buffer. Do not infer the last index from count.
                row.indices={0,1,2,2,1,uint16_t(row.vertices-1)};
                for(UINT k=1;k<=j;++k)
                    row.indices.insert(row.indices.end(),{uint16_t(k+2),uint16_t(k+3),uint16_t(k+4)});
            }
            row.part=make(D3D11_BIND_VERTEX_BUFFER,row.vertices*step,D3D11_USAGE_DYNAMIC);
            row.triangles=make(D3D11_BIND_INDEX_BUFFER,UINT(row.indices.size()*sizeof(uint16_t)),D3D11_USAGE_DYNAMIC);
            streamBytes+=row.vertices*step;
        }
    }
    void draw(drawfixture::Fixture& f,bool full,float x) {
        using namespace DirectX;
        auto* c=f.ctx.Get();
        auto& batch=drawsurvey::graphics().batch;
        auto& pose=batch.animation();
        if(!full) {
            ++updates;
            if(pose.available()) pose.start(c);
            if(pose.active()) {
                ++active;
                if(pose.feed()->ready.load(std::memory_order_acquire)) ++calibrated;
            }
        }
        auto upload=[&](ID3D11Buffer* cb,float dx,float dy=0.f,float shift=0.f) {
            std::array<uint8_t,16656> raw{};
            XMFLOAT4X4 projection;
            XMStoreFloat4x4(&projection,XMMatrixTranslation(dx,dy,0)*
                XMMatrixPerspectiveFovLH(XM_PIDIV2,drawfixture::aspect,.1f,drawfixture::farZ));
            std::memcpy(raw.data(),&projection,sizeof projection);
            const float transform[]={1,0,0,shift,0,1,0,0,0,0,1,2.8f};
            std::memcpy(raw.data()+19*16,transform,sizeof transform);
            c->UpdateSubresource(cb,0,nullptr,raw.data(),0,0);
            c->VSSetConstantBuffers(0,1,&cb);
        };
        auto* shader=f.vs.Get();
        auto draw=[&](ID3D11InputLayout* layout,ID3D11Buffer* vb,UINT stride,ID3D11Buffer* ib,UINT n) {
            const UINT zero=0;
            c->IASetInputLayout(layout);
            c->IASetVertexBuffers(0,1,&vb,&stride,&zero);
            c->IASetIndexBuffer(ib,DXGI_FORMAT_R16_UINT,0);
            if(full) batch.sample(c,shader,n,0,0);
            else if(pose.active()) pose.observe(c,n,0,0);
            c->DrawIndexed(n,0,0);
        };
        upload(bodyCB.Get(),-f.camera.position[0],-f.camera.position[1]);
        for(unsigned i=0;i<witnesses.size();++i) {
            shader=i%2?second.Get():f.vs.Get();
            c->VSSetShader(shader,nullptr,0);
            draw(skin.Get(),witnesses[i].Get(),16,faces.Get(),count);
        }
        shader=f.vs.Get();
        c->VSSetShader(shader,nullptr,0);
        // Keep the player last. A full stream of other draw bindings
        // must not consume the part of the constant pool reserved for it.
        // Draws use separate meshes, the current camera and a changing
        // palette on the skinned rows. They are not nameplate samples.
        for(UINT j=0;j<bystanders.size();++j) {
            upload(bodyCB.Get(),-f.camera.position[0],-f.camera.position[1],x+.01f*(j%37));
            draw(skin.Get(),bystanders[j].Get(),16,faces.Get(),count);
        }
        if(!props.empty()) {
            upload(partCB.Get(),-f.camera.position[0],-f.camera.position[1]);
            for(const auto& prop:props)
                draw(f.layout.Get(),prop.Get(),16,faces.Get(),count);
        }
        if(sword) {
            upload(partCB.Get(),x+.3f);
            draw(f.layout.Get(),sword.Get(),16,faces.Get(),count);
        }
        for(UINT j=0;j<torso.size();++j) {
            upload(bodyCB.Get(),x+float(j%3)*.035f,-float(j/3)*.025f);
            draw(skin.Get(),torso[j].Get(),16,faces.Get(),count);
        }
        for(UINT j=0;j<streams.size();++j) {
            const auto& row=streams[j];
            auto* part=row.part.Get();
            auto* triangles=row.triangles.Get();
            D3D11_MAPPED_SUBRESOURCE map{};
            expect(SUCCEEDED(c->Map(part,0,D3D11_MAP_WRITE_DISCARD,0,&map)),"Vertex stream");
            for(unsigned i=0;i<row.vertices;++i) {
                float v[step/sizeof(float)]={x+(i%2?.15f:-.15f)-.04f*j,i<2?.21f:0,2.8f};
                if(strips) {
                    v[0]=x-.15f-.04f*j+.30f*(i/2)/(row.vertices/2);
                    v[1]=(i%2?.21f:0)+.02f*j;
                }
                std::memcpy(static_cast<uint8_t*>(map.pData)+i*step,v,sizeof v);
            }
            c->Unmap(part,0);
            expect(SUCCEEDED(c->Map(triangles,0,D3D11_MAP_WRITE_DISCARD,0,&map)),"Index stream");
            std::memcpy(map.pData,row.indices.data(),row.indices.size()*sizeof(uint16_t));
            c->Unmap(triangles,0);
            upload(partCB.Get(),0);
            draw(f.layout.Get(),part,step,triangles,UINT(row.indices.size()));
        }
        c->IASetVertexBuffers(0,1,f.vertices.GetAddressOf(),&drawfixture::stride,&drawfixture::stride);
        c->IASetIndexBuffer(f.indices.Get(),DXGI_FORMAT_R16_UINT,2);
        c->VSSetConstantBuffers(0,1,f.constants.GetAddressOf());
    }
};

enum class Frame { World, Opening, MapBit, Covered, NoCamera, NoDepth, Loading, Closing, NoHeartbeat };
// Artificial post-extraction input, sent over the same two-device bridge as
// live UI. A green name above the character must survive repeated opening
// and closing of a separate, dimmed magenta confirmation in the lower half.
struct PlayerHud {
    ComPtr<ID3D11Texture2D> normal,dialog;
    unsigned published{};
    struct Counts {unsigned seen,labels,dialogs,unequal,missing,transitions,resumed,lost;bool open;};
    static inline Counts counts{};
    template<bool Interrupt>
    static void probe(fake::EyeSample l,fake::EyeSample r,unsigned pixels) noexcept {
        auto test=[&](const float* values) {
            unsigned word=0,panel=0;
            for(unsigned i=0;i<3*pixels;i+=3) {
                const float a=values[i],b=values[i+1],c=values[i+2];
                word+=(a<30 && b>230 && c<30);
                panel+=(a>230 && b<30 && c>230);
            }
            return (word>=2?1u:0u) | (panel>=4?2u:0u);
        };
        auto& s=counts;
        const auto left=test(l.rgb),right=test(r.rgb);
        // Ignore startup until the first labeled frame after calibration.
        if(!s.seen && !((left|right)&1u))return;
        ++s.seen;
        s.unequal+=left!=right;
        s.labels+=bool(left&right&1u);
        s.missing+=!(left&right&1u);
        if(!(left&right&1u) && (s.missing<=4 || s.seen%19==1)) {
            const auto& p=vr::test::hudProbe;
            std::printf("Missing name at pair %u, generation %llu, inspecting %d, overlay %d, display only %d. "
                        "Interval %llu ms, layout %llu, capture/decode/packet/previous ages %llu/%llu/%llu/%llu ms.\n",
                        s.seen,p.generation,int(p.inspecting),int(p.visible),int(p.displayOnly),p.gap,p.layout,
                        p.layoutAge,p.decodeAge,p.packetAge,p.previousAge);
        }
        const bool both=left&right&2u;
        s.dialogs+=both;
        s.transitions+=s.open!=both;s.open=both;
        // Intentionally stall only the fake headset. A faster game can
        // complete many layouts before the next pair, filling both slots.
        if constexpr(Interrupt) {
            if(s.seen>19 && s.seen%19==1) {
                ++s.resumed;
                s.lost+=!(left&right&1u);
            }
            if(s.seen%19==0) Sleep(260);
        }
    }
    explicit PlayerHud(ID3D11Device* gpu) {
        for(unsigned i=0;i<2;++i) {
            std::vector<unsigned> art(width*height,i?0x70000000u:0u);
            for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) {
                if(y>=59 && y<80 && x>=117 && x<203)art[y*width+x]=0xff00ff00;
                if(y>=202 && y<224 && x>=82 && x<238)art[y*width+x]=0xffaa6655;
                if(i && y>=140 && y<191 && x>=109 && x<211)art[y*width+x]=0xffff00ff;
            }
            D3D11_TEXTURE2D_DESC d{};
            d.Width=width;d.Height=height;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA data{art.data(),width*4u};
            check(gpu->CreateTexture2D(&d,&data,i?&dialog:&normal),"Player HUD test image");
        }
    }
    HudSource next(const good_render::Camera& camera,uint64_t generation) {
        auto f=std::make_shared<HudFrame>();
        f->time=f->decodedMs=GetTickCount64();f->sequence=++published;f->generation=generation;
        f->width=width;f->height=height;f->camera=camera;
        f->lens=Lens::perspective(camera.fov,camera.aspect);
        f->labels.push_back({117,59,203,80,5.4f});
        f->modal=(published/12)%2!=0;f->sparse=true;
        for(unsigned y=0;y<height;y+=4)for(unsigned x=0;x<width;x+=4)
            if(f->modal || (y>=56 && y<80 && x>=116 && x<203) || (y>=200 && y<224 && x>=80 && x<238))
                f->artwork.mark(x/4,y/4);
        return {f->modal?dialog.Get():normal.Get(),f};
    }
    void verify(bool interrupted) const {
        const auto& s=counts;
        std::printf("HUD stereo probes %u, label both %u, dialog both %u, transitions %u, disagreements %u, missing %u. Sent %u.\n",
                    s.seen,s.labels,s.dialogs,s.transitions,s.unequal,s.missing,published);
        if(interrupted) {
            std::printf("First pairs after 260 ms delay %u, labels absent %u.\n",s.resumed,s.lost);
            expect(s.resumed && !s.lost && 20*s.missing<=s.seen,"Name vanished on resuming the interface");
        } else {
            expect(!s.missing && s.seen>=40 && s.labels==s.seen,"Name flashed during strafing");
        }
        expect(s.dialogs && s.transitions>=4 && !s.unequal,
               "Moving player lost synchronized name or confirmation");
    }
};

enum class StrafeCase { Off, MatchingOpaque, Conflicting };
struct Host {
    drawfixture::Fixture scene;
    AddonAPI_t api{};
    lab::Control control;
    Session xr;
    Settings settings;
    ComPtr<IDXGISwapChain1> chain;
    ComPtr<ID3D11Query> frameEnd;
    ComPtr<ID3D11Texture2D> color;
    ComPtr<ID3D11RenderTargetView> back;
    ComPtr<ID3D11DepthStencilView> measuredDepth;
    ComPtr<ID3D11Texture2D> tile;
    ComPtr<ID3D11ShaderResourceView> tex;
    ComPtr<ID3D11PixelShader> material;
    ComPtr<ID3D11SamplerState> sampler;
    alignas(uint32_t) unsigned char data[5460]{};
    uint32_t serial{},map=50,shard=9,instance=2,process=GetCurrentProcessId(),ui=8;
    unsigned visits{},panelDraws=3;
    StrafeCase strafe=StrafeCase::Off;
    unsigned strafeStart{},poseFrames{},shifted{};
    bool customZoom{};
    uint64_t wheel{};
    void reach(float metres) {
        // The fixture camera is stationary, so translate the avatar
        // along its axis to give the measured orbit the requested length.
        std::memcpy(data+16,&metres,sizeof(metres));
    }
    void put(size_t at,uint32_t value) {std::memcpy(data+at,&value,4);}

    std::unique_ptr<TestActor> actor;
    std::unique_ptr<PlayerHud> playerHud;
    explicit Host(ID3D11Device* gpu,Outfit outfit={},bool latePrograms=false):scene(gpu) {
        const bool withActor=outfit.parts()!=0;
        ComPtr<IDXGIDevice> dev;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        check(gpu->QueryInterface(IID_PPV_ARGS(&dev)),"source DXGI");
        check(dev->GetAdapter(&adapter),"source adapter");
        check(adapter->GetParent(IID_PPV_ARGS(&factory)),"source factory");
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width=width;desc.Height=height;
        desc.Format=(ledger::observer || withActor) ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.BufferCount=2;desc.SampleDesc.Count=1;
        desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        check(factory->CreateSwapChainForComposition(gpu,&desc,nullptr,&chain),"offscreen swapchain");
        check(chain->GetBuffer(0,IID_PPV_ARGS(&color)),"swapchain buffer");
        check(gpu->CreateRenderTargetView(color.Get(),nullptr,&back),"color view");
        if(gpu->GetCreationFlags()&D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS) {
            D3D11_QUERY_DESC event{D3D11_QUERY_EVENT,0};
            check(gpu->CreateQuery(&event,&frameEnd),"Software host pacing");
        }
        auto* c=scene.ctx.Get();
        for(unsigned i=0;i<2;++i) c->DrawIndexed(fixtureCount,3+i*fixtureCount,1);
        c->OMSetRenderTargets(1,back.GetAddressOf(),nullptr);
        // The calibration fixture draws linear depth. Add a textured colour
        // pass over those same panels so both eyes can replay the material.
        auto program=drawfixture::compile(
            "Texture2D<float4> tex:register(t0); SamplerState samp:register(s0);"
            "float4 main(float4 p:SV_Position):SV_Target{return tex.Sample(samp,p.xy/64);}","ps_5_0");
        check(gpu->CreatePixelShader(program->GetBufferPointer(),program->GetBufferSize(),nullptr,&material),"pixel shader");
        drawsurvey::graphics().batch.pixel(material.Get(),program->GetBufferPointer(),program->GetBufferSize());
        if(auto* log=ledger::observer) {
            log->program(scene.vs.Get(),scene.code->GetBufferPointer(),scene.code->GetBufferSize());
            log->program(material.Get(),program->GetBufferPointer(),program->GetBufferSize());
        }
        if(ledger::observer || withActor) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=width;d.Height=height;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_D32_FLOAT;d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
            ComPtr<ID3D11Texture2D> z;
            check(gpu->CreateTexture2D(&d,nullptr,&z),"measured world Z");
            check(gpu->CreateDepthStencilView(z.Get(),nullptr,&measuredDepth),"measured world DSV");
            c->OMSetRenderTargets(1,back.GetAddressOf(),measuredDepth.Get());
        }
        D3D11_TEXTURE2D_DESC t{};
        t.Width=t.Height=t.ArraySize=t.MipLevels=t.SampleDesc.Count=1;
        t.BindFlags=D3D11_BIND_SHADER_RESOURCE;t.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        const UINT texel=0xff439adbu;
        const D3D11_SUBRESOURCE_DATA initial{&texel,4,0};
        check(gpu->CreateTexture2D(&t,&initial,&tile),"material texture");
        check(gpu->CreateShaderResourceView(tile.Get(),nullptr,&tex),"material resource");
        D3D11_SAMPLER_DESC sd{};
        sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
        sd.MaxAnisotropy=1;sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
        check(gpu->CreateSamplerState(&sd,&sampler),"material sampler");
        c->PSSetShader(material.Get(),nullptr,0);
        c->PSSetSamplers(0,1,sampler.GetAddressOf());
        c->PSSetShaderResources(0,1,tex.GetAddressOf());
        scene.camera.position[1]=1.9f;
        // Global projections are ambiguous near the map origin.
        if(withActor) scene.camera.position[0]=18.f;
        const float avatar[]{scene.camera.position[0],0,2.8f};
        std::memcpy(data+8,avatar,sizeof avatar);
        put(1104,48);
        api.SwapChain=static_cast<IDXGISwapChain*>(chain.Get());
        api.DataLink_Get=links;
        api.Log=logLine;
        // Supply the registered synthetic VS and input layout directly.
        // The render-thread callbacks below replace the Nexus hook service.
        control.initialized=true;
        drawsurvey::watching=gpu;
        drawsurvey::installed=true;
        if(latePrograms) {
            // Replay the real late-map creation path. No installed hooks.
            // The new map's first world program is created *after* the
            // old survey would have stopped accepting vertex shaders.
            drawsurvey::originalCreate=[](ID3D11Device* dev,const void* code,SIZE_T length,
                                           ID3D11ClassLinkage* link,ID3D11VertexShader** shader) {
                return dev->CreateVertexShader(code,length,link,shader);
            };
            auto earlier=drawfixture::compile("cbuffer V : register(b0) { row_major float4x4 projection; };"
                "float4 main(float3 p : POSITION) : SV_Position { return mul(float4(p*2,1),projection); }","vs_5_0");
            for(unsigned i=0;i<4201;++i) {
                ComPtr<ID3D11VertexShader> shared;
                check(drawsurvey::create(gpu,earlier->GetBufferPointer(),earlier->GetBufferSize(),nullptr,&shared),
                      "Previous map's shader");
            }
            auto& batch=drawsurvey::graphics().batch;
            const auto early=batch.directoryUsage();
            expect(drawsurvey::inspected==4201 && early.vertex==1 && !early.refused,
                   "Repeated shader creation used up the registry");
            ComPtr<ID3D11VertexShader> vs;
            check(drawsurvey::create(gpu,scene.code->GetBufferPointer(),scene.code->GetBufferSize(),
                                     nullptr,&vs),"Late map shader");
            drawsurvey::originalCreate=nullptr;
            scene.vs=std::move(vs);
            c->VSSetShader(scene.vs.Get(),nullptr,0);
            batch.layout(scene.layout.Get(),&drawfixture::element,1);
            const auto usage=batch.directoryUsage();
            expect(usage.vertex==early.vertex+1 && usage.layout && usage.pixel && !usage.refused,
                   "Late map lost its shaders or layouts");
        } else scene.registerInputs(drawsurvey::graphics().batch);
        if(withActor) actor=std::make_unique<TestActor>(scene,outfit);
        lab::wheelOrbit=OrbitSample{};
        settings.immersive=settings.lockHeading=settings.desk=true;
        settings.stereo=true;
        // Any scenario can run with the world on its own thread.
        settings.headThread=headThread;
        settings.smoothEdges=edges;
        if(settings.headThread)fake::refreshEvery(12);
        settings.renderScale=withActor?.60f:.50f;
        settings.hud=settings.cursor=false;
        const auto id=adapterId(gpu);
        fake::reset(id);
        // Neither world path has a compositor. Retire every submitted pair,
        // even while play() holds the pose token still. Otherwise FakeXR can
        // reuse a checksum indefinitely as WARP queues work ahead of the next
        // pose. Actor tests own their own probes and pacing.
        if(!withActor) observeWorld();
        geometry();
        xr.start(id,settings);
        const auto start=GetTickCount64();
        while(!xr.capturing()) {
            expect(xr.active() && GetTickCount64()-start<5000,"No simulated headset");
            Sleep(2);
        }
    }
    ~Host() {
        xr.requestStop();xr.join();
        fake::observeProjection(nullptr);
        drawsurvey::stop();
        drawsurvey::graphics().batch.join();
        takeBatch();
        drawsurvey::graphics().batch.releaseExports();
    }
    void observeWorld() {
        fake::observeProjection([](fake::EyeSample,fake::EyeSample,unsigned) noexcept {});
    }
    float mapOpen=1;
    void geometry() {control.selectGeometry();xr.selectGeometry(control.wantsGeometry());}
    void depth() {control.selectDepth();xr.selectGeometry(control.wantsGeometry());}
    void post(Frame frame) {
        const bool mapUI=frame==Frame::Opening || frame==Frame::Closing || frame==Frame::MapBit;
        linkData.IsGameplay=frame!=Frame::Loading && frame!=Frame::NoHeartbeat;
        put(4,++serial);put(1136,map);put(1144,shard);put(1148,instance);
        put(1156,mapUI?(ui|1u):ui);put(1188,process);
        if(strafe!=StrafeCase::Off) {
            // The avatar and camera travel together. Keep the changing
            // clothing stream independent of this lateral movement.
            const float x=18.f+1.1f*std::sin(.065f*(serial-strafeStart));
            scene.camera.position[0]=x;
            std::memcpy(data+8,&x,sizeof x);
        }
        auto* ctx=scene.ctx.Get();
        const float rgb[]{mapUI||frame==Frame::Covered ? .7f : .08f,frame==Frame::Loading ? .9f : .2f,
                          map%2 ? .85f : .35f,1.f};
        ctx->ClearRenderTargetView(back.Get(),rgb);
        if(measuredDepth) ctx->ClearDepthStencilView(measuredDepth.Get(),D3D11_CLEAR_DEPTH,1,0);
        const bool sceneVisible=frame==Frame::World || frame==Frame::NoHeartbeat;
        if(sceneVisible) for(unsigned i=0;i<2;++i) ctx->DrawIndexed(fixtureCount,3+i*fixtureCount,1);
        if(frame!=Frame::Covered && frame!=Frame::Loading) {
            auto m=scene.moment;
            auto finish=scene.camera;
            good_render::Map overlay{};
            overlay.transition=frame==Frame::Opening ? good_render::MAP_OPENING : good_render::MAP_CLOSING;
            if(mapUI && frame!=Frame::MapBit) m.map=&overlay;
            if(frame==Frame::NoCamera) m.camera=nullptr;
            if(frame==Frame::NoDepth) m.linear_depth=nullptr;
            m.mumble_link=reinterpret_cast<const Mumble::Data*>(data);
            if(actor && sceneVisible) {
                // The game continues drawing while a scene is being read or prepared.
                // Only a newly opened depth pass owns the complete-scene capture.
                const bool between=drawsurvey::phase==drawsurvey::Phase::Off;
                if(!between) drawsurvey::graphics().batch.animation().poll(ctx);
                if(between && control.waiting) ++actor->overlap;
                actor->draw(scene,!between,visible.enabled ? visible.motion(serial) : .18f*std::sin(.054f*serial));
                // On two of three pose-only posts the final camera report
                // moves up 8 cm after the torso was drawn. The control
                // supplies the displaced report at BOTH callbacks. Only
                // the positive case has a camera matching the draw data.
                if(between && strafe!=StrafeCase::Off && ++poseFrames%3) {
                    ++shifted;
                    finish.position[1]+=.08f;
                    if(strafe==StrafeCase::Conflicting) m.camera=&finish;
                }
                control.observe(m);
                m.moment=good_render::MOMENT_AFTER_DECALS;
                control.observe(m);
            } else if(sceneVisible && control.waiting && drawsurvey::arming.load()==ctx) {
                drawsurvey::Drawing withinQuery;
                expect(control.acceptsWorld(m),"Nested opaque calibration callback was dropped");
                control.observe(m);
                m.moment=good_render::MOMENT_AFTER_DECALS;
                expect(control.acceptsWorld(m),"Nested decal boundary was dropped");
                control.observe(m);
                m.moment=good_render::MOMENT_WORLD_FINISHED;
                expect(!control.acceptsWorld(m),"Nested query can retire the active draw");
            } else control.observe(m);
            if(sceneVisible && !control.mapPaused && (control.waiting || ledger::observer)) {
                if(control.waiting) ++drawsurvey::markers;
                // Model the linear-depth marker that Nexus supplies before
                // the game colour pass, even on the non-capture intervals.
                if(ledger::observer && control.waiting && drawsurvey::phase==drawsurvey::Phase::WaitingForDepth)
                    drawsurvey::phase=drawsurvey::Phase::Color;
                for(unsigned i=0;i<panelDraws;++i) {
                    drawsurvey::Command measurement(ctx,fixtureCount,true,false);
                    if(ledger::observer) {
                        const UINT first=3+(i%2)*fixtureCount;
                        if(!drawsurvey::inspect(ctx,fixtureCount,first,1))
                            drawsurvey::surfaceCopy(ctx,fixtureCount,[](auto*){},fixtureCount,first,1);
                    } else if(control.waiting) {
                        drawsurvey::graphics().batch.sample(ctx,scene.vs.Get(),fixtureCount,3+(i%2)*fixtureCount,1);
                    if(actor) {
                        ctx->VSSetShader(actor->second.Get(),nullptr,0);
                        drawsurvey::graphics().batch.sample(ctx,actor->second.Get(),fixtureCount,3+(i%2)*fixtureCount,1);
                        ctx->VSSetShader(scene.vs.Get(),nullptr,0);
                    }
                        ++drawsurvey::eligible;
                    }
                    measurement.finish();
                }
                if(ledger::observer) {
                    m.moment=good_render::MOMENT_SURFACE_END;
                    control.observe(m);
                }
            }
            m.moment=good_render::MOMENT_WORLD_FINISHED;
            if(strafe!=StrafeCase::Off) m.camera=&finish;
            control.observe(m);
            xr.bridge.onWorld(m);
        }
        const auto display=xr.status();
        if(display.error) throw std::runtime_error(display.message);
        if(settings.headThread && display.head.failed)
            throw std::runtime_error(display.head.reason ? *display.head.reason : "The world worker stopped");
        const bool pending=control.pendingStart;
        control.tick(&api,xr.capturing(),settings.immersive && display.worldReady,xr.takeRendererChange());
        control.updateZoom(customZoom,display.projected,std::exchange(wheel,0ull));
        if(pending && control.walking()) ++visits;
        xr.selectGeometry(control.wantsGeometry());
        if(control.withholdWorld(linkData.IsGameplay)) {
            xr.bridge.discardWorld();
            xr.bridge.suspendDesk();
        }
        if(control.pendingStart) xr.bridge.recenterDesk();
        ViewMotion motion{};
        motion.panelOpen=mapOpen;
        if(settings.isTrueDepth() && control.currentPair() && display.projected)
            motion.trueDepth=motion.nativePair=true;
        if(playerHud && control.currentPair() && display.projected) {
            motion.nativePair=true;
            motion.hud=playerHud->next(scene.camera,xr.bridge.generation());
        }
        xr.bridge.publish(color.Get(),-1,-1,control.walking()?DeskDrag::Relative:DeskDrag::Disabled,
                          false,{},motion,control.gamePanel(linkData.IsGameplay));
        if(!control.withholdWorld(linkData.IsGameplay)) control.afterBridge();
        if(ledger::observer)
            ledger::observer->post(control.walking() && !control.mapPaused && !control.parked && !control.changes);
        // A nested call or a second overlay must not get another turn
        // at the same event. Advance the driver exactly as a host would.
        if(control.walking() && !control.mapPaused) {
            if(drawsurvey::graphics().batch.afterBridge(ctx)) {
                std::fprintf(stderr,"Bridge pickup still pending. Scene %u, post %u, phase %d, opaque %d, waiting %d, change %u, withheld %d\n",
                    control.captures,serial,int(drawsurvey::phase),int(drawsurvey::afterOpaque),int(control.waiting),
                    control.changes.load(),int(control.withholdWorld(linkData.IsGameplay)));
                throw std::runtime_error("One scene scheduled twice at the bridge");
            }
            if(drawsurvey::phase==drawsurvey::Phase::Off && !drawsurvey::afterOpaque) {
                drawsurvey::Drawing scope;
                drawsurvey::graphics().batch.nextDraw(ctx);
                expect(!drawsurvey::graphics().batch.nextDraw(ctx),"Repeated draw checked the GPU twice");
            }
        }
        // This offscreen swapchain has no Present to limit queue depth.
        // A single-core WARP run can otherwise queue dozens of simulated
        // posts ahead of the source device, manufacturing an old scene
        // before we can inject the missing heartbeat. Pace only this fake
        // producer. The add-on and independent XR worker never wait here.
        if(frameEnd) ctx->End(frameEnd.Get());
        ctx->Flush();
        if(frameEnd) {
            const auto began=GetTickCount64();
            unsigned polls=0;
            for(;;) {
                // The offscreen host has no Present to drive outstanding
                // commands. Allow GetData to submit work while this test
                // waits. The add-on itself never loops on the query.
                BOOL complete=FALSE;
                const auto status=ctx->GetData(frameEnd.Get(),&complete,sizeof complete,0);
                ++polls;
                if(status==S_OK && complete) {
                    const auto elapsed=GetTickCount64()-began;
                    if(elapsed>=2000)
                        std::fprintf(stderr,"Slow WARP source completion, post %u map %u, %u polls over %llu ms.\n",
                                     serial,map,polls,elapsed);
                    break;
                }
                if(FAILED(status) || GetTickCount64()-began>=2000) {
                    std::fflush(stdout);
                    std::fprintf(stderr,"WARP source post %u map %u, %u polls over %llu ms, hr %08lX, done %d.\n",
                        serial,map,polls,GetTickCount64()-began,static_cast<unsigned long>(status),int(complete));
                    throw std::runtime_error("Stalled WARP source");
                }
                postInterval();
            }
        }
        expect(xr.active() && fake::valid(),"Runtime rejected a submitted layer");
    }
    template<class Check> void until(Frame frame,Check done,const char* desc,bool selected=true) {
        const auto start=GetTickCount64();
        do {
            post(frame);
            if(control.wantsGeometry()!=selected || GetTickCount64()-start>20000) {
                const auto state=xr.status();
                const auto last=lab::surfaceReport.load();
                std::fflush(stdout);
                std::fprintf(stderr,"post %u, selected %d, pending %d, paused %d, closed %d: %s / %s\n",
                    serial,control.wantsGeometry(),control.pendingStart,control.mapPaused,control.closed,
                    control.reason?control.reason:"",state.message.c_str());
                std::fprintf(stderr,"Elapsed %llu ms, map %u, visit %u, capture %u, eye %ux%u, projected %d, "
                    "pairs %llu, shown %u, through %u, avatar %d, age %u/%u ms, last surface %u (%llu ms ago)\n",
                    GetTickCount64()-start,map,visits,control.captures,state.width,state.height,int(state.projected),
                    state.projectionPairs,lab::shown.load(),lab::mapThrough.load(),int(lab::avatarActive.load()),
                    lab::ageMs.load(),lab::staleAfterMs.load(),last.id,last.adoptedAt?GetTickCount64()-last.adoptedAt:0);
                control.trace(&api,"timed out");
                throw std::runtime_error(desc);
            }
            if(done()) return;
            postInterval();
        } while(true);
    }
    fake::Frame picture(Frame frame,fake::Layer layer,fake::Head pose={},bool selected=true) {
        const int token=fake::setHead(pose);
        fake::Frame result;
        until(frame,[&]{
            result=fake::lastFrame();
            // A projection can also carry the map or a loading picture.
            return result.token==token && result.layer==layer &&
                   (layer!=fake::Layer::Projection || (xr.status().projected && !xr.status().stage));
        },"Requested image missing",selected);
        return result;
    }
    // Live world pairs only, never the map or a loading picture.
    uint64_t worlds() {return xr.status().projectionPairs;}
    // The current headset image at a pose, without another game frame.
    fake::Frame look(fake::Head pose={}) {
        const int token=fake::setHead(pose);
        const auto start=GetTickCount64();
        fake::Frame result;
        do {
            expect(GetTickCount64()-start<5500 && fake::valid(),"The headset stopped with the game");
            Sleep(4);
            result=fake::lastFrame();
        } while(result.token!=token);
        return result;
    }
    fake::Frame covered(Frame frame,fake::Head pose={}) {
        const int token=fake::setHead(pose);
        fake::Frame result;
        until(frame,[&]{
            result=fake::lastFrame();
            return result.token==token && result.layer==fake::Layer::Projection && xr.status().stage;
        },"No head-tracked map or loading picture");
        return result;
    }
    uint64_t flat(Frame frame) {
        const auto previous=xr.bridge.copied.load();
        until(frame,[&]{return xr.bridge.copied>=previous+2 && !xr.status().projected && !lab::shown &&
                              xr.status().stage && fake::lastFrame().layer==fake::Layer::Projection;},
              "Did not enter the map or loading screen");
        const auto world=worlds();
        const int mono=fake::monoFrames(),stereo=fake::stereoFrames();
        // Let the pane finish fading, then require a stable picture that
        // still follows the head in both eyes. The fade follows a clock with
        // ticks of up to 16 ms, so two pictures of one tick are equal in the
        // middle of it. Compare across several ticks.
        auto a=covered(frame);
        const auto begun=GetTickCount64();
        auto changed=begun;
        for(int i=0;i<40 || GetTickCount64()-begun<4*VrStage::fadeMs;++i) {
            const auto asked=GetTickCount64();
            const auto next=covered(frame);
            const bool same=next.left==a.left && next.right==a.right;
            a=next;
            if(!same) changed=GetTickCount64();
            else if(asked-changed>=VrStage::fadeMs/4) break;
        }
        const auto b=covered(frame,{.31f,-.18f,.12f});
        expect(a.left && a.left!=b.left && a.left!=a.right && !control.canSteer(true),
               "Map lost head tracking or kept steering");
        expect(worlds()==world && fake::monoFrames()==mono && fake::stereoFrames()==stereo,
               "A world projection or a flat screen slipped through the map");
        // With the head thread the scene behind the map is first moved to
        // a new pose, then drawn there.
        for(int i=0;settings.headThread && i<12;++i)covered(frame);
        return covered(frame).left;
    }
    void play(unsigned minimum=1) {
        until(Frame::World,[&]{
            return control.currentPair() && lab::shown>=minimum && lab::avatarActive && xr.status().projected;
        },"No fresh native pair");
        // The next requested pose can be served by a delayed scene. It
        // is correct to keep projecting that scene with steering disabled.
        // Require a fresh, steerable pair at the new pose, not a readiness
        // check from before the pose request and a different frame after.
        const int token=fake::setHead({});
        fake::Frame scenePair{};
        until(Frame::World,[&]{
            scenePair=fake::lastFrame();
            return scenePair.token==token && scenePair.layer==fake::Layer::Projection &&
                   lab::shown>=minimum && control.canSteer(true) && xr.status().projected;
        },"No new pose with a fresh native pair");
        const bool walking=control.walking(),steerable=control.canSteer(true);
        const unsigned shown=lab::shown.load(),through=lab::mapThrough.load(),failed=lab::failed.load();
        if(!walking || !steerable || shown<=through || !scenePair.left || !scenePair.right ||
           scenePair.left==scenePair.right || failed) {
            control.trace(&api,"pair check");
            std::fflush(stdout);
            std::fprintf(stderr,"map %u visit %u post %u minimum %u, walking %d steerable %d, "
                "shown %u through %u failed %u, anchor %d age %u limit %u, left %llx right %llx\n",
                map,visits,serial,minimum,walking,steerable,shown,through,failed,
                int(lab::avatarActive.load()),lab::ageMs.load(),lab::staleAfterMs.load(),
                scenePair.left,scenePair.right);
            throw std::runtime_error("Missing native stereo pair or character anchor");
        }
    }
};
// Change the real DXGI buffers under an active stereo session. The game
// changes its projection, colour target and linear depth at the same time.
// Do not change any renderer state on the add-on's behalf.
void resizeSource(Host& h,UINT w,UINT rows) {
    auto& s=h.scene;
    auto* c=s.ctx.Get();
    c->OMSetRenderTargets(0,nullptr,nullptr);
    h.back.Reset();h.color.Reset();
    check(h.chain->ResizeBuffers(0,w,rows,DXGI_FORMAT_UNKNOWN,0),"Resize world swap chain");
    check(h.chain->GetBuffer(0,IID_PPV_ARGS(&h.color)),"Replacement back buffer");
    check(s.device->CreateRenderTargetView(h.color.Get(),nullptr,&h.back),"Replacement colour view");

    D3D11_TEXTURE2D_DESC desc{};
    h.color->GetDesc(&desc);
    expect(desc.Width==w && desc.Height==rows,"Incorrect source dimensions");
    desc.Format=DXGI_FORMAT_R32_FLOAT;
    desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    desc.MiscFlags=0;
    ComPtr<ID3D11Texture2D> depth;
    check(s.device->CreateTexture2D(&desc,nullptr,&depth),"Replacement linear depth");
    check(s.device->CreateShaderResourceView(depth.Get(),nullptr,s.depth.ReleaseAndGetAddressOf()),"Depth sampler");
    check(s.device->CreateRenderTargetView(depth.Get(),nullptr,s.target.ReleaseAndGetAddressOf()),"Depth target");
    s.moment.width=w;s.moment.height=rows;
    s.moment.linear_depth=s.depth.Get();
    s.camera.aspect=float(w)/rows;
    DirectX::XMFLOAT4X4 projection;
    DirectX::XMStoreFloat4x4(&projection,DirectX::XMMatrixPerspectiveFovLH(s.camera.fov,s.camera.aspect,.1f,drawfixture::farZ));
    c->UpdateSubresource(s.constants.Get(),0,nullptr,&projection,0,0);
    const D3D11_VIEWPORT viewport{0,0,float(w),float(rows),0,1};
    c->RSSetViewports(1,&viewport);
    const float farDepth[]{1,1,1,1};
    c->ClearRenderTargetView(s.target.Get(),farDepth);
    c->OMSetRenderTargets(1,s.target.GetAddressOf(),nullptr);
    // This fixture has one row of panels at 2 m and one at 3 m.
    // Split the test depth at the middle of this image in pixels.
    const auto source="float main(float4 p:SV_Position):SV_Target{return p.y < "+
                       std::to_string(rows/2)+" ? .02 : .03;}";
    const auto program=drawfixture::compile(source.c_str(),"ps_5_0");
    check(s.device->CreatePixelShader(program->GetBufferPointer(),program->GetBufferSize(),nullptr,
          s.ps.ReleaseAndGetAddressOf()),"Depth bands at arbitrary resolution");
    c->PSSetShader(s.ps.Get(),nullptr,0);
    for(unsigned i=0;i<2;++i)c->DrawIndexed(fixtureCount,3+i*fixtureCount,1);
    c->OMSetRenderTargets(1,h.back.GetAddressOf(),nullptr);
    c->PSSetShader(h.material.Get(),nullptr,0);
}

void exerciseSourceLayout(ID3D11Device* gpu,bool warp) {
    Host h(gpu);
    auto& c=h.control;
    h.play(4);
    const auto visits=h.visits;
    // Include a height-only change. WARP uses small equivalents to
    // keep the portable Windows check fast without a graphics card.
    struct Step {UINT w,rows;bool map;};
    const std::array<Step,5> desktop{{{1920,1080,false},{1082,1080,true},{2162,2160,false},
                                      {3840,2160,false},{3840,1600,false}}};
    const std::array<Step,5> software{{{426,240,false},{242,240,true},{218,216,false},
                                       {384,216,false},{384,160,false}}};
    const auto& steps=warp?software:desktop;
    const auto eyes=h.xr.status();
    for(auto [w,rows,map]:steps) {
        const auto before=h.visits;
        if(map) {
            h.post(Frame::MapBit);
            expect(c.mapPaused,"Did not reach map before a source change");
        }
        resizeSource(h,w,rows);
        const auto prior=h.worlds();
        h.post(Frame::World);
        expect(c.wantsGeometry(),"Resizing changed the selected mode");
        expect(!drawsurvey::arming.load() || (drawsurvey::width==w && drawsurvey::height==rows),
               "Stale depth dimensions survived a viewport change");
        h.play(4);
        const auto after=h.xr.status();
        expect(c.currentPair() && drawsurvey::width==w && drawsurvey::height==rows &&
               h.visits==before+1 && h.worlds()>prior,"Did not resume on the new world size");
        expect(after.width==eyes.width && after.height==eyes.height,"Source resize changed XR eye size");
        std::printf("New source %ux%u, eyes %ux%u, visit %u.\n",w,rows,after.width,after.height,h.visits);
    }
    const auto previous=lab::shown.load();
    h.play(previous+3);
    expect(h.visits==visits+std::size(steps),"A stable viewport restarted capture");
    std::puts("PASS: viewport change in a live world and under a map, stable source after resume.");
}
// Short, deterministic version of a session with an animated event
// camera, lost gameplay, respawn, mode changes and an instance change.
// No actual inputs or external game. The source is the small panel scene.
void exerciseTrueDepth(ID3D11Device* gpu) {
    Host h(gpu);
    h.play(4);
    const auto visit=h.visits;
    auto choose=[&](Mode mode) {
        h.settings.selectMode(mode);
        h.xr.configure(h.settings);
    };
    const auto seeCenter=[&](unsigned count) {
        const auto base=h.xr.status();
        h.until(Frame::World,[&]{
            return h.xr.status().centerSources>=base.centerSources+count;
        },"No fresh True Depth center through the display session");
        const auto state=h.xr.status();
        expect(state.centerPairs+state.centerNoSource+state.centerSeat+state.centerPlacement+
               state.centerBinding==state.trueDepthViews && state.turnRescues<=state.centerPairs &&
               state.turnLimits<=state.centerPairs && !state.centerBinding,"Unaccounted center gap");
        expect(state.centerSources<=state.centerPairs && state.centerPairs<=state.trueDepthViews &&
               state.trueDepthViews<=state.worldViews && state.centerPairs>base.centerPairs &&
               state.projected && h.control.currentPair(),"Center counts not tied to paired projection");
        std::printf("Live center %llu/%llu, distinct %llu, surrounds %llu.\n",state.centerPairs-base.centerPairs,
                    state.trueDepthViews-base.trueDepthViews,state.centerSources-base.centerSources,state.scenes-base.scenes);
    };
    expect(!h.xr.status().centerPairs,"True VR unexpectedly used the live game image");
    choose(Mode::TrueDepth);seeCenter(6);
    fake::setHead({.2f,.12f,0});seeCenter(3);
    choose(Mode::TrueDepthFixed);seeCenter(5);
    fake::setHead({-.21f,.08f,0});seeCenter(3);
    expect(!h.settings.cameraOrigin && h.visits==visit,"Unchecking Orbit restarted or retained orbit camera");
    choose(Mode::TrueDepth);seeCenter(3);
    expect(h.settings.cameraOrigin==2 && h.visits==visit,"Orbit change left True Depth");
    choose(Mode::Orbit);
    const auto ordinary=h.xr.status().worldViews;
    h.until(Frame::World,[&] {return h.xr.status().worldViews>=ordinary+3;},"Could not return to ordinary Orbit");
    const auto control=h.xr.status();
    h.until(Frame::World,[&] {return h.xr.status().worldViews>=control.worldViews+4;},"Ordinary projection stalled");
    expect(h.xr.status().centerPairs==control.centerPairs && h.visits==visit,"Center leaked into Orbit or reset capture");
    choose(Mode::TrueDepth);seeCenter(3);
    h.post(Frame::NoCamera);h.post(Frame::Loading);
    const auto missing=h.xr.status().centerPairs;
    for(int i=0;i<8;++i)h.post(Frame::Loading);
    expect(h.xr.status().centerPairs<=missing+1,"Stale center leaked over travel");
    ++h.map;h.play(2);seeCenter(4);
    choose(Mode::Depth);h.depth();
    h.until(Frame::World,[&]{return h.control.parked && h.xr.status().projected;},"Could not park True Depth",false);
    choose(Mode::TrueDepth);h.geometry();h.play(2);seeCenter(4);
    std::puts("PASS: True Depth, Orbit, travel, new map, theater and resume.");
}

void exerciseRecovery(ID3D11Device* gpu) {
    const bool character=headThread && lab::sceneSlots.load();
    Host h(gpu,character ? Outfit{3,2} : Outfit{},true);
    auto& c=h.control;
    h.play(8);
    const float ordinary=h.scene.camera.fov;
    const auto first=h.visits;
    const auto cut=[&](float lens) {
        // Deliberately start with just one capture. Otherwise the new
        // lens might first be observed by a replacement already in flight.
        const bool overlap=lab::sceneSlots.exchange(false);
        if(overlap) {
            const auto before=c.captures;
            h.until(Frame::World,[&] {
                return c.captures>=before+3 && drawsurvey::graphics().batch.slots()==1;
            },"Could not drain the old camera");
        }
        const unsigned begin=c.captures;
        const auto visit=h.visits;
        bool both=false;
        h.scene.camera.fov=lens;
        vr::test::beforeFitMs=overlap?140:0;
        lab::sceneSlots=overlap;
        h.until(Frame::World,[&] {
            both|=drawsurvey::graphics().batch.inFlight()==2;
            expect(c.captures<=begin+8,"Newer scenes kept bypassing a failed camera fit");
            return c.pendingStart;
        },"No recovery after a live camera takeover");
        vr::test::beforeFitMs=0;
        expect(!overlap || both,"Did not exercise simultaneous camera failures");
        expect(c.closed && !c.canSteer(true) && !lab::basicGeometry && !lab::failed,
               "An incompatible camera entered steering or disabled materials");
        h.play(6);
        expect(h.visits==visit+1 && c.currentPair() && !c.pendingStart && !lab::basicGeometry,
               "Stable lens did not recover once at full quality");
    };
    cut(.87f*ordinary);
    cut(ordinary);
    std::puts("PASS: event camera and ordinary lens each recovered once.");
    h.depth();
    h.until(Frame::World,[&]{return c.parked && !c.canSteer(true);},"Depth Mode retained steering",false);
    h.settings.cameraOrigin=2;h.xr.configure(h.settings);
    h.geometry();h.play(5);
    expect(h.visits==first+2,"Switching to Orbit caused another calibration");
    // The game suspends the camera, sometimes without a map ID change.
    h.post(Frame::NoCamera);
    expect(!c.canSteer(true),"Camera takeover left steering enabled");
    h.post(Frame::NoDepth);
    h.post(Frame::Loading);
    const auto settings=[&](bool alternative) {
        // Include the producer switches set by Addon::configure. Passing
        // Settings to the headset alone does not exercise these paths.
        h.settings.smoothMotion=!alternative;
        lab::smoothCharacters=h.settings.smoothMotion;
        lab::keepScenery=alternative;
        h.control.pace=scenery::SceneryCadence::rate(alternative?2:0);
        lab::lightingRate=scenery::lightingRate(alternative?2:0);
        captureOverlays=!alternative;
        streamTransferEnabled=blockTransferEnabled=!alternative;
        h.xr.configure(h.settings);
    };
    h.settings.cameraOrigin=0;settings(true);
    h.play(6);
    expect(!c.mapPaused && c.walking(),"Stuck after camera and gameplay came back");
    h.depth();
    h.post(Frame::Loading);
    h.map=53;++h.instance;
    h.post(Frame::World);
    expect(!c.wantsGeometry() && !c.parked,"Parked geometry leaked into a second world");
    h.geometry();h.play(6);
    expect(c.worldId.map==53 && !lab::basicGeometry && !c.parked,"Arrival retained an old world");
    settings(false);
    lab::sceneSlots=!lab::sceneSlots.load();
    h.play(lab::shown.load()+5);
    expect(!c.pendingStart && c.currentPair() && c.canSteer(true),"Switching capture and pose timing broke steering");
    if(character) {
        const auto poses=h.actor->calibrated;
        vr::test::sceneDelayMs=68;
        for(unsigned i=0;i<4;++i) {
            lab::smoothCharacters=h.settings.smoothMotion=(i%2)!=0;
            h.xr.configure(h.settings);
            h.play(lab::shown.load()+4);
        }
        vr::test::sceneDelayMs=0;
        expect(h.actor->calibrated>poses,"No animated actor in the smoothing switch test");
        std::puts("PASS: smoothing switched during delivery of multi-part character poses.");
    }
    std::puts("PASS: depth, orbit, lost camera, loading, fixed, parked travel, live timing changes.");

    // No death flag in the camera feed. Exercise what a death, waypoint
    // and remount can actually present, including a jump on the same map.
    for(unsigned cycle=0;cycle<2;++cycle) {
        h.data[1108+84]=8;
        h.play(lab::shown.load()+3);
        expect(c.worldId.mount==8,"Missed a mount change");
        h.data[1108+84]=0;
        h.post(Frame::NoCamera);
        h.post(Frame::Loading);
        expect(!c.canSteer(true),"Camera gap allowed an old-world drag");
        const float x=34.f+140.f*cycle;
        std::memcpy(h.data+8,&x,sizeof(x));
        h.scene.camera.position[0]=x;
        h.play(4);
        expect(c.worldId.mount==0 && !c.mapPaused && c.worldId.map==53,"Same-map arrival did not recover");
        if(!cycle) h.depth();
        h.xr.requestStop();h.xr.join();
        c.pendingStart=false;
        c.tick(&h.api,false,false);
        h.xr.bridge.reset();
        expect(!c.wantsGeometry() && !c.canSteer(true),"A stopped session left a live view");
        // Keep the device and the original shader and layout objects. The
        // operator may change the head worker and timing between launches.
        h.settings.headThread=!h.settings.headThread;
        fake::reset(adapterId(gpu));
        if(h.settings.headThread) fake::refreshEvery(12);
        h.observeWorld();
        settings(cycle==0);
        lab::sceneSlots=cycle!=0;
        h.geometry();
        h.xr.start(adapterId(gpu),h.settings);
        const auto start=GetTickCount64();
        while(!h.xr.capturing()) {
            expect(h.xr.active() && GetTickCount64()-start<5000,"VR did not restart");
            Sleep(2);
        }
        h.play(5);
        expect(c.worldId.map==53 && !c.parked && !lab::failed && !lab::basicGeometry &&
               h.xr.status().head.active==h.settings.headThread,"Restart reused the last VR mode or an old failure");
    }
    std::puts("PASS: two same-map respawns, mounts, VR restarts, head worker changes on the original device.");
}
void travelSoak(ID3D11Device* gpu) {
    // Explicit opt-in, WARP only. Same process, scene, fake runtime and
    // headset throughout. Repeatedly change instance and calibrated inputs.
    Host h(gpu);
    const float lens=h.scene.camera.fov;
    const auto fallback=SessionResources::read(nullptr);
    expect(fallback.localMiB==-1 && fallback.privateMiB>0 && fallback.handles>0,
           "Resource sampling requires neither an adapter nor sensors");
    for(unsigned trip=0;trip<40;++trip) {
        h.flat(Frame::Loading);
        h.map=trip%2 ? 350 : 24;
        h.ui=trip%2 ? 24 : 8;
        ++h.instance;
        h.scene.camera.fov=lens*(1.f-.02f*(trip%4));
        // Keep the normal startup deadline and check delivery again during
        // playback. A one-core WARP run may take longer than one startup
        // deadline to render twenty complete scene updates.
        h.play(3);
        const auto visits=h.visits;
        h.play(10);
        h.play(20);
        expect(h.visits==visits && visits==trip+1,"Unexpected additional map calibration");
        const auto r=SessionResources::read(gpu);
        expect(r.privateMiB>0 && r.residentMiB>0 && r.handles>0 && r.commitMiB>0 &&
               r.limitMiB>=r.commitMiB && SUCCEEDED(r.deviceStatus),"No WARP process counters");
        char line[320];
        r.report(line,sizeof line);
        std::printf("Trip %u. %s\n",trip+1,line);
        std::fflush(stdout);
    }
    h.xr.requestStop();h.xr.join();
    const auto totals=h.xr.status();
    expect(!totals.error && fake::clean(),"Travel loop left an XR object");
    expect(totals.projectionPairs+totals.stagePairs==uint64_t(fake::projectionFrames()) &&
           totals.projectionPixels+totals.stagePixels==fake::projectionPixels() && totals.presented>totals.projectionPairs,
           "Map or loading screen counted as a projection");
    std::printf("PASS: 40 world loads, %u calibrations, %u posts, %d headset frames.\n",h.visits,h.serial,fake::frames());
}
// Cover the observed length of the uninterrupted lobby session in
// capture count. Keep the game fixture entirely stationary.
void idleSoak(ID3D11Device* gpu) {
    Host h(gpu);
    h.map=350;h.ui=24;
    h.play(8);
    const auto started=GetTickCount64();
    const auto before=fake::projectionFrames();
    // Watch the time to the next fresh scene. A batch deadline can
    // hide individual stalls and also fails on steady, slow software GPUs.
    auto lastProgress=started;
    auto lastSequence=lab::shown.load();
    ULONGLONG longest{};
    for(unsigned step=1;step<=34;++step) {
        while(lab::shown<step*250 || !h.control.currentPair()) {
            h.post(Frame::World);
            const auto now=GetTickCount64();
            const auto shown=lab::shown.load();
            longest=std::max(longest,now-lastProgress);
            if(!h.control.wantsGeometry() || lab::failed || h.visits!=1 || now-lastProgress>5500) {
                h.control.trace(&h.api,"stationary check");
                std::fflush(stdout);
                std::fprintf(stderr,"visit %u, post %u, last %u now %u, gap %llu ms, age %u ms\n",
                    h.visits,h.serial,lastSequence,shown,now-lastProgress,lab::ageMs.load());
                throw std::runtime_error("Stationary Geometry stalled or recalibrated");
            }
            if(shown>lastSequence) {lastProgress=now;lastSequence=shown;}
            Sleep(12);
        }
        char line[320];
        const auto r=SessionResources::read(gpu);
        expect(r.handles>0 && r.privateMiB>0 && SUCCEEDED(r.deviceStatus),"Idle process failed");
        r.report(line,sizeof line);
        std::printf("Idle %u. %s Longest update gap %llu ms.\n",lab::shown.load(),line,longest);
        std::fflush(stdout);
    }
    const auto finalCount=lab::shown.load();
    h.xr.requestStop();h.xr.join();
    const auto totals=h.xr.status();
    expect(!totals.error && fake::clean(),"Idle loop left an XR object");
    expect(totals.projectionPairs+totals.stagePairs==uint64_t(fake::projectionFrames()) &&
           totals.projectionPixels+totals.stagePixels==fake::projectionPixels() && totals.projectionPixels>0,
           "Stationary projection totals lost or wrapped");
    std::printf("PASS: %u stationary captures, %u calibrations, %u posts, %d projections, %llu ms.\n",
                finalCount,h.visits,h.serial,fake::projectionFrames()-before,GetTickCount64()-started);
}

void exerciseTravelScreen() {
    TravelScreen t;
    using P=GamePanel;
    auto hold=[&](uint64_t ms,P source=P::Ordinary) {return t.hold(true,false,true,source,ms);};
    expect(!hold(100),"A normal startup held an uninitialised loading screen");
    t.presented(1920,1080,2,101);
    t.presented(1920,1080,2,105);
    expect(!hold(120),"A single missed gameplay signal armed a loading screen");
    t.presented(1920,1080,3,130);
    t.presented(1920,1080,4,140);
    expect(hold(150) && hold(10150) && t.width==1920 && t.height==1080,
           "Loading artwork changed during a long arrival");
    expect(!hold(150+TravelScreen::maxHoldMs) && !hold(30000),"Failed travel left a permanent cover");
    t.presented(2560,1440,5,31000);
    expect(hold(31400) && !hold(31500,P::WorldMap) && !hold(31600),
           "An open world map did not release the loading image");
    t.presented(900,500,6,32000);
    expect(hold(32300) && !t.hold(false,false,true,P::Ordinary,32400) && !hold(32500),
           "Depth selection did not cancel travel");
    t.presented(1600,900,7,33000);
    expect(hold(34000) && !hold(34050,P::Loading),"Second travel did not get a fresh image");
    t.presented(1280,720,8,34050);
    expect(hold(34300) && t.width==1280 && t.height==720 &&
           t.hold(true,true,true,P::Ordinary,34301) && hold(34302),
           "One isolated stereo pair uncovered flat gameplay");
    expect(t.hold(true,true,true,P::Ordinary,34500) && t.hold(true,true,true,P::Ordinary,35000) &&
           !t.hold(true,true,true,P::Ordinary,35012) && !hold(35013),
           "Only consecutive stereo pairs should release the new loading image");
    auto stereo=[&](uint64_t ms,bool lit){return t.hold(true,true,true,P::Ordinary,ms,lit);};
    t.presented(1280,720,9,36000);
    expect(stereo(37000,false) && stereo(37012,false) && stereo(37025,true) &&
           !stereo(37038,true),"Unlit calibration leaked through the cover");
    t.presented(1280,720,10,38000);
    const auto deadline=39000+TravelScreen::materialGraceMs;
    expect(stereo(39000,false) && stereo(deadline-1,false) && stereo(deadline,false) &&
           !stereo(deadline+12,false),"A missing optional pass held back a healthy stereo view");
    t.presented(1280,720,11,40000);
    expect(stereo(40500,false) && !t.hold(true,false,true,P::WorldMap,40512) && !hold(40524),
           "The optional lighting wait hid the world map");
    using L=PanelLayers;
    t.presented(2560,1440,12,42000,true);
    expect(t.artwork && t.confirmed && t.classify(P::Loading,L::None)==P::Ordinary &&
           t.classify(P::WorldMap,L::None)==P::Ordinary &&
           t.classify(P::WorldMap,L::Map)==P::WorldMap &&
           t.classify(P::Loading,L::Loading)==P::Loading,"An arrival hint overrode the actual passes");
    expect(hold(42001) && hold(85000) && t.sequence==12 && stereo(85012,true) && !stereo(85032,true),
           "A single verified painting did not last until two ready pairs");
    t.presented(2560,1440,13,90000,true);
    expect(hold(90001) && !hold(90200,P::CharacterSelect) && !t.artwork && !t.sequence,
           "Logout did not replace loading art");
    t.presented(2560,1440,14,91000,true);
    expect(hold(91001) && !hold(91002,P::WorldMap),"A real map did not supersede the loading art");
}

void exerciseWorldTransitions(ID3D11Device* gpu) {
    exerciseTravelScreen();
    Host h(gpu);
    auto& c=h.control;
    const auto loading=h.flat(Frame::Loading);
    // No Present at all for longer than the ordinary game-frame expiry.
    // The retained screen has no pose, depth, steering or stale world.
    const auto empty=fake::emptyFrames();
    Sleep(1150);
    const auto frozen=h.look();
    const auto stalled=h.xr.status();
    if(frozen.layer!=fake::Layer::Projection || !stalled.stage || frozen.left!=loading || fake::emptyFrames()!=empty ||
       stalled.worldReady || c.canSteer(true)) {
        std::printf("Stalled load. Layer %d, stage %d, same picture %d, empty frames %d, world %d, steering %d\n",
                    int(frozen.layer),int(stalled.stage),int(frozen.left==loading),fake::emptyFrames()-empty,
                    int(stalled.worldReady),int(c.canSteer(true)));
        throw std::runtime_error("A stalled load blanked the map or exposed depth");
    }
    const auto projected=h.worlds();
    h.until(Frame::World,[&]{return c.captures==1;},"No calibration after loading");
    expect(h.xr.status().worldReady && !h.xr.status().projected && h.worlds()==projected,
           "Initial calibration briefly entered Live Depth");
    expect(h.look().left==loading && h.xr.status().stage,
           "Flat gameplay replaced the loading picture before calibration");
    h.post(Frame::Opening);
    expect(c.closed && c.pendingStart,"Map cancelled initial calibration");
    const auto chart=h.flat(Frame::Covered);
    expect(loading!=chart,"Map showed stale loading pixels");
    h.post(Frame::Closing);
    // Two draws can form one static mesh but cannot establish a reusable
    // calibration. The real fit needs at least three independent inputs.
    for(unsigned draws:{0u,2u}) {
        const auto attempt=h.visits;
        h.panelDraws=draws;
        h.until(Frame::World,[&]{return h.visits>attempt && c.pendingStart;},"Sparse arrival did not wait for scenery");
        expect(c.closed && !lab::shown && !lab::failed && !lab::basicGeometry &&
               h.worlds()==projected,"Unusable first frame flashed or disabled optional effects");
    }
    h.panelDraws=3;
    h.play(3);
    std::puts("PASS: selection through initial load, interrupted calibration and delayed scenery.");
    // WARP can spend most of the live-scene lifetime compiling the
    // first material programs. Establish a fresh, rolling stream before
    // isolating a 105 ms Nexus heartbeat dip. Keep the production age
    // limit, all original projection assertions and the long-gap test.
    const auto startupScene=lab::shown.load();
    unsigned lastScene=startupScene;
    h.until(Frame::World,[&]{
        const unsigned shown=lab::shown.load(),age=lab::ageMs.load();
        if(shown!=lastScene) {
            lastScene=shown;
            std::printf("Heartbeat setup, post %u scene %u age %u current %d projected %d steerable %d.\n",
                h.serial,shown,age,int(c.currentPair()),int(h.xr.status().projected),int(c.canSteer(true)));
        }
        if(shown<=startupScene || !c.currentPair() || !h.xr.status().projected || !c.canSteer(true)) return false;
        if(age>=150) return false;
        std::printf("New moving stream before heartbeat test at %u ms.\n",age);
        return true;
    },"No fresh moving stream before heartbeat test");
    const auto first=h.visits;
    const auto panes=h.xr.status().stagePairs, viewCount=h.worlds();
    const auto dip=GetTickCount64();
    do {
        h.post(Frame::NoHeartbeat);
        expect(!c.mapPaused && c.continuity.holding && !c.canSteer(true),
               "Fresh frames went flat or steering remained active during a heartbeat dip");
        postInterval();
    } while(GetTickCount64()-dip<105);
    h.play(3);
    expect(!fake::monoFrames() && h.xr.status().stagePairs==panes && h.worlds()>viewCount,
           "Short heartbeat loss flashed a panel or stopped projection");
    h.until(Frame::NoHeartbeat,[&]{return c.mapPaused;},"Long heartbeat loss never suspended");
    h.flat(Frame::Covered); h.play(3);
    for(int repeat=0;repeat<4;++repeat) {
        auto m=h.scene.moment;
        good_render::Map map{};
        m.map=&map;
        bool accepted=false;
        if(repeat%2) {
            std::thread wrong([&]{accepted=c.acceptsWorld(m);});
            wrong.join();
        } else {
            drawsurvey::Drawing nested;
            accepted=c.acceptsWorld(m);
        }
        expect(!accepted && !c.mapPaused && c.changes.load(),"Map callback cancelled a live producer");
        h.post(Frame::Covered);
        expect(c.mapPaused && !c.canSteer(true),"Deferred map notification missed PostRender");
        h.flat(Frame::Covered); h.play(3);
    }
    std::puts("PASS: short Nexus loss stays projected, long loss pauses, nested and foreign callbacks defer.");
    for(Frame f:{Frame::Opening,Frame::MapBit,Frame::NoCamera,Frame::NoDepth,Frame::Covered}) {
        h.post(f);
        expect(c.mapPaused && !c.canSteer(true),"Interrupted view remained steerable");
        const unsigned through=lab::mapThrough.load();
        h.flat(Frame::Covered);
        h.post(Frame::Closing);
        h.play(through+1);
        expect(first==h.visits && !c.pendingStart,"Same map discarded its calibration");
    }
    std::puts("PASS: opening, map bit, missing camera/depth, lost heartbeat and fully covered world.");
    // While the map swoops up the last scene stands still in the world and
    // follows the head. It is the same picture that was live a moment ago.
    // The pane of the previous map must have faded completely first.
    const auto faded=GetTickCount64()+4*VrStage::fadeMs;
    h.until(Frame::World,[&]{return GetTickCount64()>=faded && h.xr.status().projected;},"World lost after the map");
    const auto live=h.picture(Frame::World,fake::Layer::Projection);
    const int flats=fake::monoFrames()+fake::stereoFrames(),gaps=fake::emptyFrames();
    h.mapOpen=0;
    const auto still=h.covered(Frame::Opening);
    const auto turned=h.covered(Frame::Opening,{.2f,-.1f,.05f});
    std::printf("Held scene under the map. Live %.4f %.4f, held %.4f %.4f lit and stereo.\n",
                live.lit,live.changed,still.lit,still.changed);
    expect(std::abs(still.lit-live.lit)<.02f && std::abs(still.changed-live.changed)<.03f &&
           std::abs(still.meanDifference-live.meanDifference)<.01f && still.left!=still.right && turned.left!=still.left,
           "The held scene lost its stereo view or head tracking");
    h.mapOpen=1;
    const auto open=h.flat(Frame::Covered);
    expect(open!=still.left,"The map never arrived on the pane");
    // The game stops completely with the map open.
    Sleep(700);
    expect(h.look().left==open,"A stall removed the open map");
    h.mapOpen=0;
    h.covered(Frame::Closing);
    h.mapOpen=1;
    h.play(2);
    expect(fake::monoFrames()+fake::stereoFrames()==flats && fake::emptyFrames()==gaps && first==h.visits,
           "Closing the map showed a flat screen, an empty headset or a new calibration");
    std::puts("PASS: held scene, open map, stalled game and return without a flat screen.");
    h.post(Frame::Opening);
    const auto travel=h.flat(Frame::Loading);
    // Cross the bridge's idle trim threshold to exercise the replacement
    // of both shared world textures before a different zone starts.
    for(unsigned i=0;i<96;++i) h.post(Frame::Loading);
    c.refreshHz=37;
    lab::levelHorizon=false;
    ++h.map;
    h.until(Frame::World,[&]{return c.pendingStart && h.xr.status().worldReady;},"No new world arriving");
    expect(h.covered(Frame::World).left==travel,
           "Arrival showed the desktop before the first pair");
    const auto previous=h.worlds();
    for(int i=0;i<4;++i) {
        ++h.instance;
        h.post(Frame::World);
        expect(c.pendingStart && c.closed && !c.canSteer(true),"Unstable instance restarted capture");
    }
    h.until(Frame::World,[&]{return c.walking();},"Map change did not rearm capture");
    expect(c.captures==1 && !lab::shown && !lab::historyViews && !lab::shadowLayers &&
           !lab::historyDraws && !lab::hasLighting && !lab::mapThrough && h.worlds()==previous,
           "A previous world or Live Depth reached the next calibration");
    expect(h.look().left==travel && h.xr.status().stage,
           "Unstable arrival replaced the original map artwork");
    h.play(3);
    expect(!lab::levelHorizon && c.refreshHz==37,"New calibration overwrote user preferences");
    lab::levelHorizon=true;
    ++h.shard;
    h.post(Frame::World);
    expect(c.closed && c.pendingStart,"Direct shard hop missed");
    h.play(2);
    ++h.instance;
    h.post(Frame::World);
    expect(c.closed && c.pendingStart,"Direct instance hop missed");
    h.play(2);
    expect(h.visits==first+3,"Wrong number of map calibrations");
    std::puts("PASS: direct map, shard and instance changes start fresh, including rapid hops.");
    // The explicit Ctrl+Alt+B screen has precedence until the player
    // returns. World data can arrive during that interval.
    h.settings.immersive=false;
    h.xr.configure(h.settings);
    h.picture(Frame::World,fake::Layer::Stereo);
    h.post(Frame::Opening);
    ++h.map;
    h.picture(Frame::World,fake::Layer::Stereo);
    expect(c.closed && c.pendingStart && !h.xr.status().worldReady,"Manual Screen lost the waiting selection");
    h.settings.immersive=true;
    h.xr.configure(h.settings);
    h.play(2);
    expect(h.visits==first+4,"Screen return failed to rearm once");
    std::puts("PASS: zone change during manual Screen waits for the player to return.");
    h.post(Frame::Loading);
    h.map=0;
    h.flat(Frame::World);
    h.map=53;
    h.process=GetCurrentProcessId()+1;
    h.flat(Frame::World);
    expect(!c.canSteer(true) && c.mapPaused,"Invalid or foreign world entered capture");
    h.process=GetCurrentProcessId();
    h.post(Frame::World);
    expect(c.pendingStart,"New valid world did not rearm");
    h.depth();
    h.until(Frame::World,[&]{return h.xr.status().projected && !lab::shown;},"Explicit Live Depth ignored",false);
    const auto depth=h.picture(Frame::World,fake::Layer::Projection,{},false);
    expect(depth.left && !c.wantsGeometry(),"User could not cancel recovery");
    h.geometry();
    h.play(3);
    h.post(Frame::Opening);
    h.depth();
    h.post(Frame::Closing);
    h.until(Frame::World,[&]{return h.xr.status().projected && !lab::shown;},"Depth ignored on open map",false);
    expect(!c.pendingStart && !c.mapPaused && !c.reason,"Explicit depth resurrected a paused capture or warning");
    h.geometry();
    h.play(2);
    // Depth Mode with a capture on its way. It is still taken, so the same
    // calibration is there on return.
    const auto parkedVisit=h.visits;
    for(int i=0;i<3;++i) {
        h.until(Frame::World,[&]{return c.waiting;},"No capture under way");
        h.depth();
        expect(c.parked,"Healthy Geometry was not parked");
        h.until(Frame::World,[&]{return !c.waiting;},"The capture in flight never ended",false);
        expect(c.parked && !c.closed && !c.reason,"Depth Mode lost the parked view");
        h.geometry();
        h.until(Frame::World,[&]{return c.currentPair() && h.xr.status().projected;},"The parked view did not resume");
        expect(h.visits==parkedVisit && !c.pendingStart,"Returning from Depth Mode calibrated again");
    }
    h.play(2);
    h.depth();
    expect(c.parked,"Healthy Geometry was not parked");
    h.post(Frame::Opening);
    ++h.map;
    h.until(Frame::World,[&]{return h.xr.status().projected && !lab::shown;},"Parked geometry returned after travel",false);
    expect(c.closed && !c.pendingStart && !c.reason,"Parked geometry reported an involuntary fallback");
    h.geometry();
    h.play(3);
    // A new map can report gameplay before its projection settles. Then
    // the first fitted frame may already be out of date by refresh #2.
    h.map=24;
    h.play(3);
    h.post(Frame::Opening);
    const auto lobby=h.flat(Frame::Loading);
    h.map=350;h.ui=8|16;
    const auto initialFov=h.scene.camera.fov;
    const unsigned beforeLobby=h.visits;
    h.until(Frame::World,[&]{return c.pendingStart && c.arrival.first;},"Missing arrival window");
    const auto afterLoad=h.worlds();
    const auto begin=GetTickCount64();
    for(unsigned step=1;GetTickCount64()-begin<470;++step) {
        h.scene.camera.fov=initialFov*(step%2 ? .89f : .96f);
        h.post(Frame::World);
        expect(c.closed && c.pendingStart && !c.canSteer(true) && !lab::shown,
               "A changing lens started a stale survey");
        Sleep(15);
    }
    h.scene.camera.fov=initialFov;
    for(float zoom : {.85f,.94f}) {
        h.until(Frame::World,[&]{return c.walking() && c.captures==2;},"No first refresh after port");
        h.scene.camera.fov=zoom*initialFov;
        h.until(Frame::World,[&]{return c.pendingStart;},"A second incompatible refresh cancelled Geometry");
        expect(c.closed && !c.startup.recovered && !lab::basicGeometry && !c.canSteer(true),
            "A changed lens was mistaken for an effects failure");
        const auto held=h.covered(Frame::World).left;
        std::printf("Interrupted calibration. Picture %s, world pairs %llu.\n",held==lobby?"same":"changed",
                    (unsigned long long)(h.worlds()-afterLoad));
        expect(held==lobby && h.worlds()==afterLoad,"An interrupted calibration flashed flat gameplay");
    }
    h.play(4);
    expect(h.visits==beforeLobby+3 && !c.startup.basic && !c.pendingStart &&
           c.sceneryDelay==lab::WorldArrival::settleMs && !lab::failed,
           "Lobby did not return to full Geometry automatically");
    std::puts("PASS: map 24 to 350, animated arrival lens and two incompatible refresh sequences. Stereo resumed automatically.");
    const auto beforeChange=h.visits;
    c.tick(&h.api,true,true,true);
    expect(c.closed && c.pendingStart && !c.startup.recovered && !lab::basicGeometry && !c.canSteer(true),
           "Renderer retirement disabled materials or retained stale steering");
    h.play(3);
    expect(h.visits==beforeChange+1 && c.currentPair() && !lab::basicGeometry,
           "A new renderer did not acquire one fresh scene at full quality");
    h.depth();
    expect(c.parked,"No parked world for renderer retirement");
    c.headInput.automaticAim(true);
    c.tick(&h.api,true,true,true);
    expect(c.closed && !c.parked && !c.wantsGeometry(),"A retired renderer overrode the selected Depth Mode");
    expect(c.headInput.theater(),"A parked renderer retired the Depth Orbit seat");
    c.headInput.stop();
    h.geometry();
    h.play(3);
    std::puts("PASS: renderer handoff retains full materials and respects a parked world.");
    // The offscreen runtime has no compositor to retire images. Sample
    // every pair during a resize so the simulated display cannot enqueue
    // unbounded work while the head is stationary. Require the measured
    // swapchain dimensions as well as the configuration acknowledgment.
    static std::atomic<uint64_t> measuredSize{};
    measuredSize=0;
    fake::observeProjection([](fake::EyeSample l,fake::EyeSample r,unsigned) noexcept {
        measuredSize=l.width==r.width && l.height==r.height ? (uint64_t(l.width)<<32)|l.height : 0;
    });
    const auto measured=[](unsigned w,unsigned h){return measuredSize==((uint64_t(w)<<32)|h);};
    const auto count=h.visits;
    for(const unsigned percent : {42u,65u,200u,105u,42u}) {
        const auto changed=GetTickCount64(),pairs=h.xr.status().projectionPairs;
        h.settings.renderScale=float(percent)/100;
        h.xr.configure(h.settings);
        h.until(Frame::World,[&]{
            const auto state=h.xr.status();
            return c.currentPair() && state.projected && state.width==448*percent/100 &&
                   state.height==400*percent/100 && measured(state.width,state.height);
        },"The projection did not adopt the selected resolution");
        h.play(2);
        std::printf("Stereo resize %u%% in %llu ms, %llu pairs, scene %u, age %u ms.\n",percent,
                    GetTickCount64()-changed,h.xr.status().projectionPairs-pairs,lab::shown.load(),lab::ageMs.load());
        expect(h.visits==count && c.currentPair(),"Resolution change lost the live Geometry scene");
    }
    h.settings.eyePixels=387;
    h.xr.configure(h.settings);
    h.until(Frame::World,[&] {
        const auto state=h.xr.status();
        return c.currentPair() && state.projected && state.width==387 && state.height==387 && measured(387,387) &&
               state.submitted.eye[0]==state.submitted.eye[1];
    },"True VR did not switch both eyes to the exact custom square");
    h.play(2);
    expect(h.visits==count && c.currentPair(),"Manual resolution restarted the active scene");
    h.settings.eyePixels=0;
    h.xr.configure(h.settings);
    h.until(Frame::World,[&]{return h.xr.status().width==188 && measured(188,168) && c.currentPair();},
            "Returning from a custom size lost the selected scale");
    h.observeWorld();
    std::puts("PASS: live geometry from 42% to 200% and an exact square, preserving the active scene.");
    h.customZoom=true;
    h.reach(2.8f);
    h.play(c.captures+4);
    const auto initial=h.picture(Frame::World,fake::Layer::Projection);
    h.wheel=GetTickCount64();
    h.reach(1.4f);
    h.until(Frame::World,[]{return std::abs(lab::wheelOrbit.load().reach-1.4f)<.001f;},
            "Lobby wheel failed to reach the Geometry pair");
    const auto began=GetTickCount64();
    h.until(Frame::World,[&]{return GetTickCount64()-began>=450 && c.currentPair();},
            "Scene lost while the zoom was settling");
    const auto closer=h.picture(Frame::World,fake::Layer::Projection);
    expect(closer.left!=closer.right && closer.left!=initial.left && closer.right!=initial.right,
           "One or both eye images failed to update on zoom");
    auto held=[] {return std::abs(lab::wheelOrbit.load().reach-1.4f)<.001f;};
    h.ui|=32;
    h.wheel=GetTickCount64();h.reach(2.8f);
    h.play(c.captures+2);
    h.ui&=~32u;
    h.play(c.captures+2);
    expect(held(),"A chat scroll changed the seat");
    h.wheel=GetTickCount64();
    h.flat(Frame::MapBit);
    h.play(c.captures+3);
    expect(held(),"World map scroll changed the seat");
    // The real foreground returns before the Mumble focus bit. There
    // is a single wheel message and no further movement at max zoom.
    h.ui&=~8u;
    h.wheel=GetTickCount64();
    h.post(Frame::World);
    expect(held(),"Scroll was applied before focus returned");
    h.ui|=8;
    h.until(Frame::World,[]{return std::abs(lab::wheelOrbit.load().reach-2.8f)<.001f;},
            "First wheel after focus was lost");
    h.wheel=GetTickCount64();
    h.reach(1.4f);
    h.until(Frame::World,held,"Scroll back after focus did not reach both eyes");
    h.reach(2.8f);
    ++h.instance;
    h.post(Frame::World);
    h.play(3);
    expect(std::abs(lab::wheelOrbit.load().reach-2.8f)<.001f,"New instance inherited the old orbit");
    h.customZoom=false;
    h.post(Frame::World);
    expect(!lab::wheelOrbit.load().valid,"Leaving Fixed Mode retained a zoom sample");
    std::puts("PASS: measured wheel in lobby changed both eye images, held through chat and map, resumed on focus, reset on travel.");
    h.xr.requestStop();h.xr.join();
    expect(!h.xr.status().error && fake::clean(),"Shutdown leaked an XR object");
    std::printf("PASS: explicit Live Depth and re-selection. %u posts, %u calibrations, %d headset frames.\n",
                h.serial,h.visits,fake::frames());
}
// The rates of a real session on a real GPU. Everybody walks, the game is
// uneven and answers late. Several windows give stable shares.
struct Live {unsigned refresh{},windows{1};} liveRun; // not "live": vr::live holds the rig switches
void exerciseActorPipeline(ID3D11Device* gpu,bool withHud,StrafeCase strafe,Outfit outfit,unsigned postHz) {
    auto host=std::make_unique<Host>(gpu,outfit);
    std::printf("Character fixture. Parts %u, streamed %u, vertex bytes %u.\n",
                outfit.parts(),outfit.streamed,host->actor->streamBytes);
    host->play();
    host->strafeStart=host->serial;
    host->strafe=strafe;
    if(withHud) {
        host->playerHud=std::make_unique<PlayerHud>(gpu);
        // The moving case reads both eyes without adding artificial
        // stalls to the display. The interrupted case tests recovery.
        if(strafe==StrafeCase::Off)fake::observeProjection(PlayerHud::probe<true>);
        else fake::observeProjection(PlayerHud::probe<false>);
    }
    const auto started=GetTickCount64();
    unsigned armed{},recognized{},both{},animated{},registered{},warmup{},postBase{};
    unsigned peakRows{},peakBytes{},posts{};
    // Bound the simulated game cadence independently of the XR worker.
    // Include the producer's own work. Late frames never bank time for
    // back-to-back posts. The original unrestricted fixture is unchanged.
    using Clock=std::chrono::steady_clock;
    Clock::time_point next{};
    if(postHz)std::printf("Source post ceiling %u Hz.\n",postHz);
    for(;;) {
        if(postHz) {
            const auto remaining=std::chrono::duration_cast<std::chrono::microseconds>(next-Clock::now()).count();
            if(remaining>0)postInterval(unsigned(remaining));
            next=Clock::now()+std::chrono::microseconds((1000000+postHz-1)/postHz);
            // A frame can take 7 ms more or less, always in the same order.
            if(liveRun.refresh)next+=std::chrono::microseconds(int(host->serial*2654435761u>>18)%14001-7000);
        }
        auto& h=*host;
        const float phase=.054f*h.serial;
        if(visible.enabled)fake::setHead({});
        else fake::setHead({.13f*std::sin(phase),.075f*std::cos(phase),0});
        // A post can publish its last pose and switch to a new scene.
        // Follow the producer that issued the draw across that handoff.
        auto feed=drawsurvey::graphics().batch.animation().feed();
        // With overlap the newest scene is replaced before its poses could
        // be counted here. The scene before it receives them.
        if(lab::sceneSlots && feed && !feed->ready.load(std::memory_order_acquire))
            if(auto before=feed->prior.lock()) feed=std::move(before);
        h.post(Frame::World);
        if(feed && feed->ready.load(std::memory_order_acquire)) {
            ++armed;
            if(feed->pieces.size()==outfit.streamed && feed->vertexBudget==h.actor->streamBytes) {
                ++recognized;
                unsigned used{};
                for(unsigned i=1;i<feed->cohort.size();++i) if(feed->cohort[i] && feed->selected[i]) ++used;
                both+=used==outfit.parts();
                const auto frame=std::atomic_load(&feed->latest);
                if(frame && frame->count && frame->vertices.size()==h.actor->streamBytes) {
                    ++animated;
                    registered+=frame->registered;
                    peakRows=std::max(peakRows,frame->count);
                    peakBytes=std::max(peakBytes,unsigned(frame->data.size()));
                }
            }
        }
        ++posts;
        const auto report=h.xr.status().pacing;
        if(report.serial!=warmup || GetTickCount64()-started>16000+5500*(liveRun.windows-1)) {
            const auto& a=report.evidence.actor;
            const auto& travel=report.evidence.poses;
            if(strafe!=StrafeCase::Off) {
                std::printf("Strafe. Shifted %u of %u posts. Motion %u, previous %u, opaque %u, withheld %u.\n",
                            h.shifted,h.poseFrames,travel.moving,travel.previous,travel.opaque,travel.withheld);
            }
            std::printf("Actor pipeline posts %u ready %u recognized %u both %u updated %u. "
                "Pairs %u joined %u, parts %u streamed %u animated %u, changes %u, mixed %u unequal %u, "
                "backward %u, full scenes %u, duration %.1f ms.\n",
                h.serial-postBase,armed,recognized,both,animated,a.pairs,a.joined,a.parts,a.streamed,
                a.animated,a.changed,a.mixed,a.unequal,a.reversed,report.fresh,report.elapsedMs);
            std::printf("Animation opportunities %u overlapping %u active %u calibrated %u.\n",h.actor->updates,
                h.actor->overlap,h.actor->active,h.actor->calibrated);
            std::printf("Registered %u.\n",registered);
            std::printf("Repair tags / updates L %u/%u R %u/%u.\n",a.repair[0].tagged,a.repair[0].moved,
                        a.repair[1].tagged,a.repair[1].moved);
            std::printf("Continuous %u changes %u longest %.2f ms. Holds reaching 100/200 ms %u/%u. Early copies %u.\n",
                        report.poseIntervals,report.poseChanges,report.maxHold,report.held100,report.held200,
                        report.evidence.poses.earlyFence);
            std::printf("Complete, verified player poses accepted on first late check %u.\n",
                        report.evidence.poses.lastChance);
            std::printf("Player recovery. Compact %u, same scene beyond 240 ms %u, first poll after readback %u.\n",
                        travel.compact,travel.ownSpan,travel.afterRead);
            std::printf("Player transfers. Boundary %u, early %u, live beyond ordinary table %u.\n",
                        travel.boundaryPose,travel.earlyPose,travel.livePose);
            std::printf("First observed during a clock tie %u.\n",travel.clockTie);
            std::printf("Peak complete pose. Rows %u, constant bytes %u. Longest hold repeats %u, peak gap %.2f ms. "
                        "Window peaks stereo %.2f, scenes %.2f, eyes %.2f, submit %.2f ms.\n",
                        peakRows,peakBytes,report.repeatsInHold,report.gapInHold,report.peak,
                        report.maxSceneGap,report.maxEyes,report.maxSubmit);
            {
                const auto& s=report.evidence.motion.shown;
                std::printf("Player motion. Smoothing on for %u of %u pairs. Shown at an age of %.1f ms, p90 %.0f, newest pose %.1f. Speed deviation %.3f, pictures without motion %u of %u.\n",
                    s.smooth,s.pairs,s.age/std::max(1u,s.pairs),s.p90(),s.newest/std::max(1u,s.pairs),s.deviation(),s.repeated,s.steps);
                const auto lane=drawsurvey::graphics().batch.animation().journal().take(CameraTrack::now());
                char line[640];
                lane.describe(line,sizeof line);std::printf("Player frames. %s\n",line);
                lane.explain(line,sizeof line);std::printf("%s\n",line);
                std::printf("Pose capture on the game's thread %.4f ms and %.0f thousand cycles per post over %u posts.\n",
                    vr::test::Producer::ms/std::max(1u,posts),vr::test::Producer::cycles/1000/std::max(1u,posts),posts);
                vr::test::Producer::ms=vr::test::Producer::cycles=0;posts=0;
                // At real rates none of his poses waits for the crowd.
                if(liveRun.refresh && report.serial) expect(20*lane.count(vr::PoseJournal::Held)<=lane.total(),"His pose was held for an unread scene");
            }
            expect(report.poseIntervals && report.poseChanges && !a.reversed,"Invalid actor timing");
            if(report.serial && report.serial<=(liveRun.refresh?liveRun.windows:!warmup)) {
                warmup=report.serial;
                postBase=h.serial;
                h.poseFrames=h.shifted=0;
                armed=recognized=both=animated=registered=peakRows=peakBytes=0;
                h.actor->updates=h.actor->overlap=h.actor->active=h.actor->calibrated=0;
                continue;
            }
            if(vr::test::observePlayerTiming) {
                h.xr.requestStop();h.xr.join();
                if(visible.enabled) {
                    fake::observePixels(nullptr);
                    visible.verify(a.pairs);
                }
                trace.exportTiming(a.pairs);
            }
            expect(warmup && report.serial!=warmup && registered,"Missing camera-verified steady actor samples");
            if(outfit.backgroundSkins) {
                // A compact packet alone would miss the intended load.
                // Require a normal transfer as well as complete animation.
                const UINT needed=std::min(350u,outfit.backgroundSkins);
                expect(peakRows>=needed && peakBytes>=needed*16656u && peakRows<=AnimationFrame::maxRows &&
                       peakBytes<=AnimationFrame::maxBytes && a.animated && report.poseChanges>report.fresh,
                       "Large pose workload missing or the player stalled");
            }
            if(vr::test::sceneDelayMs==190 && vr::test::poseDelayMs==120) {
                expect(travel.lastChance && a.animated && report.poseChanges>report.fresh,
                       "A delayed world forced the actor to the scenery refresh rate");
            }
            if(vr::test::sceneDelayMs==400 && vr::test::poseDelayMs==60) {
                // The actor must keep moving during the full scene
                // readback. Test relative progress instead of host FPS.
                expect(travel.earlyPose && travel.livePose && a.animated &&
                       report.fresh && report.poseChanges>2*report.fresh,
                       "Player stalled behind the outstanding world query");
            }
            if(strafe!=StrafeCase::Off) {
                expect(h.shifted && travel.moving,"Missing strafe or displaced camera samples");
                if(strafe==StrafeCase::MatchingOpaque)
                    expect(travel.opaque && !travel.withheld,"Verified pose dropped on a camera change");
                else
                    expect(!travel.opaque && travel.withheld,"Contradictory camera passed the opaque check");
            }
            {
                const auto& m=report.evidence.motion;const auto& p=report.evidence.parts;
                std::printf("Player parts per scene %.1f of %.1f nearby. Drawn %u, own pose %u, riding %u, split %.4f m, CPU %.3f ms per pair. Blended %u, seated %u, carry %.3f m, out of reach %u.\n",
                    float(p.members)/std::max(1u,a.pairs),float(p.close)/std::max(1u,a.pairs),m.spread.parts,m.spread.bound,m.spread.riding,m.spread.split,m.cpuPerPair(),m.blended,m.seated,m.carry,m.refused);
                if(!visible.enabled) expect(m.pairs && m.spread.bound && m.spread.split<.005f,"Parts of the player were drawn apart");
                // The seat of this fixture rests on the scene, so the sword
                // is where it belongs. It has to be on the list all the same.
                if(outfit.armed) expect(m.spread.parts>=m.spread.bound+a.pairs,"The sword wasn't recognised as the player's");
            }
            for(auto& eye:a.repair) expect(eye.moved && eye.moved==a.animated && eye.moved==eye.tagged,
                                           "An animated part bypassed pose-aware repair");
            expect(report.serial && recognized && both && animated && a.joined && a.animated && a.changed &&
                   a.joined==a.pairs && a.parts==outfit.parts()*a.joined &&
                   a.streamed==outfit.streamed*a.joined && !a.mixed && !a.unequal,
                   "The full actor path lost a draw or used mismatched poses");
            if(withHud) {
                if(!vr::test::observePlayerTiming){h.xr.requestStop();h.xr.join();}
                fake::observeProjection(nullptr);
                h.playerHud->verify(strafe==StrafeCase::Off);
            }
            std::puts("PASS: dynamic attachment and torso through capture, worker and stereo presentation.");
            return;
        }
        postInterval();
    }
}
} // namespace

int main(int argc,char** argv) try {
    // Preserve the last completed milestone when the outer test runner stops a stall.
    std::setvbuf(stdout,nullptr,_IONBF,0);
    auto graphicsOwner=std::make_unique<drawsurvey::Graphics>();
    const auto inputBefore=lab::Control::activitySerial();
    const auto wheelBefore=axis::wheelAt.exchange(123);
    expect(lab::Control::activitySerial()!=inputBefore,"Wheel zoom did not wake scenery");
    axis::wheelAt=wheelBefore;
    const bool beforeDrag=axis::manualDrag.exchange(true);
    expect(lab::Control::manualTravel(),"Manual drag did not wake scenery");
    axis::manualDrag=beforeDrag;
    // Any of the runs below with two scenes on their way at once.
    if(argc>1 && !std::strcmp(argv[argc-1],"--overlap")) {lab::sceneSlots=true;--argc;}
    struct Flow {
        ~Flow() {
            const auto f=vr::scenePipeline.take();
            std::printf("Scene pipeline%s. Armed %u, published %u, replaced %u, in flight mean %.2f peak %u.\n",
                lab::sceneSlots?" with overlap":"",f.armed,f.published,f.replaced,f.flight,f.peak);
        }
    } flow;
    // Last argument of any scenario.
    if(argc>1 && !std::strcmp(argv[argc-1],"--head-thread")) {headThread=true;--argc;}
    const bool hybrid=argc==3 && !std::strcmp(argv[1],"--warp") && !std::strcmp(argv[2],"--true-depth");
    if(hybrid)--argc;
    const bool recovery=(argc==2 || (argc==3 && !std::strcmp(argv[1],"--warp"))) &&
                        !std::strcmp(argv[argc-1],"--recovery");
    if(recovery)--argc;
    const bool layout=(argc==2 || (argc==3 && !std::strcmp(argv[1],"--warp"))) &&
                      !std::strcmp(argv[argc-1],"--source-layout");
    if(layout)--argc;
    // Hardware only: --player-live <scene ms> <pose ms> <game Hz> <refresh ms> [raw]
    bool raw=false;
    if(argc==7 && !std::strcmp(argv[1],"--player-live") && !std::strcmp(argv[6],"raw")) {raw=true;--argc;}
    int given[4]{};
    if(argc==6 && !std::strcmp(argv[1],"--player-live")) {
        for(int i=0;i<4;++i) given[i]=std::atoi(argv[2+i]);
        expect(given[2]>=5 && given[2]<=120 && given[3]>=4 && given[3]<=100,"Expected delays in ms, game Hz and refresh ms");
        liveRun={unsigned(given[3]),4};
        argc=2;
    }
    // WARP-only integration fixture for the actual producer, worker and
    // stereo journal. Refuse reuse of the output directory.
    const bool journal=(argc==4 || argc==5) && !std::strcmp(argv[1],"--warp") &&
                       !std::strcmp(argv[argc-2],"--journal");
    struct Close { ~Close(){ledger::close();} } close;
    if(journal) {
        const auto dir=std::filesystem::absolute(std::filesystem::u8path(argv[argc-1]));
        expect(std::filesystem::create_directory(dir),"journal directory exists");
        ledger::observer=new ledger::Observer(dir);
        captureOverlays=true;
        argc-=2;
    }
    if((argc==6 || argc==8) && !std::strcmp(argv[1],"--warp") && !std::strcmp(argv[argc-1],"--timeline")) {
        vr::test::observePlayerTiming=&observePair;
        --argc;
    }
    unsigned postHz=0;
    if(argc==7 && !std::strcmp(argv[1],"--warp") && !std::strcmp(argv[5],"--game-hz")) {
        char* end=nullptr;
        const auto hz=std::strtoul(argv[6],&end,10);
        expect(end && !*end && hz>=5 && hz<=60,"Expected source rate in Hz (5 to 60)");
        postHz=unsigned(hz);
        argc-=2;
    }
    const bool soak=argc==3 && !std::strcmp(argv[1],"--warp") && !std::strcmp(argv[2],"--soak");
    const bool idle=argc==3 && !std::strcmp(argv[1],"--warp") && !std::strcmp(argv[2],"--idle");
    // Median and highest rounded part counts from movement intervals.
    Outfit outfit{1,1};
    if(argc==5 && !std::strcmp(argv[1],"--warp")) {
        if(!std::strcmp(argv[2],"--strafe-layered")) outfit={7,4};
        if(!std::strcmp(argv[2],"--strafe-armed")) outfit={7,4,false,0,0,true};
        if(!std::strcmp(argv[2],"--strafe-heavy")) outfit={13,5};
        if(!std::strcmp(argv[2],"--strafe-sparse")) outfit={13,5,true};
        if(!std::strcmp(argv[2],"--strafe-sparse-layered")) outfit={7,4,true};
        // Including the 16 witnesses, busy offers 339 bindings and
        // 150 skinned rows. Saturated exceeds both regular slot limits.
        if(!std::strcmp(argv[2],"--strafe-busy") || !std::strcmp(argv[2],"--strafe-busy-hud"))
            outfit={7,4,false,127,185};
        if(!std::strcmp(argv[2],"--strafe-saturated")) outfit={7,4,false,400,0};
    }
    const bool movingHud=argc==5 && !std::strcmp(argv[1],"--warp") &&
                         (!std::strcmp(argv[2],"--strafe-hud") || !std::strcmp(argv[2],"--strafe-busy-hud"));
    const bool withHud=movingHud || (argc==3 && !std::strcmp(argv[1],"--warp") && !std::strcmp(argv[2],"--player-hud"));
    StrafeCase strafe=StrafeCase::Off;
    if(outfit.parts()>2 || movingHud || (argc==5 && !std::strcmp(argv[1],"--warp") && !std::strcmp(argv[2],"--strafe-delayed"))) {
        const auto delay=[](const char* token) {
            char* end=nullptr;
            const auto ms=std::strtoul(token,&end,10);
            expect(end!=token && !*end && ms<=500,"Expected query delay in milliseconds (0 to 500)");
            return unsigned(ms);
        };
        strafe=StrafeCase::MatchingOpaque;
        vr::test::sceneDelayMs=delay(argv[3]);
        vr::test::poseDelayMs=delay(argv[4]);
    } else if(argc==3 && !std::strcmp(argv[1],"--warp")) {
        if(!std::strcmp(argv[2],"--strafe")) strafe=StrafeCase::MatchingOpaque;
        if(!std::strcmp(argv[2],"--strafe-control")) strafe=StrafeCase::Conflicting;
        if(!std::strcmp(argv[2],"--strafe-delayed")) {
            strafe=StrafeCase::MatchingOpaque;
            vr::test::sceneDelayMs=190;
            vr::test::poseDelayMs=120;
        }
    }
    if(argc==3 && !std::strcmp(argv[1],"--warp") && !std::strcmp(argv[2],"--visible-player")) {
        vr::test::sceneDelayMs=400;
        vr::test::poseDelayMs=60;
        vr::test::observePlayerTiming=&observePair;
        visible.enabled=true;
        visible.rounding=headThread?1:0;
        vr::lab::smoothCharacters=false; // compare each picture with one captured pose
        outfit={7,4};
        postHz=15;
        fake::observePixels([](unsigned eye,const uint8_t* bytes,unsigned w,unsigned h,unsigned pitch) noexcept {
            visible.eye(eye,bytes,w,h,pitch);
        });
    }
    // The same run with the edges of the finished eyes smoothed.
    edges=argc==3 && !std::strcmp(argv[1],"--warp") && !std::strcmp(argv[2],"--player-edges");
    const bool player=visible.enabled || withHud || strafe!=StrafeCase::Off || edges ||
                      (argc==3 && !std::strcmp(argv[1],"--warp") && !std::strcmp(argv[2],"--player"));
    const bool native=argc==2 && (liveRun.refresh || !std::strcmp(argv[1],"--player-hardware"));
    if(liveRun.refresh) {
        vr::test::sceneDelayMs=given[0];vr::test::poseDelayMs=given[1];postHz=given[2];
        vr::test::decodeDelayMs=12; // materials and textures of a full scene
        strafe=StrafeCase::MatchingOpaque;outfit={7,4,false,127,60,true};
        vr::lab::smoothCharacters=!raw;
        fake::refreshEvery(liveRun.refresh);
    }
    const bool actor=player || native;
    expect(!postHz || liveRun.refresh || visible.enabled || (player && strafe!=StrafeCase::Off),"Game pacing requires a software actor fixture");
    const bool warp=!native && vr::test::software((soak || idle || player) ? 2 : argc,argv,
        headThread ? vr::test::Devices::separateWorld : vr::test::Devices::paired);
    const auto sample=[](const char* phase) {
        char line[320];
        SessionResources::read(nullptr).report(line,sizeof line);
        std::printf("%s. %s\n",phase,line);
    };
    if(soak || idle) sample("Before WARP");
    vr::ComPtr<ID3D11Device> gpu;
    UINT flags=D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    if(journal || actor || recovery) flags|=D3D11_CREATE_DEVICE_SINGLETHREADED;
    if(!vr::test::create(warp,nullptr,flags,&gpu,nullptr) ||
       gpu->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0)
        return 77;
    if(!warp && !vr::test::hardware(gpu.Get())) return 77;
    if(hybrid)exerciseTrueDepth(gpu.Get());
    else if(actor) exerciseActorPipeline(gpu.Get(),withHud,strafe,outfit,postHz);
    else if(layout) exerciseSourceLayout(gpu.Get(),warp);
    else if(recovery) exerciseRecovery(gpu.Get());
    else if(idle) idleSoak(gpu.Get());
    else if(soak) travelSoak(gpu.Get());
    else exerciseWorldTransitions(gpu.Get());
    {
        const auto smoothed=vr::lab::edgesSmoothed.load(),refused=vr::lab::edgesRefused.load();
        if(edges) std::printf("Edges smoothed on %llu finished eyes, refused on %llu.\n",smoothed,refused);
        expect(edges ? smoothed>0 && !refused : !smoothed && !refused,
               edges ? "The finished eyes were not smoothed" : "Edges were smoothed without the switch");
    }
    if(ledger::observer) {
        ledger::observer->stop();
        expect(!ledger::observer->stopped(),"worker failed during a Geometry transition");
        ledger::close();
    }
    if(soak || idle) {
        // First count after normal host teardown. Then release the
        // process-lifetime shader registry and let WARP retire its jobs.
        sample("After session");
        drawsurvey::graphics().batch.finish();
        gpu.Reset();
        sample("After registry release");
        Sleep(5000);
        sample("After worker retirement");
    }
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
