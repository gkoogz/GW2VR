#pragma once

#include <windows.h>
#include <cstdint>

// The session worker owns XR. In Geometry it can delegate xrWaitFrame
// to one helper and join the request before its next XR call. The test
// thread can poll counters. Reset only once both workers have stopped.
namespace fake {
struct Head {
    float yaw = 0, pitch = 0; // radians about +Y, then local +X
    float x = 0, y = 0, z = 0; // metres in LOCAL space
    bool valid = true;
    float turnSeconds = 0; // positive for a simulated full turn
    float roll = 0; // radians about local +Z after yaw and pitch
};
enum class Layer { Empty, Mono, Stereo, Projection };
struct Frame {
    int token = 0;
    Layer layer = Layer::Empty;
    uint64_t left = 0, right = 0; // GPU image checksums for projection frames
    float lit = 0; // fraction of samples above the dark periphery across both eyes
    float meanDifference = 0, changed = 0; // fractions, measured over the common stereo FOV
    bool alphaBlend = false;
};
struct PoseStats {
    int token = 0;
    int counts[4]{}; // indexed by Layer
    Frame samples[4]{}; // first sample for each nonempty layer
};
// Each request is latched at xrWaitFrame. The token disambiguates a frame
// that was already in flight when the test changed the tracking state.
int setHead(Head head);
// A desktop-streamed game may remain visible without XR input focus.
enum class Display { Hidden, Visible, Focused };
void display(Display state);
void offerAlpha(bool available); // after reset, before instance creation
#ifdef GW2VR_EYE_AUDIT
// Called on the XR worker. Retire after submitting the last complete pair.
void finishAudit();
#endif
float horizontalRay(unsigned eye,float u) noexcept;
float currentYaw();
float currentPitch();
int currentToken(); // Frame thread only after xrWaitFrame
Frame lastFrame();
// A probe asks for a fresh read of BOTH eyes on every projection, even
// if the tracking token did not change. RGB grids live until it returns.
struct EyeSample {const float* rgb; unsigned width,height;};
using ProjectionProbe=void(*)(EyeSample,EyeSample,unsigned) noexcept;
void observeProjection(ProjectionProbe observer) noexcept;
// Optional, test-only read of the original eye before grid filtering.
// The mapped RGBA8 bytes are valid only for this callback.
using PixelProbe=void(*)(unsigned eye,const uint8_t*,unsigned width,unsigned height,unsigned pitch) noexcept;
void observePixels(PixelProbe observer) noexcept;
#ifdef GW2VR_TEST_HANDOFF
// Test-only rendezvous after both swapchain images have been submitted.
void onNextPair(void (*deliver)());
void onNextWait(void (*deliver)());
void onNextBegin(void (*deliver)());
void paceOnEnd(bool enabled);
#endif
PoseStats stats(int token);
void reset(LUID adapter);
#ifdef GW2VR_TEST_RESIZE
void rejectSecondEye(unsigned width);
unsigned matchingCreations();
#endif
int frames();
// The headset software keeps each picture back for so long. And: after so many
// more pictures one is refused (it never comes), 0 for never.
void holdImages(unsigned ms);
void refuseImageAfter(unsigned count);
unsigned imagesTaken();
// Which picture of a chain comes next is the headset software's own business.
// On: always the same one, as from a chain of a single picture.
void repeatImage(bool on);
// The processor's clock in the headset software's time, an optional extension.
// Absent is the default. Seven: the picture is shown seven refreshes from now.
enum class Clock { Absent, Seven, Error, Zero, Over, NoFunction };
void displayClock(Clock kind);
// Milliseconds per refresh, 0 for the usual fast display of the tests.
void refreshEvery(unsigned ms);
int stereoFrames();
int monoFrames();
int projectionFrames();
uint64_t projectionPixels();
int emptyFrames();
bool valid();
unsigned extensionQueries();
bool clean();
}
