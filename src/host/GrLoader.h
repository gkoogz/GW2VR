#pragma once
// Runs the unchanged Good Render 1.14.1 from our runtime folder. It provides
// the moments inside the game's frame that True VR draws from. Anything that
// goes wrong ends in a state with a sentence for the player, never in a crash
// loop: a file that was started but never proved healthy is counted, and after
// two such starts the third game start goes without it.
#include "Abi.h"
#include "../../third_party/good_render/good_render.h"
#include <atomic>
#include <filesystem>
#include <string>
namespace gw2vr {
std::string fileSha256(const std::filesystem::path&) noexcept; // lower-case hex, empty on failure
std::string programIdentity() noexcept;                        // size and link time of the running exe

class GrLoader {
public:
    enum class State { Waiting, Foreign, Starting, Running, Failed };
    struct Config {
        std::filesystem::path file,marker; // the DLL and the small text file that remembers failed starts
        std::string sha256,program;
        void (*loading)(bool){};           // told while Good Render registers its callbacks
        bool patient{};                    // another add-on loader is present and may bring its own copy
    };
    void open(Config) noexcept;
    // Once per game frame on the thread that draws.
    void tick(AddonAPI_t*,bool gameplay,bool mapOpen,uint64_t now) noexcept;
    void stop() noexcept;    // calls Unload. The library stays mapped
    void restart() noexcept; // it keeps the swap chain it was started with
    void heard(int level,const char* text) noexcept; // its own log lines
    State state() const noexcept { return state_; }
    const char* status() const noexcept; // null while it works
private:
    static void moment(const good_render::Moment*);
    bool foreign() const noexcept;
    void start(AddonAPI_t*) noexcept;
    void fail(const char*) noexcept;
    void record(int attempts) noexcept;
    int recorded() const noexcept;
    Config config_;
    std::atomic<State> state_{State::Waiting};
    std::atomic<const char*> reason_{};
    good_render::Link link_{};
    good_render::Slot* slot_{};
    HMODULE module_{};
    AddonDefinition_t* def_{};
    bool loaded_{},opened_{},proven_{},silent_{},foreign_{};
    unsigned frames_{},healthy_{};
    uint64_t firstFrame_{},quietSince_{};
    static inline std::atomic<uint64_t> lastMoment_{};
};
}
