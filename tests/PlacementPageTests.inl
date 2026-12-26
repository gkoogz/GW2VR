// Additional checks for the second vertex stream on the private eye device.
void placementRows(Scene& scene) {
    auto program=std::make_shared<Program>();
    program->code=compile(R"(
        cbuffer Camera : register(b0) {float4 lens;};
        struct V {float4 pos:SV_Position; float2 uv:TEXCOORD0;};
        V main(float3 p:POSITION,float2 delta:TEXCOORD0) {
            V o; o.pos=float4(p.xy*.55+delta*p.z,p.z*lens.x+lens.y,p.z);
            o.uv=lens.zw; return o;
        })","vs_5_0");
    for(unsigned i=0;i<3;++i) {
        auto& d=scene.draws[i];
        d.vs=program;
        d.layout.push_back({"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,1,1});
        d.instanceCount=2;
        d.instanceStride=8;
        float moves[]{.04f*i,.39f+.06f*i,-.04f*i,-.26f+.18f*i};
        d.instances.resize(sizeof(moves));
        std::memcpy(d.instances.data(),moves,sizeof(moves));
    }
}

void comparePlacements(Device& eyes,Target& target,Scene scene) {
    placementRows(scene);
    auto* dev=eyes.dev.Get();
    auto& a=scene.draws;
    SurfaceMesh other=scene.mesh;
    std::swap(other.parts.front(),other.parts.back());
    other.parts.push_back(other.parts.front());
    auto bytes=a[1].instances;
    // Copy the input once more with a different order. Two placements
    // in one page must compare unequal, and the same bytes in different
    // pages and at different offsets must still compare equal.
    PlacementPage first,next;
    PlacementPage::Key red,green,second,changed;
    ComPtr<ID3D11Buffer> gpu,otherGpu;
    UINT offset=0;
    expect(first.build(dev,a,scene.mesh,{}) && first.bytes()==48 && first.rows()==3 &&
           first.bind(0,gpu,offset,red) && !offset && first.bind(1,otherGpu,offset,green) &&
           offset==16 && gpu==otherGpu && !red.equal(green),"placement identity by address");
    expect(next.build(dev,a,other,{}) && next.bytes()==48 && next.rows()==3 &&
           next.bind(0,otherGpu,offset,second) && gpu!=otherGpu && offset==32 && red.equal(second),
           "placement equality changed with order");
    a[0].instances[7]^=1;
    expect(next.build(dev,a,other,{}) && next.bind(0,otherGpu,offset,changed) &&
           !red.equal(changed) && red.equal(second),"old frame aliased a later upload");
    a[0].instances[7]^=1;
    scenery::InstancePlan tail;
    tail.groups.push_back({1,8,1000,bytes});
    expect(next.build(dev,a,other,tail) && next.rows()==2 && !next.bind(1,otherGpu,offset,changed),
           "page consumed an independent placement tail");
    a[0].splitVertices=true;
    expect(!next.build(dev,a,other,tail) && !next.bind(0,otherGpu,offset,changed),
           "split stream or stale slice packed");
    a[0].splitVertices=false;
    a[1].instances.pop_back();
    expect(next.build(dev,a,scene.mesh,{}) && !next.bind(1,otherGpu,offset,changed),
           "incomplete row should take the rejecting path");
    a[1].instances=bytes;
    a[0].instances.resize(8);a[0].instanceCount=1;
    expect(next.build(dev,a,scene.mesh,{}) && next.bind(1,otherGpu,offset,changed) && offset==16,
           "byte offsets must keep the alignment of subsequent rows");
    {
        auto rows=std::vector<Snapshot>(18,a[1]);
        auto mesh=scene.mesh;
        mesh.parts.resize(rows.size(),mesh.parts.front());
        for(unsigned n=0;n<rows.size();++n) {
            mesh.parts[n].draw=n;
            rows[n].instances.resize(PlacementPage::maxRow+(!n?8:0));
            rows[n].instanceCount=UINT(rows[n].instances.size()/rows[n].instanceStride);
        }
        expect(next.build(dev,rows,mesh,{}) && next.rows()==16 && next.bytes()==PlacementPage::maxBytes &&
               !next.bind(0,otherGpu,offset,changed) && next.bind(16,otherGpu,offset,changed) &&
               offset==PlacementPage::maxBytes-PlacementPage::maxRow && !next.bind(17,otherGpu,offset,changed),
               "row or page limit bypassed");
        auto invalid=changed;
        invalid.offset=UINT(-1);
        expect(!invalid.equal(invalid) && !invalid.equal(changed) && !changed.equal(invalid) &&
               !next.build(nullptr,rows,mesh,{}) && !next.rows() && !next.bytes() &&
               !next.bind(16,otherGpu,offset,changed),"invalid row or stale backing page");
    }
    // Leave a previously bound page alive while replacing later calls.
    const bool prior=switches::placementPages.on();
    NativeStereo old,packed,altered;
    LiveSwitch::set("placement-pages",false);
    old.init(dev,a,scene.mesh);
    LiveSwitch::set("placement-pages",true);
    packed.init(dev,a,scene.mesh);
    std::swap(a[1].instances,a[2].instances);
    altered.init(dev,a,scene.mesh);
    expect(!old.placementRows() && !old.failed() && !packed.failed() && packed.placementRows()==3 &&
           packed.placementBytes()==48 && packed.count()==3 && packed.instances()==5,
           "did not execute both placement routes");
    for(float ipd:{-.032f,.032f}) for(bool reuse:{true,false}) {
        const auto control=target.render(old,ipd,false,reuse);
        const auto moved=target.render(altered,ipd,false,reuse);
        const auto test=target.render(packed,ipd,false,reuse);
        expect(control.depth!=moved.depth && control.color!=moved.color,"missing independent placement witness");
        expect(test.depth==control.depth && test.color==control.color,"reordered placements in an eye");
    }
    std::swap(a[1].instances,a[2].instances);
    a[1].instances.pop_back();
    packed.init(dev,a,scene.mesh);
    expect(packed.failed()==1 && packed.count()==2 && packed.placementRows()==2,"malformed placement accepted");
    a[1].instances=bytes;
    // Exercise the actual rolling handoff. Omitting an unchanged group
    // should expose its saved copy. A one-byte change must invalidate it.
    auto history=[&](bool usePage,bool change) {
        LiveSwitch::set("placement-pages",usePage);
        Scene trial=scene;
        auto& draws=trial.draws;
        NativeStereo start,bridge,end;
        start.init(dev,draws,scene.mesh);
        start.handOffCache(bridge);
        if(change) draws[1].instances[3]^=1;
        bridge.init(dev,draws,other);
        good_render::Camera p{};
        p.front[2]=1;p.up[1]=1;
        auto q=p;q.position[2]=.5f;
        auto r=q;r.position[2]=1.2f;
        bridge.rollAngles(start,p,1000,q,1050);
        bridge.handOffCache(end);
        SurfaceMesh without=scene.mesh;
        without.parts.erase(without.parts.begin()+1);
        end.init(dev,draws,without);
        end.rollAngles(bridge,q,1050,r,1100);
        return end.rollingDraws();
    };
    const auto seen=history(false,false),lost=history(false,true);
    std::printf("Original placement history unchanged %zu changed %zu\n",size_t(seen),size_t(lost));
    expect(seen>lost && history(true,false)==seen && history(true,true)==lost,
           "wrong retained placements after page handoff");
    LiveSwitch::set("placement-pages",prior);
    std::puts("Placement pages: exact equality, independent offsets, rejected streams, two-eye color/depth and history passed");
}
