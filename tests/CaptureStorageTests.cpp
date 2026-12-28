#include "CaptureStorage.h"
#include <windows.h>
#include <cstdio>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>
#include <thread>

namespace fs=std::filesystem;
namespace store=vr::audit::storage;
static void require(bool ok,const char* why) {
    if(!ok) throw std::runtime_error(why);
}

static void limits() {
    using namespace vr::audit::storage;
    Budget b;
    const auto biggest=(std::numeric_limits<Bytes>::max)();
    require(!b.debit(1),"unarmed writer");
    require(!b.reset(rootLimit,rootLimit,biggest,freeFloor),"full data root");
    require(!b.reset(1,biggest,biggest,freeFloor),"usage underflow");
    require(!b.reset(rootLimit,0,freeFloor,freeFloor),"no free reserve");
    require(!b.reset(rootLimit,0,0,biggest),"free underflow");
    require(b.reset(margin+2048,1024,freeFloor+margin+2048,freeFloor),"remaining capacity");
    require(b.debit(512) && b.debit(512),"exact fit");
    require(!b.debit(1) && !b.debit(0),"closed after overflow");
    require(b.reset(rootLimit,0,freeFloor+margin+9,freeFloor) && !b.debit(10),"disk is tighter");
    require(b.reset(rootLimit,1,biggest,freeFloor) && !b.debit(biggest),"bad request");
    require(!reserve(0) && stopped(),"inactive storage");
    require(begin("","")!=nullptr && begin("relative","relative/run")!=nullptr,"missing root");
    char path[MAX_PATH]{};
    require(GetWindowsDirectoryA(path,MAX_PATH)!=0,"no Windows directory");
    auto windows=fs::path(path);
    require(begin(path,(windows/"System32").string().c_str())!=nullptr,"Windows volume allowed");
    require(beginReplay(path,(windows/"System32").string().c_str())!=nullptr,"replay on Windows volume");
    require(!fs::exists(windows/".gw2vr-recording.lock"),"attempted to write to Windows");
}

// Optional. Only touch a new private directory on the specified data
// volume. Use tiny limits and real I/O. No large temporary captures.
static void exercise(const fs::path& parent) {
    using namespace vr::audit::storage;
    const auto id="storage-check-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64());
    const auto root=parent/id;
    const auto out=root/"frame-audit";
    const auto old=root/"prior"/"scene";
    const auto lock=root/".gw2vr-recording.lock";
    require(fs::is_directory(parent) && fs::create_directory(root),"expected a new test directory");
    require(fs::create_directory(out) && fs::create_directories(old),"prepare test");
    const auto base=root.string(),run=out.string()+"/";
    const auto start=[&](Bytes limit) {return begin(base.c_str(),run.c_str(),limit);};
    const auto prior=old/"test.bin";
    {std::ofstream f(prior,std::ios::binary);f<<std::string(8192,'x');}
    require(fs::file_size(prior)==8192,"bad test input");
    require(start(margin+8192)!=nullptr && stopped(),"retained take omitted");
    require(begin(base.c_str(),run.c_str(),rootLimit,(std::numeric_limits<Bytes>::max)())!=nullptr,
            "unrealistic floor");
    require(begin(base.c_str(),parent.string().c_str())!=nullptr,"output outside root");
    require(begin(base.c_str(),old.string().c_str())!=nullptr,"record directly into nested directory");
    require(beginReplay(base.c_str(),parent.string().c_str())!=nullptr,"replay outside root");
    require(beginReplay(base.c_str(),base.c_str())!=nullptr,"replay into root");
    require(beginReplay(base.c_str(),(old/".."/"scene").string().c_str())!=nullptr,"relative replay path");
    require(beginReplay((base.substr(0,base.size()-1)).c_str(),old.string().c_str())!=nullptr,"prefix sibling");
    require(!beginReplay(base.c_str(),old.string().c_str()) && reserve(4096),"nested replay refused");
    require(start(rootLimit)!=nullptr && !stopped(),"a recorder started during replay");
    release();
    require(!start(margin+8192+128),"valid volume refused");
    require(start(rootLimit)!=nullptr && !stopped(),"a second start reset the writer");
    HANDLE contender=CreateFileW(lock.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    require(contender==INVALID_HANDLE_VALUE && GetLastError()==ERROR_SHARING_VIOLATION,"writer not exclusive");
    std::vector<std::thread> threads;
    std::atomic<unsigned> granted{0};
    for(unsigned i=0;i<4;i++) threads.emplace_back([&] {for(int j=0;j<64;++j) if(reserve(1)) ++granted;});
    for(auto& t:threads)t.join();
    require(granted==128 && stopped() && !reserve(1),"cross-thread overspend");
    release();
    fs::rename(old,root/"renamed");
    require(start(margin+8192)!=nullptr && stopped(),"renaming a previous recording bypassed the cap");
    require(!start(margin+8193) && reserve(1) && !reserve(2),"cannot reopen the same root");
    release();
    fs::remove(root/"renamed"/"test.bin");
    fs::remove(root/"renamed");
    fs::remove(out);
    fs::remove(root/"prior");
    fs::remove(lock);
    require(fs::remove(root),"temporary data remained");
}

int main(int argc,char** argv) try {
    limits();
    if(argc==3 && std::string(argv[1])=="--exercise") exercise(argv[2]);
    else if(argc==4 && std::string(argv[1])=="--inspect") {
        if(const char* why=store::begin(argv[2],argv[3])) throw std::runtime_error(why);
        require(store::reserve(0),"could not validate root");
        store::release();
    } else require(argc==1,"Usage: CaptureStorageTests [--exercise data-folder | --inspect root audit-folder]");
    std::puts("PASS: capture storage limits and volume checks");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
