// Included by WorldTransitionTests.cpp only. Drive the actor at 15 posts/s
// with a fixed camera. A step moves the projected model exactly two pixels.
// Read both sides of a streamed attachment and of the skinned torso, in
// both eyes, from the final colour targets. Keep just the edge positions.
struct VisiblePlayer {
    struct Post {uint64_t tick;int step;};
    using Edges=std::array<int,8>;
    struct Sample {uint64_t tick;Edges edges;unsigned reads;bool changed;};
    std::array<Post,512> posts{};
    std::array<Sample,4096> samples{};
    unsigned count{},pairs{},reads{};
    Edges current{};
    bool enabled{};
    // The head thread resamples a wider picture, so an edge can round to the
    // next pixel on either side. A pose that lags by one step of this back
    // and forth walk would spread the edges by four.
    int rounding{};
    bool within(int a,int b,int limit) const {return std::abs(a-b)<=limit;}

    // Producer thread. The ping-pong trajectory includes direction changes.
    float motion(unsigned serial) {
        const int step=7-std::abs(14-int(serial%28));
        expect(count<posts.size(),"Visible player input overflow");
        posts[count++]={GetTickCount64(),step};
        return .025f*step;
    }
    // Both callbacks run serially on the stereo worker.
    void eye(unsigned side,const uint8_t* bytes,unsigned w,unsigned h,unsigned pitch) noexcept {
        if(side>1 || w!=268 || h!=240 || pitch<4*w)return;
        for(unsigned part=0;part<2;++part) {
            const auto* row=bytes+size_t(part?109:91)*pitch;
            int lo=int(w),hi=-1;
            for(int x=0;x<int(w);++x) {
                const auto* p=row+4*x;
                if(p[0]>200 && p[1]>130 && p[2]<90) {
                    lo=std::min(lo,x);
                    hi=x;
                }
            }
            if(hi-lo<30 || hi-lo>36)return;
            const unsigned i=4*side+2*part;
            current[i]=lo;
            current[i+1]=hi;
        }
        reads|=1u<<side;
    }
    void sample(const scenery::PlayerEvidence& body) noexcept {
        if(pairs<samples.size())samples[pairs]={body.presented,current,reads,body.changed!=0};
        ++pairs;
        reads=0;
    }
    // After join. The two ticks come from different places in the capture.
    // Accept one coarse Windows tick of difference, never a neighbouring
    // 66 ms post. Count ambiguous samples explicitly and bound their share.
    void verify(unsigned expected) const {
        expect(pairs==expected && pairs>1 && pairs<=samples.size(),"Missing visible player pairs");
        Edges origin{},low{},high{};
        unsigned checked{},steps{},repeated{},skipped{},ambiguous{};
        for(unsigned i=0;i<pairs;++i) {
            const auto& pair=samples[i];
            expect(pair.tick && pair.reads==3,"Missing visible player or part in one eye");
            const Post* post=nullptr;
            bool two=false; // the game was late and posted twice at once
            for(unsigned j=0;j<count;++j) {
                const auto t=posts[j].tick;
                if((t>pair.tick ? t-pair.tick : pair.tick-t)>20)continue;
                two=post!=nullptr;
                post=&posts[j];
                if(two)break;
            }
            if(two) {post=nullptr;++ambiguous;}
            if(post) {
                for(unsigned k=0;k<origin.size();++k) {
                    const auto edge=pair.edges[k]-2*post->step;
                    if(!checked)origin[k]=edge;
                    low[k]=checked?std::min(low[k],edge):edge;high[k]=checked?std::max(high[k],edge):edge;
                    if(!within(high[k],low[k],2*rounding)) {
                        std::printf("Pose %u, edge %u, step %+d, source age %+lld ms, measured %d px, "
                                    "expected %d px, spread %d through %d.\n",i,k,post->step,
                                    static_cast<long long>(pair.tick)-static_cast<long long>(post->tick),
                                    pair.edges[k],origin[k]+2*post->step,low[k],high[k]);
                        expect(false,"Eye image disagrees with source pose displacement");
                    }
                }
                ++checked;
            }
            if(!i)continue;
            const auto& prev=samples[i-1];
            if(pair.tick<prev.tick || pair.changed!=(pair.tick!=prev.tick))
                std::printf("Pair %u of %u. Pose time %lld after the one before, marked changed %d, moved %d.\n",i,pairs,
                            static_cast<long long>(pair.tick-prev.tick),int(pair.changed),pair.edges[0]-prev.edges[0]);
            expect(pair.tick>=prev.tick && pair.changed==(pair.tick!=prev.tick),"Incorrect pose timestamp");
            const int dx=pair.edges[0]-prev.edges[0];
            for(unsigned k=1;k<origin.size();++k)
                expect(within(pair.edges[k]-prev.edges[k],dx,2*rounding),"Eyes, body and attachment moved separately");
            if(!pair.changed) {
                expect(std::abs(dx)<=rounding,"Visible movement on a repeated pose");
                ++repeated;
            } else if(dx)++steps;
            else ++skipped; // two inputs may straddle a direction change
        }
        std::printf("Visible player. Measured %u, source matched %u, moved %u, repeated %u, same position %u, ambiguous %u.\n",
                    pairs,checked,steps,repeated,skipped,ambiguous);
        expect(checked*20>=pairs*19 && steps>10 && steps>5*skipped,
               "Pose counter advanced without visible motion");
    }
};
VisiblePlayer visible;
