#pragma once
#include <windows.h>
#include <string>

// Diagnostic build only. Start after the previous Session has joined, before
// creating the next worker. step() runs on Nexus PostRender without waiting.
namespace sim {
#ifdef GW2VR_SIM_COMPARE
inline constexpr unsigned compareSeconds=10;
#else
inline constexpr unsigned compareSeconds=0;
#endif
inline constexpr unsigned panSeconds=95;
inline constexpr int refreshPose=16;
inline constexpr unsigned baselineMs=(11+refreshPose)*1000u, maximumMs=baselineMs+5000u, controlMs=maximumMs+5000u;
#ifdef GW2VR_SIM_WALK
void beginWalk();
#endif
void finishPan();
unsigned panDuration();
void start(LUID adapter,bool live=false);
int probePose();
void step(float projectedCoverage = -1.f);
std::string summary();
bool complete();
}
