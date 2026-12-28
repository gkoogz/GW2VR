// A depth-only audit can include both completed opaque eyes even when no
// colour images were retained. White marks confirmed far samples, cyan is
// the native sentinel and red marks finite source surfaces. Replay the same
// baked shader with the actual recorded transforms. This is an aperture
// test, so no second geometry recovery or previous sky is permitted.
void skyRays(Fixture& f,const std::string& prefix,const std::string& path,
             const Eye& eye,const Eye& right,bool pair) {
    const auto& v=f.frame.info;
    auto floats=[](const std::string& file,size_t n) {
        std::vector<float> data(n);
        std::ifstream in(file,std::ios::binary);
        expect(bool(in.read(reinterpret_cast<char*>(data.data()),n*4)) &&
               in.peek()==std::char_traits<char>::eof(),"Wrong depth length");
        return data;
    };
    auto d=floats(prefix+"depth.f32",size_t(v.width)*v.height);
    std::vector<uint32_t> colors(d.size());
    for(size_t i=0;i<d.size();++i)
        colors[i]=d[i]>=.998f && d[i]<=1.01f ? 0xffffffffu : red;
    f.frame.world=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,colors.data(),v.width,v.height);
    f.frame.depth=f.input(DXGI_FORMAT_R32_FLOAT,d.data(),v.width,v.height);
    for(unsigned side=0;side<(pair?2u:1u);++side) {
        const std::string which=side?"1-":"0-";
        const auto file=prefix.substr(0,3)+which+"visible-depth.f32";
        const auto bytes=std::filesystem::file_size(file);
        const unsigned w=unsigned(std::sqrt(double(bytes/4)));
        expect(w>=32 && w<=4096 && bytes==4ull*w*w,"Square eye required");
        const auto native=floats(file,size_t(w)*w);
        const auto image=f.render(side?right:eye,native,true,true,w,w,false,true,nullptr,false,
                                  nullptr,false,true,false,false,side);
        expect(f.lit.domeActive(),"Sky study inactive");
        std::vector<unsigned char> coverage(native.size());
        size_t open=0,empty=0,mixed=0;
        uint64_t finite=14695981039346656037ull;
        for(size_t j=0;j<native.size();++j) {
            const auto pixel=image.rgb[j];
            if(native[j]!=0) {
                // Finite surfaces may receive lighting. Include them in a
                // separate checksum for before/after comparisons.
                finite=(finite^pixel)*1099511628211ull;
                continue;
            }
            ++open;
            const unsigned r=pixel&255,g=(pixel>>8)&255,b=(pixel>>16)&255;
            if(r==0 && g==255 && b==255) ++empty;
            if(r>0 && r<255 && g==255 && b==255) ++mixed;
            // Values 0 and 1 distinguish protected and unresolved. Only
            // 255 records full white. Reserve 2 for a non-sky output.
            coverage[j]=static_cast<unsigned char>(g==255 && b==255 ? (r==0?1 : r<3?3 : r) : 2);
        }
        reserveExport(4096+coverage.size());
        std::ofstream out(path+std::to_string(side)+".pgm",std::ios::binary);
        out<<"P5\n"<<w<<" "<<w<<"\n255\n";
        out.write(reinterpret_cast<const char*>(coverage.data()),coverage.size());
        out.close();
        expect(bool(out),"Sky coverage write failed");
        std::printf("Sky %s%u %zu clear, %zu unresolved, %zu partial, finite %llx.\n",
                    prefix.c_str(),side,open,empty,mixed,static_cast<unsigned long long>(finite));
    }
}
