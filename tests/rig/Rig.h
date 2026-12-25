#pragma once
// Test rig only (target GW2VRDesk, definition GW2VR_RIG). The standalone
// add-on with a simulated headset in place of the OpenXR runtime, so the
// whole drawing path runs while the real headset sleeps. A small worker
// thread reads a control file, writes a status file and saves eye pairs.
// Nothing here waits for the GPU on the game or the headset thread.
#include <windows.h>
#include <cstdint>
struct ID3D11Device;
struct ID3D11Texture2D;
namespace rig {
struct Config {
    unsigned width=3036,height=3036;   // recommended, per eye (Steam Frame, play-1224 logs)
    double hz=80;
    // left right up down, radians, as the real runtime reported them.
    float fov[2][4]{{-1.0402918f,.8705933f,.8608321f,-1.0497496f},{-.8824856f,1.0306913f,.8659626f,-1.0451843f}};
    float ipd=.064f;
};
struct Pose { float q[4]{0,0,0,1}; float p[3]{}; }; // x y z w, metres in LOCAL
struct Wake { int64_t predicted{},period{}; Pose head; };
struct Eye { ID3D11Texture2D* texture; int x,y; unsigned width,height; };
enum Layer : unsigned { Empty, Mono, Stereo, Projection };

using Log=void(*)(const char* text);
// From the add-on's load() and unload(). Starts and joins the worker.
void begin(Log log);
void end();
// Simulated controllers: 0 asleep, 1 in moving hands, 2 lying on the desk at
// both ends of a keyboard 0.46 m wide, turned 8 degrees, a little to the right.
bool controller(int side,double seconds,float (&at)[3]);
Config config();      // latched for one session by the runtime at xrCreateInstance

// The simulated runtime, on the thread that calls OpenXR.
void beforeSession(LUID adapter); // game thread, with no session alive (in FakeXR.cpp)
Wake waitFrame();     // sleeps until the next refresh of the simulated display
Pose headAt(int64_t time); // where the script will have the head then
void endFrame(ID3D11Device*,Layer,const Eye* eyes,unsigned count);
void sessionClosed(); // before the device goes
void fault(const char* function,int line,const char* text);

// The add-on, once per finished game frame. Numbers it already counts.
struct Feed {
    bool active{},capturing{},projected{},stage{},asleep{},headActive{},headFailed{},adaptive{},immersive{};
    unsigned mode{},dynamicLevel{},detail{};
    float renderScale{};
    uint64_t presented{},projectionPairs{},stagePairs{},scenes{},copied{},skipped{};
    unsigned sceneAge{},width{},height{},worldWidth{},worldHeight{},submittedWidth{},submittedHeight{};
    float gpuMs{},displayMs{};
    float headShown{},headWorld{},headAgeMs{},headWarpMs{},headGpuMs{};
    unsigned headMissed{},headEase{};
    // The add-on's own five second window (the "Stereo window" log lines).
    unsigned window{},intervals{},fresh{},slow{},poseIntervals{},poseChanges{},motionPairs{},predictionGaps{};
    float elapsedMs{},p95{},peak{},averageAge{},maxAge{},averageGpu{},maxGpu{},motionSpan{};
    float waitMean{},waitPeak{},eyesMean{},eyesPeak{},submitMean{},submitPeak{};
    char message[96]{};
};
void feed(const Feed&);
// Wishes from the control file, taken on the game thread.
bool takeStart(bool ready); // "start" waits for a ready game, "start now" does not
bool takeStop();
bool takeRecenter();
}
