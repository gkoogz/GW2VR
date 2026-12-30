#pragma once
#include "Snapshot.h"
#include "JointAddress.h"
#include "SceneryMotion.h"
#include "PoseMatch.h"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string_view>

namespace vr::audit {
// Diagnostic only. Describe addressing patterns and the union of indices
// in a draw. A common stride or an empty slot is NOT an access proof.
inline std::atomic<bool> skinSurvey{};
inline std::atomic<bool> checkJoints{};
inline std::atomic<bool> checkPalette{};
inline std::atomic<bool> checkTail{};
inline std::atomic<bool> checkAffine{};

struct SkinAccess {
    JointAddress address{};
    JointAddress::Issue issue=JointAddress::Issue::Signature;
    unsigned declared{},fixedLast{},dynamic{},first{},last{},shape{},ops{},indirect{},input{};
    static SkinAccess parse(std::string_view text) noexcept {
        using S=std::string_view;
        SkinAccess r{};
        auto number=[](S& s,unsigned& v) {
            auto n=std::from_chars(s.data(),s.data()+s.size(),v);
            if(n.ec!=std::errc{} || v>4096)return false;
            s.remove_prefix(size_t(n.ptr-s.data()));return true;
        };
        auto eat=[](S& s,S prefix) {
            if(s.substr(0,prefix.size())!=prefix)return false;
            s.remove_prefix(prefix.size());return true;
        };
        while(!text.empty()) {
            const size_t end=text.find('\n');
            auto line=text.substr(0,end);
            text.remove_prefix(end==S::npos ? text.size() : end+1);
            while(eat(line," ") || eat(line,"\t")) {}
            if(line.empty() || eat(line,"//"))continue;
            if(eat(line,"dcl_constantbuffer CB0[") || eat(line,"dcl_constantbuffer cb0[")) {
                if(!number(line,r.declared) || !eat(line,"]"))return {};
                continue;
            }
            auto op=line.substr(0,line.find(' '));
            if(op=="ishl")r.ops|=1;
            if(op=="ftou")r.ops|=2;
            if(op=="ftoi")r.ops|=4;
            if(op=="imad" || op=="imul" || op=="umad" || op=="umul")r.ops|=8;
            if(op=="itof" || op=="utof")r.ops|=16;
            if(op=="ubfe" || op=="ibfe" || op=="ushr")r.ops|=32;
            if(op=="loop" || op=="if_nz" || op=="if_z")r.ops|=64;
            if(line.find("0x437f0000")!=S::npos)r.ops|=128; // 255
            if(line.find("0x447f0000")!=S::npos)r.ops|=256; // 1020
            if(line.find("0x00000002")!=S::npos && op=="ishl")r.ops|=512;
            for(;;) {
                const auto at=line.find("cb0[");
                if(at==S::npos)break;
                line.remove_prefix(at+4);
                auto stop=line.find(']');
                if(stop==S::npos)return {};
                auto index=line.substr(0,stop);
                line.remove_prefix(stop+1);
                unsigned n{};
                if(number(index,n) && index.empty()) {
                    r.fixedLast=std::max(r.fixedLast,n+1); continue;
                }
                const bool temp=eat(index,"r"),input=!temp && eat(index,"v");
                unsigned reg{};
                if((!input && !temp) || !number(index,reg) || !eat(index,".") ||
                   index.empty() || S("xyzw").find(index.front())==S::npos) {
                    ++r.indirect;continue;
                }
                index.remove_prefix(1);
                if(!index.empty() && (!eat(index," + ") || !number(index,n) || !index.empty())) {
                    ++r.indirect;continue;
                }
                if(input)r.input=reg+1;
                if(!r.dynamic || n<r.first)r.first=n;
                r.last=std::max(r.last,n);
                r.shape|=1u<<(n%4);
                ++r.dynamic;
            }
        }
        return r;
    }
    static SkinAccess inspect(const std::shared_ptr<Program>& program) noexcept {
        if(!program || program->code.empty() || program->code.size()>256u*1024)return {};
        // At most one disassembly per resident vertex program in this
        // small cache. An expired address is never treated as a hit.
        struct Entry {std::weak_ptr<Program> program; SkinAccess access;};
        static std::array<Entry,64> recent{};
        static unsigned next{};
        static std::mutex lock;
        std::lock_guard guard(lock);
        for(auto& e:recent)if(e.program.lock()==program)return e.access;
        Microsoft::WRL::ComPtr<ID3DBlob> text;
        SkinAccess x{};
        if(SUCCEEDED(D3DDisassemble(program->code.data(),program->code.size(),
           D3D_DISASM_PRINT_HEX_LITERALS,nullptr,&text)) && text) {
            const std::string_view view{static_cast<const char*>(text->GetBufferPointer()),text->GetBufferSize()};
            x=parse(view);
            x.address=JointAddress::inspect(program->code.data(),program->code.size(),view,x.issue);
        }
        recent[next++%recent.size()]={program,x};
        return x;
    }
};

struct SkinSurvey {
    SkinAccess access{};
    unsigned mode{},format{},weights{},stride{},offset{},influences{},mask{},limit{},first{},prefix{};
    JointAddress addressed(const Snapshot& s) const noexcept {
        if(mode!=5 || influences!=1 || !limit || limit>32 || !mask ||
           !(mask&(1u<<(limit-1))) || (limit<32 && (mask>>limit)) ||
           access.address.first+4*(limit-1)+3>access.address.rows ||
           format!=DXGI_FORMAT_R8G8B8A8_UINT || access.issue!=JointAddress::Issue::None ||
           !access.address || s.transientGeometry || s.splitVertices || s.singlePlacement ||
           s.instanceStride || s.instanceCount!=1 || s.vertexSample || s.streamedVB || s.reuseMesh ||
           s.overlay!=OverlayBlend::None || s.surfaceOnly || s.cb.size()%16 ||
           s.cb.size()/16<access.address.rows)return {};
        for(const auto& a:s.layout)
            if(!_stricmp(a.semantic.c_str(),"BLENDINDICES") && !a.slot && !a.step && !a.index &&
               a.offset==offset && unsigned(a.format)==format)return access.address;
        return {};
    }
    JointAddress firstOnly(const Snapshot& s) const noexcept {
        return limit==1 && mask==1 && !first && !prefix ? addressed(s) : JointAddress{};
    }
    static SkinSurvey collect(const Snapshot& s,bool program=true) noexcept {
        SkinSurvey r{};
        if(program)r.access=SkinAccess::inspect(s.vs);
        r.mode=s.reuseMesh?1:s.streamedVB?2:s.vb.empty()?3:4;
        r.stride=s.stride;
        for(const auto& a:s.layout) {
            if(!_strnicmp(a.semantic.c_str(),"BLENDWEIGHT",11))r.weights=unsigned(a.format);
            if(_strnicmp(a.semantic.c_str(),"BLENDIND",8))continue;
            ++r.influences;r.offset=a.offset;r.format=unsigned(a.format);
            if(a.step || a.slot || a.index)r.influences+=256;
        }
        if(r.mode!=4 || r.influences!=1 || !r.stride || s.vb.size()%r.stride ||
           s.triangles().empty() || s.triangles().size()%3 || s.triangles().size()>262144 ||
           (r.format!=DXGI_FORMAT_R8G8B8A8_UINT && r.format!=DXGI_FORMAT_R8G8B8A8_UNORM &&
            r.format!=DXGI_FORMAT_R8G8B8A8_SNORM && r.format!=DXGI_FORMAT_R8G8B8A8_SINT) ||
           r.offset>=r.stride || r.stride-r.offset<4)return r;
        unsigned mask{},min=255,max{},lanes{};
        const size_t count=s.vb.size()/r.stride;
        for(unsigned v:s.triangles()) {
            if(v>=count)return r;
            const auto* p=&s.vb[size_t(v)*r.stride+r.offset];
            for(unsigned i=0;i<4;++i) {
                const unsigned n=p[i];
                min=std::min(min,n);max=std::max(max,n);
                if(n<32)mask|=1u<<n;
                if(n)lanes|=1u<<i;
            }
        }
        r.first=min;r.mask=mask;r.limit=max+1;r.prefix=lanes;r.mode=5;
        return r;
    }
    static void header(FILE* f) noexcept {
        std::fputs(" adSkinStorage adSkinFormat adSkinWeight adSkinStride adSkinAt adSkinFields"
                   " adSkinMask adSkinMin adSkinEnd adSkinLanes adSkinRows adSkinStaticEnd adSkinAccess"
                   " adSkinFirst adSkinLast adSkinMod adSkinOps adSkinUnclear adSkinInput"
                   " adSkinIssue adSkinProven",f);
    }
    void record(FILE* f) const noexcept {
        std::fprintf(f," %u %u %u %u %u %u %u %u %u %u",mode,format,weights,stride,offset,influences,
                     mask,first,limit,prefix);
        std::fprintf(f," %u %u %u %u %u %u %u %u %u",access.declared,access.fixedLast,access.dynamic,
                     access.first,access.last,access.shape,access.ops,access.indirect,access.input);
        std::fprintf(f," %u %u",unsigned(access.issue),access.address.first);
    }
};

// One certificate belongs to the entire immutable draw key. Its owner
// retains the actual vertex/index buffers, input layout and shader. It
// can be shared only across a verified unique linkage. No stationarity
// is cached. The real and displayed transforms are checked each time.
struct JointCertificate {
    static constexpr uint64_t rejected=~uint64_t{};
    std::atomic<uint64_t> stamp{};
    bool known() const noexcept {return stamp.load(std::memory_order_relaxed)!=0;}
    void publish(JointAddress a,unsigned mask=1) noexcept {
        unsigned high=0;
        for(unsigned left=mask;left>1;left>>=1)++high;
        const uint64_t word=mask && a && a.rows<=4096 && a.first<a.rows && a.first+4*high+3<=a.rows ?
            (uint64_t(mask)<<32)|(a.rows<<16)|a.first : rejected;
        uint64_t empty{};
        if(!stamp.compare_exchange_strong(empty,word,std::memory_order_relaxed) && empty!=word)
            stamp.store(rejected,std::memory_order_relaxed);
    }
    unsigned row(unsigned bytes) const noexcept {
        const auto w=stamp.load(std::memory_order_relaxed);
        return !w || w==rejected || bytes%16 || ((w>>16)&65535)>bytes/16 ? 0 : unsigned(w&65535);
    }
    unsigned bones() const noexcept {
        const auto w=stamp.load(std::memory_order_relaxed);
        return w==rejected ? 0 : unsigned(w>>32);
    }
    // Use the same three sets of landmarks as the normal matcher. Only
    // omit rows proven unreachable on this exact draw. The interpolated
    // pose can include non-orthogonal matrices. Check every position in
    // both comparisons, without averaging away a single extreme motion.
    bool samePrefix(unsigned bytes,unsigned projection,const PoseLandmarks& before,
                    const PoseLandmarks& current,const PoseLandmarks& shown) const noexcept {
        const auto w=stamp.load(std::memory_order_relaxed);
        const unsigned r=unsigned(w&65535),mask=unsigned(w>>32),n=current.count;
        if(!mask || w==rejected || bytes%16 || ((w>>16)&65535)>bytes/16 ||
           r<4 || projection>r-4 || n<3 || n>PoseLandmarks::limit || mask>>n ||
           r!=before.first || r!=current.first || r!=shown.first ||
           n!=before.count || n!=shown.count)return false;
        for(unsigned j=0;j<n;++j) if(mask&(1u<<j)) {
            const auto nearEnough=[&](const PoseLandmarks& pose) {
                return (pose.point[j]-current.point[j]).norm2()<68.f*68.f;
            };
            if(!nearEnough(before) || !nearEnough(shown))return false;
        }
        return true;
    }
    // With a verified address set, orthogonality is no longer needed to
    // find the joints. Even the midpoint between two valid rotations
    // may have non-orthogonal axes. Bound deformation of all three rows
    // and the position for EVERY index in both time intervals.
    enum Failure : unsigned {
        Bounds=1, Nonfinite=2, Scale=4, Skew=8, Flip=16, Basis=32, Travel=64,
        FromSample=128, FromDisplay=256
    };
    unsigned compare(unsigned bytes,unsigned projection,const uint8_t* before,
                     const uint8_t* current,const uint8_t* shown) const noexcept {
        const auto w=stamp.load(std::memory_order_relaxed);
        const unsigned r=unsigned(w&65535);
        unsigned mask=unsigned(w>>32);
        if(!mask || w==rejected || bytes%16 || ((w>>16)&65535)>bytes/16 ||
           !before || !current || !shown || r<4 || projection>r-4)return Bounds;
        const auto load=[](const uint8_t* ptr,scenery::RigidBlock& out,float& determinant) -> unsigned {
            std::memcpy(out.data.data(),ptr,sizeof out.data);
            for(float v:out.data)if(!(std::abs(v)<1.e8f))return Nonfinite;
            const auto x=out.row(0),y=out.row(1),z=out.row(2);
            const float a=x.norm2(),b=y.norm2(),c=z.norm2();
            if(!(std::min({a,b,c})>1.e-8f && std::max({a,b,c})<1.e7f))return Scale;
            determinant=x.cross(y).dot(z);
            // At least 90% of the volume of orthogonal axes of these lengths.
            if(!(determinant*determinant>.81f*a*b*c))return Skew;
            return 0;
        };
        unsigned why=0;
        for(unsigned j=0;mask;mask>>=1,++j) {
            if(!(mask&1u))continue;
            const unsigned at=16*(r+4*j);
            scenery::RigidBlock b;
            float det{};
            if(const auto reason=load(current+at,b,det)) {why|=reason;continue;}
            const auto check=[&](const uint8_t* p) -> unsigned {
                scenery::RigidBlock a;
                float d{};
                if(const auto reason=load(p+at,a,d))return reason;
                if((det<0)!=(d<0))return Flip;
                unsigned failed=0;
                for(unsigned i=0;i<3;++i) {
                    const auto x=a.row(i),y=b.row(i);
                    if(!((x-y).norm2()<.09f*std::min(x.norm2(),y.norm2())))failed|=Basis;
                }
                if(!((a.translation()-b.translation()).norm2()<16.f))failed|=Travel;
                return failed;
            };
            if(const auto reason=check(before))why|=reason|FromSample;
            if(const auto reason=check(shown))why|=reason|FromDisplay;
        }
        return why;
    }
    bool agrees(unsigned bytes,unsigned projection,const uint8_t* before,
                const uint8_t* current,const uint8_t* shown,bool full=false) const noexcept {
        const auto w=stamp.load(std::memory_order_relaxed);
        const unsigned r=unsigned(w&65535);
        unsigned mask=unsigned(w>>32);
        if(!mask || w==rejected || bytes%16 || ((w>>16)&65535)>bytes/16 || (!full && mask!=1))return false;
        if(!before || !current || !shown || r<4 || projection>r-4)return false;
        // Require every referenced joint to be close, instead of averaging
        // a heuristic prefix. Check both endpoints and the displayed pose.
        for(unsigned j=0;mask;mask>>=1,++j) {
            if(!(mask&1u))continue;
            const unsigned at=16*(r+4*j);
            scenery::RigidBlock a,b,c;
            if(!a.read(before+at) || !b.read(current+at) || !c.read(shown+at))return false;
            const auto stableTransform=[&](const scenery::RigidBlock& q) {
                for(unsigned i=0;i<3;++i) {
                    const float limit=full ? .09f*b.row(i).norm2() : .002f*.002f;
                    if(!((b.row(i)-q.row(i)).norm2()<limit))return false;
                }
                return (b.translation()-q.translation()).norm2()<(full ? 16.f : .05f*.05f);
            };
            if(!stableTransform(a) || !stableTransform(c))return false;
        }
        return true;
    }
};
} // namespace vr::audit
