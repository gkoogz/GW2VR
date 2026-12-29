// No network. The optional --handoff test starts only local stand-ins.
#include "distribution/Delivery.h"
#include <windows.h>
#include <bcrypt.h>
#include <msdelta.h>
#include <array>
#include <charconv>
#include <cstdio>
#include <deque>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace {
namespace fs=std::filesystem;
using namespace vr::dist;
using Result=DeliveryResult;
constexpr vr::pro::Version installed{0,9,51,26};
const std::wstring latest=L"github.com/gkoogz/GW2VR/releases/latest/download/GW2VR.update";
const std::wstring release=L"github.com/gkoogz/GW2VR/releases/download/v0.9.51.27/";
const fs::path copy=L"addons/GW2VR/setup/GW2VR-Setup.exe";
void require(bool ok,const char* reason) {if(!ok)throw std::runtime_error(reason);}
void put(const fs::path& path,const std::string& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path,std::ios::binary);
    require(bool(file.write(bytes.data(),std::streamsize(bytes.size()))),"Fixture write");
}
std::string read(const fs::path& path) {
    const auto n=fs::file_size(path);
    require(n>0 && n<=4*1024*1024,"Fixture size");
    std::string data(size_t(n),'\0');
    std::ifstream file(path,std::ios::binary);
    require(bool(file.read(data.data(),std::streamsize(n))),"Fixture read");
    return data;
}
struct Temp {
    fs::path root=fs::temp_directory_path()/(L"GW2VR-Delivery-"+std::to_wstring(GetCurrentProcessId())+
                                             L"-"+std::to_wstring(GetTickCount64()));
    Temp() {require(fs::create_directory(root),"Fresh test directory");}
    ~Temp() {
        for(int i=0;i<40;++i) {
            std::error_code ec;
            fs::remove_all(root,ec);
            if(!ec)return;
            Sleep(50);
        }
        std::fputs("Could not clean up synthetic test files.\n",stderr);
    }
};
std::string encode(const UCHAR* value) {
    constexpr char hexChars[]="0123456789abcdef";
    std::string out;
    for(size_t i=0;i<64;++i) {
        out+=hexChars[value[i]>>4];
        out+=hexChars[value[i]&15];
    }
    return out;
}
// Sign the synthetic release in memory. The private test key is never exported.
struct Signer {
    BCRYPT_ALG_HANDLE algorithm{};
    BCRYPT_KEY_HANDLE key{};
    std::string xy;
    Signer() {
        require(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_ECDSA_P256_ALGORITHM,nullptr,0)>=0 &&
                BCryptGenerateKeyPair(algorithm,&key,256,0)>=0 && BCryptFinalizeKeyPair(key,0)>=0,"Test key");
        std::array<UCHAR,sizeof(BCRYPT_ECCKEY_BLOB)+64> blob{};
        ULONG count{};
        require(BCryptExportKey(key,nullptr,BCRYPT_ECCPUBLIC_BLOB,blob.data(),ULONG(blob.size()),&count,0)>=0 &&
                count==blob.size(),"Test public key");
        xy=encode(blob.data()+sizeof(BCRYPT_ECCKEY_BLOB));
    }
    ~Signer(){BCryptDestroyKey(key);BCryptCloseAlgorithmProvider(algorithm,0);}
    Signer(const Signer&)=delete;
    Signer& operator=(const Signer&)=delete;
    std::string file(const std::string& target,const std::string& base={},const std::string& patch={}) const {
        auto body="GW2VR-UPDATE-1\n0.9.51.27\n"+std::to_string(target.size())+" "+sha256(target)+"\n";
        if(!base.empty())body+=sha256(base)+" "+std::to_string(patch.size())+" "+sha256(patch)+"\n";
        const auto digest=sha256(body);
        require(digest.size()==64,"Digest");
        std::array<UCHAR,32> bytes{};
        for(size_t i=0;i<bytes.size();++i) {
            const auto* at=digest.data()+2*i;
            unsigned v{};
            require(std::from_chars(at,at+2,v,16).ptr==at+2,"Digest pair");
            bytes[i]=UCHAR(v);
        }
        std::array<UCHAR,64> signature{};
        ULONG count{};
        require(BCryptSignHash(key,nullptr,bytes.data(),ULONG(bytes.size()),signature.data(),
                               ULONG(signature.size()),&count,0)>=0 && count==signature.size(),"Sign fixture");
        return body+encode(signature.data())+"\n";
    }
};
std::string delta(const std::string& base,const std::string& next) {
    DELTA_INPUT a{},b{},empty{};
    a.lpcStart=base.data();a.uSize=base.size();
    b.lpcStart=next.data();b.uSize=next.size();
    DELTA_OUTPUT result{};
    FILETIME stamp{};
    require(CreateDeltaB(DELTA_FILE_TYPE_SET_RAW_ONLY,0,0,a,b,empty,empty,empty,&stamp,0,&result)!=FALSE,
            "Create test patch");
    std::string data(static_cast<const char*>(result.lpStart),result.uSize);
    require(DeltaFree(result.lpStart) && !data.empty() && data.size()<next.size(),"Small patch");
    return data;
}
struct Offline final:delivery::Source {
    struct Reply {unsigned status;std::string bytes;std::wstring location;};
    std::deque<Reply> replies;
    std::vector<std::wstring> requests;
    void send(const std::string& data) {replies.push_back({200,data,{}});}
    void redirect(const std::wstring& url) {replies.push_back({302,{},url});}
    bool get(const std::wstring& host,const std::wstring& path,delivery::Response& response) override {
        requests.push_back(host+path);
        if(replies.empty())return false;
        const auto reply=std::move(replies.front());
        replies.pop_front();
        response.status=reply.status;
        response.location=reply.location;
        // No Content-Length. Also ensure an overflow survives a caller ignoring append's result.
        for(size_t i=0;i<reply.bytes.size();i+=997)
            if(!response.append(std::string_view(reply.bytes).substr(i,997)))break;
        return true;
    }
};
void local(const fs::path& root) {
    const auto game=root/L"Test Game",user=root/L"Private";
    fs::create_directories(game);
    fs::create_directories(user);
    Signer key;
    std::string base(32768,'\0');
    for(size_t i=0;i<base.size();++i)base[i]=char(i%127);
    auto target=base;
    target.replace(125,6,"signed");
    const auto patch=delta(base,target),signedFile=key.file(target,base,patch);
    Manifest offer;
    Offline net;
    int launches{};
    fs::path staged;
    const auto launch=[&](const fs::path& exe,const std::wstring& cmd) {
        ++launches;
        staged=exe;
        if(exe.parent_path().parent_path()!=user || exe.filename()!=L"GW2VR-Setup.exe" || read(exe)!=target ||
           cmd!=L"\""+exe.wstring()+L"\" /quiet /dir \""+game.wstring()+L"\" /waitpid "+
                std::to_wstring(GetCurrentProcessId()))return Result::LaunchFailed;
        const auto write=CreateFileW(exe.c_str(),GENERIC_WRITE|DELETE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                                     nullptr,OPEN_EXISTING,0,nullptr);
        if(write!=INVALID_HANDLE_VALUE) {CloseHandle(write);return Result::LaunchFailed;}
        return Result::Scheduled;
    };
    const auto run=[&]{return delivery::install(net,launch,offer,game,user);};
    require(delivery::check(net,{},installed,offer)==Result::NoAuthority && run()==Result::Invalid &&
            net.requests.empty() && !launches,"No authority must do no work");
    for(const auto* bad:{L"http://github.com/x",L"https://github.com/other/repo",L"//example.invalid/x",
          L"https://github.com@example.invalid/x",L"https://release-assets.githubusercontent.com.evil.invalid/x",
          L"https://release-assets.githubusercontent.com:8443/x",L"https://objects.githubusercontent.com/x\r\n",
          L"/gkoogz/GW2VR/releases/download/v0.9.51.027/GW2VR.update"}) {
        net={};
        net.redirect(bad);
        require(delivery::check(net,{key.xy},installed,offer)==Result::DownloadFailed && net.requests.size()==1,
                "Unsafe redirect");
    }
    net={};
    for(int i=0;i<5;++i)net.redirect(L"https://objects.githubusercontent.com/loop");
    require(delivery::check(net,{key.xy},installed,offer)==Result::DownloadFailed && net.requests.size()==4,
            "Redirect loop");
    net={};
    net.send(std::string(maxManifestBytes+1,'x'));
    require(delivery::check(net,{key.xy},installed,offer)==Result::DownloadFailed,"Manifest cap");
    net.send(signedFile+"X");
    require(delivery::check(net,{key.xy},installed,offer)==Result::Invalid && run()==Result::Invalid,"Invalid signature");
    net.send(signedFile);
    require(delivery::check(net,{key.xy},{0,9,51,27},offer)==Result::Current && run()==Result::Invalid,"Reinstall");
    net={};
    net.redirect(L"https://"+release+L"GW2VR.update");
    net.redirect(L"https://release-assets.githubusercontent.com/asset?test=1%2B2");
    net.send(signedFile);
    require(delivery::check(net,{key.xy},installed,offer)==Result::Available &&
            net.requests==std::vector<std::wstring>{latest,release+L"GW2VR.update",
                L"release-assets.githubusercontent.com/asset?test=1%2B2"},"Latest manifest redirect");
    net={};
    fs::create_directory(game/L"nested");
    require(delivery::install(net,launch,offer,game,game)==Result::StageFailed &&
            delivery::install(net,launch,offer,game,game/L"nested")==Result::StageFailed &&
            delivery::install(net,launch,offer,game,game/L"absent")==Result::StageFailed &&
            net.requests.empty(),"User storage must be outside the game");
    put(game/copy,base);
    net.send(patch);
    const auto hash=sha256(base);
    const auto previous=user/(L"GW2VR-Update-"+std::wstring(hash.begin(),hash.end()))/L"GW2VR-Setup.exe";
    put(previous,base);
    const auto deltaPath=release+L"GW2VR-"+std::wstring(hash.begin(),hash.end())+L".delta";
    require(run()==Result::Scheduled && launches==1 && net.requests==std::vector<std::wstring>{deltaPath} &&
            read(game/copy)==base && !fs::exists(previous),"Use only verified delta and retire old stage");
    net={};
    net.send(std::string(patch.size(),'x'));
    require(run()==Result::Invalid && launches==1,"Bad patch");
    net={};
    net.replies.push_back({404,{},{}});
    net.send(target);
    const auto fullPath=release+L"GW2VR-Setup.exe";
    require(run()==Result::Scheduled && net.requests==std::vector<std::wstring>{deltaPath,fullPath},
            "Missing patch falls back to full");
    fs::remove(game/copy);
    net={};
    net.send(target);
    require(run()==Result::Scheduled && net.requests==std::vector<std::wstring>{fullPath},"Missing base");
    put(game/copy,base+"changed");
    net={};
    net.send(target);
    require(run()==Result::Scheduled && net.requests==std::vector<std::wstring>{fullPath},"Unmatched base");
    const int before=launches;
    net.send(target+"X");
    require(run()==Result::DownloadFailed,"Setup cap");
    net.send(target.substr(1));
    require(run()==Result::Invalid,"Truncation");
    net.send(base);
    require(run()==Result::Invalid,"Full digest");
    put(staged,"keep");
    net.send(target);
    require(run()==Result::StageFailed && read(staged)=="keep","No overwrite of changed stage");
    fs::remove(staged);
    put(root/L"other.bin",target);
    fs::create_hard_link(root/L"other.bin",staged);
    net.send(target);
    require(run()==Result::StageFailed && launches==before,"No linked executable");
    std::error_code ec;
    fs::create_directory_symlink(user,root/L"alias",ec);
    if(!ec) {
        net={};
        require(delivery::install(net,launch,offer,game,root/L"alias")==Result::StageFailed &&
                net.requests.empty(),"No redirected output directory");
    }
}

// The receiving setup sees this process as its actual parent. Only the
// stand-in binary and the small private archive created below are allowed.
void host(const fs::path& self,const fs::path& testSetup) {
    const auto game=self.parent_path(),user=game.parent_path()/L"Private";
    require(self.filename()==L"Gw2-64.exe" && game.filename()==L"Synthetic Game" &&
            testSetup.filename()==L"SetupTestB.exe" && read(game/L"Gw2.dat")=="Delivery fixture",
            "Synthetic host only");
    Signer signer;
    const auto run=[&](const fs::path& path) {
        Offline net;
        const auto target=read(path);
        net.send(signer.file(target));
        net.send(target);
        Manifest offer;
        require(delivery::check(net,{signer.xy},installed,offer)==Result::Available,"Fixture manifest");
        return delivery::install(net,{},offer,game,user);
    };
    // This test program exits successfully when invoked as a staged setup
    // but never signals readiness. A successful CreateProcess is insufficient.
    require(run(self)==Result::Unconfirmed,"Early silent exit incorrectly scheduled");
    require(run(testSetup)==Result::Scheduled,"Expected a ready setup");
    require(!fs::exists(game/L"addons"),"Setup changed files before game exit");
}
void handoff(const fs::path& root,const fs::path& self,const fs::path& testSetup) {
    require(testSetup.filename()==L"SetupTestB.exe","Only the private stand-in may be tested");
    const auto game=root/L"Synthetic Game",exe=game/L"Gw2-64.exe";
    put(game/L"Gw2.dat","Delivery fixture");
    fs::create_directory(root/L"Private");
    fs::copy_file(self,exe);
    auto cmd=L"\""+exe.wstring()+L"\" --synthetic-host \""+testSetup.wstring()+L"\"";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    require(CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,
                           root.c_str(),&startup,&process)!=FALSE,"Start synthetic host");
    CloseHandle(process.hThread);
    DWORD code{};
    const bool ok=WaitForSingleObject(process.hProcess,40000)==WAIT_OBJECT_0 &&
                  GetExitCodeProcess(process.hProcess,&code) && code==0;
    CloseHandle(process.hProcess);
    require(ok,"Synthetic host failed");
    for(int n=0;n<200 && (!fs::exists(game/copy) || fs::exists(game/L"GW2VR-Setup.tmp"));++n)Sleep(50);
    require(!fs::exists(game/L"GW2VR-Setup.tmp") && fs::exists(game/copy) && read(game/copy)==read(testSetup),
            "Setup did not install after host exit");
}
} // namespace

int wmain(int argc,wchar_t** argv) {
    try {
        const auto self=fs::absolute(argv[0]);
        if(argc==6 && self.filename()==L"GW2VR-Setup.exe" && std::wstring_view(argv[1])==L"/quiet")return 0;
        if(argc==3 && std::wstring_view(argv[1])==L"--synthetic-host") {
            host(self,fs::absolute(argv[2]));
            return 0;
        }
        Temp temp;
        if(argc==1)local(temp.root);
        else if(argc==3 && std::wstring_view(argv[1])==L"--handoff")
            handoff(temp.root,self,fs::absolute(argv[2]));
        else return 2;
        std::puts("PASS: offline update delivery.");
        return 0;
    } catch(const std::exception& e) {
        std::fprintf(stderr,"FAILED: %s\n",e.what());
        return 1;
    }
}
