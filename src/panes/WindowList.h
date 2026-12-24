#pragma once
#include "Types.h"
#include <memory>
#include <string>
#include <vector>

// Which windows of the desktop can be opened, last used first.
namespace vr::pane {
struct Facts{HWND window{};DWORD pid{},tid{};LONG_PTR style{},ex{};
             bool visible{},cloaked{},iconic{},titled{},ours{},shell{},unowned{},steamvr{};};
// Can it be opened. Not the rule of Alt+Tab: there an open dialog stands for
// its window, but Windows gives no picture of a window that has an owner
// (PROBES.md section 1), so the window itself stays the one to pick.
bool listed(const Facts&) noexcept;
bool unowned(HWND) noexcept;
struct Entry{HWND window{};DWORD pid{},tid{};std::wstring title;bool iconic{},elevated{},guarded{};
             unsigned dpi{96};float aspect{1.6f};float logicalWidth{1280};};
using List=std::shared_ptr<const std::vector<Entry>>;       // most recently used first
class Recent{
public:
    // Top first. Windows that are not known yet go behind the known ones.
    void seed(const std::vector<HWND>&);
    void front(HWND) noexcept;
    void sort(std::vector<Entry>&) const;  // unknown ones last, in the order given
private:
    struct Key{HWND window{};DWORD pid{},tid{};
               bool operator==(const Key& k) const noexcept {return window==k.window && pid==k.pid && tid==k.tid;}};
    struct Mark{Key self,root;};           // a dialog stands for the window it belongs to
    static Key key(HWND) noexcept;
    static Mark mark(HWND) noexcept;
    std::vector<Mark> marks_;              // last used first
};

// The questions to Windows. For the capture worker only: they never send a
// message without a time limit, but may take milliseconds.
std::vector<HWND> topFirst();              // every top-level window
bool examine(HWND,Facts&) noexcept;        // false: it is gone
bool describe(const Facts&,Entry&);        // with the title. Titles are never logged
bool protectedPicture(HWND) noexcept;      // the program forbids pictures of it
// Its icon, B8G8R8A8, premultiplied as Windows draws it. False: none.
bool iconOf(HWND,unsigned& width,unsigned& height,std::vector<uint32_t>& pixels);
} // namespace vr::pane
