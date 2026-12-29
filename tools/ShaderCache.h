#pragma once
// Build tool only. Translating the lighting programs takes minutes, and most
// edits touch none or one of them. With the folder GW2VR_SHADER_CACHE set, a
// program is translated once for each different content and then read back,
// also by the other work trees. Unset, as for a release: always translated.
//
// The fingerprint covers what the result depends on: compiler file, target,
// flags, entry, and the preprocessed source without the functions this entry
// can never reach. A function is only usable by its name, so one whose name
// occurs nowhere in the reachable text is left out. Everything that is not a
// function always counts. The translation itself gets the whole source.
#include <d3dcompiler.h>
#include <bcrypt.h>
#include <wrl/client.h>
#include <windows.h>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>
#pragma comment(lib,"bcrypt.lib")

namespace vr::cache {
inline std::atomic<unsigned> hits{},misses{};
struct Piece {std::string text,function;bool used{};};
inline bool word(char c) {return std::isalnum(static_cast<unsigned char>(c)) || c=='_';}
inline std::set<std::string> words(const std::string& s) {
    std::set<std::string> r;
    for(size_t i=0;i<s.size();) {
        if(!word(s[i])) {++i;continue;}
        const size_t from=i;while(i<s.size() && word(s[i])) ++i;
        r.insert(s.substr(from,i-from));
    }
    return r;
}
// Split at the outermost level: up to a ';', or the '}' that ends a function.
inline std::vector<Piece> split(const std::string& s) {
    std::vector<Piece> r;
    std::string text,name,last;
    int brace=0,round=0,square=0;
    bool function=false,assigned=false;
    auto end=[&] {r.push_back({text,function?name:std::string{}});text.clear();name.clear();last.clear();function=assigned=false;};
    for(size_t i=0;i<s.size();++i) {
        const char c=s[i];
        text+=c;
        if(brace==0 && round==0 && square==0) {
            if(word(c)) {if(i==0 || !word(s[i-1])) last.clear();last+=c;}
            else if(c=='(' && name.empty() && !assigned && last!="register") name=last;
            else if(c=='=') assigned=true;
        }
        if(c=='[') ++square; else if(c==']') --square;
        else if(c=='(') ++round; else if(c==')') --round;
        else if(c=='{') {if(!brace && !name.empty() && !assigned) function=true;++brace;}
        else if(c=='}') {if(!--brace && function) end();}
        else if(c==';' && !brace && !round) end();
    }
    if(!text.empty()) end();
    return r;
}
inline std::string reachable(const std::string& source,const char* entry) {
    auto pieces=split(source);
    std::set<std::string> known{entry};
    for(auto& p:pieces) if(p.function.empty()) {p.used=true;for(auto& w:words(p.text)) known.insert(w);}
    for(bool more=true;more;) {
        more=false;
        for(auto& p:pieces) if(!p.used && known.count(p.function)) {p.used=more=true;for(auto& w:words(p.text)) known.insert(w);}
    }
    std::string r;
    for(auto& p:pieces) if(p.used) r+=p.text;
    return r;
}
// Line numbers and blank space do not reach a program without debug data.
inline std::string plain(const std::string& s) {
    std::string r;
    for(size_t i=0;i<s.size();) {
        const size_t n=s.find('\n',i),stop=n==std::string::npos?s.size():n;
        size_t from=i;while(from<stop && std::isspace(static_cast<unsigned char>(s[from]))) ++from;
        if(from<stop && s.compare(from,5,"#line")!=0) {r.append(s,from,stop-from);while(!r.empty() && std::isspace(static_cast<unsigned char>(r.back()))) r.pop_back();r+='\n';}
        i=stop+1;
    }
    return r;
}
inline std::string fingerprint(const std::string& s) {
    BCRYPT_ALG_HANDLE a{};
    unsigned char h[32]{};
    if(BCryptOpenAlgorithmProvider(&a,BCRYPT_SHA256_ALGORITHM,nullptr,0)) return {};
    const auto bad=BCryptHash(a,nullptr,0,reinterpret_cast<unsigned char*>(const_cast<char*>(s.data())),ULONG(s.size()),h,sizeof h);
    BCryptCloseAlgorithmProvider(a,0);
    if(bad) return {};
    std::string r;char two[3];
    for(auto b:h) {std::snprintf(two,sizeof two,"%02x",b);r+=two;}
    return r;
}
inline std::string compilerFile() {
    wchar_t path[MAX_PATH]{};
    const auto module=GetModuleHandleW(L"d3dcompiler_47.dll");
    if(!module || !GetModuleFileNameW(module,path,MAX_PATH)) return {};
    std::ifstream f(path,std::ios::binary);
    return fingerprint({std::istreambuf_iterator<char>(f),{}});
}
inline HRESULT compile(LPCVOID data,SIZE_T size,LPCSTR name,const D3D_SHADER_MACRO* defines,ID3DInclude* include,
                       LPCSTR entry,LPCSTR target,UINT flags,UINT effects,ID3DBlob** code,ID3DBlob** errors,
                       bool fullSource=false) {
    const char* folder=std::getenv("GW2VR_SHADER_CACHE");
    std::filesystem::path at;
    if(folder && *folder && !include) {
        static const std::string compiler=compilerFile();
        Microsoft::WRL::ComPtr<ID3DBlob> text,bad;
        if(!compiler.empty() && SUCCEEDED(D3DPreprocess(data,size,name,defines,nullptr,&text,&bad))) {
            std::string source(static_cast<const char*>(text->GetBufferPointer()),text->GetBufferSize());
            while(!source.empty() && !source.back()) source.pop_back();
            const auto key=fingerprint((fullSource?"all\n":"1\n")+compiler+"\n"+target+"\n"+entry+"\n"+
                                       std::to_string(flags)+","+std::to_string(effects)+"\n"+
                                       (fullSource?source:reachable(plain(source),entry)));
            if(!key.empty()) at=std::filesystem::path(folder)/(key+".dxbc");
        }
        std::error_code e;
        if(!at.empty() && std::filesystem::exists(at,e)) {
            std::ifstream f(at,std::ios::binary);
            std::string bytes{std::istreambuf_iterator<char>(f),{}};
            // The last 64 characters are the fingerprint of the rest. A damaged
            // file is translated again, and never copied into a build.
            const bool whole=bytes.size()>96 && fingerprint(bytes.substr(0,bytes.size()-64))==bytes.substr(bytes.size()-64);
            if(whole) bytes.resize(bytes.size()-64);
            if(whole && !bytes.compare(0,4,"DXBC") && SUCCEEDED(D3DCreateBlob(bytes.size(),code))) {
                std::memcpy((*code)->GetBufferPointer(),bytes.data(),bytes.size());
                ++hits;
                return S_OK;
            }
        }
    }
    const HRESULT hr=D3DCompile(data,size,name,defines,include,entry,target,flags,effects,code,errors);
    ++misses;
    if(SUCCEEDED(hr) && !at.empty()) {
        // Written aside and renamed: another tree never reads half a file.
        std::error_code e;
        std::filesystem::create_directories(at.parent_path(),e);
        auto aside=at;aside+="."+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetCurrentThreadId());
        bool written=false;
        const std::string bytes(static_cast<const char*>((*code)->GetBufferPointer()),(*code)->GetBufferSize()),seal=fingerprint(bytes);
        {std::ofstream f(aside,std::ios::binary);f<<bytes<<seal;written=bool(f) && seal.size()==64;}
        if(written) std::filesystem::rename(aside,at,e);
        if(!written || e) std::filesystem::remove(aside,e);
    }
    return hr;
}
// Standalone comparisons deliberately vary shader branches and attributes.
// Cache only byte-identical preprocessed inputs within this compiler build.
inline HRESULT exact(LPCVOID data,SIZE_T size,LPCSTR name,const D3D_SHADER_MACRO* defines,ID3DInclude* include,
                     LPCSTR entry,LPCSTR target,UINT flags,UINT effects,ID3DBlob** code,ID3DBlob** errors) {
    return compile(data,size,name,defines,include,entry,target,flags,effects,code,errors,true);
}
}
