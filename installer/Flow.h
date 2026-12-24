#pragma once
#include "Apply.h"
#include "Payloads.h"
#include "Probe.h"
#include "Ui.h"

// One run of setup: check, repair an interrupted run, plan, apply, register.
namespace setup {
struct Job {
    Options options;
    fs::path root;
    const Package* package{};
    std::vector<Payload> files;          // the package and a copy of setup itself
    Registration registry;
    Files* disk{};
};
struct Outcome {
    int code{};
    Plan plan;
    Result result;
    bool recovered{},unregistered{};     // unregistered: Windows refused the app entry
};
// What the dialogs show before anything happens.
Plan preview(const Job&);
Outcome carryOut(const Job&,const Watch&);

struct Message { Page::Icon icon{Page::Icon::Info}; std::wstring title,text,details; };
Message explain(const Outcome&,Mode);
std::wstring changes(const Plan&);       // one line per file, for the details

Page welcomePage(const Job&,const Plan&,const VrRuntime&,const std::wstring& notice);
Page removePage(const Job&,const Plan&);
Page chainPage(const Plan&);
Page newerPage(const Plan&,const std::wstring& version);
Page folderPage(const std::vector<fs::path>& found);
Page waitPage(std::function<bool()> closed);
Page adminPage();
Page progressPage(Mode,std::function<int()> percent,std::function<bool()> finished,std::function<void()> cancel);
Page resultPage(const Message&,std::function<void()> openLog);
enum Button { Go=101,Browse=102,Remove=103 };
}
