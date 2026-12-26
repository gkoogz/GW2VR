#pragma once

#include <d3dcompiler.h>
#include <wrl/client.h>
#include <string>
#include <string_view>

// These are common *interface shapes* only. h/l selects the scenery or
// current-frame program, and each digit is the width of a consecutive
// floating-point TEXCOORD. The compiler chooses register packing. Neither
// build nor test consumes a game program, asset, log or capture.
namespace samples {
inline constexpr std::string_view shapes[]={
    "h231444414", "h233344", "h233444414", "h234134444", "h23414444", "h234414434", "h23441444", "h23444414",
    "h2344444", "h2414444", "h243344", "h244", "h2441444", "h2444", "h24441344", "h2444144",
    "h2444414", "h244444", "h2444444", "h414443344", "h41444434", "h4144444", "h4243334", "h4244",
    "h42444414", "h42444434", "h4244444", "h4334444", "h43444414", "h4414444", "h44244444", "h443334",
    "h444", "h44414434", "h4443334", "h4444", "h4444144", "h4444414", "h4444434", "h444444",
    "h44444414", "h44444434", "h4444444", "l211334", "l2133", "l213334", "l21334", "l213344",
    "l21344", "l213444", "l2134444", "l214", "l2144", "l21444", "l2144444", "l23",
    "l23133444", "l231414444", "l2314334444", "l231434444", "l23144", "l231444414", "l233134", "l2333334",
    "l2334", "l23344", "l233444", "l233444414", "l234", "l234134444", "l23414444", "l234414434",
    "l23441444", "l23443344", "l2344414334", "l23444144", "l2344441334", "l2344441344", "l23444414", "l2344443333",
    "l2344444", "l24", "l2414444", "l244", "l2441344", "l2441444", "l24441344", "l2444144",
    "l2444334", "l24444", "l244441334", "l2444414", "l244444", "l244444444", "l31334", "l41",
    "l411334", "l413334", "l41334", "l413344", "l4134333334", "l41344", "l4134444", "l414",
    "l4144", "l414443344", "l41444344", "l41444434", "l4144444", "l42113333", "l42133", "l4213334",
    "l421334", "l4214", "l42144", "l42331", "l42334", "l42334444", "l423444444", "l4244",
    "l42444144", "l424443134", "l42444414", "l4244444", "l4314", "l4314334444", "l43144", "l433",
    "l4331", "l4334", "l43344", "l4334444", "l4344441344", "l44", "l441334", "l44134444",
    "l441344444", "l44144", "l4414444", "l44144444", "l443314", "l44334", "l443444414", "l444",
    "l444143433", "l444143434", "l44414344", "l444414", "l444414334", "l44441434", "l4444144", "l4444414",
    "l4444434", "l444444", "l44444414", "l4444444", "l444444444",
};

inline auto makeVertex(std::string_view shape) {
    Microsoft::WRL::ComPtr<ID3DBlob> blob;
    if(shape.empty() || (shape.front()!='l' && shape.front()!='h')) return blob;
    std::string decl="struct V{", write;
    for(size_t i=1;i<shape.size();++i) {
        char c=shape[i];
        if(c<'1' || c>'4') return blob;
        const auto n=std::to_string(i-1);
        decl+="float"; decl+=c;
        decl+=" a"+n+":TEXCOORD"+n+";";
        write+="v.a"+n+"=p."+std::string("xyzw",c-'0')+";";
    }
    const std::string shader=decl+"float4 pos:SV_Position;};V main(float4 p:POSITION) {V v;"+
                             write+"v.pos=p;return v;}";
    if(FAILED(D3DCompile(shader.data(),shader.size(),nullptr,nullptr,nullptr,"main","vs_5_0",
                         D3DCOMPILE_ENABLE_STRICTNESS,0,&blob,nullptr))) blob.Reset();
    return blob;
}
} // namespace samples
