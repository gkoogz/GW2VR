#pragma once
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
namespace vr {
// Recover the pair used to normalise SV_Position. A matching number in
// an unrelated material field is never evidence of a viewport binding.
struct ViewportScale {
    uint16_t x{},y{};
    bool divide{};
    bool operator==(const ViewportScale& b) const {return x==b.x && y==b.y && divide==b.divide;}
    bool matches(const std::vector<uint8_t>& bytes,unsigned w,unsigned h) const {
        if(x==y || !w || !h || (std::max(x,y)+1)*sizeof(float)>bytes.size()) return false;
        float a{},b{};
        std::memcpy(&a,bytes.data()+x*4,4);
        std::memcpy(&b,bytes.data()+y*4,4);
        if(divide) return a==float(w) && b==float(h);
        return std::abs(a*w-1)<.000002f && std::abs(b*h-1)<.000002f;
    }
    void apply(std::vector<uint8_t>& bytes,unsigned w,unsigned h) const {
        const float a=divide ? float(w) : 1.f/w, b=divide ? float(h) : 1.f/h;
        std::memcpy(bytes.data()+x*4,&a,4);
        std::memcpy(bytes.data()+y*4,&b,4);
    }
};

class ViewportUse {
    using Text=std::string_view;
    std::string position_;
    // Mask register lanes carrying a pixel coordinate through compiler
    // temporaries (subpixel offsets, conversions and permutations).
    using Axes=std::array<uint8_t,4>;
    std::array<Axes,64> temps_{};
    static constexpr Text lanes="xyzw";
    static int temp(Text reg) {
        if(reg.size()<2 || reg[0]!='r') return -1;
        unsigned n{};
        auto end=reg.data()+reg.size();
        auto code=std::from_chars(reg.data()+1,end,n);
        return code.ec==std::errc{} && code.ptr==end && n<64?int(n):-1;
    }
    static Text trim(Text x) {
        const auto i=x.find_first_not_of(" \t");
        return i==Text::npos ? Text{} : x.substr(i,x.find_last_not_of(" \t\r")-i+1);
    }
    static Text next(Text& text) {
        auto i=text.find(',');
        if(const auto p=text.find('(');p<i && text.find(')',p)!=Text::npos) i=text.find(',',text.find(')',p));
        auto part=trim(text.substr(0,i));
        text=i==Text::npos?Text{}:text.substr(i+1);
        return part;
    }
    static Text component(Text op) {
        const auto i=op.find('.');
        return i==Text::npos?"xyzw":op.substr(i+1);
    }
    static Text base(Text operand) {return operand.substr(0,operand.find('.'));}
    Axes trace(Text argument) const {
        const auto stem=base(argument);
        const int t=temp(stem);
        if(stem!=position_ && t<0) return {};
        const auto values=t<0?Axes{1,2,0,0}:temps_[t];
        const auto mask=component(argument);
        Axes out{};
        for(unsigned i=0;i<4 && i<mask.size();++i) {
            const auto col=lanes.find(mask[i]);
            if(col<4) out[i]=values[col];
        }
        return out;
    }
public:
    bool declared() const {return !position_.empty();}
    void inspect(Text line,std::vector<ViewportScale>& pairs) {
        line=trim(line);
        if(!line.compare(0,16,"dcl_input_ps_siv") && line.find(", position")!=Text::npos) {
            const auto start=line.find(" v");
            const auto end=line.find('.',start);
            if(start==Text::npos || end==Text::npos || end-start>4 || line.compare(end,3,".xy")) return;
            position_=line.substr(start+1,end-start-1);
            return;
        }
        if(!declared() || pairs.size()>=8) return;
        if(line=="else" || line=="endif") {temps_={};return;}
        auto space=line.find(' ');
        const auto op=line.substr(0,space);
        if(space==Text::npos || op.substr(0,4)=="dcl_") return;
        // Don't infer a flow through conditional control or across a join.
        if(op=="if_nz" || op=="if_z" || op=="else" || op=="endif") {temps_={};return;}
        line.remove_prefix(space+1);
        auto dst=next(line),a=next(line),b=next(line),c=next(line);
        const int t=temp(base(dst));
        auto left=trace(a),right=trace(b);
        if(t>=0) {
            const auto addend=trace(c);
            for(char mask:component(dst)) {
                auto k=lanes.find(mask); if(k>=4) continue;
                uint8_t axis=0;
                if(op=="mov" || op=="round_ni" || op=="round_ne" || op=="ftoi" ||
                   op=="itof" || op=="ftou" || op=="utof") axis=left[k];
                if(op=="add" && !(left[k] && right[k])) axis=left[k]|right[k];
                if(op=="mad" && !(left[k] || right[k])) axis=addend[k];
                temps_[t][k]=axis;
            }
        }
        if(op!="mul" && op!="mad" && op!="div") return;
        if(base(a).substr(0,4)=="cb0[" && op!="div") {std::swap(a,b);std::swap(left,right);}
        if(b.compare(0,4,"cb0[")) return;
        const auto end=b.find(']');
        unsigned index=0;
        if(end==Text::npos || end<=4 || end>8) return;
        const auto parsed=std::from_chars(b.data()+4,b.data()+end,index);
        if(parsed.ec!=std::errc{} || parsed.ptr!=b.data()+end || index>=4096) return;
        const auto scale=component(b);
        unsigned x=4,y=4;
        for(char mask:component(dst)) {
            auto k=lanes.find(mask);
            if(k>=4 || k>=scale.size()) continue;
            const auto col=lanes.find(scale[k]);
            if(col==Text::npos) return;
            if(left[k]==1) x=unsigned(col);
            if(left[k]==2) y=unsigned(col);
        }
        if(x==4 || y==4 || x==y) return;
        const ViewportScale pair{uint16_t(4*index+x),uint16_t(4*index+y),op=="div"};
        if(std::find(pairs.begin(),pairs.end(),pair)==pairs.end()) pairs.push_back(pair);
    }
};
} // namespace vr
