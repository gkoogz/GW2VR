#ifndef GW2VR_TEST_PIXEL_DELTA
#error PixelDeltaTests requires GW2VR_TEST_PIXEL_DELTA
#endif
#include "SurfacePages.h"
#include <cstdio>
#include <stdexcept>

namespace {
using namespace vr;
void expect(bool pass,const char* message) {
    if(!pass) throw std::runtime_error(message);
}
void identity() {
    PixelTable a,b;
    pixelDelta.enabled=false;
    expect(!a.begin(1),"disabled table accepted a scene");
    pixelDelta.enabled=true;
    pixelDelta.reset();
    expect(a.begin(1) && b.begin(2),"failed to start independent lanes");
    std::vector<uint8_t> raw(32,0x35);
    const auto collision=[](const uint8_t*,size_t) noexcept {return uint64_t(42);};
    PixelRef saved;
    {
        PixelCounts counts;
        saved=a.intern(raw.data(),raw.size(),collision,counts);
        expect(saved && saved->bytes==raw,"first exact copy");
        expect(a.begin(1) && a.intern(raw.data(),raw.size(),collision,counts)==saved,"poll retry");
        raw.back()^=1;
        auto changed=a.intern(raw.data(),raw.size(),collision,counts);
        expect(changed && changed!=saved && changed->bytes==raw && saved->bytes!=raw,"last byte was ignored");
        expect(!a.intern(raw.data(),16,collision,counts),"full bucket should fall back");
        auto other=b.intern(raw.data(),raw.size(),collision,counts);
        expect(other && other!=changed,"lanes shared a table");
        Snapshot input;
        input.material=std::make_shared<Material>();
        input.material->program=std::make_shared<PixelProgram>();
        input.material->program->constants=3;
        input.material->sharedConstants[0]=saved;
        input.material->sharedConstants[1]=changed;
        ConstantPage page(512);
        ConstantRanges row{};
        expect(page.material(input,row) && row.first[1]!=row.first[2] && page.unique()==2,
               "different blocks with the same key aliased in the packet");
    }
    expect(pixelDelta.offered==5 && pixelDelta.repeated==1 && pixelDelta.savedBytes==32 &&
           pixelDelta.skipped==1 && !pixelDelta.packedHits,"incorrect capture counters");
    PixelCounts counts;
    raw.back()^=1;
    expect(a.begin(3) && a.intern(raw.data(),raw.size(),collision,counts)==saved,"lost alternating lane hit");
    expect(a.begin(5) && a.begin(7) && a.intern(raw.data(),raw.size(),collision,counts)!=saved,
           "cold entry survived");
    auto current=a.intern(raw.data(),raw.size(),collision,counts);
    expect(current && a.begin(11) && a.intern(raw.data(),raw.size(),collision,counts)!=current,
           "gap kept a previous visit");
    pixelDelta.enabled=false;
    expect(!a.begin(12) && saved->bytes==raw,"disabled trial invalidated a live packet");
}
void packing() {
    pixelDelta.enabled=true;
    pixelDelta.reset();
    PixelTable table;
    PixelCounts counts;
    expect(table.begin(6),"no capture table");
    Snapshot s;
    s.cb.assign(16,0x19);
    s.material=std::make_shared<Material>();
    auto& m=*s.material;
    m.program=std::make_shared<PixelProgram>();
    m.program->constants=0xb;
    m.sharedConstants[0]=table.intern(s.cb.data(),s.cb.size(),ConstantPage::keyFor,counts);
    m.sharedConstants[1]=m.sharedConstants[0];
    m.constants[3].assign(272,0xef);
    expect(m.constant(0)==s.cb && m.constant(2).empty() && m.constant(3)==m.constants[3],"material fallback");
    table.clear();
    std::weak_ptr<const PixelBlock> lifetime=m.sharedConstants[0];
    {
        ConstantPage page(768);
        ConstantRanges r{};
        expect(page.add(s.cb,r,0) && page.material(s,r),"packed row rejected");
        expect(r.first[0]==0 && r.first[1]==0 && r.first[2]==0 && r.first[4]==16 &&
               r.count[0]==16 && r.count[1]==16 && r.count[2]==16 && !r.count[3] &&
               r.count[4]==32 && page.unique()==2 && page.bytes()==768,"wrong slot or padded length");
        expect(!page.add(s.cb,r,1,m.sharedConstants[0]) && !page.add(m.constant(0),r,0,m.sharedConstants[0]),
               "unrelated data or VS constants accepted a PS proof");
        auto again=m;
        m.sharedConstants={};
        expect(again.constant(0)==s.cb,"copy lost shared input");
        again.sharedConstants={};
        expect(!lifetime.expired(),"packet did not pin its proof");
        m.constants[0].assign(16,0x28);
        expect(!page.material(s,r) && page.bytes()==768 && page.unique()==2,"full page bypassed the limit");
        expect(page.add(s.cb,r,0) && r.first[0]==0,"full page damaged an earlier draw");
    }
    expect(lifetime.expired() && pixelDelta.packedHits==1,"packet identity or release");
    ConstantPage fresh(256);
    ConstantRanges row{};
    m.program->constants=1;
    expect(fresh.material(s,row) && fresh.unique()==1 && row.first[1]==0,"new page inherited a binding");
}
void bounds() {
    PixelTable table;
    PixelCounts counts;
    expect(table.begin(1),"no table");
    std::vector<uint8_t> bytes(65536);
    const auto key=[](const uint8_t* p,size_t) noexcept {return uint64_t(*p);};
    for(size_t size:{0u,15u,65552u})
        expect(!table.intern(bytes.data(),size,key,counts),"invalid size accepted");
    expect(!table.intern(nullptr,16,key,counts),"missing data accepted");
    for(unsigned i=0;i<PixelTable::limit/bytes.size();++i) {
        bytes[0]=uint8_t(i);
        expect(bool(table.intern(bytes.data(),bytes.size(),key,counts)),"premature capacity refusal");
    }
    bytes[0]=255;
    expect(!table.intern(bytes.data(),bytes.size(),key,counts),"retention cap exceeded");
    bytes[0]=1;
    expect(bool(table.intern(bytes.data(),bytes.size(),key,counts)),"full table lost a hit");
    expect(table.begin(2) && table.begin(3),"cold reset failed");
    bytes[0]=255;
    expect(bool(table.intern(bytes.data(),bytes.size(),key,counts)),"cold storage was not reclaimed");
}
}
int main() try {
    identity();
    packing();
    bounds();
    std::puts("PASS: exact pixel constants, packet packing, collisions, lane resets, bounded fallback.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
