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
struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;
namespace vr {class PoseStreams;}
namespace rig {
uint64_t frameNumber() noexcept;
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
// The left eye of a pair as it was really drawn, on the thread that calls
// OpenXR, right after the draw: its depth, its place in the frame of the
// game camera of its scene, that camera, and the number of the scene.
// Label the submitted result, independently of which order was requested.
// An opt-in rehearsal can save both eyes on either side of a minute boundary.
struct Order {
    unsigned block{},lateEyes{},scene{},worldWidth{};
    double ms{};
    bool eligible{};
    bool boundary() const noexcept {
        return eligible && ((block && ms<175.) || ms>=59825.);
    }
};
void presented(const Order& sample);

struct Drawn {
    float eye[11]{},camera[11]{};
    unsigned scene{};
    float fit[14]{},avatar[3]{},observer[3]{};
    float motion[12]{};
    float stride[29]{};
    unsigned history[52]{};
    bool valid{};
};
bool measuringSight() noexcept;
void eyeDrawn(unsigned side,ID3D11DeviceContext*,ID3D11ShaderResourceView* depth,const Drawn&,const vr::PoseStreams*);
void fault(const char* function,int line,const char* text);

// The add-on, once per finished game frame. Numbers it already counts.
struct Feed {
    bool active{},capturing{},projected{},stage{},asleep{},headActive{},headFailed{},adaptive{},immersive{};
    unsigned mode{},dynamicLevel{},detail{};
    unsigned requestedMiB{},allowedMiB{},activeMiB{};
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
bool takeResume();
// For one simulated session. Zero returns to the settings file.
unsigned sceneryOverride() noexcept;
}
