// Repeat stationary-hand keypresses during a previously recorded walk.
// There is no key injection here. Ring placement uses the producer's
// cropped, delayed depth. Scoring alone sees the present depth plane.
namespace cast_replay {
struct Error {
    unsigned n{},miss10{},miss25{},miss100{},sky{};
    double capped{};
    void add(double metres) {
        ++n;miss10+=metres>.1;miss25+=metres>.25;miss100+=metres>1;
        sky+=!std::isfinite(metres);
        capped+=std::min(5.,metres);
    }
    void report(const char* label) const {
        const double inv=1./std::max(1u,n);
        std::printf("%-13s %7u %7.3f %8.2f %8.2f %8.2f %7.2f\n",
                    label,n,capped*inv,100*miss10*inv,100*miss25*inv,100*miss100*inv,100*sky*inv);
    }
};
struct Scores {
    Error before,after,ring,still;
    unsigned pairs{},proposed{},accepted{},missing{},supported{},changed{};
    void report() const {
        std::printf("%u sampled contacts, %u on fitted surfaces. %u key probes, %u no finite point, "
                    "%u matched the submitted pair, %u picked a different game pixel.\n",
                    pairs,supported,proposed,missing,accepted,changed);
        std::puts("Error (m)      samples  mean<=5  %>10cm  %>25cm    %>1m  %empty");
        ring.report("ring-depth");
        still.report("ray-depth");
        before.report("pose-at-key");
        after.report("submitted");
    }
};
// Scores distance from the ring in the previously submitted pose to
// the surface under the integer GW2 client pixel in the new game pose.
// Downsampled depth is point sampled. Include edges and newly occluding
// geometry. None of this estimates whether a skill is in range or legal.
double error(const PresentedPick& ring,const ::Sample& s,const Plane& plane,PointerMap::Pixel px) {
    if(plane.id!=unsigned(s.serial))return INFINITY;
    const float u=(px.x+.5f)/s.width,v=(px.y+.5f)/s.height;
    const float phase=.5f/plane.step;
    const float d=plane.value(u*plane.w-phase,v*plane.h-phase);
    if(!(d>0 && d<.998f))return INFINITY;
    const float z=d*plane.farZ;
    const float hit[]{(2*u-1)*s.lens.tanX*z,(1-2*v)*s.lens.tanY*z,z};
    CameraDelta delta{};
    require(relativeCamera(ring.source.camera(),s.camera,delta),"Invalid cast camera");
    const auto diff=[&](int k) {
        return delta.translation[k]-hit[k]+ring.local[0]*delta.rotation[k]+
            ring.local[1]*delta.rotation[k+3]+ring.local[2]*delta.rotation[k+6];
    };
    return std::hypot(diff(0),diff(1),diff(2));
}

struct Lane {
    Track<PointerAim> track;
    FrameInfo source{};
    ::Sample capture{};
    PresentedPick shown{};
    int x{},y{};
    void pair(const Pose& v,const std::array<Plane,capacity>& depths,Scores& score) {
        shown={};
        if(!source.sequence || v.tick<capture.tick || v.tick-capture.tick>150)return;
        auto f=source;
        if(!locatePointer(f,v.rig,v.tick))return;
        shown=PresentedPick::ring(f,v.tick);
        const auto& depth=depths[capture.serial%capacity];
        if(!shown.time || depth.id!=unsigned(capture.serial))return;
        ++score.pairs;
        score.ring.add(error(shown,capture,depth,{int(f.cursorX*capture.width),int(f.cursorY*capture.height)}));
    }
    void sourceAndProbe(const ::Sample& s,const PointerRig& rig,int k,const std::array<Plane,capacity>& depths,
                        Scores& score,bool early) {
        const auto& latest=depths[s.serial%capacity];
        x=int(s.width*(.29f+.0525f*(k%9)));
        y=int(s.height*(.54f+.051f*(k/9)));
        // The sensor and camera have separate clocks. Leave motion
        // between them intact even if an axis differs by a few metres.
        const auto hit=track.point(s,depths[s.measured%capacity],x,y,false,early?&latest:nullptr);
        const auto map=track.aim.mapping();
        source={};
        if(!hit.z || !s.current)return;
        const auto& read=track.history[s.serial%capacity];
        source.lens=s.lens;source.camera=s.camera;source.generation=rig.generation;
        source.mapped=true;source.sequence=s.serial;source.capturedMs=s.tick;
        source.cursorContact=hit;source.cursorX=read.u;source.cursorY=read.v;
        auto& g=source.grid;
        g=map.projection.grid(hit,read.mouseX,read.mouseY,s.width,s.height);
        g.epoch=rig.epoch;g.orbit=rig.orbit;g.inverseMetres=map.projection.inverseMetres;
        capture=s;
        score.supported+=bool(map.surface);
        if(latest.id!=unsigned(s.serial))return;
        ++score.proposed;
        const auto now=PresentedPick::ring(source,s.tick);
        if(now.time)score.still.add(error(now,s,latest,{int(read.u*s.width),int(read.v*s.height)}));
        if(!shown.time){++score.missing;return;}
        const auto input=PointerInput::bind(map,s.camera,rig);
        const auto old=input.updated(rig,s.tick).pixel(x,y,s.width,s.height);
        PointerMap::Pixel output{};
        const auto answer=resolveWorld(input,rig,shown,s.tick,0,x,y,s.width,s.height,output);
        if(answer==AimSource::None){++score.missing;return;}
        if(answer==AimSource::Presented)++score.accepted;
        score.changed+=output.x!=old.x || output.y!=old.y;
        score.before.add(error(shown,s,latest,old));
        score.after.add(error(shown,s,latest,output));
    }
};

void run(const Path& root,const std::vector<std::string>& series,bool early) {
    struct Take {std::vector<Pose> views;size_t eye{},at{};Scores marks{};};
    std::vector<Take> takes;
    for(const auto& name:series) {
        require(name.size()==2 && name.find_first_not_of("0123456789")==std::string::npos,"Use two digit take IDs");
        auto path=poses(root/"series"/name,true);
        require(takes.empty() || takes.back().views.back().tick<path.front().tick,"Choose ordered non-overlapping takes");
        for(auto& v:path)v.rig.ui={HudPlacement::fit(16.f/9.f,100,51.5f,40),{}};
        takes.push_back({std::move(path)});
    }
    auto input=table(root/"mouse-rays.tsv","id tick ms k steer ");
    const auto path=root/"pointer-planes.bin";
    require(std::filesystem::file_size(path)<=2400000000ull,"Invalid depth file size");
    std::ifstream file(path,std::ios::binary);
    std::array<Plane,capacity> depths;
    Plane next;
    bool pending=next.next(file);
    require(pending,"No planes");
    std::vector<Lane> hands(63);
    size_t index=0;
    unsigned prior=0;
    std::string line;
    while(std::getline(input,line)) {
        unsigned id{},probe{};
        uint64_t tick{};
        double elapsed{};
        std::istringstream header(line);
        require(bool(header>>id>>tick>>elapsed>>probe),"Invalid probe header");
        if(probe)continue;
        require(id>prior,"Missing or unordered sample");prior=id;
        while(index<takes.size() && tick>takes[index].views.back().tick) {
            ++index;hands.assign(63,Lane{});
        }
        if(index==takes.size())break;
        auto& t=takes[index];
        if(tick<t.views.front().tick)continue;
        ::Sample s;
        require(s.parse(line,t.views,t.at),"Unusable camera");
        while(pending && next.id<=id) {
            if(next.id+capacity>id)next.centre();
            std::swap(next,depths[next.id%capacity]);
            pending=next.next(file);
        }
        // Publish only pairs drawn before this game tick. At a shared
        // Windows timestamp we cannot know which one finished first.
        while(t.eye<t.views.size() && t.views[t.eye].tick<tick) {
            for(auto& hand:hands)hand.pair(t.views[t.eye],depths,t.marks);
            ++t.eye;
        }
        const auto& rig=t.views[t.at].rig;
        s.head=rig.view(s.feet);
        std::copy_n(rig.arm,3,s.arm);
        // A debug panel may have mouse focus in the recorded game. These
        // are hypothetical free world hands, independent of that focus.
        s.current=tick>=rig.time && tick-rig.time<=120;
        if(!s.current){hands.assign(63,Lane{});continue;}
        for(int k=0;k<int(hands.size());++k)
            hands[k].sourceAndProbe(s,rig,k,depths,t.marks,early);
    }
    for(size_t i=0;i<takes.size();++i) {
        std::printf("Take %s, %s. Recorded cameras and reduced depth, simulated hands and key timing.\n",
                    series[i].c_str(),early?"same-frame depth":"recorded read timings");
        takes[i].marks.report();
        require(takes[i].marks.pairs && takes[i].marks.proposed,"No depth for this take");
    }
}
} // namespace cast_replay
