#include "SimRun.h"
#include "FakeXR.h"
#include <array>
#include <iomanip>
#include <locale>
#include <mutex>
#include <sstream>

namespace sim {
namespace {
struct Pose {
    const char* name;
    fake::Head head;
};
constexpr float degree = .01745329252f;
constexpr Pose route[]{
    {"Center", {}},
    {"Yaw 15 deg", {15*degree}},
    {"Yaw 30 deg", {30*degree}},
    {"Yaw 60 deg", {60*degree}},
    {"Yaw 90 deg", {90*degree}},
    {"Lean right 15 cm", {0, 0, .15f}},
    {"Lean left 15 cm, pitch up 10 deg", {0, 10*degree, -.15f}},
    {"Center again", {}},
    {"Yaw 180 deg", {180*degree}},
    {"Yaw 270 deg", {270*degree}},
    {"Yaw 360 deg", {360*degree}},
    {"Material center", {}},
    {"Material yaw 15 deg", {15*degree}},
    {"Material lean right 15 cm", {0,0,.15f}},
    {"Material yaw 90 deg", {90*degree}},
    {"Material center again", {}},
    {"Projective texture center", {}},
    {"Material yaw 180 deg", {180*degree}},
    {"Material yaw 270 deg", {270*degree}},
    {"Material yaw 360 deg", {360*degree}},
    {"Lit native center", {}},
    {"Hybrid center", {}},
    {"Material yaw 180 deg and lateral 15 cm", {180*degree,0,.15f}},
    {"Material pitch up 35 deg", {0,35*degree}},
    {"Material pitch down 35 deg", {0,-35*degree}},
    {"Hybrid pitch up 35 deg without sky extension", {0,35*degree}},
    {"Hybrid yaw 40 deg pitch up 18 deg", {40*degree,18*degree}},
    {"Refresh center 1", {}},
    {"Refresh center 2", {}},
    {"Refresh center 3", {}},
    {"Refresh center 4", {}},
    {"Refresh center 5", {}},
    {"Moving scene turn 1", {0,0,0,0,0,true,4.9f}},
    {"Moving scene turn 2", {0,0,0,0,0,true,4.9f}},
    {"Moving scene turn 3", {0,0,0,0,0,true,4.9f}},
    {"Moving scene turn 4", {0,0,0,0,0,true,4.9f}},
    {"Moving scene turn 5", {0,0,0,0,0,true,4.9f}},
#ifdef GW2VR_SIM_WALK
    {"Before walking 0", {0,-9*degree}},
    {"Before walking 90", {90*degree,-9*degree}},
    {"Before walking 180", {180*degree,-9*degree}},
    {"Before walking 270", {270*degree,-9*degree}},
    {"Before walking repeat 0", {0,-9*degree}},
#else
    {"Copy control center", {}},
    {"Copy control yaw 40", {40*degree}},
    {"Copy control yaw 90", {90*degree}},
    {"Copy control rear", {180*degree}},
    {"Copy control lean", {0,0,.15f}},
#endif
#ifdef GW2VR_SIM_WALK
    {"Walking sweep 1", {0,-9*degree,0,0,0,true,3.30f}},
    {"Walking sweep 2", {0,-9*degree,0,0,0,true,3.30f}},
    {"Walking sweep 3", {0,-9*degree,0,0,0,true,3.30f}},
    {"Walking sweep 4", {0,-9*degree,0,0,0,true,3.30f}},
    {"Walking sweep 5", {0,-9*degree,0,0,0,true,3.30f}},
    {"Walking sweep 6", {0,-9*degree,0,0,0,true,4.80f}},
    {"Walking sweep 7", {0,-9*degree,0,0,0,true,4.80f}},
    {"Walking sweep 8", {0,-9*degree,0,0,0,true,4.80f}},
    {"Walking sweep 9", {0,-9*degree,0,0,0,true,4.80f}},
    {"Walking sweep 10", {0,-9*degree,0,0,0,true,4.80f}},
    {"Walking settle",{}},
    {"Single 0",{0*degree}},
    {"Single 90",{90*degree}},
    {"Single 180",{180*degree}},
    {"Single 270",{270*degree}},
    {"History 0",{0*degree}},
    {"History 90",{90*degree}},
    {"History 180",{180*degree}},
    {"History 270",{270*degree}},
    {"Single close 0",{0*degree,-9*degree}},
    {"Single close 90",{90*degree,-9*degree}},
    {"Single close 180",{180*degree,-9*degree}},
    {"Single close 270",{270*degree,-9*degree}},
    {"History close 0",{0*degree,-9*degree}},
    {"History close 30",{30*degree,-9*degree}},
    {"History close 60",{60*degree,-9*degree}},
    {"History close 90",{90*degree,-9*degree}},
    {"History close 120",{120*degree,-9*degree}},
    {"History close 150",{150*degree,-9*degree}},
    {"History close 180",{180*degree,-9*degree}},
    {"History close 210",{210*degree,-9*degree}},
    {"History close 240",{240*degree,-9*degree}},
    {"History close 270",{270*degree,-9*degree}},
    {"History close 300",{300*degree,-9*degree}},
    {"History close 330",{330*degree,-9*degree}},
    {"Close repeat 0",{0*degree,-9*degree}},
#endif
#if defined(GW2VR_SIM_PAN) || defined(GW2VR_SIM_COMPARE)
    {"Sweep yaw 270", {270*degree}},
    {"Sweep yaw 180", {180*degree}},
    {"Sweep yaw 90", {90*degree}},
    {"Sweep yaw 40", {40*degree}},
    {"Sweep center", {}},
    {"Sweep yaw 320", {320*degree}},
    {"Sweep yaw 135", {135*degree}},
    {"Sweep yaw 225", {225*degree}},
    {"No atmosphere yaw 270", {270*degree}},
    {"No atmosphere yaw 180", {180*degree}},
    {"No atmosphere yaw 320", {320*degree}},
    {"Baseline continuous turn 1", {0,0,0,0,0,true,4.90f}},
    {"Baseline continuous turn 2", {0,0,0,0,0,true,4.90f}},
    {"Baseline continuous turn 3", {0,0,0,0,0,true,4.90f}},
    {"Baseline continuous turn 4", {0,0,0,0,0,true,4.90f}},
    {"Baseline continuous turn 5", {0,0,0,0,0,true,4.90f}},
    {"Optimized continuous turn 1", {0,0,0,0,0,true,4.89f}},
    {"Optimized continuous turn 2", {0,0,0,0,0,true,4.89f}},
    {"Optimized continuous turn 3", {0,0,0,0,0,true,4.89f}},
    {"Optimized continuous turn 4", {0,0,0,0,0,true,4.89f}},
    {"Optimized continuous turn 5", {0,0,0,0,0,true,4.89f}},
    {"Base forward",{}},
    {"Base 90",{90*degree}},
    {"Base rear",{180*degree}},
    {"Base 270",{270*degree}},
    {"Orbit 0",{0*degree}},
    {"Orbit 30",{30*degree}},
    {"Orbit 60",{60*degree}},
    {"Orbit 90",{90*degree}},
    {"Orbit 120",{120*degree}},
    {"Orbit 150",{150*degree}},
    {"Orbit 180",{180*degree}},
    {"Orbit 210",{210*degree}},
    {"Orbit 240",{240*degree}},
    {"Orbit 270",{270*degree}},
    {"Orbit 300",{300*degree}},
    {"Orbit 330",{330*degree}},
    {"Orbit 360",{360*degree}},
    {"Material only 0",{}},
    {"Material extra 0",{}},
    {"Material only 270",{270*degree}},
    {"Material extra 270",{270*degree}},
    {"Closer orbit 0",{0*degree}},
    {"Closer orbit 30",{30*degree}},
    {"Closer orbit 60",{60*degree}},
    {"Closer orbit 90",{90*degree}},
    {"Closer orbit 120",{120*degree}},
    {"Closer orbit 150",{150*degree}},
    {"Closer orbit 180",{180*degree}},
    {"Closer orbit 210",{210*degree}},
    {"Closer orbit 240",{240*degree}},
    {"Closer orbit 270",{270*degree}},
    {"Closer orbit 300",{300*degree}},
    {"Closer orbit 330",{330*degree}},
    {"Closer orbit 360",{360*degree}},
    {"Live panorama 1",{0,0,0,0,0,true,4.9f}},
    {"Live panorama 2",{0,0,0,0,0,true,4.9f}},
    {"Live panorama 3",{0,0,0,0,0,true,4.9f}},
    {"Live panorama 4",{0,0,0,0,0,true,4.9f}},
    {"Live panorama 5",{0,0,0,0,0,true,4.9f}},
    {"Updated front",{}},
    {"Updated side",{90*degree}},
    {"Updated rear",{180*degree}},
    {"Updated other side",{270*degree}},
#endif
};
#if defined(GW2VR_SIM_PAN) || defined(GW2VR_SIM_COMPARE)
static_assert(std::size(route)==11+refreshPose+15+64);
#elif defined(GW2VR_SIM_WALK)
static_assert(std::size(route)==42+11+25);
#else
static_assert(std::size(route)==11+refreshPose+15);
#endif
size_t steps=8;
constexpr ULONGLONG holdMs = 1000;
std::mutex lock;
ULONGLONG started{};
std::array<int, std::size(route)> tokens{};
std::array<float, std::size(route)> coverage{};
bool finished{};
unsigned actualPan=panSeconds;
#ifdef GW2VR_SIM_WALK
ULONGLONG walkStart{};
#endif

void metrics(std::ostream& out, const fake::Frame& f) {
    out << "lit " << f.lit*100 << '%';
    if (f.layer != fake::Layer::Mono)
        out << ", eye delta " << f.meanDifference*100 << "%, changed " << f.changed*100 << '%';
}
} // namespace

int probePose() {
    std::lock_guard guard(lock);
    const int token=fake::currentToken();
    for(size_t i=11;i<steps;++i) if(tokens[i] && tokens[i]==token) return int(i)-11;
    return -1;
}
void start(LUID adapter,bool live) {
    std::lock_guard guard(lock);
    steps=live?std::size(route):8;
    fake::reset(adapter);
    tokens = {};
    coverage.fill(-1.f);
    tokens[0] = fake::setHead(route[0].head);
    started = 0;
#ifdef GW2VR_SIM_WALK
    walkStart=0;
#endif
    actualPan=panSeconds;
    finished = false;
}

unsigned panDuration() {std::lock_guard guard(lock);return actualPan;}
void finishPan() {
    std::lock_guard guard(lock);
    if(started && !finished) {
        const auto t=(GetTickCount64()-started)/holdMs;
        if(t>=42+compareSeconds) actualPan=std::min(actualPan,unsigned(t-42-compareSeconds)+1);
    }
}
#ifdef GW2VR_SIM_WALK
void beginWalk() {
    std::lock_guard guard(lock);
    if(!walkStart) walkStart=GetTickCount64();
}
#endif
void step(float projectedCoverage) {
    std::lock_guard guard(lock);
    if (!tokens[0] || finished) return;
    // The live diagnostic holds its neutral pose while the scene settles.
    // Use the first step as the origin of the eight measured pose intervals.
    if (started == 0) {
        started = GetTickCount64();
        tokens[0] = fake::setHead(route[0].head);
    }
    auto index = (GetTickCount64() - started) / holdMs;
#ifdef GW2VR_SIM_FASTWALK
    // Preserve IDs. Allow fifteen seconds for private calibration, then
    // collect poses 26..30 before waiting for real avatar displacement.
    if(steps>8) index=index<15?27:22+index;
#endif
#ifdef GW2VR_SIM_WALK
    if(steps>8 && index>=42) {
        if(!walkStart && fake::valid()) return;
        if(walkStart) index=42+(GetTickCount64()-walkStart)/holdMs;
    }
#endif
#if defined(GW2VR_SIM_PAN) || defined(GW2VR_SIM_COMPARE)
    if(steps>8 && index>=42) {
        const auto wait=compareSeconds
#ifdef GW2VR_SIM_PAN
            +actualPan
#endif
            ;
        if(index<42+wait && fake::valid()) return;
        index-=wait;
    }
#endif
#ifdef GW2VR_SIM_MIRROR
    // Leave the comparison visible for ten extra seconds, after measurement.
    if(steps>8 && index>=steps && index<steps+10 && fake::valid()) return;
#endif
    if (index >= steps || !fake::valid()) {
        finished = true;
        return;
    }
    // A stalled game can skip a pose. Never attribute a late frame to the
    // next pose or play back missed movements in a burst.
    if (!tokens[index]) tokens[index] = fake::setHead(route[index].head);
    // Only inspect the latter half of a pose, once a matching projection
    // has been delivered. This is a lens estimate, independent of brightness.
    if (projectedCoverage >= 0.f && (GetTickCount64()-started)%holdMs >= holdMs/2 &&
        fake::stats(tokens[index]).counts[3] >= 2) coverage[index] = projectedCoverage;
}

bool complete() {
    std::lock_guard guard(lock);
    return finished;
}

std::string summary() {
    std::lock_guard guard(lock);
    if (!tokens[0]) return "Simulation idle";
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(2);
    out << "Simulated headset  |  " << (finished ? "finished" : "running")
        << "  |  XR validation " << (fake::valid() ? "OK" : "failed")
        << "\nFrames " << fake::frames() << "  projection " << fake::projectionFrames()
        << "  mono quad " << fake::monoFrames() << "  stereo quads " << fake::stereoFrames()
        << "  empty " << fake::emptyFrames();
    for (size_t i = 0; i < steps; ++i) {
#ifdef GW2VR_SIM_FASTWALK
        if(steps>8 && i>0 && i<37 && i!=27) continue;
#endif
        if (!tokens[i] && !finished) continue;
        out << '\n' << route[i].name << "  ";
        const auto stats = fake::stats(tokens[i]);
        if (!tokens[i] || !stats.token) {
            out << "no frames";
            continue;
        }
        constexpr const char* labels[] = {"empty", "mono quad", "stereo quads", "projection"};
        for (int k = 0; k < 4; ++k) {
            if (!stats.counts[k]) continue;
            out << labels[k] << ' ' << stats.counts[k] << ' ';
            if (k && !route[i].head.turnSeconds) {
                metrics(out, stats.samples[k]);
                if (k == 3 && coverage[i] >= 0.f)
                    out << ", lens overlap " << coverage[i]*100.f << '%';
                out << ' ';
            }
        }
    }
    if(steps>8) out<<"\nMaterial and projective texture poses use the captured batch only. Missing draws clear to black.";
    out << "\nTotals include initial neutral hold. Pose rows cover the measured sequence."
        << "\nFirst image per pose and mode, 48 x 32 samples. Lit means green above 80/255."
        << "\nEye delta is mean absolute RGB difference. Changed means any channel differs by more than 8/255."
        << "\nProjection samples match directions within the shared field of view.";
    return out.str();
}
} // namespace sim
