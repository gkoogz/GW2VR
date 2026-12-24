#pragma once
#include <stdexcept>
#include <string>

namespace vr {
// Why a headset session ended. The message is for people, this is for the
// automatic start, which must know what is worth another attempt.
enum class SessionEnd : unsigned {
    None,       // still running, or never started
    Stopped,    // closed on request
    Closed,     // the headset software ended it
    NoHeadset, NoRuntime, WrongGpu, Lost, Failed
};
struct SessionFailure : std::runtime_error {
    SessionEnd end;
    SessionFailure(SessionEnd e,const std::string& what) : std::runtime_error(what),end(e) {}
};
} // namespace vr
