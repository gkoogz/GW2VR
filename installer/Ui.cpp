#include "Ui.h"
#include <commctrl.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <filesystem>

namespace setup {
bool answerPages{};
namespace {
constexpr int radioBase=500;
HRESULT CALLBACK onEvent(HWND window,UINT event,WPARAM w,LPARAM l,LONG_PTR data) {
    const auto& page=*reinterpret_cast<const Page*>(data);
    switch(event) {
    case TDN_CREATED:
        for(const auto& b:page.buttons) if(b.shield) SendMessageW(window,TDM_SET_BUTTON_ELEVATION_REQUIRED_STATE,WPARAM(b.id),TRUE);
        if(answerPages && !page.finished) PostMessageW(window,TDM_CLICK_BUTTON,WPARAM(page.first?page.first:IDCLOSE),0);
        break;
    case TDN_TIMER:
        if(page.percent) SendMessageW(window,TDM_SET_PROGRESS_BAR_POS,WPARAM(page.percent()),0);
        if(page.finished && page.finished()) {
            SendMessageW(window,TDM_ENABLE_BUTTON,IDCANCEL,TRUE);
            SendMessageW(window,TDM_CLICK_BUTTON,IDCANCEL,0);
        }
        break;
    case TDN_HYPERLINK_CLICKED:
        if(page.link) page.link(reinterpret_cast<const wchar_t*>(l));
        break;
    case TDN_BUTTON_CLICKED:
        // Closing a running page only asks the work to stop. The page waits for it.
        if(page.percent && int(w)==IDCANCEL && !page.finished()) {
            if(page.link) page.link(L"cancel");
            SendMessageW(window,TDM_ENABLE_BUTTON,IDCANCEL,FALSE);
            return S_FALSE;
        }
        break;
    default: break;
    }
    return S_OK;
}
}
Answer show(const Page& page) {
    std::vector<TASKDIALOG_BUTTON> buttons,radios;
    TASKDIALOG_COMMON_BUTTON_FLAGS common=0;
    for(const auto& b:page.buttons) {
        if(b.id==IDCANCEL && b.text.empty()) common|=TDCBF_CANCEL_BUTTON;
        else if(b.id==IDCLOSE && b.text.empty()) common|=TDCBF_CLOSE_BUTTON;
        else buttons.push_back({b.id,b.text.c_str()});
    }
    for(size_t i=0;i<page.radios.size();++i) radios.push_back({radioBase+int(i),page.radios[i].c_str()});
    TASKDIALOGCONFIG c{sizeof c};
    c.hInstance=GetModuleHandleW(nullptr);
    c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_ENABLE_HYPERLINKS|TDF_SIZE_TO_CONTENT;
    if(page.percent) c.dwFlags|=TDF_SHOW_PROGRESS_BAR;
    if(page.finished) c.dwFlags|=TDF_CALLBACK_TIMER;
    if(page.checked) c.dwFlags|=TDF_VERIFICATION_FLAG_CHECKED;
    c.dwCommonButtons=common;
    c.pszWindowTitle=L"GW2VR Setup";
    switch(page.icon) {
    case Page::Icon::None: c.dwFlags|=TDF_USE_HICON_MAIN; c.hMainIcon=LoadIconW(c.hInstance,MAKEINTRESOURCEW(1)); break;
    case Page::Icon::Info: c.pszMainIcon=TD_INFORMATION_ICON; break;
    case Page::Icon::Warning: c.pszMainIcon=TD_WARNING_ICON; break;
    case Page::Icon::Error: c.pszMainIcon=TD_ERROR_ICON; break;
    case Page::Icon::Shield: c.pszMainIcon=TD_SHIELD_ICON; break;
    }
    const auto text=[](const std::wstring& s){return s.empty()?nullptr:s.c_str();};
    c.pszMainInstruction=text(page.title); c.pszContent=text(page.text);
    c.pszExpandedInformation=text(page.details); c.pszFooter=text(page.footer);
    c.pszVerificationText=text(page.checkbox);
    c.cButtons=UINT(buttons.size()); c.pButtons=buttons.data(); c.nDefaultButton=page.first;
    c.cRadioButtons=UINT(radios.size()); c.pRadioButtons=radios.data(); c.nDefaultRadioButton=radioBase;
    c.pfCallback=onEvent; c.lpCallbackData=reinterpret_cast<LONG_PTR>(&page);
    Answer a;
    int radio{};
    BOOL checked{};
    a.error=TaskDialogIndirect(&c,&a.button,&radio,&checked);
    if(FAILED(a.error)) a.button=IDCANCEL;
    a.checked=checked; a.radio=radio?radio-radioBase:0;
    return a;
}
std::wstring chooseGameFolder() {
    std::wstring out;
    IFileOpenDialog* dialog{};
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)))) return out;
    const COMDLG_FILTERSPEC filter{L"Guild Wars 2 (Gw2-64.exe)",L"Gw2-64.exe"};
    dialog->SetFileTypes(1,&filter);
    dialog->SetTitle(L"Choose Gw2-64.exe");
    FILEOPENDIALOGOPTIONS options{};
    dialog->GetOptions(&options);
    dialog->SetOptions(options|FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_NOCHANGEDIR);
    IShellItem* item{};
    if(SUCCEEDED(dialog->Show(nullptr)) && SUCCEEDED(dialog->GetResult(&item))) {
        PWSTR path{};
        if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))) out=std::filesystem::path(path).parent_path().wstring();
        CoTaskMemFree(path);
        item->Release();
    }
    dialog->Release();
    return out;
}
bool modernControls() {
    const auto library=GetModuleHandleW(L"comctl32.dll");
    const auto version=library?reinterpret_cast<DLLGETVERSIONPROC>(reinterpret_cast<void*>(GetProcAddress(library,"DllGetVersion"))):nullptr;
    DLLVERSIONINFO info{sizeof info};
    return version && SUCCEEDED(version(&info)) && info.dwMajorVersion>=6 && GetProcAddress(library,"TaskDialogIndirect");
}
}
