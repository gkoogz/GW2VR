#pragma once
#include <windows.h>
#include <cstdio>
#include <filesystem>
#include <fcntl.h>
#include <io.h>
#include <memory>
#include <string>

namespace rig {
// The text index is the commit point. No consumer should ever be given an
// index to incomplete pixels, even if another recorder claims the same name.
template<class Write>
bool saveTake(const std::filesystem::path& root,const std::string& name,Write write) {
    const auto data=root/(name+".bin"),part=root/(name+".part"),index=root/(name+".txt");
    std::error_code ec;
    std::filesystem::create_directories(root,ec);
    if(ec || std::filesystem::exists(index,ec) || ec || std::filesystem::exists(part,ec) || ec) return false;
    using File=std::unique_ptr<FILE,decltype(&std::fclose)>;
    auto create=[](const std::filesystem::path& file)->FILE* {
        const HANDLE h=CreateFileW(file.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_FLAG_WRITE_THROUGH,nullptr);
        if(h==INVALID_HANDLE_VALUE) return nullptr;
        const int fd=_open_osfhandle(reinterpret_cast<intptr_t>(h),_O_BINARY);
        if(fd<0) {CloseHandle(h);return nullptr;}
        auto* f=_fdopen(fd,"wb");
        if(!f) _close(fd);
        return f;
    };
    File pixels(create(data),std::fclose);
    if(!pixels) return false;
    File text(create(part),std::fclose);
    if(!text) return false;
    std::setvbuf(text.get(),nullptr,_IOFBF,1<<18);
    bool good=write(pixels.get(),text.get()) && !std::ferror(pixels.get()) && !std::ferror(text.get());
    if(std::fclose(pixels.release())) good=false;
    if(std::fclose(text.release())) good=false;
    // Do not replace an index that appeared while the large write ran.
    // Incomplete data retain their unique name for local recovery.
    return good && MoveFileW(part.c_str(),index.c_str());
}
}
