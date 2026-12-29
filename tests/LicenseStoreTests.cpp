// Local synthetic files and ephemeral keys. Never show the picker or contact a service.
#include "distribution/LicenseStore.h"
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <charconv>
#include <cstdio>
#include <fstream>

namespace {
namespace fs=std::filesystem;
using namespace vr::dist;
using Status=StoreResult;
void require(bool ok,const char* check) {if(!ok)throw check;}
struct Temp {
    fs::path root=fs::temp_directory_path()/(L"GW2VR-LicenseTest-"+std::to_wstring(GetCurrentProcessId())+
                                             L"-"+std::to_wstring(GetTickCount64()));
    Temp() {require(fs::create_directory(root),"Private fixture directory");}
    ~Temp() {
        std::error_code ec;
        fs::remove_all(root,ec);
    }
};
void put(const fs::path& path,const std::string& bytes) {
    std::ofstream file(path,std::ios::binary);
    require(bool(file.write(bytes.data(),std::streamsize(bytes.size()))),"Fixture write");
}
std::string read(const fs::path& path) {
    const auto n=fs::file_size(path);
    require(n<=4096,"Unexpected fixture size");
    std::string bytes(size_t(n),'\0');
    std::ifstream file(path,std::ios::binary);
    require(bool(file.read(bytes.data(),std::streamsize(n))),"Fixture read");
    return bytes;
}
std::string encode(const UCHAR* data,size_t n) {
    constexpr char chars[]="0123456789abcdef";
    std::string out;
    for(size_t i=0;i<n;++i) {
        out+=chars[data[i]>>4];
        out+=chars[data[i]&15];
    }
    return out;
}
struct Issuer {
    BCRYPT_ALG_HANDLE algorithm{};
    BCRYPT_KEY_HANDLE key{};
    std::string xy;
    Issuer() {
        require(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_ECDSA_P256_ALGORITHM,nullptr,0)>=0 &&
                BCryptGenerateKeyPair(algorithm,&key,256,0)>=0 && BCryptFinalizeKeyPair(key,0)>=0,"Test key");
        std::array<UCHAR,sizeof(BCRYPT_ECCKEY_BLOB)+64> blob{};
        ULONG count{};
        require(BCryptExportKey(key,nullptr,BCRYPT_ECCPUBLIC_BLOB,blob.data(),ULONG(blob.size()),&count,0)>=0 &&
                count==blob.size(),"Test public key");
        xy=encode(blob.data()+sizeof(BCRYPT_ECCKEY_BLOB),64);
    }
    Issuer(const Issuer&)=delete;
    Issuer& operator=(const Issuer&)=delete;
    ~Issuer(){BCryptDestroyKey(key);BCryptCloseAlgorithmProvider(algorithm,0);}
    std::string issue() const {
        std::array<UCHAR,16> id{};
        require(BCryptGenRandom(nullptr,id.data(),ULONG(id.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)>=0,"Test ID");
        const auto body="GW2VR-PRO-1\n"+encode(id.data(),id.size())+"\n";
        const auto hexHash=sha256(body);
        require(hexHash.size()==64,"Hash");
        std::array<UCHAR,32> hash{};
        for(size_t i=0;i<hash.size();++i) {
            const auto* at=hexHash.data()+2*i;
            unsigned value{};
            require(std::from_chars(at,at+2,value,16).ptr==at+2,"Digest pair");
            hash[i]=UCHAR(value);
        }
        std::array<UCHAR,64> signature{};
        ULONG count{};
        require(BCryptSignHash(key,nullptr,hash.data(),ULONG(hash.size()),signature.data(),
                               ULONG(signature.size()),&count,0)>=0 && count==signature.size(),"Fixture signature");
        return body+encode(signature.data(),signature.size())+"\n";
    }
};
void tests(const fs::path& root) {
    const auto user=root/L"Private",file=user/L"Pro.gw2vrlicense",input=root/L"Test key.GW2VRLICENSE";
    fs::create_directory(user);
    const Issuer signer,other;
    const Authority key{signer.xy};
    const auto first=signer.issue(),second=signer.issue();
    const auto activate=[&]{return activateLicense(key,user,input);};
    const auto intact=[&](const std::string& expected) {
        require(read(file)==expected && loadLicense(key,user)==Status::Verified,"Preserve verified license");
        for(const auto& item:fs::directory_iterator(user))require(item.path()==file,"Left a temporary file");
    };
    std::atomic_bool stop{true};
    require(pickLicense(key,user,stop)==Status::Cancelled,"Shutdown before showing");
    stop=false;
    require(pickLicense({},user,stop)==Status::NoAuthority,"No picker without authority");
    require(loadLicense({},user)==Status::NoAuthority && activateLicense({},user,input)==Status::NoAuthority,
            "Disabled authority");
    require(loadLicense(key,user)==Status::Missing && activate()==Status::ReadError && fs::is_empty(user),
            "Missing and unreadable input");
    put(input,first);
    require(activate()==Status::Verified && activate()==Status::Verified && read(input)==first,"Activate twice");
    intact(first);
    require(loadLicense({other.xy},user)==Status::Invalid,"Incorrect verification key");
    const auto unsignedFile=second.substr(0,licenseBytes-129);
    put(input,unsignedFile);
    require(activate()==Status::Unsigned,"Unsigned body");
    auto tampered=second;
    tampered[15]=tampered[15]=='5'?'4':'5';
    for(const auto& bad:{std::string{},second.substr(0,licenseBytes-1),tampered,second+"\n",
                         second.substr(0,12)+"\r\n"+second.substr(12),other.issue(),std::string(4096,'x')}) {
        put(input,bad);
        require(activate()==Status::Invalid,"Reject invalid attachment");
        intact(first);
    }
    put(input,second);
    require(activateLicense(key,user,root/L"Private"/L".."/input.filename())==Status::ReadError &&
            activateLicense(key,user,input.filename())==Status::ReadError &&
            activateLicense(key,user,root/L"key.txt")==Status::Invalid &&
            activateLicense(key,user,root/L"key.txt:stream.gw2vrlicense")==Status::Invalid,
            "Reject traversal, relative paths, wrong extension and alternate streams");
    require(activateLicense(key,user/L".."/L"Private",input)==Status::SaveError,"No redirected output");
    intact(first);
    // The destination allows a read, but the final replacement must fail.
    const auto held=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    require(held!=INVALID_HANDLE_VALUE,"Lock fixture");
    const auto blocked=activate();
    CloseHandle(held);
    require(blocked==Status::SaveError,"Failed commit was reported as successful");
    intact(first);
    require(activate()==Status::Verified,"Atomic replacement");
    intact(second);
    put(input,first);
    const auto alias=root/L"alias.gw2vrlicense";
    fs::create_hard_link(file,alias);
    require(loadLicense(key,user)==Status::ReadError && activate()==Status::SaveError &&
            activateLicense(key,user,alias)==Status::ReadError && read(alias)==second,"Hard link");
    fs::remove(alias);
    std::error_code ec;
    fs::create_symlink(input,alias,ec);
    if(!ec) {
        require(activateLicense(key,user,alias)==Status::ReadError,"Redirected input");
        fs::remove(alias);
    }
    const auto link=root/L"redirect";
    fs::create_directory_symlink(user,link,ec);
    if(!ec) {
        require(loadLicense(key,link)==Status::ReadError && activateLicense(key,link,input)==Status::SaveError,
                "Redirected store");
        fs::remove(link);
    }
    intact(second);
    put(file,unsignedFile);
    require(loadLicense(key,user)==Status::Unsigned,"Unsigned stored file");
    put(file,tampered);
    require(loadLicense(key,user)==Status::Invalid && activate()==Status::Verified,"Replace invalid stored file");
    intact(first);
    using State=vr::pro::Activation;
    require(activationStatus(Status::Missing)==State::Idle && activationStatus(Status::Cancelled)==State::Idle &&
            activationStatus(Status::Verified)==State::Idle && activationStatus(Status::Unsigned)==State::Unsigned &&
            activationStatus(Status::Invalid)==State::Invalid && activationStatus(Status::ReadError)==State::ReadError &&
            activationStatus(Status::SaveError)==State::Unavailable && activationStatus(Status::NoAuthority)==State::Unavailable &&
            activationStatus(Status::PickerError)==State::Unavailable,"Menu status");
}
}
int main() {
    try {
        Temp temp;
        tests(temp.root);
        std::puts("PASS: offline signed license activation and storage.");
        return 0;
    } catch(const char* reason) {std::fprintf(stderr,"FAILED: %s\n",reason);}
      catch(...) {std::fputs("FAILED: private fixture operation.\n",stderr);}
    return 1;
}
