#include "Flow.h"
#include <atomic>

namespace setup {
namespace {
constexpr uint64_t largestTestArchive=1<<20;
struct Lock {
    HANDLE mutex{};
    bool held{};
    explicit Lock(const std::wstring& name) {
        mutex=CreateMutexW(nullptr,FALSE,name.c_str());
        const auto wait=mutex?WaitForSingleObject(mutex,0):WAIT_FAILED;
        held=wait==WAIT_OBJECT_0 || wait==WAIT_ABANDONED;
    }
    ~Lock() { if(held) ReleaseMutex(mutex); if(mutex) CloseHandle(mutex); }
};
std::wstring joined(const std::vector<std::wstring>& v,const wchar_t* between) {
    std::wstring out;
    for(const auto& s:v) out+=(out.empty()?L"":between)+s;
    return out;
}
// Task dialogs read <a> tags. File names cannot hold '<', version texts can.
std::wstring plain(std::wstring s) {
    for(auto& c:s) if(c==L'<' || c==L'>') c=L'\'';
    return s;
}
std::wstring systemText(DWORD error) {
    wchar_t text[300]{};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,error,0,text,DWORD(std::size(text)),nullptr);
    std::wstring out=text;
    while(!out.empty() && (out.back()<=L' ' )) out.pop_back();
    return out.empty()?L"Error "+std::to_wstring(error)+L".":out;
}
}
Plan preview(const Job& job) { return makePlan(look(job.root,job.files),job.files,job.package->version,job.options.mode,job.options.choices); }

Outcome carryOut(const Job& job,const Watch& watch) {
    Outcome out;
    const auto stop=[&](int code){out.code=code;return out;};
    std::error_code e;
    // Stand-in files must never reach a real game.
    if(job.package->test && fs::file_size(job.root/L"Gw2.dat",e)>largestTestArchive) return stop(Damaged);
    const Lock lock(L"Global\\GW2VR-Setup-"+folderId(job.root));
    if(!lock.held) return stop(Busy);
    const auto running=[&]{return watch.running?watch.running():gameRunning(job.root);};
    if(running()) return stop(GameRunning);
    if(const auto error=writeError(job.root)) {
        out.result.error=error;
        return stop(error==ERROR_ACCESS_DENIED?NeedsAdmin:Failed);
    }
    out.recovered=GetFileAttributesW((job.root/work).c_str())!=INVALID_FILE_ATTRIBUTES;
    out.result=recover(job.root,*job.disk,watch);
    if(out.result.code) return stop(out.result.code);
    out.plan=preview(job);
    if(out.plan.block) switch(*out.plan.block) {
    case Block::Newer: return stop(NewerInstalled);
    case Block::NeedsChain: return stop(NeedsChain);
    default: return stop(Failed);
    }
    // The app list entry of an administrator install can only be changed by one.
    if(out.plan.machine && !job.options.choices.elevated && job.options.registerApp) return stop(NeedsAdmin);
    out.result=apply(job.root,out.plan,*job.disk,watch);
    if(out.result.code) return stop(out.result.code);
    if(job.options.registerApp) {
        const Registration user{HKEY_CURRENT_USER,job.registry.base},all{HKEY_LOCAL_MACHINE,job.registry.base};
        const bool machine=(out.plan.machine || job.options.choices.elevated) && job.registry.base==uninstallKey;
        if(job.options.mode==Mode::Uninstall || machine) unregisterApp(user,job.root);
        if(job.options.mode==Mode::Uninstall) { if(machine) unregisterApp(all,job.root); }
        else {
            uint64_t bytes=0;
            for(const auto& f:job.files) bytes+=f.size;
            const auto error=registerApp(machine?all:user,job.root,job.package->version,bytes);
            out.unregistered=error!=0;
            if(error && watch.log) watch.log(L"The Windows app list could not be changed (error "+std::to_wstring(error)+L").");
        }
    }
    return stop(job.options.mode==Mode::Uninstall && !out.plan.left.empty()?FilesLeft:Done);
}

std::wstring changes(const Plan& plan) {
    std::wstring out;
    std::vector<std::wstring> put;
    for(const auto& op:plan.ops) if(op.type==Op::Type::Put) put.push_back(lower(op.path));
    for(const auto& op:plan.ops) {
        std::wstring line;
        const bool replaced=std::find(put.begin(),put.end(),lower(op.path))!=put.end();
        if(op.type==Op::Type::Put) line=L"Write "+op.path;
        else if(op.type==Op::Type::Move) line=L"Rename "+op.path+L" to "+op.to.substr(op.to.rfind(L'\\')+1);
        else if(op.type==Op::Type::Drop && !replaced) line=L"Remove "+op.path;
        if(!line.empty()) out+=(out.empty()?L"":L"\n")+plain(line);
    }
    return out;
}
Message explain(const Outcome& o,Mode mode) {
    Message m;
    const bool removing=mode==Mode::Uninstall;
    const auto failed=[&](std::wstring title,std::wstring text){m.icon=Page::Icon::Warning;m.title=std::move(title);m.text=std::move(text);};
    switch(o.code) {
    case Done:
        if(removing) {
            m.title=o.plan.installed || !o.plan.ops.empty()?L"GW2VR was removed":L"GW2VR is not installed here";
            if(!o.plan.restored.empty()) m.text=L"The files from before are back:\n"+plain(joined(o.plan.restored,L"\n"));
        } else {
            m.title=L"GW2VR is ready";
            m.text=o.plan.ops.empty()?L"Everything was already in place.":L"Start your headset, then the game. Click the headset icon at the top of the game screen.";
            if(o.unregistered) m.text+=L"\n\nWindows did not add GW2VR to its list of apps. Run this setup again when you want to remove it.";
        }
        if(o.recovered) m.text+=L"\n\nAn earlier setup run was interrupted. Its changes were undone first.";
        break;
    case FilesLeft:
        m.title=L"GW2VR was removed";
        m.text=L"These files stay, because something else changed them or uses their name:\n"+plain(joined(o.plan.left,L"\n"));
        break;
    case Cancelled: m.title=L"Setup was cancelled"; m.text=L"Nothing was changed."; break;
    case GameRunning: failed(L"Please close Guild Wars 2",L"Nothing was changed. Close the game and run setup again."); break;
    case NeedsAdmin: failed(L"Windows does not allow changes to this folder",L"Nothing was changed. Run setup as administrator."); break;
    case NeedsChain: failed(L"Two other add-ons already load with the game",L"Nothing was changed. GW2VR can load one of them for you, but setup needs your permission for that."); break;
    case NewerInstalled: failed(L"A newer GW2VR is installed",L"Nothing was changed. Version "+plain(o.plan.blockName)+L" is newer than this setup."); break;
    case Busy: failed(L"Setup is already running",L"Finish or close the other setup window first."); break;
    case Damaged: failed(L"This setup file is damaged or incomplete",L"Nothing was changed. Please download it again."); break;
    case NotRestored:
        failed(L"Some files could not be put back",L"Close the game and other programs that use the game folder, then run setup again. It continues with these files:\n"+
            plain(joined(o.result.stuck,L"\n")));
        m.icon=Page::Icon::Error;
        break;
    default:
        if(o.plan.block==Block::ChainBusy) failed(L"Another file is in the way",L"Nothing was changed. Move "+plain(o.plan.blockName)+L" out of the game folder, then run setup again.");
        else if(o.plan.block==Block::Link) failed(L"The add-on folder points somewhere else",L"Nothing was changed. Setup does not follow folder links while it runs as administrator.");
        else if(o.plan.block==Block::OtherDrive) failed(L"The add-on folder is on another drive",L"Nothing was changed. The addons folder must be on the same drive as the game.");
        else if(o.result.blockedFile) failed(L"A file was removed while setup was copying it",
            L"Your antivirus may have blocked "+plain(o.result.path)+L". Your files are as they were.");
        else failed(L"Nothing was changed",(o.result.error?systemText(o.result.error)+L" ":L"")+(o.result.path.empty()?L"":L"("+plain(o.result.path)+L") ")+L"Your files are as they were.");
    }
    m.details=o.code==Done || o.code==FilesLeft?changes(o.plan):L"";
    return m;
}

Page welcomePage(const Job& job,const Plan& plan,const VrRuntime& vr,const std::wstring& notice) {
    Page p;
    const auto& version=job.package->version;
    p.title=plan.installed?L"GW2VR is installed":L"Install GW2VR "+version;
    p.text=plan.installed?(plan.version.empty()?L"":L"Installed: "+plain(plan.version)+L"\nThis setup: "+version+L"\n\n")+L"Game folder: "+plain(job.root.wstring()):L"Play Guild Wars 2 in a PC VR headset.\n\nGame folder: "+plain(job.root.wstring());
    p.text+=L"\n"+plain(shown(vr));
    if(!notice.empty()) p.text+=L"\n\n"+notice;
    if(!plan.others.empty()) p.text+=L"\n\nThis also loads with the game and stays as it is: "+plain(joined(plan.others,L", "))+L".";
    if(!plan.disabled.empty()) p.text+=L"\n\nThe older GW2VR add-on will be switched off. Removing GW2VR turns it back on.";
    if(!plan.block) p.details=plan.ops.empty()?L"All files are in place.":changes(plan);
    p.footer=L"GW2VR is an independent project. ArenaNet does not endorse add-ons. <a href=\"licences\">Licences</a>";
    p.buttons.push_back({Go,plan.installed?(plan.ops.empty()?L"Check again":L"Update or repair"):L"Install"});
    if(plan.installed) p.buttons.push_back({Remove,L"Remove GW2VR"});
    p.buttons.push_back({Browse,L"Another folder"});
    p.buttons.push_back({IDCANCEL,L""});
    p.first=Go;
    return p;
}
Page removePage(const Job& job,const Plan& plan) {
    Page p;
    p.icon=Page::Icon::Warning;
    p.title=L"Remove GW2VR?";
    p.text=L"Game folder: "+plain(job.root.wstring());
    p.details=changes(plan);
    p.radios={L"Keep my settings",L"Delete my settings"};
    for(const auto& path:plan.restored) if(lower(path).compare(0,7,L"addons\\")==0) p.checkbox=L"Turn the older GW2VR add-on back on";
    p.checked=!p.checkbox.empty();
    p.buttons={{Go,L"Remove"},{IDCANCEL,L""}};
    p.first=Go;
    return p;
}
Page chainPage(const Plan& plan) {
    Page p;
    p.icon=Page::Icon::Warning;
    p.title=L"Two other add-ons already load with the game";
    p.text=L"GW2VR can load "+plain(plan.blockName)+L" for you, so all three work. Setup renames its file and puts the name back when you remove GW2VR.";
    p.buttons={{Go,L"Do this"},{IDCANCEL,L""}};
    p.first=IDCANCEL;
    return p;
}
Page newerPage(const Plan& plan,const std::wstring& version) {
    Page p;
    p.icon=Page::Icon::Warning;
    p.title=L"A newer GW2VR is installed";
    p.text=L"Installed: "+plain(plan.blockName)+L"\nThis setup: "+version;
    p.buttons={{Go,L"Install the older one"},{IDCANCEL,L""}};
    p.first=IDCANCEL;
    return p;
}
Page folderPage(const std::vector<fs::path>& found) {
    Page p;
    if(found.empty()) {
        p.title=L"Guild Wars 2 was not found";
        p.text=L"Choose the folder that contains Gw2-64.exe.";
        p.first=Browse;
    } else {
        p.title=L"Which Guild Wars 2 should get GW2VR?";
        for(const auto& f:found) if(p.radios.size()<8) p.radios.push_back(f.wstring());
        p.buttons.push_back({Go,L"Continue"});
        p.first=Go;
    }
    p.buttons.push_back({Browse,L"Choose folder"});
    p.buttons.push_back({IDCANCEL,L""});
    return p;
}
Page waitPage(std::function<bool()> closed) {
    Page p;
    p.icon=Page::Icon::Info;
    p.title=L"Please close Guild Wars 2";
    p.text=L"Setup continues by itself when the game has closed.";
    p.buttons={{IDCANCEL,L""}};
    p.first=IDCANCEL;
    p.finished=std::move(closed);
    return p;
}
Page adminPage() {
    Page p;
    p.icon=Page::Icon::Shield;
    p.title=L"Windows needs your permission to change this folder";
    p.text=L"The next window says that the publisher is unknown, because GW2VR is not signed.";
    p.buttons={{Go,L"Continue",true},{IDCANCEL,L""}};
    p.first=Go;
    return p;
}
Page progressPage(Mode mode,std::function<int()> percent,std::function<bool()> finished,std::function<void()> cancel) {
    Page p;
    p.title=mode==Mode::Uninstall?L"Removing GW2VR":L"Installing GW2VR";
    p.buttons={{IDCANCEL,L""}};
    p.first=IDCANCEL;
    p.percent=std::move(percent);
    p.finished=std::move(finished);
    p.link=[cancel=std::move(cancel)](const std::wstring& what){if(what==L"cancel") cancel();};
    return p;
}
Page resultPage(const Message& m,std::function<void()> openLog) {
    Page p;
    p.icon=m.icon; p.title=m.title; p.text=m.text; p.details=m.details;
    p.footer=L"<a href=\"log\">Open the setup log</a>";
    p.buttons={{IDCLOSE,L""}};
    p.first=IDCLOSE;
    p.link=[open=std::move(openLog)](const std::wstring&){open();};
    return p;
}
}
