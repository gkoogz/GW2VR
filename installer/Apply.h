#pragma once
#include "Core.h"
#include <filesystem>
#include <windows.h>

// Carries out a plan. Every file is written next to the game folder's files
// first and then renamed, and a journal makes each rename reversible, also
// after a crash or a power cut.
namespace setup {
namespace fs=std::filesystem;
// Every change goes through here, so tests can make any single one fail.
struct Files {
    virtual ~Files()=default;
    virtual DWORD makeDir(const fs::path&);
    virtual DWORD removeDir(const fs::path&);
    virtual DWORD write(const fs::path&,const void* data,uint64_t size);   // new file, flushed
    virtual DWORD move(const fs::path& from,const fs::path& to);           // never replaces
    virtual DWORD remove(const fs::path&);
};
struct Watch {
    std::function<bool()> running;                  // is the game open?
    std::function<bool()> cancelled;
    std::function<void(int percent)> progress;
    std::function<void(const std::wstring&)> log;
};
struct Result {
    int code{};                                     // an Exit value
    DWORD error{};
    bool blockedFile{};                             // our new file vanished or changed
    std::wstring path;                              // where it went wrong
    std::vector<std::wstring> stuck;                // not restored
};
// Undoes whatever an interrupted run left behind. Safe to repeat.
Result recover(const fs::path& root,Files&,const Watch&);
Result apply(const fs::path& root,const Plan&,Files&,const Watch&);
}
