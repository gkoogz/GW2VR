// Warps a synthetic scene to a new head pose and compares the result with the
// same scene drawn from that pose. Runs on the software adapter only, except
// for --cost, which times 40 pairs at headset size once, by hand.
#include "EyeWarp.h"
#include "TestDevice.h"
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace {
constexpr char scene[]=R"(
cbuffer C:register(b0){float4 across,up,back,lens,size;}
float4 vs(uint i:SV_VertexID):SV_Position{float2 u=float2((i<<1)&2,i&2);return float4(u.x*2-1,1-u.y*2,0,1);}
struct Out{float4 c:SV_Target0;float z:SV_Target1;};
float pole(float3 o,float3 d,float2 at,float r){
    float2 p=o.xz-at;float a=dot(d.xz,d.xz),b=dot(p,d.xz),c=dot(p,p)-r*r,q=b*b-a*c;
    if(q<0)return 1e9;float t=(-b-sqrt(q))/a;return t>.05?t:1e9;}
float ball(float3 o,float3 d,float3 at,float r){
    float3 p=o-at;float a=dot(d,d),b=dot(p,d),c=dot(p,p)-r*r,q=b*b-a*c;
    if(q<0)return 1e9;float t=(-b-sqrt(q))/a;return t>.05?t:1e9;}
Out ps(float4 p:SV_Position){
    float2 u=p.xy/size.xy;
    float3 v=float3(lerp(lens.x,lens.y,u.x),lerp(lens.w,lens.z,u.y),-1);
    float3 d=v.x*across.xyz+v.y*up.xyz-back.xyz,o=float3(across.w,up.w,back.w);
    float3 n=normalize(d);
    // Sky, with something to see in it.
    float3 c=lerp(float3(.25,.42,.7),float3(.05,.12,.4),saturate(n.y))+.06*sin(n.x*40)*sin(n.y*40);
    float t=1e9;
    float f=(-1.4-o.y)/d.y;
    if(d.y<0 && f<60){t=f;float3 h=o+t*d;c=.3+.12*sin(h.x*6)*sin(h.z*6)+float3(0,.1,0);}
    float w=(-9-o.z)/d.z;
    if(d.z<0 && w>0 && w<t){float3 h=o+w*d;if(abs(h.x)<4 && h.y<1.6){t=w;c=float3(.55,.45,.3)+.15*sin(h.x*9)*sin(h.y*9);}}
    float b=ball(o,d,float3(.9,-.4,-2.6),.5);if(b<t){t=b;float3 h=o+t*d;c=float3(.7,.2,.15)+.1*sin(h.y*30);}
    if(size.z>0){
        float q=pole(o,d,float2(-.35,-1.1),.012);if(q<t){t=q;c=float3(.02,.02,.02);}
        q=pole(o,d,float2(.25,-.7),.03);if(q<t){t=q;c=float3(.9,.85,.2);}
    }
    Out r;r.c=float4(saturate(c),1);r.z=t<1e8?.08/t:0;
    return r;}
)";
struct Rows {float across[4],up[4],back[4],lens[4],size[4];};
struct Image {
    ComPtr<ID3D11Texture2D> texture;ComPtr<ID3D11RenderTargetView> target;ComPtr<ID3D11ShaderResourceView> view;
};
unsigned side=640;
struct Bench {
    ComPtr<ID3D11Device> d;ComPtr<ID3D11DeviceContext> c;
    ComPtr<ID3D11VertexShader> vs;ComPtr<ID3D11PixelShader> ps;ComPtr<ID3D11Buffer> cb;
    Image color,depth,nearest,truth,output,unused,kept,moved;
    vr::EyeWarp warp;
    Image image(unsigned w,unsigned h,DXGI_FORMAT format) {
        Image i;D3D11_TEXTURE2D_DESC t{};t.Width=w;t.Height=h;t.Format=format;
        t.ArraySize=t.MipLevels=t.SampleDesc.Count=1;t.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        if(FAILED(d->CreateTexture2D(&t,nullptr,&i.texture)) || FAILED(d->CreateRenderTargetView(i.texture.Get(),nullptr,&i.target)) ||
           FAILED(d->CreateShaderResourceView(i.texture.Get(),nullptr,&i.view)))throw std::runtime_error("image");
        return i;
    }
    explicit Bench(D3D_DRIVER_TYPE driver=D3D_DRIVER_TYPE_WARP) {
        if(FAILED(D3D11CreateDevice(nullptr,driver,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&c)))throw std::runtime_error("device");
        ComPtr<ID3DBlob> v,p,e;
        if(FAILED(D3DCompile(scene,sizeof scene-1,"scene",nullptr,nullptr,"vs","vs_5_0",0,0,&v,&e)) ||
           FAILED(D3DCompile(scene,sizeof scene-1,"scene",nullptr,nullptr,"ps","ps_5_0",0,0,&p,&e)))
            throw std::runtime_error(e?static_cast<const char*>(e->GetBufferPointer()):"scene");
        d->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs);
        d->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&ps);
        D3D11_BUFFER_DESC b{sizeof(Rows),D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER,0,0,0};
        d->CreateBuffer(&b,nullptr,&cb);
        const auto rgb=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        color=image(side,side,rgb);truth=image(side,side,rgb);output=image(side,side,rgb);
        moved=image(side,side,DXGI_FORMAT_R32_FLOAT);depth=image(side,side,DXGI_FORMAT_R32_FLOAT);unused=image(side,side,DXGI_FORMAT_R32_FLOAT);
        const auto n=vr::EyeWarp::tiles({side,side});
        nearest=image(n.width,n.height,DXGI_FORMAT_R32_FLOAT);kept=image(side,side,DXGI_FORMAT_R16_FLOAT);
        if(!warp.init(d.Get()))throw std::runtime_error("warp shaders");
    }
    void render(const vr::Eye& e,Image& rgb,Image& z,bool poles) {
        const float x=e.orientation[0],y=e.orientation[1],q=e.orientation[2],w=e.orientation[3];
        const Rows r{{1-2*(y*y+q*q),2*(x*y+q*w),2*(x*q-y*w),e.position[0]},
                     {2*(x*y-q*w),1-2*(x*x+q*q),2*(y*q+x*w),e.position[1]},
                     {2*(x*q+y*w),2*(y*q-x*w),1-2*(x*x+y*y),e.position[2]},
                     {e.left,e.right,e.down,e.up},{float(side),float(side),poles?1.f:0.f,0}};
        c->UpdateSubresource(cb.Get(),0,nullptr,&r,0,0);
        ID3D11RenderTargetView* t[]{rgb.target.Get(),z.target.Get()};
        const D3D11_VIEWPORT vp{0,0,float(side),float(side),0,1};
        c->OMSetRenderTargets(2,t,nullptr);c->RSSetViewports(1,&vp);c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->VSSetShader(vs.Get(),nullptr,0);c->PSSetShader(ps.Get(),nullptr,0);c->PSSetConstantBuffers(0,1,cb.GetAddressOf());
        c->Draw(3,0);c->OMSetRenderTargets(0,nullptr,nullptr);
    }
    std::vector<unsigned char> read(const Image& i) {
        D3D11_TEXTURE2D_DESC t{};i.texture->GetDesc(&t);t.Usage=D3D11_USAGE_STAGING;t.BindFlags=0;t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> s;d->CreateTexture2D(&t,nullptr,&s);c->CopyResource(s.Get(),i.texture.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        if(FAILED(c->Map(s.Get(),0,D3D11_MAP_READ,0,&m)))throw std::runtime_error("read");
        std::vector<unsigned char> out(t.Width*t.Height*4);
        for(unsigned y=0;y<t.Height;++y)std::memcpy(&out[y*t.Width*4],static_cast<char*>(m.pData)+y*m.RowPitch,t.Width*4);
        c->Unmap(s.Get(),0);return out;
    }
};
struct Error {double mean{},bad{};};
// Mean difference in display steps of 255, and the share of clearly wrong
// pixels, inside a border where the old picture has something to show.
Error compare(const std::vector<unsigned char>& a,const std::vector<unsigned char>& b,unsigned border) {
    Error e;unsigned n=0;
    for(unsigned y=border;y<side-border;++y)for(unsigned x=border;x<side-border;++x) {
        int most=0;
        for(int k=0;k<3;++k) {const int v=std::abs(int(a[(y*side+x)*4+k])-b[(y*side+x)*4+k]);e.mean+=v/3.;most=std::max(most,v);}
        e.bad+=most>32;++n;
    }
    e.mean/=n;e.bad*=100./n;
    return e;
}
vr::Eye eye(float yaw=0,float pitch=0,float roll=0,float x=0,float y=0,float z=0) {
    vr::Eye e;
    const float d=.00872664626f;
    const float cy=std::cos(yaw*d),sy=std::sin(yaw*d),cp=std::cos(pitch*d),sp=std::sin(pitch*d),cr=std::cos(roll*d),sr=std::sin(roll*d);
    const float o[]{cy*sp*cr+sy*cp*sr,sy*cp*cr-cy*sp*sr,cy*cp*sr-sy*sp*cr,cy*cp*cr+sy*sp*sr};
    std::copy_n(o,4,e.orientation);
    e.position[0]=x;e.position[1]=y;e.position[2]=z;
    e.left=-1.05f;e.right=.95f;e.down=-1.02f;e.up=.98f;
    return e;
}
int cost(bool software) {
    side=software?640:2125;
    Bench b(software?D3D_DRIVER_TYPE_WARP:D3D_DRIVER_TYPE_HARDWARE);
    const auto from=eye(3,-4,2,.02f,.01f,-.03f);
    b.render(from,b.color,b.depth,true);
    ComPtr<ID3D11Query> clock,at[6];
    D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
    b.d->CreateQuery(&q,&clock);q.Query=D3D11_QUERY_TIMESTAMP;
    for(auto& t:at)b.d->CreateQuery(&q,&t);
    std::vector<double> keep,move,both,extra,wet;
    const auto solid=b.image(side,side,DXGI_FORMAT_R16_FLOAT);
    for(int i=0;i<40;++i) {
        const auto to=eye(3+.05f*i,-4,2,.02f+.001f*i,.01f,-.03f);
        b.c->Begin(clock.Get());b.c->End(at[0].Get());
        for(int k=0;k<2;++k)b.warp.store(b.c.Get(),b.depth.view.Get(),{side,side},b.kept.target.Get(),b.nearest.target.Get());
        b.c->End(at[1].Get());
        // Take turns, the clock of the card still rises between the two.
        for(int part=0;part<2;++part) {
            for(int k=0;k<8;++k)b.warp.draw(b.c.Get(),b.output.target.Get(),side,side,to,{b.color.view.Get(),b.kept.view.Get(),b.nearest.view.Get(),{side,side},from},(i+part)&1?b.moved.target.Get():nullptr);
            if(!part)b.c->End(at[2].Get());
        }
        b.c->End(at[3].Get());
        // What a picture with water adds: a second depth, and reading it.
        for(int k=0;k<2;++k)b.warp.copy(b.c.Get(),b.depth.view.Get(),{side,side},solid.target.Get());
        b.c->End(at[4].Get());
        for(int k=0;k<8;++k)b.warp.draw(b.c.Get(),b.output.target.Get(),side,side,to,{b.color.view.Get(),b.kept.view.Get(),b.nearest.view.Get(),{side,side},from,solid.view.Get()},b.moved.target.Get());
        b.c->End(at[5].Get());b.c->End(clock.Get());b.c->Flush();
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT f{};UINT64 t[6]{};
        const auto until=GetTickCount64()+500;
        const auto read=[&](ID3D11Query* query,void* to,UINT size) {
            while(b.c->GetData(query,to,size,0)!=S_OK)if(GetTickCount64()>until)return false;else Sleep(1);
            return true;
        };
        if(!read(clock.Get(),&f,sizeof f))return 3;
        for(int k=0;k<6;++k)if(!read(at[k].Get(),&t[k],sizeof t[k]))return 3;
        if(t[2]<=t[0]) {std::puts("The graphics card returned no times.");return 4;}
        if(!f.Disjoint && f.Frequency) {keep.push_back(1000.*double(t[1]-t[0])/double(f.Frequency));for(int k=0;k<2;++k)((i+k)&1?both:move).push_back(250.*double(t[2+k]-t[1+k])/double(f.Frequency));
            extra.push_back(1000.*double(t[4]-t[3])/double(f.Frequency));wet.push_back(250.*double(t[5]-t[4])/double(f.Frequency));}
        Sleep(15);
    }
    if(keep.empty())return 4;
    std::sort(keep.begin(),keep.end());std::sort(move.begin(),move.end());std::sort(both.begin(),both.end());std::sort(extra.begin(),extra.end());std::sort(wet.begin(),wet.end());
    const auto show=[](const char* name,const std::vector<double>& v) {
        std::printf("%s, both eyes. Best %.2f, median %.2f, worst %.2f ms.\n",name,v.front(),v[v.size()/2],v.back());
    };
    std::printf("%u x %u per eye, %zu pairs.\n",side,side,keep.size());
    show("Keep depth",keep);show("Move picture",move);show("Move picture and depth",both);
    show("Keep the depth without water",extra);show("Move picture and the depth without water",wet);
    return 0;
}
}
int main(int argc,char** argv) try {
    if(argc>1 && !std::strcmp(argv[1],"--cost"))return cost(argc>2 && !std::strcmp(argv[2],"--warp"));
    if(!vr::test::software(std::min(argc,2),argv))return 77;
    Bench b;
    const auto from=eye(3,-4,2,.02f,.01f,-.03f);
    b.render(from,b.color,b.depth,true);
    if(!b.warp.store(b.c.Get(),b.depth.view.Get(),{side,side},b.kept.target.Get(),b.nearest.target.Get()))return 2;
    const auto old=b.read(b.color);
    const auto warp=[&](const vr::Eye& to) {
        const float clear[]{1,0,1,1};b.c->ClearRenderTargetView(b.output.target.Get(),clear);
        if(!b.warp.draw(b.c.Get(),b.output.target.Get(),side,side,to,{b.color.view.Get(),b.kept.view.Get(),b.nearest.view.Get(),{side,side},from}))
            throw std::runtime_error("warp");
        return b.read(b.output);
    };
    int failed=0;
    const auto need=[&](bool ok,const char* what) {if(!ok) {std::printf("FAIL: %s\n",what);++failed;}};
    // The same pose gives the same picture, bit for bit.
    need(warp(from)==old,"unchanged pose");
    struct Case {const char* name;vr::Eye to;unsigned border;double mean,bad;};
    const Case cases[]{
        {"turn 0.5 deg",eye(3.5f,-4,2,.02f,.01f,-.03f),16,.8,.55},
        {"turn 3 deg",eye(6,-4,2,.02f,.01f,-.03f),48,1.,.9},
        {"look up 2, tilt 2 deg",eye(3,-2,4,.02f,.01f,-.03f),48,1.05,.95},
        {"1 cm right",eye(3,-4,2,.03f,.01f,-.03f),24,.7,.6},
        {"3 cm right",eye(3,-4,2,.05f,.01f,-.03f),40,.95,.95},
        {"5 cm left",eye(3,-4,2,-.03f,.01f,-.03f),56,1.5,1.6},
        {"5 cm forward",eye(3,-4,2,.02f,.01f,-.08f),56,.95,.95},
        {"3 cm up",eye(3,-4,2,.02f,.04f,-.03f),40,.85,.7},
        {"turn 4 deg and 3 cm",eye(7,-5,2,.05f,.02f,-.03f),64,1.6,1.5},
    };
    for(const auto& k:cases) {
        b.render(k.to,b.truth,b.unused,true);
        const auto truth=b.read(b.truth);
        const auto got=warp(k.to);
        const auto e=compare(got,truth,k.border),still=compare(old,truth,k.border);
        std::printf("%-24s warped %.2f steps, %.2f%% wrong. Without %.2f, %.2f%%.\n",k.name,e.mean,e.bad,still.mean,still.bad);
        if(argc>2) {
            std::vector<unsigned char> pic(side*side*3);
            for(size_t i=0;i<side*side;++i)for(int c=0;c<3;++c)pic[i*3+c]=(unsigned char)std::min(255,4*std::abs(int(got[i*4+c])-truth[i*4+c]));
            FILE* f{};if(!fopen_s(&f,(std::string(argv[2])+std::to_string(&k-cases)+".ppm").c_str(),"wb") && f) {
                std::fprintf(f,"P6 %u %u 255\n",side,side);std::fwrite(pic.data(),1,pic.size(),f);std::fclose(f);}
        }
        need(e.mean<k.mean && e.bad<k.bad && e.mean<still.mean*.6 && e.bad<still.bad*.6,k.name);
    }
    {
        // The thin dark pole stays one pole of its own width and lands
        // where it belongs. Count it along rows that show it on the wall.
        const auto to=eye(3,-4,2,.05f,.01f,-.03f);
        b.render(to,b.truth,b.unused,true);
        const auto truth=b.read(b.truth),got=warp(to);
        double most=0,shift=0;unsigned rows=0,parts=0;
        for(unsigned y=side*40/100;y<side*60/100;++y) {
            double n[2]{},at[2]{};unsigned runs=0;bool in=false;
            for(unsigned x=8;x<side/2;++x)for(int k=0;k<2;++k) {
                const auto& p=k?got:truth;
                const bool dark=p[(y*side+x)*4]<70 && p[(y*side+x)*4+2]<70;
                n[k]+=dark;at[k]+=dark*double(x);
                if(k) {runs+=dark && !in;in=dark;}
            }
            if(!n[0])continue;
            ++rows;parts=std::max(parts,runs);
            most=std::max(most,std::abs(n[1]-n[0]));
            shift=std::max(shift,n[1]?std::abs(at[1]/n[1]-at[0]/n[0]):99);
        }
        std::printf("Thin pole over %u rows, width off by at most %.0f px, place by %.2f px, %u parts.\n",rows,most,shift,parts);
        need(rows>100 && most<=2 && shift<1.5 && parts==1,"thin pole");
    }
    {
        // Sky only, straight up. Walking about must not move it.
        const auto a=eye(0,75,0),to=eye(0,75,0,.05f,.03f,.04f);
        b.render(a,b.color,b.depth,false);
        b.warp.store(b.c.Get(),b.depth.view.Get(),{side,side},b.kept.target.Get(),b.nearest.target.Get());
        b.warp.draw(b.c.Get(),b.output.target.Get(),side,side,to,{b.color.view.Get(),b.kept.view.Get(),b.nearest.view.Get(),{side,side},a});
        need(compare(b.read(b.output),b.read(b.color),side/4).mean<.05,"sky does not move");
    }
    {
        // A turn far past the old picture ends in a soft dark border.
        const auto a=eye(),to=eye(-20,0);
        b.render(a,b.color,b.depth,true);
        b.warp.store(b.c.Get(),b.depth.view.Get(),{side,side},b.kept.target.Get(),b.nearest.target.Get());
        b.warp.draw(b.c.Get(),b.output.target.Get(),side,side,to,{b.color.view.Get(),b.kept.view.Get(),b.nearest.view.Get(),{side,side},a});
        b.render(to,b.truth,b.unused,true);
        const auto got=b.read(b.output),truth=b.read(b.truth);
        const unsigned y=side*30/100;
        unsigned black=0,ramp=0,late=0;double jump=0,before=1;
        for(unsigned x=side/2;x<side;++x) {
            const int v=got[(y*side+x)*4+2],t=truth[(y*side+x)*4+2];
            black+=v==0;ramp+=v>4 && v<t*8/10;
            const double share=t>40?double(v)/t:before;
            jump=std::max(jump,before-share);before=share;
            late+=black && v>0;
        }
        std::printf("Edge of the old picture, %u black, %u fading, largest step %.2f.\n",black,ramp,jump);
        need(black>20 && ramp>=4 && !late && jump<.4,"soft edge");
        need(black<side*30/100,"edge is not too wide");
    }
    {
        // The depth that goes with the moved picture.
        const auto to=eye(4,-4,2,.04f,.01f,-.03f);
        b.render(from,b.color,b.depth,true);
        b.warp.store(b.c.Get(),b.depth.view.Get(),{side,side},b.kept.target.Get(),b.nearest.target.Get());
        b.render(to,b.truth,b.unused,true);
        const auto values=[&](const Image& i) {
            const auto raw=b.read(i);std::vector<float> v(raw.size()/4);std::memcpy(v.data(),raw.data(),raw.size());return v;
        };
        const auto truth=values(b.unused),still=values(b.depth);
        b.warp.draw(b.c.Get(),b.output.target.Get(),side,side,to,{b.color.view.Get(),b.kept.view.Get(),b.nearest.view.Get(),{side,side},from},b.moved.target.Get());
        const auto got=values(b.moved);
        unsigned wrong=0,before=0,n=0;
        for(unsigned y=32;y<side-32;++y)for(unsigned x=32;x<side-32;++x) {
            const float t=truth[y*side+x];
            const auto off=[&](float v){return std::abs(v-t)>.02f*t+1e-5f;};
            ++n;wrong+=off(got[y*side+x]);before+=off(still[y*side+x]);
        }
        const auto away=eye(-17,-4,2,.02f,.01f,-.03f);
        b.warp.draw(b.c.Get(),b.output.target.Get(),side,side,away,{b.color.view.Get(),b.kept.view.Get(),b.nearest.view.Get(),{side,side},from},b.moved.target.Get());
        const auto edge=values(b.moved);
        const auto picture=b.read(b.output);
        unsigned unknown=0,mistaken=0;
        for(size_t i=0;i<edge.size();++i) {const bool gone=!picture[4*i] && !picture[4*i+1] && !picture[4*i+2];unknown+=edge[i]<0;mistaken+=edge[i]<0 && !gone;}
        std::printf("Moved depth, %.2f%% off by 2%%. Unmoved %.2f%%. Past the edge %u unknown.\n",100.*wrong/n,100.*before/n,unknown);
        need(wrong*100<n*1.5 && before>3*wrong && unknown>side && !mistaken,"depth of the moved picture");
    }
    {
        vr::EyeWarp::Constants k{};
        auto away=eye(0,0,0,2);auto odd=eye();odd.orientation[3]=std::nanf("");
        need(!vr::EyeWarp::constants(away,side,side,eye(),{side,side},k),"a jump is refused");
        need(!vr::EyeWarp::constants(odd,side,side,eye(),{side,side},k),"a broken pose is refused");
    }
    if(failed)return 1;
    std::printf("PASS: eye warp.\n");
    return 0;
} catch(const std::exception& e) {
    std::printf("FAIL: %s\n",e.what());
    return 3;
}
