# BOOT-01 | Which GW2VR.dll belongs to this player
> player | installation standalone Nexus build CMake flags package | BOOT-02 BOOT-05 OPS-01 LAB-01
@a E PKG26
@b P CMakeLists.txt 1-26,36-71,100-114
@c P CMakeLists.txt 136-155,157-193,684-692,1237-1238
@d P installer/CMakeLists.txt 63-87
@e P src/Addon.cpp 2648-2672,2700-2724,2824-2849
@f P src/host/Entry.h 6-19
@g P src/host/Host.cpp 488-516

## Start with file identity

RECORD.package[a] At day zero the recorded player is the Release standalone 0.9.51.26 setup built with BUILD_TESTING off. The five managed paths comprise game-root dxgi.dll and four entries below addons/GW2VR. Those are GW2VR.dll, runtime/GoodRender.dll, LICENSES.txt and setup/GW2VR-Setup.exe. Match lengths and SHA-256 against PKG26 before attributing observations to this build. This receipt describes installed files at one observation boundary.

CODE.targets[b,c,d] Follow the installer's inputs back to GW2VRProxy and GW2VRCore. The latter has output name GW2VR under the standalone output directory. The separately defined shared target literally named GW2VR also builds Addon.cpp, with imgui, vr and ux. Copying a DLL on basename alone can put the wrong entry point behind the proxy.

CODE.toolchain[b] P checks Windows, MSVC and 64-bit pointers, requests C++17 and the static multithreaded runtime, and sets the same runtime property for openxr_loader. Its fetched SDK archive is pinned to release-1.1.65 with a content hash and DYNAMIC_LOADER forced off. This build choice does not identify which headset runtime will answer.

## Follow the compile definitions

CODE.renderer[b,c] GW2VRCore calls gw2vr_renderer. This adds Addon.cpp, MenuCapture.cpp, Session.cpp and tests/WarpReplay.cpp with tests on the include path, GW2VR_LAB and GW2VR_FIXED_SHADERS defined, and a dependency on FixedStereoShaders. BakeStereo generates the latter header. The video library separately generates HUD and material programs. Breaking a renderer header under tests can therefore break the player even with CTest targets disabled.

CODE.player[c,e] The core additionally defines GW2VR_PLAYER_RELEASE, GW2VR_DISTRIBUTION and GW2VR_STANDALONE and links PlayerMenu, distribution, host objects, imgui, video and the OpenXR loader. For example, the renderer settings assignments inside GW2VR_LAB survive, while the local measurement configuration guarded by absence of GW2VR_PLAYER_RELEASE does not. Eye and motion recorder launch guards have distinct macros.

CODE.legacy[c,e,f,g] The alternate GW2VRLab target inside BUILD_TESTING uses the common renderer with ux. Outside standalone, GetAddonDef and GW2VR_InstanceGuard are exported. In standalone the add-on definition is internal to the host and the public startup entry is GW2VR_Start. The shared renderer's internal definition still carries a Material Lab name and a version tuple ending in zero.

## Diagnose a misleading build

CHECK.exports[a,c,e,f,g] Inspect the candidate core's export list and package digest without loading it. A public GetAddonDef with no GW2VR_Start identifies a mismatch for this loader even if the displayed version looks plausible. A matching entry alone cannot distinguish player flags from another standalone build.

CHECK.fixture[c,d] In a disposable build without the Good Render binary, expect a configuration error with testing off. With testing on, distinguish the non-installable fixture target and stub from a player setup. A successful fixture build cannot establish that the release dependency was embedded.

# BOOT-02 | How the proxy routes a graphics call
> player | dxgi d3d11 forwarding ordinal chainload exports loader | BOOT-01 BOOT-03 BOOT-06 NAT-01
@a P src/host/Proxy.cpp 17-84,86-114,326-345,388-392
@b P src/host/Proxy.cpp 116-146,347-386
@c P src/host/ProxyNames.inl 1-32,68-74
@d P src/host/Proxy.def 1-35,68-76
@e P src/host/ProxyStubs.asm 1-49,98-106
@f P CMakeLists.txt 115-140
@g P tests/StandaloneTests.cpp 259-282,587-641

## Determine the role before following an export

CODE.place[a,f] DllMain records the module on process attach. The path lookup later derives the folder and filename stem from that module. A case-insensitive dxgi prefix selects the DXGI role. The default role is D3D11, including d3d11_chainload. The place cache allows a concurrent caller to compute its own answer while the first writer publishes the shared result.

CODE.names[a,b,c,d] The single export surface includes names for both roles. A named route checks the recorded owner against this module's role. For example, finding a D3D11CreateDevice entry point on the dxgi proxy does not make the call usable. Its typed forwarder returns E_NOTIMPL when it has no target.

CODE.chain[a,b,d] Explicit wrappers cover the three factory constructors, DXGIGetDebugInterface1, DXGIDeclareAdapterRemovalSupport and both D3D11 device creation functions shown in Proxy.def. At outermost depth the target lookup tries the displaced module named with the current stem and _gw2vr_next.dll. It rejects self and a module exposing GW2VR_HostAbi, then falls back to the role's system DLL when necessary.

LIMIT.race[a] The next-module probe is cached. A caller reaching it while another thread is loading can receive null immediately and take the system route. The thread-local depth also suppresses chaining while inside a forwarded call or loading the next module. A counter on the displaced module need not increase on every proxy entry.

## Follow ordinals and stubs independently

CODE.stub[a,d,e] Other named imports marked stub use a lazy address slot. The first-call assembly saves rcx, rdx, r8, r9 and xmm0 through xmm3, resolves a slot, restores arguments and jumps. Later calls can jump directly. For a named stub the resolver explicitly calls fromSystem. Do not assume the displaced module sees these calls.

CODE.number[a,b,c,f] CMake reserves separate numbered exports using the D3D11 name count. byNumber applies the selected role's bound, reads the loaded system image's export table, matches ordinal index to name and resolves that known name on the proxy. This allows an ordinal to reach a typed wrapper without assigning one fixed meaning to the number across systems.

LIMIT.unknown[a,b,e] Unknown labels, unavailable system modules and out-of-role numbers can resolve to the missing handler. Resolution normally caches that handler too. A subsequently available module does not guarantee a second lookup.

## Separate forwarding failure from startup failure

CHECK.match[g,a,b] Use the isolated exports fixture to compare a system call with named first use, named reuse and ordinal use. Preserve the negative opposite-role case. Then exercise chained creation with the other module's call counter. If ordinary status queries agree but chained creation fails, inspect the typed path and depth before looking for renderer faults.

# BOOT-03 | From factory discovery to the first Present hook
> player | startup HostStart HostRetry factory swapchain disabled proxy | BOOT-02 BOOT-04 BOOT-05 BOOT-06
@a P src/host/Proxy.cpp 150-193,194-236
@b P src/host/Proxy.cpp 238-288,289-325,349-386
@c P src/host/Entry.h 6-19
@d P src/host/Host.cpp 488-516
@e P src/host/Present.cpp 49-67
@f P src/host/Instance.h 7-25
@g P tests/StandaloneTests.cpp 135-149,283-306

## Eligibility precedes startup

CODE.gate[a] The ordinary proxy checks the executable basename against Gw2-64.exe, requires a valid module location, checks for addons/GW2VR/disabled and requires the core DLL. The test macro GW2VR_ANY_PROGRAM removes the executable-name condition. wanted caches its answer. Replacing a file or removing the marker after this probe is unsuitable as a live enable test.

CODE.missing[a] A missing core triggers a warning only when the directory exists and the off marker was absent. The warning writer can also fail to open the log. Silence at this boundary cannot by itself establish whether the proxy loaded.

CODE.discovery[b] Successful outer factory creation can call watchFactory directly. The device path queries IDXGIDevice, gets its adapter and walks back to the parent factory. The combined device-and-swap-chain wrapper can also pass the returned chain straight to onSwapChain. Creating a device without a chain is insufficient to prove that the core started.

CODE.factory[b] watchFactory first tries to pin the module. It visits factory method 10 on both supported interface tables and method 15 on IDXGIFactory2. The two patch lists hold eight slots each. Already recorded slots, inability to change protection, a concurrent patch in progress or a full list can leave a call path unchanged. Wrappers invoke the previous method first and observe successful creations.

## Distinguish a candidate chain from a running add-on

CODE.entry[a,c] onSwapChain serializes attempts and loads GW2VR.dll with its own directory and system32 in the search flags. The startup structure carries size, ABI 1, a borrowed swap chain and both folders. HostRefused is minus one, HostRetry zero and HostRunning one. Exceptions caught by the guarded entry path become refusal.

CODE.claim[d,f] The core validates size, ABI and pointers before creating process state. A named local mutex scoped by process ID rejects a second owner. Startup prepares paths, event, logging, host API, Mumble and window callbacks, then initializes hooks. Retrying the Present hook can reuse this state.

CODE.retry[a,d,e] Present method 8 is required. Failure on optional Present1 method 22 emits a warning if the interface was available. HostRunning means the required attachment succeeded. Only HostRetry with incremented attempt count below 20 rearms startup for a subsequent creation. A missing entry point or refusal completes this proxy's attempt sequence.

CHECK.sequence[g,d,e] In the standalone probe distinguish device creation, swap creation and frames. Expect no core after the first, a probe with zero add-on loads after the second, then exactly one load across repeated eligible frames. Preclaim the instance in a separate case. There the game should keep presenting without add-on render callbacks.

# BOOT-04 | Which window and thread own a frame
> player | Present Present1 DXGI_PRESENT_TEST swapchain thread device loss | BOOT-03 BOOT-05 BOOT-09 SRC-01
@a P src/host/Present.cpp 1-47,57-67
@b P src/host/Host.cpp 43-63,389-403,433-452
@c P src/host/Host.cpp 230-241,453-486
@d P src/host/GrLoader.cpp 147-166
@e P tests/StandaloneTests.cpp 135-166,553-574

## Walk the wrapper once

CODE.nested[a] The hooks wrap both forms of Present with one thread-local inside flag. An outer call enters beforePresent, invokes its original with the supplied arguments, feeds the HRESULT to afterPresent and returns it. A nested call goes straight through its own original. The flag prevents same-thread recursion across the two forms. It is not a lock between callers.

CODE.test[a,b,c] beforePresent immediately skips null state, null chains and DXGI_PRESENT_TEST. A pending stop request gets priority over candidate selection on a non-test call. The outer wrapper still reaches the original and afterPresent even on these early returns. Counting wrapper entries overstates add-on frames.

## Apply selection tests in source order

CODE.window[b] A new candidate needs a top-level output window in this process distinct from the destroyed one remembered as gone. An ArenaNet class prefix passes the class test directly. For a changed class the fallback requires visibility, width at least 320, height at least 240 and three qualifying visits for the same candidate. Switching fallback candidates restarts that count.

CODE.device[b] While the current window is valid and its last accepted frame less than 1,000 ms old, another chain must point to that same window. New selection also requires a D3D11 device at feature level 11.0 or higher. The already selected pointer takes a shorter path which still rereads the descriptor and device in case the address was reused.

CODE.thread[c] An active host rejects a different presenting thread while the previous frame is less than 2,000 ms old and warns once per bring-up. Once eligible, a thread move, a device change or a window change causes teardown and bring-up. Both the window gate and the thread gate can apply on one transition.

CODE.replace[c,d] A replacement chain on an otherwise unchanged owner updates the borrowed pointer and API table and asks Good Render to restart. The loader only restarts its own loaded copy. An in-place buffer resize need not trigger this replacement path.

## Isolate loss and selection faults

CODE.lost[a,c] After a selected Present reports device removed or reset, afterPresent sets lost, requests VR stop and logs the removal reason. Further beforePresent work can still evaluate replacement, but the lost guard prevents drawFrame. Bring-up clears lost. A mere swap pointer replacement has no such assignment.

CHECK.decoy[b,c,e] Interleave a small hidden secondary swap chain with the main one as in whole. Count callbacks by window and thread, then vary only fallback visibility, dimensions and qualifying visits. Reject a second load for the decoy. For a device reset case separately log the returning HRESULT, the first new device identity and the first new drawFrame.

# BOOT-05 | The standalone host's Nexus-compatible surface
> player | Nexus ABI callbacks ImGui registration menu hostlink | BOOT-01 BOOT-04 BOOT-07 SRC-01
@a P src/host/Abi.h 11-23,30-57,60-97,100-130
@b P src/host/Host.cpp 65-108,109-161
@c P src/host/Host.cpp 165-221,230-266
@d P src/host/Host.cpp 291-312,324-387
@e P src/Addon.cpp 2648-2656,2672-2723,2761-2780,2831-2848
@f P tests/StandaloneTests.cpp 139-151,307-320
@g P src/host/Instance.h 13-24

## Identify the table and its provider

CODE.abi[a,c] P's standalone host builds its own AddonAPI_t. The header declares Nexus API version 6 and checks offsets and sizes at compile time. Useful landmarks are SwapChain at zero, GUI_Register at 0x20, MinHook_Create at 0x70 and DataLink_Get at 0x128. AddonDefinition_t is 72 bytes. These checks concern binary layout.

CODE.services[a,b] fill installs memory allocation, render registration, logging, paths, hook operations, window callbacks, string shortcuts and data access. DL_MUMBLE_LINK returns the host page and DL_NEXUS_LINK its local state. GoodRender's directory resolves under runtime/GoodRender. Unknown data IDs return null. Many unimplemented function positions receive a no-op, and the inspected game-bind functions are explicitly null.

LIMIT.parity[a,b,e] A valid offset or non-null function pointer alone cannot establish a functioning event, texture, bind or localization service. For a proposed call compare the slot's initializer in fill with the actual add-on branch. Standalone supplies a compatibility surface for its consumers, independently of an external Nexus installation.

CODE.owner[c,d,e,g] A non-standalone add-on claims the per-process instance in load. The standalone host separately looks for older loaded GW2VRLab.dll or game/addons/GW2VR.dll without GW2VR_InstanceGuard. Detection blocks load. An approximately two-second poll during active drawing can stop and unload the current add-on before rechecking and blocking it.

## Follow registration into one overlay

CODE.load[c,e] Bring-up creates an ImGui context, selects fonts, initializes Win32 and DX11 backends, attaches the window and calls loadAddon. The add-on validates its API, applies defaults then stored settings, starts distribution and opens its Good Render link. It registers world, render, options, post, escape, shortcuts and message handling as their interfaces permit.

CODE.callback[b,d] Registration while loading Good Render sorts before other callbacks of the same phase. run copies eligible function addresses under the list lock, rechecks listing before invocation and calls outside the lock. A caught callback exception marks matching records dead for future snapshots. Removal on a different thread waits at most 100 one-millisecond sleep iterations for the running address.

CODE.phases[d,e] drawFrame updates presence and Good Render before RT_PreRender, starts the ImGui frame, handles input, runs RT_Render, renders the notice and menu, publishes input and finally reaches RT_PostRender. This sequence contains no independent RT_OptionsRender invocation. Registering options does not prove that phase executes.

CODE.output[d,e] Only nonempty ImGui data with a usable back buffer and target reaches the actual overlay draw. ownDrawing brackets output preservation, the menu draw and restoration. KeepOutputs explicitly saves render targets, depth and hull, domain and compute shaders. This wrapper does not constitute a snapshot of every graphics binding.

CHECK.boundary[c,d,f] Pair render and post counters with the probe's pixel check. If counters rise but the menu pixel is missing, inspect draw data, buffer and target creation. If both stop only after late loading the older fixture, check the conflict warning and unload count first.

# BOOT-06 | Hook lifetime when another overlay intervenes
> player | MinHook ownership relay coexistence detour WndProc teardown | BOOT-03 BOOT-04 BOOT-09 CAP-01
@a P src/host/Hooks.cpp 9-60,61-84
@b P src/host/Hooks.cpp 85-130,131-174
@c P src/host/Window.cpp 285-307,345-394
@d P src/host/Present.cpp 49-67
@e P tests/HostUnitTests.cpp 280-321,322-363,365-376
@f P src/host/Host.cpp 141-155

## Keep three lifetimes separate

CODE.redirect[a,b,f] The host's hook API wraps MinHook. One record describes a target, current detour, original trampoline, redirectable relay, original and patched bytes, and separate created, on and covered flags. Mutation is serialized by the hook list mutex. A client removing a hook relinquishes its active registration without necessarily releasing the underlying trampoline.

CODE.compare[a,b] look compares five original target bytes, then the recorded jump if present, distinguishing Gone, Before, Ours and Foreign. The saved jump spans five bytes normally or seven including the area above a short function. The relay lookup depends on a specific instruction pattern inside a 64-byte slot. Failure to find it rejects creation.

CODE.off[a,b] When the visible bytes are foreign, off records coverage and leaves that entry intact. Otherwise the ordinary disable operation must succeed or report already disabled. The relay is redirected to the original and on becomes false. A later call through an outer overlay's saved route can still reach the original.

CODE.on[b] A foreign entry without known coverage cannot simply be enabled over. A covered jump can instead route the retained relay back to the requested detour. Unexpected disappearance or replacement can yield an error. Re-creation also declines a changed target bearing a jump when reusing or reclaiming that slot could invalidate another caller.

LIMIT.intent[a,b,d] The host deliberately avoids blanket hook uninitialization. Present attachments have process lifetime. Treat an inactive renderer, a disabled client detour and the absence of any process-level interception as three different states. Byte classification alone cannot prove that every foreign route leads back through the expected relay.

## The window procedure uses a separate chain

CODE.window[c] Window attach records the current procedure, encoding and a candidate for the game's own procedure if the class address lies inside the game image. Detach restores the predecessor only when GW2VR is still in front. Otherwise it marks the record left and clears active input. A later call to the inactive procedure passes on.

CODE.repeat[c] On reattach, an existing retained placement can be reused without putting GW2VR in front a second time. WM_NCDESTROY retires the recorded window value. Both details matter when diagnosing recursion after switching windows or replacing a graphics device.

## Check behavior as well as return codes

CHECK.order[e] The isolated foreignHook fixture weights first, second and other callbacks as 1, 2 and 4. With the other overlay over the second callback, expect 6. Removing GW2VR should leave 4. Reinstating the first callback beneath it should give 5. Repeated calls to one callback during a single observation invalidate this interpretation.

CHECK.refusal[b,e] Preserve the reverse-order test where another owner exits underneath GW2VR. Observe the surviving callback counts and original bytes alongside each result. An unsupported reattachment can be the expected safe outcome. Reporting success while no call enters the new detour would be a different fault.

# BOOT-07 | Good Render selection, binary checks and crash marker
> player | GoodRender loader dependency host.txt runtime version fallback | BOOT-01 BOOT-05 BOOT-08 SRC-01
@a P src/host/Host.cpp 165-187,190-229,324-341
@b P src/host/GrLoader.cpp 9-39,41-59,61-82
@c P src/host/GrLoader.cpp 83-111,112-146,147-167
@d P src/host/GoodRenderRelease.cmake 1-2
@e P CMakeLists.txt 144-150
@f P tests/HostUnitTests.cpp 196-242,243-276
@g E PKG26

## Determine who provides the service

CODE.choose[a,b,c] The host loads its own add-on first and configures GrLoader with the runtime DLL path, host.txt path, expected digest, program identity and a patience flag. Opening the link sets up observation. The first tick establishes the waiting clock. A working shared link is necessary for tick to proceed at all.

CODE.delay[a,c] A module scan looks for other non-system loaders lacking the proxy ABI export. Failure to enumerate also selects patience. With that flag the host allows 5,000 ms from the first tick before starting its copy. Without it the initial delay is zero. This is elapsed tick time, with work only on subsequent eligible frames.

CODE.foreign[b,c] A serving block or a distinct GoodRender.dll module can cause foreign ownership before local load. A transition to or from that condition resets the frame counter and waiting origin. The host can use another copy and never enter its own start function. A module's presence alone cannot show the service supports the required interface.

RECORD.local[d,e,g] The managed 652,800-byte GoodRender.dll matches the digest in the Good Render 1.14.1 release definition compiled into Host.cpp. This identifies the packaged candidate. It says nothing about the binary another loader might supply.

## Read host.txt as an interrupted-start detector

CODE.record[b,c] Local start verifies file existence and SHA-256 before consulting the marker. The marker stores good-render, the game's image size and PE timestamp formatted as a pair, and the attempt count. A mismatched program or malformed read starts at zero. This is a coarse build identity.

CODE.attempt[b,c] At two or more recorded attempts the loader writes zero and declines this start. Otherwise it writes and flushes the increment before LoadLibraryExW. Failure to load resets the count. ERROR_MOD_NOT_FOUND selects the runtime advice. That message alone cannot identify which dependency was missing.

CODE.definition[c] The resolved definition must supply signature 0xAAA2B313, the expected API version and both load and unload. A definition failure clears the marker. A guarded Load failure sets a failure reason without that explicit reset. Successful load enters Starting. Served health, a completed unsupported-service wait or orderly stop can later clear the count.

LIMIT.causality[b,c] An interruption between writing and clearing can have causes unrelated to Good Render, and the file operations can fail silently. The marker does not establish crash attribution or an exact history of launches.

CHECK.cases[f] Preserve four isolated cases from worldDrawing. Wrong digest should avoid writing a marker. Matching but unloadable bytes should leave zero. Two recorded attempts for this program should skip once and reset. A changed program identity should bypass that skip. Exercise delayed foreign service separately so it cannot mask the local path.

# BOOT-08 | Subscription, compatibility and silence are separate
> player | GoodRender slot Moment version silence health worldHelp | BOOT-07 BOOT-09 SRC-01 SRC-02
@a P third_party/good_render/good_render.h 211-249,253-285,287-321
@b P src/host/GrLoader.cpp 41-57,112-146,147-167
@c P src/host/GrLoader.h 16-32,40-50
@d P src/Addon.cpp 1996-2003,2017-2026,2242-2251,2771-2779
@e P src/host/HostLink.h 5-18
@f P src/host/Host.cpp 201-220,334-343
@g P tests/HostUnitTests.cpp 243-275

## Inspect the shared block

CODE.link[a] The link maps a process-ID-specific block named with GW2GoodRender.v1. That v1 identifies the block layout. The compiled Moment version is 4. served checks whether the advertised nonzero newest version and oldest version bracket that request. Creating a mapping can succeed before any server advertises support.

CODE.slot[a,b,d,f] Each of 64 slots carries a claim flag, order, version, callback and in-flight count. subscribe claims by compare-exchange and publishes the callback last. The add-on subscribes world at order zero. The host monitor separately requests order minus 1,000. The interface specifies ascending order and then slot order for ties.

LIMIT.exhaustion[a,b,d] A full table returns a null slot. With one remaining slot, the add-on can subscribe before the monitor and leave no room for the monitor's heartbeat. In the opposite failure case the menu's served field requires its own slot even if a service advertises version 4.

CODE.release[a] unsubscribe nulls the callback, polls outstanding calls in five-millisecond sleep increments for up to 200 iterations and frees the claim. Calling this from inside the callback risks waiting for oneself. The finite loop is important when evaluating a callback that hangs beyond a second.

## Follow the service clock

CODE.tick[b,c,f] The monitor records GetTickCount64 on WORLD_FINISHED. tick considers gameplay with map bit clear to be drawing. When drawing is absent or the last moment is less than 3,000 ms old, quietSince resets. Otherwise a quiet interval begins. A served block fails the quiet check only after more than another 3,000 ms in that interval.

INFER.silence[b,c] With a recent heartbeat and regular checks the warning can appear roughly six seconds after it. With no recent heartbeat the second interval can begin immediately. An open map can clear the failure on a later tick. The static lastMoment and the fields quietSince and silent are not explicitly reset by stop, so a restart need not resemble a pristine process.

CODE.health[b] Unserved checks use frames instead. The threshold is 600 for a foreign copy and 120 otherwise. On the served and sufficiently recent branch, 600 healthy increments for a locally loaded copy clear the startup marker. The counter has no reset on every unhealthy tick. A load log and a proven start describe different boundaries.

CHECK.diagnose[b,d,e,g] Compare the menu's served value, GrLoader state, service range, occupancy and world timestamp. The foreign-service fixture advertises support, withholds callbacks, opens the map and withdraws support. Expect silence failure, recovery while mapped and renewed waiting after withdrawal. Treat host help text as conditional on the menu reaching its missing-data branch.

# BOOT-09 | Orderly teardown and the late-close fallback
> player | shutdown WM_DESTROY join unload close log rotation | BOOT-04 BOOT-06 BOOT-08 XR-01 BUS-01
@a P src/host/Window.cpp 285-307,378-394
@b P src/host/Host.cpp 222-229,267-287,404-438
@c P src/Addon.cpp 2765-2772,2782-2828
@d P src/Session.h 81-88,104-111
@e P src/Session.cpp 1488-1513
@f P src/host/GrLoader.cpp 147-167
@g P src/host/Log.cpp 12-55,57-87,96-100
@h P src/host/Log.h 5-10
@i P tests/StandaloneTests.cpp 457-479

## Trace a close on the drawing thread

CODE.request[a,b,c,d,e] The active window procedure invokes the close callback on WM_CLOSE. The add-on's stop callback drops pane input and requests session stop. requestStop sets the flag and invalidates the head sample. join separately waits for a joinable worker. Recording a stop request alone cannot establish thread termination.

CODE.destroy[a,b] When WM_DESTROY reaches the destruction callback, the host marks the old window gone. On the presenting thread it calls tearDown and flushes logs directly. tearDown asks VR to stop, unloads the add-on, detaches the window, shuts down both ImGui backends and destroys the context. It clears fonts, presentation ownership and selected gameplay flags.

CODE.unload[b,c,f] Add-on unload disconnects host callbacks, input, aspect handling, window messages, headset monitoring, menu callbacks and distribution. It unsubscribes world and closes that link before requesting stop again and joining. It then reports graphics failure, unloads capture control, releases replay devices, closes the ledger, saves and deletes the add-on. The host restores its ImGui context and stops its Good Render loader separately.

## Trace a close on another thread

CODE.wait[b] If the other thread's last frame is less than 250 ms old, destruction resets the stopped event, requests teardown and waits up to a 1,500 ms deadline while servicing sent messages. An eligible beforePresent on the recorded thread handles teardown, clears the request and signals. The wait deadline does not bound the entire close operation.

CODE.late[b,c] When the drawing thread was already too quiet or the wait ends while still up, destruction requests stop and settings save and logs the late close. That branch does not call the full unload sequence. A settings message cannot stand in for proof of the worker join, file contents or clean hook release.

## Account for missing evidence

CODE.log[g,h] The host writer is detached. It batches queued lines, counts omissions beyond 4,096 queued entries and attempts rotation when the tracked size is already above 5 MiB. The current log and two numbered predecessors can straddle one test. Critical writes request a flush. The default 500 ms flush uses a timed queue-idle wait, with no success returned to the caller.

CHECK.threads[b,i] Compare both modes of the twoThreads fixture. Continued drawing expects one unload in under 1,500 ms with ordered callbacks. After a 400 ms pause it expects a single save, zero unloads and under 700 ms. These are fixture assertions. To investigate a live hang, first record destruction thread, last accepted frame age, stop signal and join completion independently.

# BOOT-10 | A visible monitor menu can have a different owner from the headset menu
> mixed | Nexus standalone options Ctrl O Alt V ImGui menu overlay missing monitor transparent texture producer owner renderer callback | BOOT-01 BOOT-05 BOOT-09 ENV-14 HUD-01 CTL-24
@a G32 src/host/Host.cpp 235-252,340-387
@b G32 src/Addon.cpp 180-212
@c G32 src/MenuCapture.cpp 119-177
@d G32 third_party/nexus/Nexus.h 39-50,455-471
@e G32 tests/StageTests.cpp 1134-1164,1219-1254,1268-1308,1428-1437
@f E MENU32
@g G32 docs/MonitorMenus.md 1-48

## Ownership comes before presentation

REPORT.symptom[f,g] During the standalone G31 session the configured Nexus shortcut opened the menu on the monitor. The user did not see it in the headset. A key that already reached its menu is weak evidence for a missing keybinding. Confirm separately whether GW2VR's own panel reaches the headset.

CODE.source[a,b,d] The installed standalone host creates an ImGui context and selects it for its callbacks. showMenus reads the active draw data when the relevant live rendering branch allows it. The SDK can describe another host's context and callbacks. Sharing a game, GPU device or swap chain does not merge two lists of UI commands.

CODE.copy[b,c] The standalone capture can stop without a visible live overlay or drawable commands. Visible bounds, texture identity and vertex and index contents contribute to the copy decision. User callbacks are excluded. A reader able to composite a supplied texture still needs a producer that supplied the right image.

## Discriminating test and next boundary

MEASURE.split[e,f] A software test created two contexts on a source device. Drawing a synthetic options window in the secondary context left the standalone feed empty. Explicitly supplying the other producer yielded a separately bounded transparent sheet on the consumer device. Both feeds coexisted with distinct image resources. Closing one preserved the other. No Nexus process was involved.

PROPOSE.bridge[c,d,e,g] A future opt-in contributor could draw from its own compatible post-render callback, finish on the producing device, and share one premultiplied transparent surface with bounded lifetime. Retain neither borrowed draw lists nor borrowed graphics handles past their contracts. Specify overlay order, hover, game input, device replacement, unload and a stale source timeout. A second VR renderer in the same game would violate the single-owner rule.

OPEN.live[d,f,g] Establish callback timing and compatible interface version in an explicitly authorized integration before claiming support. Check the visible source, both eyes and input separately. Changing the theater background or increasing VR resolution cannot deliver another host's missing commands.

# BOOT-11 | ArcDPS visible over M and missing in ordinary VR
> mixed | ArcDPS dps meter missing vanish external add-on Nexus Ctrl O menus overlay only map gameplay ImGui split HUD AW1 | BOOT-05 BOOT-10 HUD-28 HUD-29 ENV-14 CTL-24
@a G44 src/Addon.cpp 200-233,2085-2109,2710-2752
@b AW1 docs/MonitorMenus.md 50-154
@c AW1 src/Addon.cpp 208-239,2721-2768,2775-2808,2972-3019
@d AW1 tests/DrawSurvey.h 638-663
@e AW1 tests/AddonWindows.cpp 14-113,114-237
@f AW1 src/MenuCapture.cpp 10-38,131-241,326-370
@g AW1 tests/ExternalMenuTests.inl 1-124,125-225
@h AW1 src/Session.cpp 1572-1598,2053-2069
@i AW1 tests/MapStudy.h 21-36,51-87
@j AW1 tools/ReadWindowStudy.py 1-83
@k E WINDOWAW1
@l AW1 CMakeLists.txt 789-805,1010-1033

## Start with the two ownership boundaries

REPORT.meter[b,k] The user saw external overlays over the world map while ordinary gameplay in VR lost them. ArcDPS meters were visible on the monitor in gameplay. A simultaneously open Nexus options panel was not established. Do not use the latter as the control without explicitly opening it.

CODE.context[a,c] The standalone host renders from its own ImGui context. Gameplay can separate native game UI from the final image. G44 window completion may extend a native panel to pre-render. The general external meter is a distinct contributor. The map includes late pixels that are absent from an earlier image.

MEASURE.map[b,k] Thirteen old map samples contain the same full-client transfer followed by stride 20 draws with RGBA inputs of 512 by 128 and 64 by 64. The earlier collector can stop when the map stack completes. Missing later rows after G44 cannot establish that an add-on stopped drawing.

## Staged producer and bounds

CODE.bracket[c,d,e] AW1 checks ordinary indexed draws on the immediate context after UI_FINISHED and before host pre-render. Require the current presentation surface and compatible geometry, scissor, blend, viewport, matrix and sampler. Reject predication, depth testing, unsupported atlas views or a missing checkpoint. Stop recording before local settings draw.

CODE.storage[e,f] Copy dynamic vertices, indices and the matching 64-byte projection on the GPU. Keep at most eight packets, 512 commands and 16 MiB of geometry. Preserve a pending native window before the first eligible command with a separate image up to 64 MiB. Failure selects the earlier HUD. Release source references through the same post.

CODE.overlay[e,f,h] Use controlled shaders and source clipping on a transparent sheet. Place local controls last. Drop an over-budget group. A closed meter must disappear even within the 24 ms interval. An unsplit image already includes its late windows. Never add a second sheet over the map.

## What has actually been checked

MEASURE.origin[g,k] The first two-device software fixture reproduced 28,800 covered pixels but a nonzero ImGui origin displaced the window. At minus 327 and plus 153 client pixels, preserving the projection repaired placement. The 960 by 540 comparison had zero different pixels and both eye views had coverage. Twelve CTests and four counter tests passed.

LIMIT.receipt[h,i,j,k] The combined sheet may contain only local controls. Count a common revision only for an extra contribution seen in both eyes of the same pair. A producer advancing between checks can reduce the count. No identity, visual comfort, click or throughput claim follows.

OPEN.future[b,c,j,k,l] AW1 is staged outside the player, unarmed. After permission compare stationary meters alone and Nexus open and closed at 60 percent. Inspect candidate gates, publication and common eye revisions. Check H, inventory and M for double ink and missing local controls. Recover G44 and the exact prior settings.
