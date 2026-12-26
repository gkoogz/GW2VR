#include <fcntl.h>
#include <io.h>
// Test rig only. See Rig.h. The worker thread owns every file and its own
// D3D11 device. The thread that calls OpenXR only issues copies and polls a
// query without waiting. The game thread only hands over numbers.
#include "Rig.h"
#include "WalkPan.h"
#include "BodySample.h"
#include "DepthCrop.h"
#include "SightCopy.h"
#include "TakeFiles.h"
#include "LocalFiles.h"
#include "Spans.h"
#include "host/SystemD3D.h"
#include "LiveSwitch.h"
#include <d3d11.h>
#include <dxgi.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace rig {
namespace {
using Microsoft::WRL::ComPtr;
namespace fs=std::filesystem;
constexpr double pi=3.14159265358979323846;
constexpr unsigned poolLimit=24,keepFiles=300;
constexpr size_t fileLimit=1500000,poolBytes=256u<<20;

double nowMs() {
    static const double scale=[]{LARGE_INTEGER f{};QueryPerformanceFrequency(&f);return 1000./double(f.QuadPart);}();
    LARGE_INTEGER t{};
    QueryPerformanceCounter(&t);
    return double(t.QuadPart)*scale;
}

// The attended movement panel can release a pending short capture. It
// never receives a movement command from the recorder. Its optional head
// swing is a deterministic pair of cycles measured from the same click.
std::atomic<double> swingStart{};
vr::LiveSwitch walkSwing{"walk-swing",false};
vr::LiveSwitch walkPan{"walk-pan",false};
// ---- The head. Degrees and metres: yaw pitch roll x y z.
struct Motion { enum Kind { Sweep, Wave, Ease } kind; int axis; double start,duration,a,b; };
struct Head {
    std::mutex lock;
    double base[6]{};
    std::vector<Motion> motions;
    // Only the display clock folds a finished motion in. A look ahead must
    // leave it for the refreshes before its end.
    void at(double t,double out[6],bool fold) {
        std::lock_guard guard(lock);
        for(int i=0;i<6;++i) out[i]=base[i];
        const double origin=swingStart.load();
        const double ms=t-origin;
        if(origin>0 && ms>=0 && ms<2400) {
            out[0]+=7.4*std::sin(2*pi*ms/1200);
            out[1]+=4.2*std::sin(2*pi*ms/2400);
        }
        for(size_t i=0;i<motions.size();) {
            const auto& m=motions[i];
            const double u=t-m.start;
            if(u<0) {++i;continue;}
            const bool done=u>=m.duration;
            const double v=done?m.duration:u;
            double add=0;
            if(m.kind==Motion::Sweep) add=m.a*v*.001;
            else if(m.kind==Motion::Wave) add=done?0:m.a*std::sin(2*pi*v/m.b);
            else {const double s=m.duration>0?v/m.duration:1;add=m.a*s*s*(3-2*s);}
            out[m.axis]+=add;
            if(done && fold) {base[m.axis]+=add;motions.erase(motions.begin()+i);}
            else ++i;
        }
    }
    void set(int axis,double value) {
        std::lock_guard guard(lock);
        for(size_t i=0;i<motions.size();) if(motions[i].axis==axis) motions.erase(motions.begin()+i); else ++i;
        base[axis]=value;
    }
    void add(const Motion& m) {std::lock_guard guard(lock);motions.push_back(m);}
    size_t moving() {std::lock_guard guard(lock);return motions.size();}
} head;
std::atomic<double> shownHead[6]{}; // of the last simulated refresh, for the status file

Pose pose(const double v[6]) {
    const double y=v[0]*pi/360,p=v[1]*pi/360,r=v[2]*pi/360; // half angles
    const double sy=std::sin(y),cy=std::cos(y),sp=std::sin(p),cp=std::cos(p),sr=std::sin(r),cr=std::cos(r);
    // Yaw about +Y, then pitch about the turned +X, then roll about the view axis.
    const double ax=cy*sp,ay=sy*cp,az=-sy*sp,aw=cy*cp;
    Pose out;
    out.q[0]=float(ax*cr+ay*sr);
    out.q[1]=float(ay*cr-ax*sr);
    out.q[2]=float(aw*sr+az*cr);
    out.q[3]=float(aw*cr-az*sr);
    out.p[0]=float(v[3]);out.p[1]=float(v[4]);out.p[2]=float(v[5]);
    return out;
}

// ---- Shared state
Log logger{};
fs::path folder,outFolder;
std::mutex stateLock;            // short holds only, never around a file or the GPU
Config pending;                  // for the next session
Feed fed;
std::vector<std::string> lines;  // for the add-on's log, written on the game thread
std::atomic<bool> wishStart{},wishStartNow{},wishStop{},wishRecenter{},statsNow{},quit{};
std::atomic<bool> resumed{};
vr::LiveSwitch afterMove{"walk-resume",false};
std::thread* worker{};
std::condition_variable wake;
std::mutex wakeLock;

void say(const std::string& text) {std::lock_guard guard(stateLock);if(lines.size()<64) lines.push_back(text);}

// ---- The simulated display
struct Pace { double origin{},wakeAt{},woke{},period{12.5}; int64_t last{-1}; } pace; // the OpenXR thread and its wait helper, never at once
std::atomic<uint64_t> frames[4]{},waits{},missed{},late{},workMicros{},workPeakMicros{},waitMicros{},faults{};
std::atomic<double> sessionHz{80};
char firstFault[160]{};

// ---- Saving eye pairs
struct Meta {
    uint64_t frame{};
    double ms{};
    Drawn drawn;
    Order order;
    bool exact{};
    double head[6]{};
    Layer layer{};
    unsigned eyes{},level{},sourceW{},sourceH{};
    DepthCrop crop;
    Sight sight;
    BodySample body;
};
struct Slot {
    std::atomic<int> state{0}; // 0 free, 1 copying (OpenXR thread), 2 ready, 3 reading (worker)
    ComPtr<ID3D11Texture2D> texture[2];
    HANDLE shared[2]{};
    ComPtr<ID3D11Query> done;
    unsigned width[2]{},height[2]{},count{};
    DXGI_FORMAT format{},second{};
    uint64_t version{};
    Meta meta;
    BodyRead body;
    // Worker only.
    ComPtr<ID3D11Texture2D> opened[2];
    uint64_t openedVersion{};
};
struct Capture {
    std::mutex gate; // the OpenXR thread only tries it, the worker holds it for a few assignments
    std::mutex opening; // the worker while it opens a shared picture. A closing session waits for that, a frame never
    ID3D11Device* device{};
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<ID3D11Texture2D> mip[2];
    ComPtr<ID3D11ShaderResourceView> mipView[2];
    unsigned mipW[2]{},mipH[2]{};
    DXGI_FORMAT mipFormat{};
    Slot slots[poolLimit];
    uint64_t versions{};
    double nextAt{};
    bool broken{};
    // Exact recording: the depth of the left eye of the pair being drawn.
    ComPtr<ID3D11Texture2D> depth;
    Drawn drawn;
    BodyRead body;
    Sight left;
    SightCopy scan;
    bool fresh{};
};
Capture& capture=*new Capture; // never freed: the game may end at any moment
std::atomic<int> want{},everyMs{},scalePercent{50};
std::atomic<bool> watchOrder{};
std::atomic<unsigned> sceneryMiB{};
thread_local Order order;
std::atomic<uint64_t> taken{},saved{},dropped{},failed{},busySkips{};
char lastFile[64]{};

// ---- Exact recording: every pair in a row, one cut-out of the left eye with
// its depth, nothing compressed. Kept in memory, written when it is complete.
struct Take {
    std::atomic<int> left{};          // pairs still to copy
    std::atomic<double> until{};      // nonzero while awaiting a click
    std::atomic<unsigned> x{},y{},w{},h{},sightEvery{};
    int requested{};                  // worker only from here
    std::string name;
    std::vector<std::pair<Meta,std::vector<uint8_t>>> pairs;
} take;

unsigned levelFor(int percent) {return percent>=75?0u:percent>=37?1u:percent>=18?2u:3u;}

void releaseSession() { // gate held
    auto& c=capture;
    std::lock_guard open(c.opening);
    for(auto& s:c.slots) {
        const int state=s.state.load();
        if(state==1 || state==2) {s.state=0;++dropped;}
        s.body={};
        ++s.version; // nothing of this session may be opened any more
        for(auto& t:s.texture) t.Reset();
        s.done.Reset();
        s.shared[0]=s.shared[1]=nullptr;
        s.width[0]=s.width[1]=s.height[0]=s.height[1]=0;
    }
    for(int e=0;e<2;++e) {c.mip[e].Reset();c.mipView[e].Reset();c.mipW[e]=c.mipH[e]=0;}
    if(c.device) take.left=0; // never join two sessions in one take
    c.context.Reset();
    c.adapter.Reset();
    c.device=nullptr;
    c.broken=false;
    c.depth.Reset();c.fresh=false;c.left={};c.scan={};c.body={};
}

bool prepareSlot(Slot& s,ID3D11Device* device,DXGI_FORMAT format,const unsigned* w,const unsigned* h,unsigned count,DXGI_FORMAT second=DXGI_FORMAT_UNKNOWN) {
    if(!second) second=format;
    bool same=s.format==format && s.second==second && s.count==count && s.done;
    for(unsigned e=0;e<count;++e) same=same && s.texture[e] && s.width[e]==w[e] && s.height[e]==h[e];
    if(same) return true;
    for(auto& t:s.texture) t.Reset();
    s.done.Reset();
    for(unsigned e=0;e<count;++e) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w[e];d.Height=h[e];d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=e?second:format;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        d.MiscFlags=D3D11_RESOURCE_MISC_SHARED;
        ComPtr<IDXGIResource> resource;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&s.texture[e])) || FAILED(s.texture[e].As(&resource)) ||
           FAILED(resource->GetSharedHandle(&s.shared[e])) || !s.shared[e]) return false;
        s.width[e]=w[e];s.height[e]=h[e];
    }
    D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
    if(FAILED(device->CreateQuery(&q,&s.done))) return false;
    s.format=format;s.second=second;s.count=count;
    s.version=capture.versions+=2;
    return true;
}

// On the thread that calls xrEndFrame. Copies only, no wait.
void snapshot(ID3D11Device* device,Layer layer,const Eye* eyes,unsigned count,double now) {
    auto& c=capture;
    std::unique_lock guard(c.gate,std::try_to_lock);
    if(!guard) {++busySkips;return;}
    if(c.device!=device) {
        releaseSession();
        c.device=device;
        device->GetImmediateContext(&c.context);
        ComPtr<IDXGIDevice> dxgi;
        if(FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) || FAILED(dxgi->GetAdapter(&c.adapter))) c.broken=true;
    }
    bool ready=false;
    for(auto& s:c.slots) if(s.state.load()==1 && c.context->GetData(s.done.Get(),nullptr,0,0)==S_OK) {
        if(s.meta.exact && !s.meta.sight) s.body.finish(c.context.Get(),s.meta.drawn.eye+7,s.meta.body);
        s.state=2;ready=true;
    }
    if(ready) wake.notify_one();
    const bool fresh=c.fresh;
    c.fresh=false;
    if(c.broken && take.left.load()>0) take.left=0;
    if(take.left.load()>0 && layer==Projection && count && eyes[0].texture && fresh && c.depth && !c.broken) {
        if(take.sightEvery.load()) {
            if(!c.left || count!=2) return;
            const unsigned w[]{c.left.w},h[]{2*Sight::rows};
            Slot* slot=nullptr;
            for(auto& s:c.slots) if(!s.state.load()) {slot=&s;break;}
            if(!slot) ++dropped;
            else if(!prepareSlot(*slot,device,DXGI_FORMAT_R32_FLOAT,w,h,1)) {
                ++failed;take.left=0;return;
            } else {
                c.context->CopyResource(slot->texture[0].Get(),c.scan.rows.Get());
                c.context->End(slot->done.Get());
                auto& m=slot->meta;
                m={};m.frame=frameNumber();m.ms=now;m.exact=true;
                m.sight=c.left;m.drawn=c.drawn;
                for(int k=0;k<6;++k) m.head[k]=shownHead[k].load();
                slot->state=1;
            }
            --take.left;
            return;
        }
        D3D11_TEXTURE2D_DESC source{},z{};
        eyes[0].texture->GetDesc(&source);
        c.depth->GetDesc(&z);
        DepthCrop crop;
        if(!eyes[0].width || !eyes[0].height || eyes[0].x<0 || eyes[0].y<0 ||
           uint64_t(eyes[0].x)+eyes[0].width>source.Width || uint64_t(eyes[0].y)+eyes[0].height>source.Height ||
           source.SampleDesc.Count!=1) {++failed;take.left=0;return;}
        const unsigned x=std::min(take.x.load(),eyes[0].width-1),y=std::min(take.y.load(),eyes[0].height-1);
        if(!crop.x.set(eyes[0].width,z.Width,x,std::min(take.w.load(),eyes[0].width-x)) ||
           !crop.y.set(eyes[0].height,z.Height,y,std::min(take.h.load(),eyes[0].height-y))) {++failed;take.left=0;return;}
        const unsigned w[2]{crop.x.length,crop.x.size},h[2]{crop.y.length,crop.y.size};
        const auto cost=(size_t(w[0])*h[0]+size_t(w[1])*h[1])*4;
        const unsigned pool=unsigned(std::clamp<size_t>((768u<<20)/cost,4,poolLimit));
        Slot* slot=nullptr;
        for(unsigned i=0;i<pool && !slot;++i) if(c.slots[i].state.load()==0) slot=&c.slots[i];
        if(!slot) ++dropped;
        else if(!prepareSlot(*slot,device,source.Format,w,h,2,DXGI_FORMAT_R32_FLOAT)) {++failed;c.broken=true;}
        else {
            const UINT ex=UINT(eyes[0].x)+x,ey=UINT(eyes[0].y)+y;
            const D3D11_BOX color{ex,ey,0,ex+w[0],ey+h[0],1};
            const D3D11_BOX depth{crop.x.begin,crop.y.begin,0,crop.x.begin+w[1],crop.y.begin+h[1],1};
            c.context->CopySubresourceRegion(slot->texture[0].Get(),0,0,0,0,eyes[0].texture,0,&color);
            c.context->CopySubresourceRegion(slot->texture[1].Get(),0,0,0,0,c.depth.Get(),0,&depth);
            c.context->End(slot->done.Get());
            auto& m=slot->meta;
            m={};
            m.frame=frames[1].load()+frames[2].load()+frames[3].load();
            m.ms=now;m.layer=layer;m.eyes=1;m.exact=true;m.drawn=c.drawn;m.crop=crop;
            std::swap(c.body,slot->body);
            m.sourceW=eyes[0].width;m.sourceH=eyes[0].height;
            for(int i=0;i<6;++i) m.head[i]=shownHead[i].load();
            slot->state=1;
        }
        if(c.broken) take.left=0;
        else --take.left;
        return;
    }
    const bool boundary=watchOrder.load() && layer==Projection && count==2 && order.boundary();
    if(!count || !eyes[0].texture || (!boundary && (want.load()<=0 || now<c.nextAt)))return;
    if(c.broken) {want=0;++failed;return;}
    if(!boundary) {
        const int every=everyMs.load();
        c.nextAt=every>0?now+every:0;
        --want;
    }
    ++taken;
    count=std::min(count,2u);
    D3D11_TEXTURE2D_DESC source{};
    eyes[0].texture->GetDesc(&source);
    unsigned level=levelFor(scalePercent.load());
    UINT support=0;
    if(level && (FAILED(device->CheckFormatSupport(source.Format,&support)) || !(support&D3D11_FORMAT_SUPPORT_MIP_AUTOGEN))) level=0;
    unsigned w[2]{},h[2]{};
    size_t bytes=0;
    for(unsigned e=0;e<count;++e) {
        w[e]=std::max(1u,eyes[e].width>>level);h[e]=std::max(1u,eyes[e].height>>level);
        bytes+=size_t(w[e])*h[e]*4;
    }
    const unsigned pool=unsigned(std::clamp<size_t>(poolBytes/std::max<size_t>(bytes,1),2,poolLimit));
    Slot* slot=nullptr;
    for(unsigned i=0;i<pool && !slot;++i) if(c.slots[i].state.load()==0) slot=&c.slots[i];
    if(!slot) {++dropped;return;} // never wait for the reader
    if(!prepareSlot(*slot,device,source.Format,w,h,count)) {++failed;c.broken=true;return;}
    for(unsigned e=0;e<count;++e) {
        const D3D11_BOX box{UINT(eyes[e].x),UINT(eyes[e].y),0,UINT(eyes[e].x)+eyes[e].width,UINT(eyes[e].y)+eyes[e].height,1};
        if(!level) {
            c.context->CopySubresourceRegion(slot->texture[e].Get(),0,0,0,0,eyes[e].texture,0,&box);
            continue;
        }
        if(!c.mip[e] || c.mipW[e]!=eyes[e].width || c.mipH[e]!=eyes[e].height || c.mipFormat!=source.Format) {
            c.mip[e].Reset();c.mipView[e].Reset();
            D3D11_TEXTURE2D_DESC d{};
            d.Width=eyes[e].width;d.Height=eyes[e].height;d.MipLevels=0;d.ArraySize=d.SampleDesc.Count=1;
            d.Format=source.Format;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
            d.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
            if(FAILED(device->CreateTexture2D(&d,nullptr,&c.mip[e])) ||
               FAILED(device->CreateShaderResourceView(c.mip[e].Get(),nullptr,&c.mipView[e]))) {++failed;c.broken=true;return;}
            c.mipW[e]=eyes[e].width;c.mipH[e]=eyes[e].height;
        }
        c.mipFormat=source.Format;
        c.context->CopySubresourceRegion(c.mip[e].Get(),0,0,0,0,eyes[e].texture,0,&box);
        c.context->GenerateMips(c.mipView[e].Get());
        c.context->CopySubresourceRegion(slot->texture[e].Get(),0,0,0,0,c.mip[e].Get(),level,nullptr);
    }
    c.context->End(slot->done.Get());
    auto& m=slot->meta;
    m={};m.order=order;
    m.frame=frames[1].load()+frames[2].load()+frames[3].load();
    m.ms=now;m.layer=layer;m.eyes=count;m.level=level;
    m.sourceW=eyes[0].width;m.sourceH=eyes[0].height;
    for(int i=0;i<6;++i) m.head[i]=shownHead[i].load();
    slot->state=1;
}

// ---- Worker: pictures
struct Reader {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> staging,depth;
    D3D11_TEXTURE2D_DESC stagingDesc{};
    ComPtr<IWICImagingFactory> wic;
    uint64_t number{};
    bool failedOnce{};
};
Reader& reader=*new Reader;

bool encode(const std::vector<uint8_t>& bgr,unsigned w,unsigned h,float quality,std::vector<uint8_t>& out) {
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> bag;
    if(FAILED(CreateStreamOnHGlobal(nullptr,TRUE,&stream)) ||
       FAILED(reader.wic->CreateEncoder(GUID_ContainerFormatJpeg,nullptr,&encoder)) ||
       FAILED(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache)) ||
       FAILED(encoder->CreateNewFrame(&frame,&bag))) return false;
    wchar_t name[]=L"ImageQuality";
    PROPBAG2 option{};
    option.pstrName=name;
    VARIANT value{};
    value.vt=VT_R4;value.fltVal=quality;
    bag->Write(1,&option,&value);
    WICPixelFormatGUID format=GUID_WICPixelFormat24bppBGR;
    if(FAILED(frame->Initialize(bag.Get())) || FAILED(frame->SetSize(w,h)) || FAILED(frame->SetPixelFormat(&format)) ||
       format!=GUID_WICPixelFormat24bppBGR ||
       FAILED(frame->WritePixels(h,w*3,UINT(bgr.size()),const_cast<BYTE*>(bgr.data()))) ||
       FAILED(frame->Commit()) || FAILED(encoder->Commit())) return false;
    HGLOBAL memory{};
    STATSTG stat{};
    if(FAILED(GetHGlobalFromStream(stream.Get(),&memory)) || FAILED(stream->Stat(&stat,STATFLAG_NONAME))) return false;
    const auto* bytes=static_cast<const uint8_t*>(GlobalLock(memory));
    if(!bytes) return false;
    out.assign(bytes,bytes+size_t(stat.cbSize.QuadPart));
    GlobalUnlock(memory);
    return true;
}
void halve(std::vector<uint8_t>& bgr,unsigned& w,unsigned& h) {
    const unsigned nw=std::max(1u,w/2),nh=std::max(1u,h/2);
    std::vector<uint8_t> out(size_t(nw)*nh*3);
    for(unsigned y=0;y<nh;++y) for(unsigned x=0;x<nw;++x) for(unsigned k=0;k<3;++k) {
        const unsigned x1=std::min(2*x+1,w-1),y1=std::min(2*y+1,h-1);
        out[(size_t(y)*nw+x)*3+k]=uint8_t((bgr[(size_t(2*y)*w+2*x)*3+k]+bgr[(size_t(2*y)*w+x1)*3+k]+
                                           bgr[(size_t(y1)*w+2*x)*3+k]+bgr[(size_t(y1)*w+x1)*3+k]+2)/4);
    }
    bgr.swap(out);w=nw;h=nh;
}
void prune() {
    std::error_code ec;
    std::vector<std::pair<fs::file_time_type,fs::path>> files;
    for(const auto& entry:fs::directory_iterator(outFolder,ec))
        if(entry.path().extension()==".jpg") files.emplace_back(entry.last_write_time(ec),entry.path());
    if(files.size()<=keepFiles) return;
    std::sort(files.begin(),files.end());
    for(size_t i=0;i+keepFiles<files.size();++i) fs::remove(files[i].second,ec);
}
bool readerReady(IDXGIAdapter* adapter) {
    if(reader.device) return true;
    if(reader.failedOnce) return false;
    reader.failedOnce=true; // cleared on success
    const D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL level{};
    if(FAILED(gw2vr::createSystemDevice(adapter,D3D_DRIVER_TYPE_UNKNOWN,D3D11_CREATE_DEVICE_BGRA_SUPPORT,levels,2,
                                        &reader.device,&level,&reader.context))) {
        say("Test rig: no second device for reading eye pairs. No pictures.");
        return false;
    }
    if(!reader.wic && FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&reader.wic)))) {
        reader.device.Reset();reader.context.Reset();
        say("Test rig: no JPEG encoder. No pictures.");
        return false;
    }
    reader.failedOnce=false;
    return true;
}
void drain() {
    for(auto& s:capture.slots) {
        if(s.state.load()!=2) continue;
        Meta meta;
        unsigned w[2]{},h[2]{},count=0;
        DXGI_FORMAT format{},second{};
        HANDLE shared[2]{};
        uint64_t version=0;
        ComPtr<IDXGIAdapter> adapter;
        {
            std::lock_guard guard(capture.gate);
            if(s.state.load()!=2) continue; // the session went meanwhile
            meta=s.meta;count=s.count;format=s.format;second=s.second;version=s.version;
            for(unsigned e=0;e<count;++e) {w[e]=s.width[e];h[e]=s.height[e];shared[e]=s.shared[e];}
            adapter=capture.adapter;
            s.state=3;
        }
        bool ok=readerReady(adapter.Get());
        if(ok) {
            std::lock_guard open(capture.opening);
            // A session that closed since then took its pictures along.
            ok=s.version==version && s.texture[0];
            for(unsigned e=0;e<count && ok;++e) if(s.openedVersion!=version || !s.opened[e]) {
                s.opened[e].Reset();
                ok=SUCCEEDED(reader.device->OpenSharedResource(shared[e],IID_PPV_ARGS(&s.opened[e])));
            }
            if(ok) s.openedVersion=version;
        }
        if(!ok) {s.state=0;++failed;continue;}
        if(meta.exact) {
            std::vector<uint8_t> raw(meta.sight ? Sight::bytes : size_t(w[0])*h[0]*8);
            const unsigned planes=meta.sight ? 1 : 2;
            ok=count==planes;
            for(unsigned e=0;e<planes && ok;++e) {
                auto& d=reader.stagingDesc;
                auto& staging=e?reader.depth:reader.staging;
                D3D11_TEXTURE2D_DESC now{};
                if(staging) staging->GetDesc(&now);
                const auto wanted=e?second:format;
                if(!staging || now.Width!=w[e] || now.Height!=h[e] || now.Format!=wanted) {
                    now={};
                    now.Width=w[e];now.Height=h[e];now.MipLevels=now.ArraySize=now.SampleDesc.Count=1;now.Format=wanted;
                    now.Usage=D3D11_USAGE_STAGING;now.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                    staging.Reset();
                    ok=SUCCEEDED(reader.device->CreateTexture2D(&now,nullptr,&staging));
                    if(!ok) break;
                }
                if(!e) d=now;
                reader.context->CopyResource(staging.Get(),s.opened[e].Get());
            }
            for(unsigned e=0;e<planes && ok;++e) {
                auto& staging=e?reader.depth:reader.staging;
                D3D11_MAPPED_SUBRESOURCE map{};
                ok=SUCCEEDED(reader.context->Map(staging.Get(),0,D3D11_MAP_READ,0,&map));
                if(!ok) break;
                if(meta.sight) meta.sight.sample(raw.data(),map.pData,map.RowPitch);
                else if(e) meta.crop.copy(raw.data()+size_t(w[0])*h[0]*4,map.pData,map.RowPitch);
                else for(unsigned y=0;y<h[0];++y)
                    std::memcpy(raw.data()+size_t(y)*w[0]*4,static_cast<const uint8_t*>(map.pData)+size_t(y)*map.RowPitch,size_t(w[0])*4);
                reader.context->Unmap(staging.Get(),0);
            }
            s.state=0;
            if(!ok) {++failed;continue;}
            meta.sourceW=meta.sourceW<<16|w[0];meta.sourceH=meta.sourceH<<16|h[0];
            meta.level=format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || format==DXGI_FORMAT_B8G8R8A8_UNORM;
            take.pairs.emplace_back(meta,std::move(raw));
            continue;
        }
        unsigned width=0,height=0;
        for(unsigned e=0;e<count;++e) {width+=w[e];height=std::max(height,h[e]);}
        std::vector<uint8_t> bgr(size_t(width)*height*3);
        const bool blueFirst=format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || format==DXGI_FORMAT_B8G8R8A8_UNORM;
        unsigned left=0;
        for(unsigned e=0;e<count && ok;++e) {
            auto& d=reader.stagingDesc;
            if(!reader.staging || d.Width!=w[e] || d.Height!=h[e] || d.Format!=format) {
                d={};
                d.Width=w[e];d.Height=h[e];d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;d.Format=format;
                d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                reader.staging.Reset();
                ok=SUCCEEDED(reader.device->CreateTexture2D(&d,nullptr,&reader.staging));
                if(!ok) break;
            }
            reader.context->CopyResource(reader.staging.Get(),s.opened[e].Get());
            D3D11_MAPPED_SUBRESOURCE map{};
            ok=SUCCEEDED(reader.context->Map(reader.staging.Get(),0,D3D11_MAP_READ,0,&map)); // waits here only, on the worker
            if(!ok) break;
            for(unsigned y=0;y<h[e];++y) {
                const auto* from=static_cast<const uint8_t*>(map.pData)+size_t(y)*map.RowPitch;
                auto* to=bgr.data()+(size_t(y)*width+left)*3;
                for(unsigned x=0;x<w[e];++x,from+=4,to+=3) {
                    to[0]=from[blueFirst?0:2];to[1]=from[1];to[2]=from[blueFirst?2:0];
                }
            }
            reader.context->Unmap(reader.staging.Get(),0);
            left+=w[e];
        }
        s.state=0; // the slot is free for the next pair
        if(!ok) {++failed;continue;}
        std::vector<uint8_t> file;
        float quality=.85f;
        for(int tries=0;tries<8;++tries) {
            if(!encode(bgr,width,height,quality,file)) {file.clear();break;}
            if(file.size()<=fileLimit) break;
            if(quality>.5f) quality-=.15f;
            else {halve(bgr,width,height);quality=.8f;}
        }
        if(file.empty() || file.size()>fileLimit) {++failed;continue;}
        char name[64];
        std::snprintf(name,sizeof name,"pair-%06llu.jpg",static_cast<unsigned long long>(++reader.number));
        const auto target=outFolder/name,temporary=outFolder/"pair.tmp";
        FILE* out=nullptr;
        if(_wfopen_s(&out,temporary.c_str(),L"wb") || !out) {++failed;continue;}
        const bool written=std::fwrite(file.data(),1,file.size(),out)==file.size();
        std::fclose(out);
        std::error_code ec;
        if(written) fs::rename(temporary,target,ec);
        if(!written || ec) {++failed;continue;}
        if(!_wfopen_s(&out,(outFolder/"pairs.txt").c_str(),L"a") && out) {
            static const char* layers[]{"empty","one flat screen","flat screen per eye","projection"};
            SYSTEMTIME t{};
            GetLocalTime(&t);
            std::fprintf(out,"%s  %02u:%02u:%02u.%03u  frame %llu  %s  eye %u x %u  saved %u x %u  quality %.2f  %zu bytes  head yaw %.2f pitch %.2f roll %.2f pos %.3f %.3f %.3f  clock %.1f ms  block %u at %.1f late eyes %u scene %u world %u check %u\n",
                name,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds,static_cast<unsigned long long>(meta.frame),layers[meta.layer],
                meta.sourceW,meta.sourceH,width,height,quality,file.size(),meta.head[0],meta.head[1],meta.head[2],
                meta.head[3],meta.head[4],meta.head[5],meta.ms,meta.order.block,meta.order.ms,
                meta.order.lateEyes,meta.order.scene,meta.order.worldWidth,unsigned(meta.order.eligible));
            std::fclose(out);
        }
        {std::lock_guard guard(stateLock);strcpy_s(lastFile,name);}
        ++saved;
        prune();
    }
}

// The raw pixels one pair after the other (colour, then depth) and a text
// file with one line of numbers per pair.
void writeTake() {
    auto& t=take;
    if(!t.requested || t.left.load()>0) return;
    {
        // A slow readback may still be in flight long after the last frame
        // arrived. Never mix its data into the next recording.
        std::lock_guard guard(capture.gate);
        for(auto& s:capture.slots) if(s.state.load()!=0 && s.meta.exact) return;
    }
    std::sort(t.pairs.begin(),t.pairs.end(),[](const auto& a,const auto& b){return a.first.frame<b.first.frame;});
    const bool success=!t.pairs.empty() && saveTake(folder/"takes",t.name,[&](FILE* pixels,FILE* text) {
        for(const auto& [m,raw]:t.pairs) {
            if(std::fwrite(raw.data(),1,raw.size(),pixels)!=raw.size())return false;
            if(m.sight) {
                std::fprintf(text,"%llu %.3f %u %u %u %d",static_cast<unsigned long long>(m.frame),m.ms,
                    m.drawn.scene,m.sight.w,m.sight.h,int(m.drawn.valid));
                for(double v:m.head) std::fprintf(text," %.5f",v);
                for(float v:m.drawn.eye) std::fprintf(text," %.9g",v);
                for(float v:m.sight.right) std::fprintf(text," %.9g",v);
                for(float v:m.drawn.camera) std::fprintf(text," %.9g",v);
                for(float v:m.drawn.avatar) std::fprintf(text," %.9g",v);
                for(float v:m.drawn.observer) std::fprintf(text," %.9g",v);
                for(unsigned v:m.drawn.history) std::fprintf(text," %u",v);
                std::fprintf(text," 3\n");
                continue;
            }
            std::fprintf(text,"%llu %.3f %u %u %u %u %u %u %u %u",static_cast<unsigned long long>(m.frame),m.ms,m.drawn.scene,
                m.sourceW&65535,m.sourceH&65535,m.crop.x.first,m.crop.y.first,m.sourceW>>16,m.sourceH>>16,m.level);
            for(double v:m.head) std::fprintf(text," %.5f",v);
            for(float v:m.drawn.eye) std::fprintf(text," %.9g",v);
            for(float v:m.drawn.camera) std::fprintf(text," %.9g",v);
            for(float v:m.drawn.fit) std::fprintf(text," %.9g",v);
            std::fprintf(text," %u %u %d",m.crop.x.depth,m.crop.y.depth,int(m.drawn.valid));
            for(float v:m.drawn.avatar) std::fprintf(text," %.9g",v);
            for(float v:m.drawn.observer) std::fprintf(text," %.9g",v);
            for(float v:m.drawn.motion) std::fprintf(text," %.9g",v);
            // Format 2. The scene and camera fit belong to this exact pair.
            std::fprintf(text," 2\n");
            // Optional rows keep the numeric frame table readable by older tools.
            std::fprintf(text,"# stride %llu",static_cast<unsigned long long>(m.frame));
            for(float v:m.drawn.stride) std::fprintf(text," %.9g",v);
            std::fputc('\n',text);
            for(unsigned i=0;i<m.body.count;++i) {
                const auto& part=m.body.part[i];
                std::fprintf(text,"# body %llu %u %u",static_cast<unsigned long long>(m.frame),part.tag,part.size);
                for(const auto& p:part.patch) std::fprintf(text," %.9g %.9g %.9g",p.x,p.y,p.z);
                std::fputc('\n',text);
            }
        }
        return true;
    });
    if(!success) ++failed;
    {
        std::lock_guard guard(stateLock);
        std::snprintf(lastFile,sizeof lastFile,"%.30s (%zu/%d %s)",t.name.c_str(),t.pairs.size(),t.requested,success?(t.sightEvery.load()?"sight":"exact"):"failed");
    }
    t.requested=0;
    std::vector<std::pair<Meta,std::vector<uint8_t>>>().swap(t.pairs);
}

// ---- Worker: control file
struct Control { FILETIME written{}; DWORD size{~0u}; unsigned applied{},errors{}; char lastError[96]{}; char at[16]{}; bool seen{}; } control;

int axisOf(const std::string& name) {
    static const char* names[]{"yaw","pitch","roll","x","y","z"};
    for(int i=0;i<6;++i) if(name==names[i]) return i;
    return -1;
}
bool number(const std::vector<std::string>& t,size_t i,double& out) {
    if(i>=t.size()) return false;
    char* end=nullptr;
    const double v=std::strtod(t[i].c_str(),&end);
    if(end==t[i].c_str() || *end || !std::isfinite(v)) return false;
    out=v;
    return true;
}
std::atomic<int> controllerMode{};
bool command(const std::vector<std::string>& t) {
    const double now=nowMs();
    size_t i=0;
    if(t[0]=="head") {if(t.size()<2) return false;i=1;}
    const auto& word=t[i];
    double a=0,b=0,c=0;
    if(axisOf(word)>=0 || word=="pos") {
        // Pairs: yaw 20 pitch -5 pos 0 0 0.1
        for(;i<t.size();) {
            if(t[i]=="pos") {
                if(!number(t,i+1,a) || !number(t,i+2,b) || !number(t,i+3,c)) return false;
                head.set(3,a);head.set(4,b);head.set(5,c);
                i+=4;
            } else {
                const int axis=axisOf(t[i]);
                if(axis<0 || !number(t,i+1,a)) return false;
                head.set(axis,a);
                i+=2;
            }
        }
        return true;
    }
    if(word=="center") {swingStart=0;for(int k=0;k<6;++k) head.set(k,0);return true;}
    if(word=="sweep") {
        const int axis=i+1<t.size()?axisOf(t[i+1]):-1;
        if(axis<0 || !number(t,i+2,a) || !number(t,i+3,b) || b<=0 || b>3600) return false;
        head.add({Motion::Sweep,axis,now,b*1000,a,0});
        return true;
    }
    if(word=="nod") {
        double degrees=15,seconds=2,cycles=2;
        number(t,i+1,degrees);number(t,i+2,seconds);number(t,i+3,cycles);
        if(seconds<=0 || cycles<=0) return false;
        head.add({Motion::Wave,1,now,seconds*1000*cycles,degrees,seconds*1000});
        return true;
    }
    if(word=="wave") { // wave <axis> <amplitude> <seconds per cycle> <cycles>
        const int axis=i+1<t.size()?axisOf(t[i+1]):-1;
        if(axis<0 || !number(t,i+2,a) || !number(t,i+3,b) || !number(t,i+4,c) || b<=0 || c<=0) return false;
        head.add({Motion::Wave,axis,now,b*1000*c,a,b*1000});
        return true;
    }
    if(word=="record" || word=="record-step" || word=="sight") {
        // sight <name> <pairs> <every N frames>. Two depth grids only.
        const bool sight=word=="sight";
        double n=0,x=0,y=0;
        unsigned every=0;
        if(sight) {
            if(t.size()!=i+4 || !number(t,i+2,n) || !number(t,i+3,a) ||
               a<1 || a>12 || std::trunc(a)!=a) return false;
            every=unsigned(a);a=Sight::columns;b=Sight::rows;
        } else if(t.size()<i+7 || !number(t,i+2,n) || !number(t,i+3,x) || !number(t,i+4,y) ||
                  !number(t,i+5,a) || !number(t,i+6,b)) return false;
        if(n<1 || n>2400 || x<0 || y<0 || a<16 || b<16 || n*a*b*8>12e9 || take.requested || std::trunc(n)!=n) return false;
        for(const char ch:t[i+1]) if(!std::isalnum(static_cast<unsigned char>(ch)) && ch!='-' && ch!='_') return false;
        if(x>=16384 || y>=16384 || a>16384 || b>16384 || t[i+1].empty()) return false;
        std::error_code ec;
        for(const char* ext:{".bin",".txt",".part"})
            if(fs::exists(folder/"takes"/(t[i+1]+ext),ec) || ec) return false;
        take.name=t[i+1];take.pairs.clear();
        take.x=unsigned(x);take.y=unsigned(y);take.w=unsigned(a);take.h=unsigned(b);
        take.sightEvery=every;
        take.requested=int(n);
        take.until=word=="record-step"?now+30000:0;
        take.left=take.requested;
        return true;
    }
    if(word=="lean") {
        double seconds=1;
        if(!number(t,i+1,a)) return false;
        number(t,i+2,seconds);
        double current[6];
        head.at(now,current,false);
        head.add({Motion::Ease,3,now,std::max(seconds,.01)*1000,a-current[3],0});
        return true;
    }
    if(word=="snap" || word=="burst") {
        if(!number(t,i+1,a) || a<1 || a>100000) return false;
        int every=0;
        if(word=="snap" && i+2<t.size()) {
            if(t[i+2]!="every" || !number(t,i+3,b) || b<0) return false;
            every=int(b);
        }
        everyMs=every;
        want=int(a);
        return true;
    }
    if(word=="order-snaps") {
        if(!number(t,i+1,a) || (a!=0 && a!=1)) return false;
        watchOrder=(a==1);
        return true;
    }
    if(word=="scenery-limit") {
        if(t.size()!=i+2) return false;
        if(t[i+1]=="settings") sceneryMiB=0;
        else {
            if(!number(t,i+1,a) || (a!=512 && a!=768 && a!=1024)) return false;
            sceneryMiB=unsigned(a);
        }
        return true;
    }
    if(word=="scale") {
        if(!number(t,i+1,a) || a<5 || a>100) return false;
        scalePercent=int(a);
        return true;
    }
    if(word=="stats") {statsNow=true;return true;}
    if(word=="controllers") {
        const std::string how=i+1<t.size()?t[i+1]:"";
        controllerMode=how=="desk"?2:how=="hand"?1:0;
        return true;
    }
    if(word=="flag") {
        // flag <name> 0|1: turns one of the add-on's live speed switches off or on (src/LiveSwitch.h).
        if(i+2>=t.size() || !number(t,i+2,a)) return false;
        return vr::LiveSwitch::set(t[i+1].c_str(),a!=0);
    }
    if(word=="start") {(i+1<t.size() && t[i+1]=="now"?wishStartNow:wishStart)=true;return true;}
    if(word=="stop") {wishStop=true;return true;}
    if(word=="recenter") {wishRecenter=true;return true;}
    std::lock_guard guard(stateLock);
    if(word=="hz") {if(!number(t,i+1,a) || a<20 || a>240) return false;pending.hz=a;return true;}
    if(word=="size") {
        if(!number(t,i+1,a) || a<64 || a>8192) return false;
        b=a;
        number(t,i+2,b);
        if(b<64 || b>8192) return false;
        pending.width=unsigned(a);pending.height=unsigned(b);
        return true;
    }
    if(word=="ipd") {if(!number(t,i+1,a) || a<0 || a>.2) return false;pending.ipd=float(a);return true;}
    if(word=="fov") {
        double v[8];
        for(int k=0;k<8;++k) if(!number(t,i+1+k,v[k]) || std::abs(v[k])>1.5) return false;
        for(int k=0;k<8;++k) pending.fov[k/4][k%4]=float(v[k]);
        return true;
    }
    return false;
}
void pollControl() {
    const auto file=folder/"control.txt";
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if(!GetFileAttributesExW(file.c_str(),GetFileExInfoStandard,&data)) return;
    if(control.seen && !CompareFileTime(&data.ftLastWriteTime,&control.written) && data.nFileSizeLow==control.size) return;
    FILE* in=nullptr;
    if(_wfopen_s(&in,file.c_str(),L"rb") || !in) return; // being written, next time
    std::string text(size_t(64)<<10,'\0');
    text.resize(std::fread(text.data(),1,text.size(),in));
    std::fclose(in);
    control.seen=true;control.written=data.ftLastWriteTime;control.size=data.nFileSizeLow;
    unsigned applied=0,errors=0;
    char lastError[96]{};
    for(size_t at=0;at<text.size();) {
        auto end=text.find('\n',at);
        if(end==std::string::npos) end=text.size();
        std::string line=text.substr(at,end-at);
        at=end+1;
        if(const auto hash=line.find('#');hash!=std::string::npos) line.resize(hash);
        std::vector<std::string> tokens;
        std::string token;
        for(const char ch:line) {
            const auto u=static_cast<unsigned char>(ch);
            if(u<=' ' || u>=127 || ch==',' || ch=='=') {if(!token.empty()) tokens.push_back(std::move(token));token.clear();}
            else token+=char(std::tolower(u));
        }
        if(!token.empty()) tokens.push_back(std::move(token));
        if(tokens.empty()) continue;
        if(command(tokens)) ++applied;
        else {++errors;strncpy_s(lastError,line.c_str(),_TRUNCATE);}
    }
    SYSTEMTIME t{};
    GetLocalTime(&t);
    std::lock_guard guard(stateLock);
    control.applied=applied;control.errors=errors;
    strcpy_s(control.lastError,lastError);
    std::snprintf(control.at,sizeof control.at,"%02u:%02u:%02u",t.wHour,t.wMinute,t.wSecond);
}

// ---- Worker: status file
struct Marks {
    double at{};
    uint64_t frames[4]{},waits{},missed{},late{},work{},wait{},feeds{};
    Feed fed;
} marks;
std::atomic<uint64_t> feeds{};
void writeStatus(double now) {
    Feed f;
    Config next;
    Control c;
    char file[64];
    {
        std::lock_guard guard(stateLock);
        f=fed;next=pending;c=control;strcpy_s(file,lastFile);
    }
    Marks m;
    m.at=now;m.fed=f;
    for(int i=0;i<4;++i) m.frames[i]=frames[i].load();
    m.waits=waits.load();m.missed=missed.load();m.late=late.load();m.work=workMicros.load();m.wait=waitMicros.load();
    m.feeds=feeds.load();
    const double peak=double(workPeakMicros.exchange(0))*.001;
    const double seconds=marks.at>0?std::max((now-marks.at)*.001,.001):1.;
    const auto rate=[&](uint64_t a,uint64_t b){return a>=b?double(a-b)/seconds:0.;};
    const uint64_t shown=m.frames[1]+m.frames[2]+m.frames[3],before=marks.frames[1]+marks.frames[2]+marks.frames[3];
    const uint64_t count=shown+m.frames[0]-before-marks.frames[0];
    double h[6];
    for(int i=0;i<6;++i) h[i]=shownHead[i].load();
    int flight=0;
    for(auto& s:capture.slots) flight+=s.state.load()!=0;
    SYSTEMTIME t{};
    GetLocalTime(&t);
    std::string text;
    char line[512];
    const auto add=[&](const char* format,auto... values) {std::snprintf(line,sizeof line,format,values...);text+=line;text+='\n';};
    add("SIMULATED HEADSET (test rig) status at %02u:%02u:%02u, over the last %.2f s",t.wHour,t.wMinute,t.wSecond,seconds);
    add("session: %s, %s. %s",f.active?"running":"off",f.capturing?"capturing":"not capturing",f.message);
    add("simulated display: %.2f Hz. Next session: %u x %u per eye at %.2f Hz, eye distance %.3f m",sessionHz.load(),next.width,next.height,next.hz,next.ipd);
    add("head now: yaw %.2f pitch %.2f roll %.2f deg, position %.3f %.3f %.3f m, motions running %zu",h[0],h[1],h[2],h[3],h[4],h[5],head.moving());
    add("");
    add("-- measured by the simulated headset");
    add("eye pairs per second: %.1f (projection %.1f, flat screen %.1f, empty frames %.1f)",rate(shown,before),
        rate(m.frames[3],marks.frames[3]),rate(m.frames[1]+m.frames[2],marks.frames[1]+marks.frames[2]),rate(m.frames[0],marks.frames[0]));
    add("refreshes without a new frame: %llu, frames submitted after their refresh: %llu (totals %llu, %llu)",
        static_cast<unsigned long long>(m.missed-marks.missed),static_cast<unsigned long long>(m.late-marks.late),
        static_cast<unsigned long long>(m.missed),static_cast<unsigned long long>(m.late));
    add("CPU ms per pair on the headset thread, wake to submit: mean %.2f, peak %.2f. Asleep until the refresh: mean %.2f",
        count?double(m.work-marks.work)*.001/double(count):0.,peak,
        m.waits>marks.waits?double(m.wait-marks.wait)*.001/double(m.waits-marks.waits):0.);
    add("");
    add("-- counted by the add-on (the numbers of its own log lines)");
    add("game frames per second: %.1f",rate(m.feeds,marks.feeds));
    add("pairs sent per second: %.1f, of them live world %.1f, map or loading %.1f",rate(f.presented,marks.fed.presented),
        rate(f.projectionPairs,marks.fed.projectionPairs),rate(f.stagePairs,marks.fed.stagePairs));
    add("new world scenes shown per second: %.1f",rate(f.scenes,marks.fed.scenes));
    add("world captures per second: %.1f (game pictures copied %.1f, skipped %.1f)",rate(f.scenes,marks.fed.scenes),
        rate(f.copied,marks.fed.copied),rate(f.skipped,marks.fed.skipped));
    add("age of the shown scene: %u ms",f.sceneAge);
    add("scenery MiB requested %u, allowed %u, active %u",f.requestedMiB,f.allowedMiB,f.activeMiB);
    add("GPU ms per pair: %.2f (smoothed). Fastest display period seen %.2f ms",f.gpuMs,f.displayMs);
    add("resolution: headset images %u x %u, world %u x %u, sent %u x %u. Render scale %.0f%%, detail %u",f.width,f.height,
        f.worldWidth,f.worldHeight,f.submittedWidth,f.submittedHeight,f.renderScale*100,f.detail);
    add("dynamic resolution: %s, level %u. Mode %u, True VR %s, live world %s, stage %s, headset asleep %s",f.adaptive?"on":"off",f.dynamicLevel,
        f.mode,f.immersive?"yes":"no",f.projected?"yes":"no",f.stage?"yes":"no",f.asleep?"yes":"no");
    if(f.headActive || f.headFailed)
        add("head thread: %s. Headset %.1f pairs/s, world %.1f pairs/s, age %.1f ms, GPU ms headset %.2f world %.2f, missed refreshes %u, extra room %u",
            f.headFailed?"failed":"on",f.headShown,f.headWorld,f.headAgeMs,f.headWarpMs,f.headGpuMs,f.headMissed,f.headEase);
    else add("head thread: off");
    if(f.window) {
        const double span=std::max(double(f.elapsedMs)*.001,.001);
        add("last 5 s window %u of the add-on: pairs %.1f/s, fresh scenes %.1f/s, p95 %.0f ms, peak %.1f ms, over two periods %u, prediction gaps %u",
            f.window,f.intervals/span,f.fresh/span,f.p95,f.peak,f.slow,f.predictionGaps);
        add("player poses in that window: %.1f changes/s over %u pose intervals, pairs moved between poses %u, mean blend %.0f ms",
            f.poseChanges/span,f.poseIntervals,f.motionPairs,f.motionPairs?f.motionSpan/f.motionPairs:0.f);
        add("world age in that window: mean %.1f ms, peak %.1f ms. GPU eye span mean %.2f peak %.2f ms",f.averageAge,f.maxAge,f.averageGpu,f.maxGpu);
        add("frame steps mean/peak ms: wait %.2f/%.2f, eyes %.2f/%.2f, submit %.2f/%.2f",f.waitMean,f.waitPeak,f.eyesMean,f.eyesPeak,f.submitMean,f.submitPeak);
    } else add("no 5 s window of the add-on yet (it needs a live world)");
    add("");
    add("-- pictures");
    add("eye pairs saved %llu, dropped %llu, failed %llu, still wanted %d, in flight %d, scale %d%%, last %s",
        static_cast<unsigned long long>(saved.load()),static_cast<unsigned long long>(dropped.load()),
        static_cast<unsigned long long>(failed.load()),std::max(want.load(),0),flight,scalePercent.load(),*file?file:"none");
    if(take.until.load()>0 && take.left.load()>0) add("awaiting attended click");
    if(take.requested) add("%s capture %s, %zu received, %d pending of %d",take.sightEvery.load()?"sight":"exact",take.name.c_str(),take.pairs.size(),take.left.load(),take.requested);
    add("frames on which the copy queue was busy and nothing was copied or polled: %llu",static_cast<unsigned long long>(busySkips.load()));
    add("control file: read at %s, %u commands applied, %u not understood%s%s",*c.at?c.at:"never",c.applied,c.errors,
        c.errors?": ":"",c.lastError);
    {
        std::string switches;
        vr::LiveSwitch::each([&](const char* name,bool on) {switches+=name;switches+=on?"=1 ":"=0 ";});
        text+="live switches (control file: flag <name> 0|1): ";
        text+=switches.empty()?"none":switches;
        text+='\n';
    }
    add("faults of the add-on against the simulated OpenXR rules: %llu%s%s",static_cast<unsigned long long>(faults.load()),
        faults.load()?", first ":"",firstFault);
    marks=m;
    const auto target=folder/"status.txt",temporary=folder/"status.tmp";
    FILE* out=nullptr;
    if(_wfopen_s(&out,temporary.c_str(),L"wb") || !out) return;
    std::fwrite(text.data(),1,text.size(),out);
    std::fclose(out);
    MoveFileExW(temporary.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING);
}

void work() {
    const bool com=SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED));
    std::error_code ec;
    fs::create_directories(outFolder,ec);
    for(const auto& entry:fs::directory_iterator(outFolder,ec)) {
        unsigned long long n=0;
        if(std::sscanf(entry.path().filename().string().c_str(),"pair-%llu.jpg",&n)==1) reader.number=std::max<uint64_t>(reader.number,n);
    }
    double lastControl=0,lastStatus=0,lastSpans=0;
    while(!quit) {
        {
            std::unique_lock guard(wakeLock);
            wake.wait_for(guard,std::chrono::milliseconds(100));
        }
        const double now=nowMs();
        try {
            if(now-lastControl>=200) {lastControl=now;pollControl();}
            drain();
            writeTake();
            if(now-lastSpans>=500) {lastSpans=now;vr::spans::drain();}
            if(now-lastStatus>=1000 || statsNow.exchange(false)) {lastStatus=now;writeStatus(now);}
        } catch(...) {}
    }
    for(auto& s:capture.slots) for(auto& t:s.opened) t.Reset();
    reader={};
    vr::spans::drain();
    if(com) CoUninitialize();
}
} // namespace

// The optional panel can ask the rig to dismiss its own settings on
// the very next game frame after an attended movement. It cannot arm
// another move, change a binding or re-open the menu.
extern "C" __declspec(dllexport) void GW2VRRigResumeView() noexcept {
    if(take.left.load()<=0)return;
    auto limit=take.until.load();
    if(limit>0) {
        const double now=nowMs();
        if(now>=limit || !take.until.compare_exchange_strong(limit,0.))return;
        if(walkSwing.on())swingStart=now;
        walkPanStart.store(walkPan.on()?secondsForPan():0.);
    }
    if(afterMove.on())resumed=true;
}
bool takeResume() {return resumed.exchange(false);}
unsigned sceneryOverride() noexcept {return sceneryMiB.load();}
extern "C" __declspec(dllexport) int GW2VRRigRemainingPairs() noexcept {
    const auto until=take.until.load();
    return until>0 && nowMs()>=until ? 0 : std::max(0,take.left.load());
}

void begin(Log log) {
    if(worker) return;
    sceneryMiB=0;
    logger=log;
    wchar_t custom[MAX_PATH]{};
    const DWORD n=GetEnvironmentVariableW(L"GW2VR_RIG_DIR",custom,MAX_PATH);
    if(n && n<MAX_PATH) folder=fs::path(custom);
    else {
        // The game is launched by Steam and often has no test environment.
        // Keep its control file and captures out of other checkouts.
        const DWORD len=GetEnvironmentVariableW(L"LOCALAPPDATA",custom,MAX_PATH);
        if(!len || len>=MAX_PATH) {
            if(logger)logger("Test rig: set GW2VR_RIG_DIR to a writable local directory.");
            return;
        }
        folder=fs::path(custom)/"GW2VR"/"DeskRig";
    }
    outFolder=folder/"out";
    (void)vr::rigfiles::session();
    quit=false;
    if(logger) logger("SIMULATED HEADSET (test rig). No OpenXR runtime is used. Control file, status and eye pairs under the rig folder.");
    worker=new std::thread(work);
}
void end() {
    if(!worker) return;
    quit=true;
    wake.notify_all();
    worker->join();
    delete worker;
    worker=nullptr;
    std::lock_guard guard(capture.gate);
    releaseSession();
}
bool controller(int side,double seconds,float (&at)[3]) {
    const int mode=controllerMode;
    if(!mode)return false;
    const float turn=8*.0174533f,half=side?.20f:-.20f;
    at[0]=.08f+half*std::cos(turn);at[1]=-.43f;at[2]=-.45f-half*std::sin(turn);
    if(mode==1) {at[1]+=.2f+.05f*float(std::sin(3*seconds));at[0]+=.04f*float(std::cos(2*seconds));}
    return true;
}
Config config() {
    std::lock_guard guard(stateLock);
    sessionHz=pending.hz;
    return pending;
}

Wake waitFrame() {
    struct Timer {
        HANDLE handle=CreateWaitableTimerExW(nullptr,nullptr,0x2,TIMER_ALL_ACCESS); // high resolution
        ~Timer() {if(handle) CloseHandle(handle);}
    };
    thread_local Timer timer;
    auto& p=pace;
    const double period=1000./sessionHz.load(),asked=nowMs();
    if(p.period!=period || p.last<0 || asked-p.wakeAt>2000) {p.origin=asked;p.last=-1;p.period=period;}
    // One frame per refresh at most. A frame that took longer than one
    // period waits for the refresh after it, as a compositor makes it.
    int64_t k=std::max<int64_t>(p.last+1,int64_t(std::ceil((asked-p.origin)/period)));
    if(p.last>=0 && k>p.last+1) missed+=uint64_t(k-p.last-1);
    const double at=p.origin+double(k)*period;
    for(double left=at-nowMs();left>.02;left=at-nowMs()) {
        LARGE_INTEGER ticks{};
        ticks.QuadPart=-std::max<long long>(1,static_cast<long long>(left*10000.));
        if(timer.handle && SetWaitableTimer(timer.handle,&ticks,0,nullptr,nullptr,FALSE)) WaitForSingleObject(timer.handle,100);
        else Sleep(DWORD(left));
    }
    p.last=k;p.wakeAt=at;p.woke=nowMs();
    ++waits;
    waitMicros+=uint64_t(std::max(0.,p.woke-asked)*1000.);
    // Shown two refreshes after the wake, with the head where it will be then.
    const double shown=at+2*period;
    double v[6];
    head.at(shown,v,true);
    for(int i=0;i<6;++i) shownHead[i]=v[i];
    Wake out;
    out.predicted=int64_t(shown*1.e6);
    out.period=int64_t(period*1.e6);
    out.head=pose(v);
    return out;
}
void endFrame(ID3D11Device* device,Layer layer,const Eye* eyes,unsigned count) {
    const double now=nowMs();
    const auto micros=uint64_t(std::max(0.,now-pace.woke)*1000.);
    workMicros+=micros;
    for(uint64_t peak=workPeakMicros.load();micros>peak && !workPeakMicros.compare_exchange_weak(peak,micros);) {}
    if(now>pace.wakeAt+pace.period) ++late;
    ++frames[layer];
    if(device) snapshot(device,layer,eyes,count,now);
    order={};
    capture.fresh=false;capture.left={};capture.scan.left=false;
}
uint64_t frameNumber() noexcept {return frames[1].load()+frames[2].load()+frames[3].load();}
void presented(const Order& sample) {order=sample;}
bool measuringSight() noexcept {return take.left.load()>0 && take.sightEvery.load()!=0;}
void eyeDrawn(unsigned side,ID3D11DeviceContext* ctx,ID3D11ShaderResourceView* depth,const Drawn& drawn,const vr::PoseStreams* player) {
    auto& c=capture;
    c.fresh=false;
    if(take.left.load()<=0 || !ctx || !depth) return;
    const auto every=take.sightEvery.load();
    if(side && (!every || !c.left)) return;
    if(every && frameNumber()%every) return;
    if(auto limit=take.until.load();limit>0) {
        if(nowMs()>=limit && take.until.compare_exchange_strong(limit,0.))take.left=0;
        return;
    }
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture2D> from;
    depth->GetResource(&resource);
    if(FAILED(resource.As(&from))) return;
    D3D11_TEXTURE2D_DESC d{},have{};
    from->GetDesc(&d);
    if(d.SampleDesc.Count!=1 || d.ArraySize!=1 || d.MipLevels!=1 ||
       (d.Format!=DXGI_FORMAT_R32_TYPELESS && d.Format!=DXGI_FORMAT_R32_FLOAT)) return;
    // Both eyes use the same private depth target in sequence. Save the left
    // scan lines before drawing the right eye. A partial pair is never fresh.
    const unsigned sourceHeight=d.Height;
    if(every) {
        if(side && (d.Width!=c.left.w || sourceHeight!=c.left.h || c.drawn.scene!=drawn.scene)) {
            ++failed;take.left=0;return;
        }
    }
    d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.MiscFlags=0;d.Usage=D3D11_USAGE_DEFAULT;d.CPUAccessFlags=0;
    if(c.depth) c.depth->GetDesc(&have);
    if(!c.depth || have.Width!=d.Width || have.Height!=d.Height || have.Format!=d.Format) {
        ComPtr<ID3D11Device> device;
        ctx->GetDevice(&device);
        c.depth.Reset();
        if(FAILED(device->CreateTexture2D(&d,nullptr,&c.depth))) return;
    }
    if(every) {
        if(!side) {
            c.left={d.Width,sourceHeight};
            c.drawn=drawn;
        }
        if(!c.scan.collect(ctx,c.depth.Get(),from.Get(),side)) {
            ++failed;take.left=0;return;
        }
        if(side) {
            std::copy_n(drawn.eye,11,c.left.right);
            c.fresh=true;
        }
        return;
    }
    ctx->CopyResource(c.depth.Get(),from.Get());
    // Copy before the right eye overwrites the same stream.
    c.body.record(ctx,player);
    c.drawn=drawn;
    c.fresh=true;
}
void sessionClosed() {
    order={};watchOrder=false;
    std::lock_guard guard(capture.gate);
    releaseSession();
}
void fault(const char* function,int line,const char* text) {
    if(!faults++) {
        std::snprintf(firstFault,sizeof firstFault,"%s line %d: %s",function,line,text);
        say(std::string("Test rig: the add-on broke an OpenXR rule of the simulated headset. ")+firstFault);
    }
}

void feed(const Feed& f) {
    ++feeds;
    std::vector<std::string> out;
    {
        std::lock_guard guard(stateLock);
        fed=f;
        out.swap(lines);
    }
    if(logger) for(const auto& text:out) logger(text.c_str());
}
Pose headAt(int64_t time) {
    double v[6];
    head.at(double(time)*1.e-6,v,false);
    return pose(v);
}
bool takeStart(bool ready) {return wishStartNow.exchange(false) || (ready && wishStart.exchange(false));}
bool takeStop() {return wishStop.exchange(false);}
bool takeRecenter() {return wishRecenter.exchange(false);}
}
