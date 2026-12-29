// Offline, synthetic files only. No installer is launched.
#include "distribution/Manifest.h"
#include <windows.h>
#include <bcrypt.h>
#include <msdelta.h>
#include <array>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <string_view>

namespace {
using namespace vr::dist;
namespace fs=std::filesystem;
constexpr vr::pro::Version installed{0,9,51,25};
constexpr auto available=ManifestResult::Available;
constexpr auto invalid=ManifestResult::Invalid;
void require(bool value,const char* why) {
    if(!value) {std::fprintf(stderr,"FAILED: %s\n",why);std::exit(1);}
}
std::string encode(const UCHAR* data,size_t size) {
    constexpr char symbols[]="0123456789abcdef";
    std::string hexBytes;
    for(size_t i=0;i<size;++i) {
        hexBytes+=symbols[data[i]>>4];
        hexBytes+=symbols[data[i]&15];
    }
    return hexBytes;
}
// A fresh in-memory signing key lets malformed but correctly signed inputs
// reach the parser. No private key or reusable fixture credential is saved.
struct Signer {
    BCRYPT_ALG_HANDLE provider{};
    BCRYPT_KEY_HANDLE key{};
    std::string xy;
    Signer() {
        require(BCryptOpenAlgorithmProvider(&provider,BCRYPT_ECDSA_P256_ALGORITHM,nullptr,0)>=0 &&
                BCryptGenerateKeyPair(provider,&key,256,0)>=0 && BCryptFinalizeKeyPair(key,0)>=0,"Test key");
        std::array<UCHAR,sizeof(BCRYPT_ECCKEY_BLOB)+64> blob{};
        ULONG bytes{};
        require(BCryptExportKey(key,nullptr,BCRYPT_ECCPUBLIC_BLOB,blob.data(),ULONG(blob.size()),&bytes,0)>=0 &&
                bytes==blob.size(),"Export public key");
        xy=encode(blob.data()+sizeof(BCRYPT_ECCKEY_BLOB),64);
    }
    Signer(const Signer&)=delete;
    Signer& operator=(const Signer&)=delete;
    ~Signer(){BCryptDestroyKey(key);BCryptCloseAlgorithmProvider(provider,0);}
    std::string sign(const std::string& body) const {
        const auto hash=sha256(body);
        require(hash.size()==64,"Hash fixture");
        std::array<UCHAR,32> digest{};
        for(size_t i=0;i<digest.size();++i) {
            const auto* at=hash.data()+2*i;
            unsigned value{};
            require(std::from_chars(at,at+2,value,16).ptr==at+2,"Digest conversion");
            digest[i]=UCHAR(value);
        }
        std::array<UCHAR,64> signature{};
        ULONG bytes{};
        require(BCryptSignHash(key,nullptr,digest.data(),ULONG(digest.size()),signature.data(),
                               ULONG(signature.size()),&bytes,0)>=0 && bytes==signature.size(),"Sign fixture");
        return body+encode(signature.data(),signature.size())+"\n";
    }
};

std::string makePatch(const std::string& base,const std::string& next) {
    DELTA_INPUT a{},b{},empty{};
    a.lpcStart=base.data();a.uSize=base.size();
    b.lpcStart=next.data();b.uSize=next.size();
    DELTA_OUTPUT patch{};
    FILETIME time{};
    require(CreateDeltaB(DELTA_FILE_TYPE_SET_RAW_ONLY,DELTA_FLAG_NONE,DELTA_FLAG_NONE,a,b,
                         empty,empty,empty,&time,0,&patch)!=FALSE,"Create RAW patch");
    std::string data(static_cast<const char*>(patch.lpStart),patch.uSize);
    require(DeltaFree(patch.lpStart)!=FALSE && !data.empty() && data.size()<next.size(),"Free RAW patch");
    return data;
}
std::string artifact(const std::string& data) {
    return std::to_string(data.size())+" "+sha256(data)+"\n";
}
void checkDelivery(Authority issuer,const std::string& file,const std::string& base,
                   const std::string& delta,const std::string& target) {
    Manifest m;
    require(readManifest(issuer,file,installed,m)==available && m.version().build==26 &&
            m.length()==target.size() && m.digest()==sha256(target),"Signed manifest");
    require(m.full(target) && !m.full(target+"x") && !m.full(std::string(target.size(),'x')),
            "Full setup verification");
    require(!m.select("") && !m.select(target) && !m.select(base+"x"),"Unknown base selected");
    const auto* patch=m.select(base);
    require(patch && patch->filename()=="GW2VR-"+sha256(base)+".delta" && patch->length==delta.size() &&
            patch->sha256==sha256(delta),"Wrong patch");
    std::string setup="old";
    require(m.apply(base,delta,setup) && setup==target,"Patch did not reproduce target");
    auto changed=delta;
    changed.back()^=1;
    require(!m.apply(base,changed,setup) && setup.empty(),"Changed patch accepted");
    require(!m.apply(base,delta+"x",setup) && !m.apply(base+"x",delta,setup),"Wrong input size or base");
    setup=base;
    require(m.apply(setup,delta,setup) && setup==target,"Rebuilding in the original string failed");
    auto forged=file;
    forged[forged.size()-2]=forged[forged.size()-2]=='0'?'1':'0';
    require(readManifest(issuer,forged,installed,m)==invalid && !m.length() && !m.full(target) &&
            !m.apply(base,delta,setup) && setup.empty(),"Stale authority after a bad signature");
}

void local() {
    const Signer signer;
    const Authority issuer{signer.xy};
    std::string base(32768,'\0');
    for(size_t i=0;i<base.size();++i)base[i]=char(i%123);
    auto target=base;
    target.replace(920,3,"new");
    const auto delta=makePatch(base,target);
    const std::string tag="GW2VR-UPDATE-1\n",header=tag+"0.9.51.26\n";
    const auto full=header+artifact(target);
    const auto row=sha256(base)+" "+artifact(delta);
    const auto file=signer.sign(full+row);
    checkDelivery(issuer,file,base,delta,target);
    Manifest m;
    require(readManifest(issuer,signer.sign(full),installed,m)==available && !m.select(base) && m.full(target),
            "No full-only recovery");
    require(readManifest(issuer,file,{0,9,51,26},m)==ManifestResult::Current && !m.length(),"Reinstall");
    require(readManifest(issuer,file,{0,10,0,0},m)==ManifestResult::Current && !m.length(),"Downgrade");
    require(readManifest(issuer,file,{},m)==invalid,"Unknown current version");
    require(readManifest({},file,installed,m)==ManifestResult::NoAuthority,"Missing authority");
    require(readManifest(issuer,file.substr(0,file.size()-1),installed,m)==invalid &&
            readManifest(issuer,file+"\n",installed,m)==invalid &&
            readManifest(issuer,std::string(maxManifestBytes+1,'x'),installed,m)==invalid,"Envelope");
    const auto reject=[&](const std::string& body) {
        require(readManifest(issuer,signer.sign(body),installed,m)==invalid && !m.length(),"Signed bad syntax");
    };
    for(const char* v:{"0.9.51.026","0.9.51.+26","0.9.51.26.1","0.9.51","0.9.51.65536",
                       "0.9.51.26\r"," 0.9.51.26","0.9.51.26 "})reject(tag+v+"\n"+artifact(target));
    for(const char* size:{"0","00012","-1","67108865","18446744073709551616","+99","99 "})
        reject(header+size+" "+sha256(target)+"\n");
    reject(header+"1 "+std::string(64,'A')+"\n");
    reject(full+"\n");
    reject(full+row+row);
    reject(full+sha256(target)+" "+artifact(delta));
    reject(full+sha256(base)+" "+artifact(target));
    reject(full+sha256(base)+" 0 "+sha256(delta)+"\n");
    reject(full+sha256(base)+" 2 "+std::string(64,'x')+"\n");
    std::string eight=full;
    for(unsigned i=0;i<8;++i)eight+=sha256(std::to_string(i))+" "+artifact(delta);
    require(readManifest(issuer,signer.sign(eight),installed,m)==available,"Eight bases");
    reject(eight+row);
    std::string setup="old";
    auto different=target;
    different[0]^=1;
    require(readManifest(issuer,signer.sign(header+artifact(different)+row),installed,m)==available &&
            !m.apply(base,delta,setup) && setup.empty(),"Signed target digest was ignored");
    require(readManifest(issuer,signer.sign(header+artifact(target+"x")+row),installed,m)==available &&
            !m.apply(base,delta,setup) && setup.empty(),"Used a delta with the wrong target size");
}

std::string readFile(const fs::path& path,size_t maxSize) {
    std::ifstream stream(path,std::ios::binary|std::ios::ate);
    const std::streamoff n=stream.tellg();
    require(stream && n>0 && static_cast<size_t>(n)<=maxSize,"Missing or oversized fixture");
    std::string bytes(static_cast<size_t>(n),'\0');
    stream.seekg(0);
    require(bool(stream.read(bytes.data(),n)),"Fixture read");
    return bytes;
}
void interop(const fs::path& root) {
    const auto updateKey=readFile(root/L"update.pub",128),licenseKey=readFile(root/L"license.pub",128);
    const auto ticket=readFile(root/L"Pro.gw2vrlicense",licenseBytes);
    const auto base=readFile(root/L"base.bin",maxSetupBytes);
    const auto release=root/L"release";
    const auto manifest=readFile(release/L"GW2VR.update",maxManifestBytes);
    const auto target=readFile(release/L"GW2VR-Setup.exe",maxSetupBytes);
    const auto patch=readFile(release/("GW2VR-"+sha256(base)+".delta"),maxSetupBytes);
    require(license({licenseKey},ticket)==LicenseResult::Verified &&
            license({updateKey},ticket)==LicenseResult::Invalid,"Python license and independent pins");
    Manifest m;
    require(readManifest({licenseKey},manifest,installed,m)==invalid,"License key signed an update");
    checkDelivery({updateKey},manifest,base,patch,target);
}
} // namespace

int wmain(int argc,wchar_t** argv) {
    if(argc==1)local();
    else if(argc==3 && std::wstring_view(argv[1])==L"--interop")interop(argv[2]);
    else return 2;
    std::puts("PASS: signed updates, complete installers and verified RAW patches.");
    return 0;
}
