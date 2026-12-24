#pragma once
#include "Core.h"
#include "Find.h"
#include <filesystem>
#include <windows.h>

// Looks at the disk, the registry and running programs. Changes nothing.
namespace setup {
namespace fs=std::filesystem;
std::string sha256(const void* data,size_t size);
// empty when the file cannot be read
std::string hashFile(const fs::path&);
std::optional<std::string> readText(const fs::path&,size_t limit=1<<20);

struct Image {
    bool valid{};                        // 64-bit Windows program or DLL
    unsigned linker{};                   // 1452 for tools 14.52
    std::vector<std::string> exports,imports;
};
// Reads names from the headers. Never loads the file.
Image readImage(std::string_view bytes);
FileFacts inspect(const fs::path&);

Snapshot look(const fs::path& root,const std::vector<Payload>&);
bool isGame(const fs::path& root);
bool sameFile(const fs::path& a,const fs::path& b);
bool gameRunning(const fs::path& root);
DWORD writeError(const fs::path& root);  // 0 when setup may change the folder
bool elevated();
std::vector<fs::path> findGames(const std::wstring& uninstallKey);
VrRuntime readVrRuntime();
// Good Render needs Microsoft's shared C++ runtime. Empty when it is fine.
std::wstring runtimeNotice(unsigned linker);
inline constexpr wchar_t runtimeLink[]=L"https://aka.ms/vc14/vc_redist.x64.exe";

struct Registration {
    HKEY hive{HKEY_CURRENT_USER};
    std::wstring base;                   // the Uninstall key, or a test key
};
inline constexpr wchar_t uninstallKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
std::wstring folderId(const fs::path& root);   // stable per game folder
LSTATUS registerApp(const Registration&,const fs::path& root,const std::wstring& version,uint64_t bytes);
void unregisterApp(const Registration&,const fs::path& root);
}
