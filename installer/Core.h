#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Everything setup decides, without touching the disk. Paths are relative to
// the game folder and use backslashes. Names compare like Windows file names.
namespace setup {
std::string utf8(std::wstring_view);
std::wstring wide(std::string_view);   // empty when the text is not UTF-8
std::wstring lower(std::wstring_view);
inline bool same(std::wstring_view a,std::wstring_view b) { return lower(a)==lower(b); }
struct NameLess { bool operator()(const std::wstring& a,const std::wstring& b) const { return lower(a)<lower(b); } };

inline constexpr wchar_t addons[]=L"addons";
inline constexpr wchar_t home[]=L"addons\\GW2VR";
inline constexpr wchar_t runtimeDir[]=L"addons\\GW2VR\\runtime";
inline constexpr wchar_t setupDir[]=L"addons\\GW2VR\\setup";
inline constexpr wchar_t manifestPath[]=L"addons\\GW2VR\\setup\\install.txt";
inline constexpr wchar_t setupCopy[]=L"addons\\GW2VR\\setup\\GW2VR-Setup.exe";
inline constexpr wchar_t corePath[]=L"addons\\GW2VR\\GW2VR.dll";
inline constexpr wchar_t settingsPath[]=L"addons\\GW2VR\\settings.ini";
inline constexpr wchar_t work[]=L"GW2VR-Setup.tmp";
// The proxy works under each of these names. New installs use the first two.
inline constexpr const wchar_t* slots[]={L"dxgi.dll",L"d3d11.dll",L"d3d11_chainload.dll"};
std::wstring nextOf(std::wstring_view slot);   // dxgi.dll -> dxgi_gw2vr_next.dll

// Accepts only a plain relative path. The manifest and journal are untrusted.
std::optional<std::wstring> relative(std::string_view text);
bool ownPath(std::wstring_view path);          // a loader slot or a file in our folder

enum class Kind { Missing,Ours,OldNexus,Nexus,ArcDps,ReShade,Microsoft,Other,Unreadable };
struct FileFacts {
    bool exists{},pe64{};
    uint64_t size{};
    std::string sha;
    std::wstring product,description,company,version;
    std::vector<std::string> exports;
    bool oldMarker{};
};
Kind identify(const FileFacts&);
std::wstring describe(const FileFacts&,std::wstring_view path);
int compareVersions(std::wstring_view a,std::wstring_view b);

struct Manifest {
    struct File { std::string sha; uint64_t size{}; std::wstring path; };
    // A file of someone else (or an older copy) that setup renamed.
    enum class Why { OldAddon,Chain,Aside };
    struct Moved { std::string sha; std::wstring from,to; Why why{}; };
    std::wstring version,slot;
    bool machine{};
    std::vector<File> files;
    std::vector<Moved> moved;
    std::vector<std::wstring> dirs;
    std::string text() const;
    static std::optional<Manifest> read(std::string_view);
};

struct Snapshot {
    std::map<std::wstring,FileFacts,NameLess> files;
    std::vector<std::wstring> dirs;      // existing ones of ours, plus addons
    std::string manifestText;
    bool link{},otherDrive{};            // our folders are redirected
    const FileFacts* find(std::wstring_view path) const;
    bool hasDir(std::wstring_view path) const;
};

struct Payload {
    std::wstring path;                   // empty: the loader, placed in a slot
    std::string sha;
    const void* data{};
    uint64_t size{};
};
enum class Mode { Install,Repair,Uninstall };
struct Choices { bool chain{},downgrade{},deleteSettings{},keepOldDisabled{},elevated{}; };

struct Op {
    enum class Type { MakeDir,Put,Move,Drop,RemoveDir } type{};
    std::wstring path,to;                // Move: path -> to
    std::string sha;                     // expected before Move and Drop, wanted after Put
    const void* data{};
    uint64_t size{};
    std::string text;                    // used when data is null
};
enum class Block { Newer,NeedsChain,ChainBusy,Link,OtherDrive };
struct Plan {
    std::vector<Op> ops;
    std::optional<Block> block;
    std::wstring blockName;
    std::wstring slot;
    std::wstring version;                // installed now, may be empty
    std::vector<std::wstring> others;    // other add-ons that stay as they are
    std::vector<std::wstring> disabled;  // old copies that get switched off
    std::vector<std::wstring> restored;
    std::vector<std::wstring> left;      // files uninstall must not touch
    bool chained{},installed{},machine{};
};
// What an unreadable or missing manifest most likely said.
Manifest rebuild(const Snapshot&,const std::vector<Payload>&);
// Only these files are read and hashed. Captures in our folder can be huge.
bool matters(std::wstring_view path,const Manifest&,const std::vector<Payload>&);
Plan makePlan(const Snapshot&,const std::vector<Payload>&,const std::wstring& version,Mode,const Choices&);

struct Options {
    Mode mode{Mode::Install};
    bool modeGiven{},quiet{},registerApp{true},licences{},verify{},go{};
    int after{};                         // internal handoff to the temporary uninstaller
    uint32_t waitPid{};                  // only an update launched directly by this game
    Choices choices;
    std::wstring dir,log;
    std::wstring testRegistry;           // test builds only
    int failAt{},dieAt{};                // test builds only
    bool answer{};                       // test builds only: press the default button
};
std::optional<Options> parseArgs(const std::vector<std::wstring>&,bool testBuild,std::wstring& error);
std::wstring quoteArg(std::wstring_view);

enum Exit { Done=0,Failed=1,Cancelled=2,BadCommand=3,NoGame=4,GameRunning=5,NeedsAdmin=6,NeedsChain=7,
    NewerInstalled=8,NotRestored=9,FilesLeft=10,Damaged=11,Busy=12 };
}
