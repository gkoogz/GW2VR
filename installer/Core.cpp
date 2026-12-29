#include "Core.h"
#include <algorithm>
#include <charconv>
#include <windows.h>

namespace setup {
std::string utf8(std::wstring_view s) {
    if(s.empty()) return {};
    const int n=WideCharToMultiByte(CP_UTF8,0,s.data(),int(s.size()),nullptr,0,nullptr,nullptr);
    std::string out(size_t(n),'\0');
    WideCharToMultiByte(CP_UTF8,0,s.data(),int(s.size()),out.data(),n,nullptr,nullptr);
    return out;
}
std::wstring wide(std::string_view s) {
    if(s.empty() || s.size()>0x7fffffff) return {};
    const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0);
    std::wstring out(size_t(n),L'\0');
    if(n) MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),out.data(),n);
    return out;
}
std::wstring lower(std::wstring_view s) {
    std::wstring out(s);
    if(!out.empty()) LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_LOWERCASE,s.data(),int(s.size()),
        out.data(),int(out.size()),nullptr,nullptr,0);
    return out;
}
std::wstring nextOf(std::wstring_view slot) {
    return std::wstring(slot.substr(0,slot.rfind(L'.')))+L"_gw2vr_next.dll";
}

std::optional<std::wstring> relative(std::string_view text) {
    const auto path=wide(text);
    if(path.empty() || path.size()>200) return {};
    size_t at=0;
    for(;;) {
        const auto end=std::min(path.find(L'\\',at),path.size());
        const auto part=path.substr(at,end-at);
        if(part.empty() || part.back()==L'.' || part.back()==L' ') return {};
        for(const wchar_t c:part) if(c<32 || wcschr(L"/:*?\"<>|",c)) return {};
        // Windows also opens devices by names such as "nul.txt" and "com1 .dll".
        auto stem=lower(part.substr(0,part.find(L'.')));
        while(!stem.empty() && stem.back()==L' ') stem.pop_back();
        for(const auto* device:{L"con",L"prn",L"aux",L"nul",L"conin$",L"conout$"}) if(stem==device) return {};
        if(stem.size()==4 && (stem.compare(0,3,L"com")==0 || stem.compare(0,3,L"lpt")==0) &&
            wcschr(L"0123456789\u00b9\u00b2\u00b3",stem[3])) return {};
        if(end==path.size()) return path;
        at=end+1;
    }
}
namespace {
bool under(std::wstring_view path,std::wstring_view dir) {
    return path.size()>dir.size()+1 && path[dir.size()]==L'\\' && same(path.substr(0,dir.size()),dir);
}
bool isSlot(std::wstring_view path) {
    return std::any_of(std::begin(slots),std::end(slots),[&](auto* s){return same(path,s);});
}
bool endsWith(std::wstring_view s,std::wstring_view end) {
    return s.size()>end.size() && same(s.substr(s.size()-end.size()),end);
}
bool addonFile(std::wstring_view path) {
    return under(path,addons) && path.find(L'\\',std::size(addons))==std::wstring_view::npos;
}
bool isSha(std::string_view s) {
    return s.size()==64 && std::all_of(s.begin(),s.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});
}
constexpr wchar_t switchedOff[]=L".nexus.disabled";
constexpr wchar_t setAside[]=L".before";
bool validMove(const Manifest::Moved& m) {
    switch(m.why) {
    case Manifest::Why::OldAddon: return addonFile(m.from) && endsWith(m.from,L".dll") && addonFile(m.to) && endsWith(m.to,switchedOff);
    case Manifest::Why::Chain: return isSlot(m.from) && same(m.to,nextOf(m.from));
    case Manifest::Why::Aside: return under(m.from,home) && under(m.to,home) && endsWith(m.to,setAside);
    }
    return false;
}
constexpr const char* whyNames[]={"old","chain","aside"};
std::vector<std::string_view> split(std::string_view s,char by) {
    std::vector<std::string_view> out;
    for(size_t at=0;;) {
        const auto end=s.find(by,at);
        out.push_back(s.substr(at,end==s.npos?s.npos:end-at));
        if(end==s.npos) return out;
        at=end+1;
    }
}
template<class T> bool number(std::string_view s,T& out) {
    const auto got=std::from_chars(s.data(),s.data()+s.size(),out);
    return !s.empty() && got.ec==std::errc{} && got.ptr==s.data()+s.size();
}
}
bool ownPath(std::wstring_view path) { return isSlot(path) || under(path,home); }

Kind identify(const FileFacts& f) {
    if(!f.exists) return Kind::Missing;
    if(!f.pe64) return Kind::Unreadable;
    const auto has=[&](const char* name){return std::find(f.exports.begin(),f.exports.end(),name)!=f.exports.end();};
    const bool product=f.product==L"GW2VR";
    if(has("GW2VR_HostAbi")) return Kind::Ours;
    if(has("GetAddonDef")) { if(product || f.oldMarker) return Kind::OldNexus; }
    else if(product) return Kind::Ours;
    if(same(f.product,L"Nexus") && same(f.company,L"Raidcore")) return Kind::Nexus;
    if(lower(f.description).find(L"arcdps")!=std::wstring::npos) return Kind::ArcDps;
    if(same(f.product,L"ReShade") || std::any_of(f.exports.begin(),f.exports.end(),
        [](const auto& n){return n.compare(0,7,"ReShade")==0;})) return Kind::ReShade;
    if(f.company==L"Microsoft Corporation") return Kind::Microsoft;
    return Kind::Other;
}
std::wstring describe(const FileFacts& f,std::wstring_view path) {
    switch(identify(f)) {
    case Kind::Nexus: return L"Nexus";
    case Kind::ArcDps: return L"ArcDPS";
    case Kind::ReShade: return L"ReShade";
    case Kind::Ours: case Kind::OldNexus: return L"GW2VR";
    default: break;
    }
    auto name=!f.product.empty()?f.product:f.description;
    // Shown in a dialog, so keep strange version texts short and on one line.
    for(auto& c:name) if(c<32) c=L' ';
    if(name.size()>40) name=name.substr(0,40)+L"...";
    const auto file=std::wstring(path.substr(path.rfind(L'\\')+1));
    return name.empty()?L"an unknown add-on ("+file+L")":name+L" ("+file+L")";
}
int compareVersions(std::wstring_view a,std::wstring_view b) {
    const auto next=[](std::wstring_view& s) {
        unsigned long long v=0;
        while(!s.empty() && s[0]!=L'.') { if(s[0]>=L'0' && s[0]<=L'9' && v<1000000000) v=v*10+(s[0]-L'0'); s.remove_prefix(1); }
        if(!s.empty()) s.remove_prefix(1);
        return v;
    };
    while(!a.empty() || !b.empty()) { const auto x=next(a),y=next(b); if(x!=y) return x<y?-1:1; }
    return 0;
}

std::string Manifest::text() const {
    std::string out="gw2vr-install\t1\nversion\t"+utf8(version)+"\nscope\t"+(machine?"machine":"user")+"\nslot\t"+utf8(slot)+"\n";
    for(const auto& f:files) out+="file\t"+f.sha+"\t"+std::to_string(f.size)+"\t"+utf8(f.path)+"\n";
    for(const auto& m:moved) out+="moved\t"+m.sha+"\t"+utf8(m.from)+"\t"+utf8(m.to)+"\t"+whyNames[int(m.why)]+"\n";
    for(const auto& d:dirs) out+="dir\t"+utf8(d)+"\n";
    return out+"end\n";
}
std::optional<Manifest> Manifest::read(std::string_view text) {
    if(text.size()>1<<20 || text.empty() || text.back()!='\n') return {};
    text.remove_suffix(1);
    const auto lines=split(text,'\n');
    if(lines.size()<3 || lines.size()>4096 || lines[0]!="gw2vr-install\t1" || lines.back()!="end") return {};
    Manifest m;
    for(size_t i=1;i+1<lines.size();++i) {
        const auto cell=split(lines[i],'\t');
        const auto is=[&](const char* name,size_t cells){return cell[0]==name && cell.size()==cells;};
        // One bad row makes the whole file untrustworthy.
        if(is("version",2)) {
            m.version=wide(cell[1]);
            if(m.version.empty() || m.version.size()>40) return {};
        } else if(is("scope",2) && (cell[1]=="user" || cell[1]=="machine")) m.machine=cell[1]=="machine";
        else if(is("slot",2)) {
            m.slot=wide(cell[1]);
            if(!isSlot(m.slot)) return {};
        } else if(is("file",4)) {
            const auto path=relative(cell[3]);
            File f{std::string(cell[1]),0,path.value_or(L"")};
            if(!path || !ownPath(*path) || !isSha(f.sha) || !number(cell[2],f.size)) return {};
            m.files.push_back(std::move(f));
        } else if(is("moved",5)) {
            const auto from=relative(cell[2]),to=relative(cell[3]);
            const auto why=std::find(std::begin(whyNames),std::end(whyNames),cell[4]);
            if(!from || !to || why==std::end(whyNames) || !isSha(cell[1])) return {};
            Moved row{std::string(cell[1]),*from,*to,Why(why-std::begin(whyNames))};
            if(!validMove(row)) return {};
            m.moved.push_back(std::move(row));
        } else if(is("dir",2)) {
            const auto path=relative(cell[1]);
            if(!path || !(same(*path,addons) || same(*path,home) || under(*path,home))) return {};
            m.dirs.push_back(*path);
        } else return {};
    }
    if(m.version.empty() || m.slot.empty()) return {};
    return m;
}

const FileFacts* Snapshot::find(std::wstring_view path) const {
    const auto it=files.find(std::wstring(path));
    return it==files.end() || !it->second.exists?nullptr:&it->second;
}
bool Snapshot::hasDir(std::wstring_view path) const {
    return std::any_of(dirs.begin(),dirs.end(),[&](const auto& d){return same(d,path);});
}

namespace {
// "GW2VRLab.1a2b3c4d" -> "GW2VRLab"
std::wstring withoutHash(std::wstring stem) {
    const auto dot=stem.rfind(L'.');
    if(dot!=stem.npos && stem.size()-dot==9 && stem.find_first_not_of(L"0123456789abcdef",dot+1)==stem.npos) stem.resize(dot);
    return stem;
}
bool listed(const Manifest& m,const std::wstring& path,const std::string& sha) {
    return std::any_of(m.files.begin(),m.files.end(),[&](const auto& f){return same(f.path,path) && f.sha==sha;});
}
// In a loader slot only the file itself counts. A damaged or forged manifest
// must never make us remove the loader of another add-on.
bool isOurs(const Manifest& m,const std::wstring& path,const FileFacts* f) {
    return f && (identify(*f)==Kind::Ours || (!isSlot(path) && listed(m,path,f->sha)));
}
// Written by the running add-on, so the manifest does not know them.
bool generated(std::wstring_view path) {
    if(!under(path,home)) return false;
    const auto name=lower(path.substr(std::size(home)));
    return name==L"host.txt" || (name.compare(0,5,L"gw2vr")==0 && name.find(L".log")!=name.npos && name.find(L'\\')==name.npos);
}
bool settings(std::wstring_view path) {
    // settings.ini with its copies, window places, and Good Render's own options
    return (under(path,home) && lower(path).compare(0,std::size(settingsPath)-1,lower(settingsPath))==0) ||
        same(path,std::wstring(home)+L"\\windows.ini") || under(path,std::wstring(runtimeDir)+L"\\GoodRender");
}
}
bool matters(std::wstring_view path,const Manifest& m,const std::vector<Payload>& payloads) {
    return isSlot(path) || addonFile(path) || same(path,manifestPath) || generated(path) || settings(path) ||
        (under(path,home) && endsWith(path,setAside)) ||
        std::any_of(std::begin(slots),std::end(slots),[&](auto* s){return same(path,nextOf(s));}) ||
        std::any_of(m.files.begin(),m.files.end(),[&](const auto& f){return same(f.path,path);}) ||
        std::any_of(m.moved.begin(),m.moved.end(),[&](const auto& f){return same(f.to,path) || same(f.from,path);}) ||
        std::any_of(payloads.begin(),payloads.end(),[&](const auto& p){return same(p.path,path);});
}

Manifest rebuild(const Snapshot& s,const std::vector<Payload>& payloads) {
    Manifest m;
    for(const auto& [path,f]:s.files) {
        if(!f.exists) continue;
        if(identify(f)==Kind::Ours && ownPath(path)) {
            m.files.push_back({f.sha,f.size,path});
            if(isSlot(path) && m.slot.empty()) m.slot=path;
            if(same(path,corePath)) m.version=f.version;
        }
        if(endsWith(path,switchedOff) && identify(f)==Kind::OldNexus) {
            const auto stem=withoutHash(path.substr(0,path.size()-std::size(switchedOff)+1));
            m.moved.push_back({f.sha,stem+L".dll",path,Manifest::Why::OldAddon});
        }
        if(under(path,home) && endsWith(path,setAside))
            m.moved.push_back({f.sha,withoutHash(path.substr(0,path.size()-std::size(setAside)+1)),path,Manifest::Why::Aside});
    }
    // Files without our mark count as ours only when they are the ones we ship.
    if(!m.files.empty()) for(const auto& p:payloads)
        if(const auto* f=p.path.empty()?nullptr:s.find(p.path); f && identify(*f)!=Kind::Ours) m.files.push_back({p.sha,p.size,p.path});
    for(const auto* slot:slots)
        if(const auto* f=s.find(nextOf(slot))) m.moved.push_back({f->sha,slot,nextOf(slot),Manifest::Why::Chain});
    for(const auto* d:{runtimeDir,setupDir}) if(s.hasDir(d)) m.dirs.push_back(d);
    return m;
}

namespace {
// Follows the folder through the plan, so later steps see earlier ones.
struct Builder {
    const Snapshot& s;
    Plan plan;
    std::map<std::wstring,FileFacts,NameLess> now;
    explicit Builder(const Snapshot& snap):s(snap),now(snap.files) {}
    const FileFacts* find(const std::wstring& path) const {
        const auto it=now.find(path);
        return it==now.end() || !it->second.exists?nullptr:&it->second;
    }
    void makeDir(const std::wstring& path) { plan.ops.push_back({Op::Type::MakeDir,path}); }
    void removeDir(const std::wstring& path) { plan.ops.push_back({Op::Type::RemoveDir,path}); }
    void drop(const std::wstring& path) {
        plan.ops.push_back({Op::Type::Drop,path,{},find(path)->sha});
        now.erase(path);
    }
    void move(const std::wstring& from,const std::wstring& to) {
        auto f=*find(from);
        plan.ops.push_back({Op::Type::Move,from,to,f.sha});
        now.erase(from);
        now[to]=std::move(f);
    }
    void put(const std::wstring& path,const Payload& p) {
        plan.ops.push_back({Op::Type::Put,path,{},p.sha,p.data,p.size});
        FileFacts f;
        f.exists=true; f.sha=p.sha; f.size=p.size;
        now[path]=std::move(f);
    }
    // "x.dll" -> "x<end>", or "x.<sha8><end>" when that name is taken.
    std::wstring freeName(const std::wstring& stem,const std::string& sha,const wchar_t* end) const {
        auto name=stem+end;
        if(find(name)) name=stem+L"."+wide(sha.substr(0,8))+end;
        for(int i=2;find(name);++i) name=stem+L"."+std::to_wstring(i)+end;
        return name;
    }
};
template<class T,class Test> void eraseIf(std::vector<T>& v,Test test) { v.erase(std::remove_if(v.begin(),v.end(),test),v.end()); }

void install(Builder& b,const std::vector<Payload>& payloads,const std::wstring& version,const Manifest& old,const Choices& choice) {
    auto& plan=b.plan;
    const auto kindAt=[&](const std::wstring& path){const auto* f=b.find(path);return f?identify(*f):Kind::Missing;};
    const auto ours=[&](const std::wstring& path){return isOurs(old,path,b.find(path));};
    const Payload* proxy{};
    for(const auto& p:payloads) if(p.path.empty()) proxy=&p;

    // Keep the slot we already have. Never take one that belongs to someone else.
    const std::wstring first=slots[0],second=slots[1];
    bool chain{};
    if(ours(first)) plan.slot=first;
    else if(ours(second)) plan.slot=second;
    else if(!b.find(first)) plan.slot=first;
    else if(!b.find(second)) plan.slot=second;
    else {
        plan.slot=first;
        chain=true;
        plan.blockName=describe(*b.find(first),first);
        const bool agreed=std::any_of(old.moved.begin(),old.moved.end(),
            [&](const auto& m){return m.why==Manifest::Why::Chain && same(m.from,first);});
        if(!choice.chain && !agreed) { plan.block=Block::NeedsChain; return; }
    }
    Manifest m=old;
    m.version=version; m.slot=plan.slot; m.machine=old.machine || choice.elevated;
    m.files.clear();
    for(const auto* dir:{addons,home,runtimeDir,setupDir}) {
        if(b.s.hasDir(dir)) continue;
        b.makeDir(dir);
        if(std::none_of(m.dirs.begin(),m.dirs.end(),[&](const auto& d){return same(d,dir);})) m.dirs.push_back(dir);
    }

    // Files that go away or change. The loader leaves first and returns last,
    // so an interrupted update leaves a game that starts without us.
    bool changed=!plan.ops.empty() || chain;
    for(const auto& p:payloads) if(!p.path.empty()) {
        const auto* f=b.find(p.path);
        changed=changed || !f || f->sha!=p.sha;
    }
    const auto wanted=[&](const std::wstring& path) {
        return same(path,plan.slot) || std::any_of(payloads.begin(),payloads.end(),[&](const auto& p){return same(p.path,path);});
    };
    for(const auto& f:old.files) changed=changed || (!wanted(f.path) && ours(f.path));
    const auto* held=b.find(plan.slot);
    if(held && !chain && (changed || held->sha!=proxy->sha)) b.drop(plan.slot);
    for(const auto* slot:slots) if(!same(slot,plan.slot) && ours(slot)) {
        b.drop(slot);
        const auto next=nextOf(slot);
        if(b.find(next)) {
            b.move(next,slot);
            eraseIf(m.moved,[&](const auto& row){return same(row.to,next);});
        }
    }

    std::vector<std::wstring> oldAddons;
    for(const auto& [path,f]:b.now)
        if(addonFile(path) && endsWith(path,L".dll") && identify(f)==Kind::OldNexus) oldAddons.push_back(path);
    for(const auto& path:oldAddons) {
        const auto sha=b.find(path)->sha;
        const auto to=b.freeName(path.substr(0,path.size()-4),sha,switchedOff);
        b.move(path,to);
        m.moved.push_back({sha,path,to,Manifest::Why::OldAddon});
        plan.disabled.push_back(path);
    }

    for(const auto& p:payloads) if(!p.path.empty()) {
        m.files.push_back({p.sha,p.size,p.path});
        const auto* f=b.find(p.path);
        if(f && f->sha==p.sha) continue;
        if(f && ours(p.path)) b.drop(p.path);
        else if(f) {
            const auto sha=f->sha;
            const auto to=b.freeName(p.path,sha,setAside);
            b.move(p.path,to);
            m.moved.push_back({sha,p.path,to,Manifest::Why::Aside});
        }
        b.put(p.path,p);
    }
    for(const auto& f:old.files) if(!wanted(f.path) && b.find(f.path)) {
        if(ours(f.path)) b.drop(f.path);
        else plan.left.push_back(f.path);
    }

    if(chain) {
        const auto next=nextOf(plan.slot);
        if(const auto* before=b.find(next)) {
            // The chained add-on updated itself over our loader. Its newer file wins.
            const auto was=identify(*before);
            if(was!=kindAt(plan.slot) || (was==Kind::Other && before->product!=b.find(plan.slot)->product) || was==Kind::Unreadable) {
                plan.block=Block::ChainBusy;
                plan.blockName=next;
                return;
            }
            b.drop(next);
        }
        const auto sha=b.find(plan.slot)->sha;
        b.move(plan.slot,next);
        eraseIf(m.moved,[&](const auto& row){return same(row.to,next);});
        m.moved.push_back({sha,plan.slot,next,Manifest::Why::Chain});
    }
    plan.chained=b.find(nextOf(plan.slot))!=nullptr;
    m.files.push_back({proxy->sha,proxy->size,plan.slot});
    const auto text=m.text();
    if(text!=b.s.manifestText) {
        if(const auto* f=b.find(manifestPath); f) b.drop(manifestPath);
        plan.ops.push_back({Op::Type::Put,manifestPath,{},{},nullptr,text.size(),text});
    }
    if(!b.find(plan.slot)) b.put(plan.slot,*proxy);
    for(const auto* slot:slots)
        if(const auto* f=b.s.find(slot); f && !ours(slot) && identify(*f)!=Kind::Ours && !(chain && same(slot,plan.slot)))
            plan.others.push_back(describe(*f,slot));
}

void uninstall(Builder& b,const Manifest& m,const Choices& choice) {
    auto& plan=b.plan;
    const auto ours=[&](const std::wstring& path){return isOurs(m,path,b.find(path));};
    for(const auto* slot:slots) if(ours(slot)) b.drop(slot);
    for(const auto& f:m.files) if(b.find(f.path)) {
        if(ours(f.path)) b.drop(f.path);
        else plan.left.push_back(f.path);
    }
    std::vector<std::wstring> extra;
    for(const auto& [path,f]:b.now)
        if(f.exists && (generated(path) || (choice.deleteSettings && settings(path)) || same(path,manifestPath))) extra.push_back(path);
    for(const auto& path:extra) b.drop(path);
    // The newest copy of a name is the one that was in use last.
    for(auto row=m.moved.rbegin();row!=m.moved.rend();++row) {
        if(!b.find(row->to) || (row->why==Manifest::Why::OldAddon && choice.keepOldDisabled)) continue;
        if(b.find(row->from)) { plan.left.push_back(row->to); continue; }
        b.move(row->to,row->from);
        plan.restored.push_back(row->from);
    }
    std::vector<std::wstring> dirs=m.dirs;
    for(const auto* own:{runtimeDir,setupDir}) dirs.push_back(own);
    dirs.push_back(std::wstring(runtimeDir)+L"\\GoodRender");
    std::sort(dirs.begin(),dirs.end(),[](const auto& x,const auto& y){return x.size()!=y.size()?x.size()>y.size():lower(x)<lower(y);});
    dirs.erase(std::unique(dirs.begin(),dirs.end(),[](const auto& x,const auto& y){return same(x,y);}),dirs.end());
    for(const auto& dir:dirs) if(b.s.hasDir(dir)) b.removeDir(dir);
}
}

Plan makePlan(const Snapshot& s,const std::vector<Payload>& payloads,const std::wstring& version,Mode mode,const Choices& choice) {
    Builder b{s};
    const auto stored=Manifest::read(s.manifestText);
    const auto old=stored?*stored:rebuild(s,payloads);
    b.plan.installed=stored.has_value() || !old.files.empty();
    b.plan.machine=old.machine;
    b.plan.version=old.version;
    if(s.link && choice.elevated) b.plan.block=Block::Link;
    else if(s.otherDrive) b.plan.block=Block::OtherDrive;
    else if(mode!=Mode::Uninstall && !choice.downgrade && !old.version.empty() && compareVersions(old.version,version)>0) {
        b.plan.block=Block::Newer;
        b.plan.blockName=old.version;
    }
    if(b.plan.block) return b.plan;
    if(mode!=Mode::Uninstall) install(b,payloads,version,old,choice);
    else if(b.plan.installed || !old.moved.empty()) uninstall(b,old,choice);
    if(b.plan.block) b.plan.ops.clear();
    return b.plan;
}

std::optional<Options> parseArgs(const std::vector<std::wstring>& args,bool testBuild,std::wstring& error) {
    Options o;
    // The unattended updater only ever installs into an explicit folder. Do
    // not combine it with the GUI, uninstaller, elevation or consent switches.
    if(std::any_of(args.begin(),args.end(),[](const auto& s){return same(s,L"/waitpid");})) {
        error=L"/waitpid";
        if(args.size()!=5 || !same(args[0],L"/quiet") || !same(args[1],L"/dir") ||
           args[2].empty() || !same(args[3],L"/waitpid")) return {};
        const auto& pid=args[4];
        if(pid.empty() || pid.size()>10 || pid.front()==L'0') return {};
        uint64_t id{};
        for(const wchar_t c:pid) {
            if(c<L'0' || c>L'9') return {};
            id=id*10+uint64_t(c-L'0');
        }
        if(id>UINT32_MAX) return {};
        o.waitPid=uint32_t(id);
        o.quiet=true;
        o.dir=args[2];
        error.clear();
        return o;
    }
    for(size_t i=0;i<args.size();++i) {
        auto name=lower(args[i]);
        if(name.size()>2 && name.compare(0,2,L"--")==0) name=L"/"+name.substr(2);
        else if(name.size()>1 && name[0]==L'-') name[0]=L'/';
        const auto mode=[&](Mode m) {
            if(o.modeGiven && o.mode!=m) return false;
            o.mode=m;
            return o.modeGiven=true;
        };
        const auto value=[&](std::wstring& out) {
            if(++i>=args.size() || args[i].empty()) return false;
            out=args[i];
            return true;
        };
        const auto count=[&](int& out) { std::wstring v; return value(v) && (out=_wtoi(v.c_str()))>0; };
        bool ok=true;
        if(name==L"/install") ok=mode(Mode::Install);
        else if(name==L"/repair") ok=mode(Mode::Repair);
        else if(name==L"/uninstall") ok=mode(Mode::Uninstall);
        else if(name==L"/quiet") o.quiet=true;
        else if(name==L"/chain") o.choices.chain=true;
        else if(name==L"/allowdowngrade") o.choices.downgrade=true;
        else if(name==L"/deletesettings") o.choices.deleteSettings=true;
        else if(name==L"/keepolddisabled") o.choices.keepOldDisabled=true;
        else if(name==L"/noregister") o.registerApp=false;
        else if(name==L"/licences" || name==L"/licenses") o.licences=true;
        else if(name==L"/verify") o.verify=true;
        else if(name==L"/go") o.go=true;                 // the user already agreed in the first window
        else if(name==L"/dir") ok=value(o.dir);
        else if(name==L"/log") ok=value(o.log);
        else if(name==L"/after") ok=count(o.after);
        else if(testBuild && name==L"/testregistry") ok=value(o.testRegistry);
        else if(testBuild && name==L"/failat") ok=count(o.failAt);
        else if(testBuild && name==L"/dieat") ok=count(o.dieAt);
        else if(testBuild && name==L"/answer") o.answer=true;
        else ok=false;
        if(!ok) { error=i<args.size()?args[i]:args.back(); return {}; }
    }
    return o;
}
std::wstring quoteArg(std::wstring_view s) {
    std::wstring out=L"\"";
    size_t slashes=0;
    for(const wchar_t c:s) {
        if(c==L'"') out.append(slashes+1,L'\\');
        slashes=c==L'\\'?slashes+1:0;
        out+=c;
    }
    out.append(slashes,L'\\');
    return out+L"\"";
}
}
