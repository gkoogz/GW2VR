// Exercise the production path, including the byte ranges offered to a
// real D3D11 context. All inputs here are made locally, with no game.
#include "AnimationFrame.h"
#include "JointReadback.h"
#include "VertexInput.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <thread>
using namespace vr;
using Microsoft::WRL::ComPtr;
namespace {
void require(bool success,const char* problem) {
    if(!success)throw std::runtime_error(problem);
}
using Key=std::shared_ptr<JointCertificate>;
constexpr unsigned bytes=1039*16;
void shader(Program& p) {
    static constexpr char skin[]=R"(
struct Bone{float4 x,y,z,unused;};
cbuffer Actors:register(b0){float4 prefix[19]; Bone bones[255];}
float4 main(float4 p:POSITION,uint4 ids:BLENDINDICES0,float4 w:BLENDWEIGHT0):SV_Position {
    uint4 j=ids;
    float4 r0=bones[j.x].x*w.x+bones[j.y].x*w.y+bones[j.z].x*w.z+bones[j.w].x*w.w;
    float4 r1=bones[j.x].y*w.x+bones[j.y].y*w.y+bones[j.z].y*w.z+bones[j.w].y*w.w;
    float4 r2=bones[j.x].z*w.x+bones[j.y].z*w.y+bones[j.z].z*w.z+bones[j.w].z*w.w;
    return float4(dot(r0,p),dot(r1,p),dot(r2,p),1);
})";
    ComPtr<ID3DBlob> compiled;
    require(SUCCEEDED(D3DCompile(skin,sizeof(skin)-1,nullptr,nullptr,nullptr,"main","vs_5_0",
        D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&compiled,nullptr)),"Compile test skin");
    require(classifyVertex(compiled->GetBufferPointer(),compiled->GetBufferSize(),
        &p.vertex,&p.projection,&p.joints)==VertexUse::Calibratable,"Classifier rejected test skin");
    // The compiler may omit the final unused padding vector.
    require(p.joints && p.joints.first==19 &&
            (p.joints.rows==bytes/16 || p.joints.rows==bytes/16-1),"Could not prove 12 addressed skin rows");
}
struct Fixture {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    JointReadback reader;
    Snapshot snap;
    Fixture() {
        require(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
            D3D11_SDK_VERSION,&device,nullptr,&ctx)),"No WARP device");
        snap.vs=std::make_shared<Program>();
        shader(*snap.vs);
        snap.stride=16;
        snap.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,4,0,0});
    }
    template<class T> ComPtr<ID3D11Buffer> buffer(const T& data,UINT bind,bool mutableBuffer=false) {
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=sizeof(T);d.BindFlags=bind;
        d.Usage=mutableBuffer?D3D11_USAGE_DEFAULT:D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA input{&data};
        ComPtr<ID3D11Buffer> b;
        require(SUCCEEDED(device->CreateBuffer(&d,&input,&b)),"Fixture buffer");
        return b;
    }
    void complete() {
        // Explicit submission and the wait loop are test-only.
        ctx->Flush();
        const auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(2);
        while(reader.busy() && std::chrono::steady_clock::now()<limit) {
            reader.poll(ctx.Get());
            std::this_thread::yield();
        }
        require(!reader.busy(),"Read did not complete");
    }
    template<class I> void offer(const Key& key,unsigned maxIndex=3,unsigned joint=31,bool moving=false,
                                 unsigned first=16,unsigned capacity=bytes) {
        std::array<uint8_t,80> vertices{};
        // Vertex before the base and unused vertex one must never be visited.
        vertices[4]=vertices[36]=255;vertices[20]=4;vertices[52]=6;vertices[71]=uint8_t(joint);
        std::array<I,4> indices={I(100),I(0),I(2),I(maxIndex)};
        auto v=buffer(vertices,D3D11_BIND_VERTEX_BUFFER,moving);
        auto i=buffer(indices,D3D11_BIND_INDEX_BUFFER);
        reader.offer(ctx.Get(),key,snap,v.Get(),first,64,i.Get(),sizeof(I),3*sizeof(I),sizeof(I),capacity);
    }
};
Key requested() {
    auto key=std::make_shared<JointCertificate>();
    key->request();return key;
}
template<class I> void check(Fixture& f) {
    f.reader.reset();
    auto a=std::make_shared<JointCertificate>(),b=requested();
    f.offer<I>(a);
    require(!a->known() && !f.reader.busy(),"Speculative GPU work");
    a->request();f.offer<I>(a);f.offer<I>(b);
    require(f.reader.busy() && !a->known() && !b->known(),"Read blocked or overwrote pending work");
    f.complete();
    f.offer<I>(b);
    require(!f.reader.busy() && b->needed(),"Second submission on same scene");
    require(!a->needed() && a->row(bytes)==19 && a->bones()==0x80000051u,"Wrong bone set");
    f.reader.scene();f.offer<I>(a);
    require(!f.reader.busy(),"Reread an immutable object");
    f.offer<I>(b,3,2);
    f.complete();
    require(b->bones()==0x55u,"Wrong distinct object");
    auto bad=[&](unsigned index=3,unsigned joint=31,bool moving=false,unsigned first=16,unsigned cap=bytes) {
        auto key=requested();
        f.reader.scene();f.offer<I>(key,index,joint,moving,first,cap);f.complete();
        require(key->known() && !key->row(bytes) && !key->bones(),"Unexpected certificate");
        f.reader.scene();f.offer<I>(key);require(!f.reader.busy(),"Retried a known rejection");
    };
    bad(4);bad(3,32);bad(3,31,true);bad(3,31,false,17);bad(3,31,false,16,bytes-32);
    f.snap.instanceCount=2;bad();f.snap.instanceCount=1;
    f.snap.layout.push_back(f.snap.layout.front());bad();f.snap.layout.pop_back();
    f.snap.layout.front().offset=13;bad();f.snap.layout.front().offset=4;
    auto pending=requested();
    f.reader.scene();f.offer<I>(pending);f.reader.reset();f.complete();
    require(pending->needed(),"Reset published stale results");
    auto next=requested();
    f.offer<I>(next,3,17);f.complete();
    require(next->bones()==0x20051u && pending->needed(),"Reset reused a pending mask");
}
void resident(Fixture& f) {
    f.reader.reset();
    MeshResidency bank;
    std::array<uint8_t,80> vertices{};
    vertices[20]=5;vertices[52]=1;vertices[71]=31;
    const std::array<uint16_t,5> indices={0,0,2,3,1};
    auto v=f.buffer(vertices,D3D11_BIND_VERTEX_BUFFER);
    auto i=f.buffer(indices,D3D11_BIND_INDEX_BUFFER);
    auto other=f.buffer(indices,D3D11_BIND_INDEX_BUFFER);
    auto acquire=[&](Snapshot& d,ID3D11Buffer* ib,unsigned first=2) {
        D3D11_BUFFER_DESC vd{},id{};
        v->GetDesc(&vd);ib->GetDesc(&id);
        return bank.acquire(d,v.Get(),vd,16,64,ib,id,first,2,3);
    };
    auto seed=f.snap;
    bank.start(1,true);
    require(!acquire(seed,i.Get()) && seed.meshRange,"Missing immutable seed");
    auto key=requested();
    f.reader.offer(f.ctx.Get(),key,seed,v.Get(),16,64,i.Get(),2,6,2,bytes);
    f.complete();
    require(key->bones()==0x80000023u && seed.meshRange->jointSet==key->bones(),"Missing range proof");
    JointCertificate next;
    auto visible=f.snap;
    bank.start(2,true);
    require(!acquire(visible,i.Get()),"Unpublished range reused");
    seed.streamedVB=std::make_shared<StreamTicket>();
    seed.streamedVB->state=StreamTicket::done;seed.streamedVB->bytes=80;
    seed.vbOffset=16;seed.vbBytes=64;seed.indices={0,2,3};
    seed.meshRange->publish(seed,v.Get(),seed.streamedVB);
    require(!JointReadback::restore(seed,next,bytes),"Seed carried over before reuse");
    // Leave this mesh out for three whole game scenes.
    for(unsigned scene=3;scene<=6;++scene)bank.start(scene,true);
    require(!acquire(visible,other.Get()) && !acquire(visible,i.Get(),4),"Unrelated index range reused");
    require(acquire(visible,i.Get()) && visible.reuseMesh,"Lost resident key");
    visible.layout.front().offset=8;
    require(!JointReadback::restore(visible,next,bytes) && !next.known(),"Wrong attribute offset");
    visible.layout.front().offset=4;
    visible.vs=std::make_shared<Program>();
    require(!JointReadback::restore(visible,next,bytes),"Restored across an unproved program");
    visible.vs->joints={25,1024};
    require(JointReadback::restore(visible,next,bytes) && next.bones()==key->bones() &&
            next.row(bytes)==25 && !f.reader.busy(),"Reused shader rows or reread the mesh");
    visible.vs->joints={19,64};
    JointCertificate shortPalette;
    require(JointReadback::restore(visible,shortPalette,bytes) && !shortPalette.bones(),
            "Large index was usable on a shorter palette");
    bank.clear();
    bank.start(1,true);
    auto cold=f.snap;
    require(!acquire(cold,i.Get()) && cold.meshRange && !cold.meshRange->jointSet,"Stale masks after reset");
    auto orphan=requested();
    f.reader.scene();
    f.reader.offer(f.ctx.Get(),orphan,cold,v.Get(),16,64,i.Get(),2,6,2,bytes);
    std::weak_ptr<MeshRange> ref=cold.meshRange;
    cold.meshRange.reset();bank.clear();
    require(ref.expired(),"Pending proof pinned a discarded page");
    f.complete();
    require(orphan->known(),"Orphaned handoff stuck");
}
void linkage() {
    auto a=std::make_unique<AnimationFeed>(),b=std::make_unique<AnimationFeed>();
    a->linkJoint(7,*b,true);
    require(!a->jointKeys,"Link without predecessor");
    a->link(7,1);a->linkJoint(7,*b,true);
    require(a->jointKeys && (*a->jointKeys)[7],"Missing initial key");
    const auto first=(*a->jointKeys)[7];first->request();
    b->link(9,7);b->linkJoint(9,*a,false);
    require(b->jointKeys && (*b->jointKeys)[9]==first,"Lost pending result");
    b->unlink(9);
    first->publish({19,1041},5);
    require(!(*b->jointKeys)[9],"Ambiguous draw resurrected its key");
    b->streamed[9]=1;b->link(9,7);b->linkJoint(9,*a,true);
    require(!(*b->jointKeys)[9],"Streamed draw linked to immutable proof");
    b->streamed[9]=0;a->streamed[7]=1;b->linkJoint(9,*a,true);
    require(!(*b->jointKeys)[9],"Linked from a mutable predecessor");
}
} // namespace
int main() try {
    linkage();
    Fixture f;
    check<uint16_t>(f);check<uint32_t>(f);
    resident(f);
    std::puts("Compiled skinning shader and validated nonblocking R16/R32 reads, linkage, cancellation and rejection.");
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"Joint readback: %s\n",e.what());return 1;}
