#include "Trust.h"
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <cstdint>
#include <climits>

namespace vr::dist {
namespace {
unsigned digit(char c) noexcept {
    if(c>='0' && c<='9')return c-'0';
    return c>='a' && c<='f'?10+c-'a':16;
}
template<size_t N> bool unpack(std::string_view s,std::array<UCHAR,N>& out) noexcept {
    if(!hex(s,2*N))return false;
    for(size_t i=0;i<N;++i)out[i]=UCHAR(digit(s[2*i])*16+digit(s[2*i+1]));
    return true;
}
struct Provider {
    BCRYPT_ALG_HANDLE h{};
    explicit Provider(LPCWSTR algorithm) noexcept {
        if(BCryptOpenAlgorithmProvider(&h,algorithm,nullptr,0)<0)h=nullptr;
    }
    Provider(const Provider&)=delete;
    Provider& operator=(const Provider&)=delete;
    ~Provider(){if(h)BCryptCloseAlgorithmProvider(h,0);}
};
struct Key {
    Provider algorithm{BCRYPT_ECDSA_P256_ALGORITHM};
    BCRYPT_KEY_HANDLE h{};
    explicit Key(std::string_view xy) noexcept {
        struct Blob {
            BCRYPT_ECCKEY_BLOB header{BCRYPT_ECDSA_PUBLIC_P256_MAGIC,32};
            std::array<UCHAR,64> xy{};
        } value;
        static_assert(sizeof(Blob)==sizeof(BCRYPT_ECCKEY_BLOB)+64);
        if(!algorithm.h || !unpack(xy,value.xy))return;
        if(BCryptImportKeyPair(algorithm.h,nullptr,BCRYPT_ECCPUBLIC_BLOB,&h,
              reinterpret_cast<PUCHAR>(&value),ULONG(sizeof(value)),0)<0)h=nullptr;
    }
    ~Key(){if(h)BCryptDestroyKey(h);}
};
bool hashBytes(std::string_view s,std::array<UCHAR,32>& hash) noexcept {
    if(s.size()>ULONG_MAX)return false;
    Provider p(BCRYPT_SHA256_ALGORITHM);
    if(!p.h)return false;
    BCRYPT_HASH_HANDLE h{};
    if(BCryptCreateHash(p.h,&h,nullptr,0,nullptr,0,0)<0)return false;
    const bool ok=(s.empty() || BCryptHashData(h,reinterpret_cast<PUCHAR>(const_cast<char*>(s.data())),ULONG(s.size()),0)>=0)
                  && BCryptFinishHash(h,hash.data(),ULONG(hash.size()),0)>=0;
    BCryptDestroyHash(h);
    return ok;
}
}
bool hex(std::string_view s,size_t length) noexcept {
    if(s.size()!=length)return false;
    for(char c:s)if(digit(c)==16)return false;
    return true;
}
std::string sha256(std::string_view bytes) {
    std::array<UCHAR,32> hash{};
    if(!hashBytes(bytes,hash))return {};
    constexpr char alphabet[]="0123456789abcdef";
    std::string out;
    out.reserve(64);
    for(auto n:hash){out+=alphabet[n>>4];out+=alphabet[n&15];}
    return out;
}
bool Authority::valid() const noexcept {
    return hex(xy,128) && Key(xy).h;
}
bool Authority::verify(std::string_view body,std::string_view signature) const noexcept {
    std::array<UCHAR,64> sig{};
    std::array<UCHAR,32> hash{};
    if(body.empty() || !unpack(signature,sig) || !hashBytes(body,hash))return false;
    Key key(xy);
    return key.h && BCryptVerifySignature(key.h,nullptr,hash.data(),ULONG(hash.size()),sig.data(),
                                         ULONG(sig.size()),0)>=0;
}
LicenseResult license(Authority issuer,std::string_view file) noexcept {
    constexpr std::string_view tag="GW2VR-PRO-1\n";
    constexpr size_t signedBytes=tag.size()+32+1;
    static_assert(signedBytes+128+1==licenseBytes);
    if(file.size()!=licenseBytes || file.substr(0,tag.size())!=tag ||
       file[signedBytes-1]!='\n' || file.back()!='\n' || !hex(file.substr(tag.size(),32),32) ||
       !hex(file.substr(signedBytes,128),128))return LicenseResult::WrongFormat;
    if(!issuer.valid())return LicenseResult::NoAuthority;
    return issuer.verify(file.substr(0,signedBytes),file.substr(signedBytes,128))
        ?LicenseResult::Verified:LicenseResult::Invalid;
}
} // namespace vr::dist
