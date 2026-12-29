// Immutable registry declarations, with no GPU, graphics context or headset.
#ifndef GW2VR_TEST_LAYOUT_SHARE
#define GW2VR_TEST_LAYOUT_SHARE
#endif
#include "RigidScene.h"
#include "VertexInput.h"
#include "CalibrationCache.h"
#include <cstdio>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace {
using namespace vr;
using Fields=std::vector<Attribute>;
using Registry=std::shared_ptr<const Fields>;
using Layout=decltype(Snapshot::layout);
static_assert(std::is_nothrow_move_constructible_v<Layout>);
static_assert(!std::is_convertible_v<Layout&,Fields&>);
// NativeStereo::vertex chooses between an authored normal and a snapshot.
// The conditional must still bind a reference, including on a cache hit.
static_assert(std::is_same_v<decltype(true ? std::declval<const Fields&>() :
                                       std::declval<const Layout&>()),const Fields&>);
void expect(bool value,const char* why) {if(!value)throw std::runtime_error(why);}

Registry declaration() {
    return std::make_shared<const Fields>(Fields{
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,0},
        {"TEXCOORD_WITH_A_LONG_NAME",3,DXGI_FORMAT_R32G32_FLOAT,0,1,1}
    });
}
Snapshot capture(const Registry& registry) {
    Snapshot d;
    d.layout.capture(registry);
    d.stride=12;d.instanceStride=8;
    d.instances.resize(8);d.vb.resize(36);
    return d;
}
void normalized(bool on) {
    audit::layoutShare.arm(on);
    const auto source=declaration();
    const auto original=capture(source);
    const auto another=capture(source);
    const auto& fields=original.layout.fields();
    expect((&fields==source.get())==on && (&fields==&another.layout.fields())==on,
           "Wrong registry ownership");
    expect(original.validInputRows() && !scenery::skinned(original),"Invalid original stream");
    VertexInput cached{original.layout,{}};
    expect(cached.matches(original.layout) && cached.fields.data()!=fields.data(),
           "Replay cache must keep its own declaration");
    auto split=original;
    split.splitVertices=true;
    split.instances.resize(24);
    expect(!split.validInputRows(),"Split stream accepted an instance step");
    for(auto& a:split.layout)a.step=0;
    expect(split.validInputRows() && !cached.matches(split.layout) &&
           split.layout.fields()[1].step==0 && original.layout[1].step==1 &&
           another.layout[1].step==1 && (*source)[1].step==1,
           "Per-vertex normalization changed a sibling or the registry");
    expect(audit::layoutShare.detached==unsigned(on) &&
           audit::layoutShare.shared==(on?2u:0u) && audit::layoutShare.copied==(on?0u:2u),
           "Read-only consumers detached a layout or lost a control copy");
    auto altered=another;
    altered.layout[1].semantic="BLENDWEIGHTS";
    expect(scenery::skinned(altered) && !scenery::skinned(another) &&
           !cached.matches(altered.layout) && cached.matches(another.layout),
           "Semantic change escaped its snapshot");
}
void lifetime() {
    audit::layoutShare.arm(true);
    auto source=declaration();
    std::weak_ptr<const Fields> weak=source;
    auto first=capture(source);
    Snapshot second;
    second.layout=first.layout;
    source.reset();
    audit::layoutShare.arm(false);
    auto moved=std::move(first);
    expect(!weak.expired() && &moved.layout.fields()==&second.layout.fields() &&
           moved.layout.fields()[1].semantic=="TEXCOORD_WITH_A_LONG_NAME",
           "Registry teardown or a switch change invalidated an outstanding draw");
    moved.layout.clear();
    expect(!weak.expired(),"Released another draw's reference");
    second.layout={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,0}};
    expect(weak.expired(),"A layout survived its last snapshot");
    source=declaration();
    weak=source;
    moved.layout.capture(source);
    source.reset();
    expect(weak.expired() && moved.validInputRows(),"Control kept a registry reference");
}
void bounds() {
    audit::layoutShare.arm(true);
    for(std::size_t count:{0u,1u,32u,33u}) {
        auto fields=std::make_shared<const Fields>(count,Attribute{"POSITION"});
        auto d=capture(fields);
        expect(d.layout.size()==count && (&d.layout.fields()==fields.get())==(count>=1 && count<=32),
               "An unsupported declaration was shared");
        d.layout.capture({});
        expect(d.layout.empty(),"Reassignment retained stale input");
    }
}
} // namespace

int main() try {
    normalized(false);
    normalized(true);
    lifetime();
    bounds();
    std::puts("PASS: immutable snapshot layouts, control copies and private split-stream normalization.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Snapshot layout failed: %s\n",e.what());
    return 1;
}
