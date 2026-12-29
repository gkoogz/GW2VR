// Offline transport cost from two *already packed* 1.5 MiB constant pages.
// UniformTransitTests [--cpu [rounds]]  checks the packet without a D3D device.
// UniformTransitTests --gpu [rounds]    adds hardware timings and full CB checks.
// No capture, deduplication, changes of page size or in-flight leases are timed.
// The GPU interval through first use includes the same full CB copy in both arms.
// Driver upload scheduling varies. Never add CPU and GPU times to estimate FPS.
#include <d3d11_1.h>
#include "PageTraffic.h"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <emmintrin.h>
#include <intrin.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;
using Buffer=ComPtr<ID3D11Buffer>;
using ReadView=ComPtr<ID3D11ShaderResourceView>;
using WriteView=ComPtr<ID3D11UnorderedAccessView>;
using Kernel=ComPtr<ID3D11ComputeShader>;
using Query=ComPtr<ID3D11Query>;
using Words=std::vector<UINT>;
using Clock=std::chrono::steady_clock;
constexpr UINT bytes=1536*1024,rows=bytes/16,groups=rows/32;
constexpr UINT header=groups*8; // payload offset (bytes), then densely packed uint4 values
static_assert(bytes%65536==0 && rows%64==0 && sizeof(UINT)==4);

void require(bool condition,const char* what) {
    if(!condition)throw std::runtime_error(what);
}
void check(HRESULT hr,const char* what) {
    if(FAILED(hr)) {
        std::fprintf(stderr,"HRESULT %08x: ",unsigned(hr));
        throw std::runtime_error(what);
    }
}
double elapsed(Clock::time_point start) {
    return std::chrono::duration<double,std::micro>(Clock::now()-start).count();
}

// One bit per 16-byte row. Both packs narrow only equality results (-1 or 0).
// A floating-point comparison here would lose signed zero and NaN payloads.
inline UINT dirty4(const UINT* a,const UINT* b) {
    auto equal=[&](UINT i) {
        return _mm_cmpeq_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(a+i)),
                               _mm_loadu_si128(reinterpret_cast<const __m128i*>(b+i)));
    };
    const auto lanes=_mm_packs_epi16(_mm_packs_epi32(equal(0),equal(4)),
                                     _mm_packs_epi32(equal(8),equal(12)));
    const auto same=_mm_cmpeq_epi32(lanes,_mm_set1_epi32(-1));
    return UINT(_mm_movemask_ps(_mm_castsi128_ps(same)))^15u;
}

// Store a prefix and a 32-bit dirty mask for each group. Thus a GPU thread
// can find its row without a full offset table or a second scan dispatch.
__declspec(noinline) UINT pack(const Words& prior,const Words& next,Words& packet) {
    UINT n=0;
    for(UINT g=0;g<groups;++g) {
        const auto* a=prior.data()+g*128;
        const auto* b=next.data()+g*128;
        UINT mask=0;
        for(UINT i=0;i<32;i+=4)mask|=dirty4(a+i*4,b+i*4)<<i;
        packet[g*2]=n;
        packet[g*2+1]=mask;
        auto* out=packet.data()+header/4+n*4;
        if(mask==~0u) {
            std::memcpy(out,b,512);n+=32;
        } else while(mask) {
            unsigned long bit;
            _BitScanForward(&bit,mask);
            _mm_storeu_si128(reinterpret_cast<__m128i*>(out),
                             _mm_loadu_si128(reinterpret_cast<const __m128i*>(b+4*bit)));
            mask&=mask-1;
            ++n;out+=4;
        }
    }
    return header+16*n;
}

// Independent scalar verification of changed addresses, prefix and payload.
void validate(const Words& prior,const Words& next,const Words& packet,UINT length) {
    UINT n=0;
    for(UINT i=0;i<rows;++i) {
        const auto h=(i/32)*2;
        if(i%32==0)require(packet[h]==n,"wrong prefix");
        const auto* src=prior.data()+4*i;
        const auto* dst=next.data()+4*i;
        const bool changed=(packet[h+1]&(1u<<(i%32)))!=0;
        require(changed==(std::memcmp(src,dst,16)!=0),"wrong changed-row bit");
        if(changed) {
            require(header+16*(n+1)<=length,"short payload");
            src=packet.data()+header/4+n*4;
            ++n;
        }
        require(std::memcmp(src,dst,16)==0,"wrong reconstructed row");
    }
    require(header+16*n==length,"wrong packet length");
}

UINT randomWord(UINT& state) {
    state^=state<<13;state^=state>>17;state^=state<<5;
    return state;
}
struct Pages {
    Words old=Words(bytes/4),fresh,order=Words(rows),packet=Words((bytes+header)/4);
    Pages() {
        UINT seed=0x74a0c53u;
        for(UINT i=0;i<bytes/4;++i)old[i]=randomWord(seed);
        for(UINT i=0;i<rows;++i) {
            order[i]=i;
            const UINT j=randomWord(seed)%(i+1);
            std::swap(order[i],order[j]);
        }
        // Deliberate bit-pattern hazards, including 31/32 and final boundaries.
        old[0]=0;old[31*4+1]=0x7fc01234u;old[32*4+2]=0x80000000u;old.back()=1;
        fresh=old;
        fresh[0]^=0x80000000u;fresh[31*4+1]^=1;fresh[32*4+2]=0;fresh.back()=0;
        const auto length=pack(old,fresh,packet);
        require(length==header+64,"boundary or float bits lost");
        validate(old,fresh,packet,length);
    }
    UINT generate(UINT percent,bool scattered) {
        fresh=old;
        const UINT n=(rows*percent+50)/100;
        const UINT start=(rows-n)*3/7;
        UINT seed=0x95a5b7u;
        for(UINT j=0;j<n;++j) {
            const auto i=scattered?order[j]:start+j;
            // Include one-bit changes in every lane and multi-word updates.
            fresh[i*4+(i%4)]^=1u<<((i/4)%32);
            if(j%3==0)fresh[i*4+((i+1)%4)]^=randomWord(seed);
        }
        return n;
    }
};

struct Timing {
    double issue{},beforeUse{},throughUse{};
};

class Device {
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext1> c;
    struct Page {Buffer raw;ReadView src;WriteView dst;};
    Page previous,next;
    Buffer upload,sink,readback,rangeBase;
    ReadView packet;
    WriteView witness;
    Kernel apply,consume;
    Query interval,stamps[3];

    Buffer make(UINT size,UINT flags,bool raw=false,const void* init=nullptr,
                D3D11_USAGE usage=D3D11_USAGE_DEFAULT) {
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth=size;desc.BindFlags=flags;desc.Usage=usage;
        if(raw)desc.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
        if(usage==D3D11_USAGE_STAGING)desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        D3D11_SUBRESOURCE_DATA data{init,0,0};
        Buffer result;
        check(d->CreateBuffer(&desc,init?&data:nullptr,&result),"CreateBuffer");
        return result;
    }
    ReadView view(const Buffer& buffer,UINT size) {
        D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
        desc.Format=DXGI_FORMAT_R32_TYPELESS;
        desc.ViewDimension=D3D11_SRV_DIMENSION_BUFFEREX;
        desc.BufferEx.NumElements=size/4;
        desc.BufferEx.Flags=D3D11_BUFFEREX_SRV_FLAG_RAW;
        ReadView result;
        check(d->CreateShaderResourceView(buffer.Get(),&desc,&result),"raw SRV");
        return result;
    }
    WriteView output(const Buffer& buffer) {
        D3D11_UNORDERED_ACCESS_VIEW_DESC desc{};
        desc.Format=DXGI_FORMAT_R32_TYPELESS;
        desc.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
        desc.Buffer.NumElements=bytes/4;
        desc.Buffer.Flags=D3D11_BUFFER_UAV_FLAG_RAW;
        WriteView result;
        check(d->CreateUnorderedAccessView(buffer.Get(),&desc,&result),"raw UAV");
        return result;
    }
    Page page(const UINT* initial) {
        auto raw=make(bytes,D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS,true,initial);
        return {raw,view(raw,bytes),output(raw)};
    }
    Kernel shader(const char* source) {
        ComPtr<ID3DBlob> code,error;
        const auto hr=D3DCompile(source,std::strlen(source),"UniformTransit",nullptr,nullptr,"main","cs_5_0",
                        D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error);
        if(FAILED(hr) && error)std::fputs(static_cast<const char*>(error->GetBufferPointer()),stderr);
        check(hr,"compile CS");
        Kernel result;
        check(d->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&result),"create CS");
        return result;
    }
    template<class T>T wait(ID3D11Query* q) {
        T result{};
        const auto limit=GetTickCount64()+10000;
        for(;;) {
            const auto hr=c->GetData(q,&result,sizeof result,0);
            if(hr==S_OK)return result;
            require(hr==S_FALSE && GetTickCount64()<limit,"GPU timestamp timeout or failure");
            SwitchToThread();
        }
    }
    void compare(const Buffer& buffer,const Words& expected,const char* what) {
        c->CopyResource(readback.Get(),buffer.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(c->Map(readback.Get(),0,D3D11_MAP_READ,0,&mapped),"readback map");
        const auto* words=static_cast<const UINT*>(mapped.pData);
        UINT i=0;
        while(i<bytes/4 && words[i]==expected[i])++i;
        if(i!=bytes/4)std::fprintf(stderr,"%s word %u: %08x expected %08x\n",what,i,words[i],expected[i]);
        c->Unmap(readback.Get(),0);
        require(i==bytes/4,what);
    }
    // Also exercise all 24 legal 64 KiB CB ranges. This work is untimed.
    void verify(const Buffer& cb,const Words& expected,bool delta) {
        if(delta)compare(next.raw,expected,"decoded UAV");
        compare(cb,expected,"final CB");
        compare(sink,expected,"first-use copy");
        // The previous copy already held the correct answer. Poison it so
        // missing bindings or a skipped range dispatch cannot pass on stale data.
        const UINT poison[4]{0xabcd1234u,0xabcd1234u,0xabcd1234u,0xabcd1234u};
        c->ClearUnorderedAccessViewUint(witness.Get(),poison);
        c->CSSetShader(consume.Get(),nullptr,0);
        c->CSSetUnorderedAccessViews(0,1,witness.GetAddressOf(),nullptr);
        c->CSSetConstantBuffers(1,1,rangeBase.GetAddressOf());
        constexpr UINT count=4096;
        for(UINT first=0;first<rows;first+=count) {
            const UINT offsets[4]{first};
            c->UpdateSubresource(rangeBase.Get(),0,nullptr,offsets,0,0);
            c->CSSetConstantBuffers1(0,1,cb.GetAddressOf(),&first,&count);
            c->Dispatch(count/64,1,1);
        }
        c->ClearState();
        compare(sink,expected,"offset-bound CB");
    }
    // The two raw pages and the upload buffer are persistent. Only the
    // populated prefix of the DEFAULT upload buffer crosses the API.
    Buffer reconstruct(const Words& data,UINT length) {
        Buffer cb=make(bytes,D3D11_BIND_CONSTANT_BUFFER);
        const D3D11_BOX region{0,0,0,length,1,1};
        c->UpdateSubresource(upload.Get(),0,&region,data.data(),0,0);
        ID3D11ShaderResourceView* inputs[]{previous.src.Get(),packet.Get()};
        c->CSSetShaderResources(0,2,inputs);
        c->CSSetUnorderedAccessViews(0,1,next.dst.GetAddressOf(),nullptr);
        c->CSSetShader(apply.Get(),nullptr,0);
        c->Dispatch(rows/64,1,1);
        ID3D11ShaderResourceView* empty[2]{};
        ID3D11UnorderedAccessView* none=nullptr;
        c->CSSetShaderResources(0,2,empty);
        c->CSSetUnorderedAccessViews(0,1,&none,nullptr);
        c->CSSetShader(nullptr,nullptr,0);
        c->CopyResource(cb.Get(),next.raw.Get());
        return cb;
    }
public:
    void init() {
        ComPtr<ID3D11DeviceContext> context;
        D3D_FEATURE_LEVEL feature{};
        check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,
                                D3D11_SDK_VERSION,&d,&feature,&context),"hardware device");
        require(feature>=D3D_FEATURE_LEVEL_11_0,"requires compute shader model 5");
        check(context.As(&c),"D3D11.1 immediate context");
        D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
        check(d->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS,&options,sizeof options),"CB options");
        require(options.ConstantBufferOffsetting!=FALSE,"requires CB offsetting");
        apply=shader(R"(
ByteAddressBuffer priorPage : register(t0);
ByteAddressBuffer deltaBytes : register(t1);
RWByteAddressBuffer target : register(u0);
[numthreads(64,1,1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint i=id.x;
    uint2 entry=deltaBytes.Load2((i>>5)*8);
    uint bit=1u<<(i&31u);
    uint4 row;
    [branch] if((entry.y&bit)!=0u) {
        uint offset=entry.x+countbits(entry.y&(bit-1u));
        uint pageSize;
        priorPage.GetDimensions(pageSize);
        row=deltaBytes.Load4((pageSize>>6)+offset*16);
    } else row=priorPage.Load4(i*16);
    target.Store4(i*16,row);
}
)");
        consume=shader(R"(
cbuffer Constants : register(b0) {uint4 registers[4096];}
cbuffer Position : register(b1) {uint first;}
RWByteAddressBuffer dest : register(u0);
[numthreads(64,1,1)]
void main(uint3 id : SV_DispatchThreadID) {
    dest.Store4((first+id.x)*16,registers[id.x]);
}
)");
        upload=make(bytes+header,D3D11_BIND_SHADER_RESOURCE,true);
        packet=view(upload,bytes+header);
        sink=make(bytes,D3D11_BIND_UNORDERED_ACCESS,true);
        witness=output(sink);
        rangeBase=make(16,D3D11_BIND_CONSTANT_BUFFER);
        readback=make(bytes,0,false,nullptr,D3D11_USAGE_STAGING);
        D3D11_QUERY_DESC desc{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
        check(d->CreateQuery(&desc,&interval),"timestamp interval");
        desc.Query=D3D11_QUERY_TIMESTAMP;
        for(auto& q:stamps)check(d->CreateQuery(&desc,&q),"timestamp");
    }
    void reset(const Words& start) {
        previous=page(start.data());
        next=page(nullptr);
    }
    Timing sample(bool delta,const Words& expected,const Words& data,UINT length,bool validateAll) {
        for(int retry=0;retry<4;++retry) {
            c->Begin(interval.Get());
            c->End(stamps[0].Get());
            const auto start=Clock::now();
            // Match ConstantPage::upload. No existing CB is mutated or reused.
            auto cb=delta?reconstruct(data,length):
                make(bytes,D3D11_BIND_CONSTANT_BUFFER,false,expected.data(),D3D11_USAGE_IMMUTABLE);
            const double issue=elapsed(start);
            c->End(stamps[1].Get());
            c->CopyResource(sink.Get(),cb.Get()); // force an actual read of even deferred uploads
            c->End(stamps[2].Get());
            c->End(interval.Get());
            const auto window=wait<D3D11_QUERY_DATA_TIMESTAMP_DISJOINT>(interval.Get());
            if(window.Disjoint || !window.Frequency)continue;
            const auto a=wait<UINT64>(stamps[0].Get()),b=wait<UINT64>(stamps[1].Get()),
                       end=wait<UINT64>(stamps[2].Get());
            require(a<=b && b<=end,"reversed timestamps");
            if(validateAll)verify(cb,expected,delta);
            if(delta)std::swap(previous,next);
            const double scale=1.e6/double(window.Frequency);
            return {issue,double(b-a)*scale,double(end-a)*scale};
        }
        throw std::runtime_error("repeated disjoint timestamps");
    }
};

struct Samples {
    std::vector<double> packUs,issue,cpu,gpu,used;
    void record(double packing,Timing t) {
        packUs.push_back(packing);
        issue.push_back(t.issue);
        cpu.push_back(packing+t.issue);
        gpu.push_back(t.beforeUse);
        used.push_back(t.throughUse);
    }
    static double median(std::vector<double> v) {
        std::sort(v.begin(),v.end());
        return .5*(v[(v.size()-1)/2]+v[v.size()/2]);
    }
};
void run(Pages& p,Device* gpu,unsigned rounds,UINT pct,bool scattered) {
    const UINT dirty=p.generate(pct,scattered);
    const UINT length=header+dirty*16;
    // Check the motion host's scalar accounting against the SIMD packet.
    {
        const auto copy=[](const Words& v) {
            auto* raw=reinterpret_cast<const uint8_t*>(v.data());
            return std::vector<uint8_t>(raw,raw+v.size()*sizeof(UINT));
        };
        auto a=copy(p.old),b=copy(p.fresh);
        const auto m=vr::audit::changedRows(a,b);
        require(m.dirty==dirty && m.packet()==length && m.identical==(dirty==0) &&
                (scattered || m.spans==unsigned(dirty>0)),"traffic classification");
        a.resize(48);
        b=a;b.resize(64);
        require(vr::audit::changedRows(a,b).dirty==1 && !vr::audit::changedRows(b,a).identical &&
                vr::audit::changedRows(b,a).dirty==0 && vr::audit::changedRows({},a).dirty==3,
                "variable length prefix");
    }
    // memcmp is a separate control for the 0% whole-page reuse opportunity.
    // Neither timed transport arm gets a free no-change shortcut.
    if(gpu)gpu->reset(p.old);
    Samples direct,delta;
    std::vector<double> same;
    // Alternating directions exercise the result as the next GPU input.
    // AB BA BA AB balances both order and direction every four samples.
    for(unsigned r=0;r<rounds+4;++r) {
        const bool forward=(r%2)==0,warm=r<4;
        const Words& a=forward?p.old:p.fresh;
        const Words& b=forward?p.fresh:p.old;
        const auto before=Clock::now();
        const bool equal=std::memcmp(a.data(),b.data(),bytes)==0;
        const auto equalityUs=elapsed(before);
        require(equal==(dirty==0),"whole-page equality mismatch");
        if(!warm)same.push_back(equalityUs);
        auto baseline=[&] {
            if(!gpu)return;
            const auto t=gpu->sample(false,b,p.packet,length,r<2 || r==rounds+3);
            if(!warm)direct.record(0,t);
        };
        auto compact=[&] {
            const auto start=Clock::now();
            const auto amount=pack(a,b,p.packet);
            const auto packing=elapsed(start);
            require(amount==length,"unexpected changed count");
            Timing t{};
            if(gpu)t=gpu->sample(true,b,p.packet,length,r<2 || r==rounds+3);
            if(warm || r==rounds+3)validate(a,b,p.packet,amount);
            if(!warm)delta.record(packing,t);
        };
        if(r%4==1 || r%4==2) {compact();baseline();}
        else {baseline();compact();}
    }
    auto emit=[&](const char* method,UINT transfer,const Samples& s) {
        std::printf("%s,%u,%u,%u,%s,%u,%u,%.3f,%.3f",scattered?"scattered":"clustered",
            pct,dirty,bytes,method,transfer,rounds,Samples::median(same),Samples::median(s.packUs));
        if(gpu)std::printf(",%.3f,%.3f,%.3f,%.3f\n",Samples::median(s.issue),
            Samples::median(s.cpu),Samples::median(s.gpu),Samples::median(s.used));
        else std::puts(",,,,");
    };
    if(gpu)emit("immutable",bytes,direct);
    emit(gpu?"delta":"cpu_check",length,delta);
}
} // namespace

int main(int argc,char** argv) try {
    const bool hardware=argc>=2 && std::strcmp(argv[1],"--gpu")==0;
    require(argc<=3 && (argc==1 || hardware || std::strcmp(argv[1],"--cpu")==0),
            "Usage: UniformTransitTests [--cpu|--gpu [rounds]]");
    unsigned rounds=hardware?20:1;
    if(argc==3) {
        char* end=nullptr;
        rounds=std::strtoul(argv[2],&end,10);
        require(*end=='\0' && rounds>0 && rounds<=1000,"rounds must be 1..1000");
    }
    Device device;
    if(hardware)device.init();
    Pages p;
    std::puts("distribution,percent,dirty_rows,page_bytes,method,upload_bytes,rounds,memcmp_p50_us,"
              "pack_p50_us,issue_p50_us,cpu_total_p50_us,gpu_before_use_p50_us,gpu_through_copy_p50_us");
    for(bool scattered:{false,true})
        for(UINT pct:{0u,1u,10u,25u,50u,100u})run(p,hardware?&device:nullptr,rounds,pct,scattered);
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"UniformTransitTests: %s\n",e.what());
    return 1;
}
