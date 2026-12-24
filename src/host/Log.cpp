#include "Log.h"
#include <windows.h>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
namespace gw2vr::log {
namespace {
constexpr size_t most=4096,rotateAt=5*1024*1024;
struct Writer {
    std::mutex lock;
    std::condition_variable work,idle;
    std::deque<std::string> lines;
    size_t dropped{};
    bool writing{};
    std::filesystem::path path;
    HANDLE file=INVALID_HANDLE_VALUE;
    ULONGLONG size{};
    void openFile() noexcept {
        file=CreateFileW(path.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_ALWAYS,0,nullptr);
        LARGE_INTEGER n{};
        size=file!=INVALID_HANDLE_VALUE && GetFileSizeEx(file,&n)?ULONGLONG(n.QuadPart):0;
    }
    // GW2VR.log, GW2VR.1.log and GW2VR.2.log
    void rotate() noexcept try {
        auto name=[&](int n){auto p=path;p.replace_filename(path.stem().wstring()+L"."+std::to_wstring(n)+path.extension().wstring());return p;};
        CloseHandle(file);
        MoveFileExW(name(1).c_str(),name(2).c_str(),MOVEFILE_REPLACE_EXISTING);
        MoveFileExW(path.c_str(),name(1).c_str(),MOVEFILE_REPLACE_EXISTING);
        openFile();
    } catch(...) {}
    void run() noexcept {
        for(;;) try {
            std::string text;
            {
                std::unique_lock guard(lock);
                writing=false;
                if(lines.empty()) idle.notify_all();
                work.wait(guard,[&]{return !lines.empty();});
                writing=true;
                for(auto& l:lines) text+=l;
                lines.clear();
                if(dropped) text+="... "+std::to_string(dropped)+" lines left out\r\n";
                dropped=0;
            }
            if(file==INVALID_HANDLE_VALUE) continue;
            if(size>rotateAt) rotate();
            DWORD n{};
            WriteFile(file,text.data(),DWORD(text.size()),&n,nullptr);
            size+=n;
        } catch(...) {}
    }
};
Writer* writer{}; // never deleted. The process may end at any moment.
}
void open(const std::filesystem::path& file) noexcept try {
    if(writer) return;
    auto* w=new Writer;
    w->path=file;
    w->openFile();
    std::thread([w]{w->run();}).detach();
    writer=w;
} catch(...) {}
void write(int level,const char* channel,const char* text) noexcept try {
    if(!writer || !text) return;
    static constexpr const char* names[]{"","[CRITICAL]","[WARNING]","[INFO]","[DEBUG]","[TRACE]"};
    SYSTEMTIME t;
    GetLocalTime(&t);
    const std::string tag="["+std::string(channel?channel:"")+"]";
    char head[96];
    const int n=std::snprintf(head,sizeof head,"%04u-%02u-%02u %02u:%02u:%02u.%03u  %-18.60s %-11s ",
        t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds,tag.c_str(),names[level>=1 && level<=5?level:3]);
    if(n<=0) return;
    std::string line(head,size_t(n)<sizeof head?size_t(n):sizeof head-1);
    for(const char* c=text;*c;++c) { if(*c=='\n') line+="\r\n    "; else if(*c!='\r') line+=*c; }
    line+="\r\n";
    {
        std::lock_guard guard(writer->lock);
        if(writer->lines.size()>=most) { ++writer->dropped; return; }
        writer->lines.push_back(std::move(line));
    }
    writer->work.notify_one();
    if(level==1) flush();
} catch(...) {}
void line(int level,const char* format,...) noexcept {
    char text[600];
    va_list args;
    va_start(args,format);
    std::vsnprintf(text,sizeof text,format,args);
    va_end(args);
    write(level,"Host",text);
}
void flush(unsigned ms) noexcept try {
    if(!writer) return;
    std::unique_lock guard(writer->lock);
    writer->idle.wait_for(guard,std::chrono::milliseconds(ms),[]{return writer->lines.empty() && !writer->writing;});
} catch(...) {}
}
