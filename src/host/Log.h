#pragma once
#include <filesystem>
// addons\GW2VR\GW2VR.log. Any thread may write. A thread of its own does the
// disk work, so a line never makes the game wait.
namespace gw2vr::log {
void open(const std::filesystem::path& file) noexcept;
void write(int level,const char* channel,const char* text) noexcept; // levels as in ELogLevel
void line(int level,const char* format,...) noexcept;                // channel "Host"
void flush(unsigned milliseconds=500) noexcept;
}
