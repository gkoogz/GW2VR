# OS-01 | Process, runtime, driver and physical GPU
> base | WDDM D3D11 DXGI context UMD KMD VidSch VidMm adapter LUID | OS-02 OS-03 OS-04 BOOT-03

@a W ms.wddm
@b W ms.gpuqueue
@c W ms.threads
@d P src/Session.cpp 658-693
@e P src/WorldThread.h 333-352
@f P src/host/Host.cpp 230-244,433-476

## Begin at the user-mode call

SPEC.stack[a,b,c] The public D3D11 context defines the work a caller records or issues. The Windows display driver model provides relationships among user-mode and kernel-mode driver components and the graphics kernel. Within that system, VidMm manages graphics memory and VidSch participates in scheduling GPU work. The API boundary is above the driver's internal command packaging and the GPU's execution.

INFER.queues[b,c,d,e] An application thread can finish recording long before a scheduled packet starts on the hardware. Conversely, hardware can begin earlier packets while the application records later work. One draw is not necessarily a separately scheduled unit. A buffer in system RAM, committed GPU allocation, resident video page, driver queue and running shader are different parts of the explanation.

CODE.devices[d,e,f] In the pinned standalone path the game supplies the original swap-chain device. The headset path creates another D3D11 device using the graphics requirements and selected adapter. With the independent world worker active, the worker creates its own device and immediate context. Counting application devices does not count physical boards, hardware queues or shader engines.

INFER.competition[b,d,e] All three can spend the same local memory budget or compete for overlapping bandwidth and execution resources. A fourth piece of work can belong to the runtime compositor. Additional consumers may include desktop composition, capture, video encoding or another process. GPU scheduling can interleave them even when the add-on never blocks its display CPU thread.

## Evidence that survives a driver change

CHECK.timeline[b,c,d] Log the adapter identity for each role, the requested feature level and the resulting device. Collect CPU issue times, GPU timestamps from validated query intervals, ordered completion observations and display deadlines. Establish the translation between clocks before interpreting delay. Plot each role on a separate lane. Avoid summing overlapping wall spans into a utilization percentage.

LIMIT.internals[a,b] The presence of WDDM and an application priority call establishes neither the driver's exact batch size nor the instant a scheduler interrupts a kernel. A device-level timeline can bound delay. A packet-level attribution requires an appropriate operating-system trace on that driver and workload.

OPEN.model[b,e] Determine whether the longest display delays coincide with rendering packets, residency changes or work outside this process. Start with comparable scenes and actual resource budgets. A different driver version changes the comparison context even when every shader binary is identical.

# OS-02 | Adapter selection and the feature-level intersection
> base | GPU adapter LUID feature level D3D11 device creation hybrid laptop | OS-01 OXR-02 ENV-01 XR-01

@a W ms.adapter
@b W ms.threads
@c P src/Session.cpp 658-694
@d P src/WorldThread.h 333-352
@e W ms.shared
@f W ms.sharent

## What a device identity buys

SPEC.descriptor[a] A DXGI adapter description contains a locally unique identifier and information about the hardware and preemption capabilities. A human-readable model name is useful in a report. It is insufficient as a join key when several identical adapters exist. Keep identity local to the operating-system context that issued it.

CODE.required[c] The player obtains the OpenXR D3D11 requirement function, queries the selected system, and compares the requirement's adapter LUID with the game's adapter. WrongGpu is a deliberate startup failure before allocating a session against an incompatible device. The next step enumerates adapters and compares the identities again.

CODE.display[c] The private headset device requests BGRA support on the chosen adapter. Its feature-level list descends through 11.1, 11.0, 10.1 and 10.0. Device creation must succeed and the actual returned level must satisfy the runtime minimum. The existence of 10.x entries here does not certify that all rendering modes work on that hardware.

CODE.worker[d] The independent world path requests 11.1 or 11.0 on its own device. A feature-level check at headset creation therefore proves less than a successful start of every optional worker and resource layout. Output support must also be checked for the actual formats and sharing options.

## What remains private to a device

SPEC.resources[b,e,f] A context belongs to its creating device. To use explicitly shared graphics memory on another device, open the shared resource under the appropriate handle contract and build local views. A texture interface pointer from one device cannot be assumed to be a valid binding on another merely because both names refer to the same card.

CHECK.matrix[a,c,d] Distinguish same-board separate devices, different adapters, a laptop display driven through a second GPU, a software test adapter and an active runtime pointed to a different headset. At each step capture which system supplied requirements. Record the specific failing call rather than a single headset missing label.

LIMIT.compatibility[c,e] A successful external mirror image or Steam desktop stream can be delivered through an unrelated path. Neither proves that the game adapter passed the OpenXR check, that the independent world device was created or that its textures were accepted by the consumer. Test a submitted stereo pair explicitly.

# OS-03 | Context ownership, command batches and the CPU clock
> base | immediate deferred contexts threads synchronization QPC present submission | OS-01 OS-05 OS-06 TIME-01

@a W ms.threads
@b W ms.flush
@c W ms.counter
@d P src/host/Present.cpp 21-47
@e P src/WorldThread.h 333-354,367-391
@f P src/Session.cpp 679-693,1012-1031

## Separate owners before drawing a timeline

SPEC.context[a] The D3D11 multithreading guidance distinguishes concurrency on the device from single-threaded access to a given context. External serialization is necessary for competing callers sharing a context. For an immediate context, also account for interaction with DXGI operations. A context boundary is a useful place to assert thread ownership.

CODE.partition[d,e,f] The host brackets the original presentations on their calling path. The world worker builds and owns a private rendering context. The session flushes its display work on a distinct context. The add-on can therefore hand off a newer request without invoking the ordinary game context on the headset thread.

INFER.concurrency[a,b] Moving CPU preparation to another thread can remove a serial dependency or make hardware work available earlier. It can also put more GPU work ahead of the next display update. Measure request age, issue duration and completion lateness separately. Faster CPU recording is evidence for one term.

## Choosing an interval that means what its name says

SPEC.clock[c] QueryPerformanceCounter is a high-resolution duration clock with its own tick frequency. Wall time has different semantics. Record raw ticks or an explicit scale, keep the same origin for paired CPU samples and use wall timestamps for associating sessions. Do not use a local time-zone conversion as a GPU clock calibration.

MATH.conversion[c] With frequency F ticks per second, two compatible samples x and y produce 1000 times (y minus x) divided by F milliseconds. Subtract integral timestamps before converting large absolute values to a narrow floating-point type. A 120,000 tick interval at 10 MHz would be 12 ms. These values are illustrative.

CHECK.wait[b,d,f] Bracket CPU entry to the presentation wrapper, start of the original call, return of that call and the worker's first command. Then locate independently timestamped GPU execution and the observed completion. A long original call with short game rendering can include synchronization or message-pump delays. A short call with long GPU span suggests a different queue state.

LIMIT.order[a,c] A timestamp from another CPU thread is not a publication primitive. Prove the happens-before relation with the actual lock, atomic operation, condition, mutex or completion query. Times only bound an already understood relationship. Cross-thread samples very close together may not establish a strict order.

# OS-04 | Display competition and priority requests
> base | scheduling VidSch priority preemption thread queue contention graphics compute | OS-01 OS-05 TIME-01 ENV-06

@a W ms.priority
@b W ms.adapter
@c W ms.schedule
@d P src/Session.cpp 683-689,1562-1589,1677-1697
@e P src/WorldThread.h 259-274,333-351
@f W ms.gpuqueue

## Three distinct priorities

SPEC.relative[a] DXGI documents a relative priority mode spanning minus seven through plus seven with zero the ordinary level. It also documents a separate absolute-priority mode on applicable systems. These are not the same numeric scale. Interpreting a plain positive seven requires the relative contract.

CODE.display[d] Creation of the private display device requests priority five. Starting the separate head path can request seven via headPriority. A fallback can request five again. Read the controlling branches and the returned value. The calls are conditional on interface access and setter success. The existence of a request does not establish it was accepted.

CODE.worker[e] The regular world device requests relative GPU priority two. The timing-host priority experiment has a separate compile branch. SetThreadPriority on the worker is a CPU policy call. A CPU thread running earlier can issue commands sooner without changing their GPU preemption granularity.

SPEC.preempt[b,c,f] DXGI exposes separate graphics and compute preemption descriptions. The kernel's support for preemption does not contractually bound the application-visible latency of an arbitrary draw. Packetization, running work and dependencies can leave a higher-priority consumer waiting.

## Distinguishing late recording from late hardware

MATH.deadline[a,c] At 90 Hz an interval is 11.111 ms. Suppose display work becomes ready 0.3 ms after the wake, waits 9.4 ms, takes 1.1 ms to execute and needs 1 ms of remaining margin. That is 11.8 ms. Optimizing all 0.3 ms of preparation still misses this illustrative budget. The wait is where this example is sensitive.

CHECK.interrupt[a,b,d,e] Capture actual adapter, applied priority where readable, boundaries where work is submitted, first GPU stamp, completion stamp and the headset deadline model. Group display waits by whether the game, worker or both already occupied the GPU timeline. A correlation is an investigation priority. It does not assign exclusive service time.

OPEN.queue[c,f] To distinguish nonpreemptible work from prior queue depth, hold pixels and geometry fixed and bound the amount of earlier work offered. Compare queue-delay distribution and display misses as well as scene throughput. A faster world that pushes display completion past its deadline can worsen the physical experience.

# OS-05 | Flush, completion and publication form separate edges
> base | driver batch D3D11_QUERY_EVENT Flush1 S_FALSE DONOTFLUSH worker timeout | OS-04 OS-06 TIME-01 BOOT-09

@a W ms.flush
@b W ms.flush1
@c W ms.getdata
@d W ms.query
@e P src/PairWake.h 8-39
@f P src/WorldThread.h 441-473,748-766
@g P src/HeadView.h 95-126,274-281
@h W ms.getflags
@i W ms.timer
@j W io.wait

## Distinguish four actions

SPEC.issue[a,b] Flushing passes buffered work along asynchronously. The CPU return can precede or follow GPU completion. Additional flushes cost CPU time and can affect scheduling. Flush1 optionally associates an event with execution. The ordering point applies to submitted work, not the lifetime of another device's future consumers.

SPEC.event[c,d,h] End an event query after the relevant commands. For an event returning a BOOL, completed work yields S_OK with TRUE. S_FALSE is still pending and is a nonnegative HRESULT. A generic success predicate conflates these results. Non-flushing polls cannot force a buffered event onto the GPU.

CODE.wake[e,f,j] The optional worker event uses an ID3D11DeviceContext3 interface and an auto-reset Win32 event. Each call requests a one millisecond timeout. Time until the thread actually runs again can exceed it. A timeout permits another poll. Failed event waiting drops the optional context. The regular completion check remains the boundary for handing a slot to the consumer.

CODE.ready[f] In the ordinary single-pair branch, the worker checks GetData on the outstanding completion query. A failure propagates. S_OK records time from the start and makes the pair ready. A still-pending job can trigger one additional flush after 100 ms since submission. Over 2,000 ms leads to the worker's error path. That timeout belongs to GW2VR, separate from operating-system hang detection.

## Publication is followed by a second lifetime

CODE.consumer[g] The display keeps its own ordered completion markers for uses of selected slots. Reaching producer completion authorizes use. Reuse as a write target depends on the last consumer. The two clocks can be independently healthy or stuck.

CHECK.race[e,f,g] Model an early wake with a still-pending producer query, a late event from a previous pair, two retired slots and a stopped consumer. Assert that a wake alone cannot publish, an observed timeout cannot authorize reuse and the last consumer is ordered before a new writer. Run the same cases without the optional event interface.

LIMIT.risk[a,c] A faster result after removing a flush can mean less overhead or later detection of a problem. Include a parked scene where no future render commands arrive. Otherwise a later present can accidentally flush the missing marker and hide the dependency.

SPEC.timer[i,j] Windows 10 version 2004 changed how timer requests affect other processes. Windows 11 may withdraw the requested resolution from an occluded or minimized application under the documented conditions. Record actual wake times and focus. A timeout argument alone cannot support a one millisecond performance budget.

# OS-06 | Clock domains and when a GPU interval is admissible
> base | QPC clock calibration timestamp disjoint frequency shifts CardClock timing | OS-03 OS-05 TIME-01 LAB-01

@a W ms.counter
@b W ms.query
@c W ms.clock
@d P src/CardTime.h 275-319,324-357,363-390,399-445
@e P src/StereoGpuTime.h 114-184
@f W ms.getdata
@g W xr.time
@h W ms.calibration
@i W ms.calibrate
@j W ms.latency
@k W xr.frame
@l E A001

## Map units before subtracting

SPEC.domains[a,b,c,g] A CPU performance counter, a GPU timestamp query and an OpenXR time are three different representations. Pairs of GPU ticks require a matching frequency and a valid disjoint interval. An interval that can be converted to milliseconds need not have an origin comparable with any other clock. Frequency supplies a scale. Synchronization supplies an offset.

CODE.translation[d,h,i] CardClock dynamically resolves adapter opening, clock calibration and close entry points in gdi32, using the chosen adapter LUID. It samples on the first and every 32nd subsequent shift request with an open adapter. The expression is GPU milliseconds minus processor milliseconds. Missing calls, adapter or valid timing fields can leave zero.

MATH.direction[d,h,j] Assuming the event and calibration share the same engine, counter origin and scale, if card time reads 6,025.2 ms when processor time reads 5,000 ms, the estimated shift is positive 1,025.2 ms. An event at 6,037.2 card milliseconds maps to 5,012 CPU milliseconds after subtraction. Within one unchanged GPU frequency interval the offset cancels. It matters critically when comparing issue time, execution time and a CPU deadline.

CODE.quality[d,e,f] Query polling without a forced flush can return incomplete results. The interval record rejects invalid clock frequency, disjoint intervals and reversed stamps. The detailed timing path also checks its generation. A dropped measurement must not be inserted as a zero-cost sample. Skip or invalidate the dependent estimate.

## Keep uncertainties visible

LIMIT.zero[d] The zero shift sentinel does not carry a positive calibration-valid bit on its own. A missing calibration and a physically tiny offset can therefore look similar. A valid GPU duration can coexist with unusable GPU-to-CPU alignment. Preserve durations and qualify every cross-clock classification separately.

CHECK.envelope[d,e] Match start, end, issue, observation, device, generation and source revision. Check end after start and observation no earlier than completion within calibration tolerance. Inspect discontinuities when the shift refreshes. A negative apparent queue delay should trigger a clock audit before attributing a scheduler optimization.

OPEN.calibration[a,c,d] Test offset drift across power-state changes and adapter resets on more than one driver. Quantify how many late classifications change when moving the translation by the observed error bounds. If the sign of the experiment changes, timing uncertainty is part of the result.

LIMIT.engines[b,c,d,h,i,j,l] The program requests node zero and physical index zero. Cross-device use of this shift assumes compatible counters. Calibration is engine-specific and a valid disjoint query establishes a local difference. It does not prove that two device clocks can be joined. Carry the engine and adapter when available. Reject negative causal delays, frequency breaks and missing shifts. The plausible local delays in A001 constrain this particular station only.

SPEC.pacing[k] The runtime can adapt the next xrWaitFrame prediction and throttle to prior end-frame timing. A deadline measured from wake can move when the workload changes. A synthetic periodic source cannot establish this response for the user's compositor.

# OS-07 | Shared resource handles and keyed ownership
> base | IDXGIKeyedMutex AcquireSync ReleaseSync wait timeout shared texture NT handle | OS-01 OS-08 BUS-01 DEP-01

@a W ms.shared
@b W ms.sharent
@c W ms.legacy
@d W ms.nt
@e W ms.keyed
@f P src/Bridge.cpp 94-140,500-562
@g P tests/GpuStreams.h 35-54,125-152,316-343

## Two handle families

SPEC.legacy[a,c] A legacy DXGI resource-sharing handle depends on the underlying allocation remaining alive. Another compatible D3D device opens its own view of that shared resource. Do not treat the numeric value from GetSharedHandle like an independently owned kernel handle. The creator must keep the allocation alive until intended consumers have opened it.

SPEC.nt[b,d] The NT-handle route requires a resource created for the corresponding sharing contract. CreateSharedHandle and OpenSharedResource1 are part of that lifecycle. Handle lifetime and interface lifetime are distinct. A resource can be kept by opened device objects even after a particular exported handle is retired.

CODE.routes[f,g] The ordinary image bridge creates default textures with shader-resource binding and, for shared use, render-target binding and the keyed flag. It obtains the legacy handle, then opens it on the consuming device. The GPU stream transport includes the NT-handle flag and uses the newer calls. A common cleanup function must discriminate these routes.

## Access to bytes is a third contract

SPEC.exclusive[e] A keyed mutex coordinates which device can use a surface under the supplied key. WAIT_TIMEOUT means the requested access was not granted in time. WAIT_ABANDONED indicates inconsistent shared state. Both must be handled separately from S_OK. Checking only FAILED on these return codes can admit a non-owner.

CODE.multi[f] The bridge requests the selected planes in order with key zero and timeout zero. A timeout refuses the transfer. Another non-S_OK result is an error. The guard releases acquired planes in reverse order when leaving scope. The reader copies into consumer-local textures, dispatches any needed HUD copy, and flushes when there were transfers. Subsequent shader reads refer to local views.

CHECK.partial[f] Force availability on the first and last planes but not the middle. Verify the partial acquisition unwinds, the reported image and metadata stay coherent and the producer can use all planes on a later try. Repeat after resize while retaining an old reader. A valid pointer in a stale generation is not a valid new image.

LIMIT.progress[c,e,f] Repeated zero-timeout rejection can present as a stale world with no long CPU wait. Count failed acquisitions, successful local copies, source sequences and age at the selected consumer. A lock-free CPU trace alone would miss starvation.

# OS-08 | GPU copies, CPU observation and tiled stream transport
> base | CopyResource CopyTiles staging Map row pitch vertex index shared pool context2 | OS-07 OS-09 CAP-01 BUS-01

@a W ms.copy
@b W ms.map
@c W ms.usage
@d W ms.tiled
@e P tests/GpuStreams.h 36-99,124-152,316-348
@f P src/Bridge.cpp 95-117,535-562

## Identify the actual movement

SPEC.copy[a] CopyResource is a GPU command for compatible resources. Dimensions and type must agree, formats must be compatible and multisampled count and quality must match. It does not provide arbitrary scaling, color management or a sample-count conversion. Different active rectangles may require a region copy, processing shader or resolve as appropriate.

SPEC.map[b,c] CPU access depends on usage and access flags. A staging copy can decouple a GPU write from a later CPU read. Mapping immediately can put the GPU completion on the CPU critical path. A nonblocking map can report that work is still in progress. A missing packet is a possible outcome when the caller has no legal wait budget.

CODE.image[f] On the shaped image path, a shared input can be copied into a local texture over the consuming graphics context. No complete CPU read of that plane is implied by the existence of a second texture. Conversely, a GPU copy still consumes device time, memory traffic and an ordering dependency.

## The linear payload inside an image path

CODE.tiles[d,e] The stream route declares a shared 2048-wide RGBA8 texture and uses a separately mapped local tiled resource. It validates a 128 by 128 by one tile shape and rejects unexpected packed mips. The encoder maps linear data into tiled order then copies the box to the shared texture. The decoder performs the inverse path on its own device.

MATH.capacity[d,e] One 128 by 128 tile with four bytes per texel holds 65,536 bytes. Sixteen tiles across form a 1 MiB row block of 128 image rows. A payload of 1 MiB plus one byte spans two such blocks. Valid capacity exceeds a single 1 MiB row and is a multiple up to 64 MiB. Payload, capacity, copy rectangle and pool storage are different numbers.

LIMIT.adapter[e] A comment records erroneous data when a single-row pool was reopened on the development adapter. Treat this as provenance for the minimum capacity check. It does not demonstrate failure on every driver. A hardware-supported tiling interface alone also cannot prove the round trip preserves vertex data.

CHECK.binary[e] Test byte sentinels at both ends of every tile and row, one byte beyond a row, short final rows, reused larger pools, alternate input lengths and reopen after a device discontinuity. Compare the decoded live range exactly. Measure accepted bytes and bytes moved separately. An apparently fast empty or stale upload fails the test.

# OS-09 | Residency, memory pressure and the three independent caps
> base | DXGI memory local residency commit eviction resource VRAM GPU caches TransferBudget | OS-02 OS-08 ENV-02 BUS-07

@a W ms.mem
@b W ms.gpuinfo
@c P src/SessionResources.h 10-53
@d P src/Addon.cpp 838-856
@e P src/TransferBudget.h 7-19
@f P tests/SharedBlocks.h 572-612

## The operating system is a moving boundary

SPEC.local[a,b] For a given adapter, node and memory segment, distinguish the process's current usage, the budget the OS currently targets for it, the available reservation and the existing reservation. They are byte quantities with distinct meanings. Passing the budget may trigger background resource management and stutter. An allocation success does not certify that resources stay resident until use.

CODE.snapshot[c] SessionResources::read samples process private use and working set, machine commit total, commit limit and physical pages available. It checks the device removal result before querying IDXGIAdapter3, node 0, LOCAL. A failure to query or a zero budget leaves unavailable numbers at −1. Conversion to MiB truncates by shifting 20 bits. A LOCAL sample alone does not establish where a particular resource lives.

LIMIT.account[c] The process contains the game and its in-process modules. The budget sample sees more than a cache and less than all competing applications combined. A headroom calculation cannot be made by subtracting one cache limit from the memory size printed on a graphics card.

## Separate policy from observation

CODE.refresh[d] While capturing, the add-on takes a first sample and checks again at intervals of at least 10,000 ms. The same reading supplies separate transfer, scenery and lighting decisions. Capture-off resets the related policy state. Do not treat a log line as a measurement of the intervening peak.

CODE.reserve[e,f] TransferBudget allows the larger pool when the smallest of local, system commit and physical headroom is at least 5,120 MiB. Once expanded it stays eligible down to 4,096 MiB. Negative or inconsistent readings refuse expansion. Its 160 and 288 MiB values govern retained payload in each ordinary receiving pool. Field tiles have separate handling.

MATH.delta[e,f] Two lanes switching together can increase the nominal retention ceiling by 2 × (288 − 160) = 256 MiB. The 1,024 MiB gap between entry and exit is four times that increment. No guaranteed allocation, change of mip, increase in pose frequency or lifetime extension for visible scenery follows.

CHECK.trim[d,e,f] Test exactly below, at and above both thresholds, unavailable samples, a rapid competing allocation after a sample, VR stop and a tile held by a consumer through trim. Distinguish pool reference release from last-reference release. Compare upload bytes, reuse hits, page faults and long-frame tails, including the period before the next poll.

# OS-10 | The desktop presentation edge and surface replacement
> base | DXGI Present Present1 ResizeBuffers swap chain references compositor DWM visibility | NAT-01 OS-04 BOOT-03 BOOT-04 SRC-10 ENV-04

@a W ms.present
@b W ms.flip
@c W ms.resize
@d P src/host/Host.cpp 364-387,433-478
@e P src/host/Host.cpp 480-486

## Two separate outputs

SPEC.desktop[a,b] Sync interval, flags and swap effect determine the meaning of a desktop Present. Queued flip-model presentations can be superseded. Composition or direct scan-out depends on the presentation path and window state. A return from the API does not give the moment the panel scanned a particular pixel. Present can depend on processing by a message thread.

INFER.head[a,d] The host can run callbacks before the desktop presentation returns. Those callbacks can close a source interval used by a different output device. Lowering desktop cadence can therefore reduce contention and simultaneously remove some opportunities to acquire a fresh scene. Count both consequences. A dark monitor still allows a client to execute its full draw workload.

CODE.ignore[d] beforePresent ignores a test present. A newly observed swap must qualify as a game window with a suitable device. For a recently live window the host requires the same output window during the 1,000 ms protection interval. A different thread is treated cautiously for 2,000 ms after the last accepted frame. These are elapsed-time checks on host state, independent of headset refresh.

## Resize and replacement are different events

SPEC.references[c] A successful ResizeBuffers needs the outstanding direct and indirect references to its old back buffers relinquished. Check views, bound context state and recorded command lists as well as texture pointers. Releasing one interface may leave several other references alive.

CODE.scope[d] The overlay obtains a render-target view in a local scope, saves output bindings, renders and restores them. Replacing a swap on the same device can update the API pointer and restart Good Render. Changing device, window or accepted thread can tear down the broader host. A repeated pointer value still triggers device and descriptor checks.

LIMIT.inplace[c,d] An application can change buffer dimensions without changing its swap pointer. A pointer-only cache of view dimensions or cursor normalization can outlive the image. Distinguish successful in-place resize, different swap with identical dimensions, and appearance of an unrelated swap.

CHECK.trace[a,c,d,e] Correlate original result, swap token, window identity, device identity, client rectangle, back-buffer extent, accepted thread, source generation and first correctly mapped pointer hit. Exercise minimize, restore and moving between displays. Isolate a skipped test present from device removal and an unsuccessful resize from a new, smaller valid surface.

# OS-11 | Device failure, timeout recovery and evidence boundaries
> base | DXGI_ERROR_DEVICE_REMOVED DXGI_ERROR_DEVICE_RESET TDR timeout crash recovery GPU driver | OS-05 OS-10 BOOT-09 ENV-01

@a W ms.tdr
@b W ms.lost
@c W ms.lost2
@d W ms.present
@e P src/host/Host.cpp 480-486
@f P src/SessionResources.h 30-48
@g P src/Session.cpp 718-749

## Interpret the right clock

SPEC.preempt[a] WDDM timeout detection concerns outstanding work the GPU scheduler tries to preempt. Microsoft documents a default two-second timeout for the preemption wait. If the work cannot finish or be preempted in time the OS can diagnose a hang and attempt graphics recovery. Multiple operations, their boundaries and driver behavior matter. Adding up two seconds of ordinary GPU work gives no such diagnosis.

MATH.cadence[a] A fresh-scene rate of 11 per second corresponds to a mean spacing of about 90.91 ms if measured over a sustained interval. That figure says nothing by itself about whether a particular GPU operation failed to make progress. A program can produce very few new scenes while the device completes many short pieces of work.

SPEC.reason[b,c,d] A presenting application can observe a removal or reset. Query the device reason before discarding the old device. The result can distinguish conditions such as a hang, reset, invalid call or internal driver error. Applications that continue after loss need a new device and a coherent hierarchy of dependent resources.

## Different failure domains in one process

CODE.host[e] afterPresent only acts on the current live host swap, once, for DXGI_ERROR_DEVICE_REMOVED or DXGI_ERROR_DEVICE_RESET. It marks the device lost, calls the available VR stop path and logs the device reason. The host does not claim to rebuild the game's device by itself.

CODE.other[f,g] The resource sampler also queries device status before collecting adapter memory. The session's projection preparation distinguishes device failure from a size-allocation failure it might recover from. A device check on one of the rendering devices is local evidence. Capture the identities of the game, world and output devices separately.

LIMIT.power[a,b,e] A terminated game process, a driver-recovery report, lost OpenXR visibility and a whole-machine power interruption are distinct observations. A graphics error dialog establishes the application's reported failure domain. It does not identify a thermal, power, shader, allocation or scheduling cause. Interrupted logging can omit the actual failing call.

CHECK.order[a,b,e,g] With a mock failure at each boundary, verify first-error preservation, stop signaling, no further writes on the failed instance and invalidation of readers of old shared resources. Compare application order with system diagnostics using an explicit clock correlation. Keep earlier unrelated incidents separate. No recovery result should be inferred from the existence of a fallback branch.

# OS-12 | Formats, channel order, transfer functions and blending
> base | DXGI_FORMAT color linear gamma sRGB UNORM BGRA RGBA alpha view format sampler | NAT-03 NAT-09 OS-08 XR-01 ENV-11

@a W ms.rview
@b W ms.formats
@c W ms.srgb
@d W ms.sample
@e W ms.blend
@f P src/Session.cpp 700-710,1985-1996

## Name the interpretation at both ends

SPEC.storage[a,b] A texture can carry strongly typed or typeless storage subject to the format rules. A view specifies how a permitted subset is interpreted at a binding. Record resource format, view format, mip interval, array slice and role. Pixel byte count alone does not distinguish an RGBA view from BGRA, or linear numeric interpretation from sRGB.

SPEC.transfer[c,d] An sRGB shader resource view converts encoded color on read. An sRGB render-target view applies the output encoding to linear color. The conversion for color is separate from data such as depth, masks and alpha. A sampler can affect which texels participate. Debugging a bilinear read with a single integer texel dump needs that distinction.

CODE.boundary[f] The session asks the runtime which swapchain formats it supports. It checks the 8-bit RGBA sRGB choice and then BGRA sRGB. An empty intersection raises a specific failure. Projection output also has a flag for sRGB. These facts identify the destination, leaving each upstream shader and intermediate view to audit independently.

## Arithmetic that catches a wrong boundary

MATH.ramp[c] A normalized encoded sRGB channel of 0.5 decodes to about 0.214 in linear light using the piecewise transfer function. Linear output of 0.5 encodes to about 0.735. Passing encoded color through a stage that assumes linear values can brighten a middle tone substantially while leaving both endpoints apparently correct.

MATH.edge[c,e] For a white foreground at opacity 0.25 over linear black, a single correct source-over contribution is 0.25 linear, roughly 0.537 encoded. Premultiplying a second time gives 0.0625 linear. A bright fringe and a dark halo call for different tests. Inspect per-target factors, write masks and whether source RGB was premultiplied.

CHECK.transport[a,c,d,f] Pass distinct primaries, a midtone ramp, straight and premultiplied translucent edges, and a binary coverage mask through the same views as the failing material. Check numeric values on both sides of every encode, resolve and composite. Compare identical world samples in both eyes and a UI sample separately.

LIMIT.display[c,f] The bytes in an output texture establish one endpoint of software rendering. Lens correction, headset response, compositor color handling, desktop HDR and a streamed transport can affect the final appearance outside this observation. A desktop screenshot is an incomplete color reference.

# OS-13 | Fence values, event delivery and the notification race
> base | D3D11Fence Signal GetCompletedValue wait handle completion fence ticket Event SetEventOnCompletion | OS-05 OS-06 BUS-02 BUS-10 TIME-01

@a W ms.signal
@b W ms.fence
@c W ms.eventfn
@d W ms.waitmulti
@e P tests/CompletionSignal.h 12-64,74-119
@f P tests/PairTimeline.h 48-79

## Three observations of progress

SPEC.order[a,b] Signaling a value on a context orders that fence update after previous work on that context. A later completed-value observation reads a fence. For this to prove that a particular eye pair is complete, identify the fence instance, its producer, the ticket assigned to the pair and where the signal was inserted relative to the last relevant command.

SPEC.wake[c,d] A completion event can wake a waiting CPU thread. Registration can fail. Windows requires the participating handles to remain valid during a wait. A wait on any one of several objects can return for a stop signal or fail. A successful return identifies a handle, with no intrinsic knowledge of which scene is current.

CODE.signal[e] CompletionSignal contains four slots. Creation requires the newer device and context interfaces and a fence. A manual-reset stop object and per-slot auto-reset events feed a dedicated waiter. D3D calls remain with the producer. The waiter records a steady-clock observation, then publishes the matching ticket with release ordering. A ready check uses acquire ordering.

## Why a canceled request still owns a slot

CODE.reuse[e] Forgetting a pending target clears the local association. It does not withdraw the kernel event. A slot is reusable when its recorded fired value equals its issued value. Arm writes a new number, registers the event and submits the signal. Failure takes a separate path. The slot is a notification channel, with a subsequent query still providing the capture proof.

INFER.race[e] Suppose scene 40 arms event A, then is abandoned. If A is reassigned to scene 41 before the waiter handles the first signal, reading a current ticket on wake could attribute 40's completion to 41. Preserve the ticket check through mode changes and cancellations. Delayed CPU scheduling can bias observed completion late.

CODE.pair[f] DeviceFence separately checks the context is immediate and belongs to its device, and refuses a single-threaded creation flag. It exposes signal, completed-value and removal interfaces to the pair timeline. Keep its serial domain independent of capture notifications even when numbers coincide.

CHECK.shutdown[d,e,f] Race a stop with all signals active and a canceled request. Require waiter termination before closing the event handles. Check for stale-ticket reuse, proof failure on device reset, no direct use of another thread's immediate context and no unbounded spin if all notification slots are occupied.

# OS-14 | Shader declarations, effective bindings and proof limits
> base | D3DReflect SV_Position PSSetShaderResources input signature RDEF semantics null slot hazards | NAT-03 NAT-09 CAP-04 CAP-08 EYE-01

@a W ms.reflect
@b W ms.resourcehazard
@c P src/ShaderLink.cpp 35-81
@d P tests/ProgramTraits.h 32-80
@e P tests/MaterialCapture.h 346-370
@f W ms.rview

## When declarations help

SPEC.metadata[a] Shader reflection inspects metadata attached to compiled code through a requested interface. Interpret semantics, types, register indices and masks in the appropriate shader stage. The reflection result does not contain every uniform value, per-draw branch result, or history stored in a view.

CODE.signature[c] The linker inspects signature parameters with a register occupancy mask. It treats overlap, unsupported streams, missing semantic names, unsupported minimum precision and bad masks as failure cases. A recognized system position has extra rules. Adjacency in an input buffer cannot substitute for signature compatibility.

CODE.traits[d] ProgramTraits::read guards bytecode length and signature bytes, consults reflection and records position bits actually read, as well as vertex and instance IDs. It also examines disassembly declarations. A program with missing reflection metadata can still supply other structural evidence. A failed parse cannot positively identify the source-space math.

## When a valid shader is insufficient

SPEC.overlap[b,f] A pixel-shader input overlapping an already bound output view can become a null binding. Set calls retain interface references. A trace of requested input pointers can differ from the actual set of resources available at the draw. The relevant test is subresource overlap and binding role.

CODE.conservative[e] In one color-only fallback the implementation excludes sampled cases, verifies one floating output at target zero with RGB written and rejects use of a position input. Integer-addressed texture loads can be present without a sampler. The guard belongs to that particular classification. Applying it as a rule about all shaders would be unsound.

INFER.semantic[d,e] A pixel shader can consume screen position to index a source mask. Another can derive a projected coordinate earlier, hand it to the pixel stage in a generic interpolant and never read SV_Position. The second route survives a simple position-read screen. A samplerless read and a viewport-space interpolant are separate hypotheses.

CHECK.instrument[a,b,d,e] Distinguish declared, requested, effectively bound, touched and causally visible. For a suspicious draw, retain both-stage signatures, effective views, constants, mask and depth evidence. In a local reproduction compare the same source view and then translated eye views. A difference on the source view already invalidates a purely stereo explanation.

# OS-15 | Releasing a game resource is a device call
> mixed | shutdown session tear down resize crash execute fault amdxx64 C0000005 singlethreaded windowstudy retired COM D3D11 | OS-11 OS-05 BOOT-09 HUD-16 FAST-07 LIFE-10

@a W ms.single
@b E STOP01
@c Y tests/FakeXR.cpp 581-595
@d Y tests/MotionAuditRun.h 113-136
@e Y tests/WindowShapes.h 23-32,71-107
@f X tests/WindowShapes.h 16-27,109-166
@g X src/Addon.cpp 1671-1696,2434-2452
@h X tools/BenchRun.py 92-126
@i N src/MenuFeed.cpp 35-56,73-93,101-121
@j E STOP02
@k E POP01
@l E POP02
@m X tests/WindowOwnerTests.cpp 12-69
@n N tests/StageTests.cpp 1092-1141

## Two failures at different boundaries

SPEC.thread[a] D3D11_CREATE_DEVICE_SINGLETHREADED declares a contract for the device interfaces. Calling methods from multiple threads violates that contract. An XR device can have a different creation policy from the game device in the same process.

CODE.old[c,d,e] The first window study closed the observation in the simulated xrDestroySession callback. Closing its stream also reset the recorder's retained ID3D11DeviceContext and staging ID3D11Buffer. Each reset may release a game interface on the simulated XR thread. A mutex protects the pointer fields against concurrent access. It cannot move that release onto the device owner.

MEASURE.stop[b] The first four-take attempt stopped after two. The second capture-stop record at 00:06:37.425 UTC preceded a null execute exception report at 00:06:37.458 by 33 ms. Three nearby stack locations were in the display driver image. The earlier device reason was zero. Memory in use was 5,660 MiB against 19,652 MiB of reported budget. The game side reported a single-threaded device.

LIMIT.cause[a,b] The two log writers do not form a causal trace. A driver frame in a stack cannot assign ownership of the initiating bug. There is no proof of a desktop resize here, no device-loss result at the faulting call and no evidence in this incident to classify a separate loss of machine power. Preserve the distinction.

CODE.resize[i,n] A separate player path replaced a shared menu surface while the reader still had the old generation. The last release could then occur on the reader. Keep a retired producer reference until its count falls to one. While occupied, a second replacement waits. A normal frame using the current allocation can continue. The reader compares shared ownership when deciding whether to reopen.

## What permits the next run

CODE.protocol[f,g,h] Disarm the observer and close the CPU stream without touching the game references. Cancel the active draw span. After XR join, retire the staging buffer and context on the recorded game owner. Require the matching take number and release message before advancing. A graphics fence, a closed file and an observer retirement acknowledge distinct things.

MEASURE.controls[j,m,n] Tests with separate producer and reader devices reproduced a foreign release in each original path. The recorder now passes eight stop orders on software and hardware. The separate player resize fixture also passes. The fixture does not require invoking a real single-threaded driver from an unauthorized thread.

MEASURE.retest[k,l] Four subsequent simulated stops in two complete live game sessions had capture counts 716, 730, 781 and 658, each with zero reported errors or failed captures. The retirement receipts followed the respective capture stops by 197, 86, 87 and 98 ms. Those are observed differences between log timestamps, never a sleep interval to copy.

CHECK.reopen[b,f,h,k,l] If the process closes before the retirement marker, preserve the exact module, setup digest, active take, observed thread and log boundary. Require verified restoration even if only one take remains. Use a partial closure for diagnosis. Never advance on an elapsed timeout or infer that all drivers are safe from four exits.
