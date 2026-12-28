// Test-only Nexus host for a bounded, local headset simulation.
// WALK diagnostics expose an attended forward press in Lion's Arch.
// Optional FASTWALK positioning requires one click per bounded move.
// FASTWALK includes an attended, bounded in-game free-look probe and
// a separate optional XR sweep after measured two-axis calibration.
#include "Session.h"
#include "CaptureStorage.h"
#include "Survey.h"
#include "SimRun.h"
#include "PipelineStats.h"
#include "DrawSurvey.h"
#include "MumbleCamera.h"
#include "ViewWatch.h"
#include "ProbeEyes.h"
#include "OrbitCapture.h"
#if defined(GW2VR_SIM_PAN) || defined(GW2VR_SIM_WALK)
#include "imgui.h"
#endif
#include "../src/host/Abi.h"
#ifdef GW2VR_SIM_FASTWALK
#include "TurnTrial.h"
#endif
#include "good_render.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <system_error>

namespace {
using namespace vr;
constexpr char title[] = "GW2 VR Simulator";
enum class Phase { Waiting, Running, Stopping, Done };

struct Run {
    drawsurvey::Graphics graphicsOwner;
    AddonAPI_t* api{};
    good_render::Link link{};
    good_render::Slot* slot{};
    std::filesystem::path file;
    Session xr;
    Survey survey;
    ViewWatch watch;
    PipelineStats stats;
    MumbleCamera calibration;
    unsigned posts = 0;
    bool initialized = false;
    Phase phase = Phase::Waiting;
    ULONGLONG entered = 0, nextCheck = 0;
    unsigned worlds = 0, withDepth = 0;
    unsigned remembered = 0, stabilized = 0;
    ULONGLONG settle = 0;
    ULONGLONG nextRefresh = 0;
    unsigned floorRequests{},fastRequests{};
    unsigned baselineRequests{},throughputRequests{},controlRequests{};
    std::string error;
#ifdef GW2VR_SIM_PAN
    OrbitGate sweep;
    good_render::Camera current{};
    ULONGLONG lastObserved{},lastNote{},requestedAt{},allAt{};
    bool panelReady{},panDone{};
    unsigned retainedRequests{};
    bool frontAllowed(ULONGLONG now) const {
        if(!panDone || sweep.views()<2 || now-lastObserved>180 || !nearStart(sweep.origin,current)) return false;
        const auto start=settle+97000+1000*(sim::compareSeconds+sim::panDuration());
        return now>=start && now<start+4700;
    }
    unsigned waiting{};
    static constexpr unsigned panStart=42000+sim::compareSeconds*1000;
    void pan(ULONGLONG now) {
        const auto elapsed=now-settle-panStart;
        if(panDone) return;
        if(elapsed>=sim::panSeconds*1000 || (allAt && now>=allAt+4500)) {
            panDone=true;sim::finishPan();return;
        }
        if(now-lastObserved>160 || (!sweep.saved && !sweep.begin(current))) return;
        const bool stable=sweep.observe(current,now);
        if(waiting) {
            const bool done=(orbit.finished&waiting) || !(orbit.submitted&waiting) || now-requestedAt>6500;
            if(done && ((orbit.colors|orbit.meshes)&waiting)) {
                sweep.saved|=waiting;
                waiting=0;
                if(sweep.views()==4) allAt=now;
            } else if(now-requestedAt>8000) {waiting=0;sweep.since=0;}
        } else if(stable && elapsed+8000<sim::panSeconds*1000) {
            waiting=1u<<sweep.sector;
            requestedAt=now;
            if(drawsurvey::refresh(true)) {
                drawsurvey::graphics().batch.controlOnProducer=false;
                orbit.submitted.fetch_or(waiting);
            }
            orbit.requested.fetch_or(waiting);
        }
        if(now-lastNote>=1000) {
            lastNote=now;
            std::ostringstream status;
            status<<"Pan | seconds "<<elapsed/1000<<" | yaw "<<sweep.yaw
                  <<" | offset "<<sweep.offset<<" | distance "<<sweep.distance<<" | views "<<sweep.views()
                  <<" | mask "<<sweep.saved<<" | mesh "<<orbit.meshes.load()<<" | lighting "<<orbit.colors.load();
            write(status.str());
        }
    }
    void panel() {
        if(phase!=Phase::Running) return;
        const auto now=GetTickCount64();
        const bool steady=now<settle+panStart;
        const bool complete=panDone || sweep.views()==4;
        const auto& io=ImGui::GetIO();
        const ImVec4 teal{.34f,.96f,.80f,1}, gold{1,.82f,.38f,1};
        ImGui::SetNextWindowPos({io.DisplaySize.x*.5f,io.DisplaySize.y*.10f},ImGuiCond_Always,{.5f,0});
        ImGui::SetNextWindowBgAlpha(.93f);
        if(ImGui::Begin("GW2 VR sweep###GW2VRPan",nullptr,ImGuiWindowFlags_NoDecoration|
                ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoInputs|ImGuiWindowFlags_NoSavedSettings|
                ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoNav)) {
            ImGui::SetWindowFontScale(1.24f);
            if(steady) {
                ImGui::TextColored(gold,"GW2 VR    /    KEEP STILL    /    %u s",unsigned((settle+panStart-now+999)/1000));
                ImGui::TextUnformatted("Measuring stereo timing. Wait for PAN NOW.");
            } else if(complete) {
                ImGui::TextColored(teal,"GW2 VR    /    CAPTURE FINISHED    /    %u views",sweep.views());
                ImGui::Text("Return to 0 deg for live updates. Camera   %03.0f deg",orbitYaw(sweep.origin,current));
                ImGui::TextUnformatted("Keep the game camera still once you are back at 0.");
            } else {
                ImGui::TextColored(waiting?gold:teal,waiting?"GW2 VR    /    HOLD STILL    /    Saving view":"GW2 VR    /    PAN NOW    /    Right-drag horizontally");
                ImGui::Text("Camera   %03.0f deg       Saved   %u / 4       %u s left",sweep.yaw,sweep.views(),
                    unsigned((std::max<ULONGLONG>(settle+panStart+sim::panSeconds*1000,now)-now+999)/1000));
                for(unsigned i=0;i<4;++i) {
                    if(i) ImGui::SameLine(0,20);
                    const bool saved=(sweep.saved&(1u<<i))!=0;
                    ImGui::TextColored(saved?teal:gold,"%3u  %s",90*i,saved?"OK":"--");
                }
                ImGui::TextUnformatted("Pause near each missing heading until it says OK.");
                if(sweep.distance>42) ImGui::TextColored(gold,"Camera moved too far. Return to the starting spot.");
            }
        }
        ImGui::End();
    }
#endif

#ifdef GW2VR_SIM_WALK
    bool panelReady{},haveStart{},armed{},invoked{};
    unsigned sampled{};
    // Read only the movement and UI state used by this test, via the public
    // Nexus Mumble link. Never record absolute coordinates or identity.
    struct Avatar {
        float xyz[3]{};
        uint32_t map{},ui{},tick{},pid{};
        uint8_t mount{};
        bool read(AddonAPI_t* host) noexcept {
            auto* m=host->DataLink_Get?static_cast<const std::byte*>(host->DataLink_Get(DL_MUMBLE_LINK)):nullptr;
            if(!m) return false;
            constexpr size_t context=1108; // Win64 Mumble::Data::Context
            std::memcpy(&tick,m+4,4);
            std::memcpy(xyz,m+8,12);
            std::memcpy(&map,m+context+28,4);
            std::memcpy(&ui,m+context+48,4);
            std::memcpy(&pid,m+context+80,4);
            std::memcpy(&mount,m+context+84,1);
            return tick && pid==GetCurrentProcessId() && map==50 &&
                std::isfinite(xyz[0]) && std::isfinite(xyz[1]) && std::isfinite(xyz[2]);
        }
        float moved(const Avatar& b) const noexcept {
            return std::hypot(xyz[0]-b.xyz[0],xyz[1]-b.xyz[1],xyz[2]-b.xyz[2]);
        }
    } startAvatar;
    bool safe(Avatar& avatar) const {
        const auto* l=api->DataLink_Get?static_cast<const NexusLinkData_t*>(api->DataLink_Get(DL_NEXUS_LINK)):nullptr;
        const auto& io=ImGui::GetIO();
        return l && l->IsGameplay && avatar.read(api) && !avatar.mount &&
               (avatar.ui & (1u|8u|16u|32u|64u))==8u && // focused, no map/chat/competitive/combat
               !io.WantTextInput && !io.KeyCtrl && !io.KeyShift && !io.KeyAlt && !io.KeySuper;
    }
    good_render::Camera current{},origin{};
    ULONGLONG lastObserved{},lastNote{},walkAt{},nextWalk{};
    float distance{},peak{},yawPeak{},cameraPeak{};
    unsigned walkRequests{},firstHalf{};
#ifdef GW2VR_SIM_FASTWALK
    // The first 14.5 s allow for initial imports. After that SimRun needs
    // 1 s neutral rendering, 5 s of anchor samples, and a short drain.
    static constexpr unsigned walkCue=20400;
    Avatar firstPosition{};
    float positionDelta{};
    ULONGLONG positionLock{};
    unsigned positionActions{},warmRequests{};
    CameraRelay relay;
    TurnTrial trial;
    CameraProbe& probe=relay.probe;
    bool followSweep{},stationaryTrial{};
    bool positioning(const NexusLinkData_t& nexus,const Avatar& avatar,ULONGLONG now) {
        if(!firstPosition.tick) firstPosition=avatar;
        positionDelta=avatar.moved(firstPosition);
        ImGui::Text("From first position   %.2f m",positionDelta);
        if(now<positionLock || nexus.IsMoving) {
            ImGui::TextUnformatted("Wait until movement has stopped.");
            return true;
        }
        if(probe.running || probe.down) {
            ImGui::TextUnformatted("Measuring camera response. Hold still.");
            if(ImGui::Button("Cancel camera test")) probe.stop(api,"Cancelled");
            return true;
        }
        if(ImGui::Button("Test free look (2 s)",{285,37})) {followSweep=false;probe.begin(now);return true;}
        ImGui::SameLine();
        if(ImGui::Button("Test RMB",{153,37})) {followSweep=false;probe.begin(now,true);return true;}
        ImGui::Text("%.48s",probe.summary);
        if(probe.passed) ImGui::Checkbox("Steer camera for recorded turn",&followSweep);
        if(!api->GameBinds_IsBound || !api->GameBinds_InvokeAsync) return false;
        ImGui::TextUnformatted("Check the path. One move per click, in seconds.");
        for(const auto bind:{GB_MoveBackward,GB_MoveForward}) {
            ImGui::TextUnformatted(bind==GB_MoveBackward?"Backward":"Forward");
            if(!api->GameBinds_IsBound(bind)) continue;
            ImGui::PushID(int(bind));
            for(int ms:{100,500,1000,2400,3200,4000}) {
                ImGui::SameLine(ms==100?115.f:0.f);
                // One attended backstep retraces the measured 37.73 m plaza route.
                if(bind==GB_MoveBackward && ms==4000 && positionActions==0) ms=14150;
                char label[12]{};
                std::snprintf(label,sizeof(label),"%d.%d",ms/1000,(ms%1000)/100);
                if(ImGui::Button(label,{54,33})) {
                    positionLock=now+ULONGLONG(ms)+900;
                    ++positionActions;
                    api->GameBinds_InvokeAsync(bind,ms);
                    ImGui::PopID();
                    return true;
                }
            }
            ImGui::PopID();
        }
        ImGui::Spacing();
        return false;
    }
#else
    static constexpr unsigned walkCue=42400;
#endif
    static constexpr unsigned holdMs=3800;
    void samplePasses(ULONGLONG now,IDXGISwapChain* swap) {
        if(!swap || now<settle || sampled>=6) return;
        const auto start=sampled<2?settle:walkAt;
#ifdef GW2VR_SIM_FASTWALK
        constexpr unsigned due[]={800,3800,1000,2000,3000,4000};
#else
        constexpr unsigned due[]={16000,34000,1000,2000,3000,4000};
#endif
        if(start && now>=start+due[sampled]) {
            passcensus::resample(swap);
            ++sampled;
        }
    }
    void walk(ULONGLONG now) {
        if(now<settle+walkCue || !drawsurvey::installed) return;
        Avatar avatar;
        const bool tracked=avatar.read(api);
        if(!haveStart && now-lastObserved<200 && tracked) {
            origin=current;startAvatar=avatar;haveStart=true;
        }
        CameraDelta delta{};
        if(haveStart && tracked && (!walkAt || now-walkAt<10000)) {
            distance=avatar.moved(startAvatar);
            peak=std::max(peak,distance);
            if(relativeCamera(origin,current,delta))
                cameraPeak=std::max(cameraPeak,std::hypot(delta.translation[0],delta.translation[1],delta.translation[2]));
            const float yaw=orbitYaw(origin,current);
            if(yaw>=0) yawPeak=std::max(yawPeak,std::abs(std::remainder(yaw,360.f)));
        }
        if(!walkAt && (distance>=.30f
#ifdef GW2VR_SIM_FASTWALK
            || (stationaryTrial && (!followSweep || relay.started))
#endif
            )) {
            walkAt=now;
            sim::beginWalk();
        }
#ifdef GW2VR_SIM_FASTWALK
        if(relay.armed || probe.down) {
            if(walkAt && now-walkAt>=9700) relay.stop(api,"Trial finished");
            auto stamp=simViewStamp.load();
            relay.update(api,haveStart && (!walkAt || now-walkAt<10800) && lastObserved && now-lastObserved<150,
                simViewAnchor.load(),stamp && now>=stamp ? double(now-stamp) : 999.,10600);
        }
#endif
        const auto elapsed=walkAt ? now-walkAt : 0;
#ifdef GW2VR_SIM_FASTWALK
        if(trial.active) {
            uint32_t id{};
            auto* swap=static_cast<IDXGISwapChain*>(api->SwapChain);
            DXGI_SWAP_CHAIN_DESC desc{};
            const bool live=swap && SUCCEEDED(swap->GetDesc(&desc)) && desc.OutputWindow &&
                GetForegroundWindow()==desc.OutputWindow && now-lastObserved<180 && tracked &&
                distance<.25f && CameraRelay::safe(api,id) && id==50;
            trial.tick(api,now,live,simViewStamp.load());
        }
#endif
        streamTransferEnabled=blockTransferEnabled=true;
        // Sample only slowly while awaiting the player, then continuously.
        if(elapsed<9700 && (walkAt || now>=nextWalk) && drawsurvey::refresh()) {
            ++walkRequests;
            if(walkAt && elapsed<5000) ++firstHalf;
            nextWalk=now+(walkAt ? 0u : 850u);
        }
        if(now-lastNote>=(walkAt ? 1000 : 3000) && elapsed<11500) {
            lastNote=now;
            std::ostringstream status;
            status<<(walkAt ? "Walking" : "Walk now")<<" | ms "<<elapsed<<" | moved m "<<distance
                  <<" | input "<<invoked<<" | map "<<avatar.map<<" | ui "<<avatar.ui<<" | mount "<<unsigned(avatar.mount)
                  <<" | peak m "<<peak<<" | max yaw "<<yawPeak<<" | requests "<<walkRequests;
            write(status.str());
        }
    }
    void panel() {
        if(phase!=Phase::Running && phase!=Phase::Waiting) return;
        auto* nexus=api->DataLink_Get?static_cast<NexusLinkData_t*>(api->DataLink_Get(DL_NEXUS_LINK)):nullptr;
        if(!nexus || !nexus->IsGameplay) return;
        const auto now=GetTickCount64();
        const auto& io=ImGui::GetIO();
        ImGui::SetNextWindowPos({io.DisplaySize.x*.5f,io.DisplaySize.y*.10f},ImGuiCond_Always,{.5f,0});
        ImGui::SetNextWindowBgAlpha(.94f);
        if(ImGui::Begin("GW2 VR walk###GW2VRWalk",nullptr,ImGuiWindowFlags_NoDecoration|
             ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoSavedSettings|
             ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoNav)) {
            const ImVec4 teal{.34f,.96f,.80f,1},gold{1,.82f,.38f,1};
            ImGui::SetWindowFontScale(1.24f);
            Avatar avatar;
            const bool enabled=safe(avatar);
            if(phase==Phase::Waiting) {
                ImGui::TextColored(teal,"GW2 VR    /    LION'S ARCH    /    SIMULATOR");
                ImGui::TextUnformatted("Face a clear path. Zoom out before starting.");
                if(!enabled) ImGui::Text("Waiting for focused gameplay on foot. Map %u   UI %u",avatar.map,avatar.ui);
#ifdef GW2VR_SIM_FASTWALK
                else if(!armed && positioning(*nexus,avatar,now)) { /* Keep Start hidden during a move. */ }
#endif
                else if(!armed && ImGui::Button("Start stationary capture",{290,38})) armed=true;
                else if(armed) ImGui::TextUnformatted("Starting...");
            } else if(now<settle+walkCue) {
                ImGui::TextColored(gold,"GW2 VR    /    KEEP STILL    /    %u s",unsigned((settle+walkCue-now+999)/1000));
                ImGui::TextUnformatted("Wait for WALK NOW. Keep camera and zoom steady.");
            } else if(!walkAt) {
                ImGui::TextColored(teal,"GW2 VR    /    WALK NOW    /    CHECK PATH");
                if(!invoked && haveStart && enabled && now-lastObserved<200 &&
                   api->GameBinds_IsBound && api->GameBinds_InvokeAsync && api->GameBinds_IsBound(GB_MoveForward)) {
                    if(ImGui::Button("Move forward once (3.8 s)",{300,38})) {
                        invoked=true;
#ifdef GW2VR_SIM_FASTWALK
                        if(followSweep) relay.arm(now,avatar.map);
#endif
                        api->GameBinds_InvokeAsync(GB_MoveForward,holdMs);
                    }
#ifdef GW2VR_SIM_FASTWALK
                    if(!invoked && followSweep && ImGui::Button("Turn in place with headset",{330,38})) {
                        stationaryTrial=true;
                        relay.arm(now,avatar.map);
                    }
                    if(!invoked && !followSweep && trial.available(api) &&
                       ImGui::Button("Track headset by turning character (10 s)",{416,38})) {
                        stationaryTrial=true;
                        trial.begin(api,now);
                        if(trial.active && std::abs(CameraReading::delta(simViewAnchor.load(),trial.initial.yaw))>.15f)
                            trial.stop(api,"Observer mismatch");
                    }
#endif
                } else ImGui::TextUnformatted(invoked?"Forward action requested. Waiting for motion.":"Waiting for movement on foot.");
                ImGui::TextUnformatted("Or walk forward for 4 s. Keep the camera steady.");
#ifdef GW2VR_SIM_FASTWALK
            } else if(stationaryTrial) {
                ImGui::TextColored(teal,"STATIONARY HEADSET TEST    /    %s",followSweep?relay.reason:trial.state);
                ImGui::Text("Head %.0f     Camera %.0f     Character %.0f",trial.total*trial.deg,trial.observed*trial.deg,trial.body*trial.deg);
                ImGui::TextUnformatted("Recording both eyes. Esc stops camera control.");
#endif
            } else if(now-walkAt<3800) {
                ImGui::TextColored(teal,"GW2 VR    /    RECORDING    /    %.1f m",distance);
                ImGui::TextUnformatted("Keep the camera steady.");
            } else {
                ImGui::TextColored(gold,"GW2 VR    /    STOP WALKING    /    %.1f m",peak);
                ImGui::TextUnformatted("Recording left and right views. Hold still.");
            }
        }
        ImGui::End();
    }
#endif
    void write(const std::string& message) const noexcept {
        try {
            if (!file.empty()) std::ofstream(file, std::ios::trunc) << message << '\n';
            if (api->Log) api->Log(LOGL_INFO, title, message.c_str());
        } catch (...) {}
    }
    void fail(const char* reason) {
#ifdef GW2VR_SIM_FASTWALK
        relay.stop(api,reason);
        trial.stop(api,reason);
#endif
        passcensus::stop();
        drawsurvey::stop();
        xr.requestStop();
        xr.bridge.discardWorld();
        stats.cancel();
        error = reason;
        phase = Phase::Stopping;
    }
    void finish() {
        drawsurvey::stop();
        xr.join();
        stats.cancel();
        phase = Phase::Done;
        auto state = xr.status();
        std::ostringstream report;
        if (state.error || !error.empty() || !sim::complete())
            report << "Stopped early | " << error;
        else report << "Completed";
        report << " | " << state.message << "\n" << survey.report()
            << "\nWorld callbacks " << worlds << " | with camera and depth " << withDepth
            << " | game frames copied " << xr.bridge.copied.load() << " | skipped " << xr.bridge.skipped.load()
            << "\nOutput " << state.width << 'x' << state.height
            << " | last projected coverage estimate " << state.coverage * 100.f << "%\n"
            << "Peak remembered views " << remembered << " | game posts with heading lock " << stabilized << "\n"
            << "Refresh requests | 80 ms minimum " << baselineRequests << " | pipelined " << throughputRequests << " | alternating " << controlRequests << " | transfer control 1 | sustained CPU "<<floorRequests<<" | sustained GPU "<<fastRequests<<"\n"
            << sim::summary() << "\n" << stats.report() << "\n" << calibration.report()
            << "\n" << watch.report() << "\n" << passcensus::report() << "\n" << drawsurvey::report()
            << "\n" << probeResults;
#ifdef GW2VR_SIM_PAN
        report<<"\nRetained requests "<<retainedRequests;
        report<<"\nPan views "<<sweep.views()<<" | mesh mask "<<orbit.meshes.load()
              <<" | color mask "<<orbit.colors.load()<<" | submitted "<<orbit.submitted.load();
#endif
#ifdef GW2VR_SIM_WALK
#ifdef GW2VR_SIM_FASTWALK
        report<<"\nShort warmup | positioning clicks "<<positionActions
              <<" | pre-start displacement m "<<positionDelta<<" | warm requests "<<warmRequests;
#endif
        report<<"\nWalk result | peak m "<<peak<<" | final m "<<distance<<" | max yaw "<<yawPeak
              <<" | camera peak m "<<cameraPeak<<" | forward request "<<invoked<<" | map "<<startAvatar.map
              <<" | requests "<<walkRequests<<" | first five seconds "<<firstHalf
              <<" | reverse bound "<<(api->GameBinds_IsBound && api->GameBinds_IsBound(GB_CameraReverse));
#endif
#ifdef GW2VR_SIM_FASTWALK
        report<<trial.report()<<"\nFree look | "<<probe.summary
              <<"\nHead steering | requested "<<followSweep<<" | stationary "<<stationaryTrial
              <<" | "<<relay.reason<<" | samples "<<relay.drive.samples<<" | commands "<<relay.drive.commands
              <<" | max tracking error deg "<<relay.drive.maxError*probe.deg<<" | body drift deg "<<relay.drift*probe.deg;
#endif
        takeBatch();
        drawsurvey::release();
        xr.bridge.reset();
        write(report.str());
    }
    void tick() {
        auto* swap = static_cast<IDXGISwapChain*>(api->SwapChain);
        if (swap && !initialized) {
            initialized = true;
            captureOverlays=true;
            drawsurvey::load(api);
            passcensus::load(api);
        }
        if (phase == Phase::Stopping) {
            if (!xr.active()) finish();
            return;
        }
        const auto now = GetTickCount64();
        if (phase == Phase::Done) return;
        if (phase == Phase::Waiting) {
#ifdef GW2VR_SIM_FASTWALK
            if(probe.running || probe.down) {
                Avatar a;
                const auto* info=static_cast<NexusLinkData_t*>(api->DataLink_Get(DL_NEXUS_LINK));
                const bool active=probe.running;
                uint32_t id{};
                probe.tick(api,now,!armed && safe(a) && info && !info->IsMoving && CameraRelay::safe(api,id,true));
                if(active && !probe.running) write(probe.summary);
                return;
            }
#endif
            if (now < nextCheck) return;
            nextCheck = now + 250;
            auto linkData = api->DataLink_Get ?
                static_cast<NexusLinkData_t*>(api->DataLink_Get(DL_NEXUS_LINK)) : nullptr;
            if (!linkData || !linkData->IsGameplay || !swap) { entered = 0; return; }
            if (!entered) entered = now;
            if (now - entered < 2000) return;
#ifdef GW2VR_SIM_WALK
            // SimHost has no game hooks or Mumble and runs the short XR
            // protocol check without any input. Only await the live run.
            if(drawsurvey::installed && !armed) return;
#endif
            ComPtr<ID3D11Device> owner;
            check(swap->GetDevice(IID_PPV_ARGS(&owner)), "Swapchain device");
            const auto id = adapterId(owner.Get());
            Settings settings;
            settings.immersive = true;
            settings.lockHeading = settings.surround = true;
            settings.renderScale = 1.f;
            settings.hud = settings.cursor = false;
            phase = Phase::Running;
            sim::start(id,drawsurvey::installed);
            watch.start(now);
            settle=now+(drawsurvey::installed?5500:0);
            xr.start(id, settings);
            calibration.sample(api,swap);
            survey.arm();
            stats.begin(swap);
            write("Running | Nexus IsGameplay=true | initial stationary heading");
            return;
        }
        passcensus::stop();
        stats.post();
        if(watch.active()) watch.post(now);
        // Count indexed calls on the replay frame, separately from the GPU counters.
        if (++posts == 4 && swap) {
            ComPtr<ID3D11Device> owner;
            if(SUCCEEDED(swap->GetDevice(IID_PPV_ARGS(&owner)))) {
                drawsurvey::start(owner.Get(),swap);
                passcensus::start(swap);
            }
        }
#ifdef GW2VR_SIM_FASTWALK
        // Do not let any late control/timing windows modify a frozen replay.
        if(now>=settle && now<settle+walkCue && now>=nextRefresh && drawsurvey::refresh()) {
            ++warmRequests;
            nextRefresh=now+100;
        }
#else
        // Keep the first frame frozen through the control and turn tests.
        // Match the prior 4.7 second window, then measure throughput with
        // no minimum period. Leave 300 ms to drain after each window.
        if(now>=settle+sim::baselineMs && now<settle+sim::baselineMs+4700 &&
           now>=nextRefresh && drawsurvey::refresh()) {
            ++baselineRequests;
            nextRefresh=now+80;
        } else if(now>=settle+sim::maximumMs && now<settle+sim::maximumMs+4700 &&
                  drawsurvey::refresh()) ++throughputRequests;
        else if(now>=settle+sim::controlMs && now<settle+sim::controlMs+4700 &&
                now>=nextRefresh) {
            // The copy worker stays enabled. Compare both GPU transfers
            // against ordinary staging in alternating scene refreshes.
            streamTransferEnabled=blockTransferEnabled=bool(controlRequests%2);
            if(drawsurvey::refresh()) {
                ++controlRequests;
                nextRefresh=now+80;
            }
        }
#ifdef GW2VR_SIM_COMPARE
        if(now>=settle+42000 && now<settle+52000 && (now-settle-42000)%5000<4700) {
            const bool fast=now>=settle+47000;
            streamTransferEnabled=blockTransferEnabled=fast;
            if(drawsurvey::refresh()) ++(fast?fastRequests:floorRequests);
        }
#endif
#ifdef GW2VR_SIM_PAN
        if(drawsurvey::installed && now>=settle+42000+sim::compareSeconds*1000) {streamTransferEnabled=blockTransferEnabled=true;pan(now);}
#endif
#ifdef GW2VR_SIM_PAN
        if(frontAllowed(now) && drawsurvey::refresh()) ++retainedRequests;
#endif
#endif
#ifdef GW2VR_SIM_WALK
        walk(now);
        samplePasses(now,swap);
#endif
        drawsurvey::poll();
#ifdef GW2VR_SIM_FASTWALK
        if(walkAt && now-walkAt<9700 && !drawsurvey::graphics().batch.needsShadowFrame())
            drawsurvey::schedule([](void* owner) {
                auto& self=*static_cast<Run*>(owner);
                const auto elapsed=GetTickCount64()-self.walkAt;
                if(self.phase!=Phase::Running || elapsed>=9700 || drawsurvey::graphics().batch.needsShadowFrame() ||
                   !drawsurvey::refresh()) return false;
                ++self.walkRequests;
                if(elapsed<5000) ++self.firstHalf;
                return true;
            },this);
#endif
#ifdef GW2VR_SIM_PAN
        if(frontAllowed(now)) drawsurvey::schedule([](void* owner) {
            auto& r=*static_cast<Run*>(owner);
            if(!r.frontAllowed(GetTickCount64()) || !drawsurvey::refresh()) return false;
            ++r.retainedRequests;return true;
        },this);
#endif
#ifndef GW2VR_SIM_FASTWALK
        bool retry=now>=settle+sim::maximumMs && now<settle+sim::maximumMs+4700;
#ifdef GW2VR_SIM_COMPARE
        retry=retry || (now>=settle+42000 && now<settle+52000 && (now-settle-42000)%5000<4700);
#endif
        if(retry)
            drawsurvey::schedule([](void* owner) {
                auto& self=*static_cast<Run*>(owner);
                const auto t=GetTickCount64()-self.settle;
#ifdef GW2VR_SIM_COMPARE
                if(t>=42000 && t<52000 && (t-42000)%5000<4700) {
                    if(!drawsurvey::refresh()) return false;
                    ++(t>=47000?self.fastRequests:self.floorRequests);
                    return true;
                }
#endif
                if(t>=sim::maximumMs+4700 || !drawsurvey::refresh()) return false;
                ++self.throughputRequests;
                return true;
            },this);
#endif
        if (survey.armed()) survey.finish(swap);
        const auto state = xr.status();
        remembered=std::max(remembered,state.remembered);
        if(state.headingActive) ++stabilized;
        if (now>=settle) sim::step(state.projected ? state.coverage : -1.f);
        if (sim::complete() || !xr.active()) {
#ifdef GW2VR_SIM_FASTWALK
            if(relay.armed || probe.down) relay.stop(api,"Session ended");
            trial.stop(api,"Session ended");
#endif
            drawsurvey::stop();
            xr.requestStop();
            phase = Phase::Stopping;
            return;
        }
        if (!swap || !xr.capturing()) { xr.bridge.discardWorld(); return; }
        ComPtr<ID3D11Texture2D> back;
        check(swap->GetBuffer(0, IID_PPV_ARGS(&back)), "Get game frame");
        xr.bridge.publish(back.Get(), -1, -1);
    }
};

Run* run{};
#if defined(GW2VR_SIM_PAN) || defined(GW2VR_SIM_WALK)
void panel() {if(run) run->panel();}
#endif
void post() {
    if (!run) return;
    try { run->tick(); }
    catch (const std::exception& e) { run->fail(e.what()); }
    catch (...) { run->fail("Unexpected PostRender failure"); }
}
void world(const good_render::Moment* m) {
    if (!run || run->phase != Phase::Running || !m) return;
    try {
        if(m->moment!=good_render::MOMENT_WORLD_FINISHED) drawsurvey::advance(*m);
        passcensus::observe(*m);
        run->stats.observe(*m);
        if(run->watch.active()) run->watch.observe(*m);
        if (m->moment == good_render::MOMENT_AFTER_OPAQUE) {
            drawsurvey::graphics().batch.opaque(*m);
            drawsurvey::afterOpaque = true;
            ++drawsurvey::opaqueBoundaries;
        }
        if(m->moment==good_render::MOMENT_SURFACE_END) drawsurvey::surfaceEnd();
        if (run->survey.armed()) run->survey.observe(*m);
        if (m->moment != good_render::MOMENT_WORLD_FINISHED) return;
#if defined(GW2VR_SIM_PAN) || defined(GW2VR_SIM_WALK)
        if(m->camera && m->linear_depth && !m->map) {
            run->current=*m->camera;
            run->lastObserved=GetTickCount64();
        }
#endif
        drawsurvey::graphics().batch.world(*m);
        drawsurvey::advance(*m);
        ++run->worlds;
        if (m->camera && m->linear_depth && !m->map) ++run->withDepth;
        if (run->xr.capturing()) run->xr.bridge.onWorld(*m);
    } catch (const std::exception& e) { run->fail(e.what()); }
    catch (...) { run->fail("Unexpected world callback failure"); }
}
void load(AddonAPI_t* api) {
    if (run || !api || !api->GUI_Register || !api->GUI_Deregister) return;
#ifdef GW2VR_SIM_EYE_PAIRS
    if(auto error=vr::audit::storage::begin(GW2VR_CAPTURE_ROOT,GW2VR_SIM_EYE_PAIRS)) {
        if(api->Log) api->Log(LOGL_WARNING,"GW2VRSim",error);
        return;
    }
#endif
    run = new Run;
    run->api = api;
    try {
        const char* root = api->Paths_GetAddonDirectory ? api->Paths_GetAddonDirectory("GW2VRSim") : nullptr;
        if (root && *root) {
            auto dir = std::filesystem::u8path(root);
            std::filesystem::create_directories(dir);
            run->file = dir / "report.txt";
        }
    } catch (...) {}
    run->link = good_render::open();
    if (run->link.block) run->slot = good_render::subscribe(*run->link.block, world, 0);
#if defined(GW2VR_SIM_PAN) || defined(GW2VR_SIM_WALK)
    if(api->ImguiContext && api->ImguiMalloc && api->ImguiFree) {
        ImGui::SetCurrentContext(static_cast<ImGuiContext*>(api->ImguiContext));
        ImGui::SetAllocatorFunctions(reinterpret_cast<void*(*)(size_t,void*)>(api->ImguiMalloc),
                                    reinterpret_cast<void(*)(void*,void*)>(api->ImguiFree));
        api->GUI_Register(RT_Render,panel);
        run->panelReady=true;
    }
#endif
    api->GUI_Register(RT_PostRender, post);
    run->write("Waiting for Nexus gameplay | simulated headset and isolated replay");
}
void unload() {
    if (!run) return;
#ifdef GW2VR_SIM_FASTWALK
    run->relay.stop(run->api,"Unloaded");
    run->trial.stop(run->api,"Unloaded");
#endif
    run->xr.requestStop();
    run->api->GUI_Deregister(post);
#if defined(GW2VR_SIM_PAN) || defined(GW2VR_SIM_WALK)
    if(run->panelReady) {run->api->GUI_Deregister(panel);ImGui::SetCurrentContext(nullptr);}
#endif
    passcensus::unload(run->api);
    drawsurvey::stop();
    if (run->slot) good_render::unsubscribe(*run->slot);
    good_render::close(run->link);
    run->xr.requestStop();
    run->xr.join();
    drawsurvey::unload(run->api);
    takeBatch();
    delete run;
    run = nullptr;
#ifdef GW2VR_SIM_EYE_PAIRS
    vr::audit::storage::release();
#endif
}
} // namespace

extern "C" __declspec(dllexport) AddonDefinition_t* GetAddonDef() {
    static AddonDefinition_t def{
        0x47565349, NEXUS_API_VERSION, title, {0, 9, 0, 0}, "Garret",
        "Simulated headset and independent WARP measurements. Test only.",
        load, unload, AF_DisableHotloading, UP_None, nullptr
    };
    return &def;
}
