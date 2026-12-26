#pragma once

#include <d3dcompiler.h>
#include <wrl/client.h>
#include <string>
#include <string_view>

// Ordered float widths of common vertex outputs. An optional cN prefix
// represents COLOR0, then each digit is one consecutive TEXCOORD. Generate
// a current-only and a history link independently from the same declaration.
// A garment and a building can use the same packing. Neither build nor test
// consumes any game program, texture, log or captured vertex.
namespace samples {
inline constexpr std::string_view shapes[]={
    "133334", "1334333344", "2", "211", "211334", "213", "2133", "213334",
    "2133344", "21334", "213344", "21344", "213444", "2134444", "214", "2144",
    "21444", "214444", "2144444", "23", "23133444", "231344", "2314", "231414444",
    "2314334444", "2314344434", "231434444", "23144", "2314444", "231444414", "233134", "233144",
    "233333", "2333334", "2333344", "23334", "233344", "2334", "23344", "233444",
    "233444414", "234", "234134444", "23414444", "234414434", "23441444", "23443344", "2344414334",
    "23444144", "234444", "2344441334", "2344441344", "23444414", "2344443333", "2344444", "24",
    "241344434", "241444334", "2414444", "243334", "243344", "244", "2441344", "2441444",
    "24433144", "24434", "2444", "24441344", "2444144", "2444334", "24443344", "24444",
    "244441334", "2444414", "244444", "2444444", "2444444344", "244444444", "31334", "33333334",
    "34441334", "4", "41", "411334", "4133", "413334", "41334", "413344",
    "4134333334", "41344", "4134444", "41344444", "414", "4144", "41444334", "414443344",
    "414443434", "41444344", "414444", "414444334", "41444434", "4144444", "42", "42113333",
    "42133", "4213334", "421334", "4214", "42144", "421444334", "42144444", "423",
    "42331", "42333", "423331", "423334", "42334", "42334444", "423444444", "424",
    "42414444", "4243334", "4244", "424414344", "424414434", "42444144", "424443134", "42444414",
    "42444434", "4244444", "43", "4314", "4314334444", "43144", "433", "4331",
    "433133", "43314", "433314", "4334", "43344", "4334444", "43414444", "4344",
    "4344441344", "43444414", "4344444", "44", "4413334", "441334", "44134444", "441344444",
    "4414", "44144", "4414444", "44144444", "4421334", "44244444", "44331", "443314",
    "44333", "4433314", "443334", "44334", "443444", "443444414", "444", "444143433",
    "444143434", "44414344", "44414434", "444144434", "4443334", "4444", "444414", "444414334",
    "44441434", "4444144", "4444414", "4444434", "444444", "44444414", "44444434", "4444444",
    "444444444", "c3434333424",
};

inline auto makeVertex(std::string_view shape) {
    Microsoft::WRL::ComPtr<ID3DBlob> blob;
    if(shape.empty()) return blob;
    std::string decl="struct V{", write;
    if(shape.front()=='c') {
        if(shape.size()<2 || shape[1]<'1' || shape[1]>'4') return blob;
        decl+="float"; decl+=shape[1]; decl+=" tint:COLOR0;";
        write+="v.tint=p."+std::string("xyzw",shape[1]-'0')+";";
        shape.remove_prefix(2);
    }
    for(size_t i=0;i<shape.size();++i) {
        char c=shape[i];
        if(c<'1' || c>'4') return blob;
        const auto n=std::to_string(i);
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
