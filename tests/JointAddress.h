#pragma once
#include <array>
#include <algorithm>
#include <cstring>
#include <charconv>
#include <cstdint>
#include <string_view>
#include <d3d11.h>
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

namespace vr {
// A narrowly recognized address calculation, not a palette inferred
// from the contents or the size of a game buffer. Every indirect CB0
// operand must be a lane of uint4 BLENDINDICES0 shifted by two bits,
// plus one of the same three register offsets. All four mesh indices
// count, even if the corresponding weight happens to be zero.
struct JointAddress {
    unsigned first{},rows{};
    explicit operator bool() const noexcept {return first && rows<=4096 && first<=rows && rows-first>=3;}
    enum class Issue : uint8_t { None, Signature, Declaration, Opcode, Lanes,
        Read, Unknown, Overlap, Argument, Shape, Incomplete };
    static JointAddress recognize(std::string_view text,unsigned input,Issue& out) noexcept {
        using S=std::string_view;
        out=Issue::Declaration;
        if(input>=32)return {};
        auto eat=[](S& s,S prefix) {
            if(s.substr(0,prefix.size())!=prefix)return false;
            s.remove_prefix(prefix.size());return true;
        };
        auto num=[](S& s,unsigned& n,unsigned limit) {
            const auto next=std::from_chars(s.data(),s.data()+s.size(),n);
            if(next.ec!=std::errc{} || n>=limit)return false;
            s.remove_prefix(size_t(next.ptr-s.data()));return true;
        };
        constexpr S lanes="xyzw";
        std::array<unsigned,128> known{};
        unsigned rows{},reads{},lo=4096,hi{},fixedEnd{},seen{};
        bool header{},complete{},declared{};
        while(!text.empty()) {
            auto split=text.find('\n');
            auto line=text.substr(0,split);
            text.remove_prefix(split==S::npos ? text.size() : split+1);
            while(eat(line," ") || eat(line,"\t")) {}
            while(!line.empty() && (line.back()=='\r' || line.back()==' '))line.remove_suffix(1);
            if(line.empty() || eat(line,"//") || (line.size()==1 && !line.front()))continue;
            if(complete)return {};
            if(!header) {
                if(line!="vs_5_0")return {};
                header=true;continue;
            }
            if(eat(line,"dcl_constantbuffer CB0[") || eat(line,"dcl_constantbuffer cb0[")) {
                if(rows || !num(line,rows,4097) || !rows || line!="], dynamicIndexed")return {};
                continue;
            }
            if(eat(line,"dcl_input v")) {
                unsigned v{};
                if(!num(line,v,32))return {};
                if(v==input) {
                    if(declared || line!=".xyzw")return {};
                    declared=true;
                }
                continue;
            }
            if(eat(line,"dcl_output ") || eat(line,"dcl_output_siv ") ||
               eat(line,"dcl_temps ") || eat(line,"dcl_globalFlags "))continue;
            if(line=="ret") {complete=true;continue;}
            out=Issue::Opcode;
            const auto blank=line.find(' ');
            if(blank==S::npos)return {};
            const auto op=line.substr(0,blank);
            // Only direct writes to one explicitly masked register.
            if(op!="mov" && op!="add" && op!="mul" && op!="mad" && op!="dp3" && op!="dp4" &&
               op!="ishl" && op!="itof" && op!="utof" && op!="min" && op!="max" &&
               op!="rsq" && op!="sqrt" && op!="div" && op!="exp" && op!="log" &&
               op!="mul_sat" && op!="mad_sat" && op!="add_sat" && op!="mov_sat" &&
               op!="movc" && op!="lt" && op!="eq" && op!="ge" && op!="ne" && op!="frc" &&
               op!="dp2" && op!="dp3_sat" && op!="dp4_sat") return {};
            line.remove_prefix(blank+1);
            const bool temp=eat(line,"r");
            unsigned reg{};
            out=Issue::Lanes;
            if((!temp && !eat(line,"o")) || !num(line,reg,temp?128:32) || !eat(line,"."))return {};
            unsigned mask{};
            while(!line.empty() && lanes.find(line.front())!=S::npos) {
                const auto bit=1u<<lanes.find(line.front());
                if(bit<=mask)return {};
                mask|=bit;line.remove_prefix(1);
            }
            if(!mask || !eat(line,", "))return {};
            // A write can use the old destination. Read operands first,
            // then invalidate exactly the lanes written by this instruction.
            auto rest=line;
            out=Issue::Read;
            while(true) {
                const auto a=rest.find('[');
                if(a==S::npos)break;
                if(a<3 || rest.substr(a-3,3)!="cb0")return {};
                rest.remove_prefix(a+1);
                if(eat(rest,"r")) {
                    unsigned r{},offset{};
                    if(!num(rest,r,128) || !eat(rest,".") || rest.empty())return {};
                    const auto j=lanes.find(rest.front());
                    if(j==S::npos || !(known[r]&(1u<<j))) {out=Issue::Unknown;return {};}
                    rest.remove_prefix(1);
                    if(!eat(rest," + ") || !num(rest,offset,rows) || !eat(rest,"]"))return {};
                    lo=std::min(lo,offset);hi=std::max(hi,offset);
                    seen|=1u<<(offset%4);++reads;
                } else {
                    unsigned fixed{};
                    if(!num(rest,fixed,rows) || !eat(rest,"]"))return {};
                    fixedEnd=std::max(fixedEnd,fixed+1);
                }
            }
            if(temp)known[reg]&=~mask;
            if(op=="ishl") {
                unsigned v{};
                out=Issue::Argument;
                if(!temp || mask!=15 || !declared || !eat(line,"v") || !num(line,v,32) || v!=input ||
                   line!=".xyzw, l(0x00000002, 0x00000002, 0x00000002, 0x00000002)")return {};
                known[reg]=15;
            }
        }
        out=Issue::Incomplete;
        if(!complete || !declared || !rows || !reads)return {};
        out=Issue::Overlap;
        if(lo<fixedEnd)return {};
        out=Issue::Shape;
        if(!lo || hi!=lo+2 || reads!=12 || seen!=(15u^(1u<<((lo+3)%4))))return {};
        out=Issue::None;
        return {lo,rows};
    }
    static JointAddress inspect(const void* code,size_t length,std::string_view text,Issue& out) noexcept {
        out=Issue::Signature;
        Microsoft::WRL::ComPtr<ID3D11ShaderReflection> data;
        if(!code || !length || length>256*1024 || FAILED(D3DReflect(code,length,IID_PPV_ARGS(&data))) ||
           !data)return {};
        D3D11_SHADER_DESC desc{};
        if(FAILED(data->GetDesc(&desc)) || desc.InputParameters>32)return {};
        unsigned input=32;
        for(unsigned i=0;i<desc.InputParameters;++i) {
            D3D11_SIGNATURE_PARAMETER_DESC param{};
            if(FAILED(data->GetInputParameterDesc(i,&param)) || !param.SemanticName)return {};
            if(_stricmp(param.SemanticName,"BLENDINDICES"))continue;
            if(input!=32 || param.SemanticIndex || param.Register>=32 || param.Mask!=15 ||
               param.ComponentType!=D3D_REGISTER_COMPONENT_UINT32 || param.SystemValueType!=D3D_NAME_UNDEFINED)return {};
            input=param.Register;
        }
        if(input>=32)return {};
        return recognize(text,input,out);
    }
};
} // namespace vr
