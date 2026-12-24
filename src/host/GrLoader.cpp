#include "GrLoader.h"
#include "Log.h"
#include <bcrypt.h>
#include <cstdio>
#include <fstream>
#include <vector>
namespace gw2vr {
namespace {
constexpr const char* changed="World drawing is missing or was changed. Run the GW2VR installer again.";
constexpr const char* runtime="World drawing needs the Microsoft Visual C++ runtime (x64). Install it, then restart the game.";
constexpr const char* crashed="World drawing stopped the game twice, so it is off for this start. It is tried again next time.";
constexpr const char* unsupported="World drawing does not support this version of the game yet. Depth Mode still works.";
constexpr const char* waiting="World drawing is starting.";
constexpr const char* quiet="World drawing has stopped. Restart the game to use True VR Mode.";
bool guardedLoad(AddonDefinition_t* d,AddonAPI_t* api) {
    __try { d->Load(api); return true; } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool guardedUnload(AddonDefinition_t* d) {
    __try { d->Unload(); return true; } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}
std::string fileSha256(const std::filesystem::path& path) noexcept try {
    std::ifstream in(path,std::ios::binary);
    if(!in) return {};
    const std::vector<char> bytes((std::istreambuf_iterator<char>(in)),{});
    BYTE digest[32]{};
    if(BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
                  ULONG(bytes.size()),digest,sizeof digest)<0) return {};
    std::string text;
    for(BYTE b:digest) { char hex[3]; std::snprintf(hex,sizeof hex,"%02x",b); text+=hex; }
    return text;
} catch(...) { return {}; }
std::string programIdentity() noexcept try {
    const auto* base=reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
    const auto* pe=reinterpret_cast<const IMAGE_NT_HEADERS*>(base+reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    char text[32];
    std::snprintf(text,sizeof text,"%08lx-%08lx",pe->OptionalHeader.SizeOfImage,pe->FileHeader.TimeDateStamp);
    return text;
} catch(...) { return "unknown"; }

void GrLoader::moment(const good_render::Moment* m) {
    if(m && m->moment==good_render::MOMENT_WORLD_FINISHED) lastMoment_=GetTickCount64();
}
void GrLoader::open(Config c) noexcept {
    config_=std::move(c);
    if(opened_) return;
    opened_=true;
    link_=good_render::open();
    if(link_.block) slot_=good_render::subscribe(*link_.block,&moment,-1000);
}
const char* GrLoader::status() const noexcept { return state_==State::Running?nullptr:reason_.load()?reason_.load():waiting; }
void GrLoader::fail(const char* why) noexcept {
    if(state_==State::Failed && reason_==why) return;
    reason_=why;
    state_=State::Failed;
    log::write(LOGL_WARNING,"World",why);
}
void GrLoader::heard(int level,const char* text) noexcept {
    if(level<=LOGL_WARNING && text) log::write(level,"World","Good Render reported a problem. See the line above.");
}
int GrLoader::recorded() const noexcept try {
    std::ifstream in(config_.marker);
    std::string word,program;
    int attempts{};
    return in>>word>>program>>attempts && word=="good-render" && program==config_.program?attempts:0;
} catch(...) { return 0; }
void GrLoader::record(int attempts) noexcept try {
    const HANDLE f=CreateFileW(config_.marker.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,0,nullptr);
    if(f==INVALID_HANDLE_VALUE) return;
    const auto text="good-render "+config_.program+" "+std::to_string(attempts)+"\n";
    DWORD n;
    WriteFile(f,text.data(),DWORD(text.size()),&n,nullptr);
    FlushFileBuffers(f); // must survive a crash a moment later
    CloseHandle(f);
} catch(...) {}
// Another loader may run its own copy. One is enough, and either serves us.
bool GrLoader::foreign() const noexcept {
    if(loaded_) return false;
    if(link_.block && good_render::served(*link_.block)) return true;
    const HMODULE other=GetModuleHandleW(L"GoodRender.dll");
    return other && other!=module_;
}
void GrLoader::start(AddonAPI_t* api) noexcept try {
    std::error_code ec;
    if(!std::filesystem::exists(config_.file,ec) || fileSha256(config_.file)!=config_.sha256) return fail(changed);
    const int attempts=recorded();
    if(attempts>=2) { record(0); return fail(crashed); }
    record(attempts+1);
    module_=LoadLibraryExW(config_.file.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if(!module_) {
        const DWORD why=GetLastError();
        record(0); // nothing of it ran
        log::line(LOGL_WARNING,"Good Render could not be loaded, error %lu.",why);
        return fail(why==ERROR_MOD_NOT_FOUND?runtime:changed);
    }
    const auto get=reinterpret_cast<AddonDefinition_t*(*)()>(GetProcAddress(module_,"GetAddonDef"));
    def_=get?get():nullptr;
    if(!def_ || def_->Signature!=0xAAA2B313 || def_->APIVersion!=NEXUS_API_VERSION || !def_->Load || !def_->Unload) {
        def_=nullptr;
        record(0);
        return fail(changed);
    }
    if(config_.loading) config_.loading(true);
    loaded_=guardedLoad(def_,api);
    if(config_.loading) config_.loading(false);
    if(!loaded_) return fail(quiet);
    frames_=healthy_=0;
    proven_=false;
    state_=State::Starting;
    log::line(LOGL_INFO,"Good Render %u.%u.%u started from the GW2VR folder.",def_->Version.Major,def_->Version.Minor,def_->Version.Build);
} catch(...) { fail(changed); }
void GrLoader::tick(AddonAPI_t* api,bool gameplay,bool mapOpen,uint64_t now) noexcept {
    if(!opened_ || !link_.block) return;
    if(!firstFrame_) firstFrame_=now;
    const bool served=good_render::served(*link_.block);
    if(!loaded_) {
        if(foreign()!=foreign_) {
            foreign_=!foreign_;
            frames_=0;
            firstFrame_=now;
            state_=foreign_?State::Foreign:State::Waiting; // the other copy came, or went away
            if(foreign_) log::line(LOGL_INFO,"Another add-on already runs Good Render. GW2VR uses that copy.");
        }
        if(state_==State::Waiting && now-firstFrame_>=(config_.patient?5000u:0u)) start(api);
        if(!foreign_ && !loaded_) return;
    }
    ++frames_;
    // Good Render serves its table as soon as it has found its way in the
    // game. When it cannot, it stays silent and does nothing at all.
    const bool drawing=gameplay && !mapOpen;
    if(!drawing || lastMoment_+3000>now) quietSince_=0;
    else if(!quietSince_) quietSince_=now;
    if(served && !(quietSince_ && now-quietSince_>3000)) {
        if(state_!=State::Running) { state_=State::Running; reason_=nullptr; log::line(LOGL_INFO,"World drawing is available."); }
        // Enough frames without a crash. The next start need not be careful.
        if(loaded_ && !proven_ && ++healthy_>=600) { proven_=true; record(0); }
    } else if(served) {
        if(!silent_) log::line(LOGL_WARNING,"No world picture for 6 s although the game is in the world.");
        silent_=true;
        fail(quiet);
    } else if(frames_>=(foreign_?600u:120u)) {
        // It did run without harm, so this does not count as a failed start.
        if(loaded_ && !proven_) { proven_=true; record(0); }
        fail(unsupported);
    }
}
void GrLoader::restart() noexcept {
    if(!loaded_) return; // another add-on's copy, or none
    auto same=config_;
    stop();
    open(std::move(same));
}
void GrLoader::stop() noexcept {
    if(slot_) good_render::unsubscribe(*slot_);
    slot_=nullptr;
    if(loaded_ && def_) {
        guardedUnload(def_);
        if(!proven_) record(0); // left in good order
    }
    loaded_=false;
    frames_=healthy_=0;
    state_=State::Waiting;
    reason_=nullptr;
    good_render::close(link_);
    opened_=foreign_=false;
    firstFrame_=0;
}
}
