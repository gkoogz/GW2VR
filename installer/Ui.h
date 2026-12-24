#pragma once
#include <functional>
#include <string>
#include <vector>
#include <windows.h>

// Small wrapper around the Windows task dialog.
namespace setup {
struct Page {
    enum class Icon { None,Info,Warning,Error,Shield } icon{Icon::None};
    std::wstring title,text,details,footer;          // footer and text may hold <a>links</a>
    struct Button { int id; std::wstring text; bool shield{}; };
    std::vector<Button> buttons;
    int first{};                                     // default button
    std::wstring checkbox;
    bool checked{};
    std::vector<std::wstring> radios;
    std::function<void(const std::wstring&)> link;   // href of a clicked link
    std::function<int()> percent;                    // shows a progress bar
    std::function<bool()> finished;                  // closes the page when true
};
struct Answer { int button{IDCANCEL}; bool checked{}; int radio{}; HRESULT error{}; };
Answer show(const Page&);
std::wstring chooseGameFolder();                     // empty when cancelled
bool modernControls();                               // common controls 6 with task dialogs
// Tests answer every page by themselves on a hidden desktop. 0 is off.
extern bool answerPages;
}
