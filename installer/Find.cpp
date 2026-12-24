#include "Find.h"
#include "Core.h"
#include <algorithm>

namespace setup {
namespace {
constexpr size_t limit=1<<20;
constexpr int deepest=32;
struct Vdf {
    std::string_view s;
    size_t at{};
    // 0 end or damaged, '{', '}', or 's' with a string in out
    char next(std::string& out) {
        for(;;) {
            while(at<s.size() && (unsigned char)s[at]<=' ') ++at;
            if(at+1<s.size() && s[at]=='/' && s[at+1]=='/') { while(at<s.size() && s[at]!='\n') ++at; continue; }
            break;
        }
        if(at>=s.size()) return 0;
        if(s[at]=='{' || s[at]=='}') return s[at++];
        out.clear();
        if(s[at]!='"') {
            while(at<s.size() && (unsigned char)s[at]>' ' && s[at]!='{' && s[at]!='}' && s[at]!='"') out+=s[at++];
            return 's';
        }
        for(++at;at<s.size();++at) {
            if(s[at]=='"') { ++at; return 's'; }
            if(s[at]=='\\' && at+1<s.size()) { ++at; out+=s[at]=='n'?'\n':s[at]=='t'?'\t':s[at]; }
            else out+=s[at];
        }
        return 0;
    }
};
bool sameText(std::string_view a,const char* b) { return same(wide(a),wide(b)); }
// Calls at(path of keys, value) for every "key" "value" pair.
template<class At> void walkVdf(std::string_view text,At&& at) {
    if(text.size()>limit) return;
    Vdf in{text};
    std::vector<std::string> path;
    std::string token,key;
    bool haveKey{};
    while(const char kind=in.next(token)) {
        if(kind=='{') {
            if(!haveKey || path.size()>=deepest) return;
            path.push_back(key);
            haveKey=false;
        } else if(kind=='}') {
            if(path.empty() || haveKey) return;
            path.pop_back();
        } else if(!haveKey) { key=token; haveKey=true; }
        else { at(path,key,token); haveKey=false; }
    }
}

struct Json {
    std::string_view s;
    size_t at{};
    void space() { while(at<s.size() && (s[at]==' '||s[at]=='\t'||s[at]=='\r'||s[at]=='\n')) ++at; }
    bool take(char c) { space(); if(at<s.size() && s[at]==c) { ++at; return true; } return false; }
    bool hex(unsigned& out) {
        if(s.size()-at<4) return false;
        out=0;
        for(int i=0;i<4;++i) {
            const char c=s[at++];
            const int d=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;
            if(d<0) return false;
            out=out*16+unsigned(d);
        }
        return true;
    }
    bool string(std::string& out) {
        out.clear();
        if(!take('"')) return false;
        std::wstring pending;
        const auto flush=[&]{out+=utf8(pending);pending.clear();};
        while(at<s.size()) {
            const char c=s[at++];
            if(c=='"') { flush(); return true; }
            if(c!='\\') { flush(); out+=c; continue; }
            if(at>=s.size()) return false;
            const char e=s[at++];
            if(e=='u') { unsigned v; if(!hex(v)) return false; pending+=wchar_t(v); continue; }
            flush();
            switch(e) {
            case 'n': out+='\n'; break;
            case 't': out+='\t'; break;
            case 'r': out+='\r'; break;
            case 'b': out+='\b'; break;
            case 'f': out+='\f'; break;
            case '"': case '\\': case '/': out+=e; break;
            default: return false;
            }
        }
        return false;
    }
    // Reads one value. want points at the remaining keys, or null outside the path.
    bool value(const std::string* want,size_t left,std::optional<std::string>& found,int depth) {
        if(depth>deepest) return false;
        space();
        if(at>=s.size()) return false;
        if(s[at]=='"') {
            std::string text;
            if(!string(text)) return false;
            if(want && !left) found=std::move(text);
            return true;
        }
        if(take('{')) {
            if(take('}')) return true;
            do {
                std::string key;
                if(!string(key) || !take(':')) return false;
                const bool on=want && left && key==*want;
                if(!value(on?want+1:nullptr,on?left-1:0,found,depth+1)) return false;
            } while(take(','));
            return take('}');
        }
        if(take('[')) {
            if(take(']')) return true;
            do if(!value(nullptr,0,found,depth+1)) return false; while(take(','));
            return take(']');
        }
        const auto from=at;
        while(at<s.size() && (isalnum((unsigned char)s[at]) || s[at]=='-' || s[at]=='+' || s[at]=='.')) ++at;
        return at>from;
    }
};
}

std::vector<std::wstring> steamLibraries(std::string_view vdf) {
    std::vector<std::wstring> out;
    walkVdf(vdf,[&](const auto& path,const std::string& key,const std::string& value) {
        const bool number=!key.empty() && std::all_of(key.begin(),key.end(),[](char c){return c>='0'&&c<='9';});
        const bool now=path.size()==2 && sameText(path[0],"libraryfolders") && sameText(key,"path");
        const bool before=path.size()==1 && sameText(path[0],"libraryfolders") && number;
        if(auto dir=now||before?wide(value):std::wstring{};!dir.empty()) out.push_back(std::move(dir));
    });
    return out;
}
std::wstring steamInstallDir(std::string_view acf) {
    std::wstring out;
    walkVdf(acf,[&](const auto& path,const std::string& key,const std::string& value) {
        if(path.size()==1 && sameText(key,"installdir"))
            if(const auto name=relative(value); name && name->find(L'\\')==name->npos) out=*name;
    });
    return out;
}
std::wstring gameFromSettings(std::string_view xml) {
    if(xml.size()>limit) return {};
    const auto tag=xml.find("<INSTALLPATH ");
    if(tag==xml.npos) return {};
    const auto end=xml.find('>',tag);
    auto at=xml.find("Value=\"",tag);
    if(at==xml.npos || at>end) return {};
    at+=7;
    const auto close=xml.find('"',at);
    if(close==xml.npos) return {};
    std::string out;
    for(auto s=xml.substr(at,close-at);!s.empty();) {
        bool hit=false;
        for(const auto& [name,c]:{std::pair{"&amp;",'&'},{"&apos;",'\''},{"&quot;",'"'},{"&lt;",'<'},{"&gt;",'>'}})
            if(s.compare(0,std::string_view(name).size(),name)==0) { out+=c; s.remove_prefix(std::string_view(name).size()); hit=true; break; }
        if(!hit) { out+=s[0]; s.remove_prefix(1); }
    }
    return wide(out);
}
std::optional<std::string> jsonString(std::string_view json,const std::vector<std::string>& path) {
    if(json.size()>limit) return {};
    if(json.compare(0,3,"\xef\xbb\xbf")==0) json.remove_prefix(3);
    Json in{json};
    std::optional<std::string> found;
    if(!in.value(path.data(),path.size(),found,0)) return {};
    return found;
}
std::wstring gameFromEpic(std::string_view json) {
    const auto exe=jsonString(json,{"LaunchExecutable"}),dir=jsonString(json,{"InstallLocation"});
    if(!exe || !dir) return {};
    const auto name=wide(*exe);
    return same(name.substr(name.find_last_of(L"\\/")+1),L"Gw2-64.exe")?wide(*dir):std::wstring{};
}

VrRuntime vrRuntime(const std::wstring& active,bool overridden,
    const std::function<std::optional<std::string>(const std::wstring&)>& read,
    const std::function<bool(const std::wstring&)>& exists) {
    VrRuntime out;
    out.overridden=overridden;
    if(active.empty()) return out;
    out.state=VrRuntime::State::Broken;
    const auto text=read(active);
    if(!text) return out;
    const auto library=jsonString(*text,{"runtime","library_path"});
    if(!library || library->empty()) return out;
    auto file=wide(*library);
    std::replace(file.begin(),file.end(),L'/',L'\\');
    const bool full=file.size()>2 && (file[1]==L':' || (file[0]==L'\\' && file[1]==L'\\'));
    // A bare name is looked up by Windows, everything else starts at the JSON file.
    const bool bare=file.find(L'\\')==file.npos;
    if(!full && !bare) file=active.substr(0,active.find_last_of(L"\\/")+1)+file;
    if(!bare && !exists(file)) return out;
    out.state=VrRuntime::State::Ready;
    if(const auto name=jsonString(*text,{"runtime","name"})) out.name=wide(*name);
    if(out.name.empty()) out.name=lower(active).find(L"oculus")!=active.npos?L"Meta Quest Link":active.substr(active.find_last_of(L"\\/")+1);
    if(out.name.size()>60) out.name.resize(60);
    return out;
}
std::wstring shown(const VrRuntime& r) {
    std::wstring out;
    switch(r.state) {
    case VrRuntime::State::Ready: out=L"VR runtime: "+r.name+L". Ready."; break;
    case VrRuntime::State::None: out=L"No VR runtime is set up yet. You can install GW2VR now, but VR needs SteamVR or your headset's PC app, "
        L"chosen there as the OpenXR runtime."; break;
    case VrRuntime::State::Broken: out=L"The chosen VR runtime is missing files. Open SteamVR or your headset's PC app and set it as the OpenXR runtime again."; break;
    }
    if(r.overridden) out+=L"\nThis PC also sets XR_RUNTIME_JSON, which can select a different runtime.";
    return out;
}
}
