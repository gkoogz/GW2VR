#pragma once
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Reads the texts that name the game folder or the VR runtime. No disk access.
namespace setup {
// Library folders of Steam, from both layouts of libraryfolders.vdf.
std::vector<std::wstring> steamLibraries(std::string_view vdf);
std::wstring steamInstallDir(std::string_view acf);          // empty unless a plain folder name
std::wstring gameFromSettings(std::string_view xml);         // GFXSettings*.xml of the game
std::wstring gameFromEpic(std::string_view json);
// A string inside nested objects, such as {"runtime","library_path"}.
std::optional<std::string> jsonString(std::string_view json,const std::vector<std::string>& path);

struct VrRuntime {
    enum class State { Ready,None,Broken } state{State::None};
    std::wstring name;
    bool overridden{};                                       // XR_RUNTIME_JSON is set
};
VrRuntime vrRuntime(const std::wstring& activeRuntime,bool overridden,
    const std::function<std::optional<std::string>(const std::wstring&)>& read,
    const std::function<bool(const std::wstring&)>& exists);
std::wstring shown(const VrRuntime&);
}
