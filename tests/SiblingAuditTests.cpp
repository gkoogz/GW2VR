#include "SiblingAudit.h"
#include "TestDevice.h"
#include <vector>

using namespace vr;
using namespace vr::audit::motion;
namespace {
void expect(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}

// Odd sizes cover clipped tiles. More than 64 tile rows forces multiple
// rows per strip, and separated changes exercise the empty X gap.
constexpr UINT w=639,h=1109,nx=(w+15)/16,ny=(h+15)/16;
using G=SiblingGPU;
void check(bool warp) {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> c;
    expect(test::create(warp,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,&device,&c),"device");
    expect(warp || test::hardware(device.Get()),"hardware");
    G gpu;
    expect(!gpu.prepare(device.Get(),4096,4096,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB),"size cap");
    expect(gpu.prepare(device.Get(),w,h,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB),"prepare");
    SiblingRow results[4]{};
    auto submit=[&](UINT id,UINT side,UINT normal) {
        SiblingRow r{};r.pair=id;r.side=side;r.width=w;r.height=h;r.normals=normal;
        return gpu.submit(c.Get(),r);
    };
    std::vector<UINT> pixels(w*h);
    auto upload=[&](G::Bank& bank,unsigned channel) {
        c->UpdateSubresource(bank.map[channel].tex.Get(),0,nullptr,pixels.data(),4*w,0);
    };
    for(auto* bank:{&gpu.parent[0],&gpu.parent[1],&gpu.child})
        for(UINT k=0;k<G::Channels;++k)upload(*bank,k);
    // An unrelated shader view must survive every dispatch.
    auto* held=gpu.parent[1].map[G::RecoveredZ].view.Get();
    c->CSSetShaderResources(80,1,&held);
    expect(submit(0,0,1),"identical");
    auto pixel=[&](G::Bank& bank,UINT channel,UINT x,UINT y,UINT value) {
        pixels[y*w+x]=value;
        upload(bank,channel);
        pixels[y*w+x]=0;
    };
    pixel(gpu.child,G::Material,0,0,0x01000000); // alpha alone matters
    pixel(gpu.child,G::NativeZ,w-1,16,0x80000000); // -0 versus +0
    pixel(gpu.child,G::Normal,w/2,h-1,1);
    pixel(gpu.child,G::Owner,3*w/4,2*h/3,7);
    pixel(gpu.child,G::RecoveredZ,w/2,h/2,0x7fc00000);
    pixel(gpu.child,G::Recovered,w/2,h/2,1);
    pixel(gpu.child,G::Lit,w/2,h/2,1);
    expect(submit(1,0,1),"changed");
    expect(submit(2,0,0),"without directions");
    for(UINT k=0;k<G::Channels;++k)
        expect(gpu.parent[1].map[k].copy(c.Get(),gpu.child.map[k].tex.Get()),"right copy");
    pixel(gpu.parent[1],G::Owner,3*w/4,2*h/3,9); // changed address, unchanged winner predicate
    pixel(gpu.parent[1],G::Lit,w/2,h/2,2);
    expect(submit(3,1,1),"other eye");
    expect(!submit(4,0,1),"bounded ring");
    ComPtr<ID3D11ShaderResourceView> restored;
    c->CSGetShaderResources(80,1,&restored);
    expect(restored.Get()==held,"CS state");
    c->Flush();
    UINT received=0;
    const auto deadline=GetTickCount64()+10000;
    while(received!=4 && GetTickCount64()<deadline) {
        gpu.poll(c.Get(),[&](auto& r) {
            if(r.result==SiblingRow::Compared && r.pair<4) {
                results[r.pair]=r;
                ++received;
            }
        });
        if(received!=4)Sleep(1);
    }
    expect(received==4,"nonblocking polls");
    for(UINT i=0;i<4;++i)expect(results[i].result==SiblingRow::Compared,"missing row");
    for(auto v:results[0].counts)expect(!v,"identical count");
    for(UINT id:{1u,2u}) {
        const auto* a=results[id].counts;
        expect(a[0]==1 && a[1]==1 && a[2]==(id==1) && a[3]==4-id && a[8]==4-id,"native counts");
        for(UINT k:{4,5,6,7,11,12,13,14})expect(a[k]==1,"remote changes");
        UINT committed=0,shaded=0,strips=0,post=0,ring=0,ringTiles=0;
        for(UINT strip=0;strip<64;++strip) {
            UINT left=w,right=0;
            const UINT y0=strip*ny/64,y1=(strip+1)*ny/64;
            for(UINT y=y0;y<y1;++y)for(UINT x=0;x<nx;++x) {
                const auto overlaps=[&](int radius) {
                    const auto at=[&](int tx,int ty) {
                        return std::abs(int(x)-tx)<=radius && std::abs(int(y)-ty)<=radius;
                    };
                    return at(0,0) || at(nx-1,1) || (id==1 && at((w/2)/16,ny-1));
                };
                const UINT area=std::min(16u,w-16*x)*std::min(16u,h-16*y);
                const auto after=[&](int radius) {
                    const auto at=[&](int tx,int ty) {
                        return std::abs(int(x)-tx)<=radius && std::abs(int(y)-ty)<=radius;
                    };
                    return at(0,0) || at((w/2)/16,(h/2)/16) || at((3*w/4)/16,(2*h/3)/16) ||
                           (id==1 && at((w/2)/16,ny-1));
                };
                if(after(0))post+=area;
                if(after(1)){ring+=area;++ringTiles;}
                if(overlaps(4))committed+=area;
                if(overlaps(6)) {
                    shaded+=area;
                    left=std::min(left,x*16);right=std::max(right,std::min(w,16*(x+1)));
                }
            }
            if(right)strips+=(right-left)*(std::min(h,y1*16)-y0*16);
        }
        expect(a[9]==committed && a[10]==shaded && a[15]==strips,"guard, halo or strips");
        expect(a[16]==5-id && a[17]==post && a[18]==ringTiles && a[19]==ring && !a[20],
               "post-recovery mask or 1-ring");
    }
    for(UINT k=0;k<21;++k)
        expect(results[3].counts[k]==UINT(k==4 || k==7 || k==12 || k==13 || k==20),"independent eye");
    expect(SUCCEEDED(device->GetDeviceRemovedReason()),"device removed");
}
}
int main(int argc,char** argv) {
    try {
        check(test::software(argc,argv));
        std::puts("Sibling coverage counts and strip areas passed.");
        return 0;
    } catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
}
