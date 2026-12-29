#include "Manifest.h"
#include <windows.h>
#include <msdelta.h>
#include <charconv>
#include <utility>

namespace vr::dist {
namespace {
bool take(std::string_view& rest,char separator,std::string_view& part) noexcept {
    const auto end=rest.find(separator);
    if(!end || end==std::string_view::npos)return false;
    part=rest.substr(0,end);
    rest.remove_prefix(end+1);
    return true;
}
template<class T> bool number(std::string_view text,T& result) noexcept {
    if(text.empty() || (text.size()>1 && text.front()=='0'))return false;
    const auto end=text.data()+text.size();
    const auto parsed=std::from_chars(text.data(),end,result);
    return parsed.ec==std::errc{} && parsed.ptr==end;
}
bool version(std::string_view text,pro::Version& out) noexcept {
    std::string_view field;
    return take(text,'.',field) && number(field,out.major) &&
           take(text,'.',field) && number(field,out.minor) &&
           take(text,'.',field) && number(field,out.patch) &&
           number(text,out.build) && out.valid();
}
bool artifact(std::string_view line,size_t& length,std::string& digest) {
    std::string_view size;
    if(!take(line,' ',size) || !number(size,length) || !length || length>maxSetupBytes || !hex(line,64))
        return false;
    digest.assign(line);
    return true;
}
DELTA_INPUT input(std::string_view bytes) noexcept {
    DELTA_INPUT value{};
    value.lpcStart=bytes.data();
    value.uSize=bytes.size();
    value.Editable=FALSE;
    return value;
}
}

ManifestResult readManifest(Authority issuer,std::string_view file,pro::Version installed,Manifest& out) noexcept {
    constexpr std::string_view tag="GW2VR-UPDATE-1\n";
    constexpr size_t signatureLine=128+1;
    constexpr auto bad=ManifestResult::Invalid;
    out={};
    if(!installed.valid() || file.size()>maxManifestBytes || file.size()<=tag.size()+signatureLine ||
       file.substr(0,tag.size())!=tag || file.back()!='\n')return bad;
    const auto body=file.substr(0,file.size()-signatureLine);
    const auto signature=file.substr(body.size(),128);
    if(body.back()!='\n' || !hex(signature,128))return bad;
    if(!issuer.valid())return ManifestResult::NoAuthority;
    if(!issuer.verify(body,signature))return bad;
    try {
        Manifest parsed;
        std::string_view rest=body.substr(tag.size()),line,base;
        if(!take(rest,'\n',line) || !version(line,parsed.version_) ||
           !take(rest,'\n',line) || !artifact(line,parsed.length_,parsed.digest_))return bad;
        while(!rest.empty()) {
            if(parsed.count_>=parsed.patches_.size() || !take(rest,'\n',line) ||
               !take(line,' ',base) || !hex(base,64) || base==parsed.digest_)return bad;
            for(size_t i=0;i<parsed.count_;++i)if(parsed.patches_[i].baseSha256==base)return bad;
            auto& patch=parsed.patches_[parsed.count_++];
            if(!artifact(line,patch.length,patch.sha256) || patch.length>=parsed.length_)return bad;
            patch.baseSha256.assign(base);
        }
        if(!parsed.version_.newerThan(installed))return ManifestResult::Current;
        out=std::move(parsed);
        return ManifestResult::Available;
    } catch(...) {return bad;}
}

const Patch* Manifest::select(std::string_view baseBytes) const noexcept {
    if(!count_ || digest_.size()!=64 || baseBytes.empty() || baseBytes.size()>maxSetupBytes)return nullptr;
    try {
        const auto hash=sha256(baseBytes);
        if(hash.size()==64)
            for(size_t i=0;i<count_;++i)if(patches_[i].baseSha256==hash)return &patches_[i];
    } catch(...) {}
    return nullptr;
}

bool Manifest::full(std::string_view setupBytes) const noexcept {
    if(!length_ || length_>maxSetupBytes || length_!=setupBytes.size() || digest_.size()!=64)return false;
    try {return sha256(setupBytes)==digest_;}
    catch(...) {return false;}
}

bool Manifest::apply(std::string_view baseBytes,std::string_view patchBytes,std::string& setupOut) const noexcept {
    const auto reconstruct=[&] {
        if(!length_ || length_>maxSetupBytes || patchBytes.empty() || patchBytes.size()>=length_)return false;
        const auto* patch=select(baseBytes);
        if(!patch || patchBytes.size()!=patch->length || patch->sha256.size()!=64 ||
           sha256(patchBytes)!=patch->sha256)return false;
        // No delta parser sees network bytes until both the base and patch
        // match the signed document. Only RAW with the builder's flags is supported.
        const auto delta=input(patchBytes);
        DELTA_HEADER_INFO header{};
        if(!GetDeltaInfoB(delta,&header) || header.FileTypeSet!=DELTA_FILE_TYPE_SET_RAW_ONLY ||
           header.FileType!=DELTA_FILE_TYPE_RAW || header.Flags!=DELTA_FLAG_NONE ||
           header.TargetSize!=length_ || header.TargetHashAlgId || header.TargetHash.HashSize)return false;
        std::string candidate(length_,'\0');
        if(!ApplyDeltaProvidedB(DELTA_FLAG_NONE,input(baseBytes),delta,candidate.data(),candidate.size()) ||
           !full(candidate))return false;
        setupOut.swap(candidate);
        return true;
    };
    try {if(reconstruct())return true;} catch(...) {}
    setupOut.clear();
    return false;
}
} // namespace vr::dist
