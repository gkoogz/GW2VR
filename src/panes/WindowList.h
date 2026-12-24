#pragma once
#include "Types.h"
#include <memory>
#include <string>
#include <vector>

// Which windows of the desktop can be opened, last used first.
namespace vr::pane {
struct Facts{HWND window{};DWORD pid{},tid{};LONG_PTR style{},ex{};
             bool visible{},cloaked{},iconic{},titled{},ours{},shell{},rootLast{},steamvr{};};
bool listed(const Facts&) noexcept;        // would Windows itself show it for Alt+Tab
struct Entry{HWND window{};DWORD pid{},tid{};std::wstring title;bool iconic{},elevated{},guarded{};
             unsigned dpi{96};float aspect{1.6f};float logicalWidth{1280};};
using List=std::shared_ptr<const std::vector<Entry>>;       // most recently used first
class Recent{
public:
    void seed(const std::vector<HWND>&);
    void front(HWND) noexcept;
    void sort(std::vector<Entry>&) const;
};
} // namespace vr::pane
