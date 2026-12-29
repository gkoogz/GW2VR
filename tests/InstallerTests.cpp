#include "InstallerFixture.h"
#include "Flow.h"
#include <algorithm>
#include <objbase.h>
#include <shellapi.h>
#include <thread>

using namespace setup;
using namespace fixture;
namespace {
constexpr char hashA[]="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
std::vector<Payload> package(bool b) {
    static std::string proxyA=stub(L"TestProxyA.dll"),proxyB=stub(L"TestProxyB.dll"),coreA=stub(L"TestCoreA.dll"),coreB=stub(L"TestCoreB.dll"),
        render="render file",licence="licence",extra="extra",selfA="setup A",selfB="setup B";
    const auto item=[](const wchar_t* path,const std::string& s){return Payload{path,sha256(s.data(),s.size()),s.data(),s.size()};};
    std::vector<Payload> out{item(L"",b?proxyB:proxyA),item(corePath,b?coreB:coreA),item(L"addons\\GW2VR\\runtime\\GoodRender.dll",render),
        item(L"addons\\GW2VR\\LICENSES.txt",licence),item(setupCopy,b?selfB:selfA)};
    if(!b) out.push_back(item(L"addons\\GW2VR\\runtime\\Extra.txt",extra));
    return out;
}
std::wstring versionOf(bool b) { return b?L"1.1.0.0":L"1.0.0.0"; }
Plan planFor(const fs::path& root,Mode mode,bool b=false,Choices c={}) { return makePlan(look(root,package(b)),package(b),versionOf(b),mode,c); }
Watch idle() { Watch w; w.running=[]{return false;}; return w; }
Result run(const fs::path& root,Mode mode,Files& files,bool b=false,Choices c={}) {
    if(const auto r=recover(root,files,idle()); r.code) return r;
    const auto p=planFor(root,mode,b,c);
    if(p.block) { Result r; r.code=100+int(*p.block); return r; }
    return apply(root,p,files,idle());
}
FileFacts facts(std::wstring product,std::wstring company,std::wstring description,std::vector<std::string> exports,bool marker=false) {
    FileFacts f;
    f.exists=f.pe64=true; f.product=std::move(product); f.company=std::move(company); f.description=std::move(description);
    f.exports=std::move(exports); f.oldMarker=marker; f.sha=hashA;
    return f;
}

void planTests(const fs::path& root) {
    for(const auto* good:{"dxgi.dll","addons\\GW2VR\\setup\\install.txt","console.txt","addons\\communities.dll"}) CHECK(relative(good).has_value());
    for(const auto* bad:{"","\\x","x\\","a\\\\b","..\\x","a\\..\\b","a\\.\\b","C:\\x","C:x","a/b","\\\\server\\share","nul","a\\NUL.txt","com1.dll","LPT9","con .txt",
        "a.","a \\b","file:stream","a*b","a\tb","\xff\xfe"}) CHECK(!relative(bad));
    CHECK(ownPath(L"DXGI.dll") && ownPath(L"addons\\gw2vr\\x") && !ownPath(L"addons\\GW2VR") && !ownPath(L"addons\\GW2VRLab.dll") && !ownPath(L"Gw2.dat"));

    CHECK(identify({})==Kind::Missing);
    FileFacts broken; broken.exists=true;
    CHECK(identify(broken)==Kind::Unreadable);
    CHECK(identify(facts(L"GW2VR",L"",L"",{"GW2VR_HostAbi"}))==Kind::Ours);
    CHECK(identify(facts(L"GW2VR",L"",L"",{"GW2VR_Start"}))==Kind::Ours);
    CHECK(identify(facts(L"",L"",L"",{"GetAddonDef"},true))==Kind::OldNexus);
    CHECK(identify(facts(L"GW2VR",L"",L"",{"GetAddonDef"}))==Kind::OldNexus);
    CHECK(identify(facts(L"",L"",L"",{"GetAddonDef"}))==Kind::Other);
    CHECK(identify(facts(L"Nexus",L"Raidcore",L"",{"D3D11CreateDevice"}))==Kind::Nexus);
    CHECK(identify(facts(L"",L"",L"ArcDPS",{}))==Kind::ArcDps);
    CHECK(identify(facts(L"x",L"",L"",{"ReShadeVersion"}))==Kind::ReShade);
    CHECK(identify(facts(L"",L"Microsoft Corporation",L"",{}))==Kind::Microsoft);
    CHECK(compareVersions(L"0.9.50.26",L"0.9.50.9")>0 && compareVersions(L"1.0",L"1.0.0.0")==0 && compareVersions(L"0.9",L"0.10")<0);

    // The manifest is untrusted. One bad row spoils all of it.
    Manifest m;
    m.version=L"1.0"; m.slot=L"dxgi.dll";
    m.files={{hashA,5,L"addons\\GW2VR\\GW2VR.dll"}};
    m.moved={{hashA,L"addons\\GW2VRLab.dll",L"addons\\GW2VRLab.nexus.disabled",Manifest::Why::OldAddon},{hashA,L"dxgi.dll",L"dxgi_gw2vr_next.dll",Manifest::Why::Chain}};
    m.dirs={L"addons\\GW2VR"};
    const auto text=m.text();
    CHECK(Manifest::read(text) && Manifest::read(text)->text()==text);
    const std::string head="gw2vr-install\t1\nversion\t1.0\nslot\tdxgi.dll\n",sha=hashA;
    CHECK(Manifest::read(head+"end\n"));
    for(const auto& row:{"file\t"+sha+"\t5\tGw2.dat","file\t"+sha+"\t5\taddons\\GW2VR\\..\\..\\Gw2.dat","file\t"+sha+"\t5\tC:\\Windows\\x.dll",
        "file\t"+sha+"\t5\taddons\\ArcDPS.dll","file\t"+sha+"\t-5\tdxgi.dll",std::string("file\tshort\t5\tdxgi.dll"),"file\t"+sha+"\t5\tdxgi_gw2vr_next.dll",
        "moved\t"+sha+"\taddons\\x.dll\tGw2.dat\told","moved\t"+sha+"\tGw2-64.exe\taddons\\x.nexus.disabled\told","moved\t"+sha+"\tdxgi.dll\td3d11.dll\tchain",
        "moved\t"+sha+"\tbin64\\dxgi.dll\tbin64\\dxgi_gw2vr_next.dll\tchain","moved\t"+sha+"\taddons\\GW2VR\\a\taddons\\GW2VR\\b\taside",
        std::string("dir\tbin64"),std::string("dir\t.."),std::string("slot\tversion.dll"),std::string("what\tis this")})
        CHECK(!Manifest::read(head+row+"\nend\n"));
    CHECK(!Manifest::read(head) && !Manifest::read("") && !Manifest::read(text.substr(0,text.size()/2)));

    const std::string vdf="// comment\n\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"C:\\\\Games \\\"x\\\"\"\n\t\t\"apps\" { \"1284210\" \"5\" \"path\" \"no\" }\n\t}\n"
        "\t\"1\" { \"path\" \"D:\\\\Spiele \xc3\xbc\" }\n}\n";
    CHECK((steamLibraries(vdf)==std::vector<std::wstring>{L"C:\\Games \"x\"",L"D:\\Spiele \u00fc"}));
    CHECK((steamLibraries("\"LibraryFolders\" { \"TimeNextStatsReport\" \"9\" \"1\" \"E:\\\\Old\" }")==std::vector<std::wstring>{L"E:\\Old"}));
    CHECK(steamLibraries("\"libraryfolders\" { \"0\" { \"path\" ").empty());
    CHECK(steamLibraries("{{{{").empty());
    std::string deep="\"libraryfolders\"";
    for(int i=0;i<500;++i) deep+="{\"a\"";
    CHECK(steamLibraries(deep).empty() && steamLibraries(std::string(2<<20,'{')).empty());
    CHECK(steamInstallDir("\"AppState\" { \"appid\" \"1284210\" \"installdir\" \"Guild Wars 2\" }")==L"Guild Wars 2");
    CHECK(steamInstallDir("\"AppState\" { \"installdir\" \"..\\\\..\\\\Windows\" }").empty());
    CHECK(gameFromSettings("<A><INSTALLPATH Value=\"D:\\Tom &amp; Co\\GW2\\\"/><X/></A>")==L"D:\\Tom & Co\\GW2\\");
    CHECK(gameFromSettings("<INSTALLPATH />  Value=\"x\"").empty() && gameFromSettings("").empty());
    CHECK(gameFromEpic(R"({"a":[1,2,{"InstallLocation":"no"}],"LaunchExecutable":"bin/Gw2-64.exe","InstallLocation":"D:\\Epic\\GW2"})")==L"D:\\Epic\\GW2");
    CHECK(gameFromEpic(R"({"LaunchExecutable":"other.exe","InstallLocation":"D:\\x"})").empty());
    CHECK(jsonString("{\"runtime\":{\"name\":\"S\\u00fc\\ud83d\\ude00\\\"\",\"x\":null}}",{"runtime","name"})==std::string("S\xc3\xbc\xf0\x9f\x98\x80\""));
    CHECK(!jsonString(R"({"runtime":)",{"runtime"}) && !jsonString(std::string(5000,'['),{"a"}) && !jsonString(R"({"a":1})",{"a"}));

    std::string json=R"({"file_format_version":"1.0.0","runtime":{"library_path":"bin\\vrclient_x64.dll","name":"SteamVR"}})";
    std::wstring asked;
    const auto read=[&](const std::wstring&){return json.empty()?std::nullopt:std::optional(json);};
    const auto there=[&](const std::wstring& p){asked=p;return true;};
    const auto absent=[](const std::wstring&){return false;};
    auto vr=vrRuntime(L"C:\\Steam\\SteamVR\\steamxr_win64.json",false,read,there);
    CHECK(vr.state==VrRuntime::State::Ready && vr.name==L"SteamVR" && asked==L"C:\\Steam\\SteamVR\\bin\\vrclient_x64.dll");
    CHECK(vrRuntime(L"C:\\a.json",false,read,absent).state==VrRuntime::State::Broken);
    CHECK(vrRuntime(L"",true,read,there).state==VrRuntime::State::None && shown(vrRuntime(L"",true,read,there)).find(L"XR_RUNTIME_JSON")!=std::wstring::npos);
    json=R"({"runtime":{"library_path":"D:/Oculus/lib.dll"}})";
    vr=vrRuntime(L"D:\\Oculus\\oculus_openxr_64.json",false,read,there);
    CHECK(vr.name==L"Meta Quest Link" && asked==L"D:\\Oculus\\lib.dll");
    json="{broken"; CHECK(vrRuntime(L"C:\\a.json",false,read,there).state==VrRuntime::State::Broken);
    json.clear(); CHECK(vrRuntime(L"C:\\a.json",false,read,there).state==VrRuntime::State::Broken);

    std::wstring wrong;
    const auto o=parseArgs({L"/Uninstall",L"--quiet",L"-dir",L"D:\\My Games",L"/deletesettings"},false,wrong);
    CHECK(o && o->mode==Mode::Uninstall && o->quiet && o->dir==L"D:\\My Games" && o->choices.deleteSettings);
    CHECK(!parseArgs({L"/install",L"/uninstall"},false,wrong) && !parseArgs({L"/dir"},false,wrong) && !parseArgs({L"D:\\x"},false,wrong));
    CHECK(!parseArgs({L"/dieat",L"3"},false,wrong) && parseArgs({L"/dieat",L"3"},true,wrong));
    const auto update=parseArgs({L"/quiet",L"/dir",L"D:\\My Games",L"/waitpid",L"12345"},false,wrong);
    CHECK(update && update->quiet && update->mode==Mode::Install && update->waitPid==12345 &&
          !update->after && !update->choices.downgrade && update->dir==L"D:\\My Games");
    for(const auto* pid:{L"",L"0",L"01",L"+4",L"-4",L"4 ",L"1x",L"4294967296",L"99999999999"})
        CHECK(!parseArgs({L"/quiet",L"/dir",L"D:\\x",L"/waitpid",pid},false,wrong));
    for(const auto* extra:{L"/uninstall",L"/go",L"/verify",L"/allowdowngrade",L"/chain",L"/quiet"})
        CHECK(!parseArgs({L"/quiet",L"/dir",L"D:\\x",L"/waitpid",L"1",extra},false,wrong));
    CHECK(!parseArgs({L"/dir",L"D:\\x",L"/waitpid",L"1"},false,wrong));
    CHECK(!parseArgs({L"/quiet",L"/waitpid",L"1"},false,wrong));
    CHECK(!parseArgs({L"/quiet",L"/dir",L"D:\\x",L"/waitpid",L"1",L"/after",L"2"},false,wrong));
    for(const std::wstring s:{L"D:\\a b\\",L"x\"y",L"\\\\s\\\"",L""}) {
        int n{};
        const auto parts=CommandLineToArgvW((L"x.exe "+quoteArg(s)).c_str(),&n);
        CHECK(n==2 && s==parts[1]);
    }

    // The owner's folder: exactly these changes, everything else untouched.
    makeGame(root,{false,false,false,true});
    auto p=planFor(root,Mode::Install);
    std::vector<std::wstring> got;
    for(const auto& op:p.ops) got.push_back((op.type==Op::Type::MakeDir?L"dir ":op.type==Op::Type::Put?L"put ":op.type==Op::Type::Move?L"move ":L"other ")+op.path);
    CHECK((got==std::vector<std::wstring>{L"dir addons\\GW2VR\\runtime",L"dir addons\\GW2VR\\setup",L"move addons\\GW2VRLab.dll",L"put addons\\GW2VR\\GW2VR.dll",
        L"put addons\\GW2VR\\runtime\\GoodRender.dll",L"put addons\\GW2VR\\LICENSES.txt",L"put addons\\GW2VR\\setup\\GW2VR-Setup.exe",
        L"put addons\\GW2VR\\runtime\\Extra.txt",L"put addons\\GW2VR\\setup\\install.txt",L"put dxgi.dll"}));
    CHECK(p.others==std::vector<std::wstring>{L"Nexus"} && p.slot==L"dxgi.dll");

    // Which loader name: free dxgi, then free d3d11, else only with consent.
    makeGame(root,{false,true});
    CHECK(planFor(root,Mode::Install).slot==L"dxgi.dll");
    makeGame(root,{false,false,true});
    CHECK(planFor(root,Mode::Install).slot==L"d3d11.dll");
    makeGame(root,{true,false,true});
    p=planFor(root,Mode::Install);
    CHECK(p.block==Block::NeedsChain && p.ops.empty() && p.blockName==L"ReShade");
    Choices chain; chain.chain=true;
    CHECK(planFor(root,Mode::Install,false,chain).chained);
    put(root/L"dxgi_gw2vr_next.dll","someone's file");
    CHECK(planFor(root,Mode::Install,false,chain).block==Block::ChainBusy);
    // A manifest that claims another add-on's loader does not make it ours.
    makeGame(root,{true});
    const auto nexus=stub(L"FakeNexus.dll");
    put(root/manifestPath,head+"file\t"+sha256(nexus.data(),nexus.size())+"\t5\td3d11.dll\nend\n");
    for(const auto mode:{Mode::Install,Mode::Repair,Mode::Uninstall}) for(const auto& op:planFor(root,mode).ops) CHECK(!same(op.path,L"d3d11.dll"));
    // Setup as administrator does not follow links.
    Snapshot s; s.link=true;
    Choices admin; admin.elevated=true;
    CHECK(makePlan(s,package(false),L"1",Mode::Install,admin).block==Block::Link && !makePlan(s,package(false),L"1",Mode::Install,{}).block);
}

struct Stop {};
// once: one change fails. always: everything fails from there on. crash: the program ends.
struct Faulty:Files {
    enum class How { Once,Always,Crash } how;
    int at,n{};
    Faulty(How h,int i):how(h),at(i) {}
    DWORD hit() {
        ++n;
        if(how==How::Crash && n==at) throw Stop{};
        return n==at || (how==How::Always && n>at)?ERROR_WRITE_FAULT:0;
    }
    DWORD makeDir(const fs::path& p) override { const auto e=hit(); return e?e:Files::makeDir(p); }
    DWORD removeDir(const fs::path& p) override { const auto e=hit(); return e?e:Files::removeDir(p); }
    DWORD write(const fs::path& p,const void* d,uint64_t s) override { const auto e=hit(); return e?e:Files::write(p,d,s); }
    DWORD move(const fs::path& a,const fs::path& b) override { const auto e=hit(); return e?e:Files::move(a,b); }
    DWORD remove(const fs::path& p) override { const auto e=hit(); return e?e:Files::remove(p); }
};
// Names of the work folder and empty folders do not count after a late failure.
Digest settled(const fs::path& root,Files& f) { recover(root,f,idle()); return digest(root); }
Digest withoutTimes(Digest d) { for(auto& [n,v]:d) std::get<3>(v)=0; return d; }
void faultTests(const fs::path& root) {
    struct Case { const char* name; Shape shape; bool chain; int before; Mode mode; bool b; };
    const Case cases[]={
        {"clean install",{},false,0,Mode::Install,false},
        {"owner install",{false,false,false,true},false,0,Mode::Install,false},
        {"chain install",{true,false,true,false,true},true,0,Mode::Install,false},
        {"update",{false,false,false,true},false,1,Mode::Install,true},
        {"owner uninstall",{false,false,false,true},false,1,Mode::Uninstall,false},
        {"chain uninstall",{true,false,true},true,1,Mode::Uninstall,false},
    };
    for(const auto& c:cases) {
        Files real;
        Choices choice; choice.chain=c.chain;
        const auto prepare=[&]{makeGame(root,c.shape); if(c.before) CHECK(run(root,Mode::Install,real,false,choice).code==Done);};
        prepare();
        CHECK(run(root,c.mode,real,c.b,choice).code==Done);
        const auto after=withoutTimes(digest(root));
        int steps=0;
        for(const auto how:{Faulty::How::Once,Faulty::How::Always,Faulty::How::Crash}) for(int n=1;;++n) {
            prepare();
            const auto start=digest(root);
            Faulty f(how,n);
            Result r;
            bool crashed=false;
            try { r=run(root,c.mode,f,c.b,choice); } catch(const Stop&) { crashed=true; }
            if(f.n<n) { steps=n-1; break; }
            const auto what=std::string(c.name)+" step "+std::to_string(n)+(how==Faulty::How::Once?" once":how==Faulty::How::Always?" always":" crash");
            if(how==Faulty::How::Once && !crashed) {
                // Right away, without a second run.
                if(r.code==Failed) CHECK(equal(start,digest(root),what.c_str()));
                else CHECK(r.code==Done);
            }
            const auto end=settled(root,real);
            CHECK(!fs::exists(root/work));
            if(r.code==Done && !crashed) {
                auto have=withoutTimes(end);
                // An empty folder may stay when Windows refuses to remove it.
                for(const auto* d:{addons,home,runtimeDir,setupDir}) if(!after.count(d) && have.count(d) && std::get<0>(have[d])) have.erase(d);
                CHECK(equal(after,have,what.c_str()));
            } else if(withoutTimes(end)!=after) CHECK(equal(start,end,what.c_str()));
            CHECK(settled(root,real)==end);
            CHECK(run(root,c.mode,real,c.b,choice).code==Done);
        }
        std::printf("%s: %d changes, each failed three ways\n",c.name,steps);
        CHECK(steps>10);
    }
    // A journal that was tampered with is refused and nothing moves.
    makeGame(root,{});
    const std::string sha=hashA;
    for(const auto& row:{"move\t"+sha+"\tGw2.dat\tdxgi.dll","move\t"+sha+"\t..\\x\tdxgi.dll","move\t"+sha+"\tdxgi.dll\tbin64\\x.dll",std::string("dir\tbin64"),std::string("rmdir\t..")}) {
        put(root/work/L"journal.txt","gw2vr-journal\t1\n"+row+"\nend\n");
        const auto start=digest(root);
        Files real;
        CHECK(recover(root,real,idle()).code==NotRestored);
        CHECK(equal(start,digest(root),"tampered journal"));
    }
}

void fileTests(const fs::path& root) {
    // Damaged programs must neither crash the reader nor count as known.
    const auto whole=stub(L"TestProxyA.dll");
    CHECK(readImage(whole).valid && readImage(whole).exports.size()==2);
    for(size_t n=0;n<whole.size();n+=7) CHECK(!readImage(std::string_view(whole).substr(0,n)).valid);
    unsigned random=1;
    for(int i=0;i<20000;++i) {
        auto bad=whole;
        for(int k=0;k<4;++k) { random=random*1664525u+1013904223u; bad[(random>>8)%std::min<size_t>(bad.size(),1500)]=char(random>>24); }
        readImage(bad);
    }
    makeGame(root,{true});
    CHECK(identify(inspect(root/L"d3d11.dll"))==Kind::Nexus);
    put(root/L"x.dll",whole);
    const auto f=inspect(root/L"x.dll");
    CHECK(identify(f)==Kind::Ours && f.version==L"1.0.0.0" && f.product==L"GW2VR");
    put(root/L"x.dll",stub(L"FakeOld.dll")); CHECK(identify(inspect(root/L"x.dll"))==Kind::OldNexus);
    put(root/L"x.dll",stub(L"FakeArc.dll")); CHECK(identify(inspect(root/L"x.dll"))==Kind::ArcDps);
    put(root/L"x.dll",stub(L"FakeReShade.dll")); CHECK(identify(inspect(root/L"x.dll"))==Kind::ReShade);
    put(root/L"x.dll","text"); CHECK(identify(inspect(root/L"x.dll"))==Kind::Unreadable);
    CHECK(sha256("abc",3)=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(runtimeNotice(0).empty() && runtimeNotice(9900).size()>40);
    CHECK(isGame(root) && !isGame(root/L"bin64") && writeError(root)==0);

    // Changed files. A foreign loader over ours stays and is reported.
    Files real;
    makeGame(root,{false,false,false,true});
    const auto before=digest(root);
    CHECK(run(root,Mode::Install,real).code==Done);
    CHECK(planFor(root,Mode::Install).ops.empty() && planFor(root,Mode::Repair).ops.empty());
    fs::remove(root/L"dxgi.dll");
    put(root/L"dxgi.dll",stub(L"FakeReShade.dll"));
    auto p=planFor(root,Mode::Uninstall);
    CHECK(p.left==std::vector<std::wstring>{L"dxgi.dll"});
    CHECK(apply(root,p,real,idle()).code==Done);
    CHECK(bytes(root/L"dxgi.dll")==stub(L"FakeReShade.dll"));
    fs::remove(root/L"dxgi.dll");
    CHECK(equal(before,digest(root),"after foreign loader"));

    // The old add-on comes back by hand: it is switched off again, both copies survive.
    CHECK(run(root,Mode::Install,real).code==Done);
    put(root/L"addons/GW2VRLab.dll",stub(L"FakeOld.dll")+"newer");
    CHECK(run(root,Mode::Install,real,true).code==Done);
    CHECK(!fs::exists(root/L"addons/GW2VRLab.dll") && !fs::exists(root/L"addons/GW2VR/runtime/Extra.txt"));
    CHECK(planFor(root,Mode::Install).block==Block::Newer);
    p=planFor(root,Mode::Uninstall,true);
    CHECK(p.left.size()==1 && apply(root,p,real,idle()).code==Done);
    CHECK(bytes(root/L"addons/GW2VRLab.dll")==stub(L"FakeOld.dll")+"newer" && bytes(root/L"addons/GW2VRLab.nexus.disabled")==stub(L"FakeOld.dll"));

    // Lost, broken and forged manifests still give a full removal.
    for(const std::string text:{"","rubbish","gw2vr-install\t1\nversion\t1.0\nslot\tdxgi.dll\nfile\tx\t1\t..\\Gw2.dat\nend\n"}) {
        makeGame(root,{true,false,true,false,true});
        const auto start=digest(root);
        Choices chain; chain.chain=true;
        CHECK(run(root,Mode::Install,real,false,chain).code==Done);
        fs::remove(root/manifestPath);
        if(!text.empty()) put(root/manifestPath,text);
        CHECK(run(root,Mode::Uninstall,real).code==Done);
        CHECK(equal(start,digest(root),"damaged manifest"));
    }
    // A chained add-on that updates itself over our loader keeps its newer file.
    makeGame(root,{true,false,true});
    Choices chain; chain.chain=true;
    CHECK(run(root,Mode::Install,real,false,chain).code==Done);
    fs::remove(root/L"dxgi.dll");
    put(root/L"dxgi.dll",stub(L"FakeReShade.dll")+"update");
    CHECK(run(root,Mode::Repair,real).code==Done && bytes(root/L"dxgi_gw2vr_next.dll")==stub(L"FakeReShade.dll")+"update");
    CHECK(run(root,Mode::Uninstall,real).code==Done && bytes(root/L"dxgi.dll")==stub(L"FakeReShade.dll")+"update");
    // A file someone else left at one of our names is set aside and comes back.
    makeGame(root,{});
    put(root/corePath,"mine");
    const auto odd=digest(root);
    CHECK(run(root,Mode::Install,real).code==Done && bytes(root/L"addons/GW2VR/GW2VR.dll.before")=="mine");
    CHECK(run(root,Mode::Uninstall,real).code==Done && equal(odd,digest(root),"set aside"));
    // Settings stay unless asked otherwise. The old settings.txt always stays.
    makeGame(root,{false,false,false,false,true});
    CHECK(run(root,Mode::Install,real).code==Done);
    for(const auto* own:{L"GW2VR.log",L"GW2VR.1.log",L"host.txt",L"windows.ini",L"settings.ini.old"}) put(root/home/own,"x");
    put(root/L"addons/GW2VR/runtime/GoodRender/settings.json","{}");
    Choices drop; drop.deleteSettings=true;
    CHECK(run(root,Mode::Uninstall,real,false,drop).code==Done);
    CHECK(!fs::exists(root/settingsPath) && fs::exists(root/L"addons/GW2VR/settings.txt") && !fs::exists(root/runtimeDir));
    CHECK(std::distance(fs::directory_iterator(root/home),fs::directory_iterator())==1);

    // The Windows app entry, under a test key.
    const Registration key{HKEY_CURRENT_USER,L"Software\\GW2VR-Test\\"+std::to_wstring(GetCurrentProcessId())};
    makeGame(root/L"Guild Wars 2",{});
    const auto game=root/L"Guild Wars 2";
    CHECK(registerApp(key,game,L"1.2.3.4",4096)==0);
    wchar_t text[600]{};
    DWORD size=sizeof text;
    const auto name=key.base+L"\\GW2VR-"+folderId(game);
    CHECK(!RegGetValueW(key.hive,name.c_str(),L"QuietUninstallString",RRF_RT_REG_SZ,nullptr,text,&size));
    CHECK(text==quoteArg((game/setupCopy).wstring())+L" /uninstall /dir "+quoteArg(game.wstring())+L" /quiet");
    CHECK(folderId(game)==folderId(root/L"guild wars 2\\") && folderId(game)!=folderId(root));
    const auto found=findGames(key.base);
    CHECK(std::any_of(found.begin(),found.end(),[&](const auto& g){return sameFile(g,game);}));
    unregisterApp(key,game);
    CHECK(RegGetValueW(key.hive,name.c_str(),L"DisplayName",RRF_RT_REG_SZ,nullptr,text,&size)==ERROR_FILE_NOT_FOUND);
    RegDeleteKeyW(key.hive,key.base.c_str());
    RegDeleteKeyW(HKEY_CURRENT_USER,L"Software\\GW2VR-Test");      // only succeeds when empty
}

// Optional: saves what a page looks like. Pass a folder after the fake game.
fs::path pictures;
void picture(HDESK desktop,int number) {
    HWND window{};
    for(int i=0;!window && i<40;++i) {
        Sleep(100);
        EnumDesktopWindows(desktop,[](HWND w,LPARAM p)->BOOL {
            wchar_t name[32]{};
            GetClassNameW(w,name,32);
            if(!IsWindowVisible(w) || wcscmp(name,L"#32770")) return TRUE;
            *reinterpret_cast<HWND*>(p)=w;
            return FALSE;
        },LPARAM(&window));
    }
    if(!window) return;
    Sleep(300);
    RECT r{};
    GetWindowRect(window,&r);
    const int w=r.right-r.left,h=r.bottom-r.top;
    const auto screen=GetDC(window),dc=CreateCompatibleDC(screen);
    BITMAPINFO info{{sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB}};
    void* pixels{};
    const auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
    const auto before=SelectObject(dc,bitmap);
    PrintWindow(window,dc,0);
    GdiFlush();
    BITMAPFILEHEADER head{0x4d42,DWORD(54+w*h*4),0,0,54};
    std::ofstream out(pictures/(std::to_wstring(number)+L".bmp"),std::ios::binary);
    out.write(reinterpret_cast<char*>(&head),14).write(reinterpret_cast<char*>(&info.bmiHeader),40).write(static_cast<char*>(pixels),w*h*4);
    SelectObject(dc,before); DeleteObject(bitmap); DeleteDC(dc); ReleaseDC(window,screen);
    PostMessageW(window,WM_CLOSE,0,0);
}
// Shows every page on a desktop nobody sees, so a page Windows rejects is found.
void dialogTests(const fs::path& root) {
    CHECK(modernControls());
    const auto hidden=CreateDesktopW(L"GW2VR-Setup-Test",nullptr,nullptr,0,GENERIC_ALL,nullptr);
    CHECK(hidden);
    if(!hidden) return;
    makeGame(root,{true,false,true,true});
    std::thread([&] {
        CHECK(SetThreadDesktop(hidden));
        CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        answerPages=true;
        Package package;
        package.version=L"1.0.0.0";
        Job job;
        job.root=root; job.package=&package; job.files=::package(false);
        Plan plan=planFor(root,Mode::Install);
        plan.blockName=L"ReShade <b>"; plan.others={L"Nexus"}; plan.disabled={L"addons\\GW2VRLab.dll"}; plan.restored=plan.disabled;
        int pages=0;
        const auto ok=[&](const Page& p) {
            if(!pictures.empty() && !p.finished) {
                answerPages=false;
                std::thread camera([&]{SetThreadDesktop(hidden);picture(hidden,pages);});
                show(p);
                camera.join();
                answerPages=true;
            }
            const auto a=show(p);
            CHECK(a.error==S_OK);
            if(!p.finished) CHECK(a.button==p.first);
            CHECK(!p.title.empty() && p.title.size()<60 && p.text.size()<600);
            ++pages;
        };
        ok(welcomePage(job,plan,{VrRuntime::State::Broken,L"x",true},L"Notice"));
        plan.installed=true;
        ok(welcomePage(job,plan,{},{}));
        ok(removePage(job,plan)); ok(chainPage(plan)); ok(newerPage(plan,L"1.0")); ok(folderPage({})); ok(folderPage({root,root})); ok(adminPage());
        int polls=0;
        ok(waitPage([&]{return ++polls>2;}));
        ok(progressPage(Mode::Install,[]{return 40;},[&]{return ++polls>5;},[]{}));
        for(int code=0;code<=12;++code) for(const auto mode:{Mode::Install,Mode::Uninstall}) {
            Outcome out;
            out.code=code; out.plan=plan; out.result.path=L"dxgi.dll"; out.result.error=ERROR_DISK_FULL;
            ok(resultPage(explain(out,mode),[]{}));
        }
        std::printf("%d pages shown\n",pages);
        CoUninitialize();
    }).join();
    CloseDesktop(hidden);
}
}

int wmain(int argc,wchar_t** argv) {
    if(argc<3) return 2;
    const std::wstring part=argv[1];
    const fs::path root=argv[2];
    if(part==L"oldaddon") {
        // The real add-on DLL that setup has to switch off.
        const auto f=inspect(root);
        CHECK(identify(f)==Kind::OldNexus);
        return failures!=0;
    }
    if(argc<4) return 2;
    fakeGame=argv[3];
    if(part==L"plan") planTests(root);
    else if(part==L"faults") faultTests(root);
    else if(part==L"files") fileTests(root);
    else if(part==L"dialogs") { if(argc>4) pictures=argv[4]; dialogTests(root); }
    else return 2;
    wipe(root);
    std::printf("%d failures\n",failures);
    return failures!=0;
}
