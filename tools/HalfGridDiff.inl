    template<class T> static std::string digest(const std::vector<T>& v) {
        if(v.empty())return "-";
        const auto h=vr::cache::fingerprint(std::string(reinterpret_cast<const char*>(v.data()),v.size()*sizeof(T)));
        require(h.size()==64,"Missing attachment identity");
        return h;
    }
    template<class T> static size_t different(const std::vector<T>& a,const std::vector<T>& b) {
        require(a.size()==b.size(),"Observation extent drift");
        size_t n=0;
        for(size_t i=0;i<a.size();++i)n+=a[i]!=b[i];
        return n;
    }
    static double fp16(unsigned bits) {
        const int exp=(bits>>10)&31;
        const int fraction=bits&1023;
        return (bits&32768?-1.:1.)*std::ldexp(double((exp?1024:0)+fraction),exp?exp-25:-24);
    }
    static int rank16(unsigned x) {
        return (x&32768)?0x8000-int(x&32767):0x8000+int(x);
    }
    struct Delta {
        unsigned count[4]{},units[4]{};
        double maximum[4]{};
        void add(unsigned c,unsigned u,double d) {
            ++count[c];units[c]=std::max(units[c],u);maximum[c]=std::max(maximum[c],d);
        }
        void emit(std::ostream& o) const {
            o<<'[';
            for(unsigned c=0;c<4;++c)o<<(c?",[":"[")<<count[c]<<','<<units[c]<<','<<maximum[c]<<']';
            o<<']';
        }
    };
    static void colors(std::ostream& o,const std::vector<uint32_t>& a,const std::vector<uint32_t>& b) {
        Delta d;
        for(size_t j=0;j<a.size();++j)if(a[j]!=b[j])for(unsigned c=0;c<4;++c) {
            int x=(a[j]>>(c*8))&255,y=(b[j]>>(c*8))&255;
            if(x!=y)d.add(c,unsigned(std::abs(x-y)),std::abs(x-y));
        }
        d.emit(o);
    }
    // Only change the input of one subsequent replay. Keep the shader and
    // valid depth/key untouched for a marker, clear both targets for a drop.
    void alter(LitStereo& arm,const Capture& state,UINT cols,const std::vector<UINT>& selected,bool marker) {
        ComPtr<ID3D11Resource> light,depth;
        arm.gateLight(0)->GetResource(&light);arm.gateDepth(0)->GetResource(&depth);
        ctx->ClearState();
        for(UINT j:selected) {
            require(j<state.light.size() && (state.light[j]>>48),"Target must be a valid estimate");
            UINT x=j%cols,y=j/cols;
            D3D11_BOX box{x,y,0,x+1,y+1,1};
            const uint64_t key=state.light[j]&0xffff000000000000ull;
            const uint64_t rgb=(state.light[j]&0xffff)==0x4800?0xc8004800c800ull:0x4800c8004800ull;
            const uint64_t word=marker?(key|rgb):0;
            const float poison=.25f;
            ctx->UpdateSubresource(light.Get(),0,&box,&word,sizeof word,0);
            if(!marker)ctx->UpdateSubresource(depth.Get(),0,&box,&poison,sizeof poison,0);
        }
        finish();
    }
//@@
            std::ostringstream o;
            o.precision(10);
            o<<"{\"step\":"<<step<<",\"side\":"<<side<<",\"before\":"<<opaque<<",\"flags\":"<<a.state.flags
             <<",\"built\":"<<make<<",\"bound\":"<<a.state.bound<<",\"guide\":"<<guide
             <<",\"read\":"<<!bypass<<",\"translator\":\""<<translator<<"\",\"arms\":[";
            for(unsigned arm=0;arm<2;++arm) {
                const auto& sample=results[arm];
                const auto& prior=previous[side][arm];
                size_t gained=0,lost=0;
                if(!prior.empty() && !sample.light.empty())for(size_t j=0;j<prior.size();++j) {
                    gained+=!prior[j] && sample.light[j];lost+=prior[j] && !sample.light[j];
                }
                // COVERAGE
                o<<(arm?",":"")<<"{\"program\":\""<<(make?ids[source[arm]][opaque]:"-")
                 <<"\",\"valid\":"<<valid<<",\"matched\":"<<matched<<",\"clear\":"<<clear
                 <<",\"owners\":"<<recovered<<",\"pending\":"<<pending<<",\"repaired\":"<<repaired
                 <<",\"gained\":"<<gained<<",\"lost\":"<<lost
                 <<",\"sha\":[\""<<digest(sample.light)<<"\",\""<<digest(sample.halfZ)
                 <<"\",\""<<digest(sample.done)<<"\",\""<<digest(sample.owners)
                 <<"\",\""<<digest(sample.first)<<"\",\""<<digest(sample.finalColor)
                 <<"\",\""<<digest(sample.z)<<"\"]}";
            }
            o<<"],\"diff\":["<<different(a.light,b.light)<<','<<different(a.halfZ,b.halfZ)
             <<','<<different(a.done,b.done)<<','<<different(a.owners,b.owners)
             <<','<<different(a.first,b.first)<<','<<different(a.finalColor,b.finalColor)
             <<','<<different(a.z,b.z)<<"],\"sites\":[";
            Delta channels,shared;
            unsigned changed=0,left=0,right=0,both=0,commonZ=0,center=0,nearby=0;
            UINT loX=cols,loY=rows,hiX=0,hiY=0;
            for(UINT j=0;j<a.light.size();++j) {
                const auto u=a.light[j],v=b.light[j];
                if(u==v && a.halfZ[j]==b.halfZ[j])continue;
                const unsigned state=(u?1:0)|(v?2:0);
                require(state,"Empty payload drift");
                left+=state==1;right+=state==2;both+=state==3;
                commonZ+=state==3 && a.halfZ[j]!=b.halfZ[j];
                const UINT x=j%cols,y=j/cols;
                loX=std::min(loX,x);loY=std::min(loY,y);hiX=std::max(hiX,x);hiY=std::max(hiY,y);
                const size_t ix=size_t(2*y)*w+2*x;
                center+=a.finalColor[ix]!=b.finalColor[ix];
                bool hit=false;
                for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx) {
                    int xx=2*int(x)+dx, yy=2*int(y)+dy;
                    if(xx>=0 && yy>=0 && xx<int(w) && yy<int(h)) {
                        const size_t k=size_t(yy)*w+xx;
                        hit|=a.finalColor[k]!=b.finalColor[k];
                    }
                }
                nearby+=hit;
                unsigned priorMask=0,exactPrior=0;
                for(unsigned arm=0;arm<2;++arm) {
                    const auto& prior=previous[side][arm];
                    if(!prior.empty() && prior[j]) {
                        priorMask|=1u<<arm;
                        if(prior[j]==results[arm].light[j])exactPrior|=1u<<arm;
                    }
                }
                if(changed<32)o<<(changed?",":"")<<'['<<j<<','<<state<<','<<priorMask<<','<<exactPrior<<']';
                ++changed;
                for(unsigned c=0;c<4;++c) {
                    unsigned x16=unsigned((u>>(c*16))&65535),y16=unsigned((v>>(c*16))&65535);
                    if(x16==y16)continue;
                    unsigned steps=unsigned(std::abs(rank16(x16)-rank16(y16)));
                    double offset=std::abs(fp16(x16)-fp16(y16));
                    channels.add(c,steps,offset);
                    if(state==3)shared.add(c,steps,offset);
                }
            }
            o<<"],\"union\":"<<changed<<",\"leftOnly\":"<<left<<",\"rightOnly\":"<<right
             <<",\"bothValid\":"<<both<<",\"bothDepth\":"<<commonZ<<",\"center\":"<<center
             <<",\"near\":"<<nearby<<",\"box\":[";
            if(changed)o<<loX<<','<<loY<<','<<hiX<<','<<hiY;
            o<<"],\"half\":";channels.emit(o);
            o<<",\"shared\":";shared.emit(o);
            o<<",\"first\":";colors(o,a.first,b.first);
            o<<",\"final\":";colors(o,a.finalColor,b.finalColor);
            o<<'}';
            std::puts(o.str().c_str());std::fflush(stdout);
            if(step==4 && !selected.empty())alter(*general,b,cols,selected,kind=="mark");
            if(!bypass)for(unsigned arm=0;arm<2;++arm)previous[side][arm]=std::move(results[arm].light);
            ++step;
        };
        advance(0);compareEye(0,true,false);
        compareEye(1,true,false);
        compareEye(0,false,false);
        advance(32);compareEye(0,true,true);
        compareEye(0,true,false,true); // original failure
        compareEye(0,false,false,true); // same capture, changed layer retained
        advance(32);compareEye(0,true,true,true); // consume the preceding grid as guide
        compareEye(0,false,false,true); // reuse the resulting guided grid
        advance(181);compareEye(0,true,false,true,false,true);
        compareEye(1,false,false,false,true);
        require(exercised && confirmed && residual,"Natural coverage missing");
    }
};
} // namespace

int main(int argc,char** argv) try {
    require(argc==7 && std::string(argv[1])=="--hardware","Use the diagnostic launcher");
    const unsigned adapter=std::stoul(argv[2]),reverse=std::stoul(argv[4]);
    const std::string pair=argv[3],kind=argv[5];
    require(reverse<=1 && (pair=="bb" || pair=="ss" || pair=="bs" || pair=="sb"),"Unknown pairing");
    std::vector<UINT> selected;
    if(kind!="observe") {
        require(pair[0]==pair[1] && (kind=="drop" || kind=="mark"),"Use equal-source influence controls");
        std::istringstream fields(argv[6]);
        for(std::string x;std::getline(fields,x,',');)selected.push_back(std::stoul(x));
        require(!selected.empty() && selected.size()<=32,"Bad probe count");
    }
    auto app=std::make_unique<Cost>(adapter);
    app->run(0,pair,kind,reverse,selected);
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
