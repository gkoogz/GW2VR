// Two devices on one adapter. No game process, capture or window. This
// fixture is the only writer, so its revisions are authoritative.
struct FeedSource {
    ComPtr<ID3D11Texture2D> texture;
    DXGI_FORMAT format{};
    UINT pitch{},levels{};
    uint64_t id{},version{};
    uint64_t colors[2]{};
    void write(Device& d,UINT mip) {
        ++version;
        colors[mip]=(id<<32)|(version<<8)|mip;
        std::vector<uint64_t> data((pitch>>mip)*(64u>>mip)/8,colors[mip]);
        d.ctx->UpdateSubresource(texture.Get(),mip,nullptr,data.data(),pitch>>mip,0);
    }
    FeedSource(Device& d,unsigned index):id(index+1) {
        format=index<352?DXGI_FORMAT_BC1_UNORM:DXGI_FORMAT_BC3_UNORM;
        pitch=64*blockSize(format,format);
        levels=(index%2==0 && index<704)?2u:1u;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=desc.Height=256;desc.ArraySize=desc.SampleDesc.Count=1;
        desc.MipLevels=levels;desc.Format=format;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        check(d.gpu->CreateTexture2D(&desc,nullptr,&texture),"Create controlled mutable source");
        for(UINT i=0;i<levels;++i)write(d,i);
    }
    std::shared_ptr<TransientImage> describe() const {
        auto t=std::make_shared<TransientImage>();
        t->w=t->h=256;t->format=format;t->pitch=pitch;return t;
    }
    void verify(Device& d,const BlockViews::Record& r,const uint64_t* expected) const {
        expect(r.texture && r.image && r.image->format==format,"Wrong texture format");
        for(UINT i=0;i<=r.image->tailCount;++i) {
            TransientImage level{};
            level.w=level.h=256u>>i;level.pitch=pitch>>i;level.format=format;
            auto stage=d.staging(level);
            d.ctx->CopySubresourceRegion(stage.Get(),0,0,0,0,r.texture->surface.Get(),i,nullptr);
            d.fence();
            std::vector<uint64_t> data(level.pitch*level.h/32);
            d.read(stage.Get(),level,reinterpret_cast<BYTE*>(data.data()));
            expect(std::all_of(data.begin(),data.end(),[&](uint64_t b){return b==expected[i];}),"Stale mip");
        }
    }
};
void feedChecks(Device& game,Device& eyes) {
    BlockPublisher publisher;
    BlockReader reader;
    ResidentFeed table;
    table.epoch=1;
    FeedSource a(game,0),b(game,2);
    const auto cap=64u<<20;
    auto submit=[&](bool swap,UINT levels,uint64_t version) {
        publisher.next();
        std::vector<std::shared_ptr<TransientImage>> packet;
        for(const auto* p:{swap?&b:&a,swap?&a:&b}) {
            auto t=p->describe();
            expect(publisher.stageTracked(game.ctx.Get(),p->texture.Get(),0,*t,p==&a?levels:2,
                table,{table.epoch,p->id,p==&a?version:p->version}),"Track controlled binding");
            packet.push_back(t);
        }
        publisher.seal(game.ctx.Get());game.fence();
        return packet;
    };
    auto read=[&](const auto& packet) {
        auto v=reader.read(eyes.gpu.Get(),eyes.ctx.Get(),packet);
        expect(!v.failures && v.tiles.size()==2,"Read private bindings");
        return v;
    };
    auto first=read(submit(false,2,a.version));
    expect(!first.tiles[0].resident && table.acknowledge(1,1,first,cap),"Seed private table");
    const uint64_t saved[]{a.colors[0],a.colors[1]};
    auto held=submit(true,2,a.version);
    table.known.clear();table.bytes=0;
    auto second=read(held);
    expect(second.tiles[1].resident && second.tiles[0].resident &&
        second.tiles[1].texture==first.tiles[0].texture,"Lost pinned reference on table eviction");
    expect(table.acknowledge(1,2,second,cap) && !table.acknowledge(1,1,first,cap),"Accepted late ack");
    a.write(game,1);
    auto updated=read(submit(false,2,a.version));
    expect(!updated.tiles[0].resident && updated.tiles[1].resident,"Changed tail omitted or neighbor lost");
    a.verify(eyes,updated.tiles[0],a.colors);
    // Never acknowledge the updated packet. A subsequent send must still copy it.
    auto retry=read(submit(false,2,a.version));
    expect(!retry.tiles[0].resident && table.acknowledge(1,4,retry,cap),"Lost update after dropped packet");
    auto narrow=read(submit(false,1,a.version));
    expect(!narrow.tiles[0].resident && !narrow.tiles[0].image->tailCount,"Mips crossed view boundary");
    auto key=table.known.at(a.id).key;
    key.format=DXGI_FORMAT_BC1_UNORM_SRGB;
    expect(!table.find(key),"Changed color space reused the previous view");
    key=table.known.at(a.id).key;
    ++key.level;
    expect(!table.find(key),"Changed source mip reused the previous view");
    auto unknown=read(submit(false,2,0));
    expect(!unknown.tiles[0].resident && unknown.tiles[1].resident,"Missing revision allowed reuse");
    expect(table.acknowledge(1,6,unknown,1) && table.known.empty(),"Budget exceeded");
    auto cold=read(submit(false,2,a.version));
    expect(!cold.tiles[0].resident && !cold.tiles[1].resident,"Evicted image reused");
    table={};table.epoch=2;
    expect(!table.acknowledge(1,7,cold,cap) && !table.acknowledge(2,7,cold,cap),"Cross-visit ack");
    auto restarted=read(submit(false,2,a.version));
    expect(!restarted.tiles[0].resident && table.acknowledge(2,1,restarted,cap),"Visit reset");
    auto other=submit(false,2,a.version);
    BlockReader wrong;
    auto refused=wrong.read(game.gpu.Get(),game.ctx.Get(),other);
    expect(refused.failures && !table.acknowledge(2,2,refused,cap),"Accepted another device's private textures");
    a.verify(eyes,first.tiles[0],saved);
}
void pageChecks(Device& game,Device& eyes) {
    BlockPublisher sender;
    BlockReader receiver;
    // Two independent page sizes. Require a real handoff, even with no
    // changed textures, then keep a long-lived eye binding through edits.
    FeedSource a(game,0),b(game,2),c(game,352);
    bcDelta.references=true;
    auto send=[&](bool swap,uint64_t epoch=1,bool known=true) {
        sender.next();
        std::vector<std::shared_ptr<TransientImage>> packet;
        for(auto p:{swap?&b:&a,swap?&a:&b,&c}) {
            auto t=p->describe();
            expect(sender.stageRevision(game.ctx.Get(),p->texture.Get(),0,*t,2,
                {epoch,p->id,!known && p==&b?0:p->version}),"Stage versioned page");
            packet.push_back(t);
        }
        sender.seal(game.ctx.Get());game.fence();
        return packet;
    };
    auto read=[&](auto packet) {
        auto result=receiver.read(eyes.gpu.Get(),eyes.ctx.Get(),packet);
        expect(!result.failures && result.tiles.size()==packet.size(),"Incomplete receipt");
        return result;
    };
    const uint64_t saved[]{a.colors[0],a.colors[1]};
    auto old=read(send(false));
    for(auto& row:old.tiles)expect(!row.resident && row.image->blocks->reply,"First page or missing ack");
    auto next=read(send(true));
    for(auto& row:next.tiles)expect(row.resident,"No reply for unchanged image");
    expect(!old.tiles[0].image->blocks->reply && !old.tiles[2].image->blocks->reply,
           "Consumed receipt retained by a historical draw");
    a.write(game,1);
    auto fresh=read(send(false));
    expect(!fresh.tiles[0].resident && fresh.tiles[1].resident && fresh.tiles[2].resident,
           "Tail delta missed or changed neighbor");
    a.verify(eyes,fresh.tiles[0],a.colors);
    auto narrow=send(false);
    narrow.erase(narrow.begin());
    read(std::move(narrow));
    auto retry=read(send(false));
    expect(!retry.tiles[0].resident && retry.tiles[1].resident,"Unseen tile silently acknowledged");
    auto unknown=read(send(true,1,false));
    expect(!unknown.tiles[0].resident && unknown.tiles[1].resident,"Missing proof reused");
    auto newVisit=read(send(false,2));
    for(auto& row:newVisit.tiles)expect(!row.resident,"Cross-visit receipt");
    // Neither page is imported. If the next copy is elided the reader
    // would see undefined memory in an unwritten region.
    send(true,2);
    auto recovery=read(send(false,2));
    for(auto& row:recovery.tiles)expect(!row.resident,"Dropped packet fed later reuse");
    a.verify(eyes,recovery.tiles[0],a.colors);
    a.verify(eyes,old.tiles[0],saved);
    sender.clear();
    auto cleared=read(send(false,2));
    for(auto& row:cleared.tiles)expect(!row.resident,"Reuse after publisher clear");
    expect(bcDelta.imported && bcDelta.referenced && !bcDelta.notAcknowledged,"Receipt counters");
    bcDelta.checkReceipt=true;
    // Shadow mode must still import the ordinary image, even on a lie.
    const auto checkResult=[&](uint64_t checked,uint64_t wrong) {
        // Some drivers report the EVENT first and make a nonblocking
        // staging map readable shortly afterwards. Only this offline
        // fixture may wait. The renderer always checks once and moves on.
        eyes.fence();
        const auto limit=GetTickCount64()+2000;
        while(!receiver.resolveProofs(eyes.ctx.Get())) {
            expect(GetTickCount64()<limit,"Private texture proof timeout");
            SwitchToThread();
        }
        std::printf("Proof expected %llu/%llu. Issued %llu checked %llu wrong %llu late %llu failed %llu.\n",
                    checked,wrong,bcDelta.proofIssued.load(),bcDelta.proofChecked.load(),
                    bcDelta.proofWrong.load(),bcDelta.proofLate.load(),bcDelta.proofFailed.load());
        expect(bcDelta.proofChecked==checked && bcDelta.proofWrong==wrong &&
               bcDelta.proofIssued==checked && !bcDelta.proofFailed && !bcDelta.proofLate,
               "Private texture comparison missed a change or failed");
    };
    auto validation=read(send(true,2));
    for(auto& row:validation.tiles)expect(!row.resident,"Audit used the old bytes");
    checkResult(3,0);
    const auto version=a.version;
    a.write(game,1);
    a.version=version; // Simulate a missed update of the last mip.
    auto detected=read(send(false,2));
    checkResult(6,1);
    a.verify(eyes,detected.tiles[0],a.colors);
    checkResult(6,1);
    bcDelta.checkReceipt=false;
    bcDelta.references=false;
}
void testResidentFeed(Device& game,Device& eyes) {
    expect(LiveSwitch::set("compare-blocks",false),"Disable unrelated comparison");
    bcDelta.unpredicate=true;
    feedChecks(game,eyes);
    pageChecks(game,eyes);
    constexpr UINT count=736;
    std::vector<FeedSource> sources;
    sources.reserve(count);
    for(UINT i=0;i<count;++i)sources.emplace_back(game,i);
    game.fence();
    // Four steady frames fill the private pools. Rotate the draw list.
    // Simulate a tail-only update on every other changing two-level texture.
    auto run=[&](bool tracked,UINT changes) {
        BlockPublisher publisher;
        BlockReader reader;
        BlockViews previous[2];
        ResidentFeed feed;feed.epoch=1;
        std::vector<double> issue,import,elapsed;
        size_t sumBytes{},sumCalls{},logical{};
        for(UINT frame=0;frame<21;++frame) {
            for(UINT i=0;i<changes;++i) {
                auto& s=sources[(i+frame*23)%count];
                s.write(game,s.levels==2 && (frame&1)?1:0);
            }
            game.fence();
            publisher.next();
            std::vector<std::shared_ptr<TransientImage>> batch;
            batch.reserve(count);
            const auto start=Clock::now();
            for(UINT i=0;i<count;++i) {
                auto& s=sources[(i+frame*37)%count];
                auto t=s.describe();
                const auto ok=tracked?
                    publisher.stageTracked(game.ctx.Get(),s.texture.Get(),0,*t,s.levels,feed,{1,s.id,s.version}):
                    publisher.stage(game.ctx.Get(),s.texture.Get(),0,*t,0,s.levels);
                expect(ok && t->tailCount+1==s.levels,"Unexpected material or mip loss");
                batch.push_back(std::move(t));
            }
            publisher.seal(game.ctx.Get());
            const double submitted=millis(start);
            game.fence();
            const auto receive=Clock::now();
            auto views=reader.read(eyes.gpu.Get(),eyes.ctx.Get(),batch);
            expect(!views.failures && views.tiles.size()==count,"Incomplete private import");
            if(tracked)expect(feed.acknowledge(1,frame+1,views,64u<<20),"Missing confirmation");
            const double received=millis(receive);
            eyes.fence();
            if(frame>=4) {
                elapsed.push_back(millis(start));issue.push_back(submitted);import.push_back(received);
                size_t hits=0;
                logical=views.bytes;
                for(const auto& v:views.tiles) {
                    if(v.resident){++hits;continue;}
                    sumBytes+=v.texture->size;sumCalls+=1+v.image->tailCount;
                }
                expect(hits==(tracked?count-changes:0) && logical==41025536,"Unexpected update count");
            }
            // Read back the full final set of every run outside the timing
            // interval. Check each byte, including every tail level.
            if(frame==20)for(UINT i=0;i<count;++i) {
                const auto& s=sources[(i+frame*37)%count];
                expect(views.tiles[i].image->tailCount+1==s.levels,"Missing imported mip");
                s.verify(eyes,views.tiles[i],s.colors);
            }
            previous[frame%2]=std::move(views);
        }
        std::printf("%s changed=%u selected=%zu mean_sent=%.0f mean_copies/side=%.1f medians ms issue=%.4f import=%.4f fenced=%.4f\n",
            tracked?"delta":"whole",changes,logical,double(sumBytes)/elapsed.size(),
            double(sumCalls)/elapsed.size(),median(issue),median(import),median(elapsed));
    };
    for(UINT changes:{37u,0u,736u,37u}) {
        const bool reverse=changes==37 && sources[0].version>2;
        run(reverse,changes);run(!reverse,changes);
    }
    bcDelta.unpredicate=false;
}
