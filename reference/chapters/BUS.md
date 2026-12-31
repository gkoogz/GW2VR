# BUS-01 | When a second scene can enter capture
> player | CaptureRing sceneSlots admission spacing acknowledgement memory VRAM | CAP-02 CAP-12 BUS-02 BUS-08 TIME-01
@a P src/Settings.h 115-120
@b P src/VrMenu.cpp 284-296
@c P src/Addon.cpp 564-568,802-826,2720-2725
@d P src/LiveSwitch.h 18-31,69-73
@e P tests/CaptureRing.h 10-64,89-122,148-188
@f P tests/CaptureRing.h 190-222,223-256,266-309,317-328
@g P tests/DrawBatch.h 217-226,1283-1297,1299-1328,1725-1738
@h P tests/CapturedBatch.h 102-114
@i P src/GamePostTiming.h 58-93

## Distinguish request, headroom and actual occupancy

CODE.control[a,b,c] The player setting sceneSlots defaults false and appears as Prepare the next scene early. It is distinct from headThread and shareGpu. Addon copies the selected value into lab::sceneSlots. Defaults cannot establish the value on a particular installation. Count allocated lanes with slots and outstanding work with inFlight.

CODE.budget[e] wanted requires the setting and a device. On the first check and every 256 calls through that path it queries IDXGIAdapter3 for node zero's local video memory. A known nonzero budget needs usage below budget and at least 1,024 MiB remaining. Failed interface or budget queries and zero budget allow the attempt. The test makes no reservation.

CODE.spacing[c,d,e,i] Each PostRender advances age up to 1,000. The ordinary two-frame spacing falls to one when sceneOpportunity admits it. The live route requires projected walking, active healthy output, zero ease, a valid serial, a 4–50 ms period, shown × period of at least 950 and at least 24 world pairs/s. A 1.5–2.5 s game interval opens at 36 posts/s and stays open at 30, strictly below 1.8 then 2.0 times world rate, without a 100 ms gap. An independent disabled-spacing path exists. Phase recovery has additional timing and size checks.

## Which lane owns this call

CODE.direction[e,f,g] One front lane records draws, marks, effects and world callbacks. The optional second DrawBatch shares Common with the first. Older and front receive post, advance and pickup in that order. The newer lane is held while its earlier peer is busy, preserving ordered access to shared history.

CODE.admit[e,g] Overlap requires at least sequence four acknowledged by consumedBatch, age at spacing, a live sealed front, a settled older lane and no retired, empty or protected retry in the way. Learning, recalibration and shadow frames disqualify sealedLive. Its HRESULT check accepts S_FALSE, so a pending GPU query need not prevent recording the next scene.

CODE.refresh[e,g,h] canRecapture needs a nonzero ID equal to the imported or consumed ID. wasTaken uses greater than or equal, allowing a superseded lane to retire. In the acknowledged path refresh still requires a settled partner and a nonzero next sequence. In the overlap path it refuses calibration or learning and only switches front after capture succeeds.

## Preserve exports when overlap goes away

CODE.collapse[e,f,h] If overlap is no longer wanted while a newer import belongs to the secondary lane and consumption lags, refresh joins that lane and starts the next scene on the primary. It preserves the secondary exports for this interval. resetCapture requires stopped work, joins as needed, collapses to one lane and forgets the cached memory decision.

CHECK.matrix[e,g,h] Hold scene five sealed at S_FALSE with scene four consumed and an idle prior lane. Compare ages one and two with adjacent permission off, then set the permission. Repeat with a failed memory query and with a reported shortfall of one byte. Finally import five without consuming it and disable overlap. Look for premature destruction of the secondary surfaces.

# BUS-02 | Seal all copies before treating a frame as ready
> player | End Flush GetData CompletionSignal event fence ordering pickup | SRC-10 CAP-02 CAP-07 BUS-01 BUS-03 TIME-01
@a P tests/DrawBatch.h 1579-1602,1655-1669,2676-2727
@b P tests/DrawBatch.h 2729-2824
@c P tests/CompletionSignal.h 11-65,74-126
@d P tests/DrawSurvey.h 300-311,384-401
@e P tests/DrawBatch.h 217-226,810-827,838-862,929-940
@f P tests/CaptureRing.h 223-253

## Close the producer's command stream

CODE.query[a] arm requests D3D11_QUERY_EVENT and sets enabled from CreateQuery success. advance can seal an ordinary unsealed capture at WORLD_FINISHED with matched color. It also polls an already sealed capture. Recalibration skips this early route. A call with no context, disabled capture or delivered work does nothing here.

CODE.normals[b] At the first post, missing normal inputs get the remaining tile capacity. The nested order tries nonlayered before layered and grouped before ordinary within each class. It resets normal tracking. Empty work cancels GPU page and material reservations and returns before setting sealed.

CODE.sequence[b] With work, the producer marks sealed, seals stream pages, finishes comparison handling and seals material pages before End on the event query. It records sealedAt and clears any old signal association. Only the live, nonrecalibrating path with matched color and depth requests the extra completion signal and calls Flush here. That call occurs even when signal arming fails.

## Interpret the two forms of readiness

CODE.signal[c] CompletionSignal needs ID3D11Device5, ID3D11DeviceContext4 and a fence. A waiter thread watches a stop event and four slot events, timestamps a wake and publishes the corresponding value. The producer reuses only a fired slot and pairs SetEventOnCompletion with Signal. No free slot returns false. Creation or signaling failure disables later attempts until reset.

CODE.poll[a,b,e] An older busy lane blocks the newer poll. Otherwise a later post calls GetData with D3D11_ASYNC_GETDATA_DONOTFLUSH. Only S_OK enters launch. S_FALSE denotes unfinished work here and can also be restored when one of the reads remains busy. A failing HRESULT is outside the normal waitingForGpu condition.

CODE.pickup[a,d,f] The armed render thread can test a signaled scene before a draw outside afterOpaque. afterBridge also checks readiness. The scheduled fallback uses AfterBridge then NextDraw if still waiting, in a window before opaque with phase off or a second lane waiting for depth. A signaled pickup spaces retries by 0.5 ms. Each call polls once per eligible lane.

## Read the timestamps as bounds

LIMIT.clock[c,e] If armed, a recorded event time is clamped between sealing and the inferred start of readback. When the query wins the race against the waiter, gpuDoneAt becomes readAt. An unarmed scene can have no event timestamp. Subtracting these fields cannot recover an exact device execution duration.

CHECK.race[a,b,c,e] Simulate unavailable fences while returning S_FALSE then S_OK from the event query. Repeat with an early event and a still-busy texture. The first path should remain viable through normal polling. The second must defer delivery despite a wake. After cancellation, a stale event must never satisfy a different wanted value.

# BUS-03 | Who owns a mapped page while the worker copies
> player | staging Map Unmap retry WAS_STILL_DRAWING ownerThread worker shutdown | CAP-07 CAP-09 CAP-12 BUS-02 BUS-04 BUS-08
@a P tests/DrawBatch.h 452-479,552-574,806-870
@b P tests/MaterialCapture.h 182-196,1652-1684,1685-1730
@c P tests/GeometryPages.h 198-222
@d P tests/DrawBatch.h 941-1010,1022-1084,1085-1102
@e P tests/DrawBatch.h 1246-1278,1332-1398,2729-2732
@f P tests/DrawBatch.h 217-226,1308-1318

## Make partial progress without leaking a pointer

CODE.owner[a] launch records the first producer thread and immediate context. Once mappedContext exists, another thread or context cannot continue that read. The producer maps image inputs initially, runs stageInputs and retries busy images. Either incomplete group returns to S_FALSE. It sets readersDone and finished false only when both groups are ready.

CODE.texture[b] tryMap uses read with DO_NOT_WAIT. WAS_STILL_DRAWING remains retryable. A failed map or an insufficient row pitch increments failure counts. A successful valid mapping marks pendingCopy and keeps its address. retryBusy leaves successful maps alone. Light and block transfers skip this ordinary texture mapping.

CODE.geometry[a,c] mapReady handles geometry differently. One busy page releases earlier views from this pass, clears the views array and returns false for a fresh attempt. Other map failures leave holes and allow the scan to finish. Optional map callers pass deferBusy false. Calibration depth copies its rows into a private vector and unmaps immediately on success.

## Hand off byte ranges, then return them

CODE.gather[d] startCopy fills camera, scene ID, lane, paired images and coverage metadata. Optional shadows, intervening effects and a projection probe map on the producer. For regular draws, an empty vertex constant vector drops the row. A missing material can leave a row and its geometry slice. The producer clears pending work and staging query references before the private worker starts.

CODE.copy[b,d] The worker copies mapped images, handles the optional intervening interval, resolves geometry and processes available probe and shadow data. A padded texture copies logical row widths only. Cube rows use the size of each face level, zeroing unused padding. Finished image copies clear pendingCopy.

CODE.surrender[a,d,e,f] releaseViews sets readersDone under the read lock and notifies. It precedes index completion, splitting surface inputs, material substitution, calibration and publication. The worker's final scope sets finished on exit. The copy can have surrendered its borrowed addresses long before the full scene result is known.

## Retire on the context owner

CODE.drain[a,b,e] Normal post drains a delivered capture once readersDone is set. drainReadback requires the recorded owner thread, waits if necessary and unmaps geometry, probe, shadow, texture and intervening data. Only completed image copies qualify for ordinary recycling and optional immutable retention. join drains first and then joins the worker.

LIMIT.cancel[a,e] Cancellation clears pickup, disables capture and cancels GPU reservations before draining borrowed views. It can wait for readers. It does not itself establish worker exit or authorize dropping every export. A launch exception releases views, drains, marks delivery and finishes without a usable scene.

CHECK.busy[a,b,c,e] Block the second geometry page and one texture independently. Verify that successful image mappings survive the retry while earlier geometry views are unmapped. Hold the worker inside its copy. An owner-thread cancellation must not free a referenced page. Repeat after releaseViews but before calibration completes to distinguish the two waits.

# BUS-04 | Move a vertex prefix through two local tile pools
> player | GPU transport CopyTiles StreamTicket NT handle VB index pages | CAP-05 CAP-06 BUS-02 BUS-03 BUS-05 BUS-07
@a P src/Addon.cpp 558-567,2716-2724
@b P tests/DrawBatch.h 1775-1789,2480-2494
@c P tests/GeometryPages.h 17-29,67-98,129-190
@d P tests/GeometryPages.h 267-279,299-326
@e P tests/GpuStreams.h 15-100,102-153
@f P tests/GpuStreams.h 159-209,213-264
@g P tests/GpuStreams.h 312-370,383-396
@h P tests/NativeStereo.h 1194-1203,1390-1399

## Determine which bytes stay with the CPU

CODE.route[a,b,c] Addon derives streamTransferEnabled and blockTransferEnabled from shareGpu. GeometryPages requests a stream on refresh outside recalibration. On the first nondirect draw reaching stage it consumes the request and attempts begin. Streaming the vertex prefix further requires no requested vertex inspection and a four-byte-aligned offset and size. Otherwise ordinary staging remains available.

CODE.page[c] A staging slice records page, byte offset, index format, byte lengths, shape and optional GPU offset. It starts on a 16-byte boundary. A new page requests at least 2 MiB or the payload size if larger, clipped to the remaining reservation budget. CopySubresourceRegion boxes gather indices, any CPU vertex prefix and current instance records in that order.

CODE.bounds[c,d] A streamed slice still carries the original vertex extent. Resolution requires the CPU page and a fresh stream ticket spanning the published range. After validating index bounds, the worker narrows the draw to the first and last referenced vertex. GPU offsets advance by low times stride. The whole uploaded prefix may exceed the actual bound range.

## Encode without running a game-context shader

CODE.pool[c,e,f] The current stream requests 48 MiB. Valid capacities exceed one MiB, are integral MiB and do not exceed 64 MiB. The producer needs tiled resources tier one or better. A local texture maps 128 by 128 RGBA8 tiles of 65,536 bytes each. The shared texture is a separate 2,048-wide keyed texture with a read-write NT handle.

CODE.publish[e,f] begin acquires key zero with zero timeout for ordinary reuse. It refuses an active reader or writer. A sole remaining fresh ticket can reclaim key one. The producer validates device, vertex binding, extent and capacity before copying each aligned range. seal converts linear bytes through CopyTiles, copies into the shared texture, releases key one and marks fresh.

MATH.rounding[e] Conversion uses whole rows of sixteen tiles. A payload of 1,048,577 bytes moves two rows through the tiling step. The ticket still bounds consumers to the used bytes, including any alignment gaps between ranges.

## Decode into an independent buffer

CODE.read[g,h] StreamReader claims fresh to reading once. It verifies adapter identity, immediate-context ownership, capacity and shared descriptor via OpenSharedResource1. After key one, it reverses the transfer into persistent local scratch and copies the exact used span into a private vertex buffer. Releasing key zero precedes done. Import failure after claim marks failed.

LIMIT.failure[c,d,e,f] Declining a stream at append permits CPU staging. A stream lost after staging can leave no CPU vertices for that slice. Cancellation during copying asks the active writer to abandon the operation. The StreamHandle destructor closes its NT handle.

CHECK.cases[c,d,f,g] Force an unaligned vertex start, exhaust stream capacity mid-scene, then fail ReleaseSync during seal. Compare per-draw CPU bytes and resolved counts. In a separate read, present a different adapter ID or attempt a second claim on the same ticket. Neither should yield a private buffer.

# BUS-05 | Keep immutable mesh ranges while resampling placement
> player | MeshResidency cache immutable instances topology verified indices | CAP-05 CAP-06 CAP-11 BUS-04 BUS-08 NAT-01
@a P tests/DrawBatch.h 198-206,1597-1611,2464-2467,2480-2494
@b P tests/MeshResidency.h 8-38,40-92
@c P tests/MeshResidency.h 93-157
@d P tests/GeometryPages.h 149-155,245-266
@e P tests/NativeStereo.h 1173-1194,1390-1399

## Identify exactly what can survive the next draw

CODE.scope[a,c] The capture lanes share a MeshResidency. arm enables it for active, single-threaded, nonrecalibrating capture with stream transfer. acquire runs outside interval and surface capture and skips shifted, direct, strip and position-map geometry. It needs both source buffers IMMUTABLE and a current ordinary draw. Visibility still begins with an actual observed call.

CODE.key[b,c] The key compares vertex and index objects, both starting offsets, index count, vertex stride, index size and vertex prefix extent. The bank retains source objects to prevent address reuse. A hash collision cannot override equality. A different prefix for the same source buffer can be a miss.

CODE.placement[a,c,d] Split vertex streams, single placements and zero instances fail. True instancing requires permission to refresh a live placement range, stride at most 256 and at most 8 MiB of instance rows. A hit continues to stage those current rows and current constants. Position, material and animation state cannot be recovered from this key.

## A miss can prepare a future hit

CODE.seed[b,c] A selected bank can create an empty MeshRange for a new key. Per bank it allows 1,200 ranges, 128 MiB charged for original buffers and 8 MiB of index storage priced at four bytes per index. A previously held original buffer incurs no second full allocation charge within that bank.

CODE.publish[b,e] NativeStereo publishes eligible ranges only after obtaining a private vertex page. MeshRange requires the corresponding done ticket, a stride-aligned extent within the page, an owned nonempty triangle index list and maximum index below vertex count. It copies verified topology, stores the private page and offsets and publishes ready with release ordering.

CODE.validate[b,c,d,e] A hit needs an acquire load of ready and compatible topology. Resolution checks placement bytes and rejects competing vertex or index storage before borrowing the topology. NativeStereo verifies offsets, page bounds and the device that owns the retained buffer. Payload accounting can charge the full imported page even when one small draw uses it.

## Understand eviction before interpreting savings

CODE.age[a,b,c] A discontinuous scene ID or changed timing mode clears both banks. With a peer, bank age uses integer GetTickCount64 divided by 115. Otherwise it uses scene count. A bank with no savings for 48 age units can clear. Subtract floor(recent/4) from the previous savings and then add this pass's savings. For recent 101 and saved 8 the next value is 84.

CODE.replace[c] With no banks, seed the first. Otherwise misses over 1 MiB and at least four age units since seeding can justify a new seed. Prefer an empty bank. To displace an occupied colder bank, missed bytes must also exceed a quarter of its recent savings.

CHECK.keys[b,c,d] Repeat an immutable indexed draw after publication with new instance positions. Verify topology identity and different placement bytes. Then vary only prefix, change the index buffer to DEFAULT and skip a sequence. Each independently challenges reuse. Count requested prefix plus index bytes separately from the cost of the privately retained page.

# BUS-06 | Pair a world with depth or two colors with each other
> player | MatchedFrame FramePublisher keyed mutex effects ground marks spares | SRC-04 CAP-10 BUS-02 BUS-07 BUS-08
@a P tests/DrawBatch.h 250-284,1912-1919,2654-2674
@b P tests/MatchedFrame.h 141-179,181-225,226-252
@c P tests/MatchedFrame.h 9-51,52-86,87-137
@d P tests/LabEyes.h 570-627
@e P tests/MatchedFrameTests.cpp 121-169,184-213
@f P tests/DrawBatch.h 1380-1398

## What the two handles mean

CODE.roles[a,b,c] The ordinary WORLD_FINISHED packet uses world color and linear depth. Single-threaded effect capture uses a colorPair, mapping the two positions to opaqueColor and surfaceColor. Ground mark runs can use begin and finish, retaining both producer keys across intervening draws. abandon releases both to zero if the second picture never arrives.

CODE.input[b] capture clears its output and checks context, sources, valid lens, positive zFar, matching dimensions, a single slice, mip and sample and ownership by the context device. Color must normalize to RGBA8 or BGRA8 UNORM. The second source needs R32_FLOAT or R32_TYPELESS for depth. For a color pair its original format must match the first before normalization.

CODE.publish[b,f] Each surface can reuse compatible storage after acquiring zero or reclaiming unread key one, with zero timeout. A replacement creates a new tag and a borrowed GetSharedHandle value. Failure to enter the second releases the first to zero. Both copies and successful releases to one precede the returned pair. The publisher owns these shared resources through import.

## Read both or leave the current sample unchanged

CODE.cache[c] read verifies destination context ownership and opens each plane with OpenSharedResource unless tag, handle and device all match a cached entry. Even a cache hit must validate dimensions and format and acquire key one. The tags identify resource incarnations. They remain stable across repeated publications into the same resources.

CODE.atomic[c] The consumer builds a temporary Sample. A first lease defaults to releasing one if the second open fails. Both successful acquisitions precede the two private copies. It then changes both release keys to zero and moves the sample into the result. The lease destructors call ReleaseSync without propagating a return status.

LIMIT.identity[b,c,e] Keys and descriptors alone cannot authenticate that two arbitrary, equally shaped handles came from the same scene. Correctness depends on carrying the producer's packet intact and on its reuse protocol. A cached handle or tag alone cannot identify a camera sequence.

## Reuse private pictures without overwriting an old scene

CODE.spares[c,d] LabEyes can retain four spare destinations per scene plane in each lane, and one for eligible effect and mark planes. The spare must match device, extent and format. Both the picture and view must appear unheld beyond the list's own references. Reuse still creates a fresh shader resource view. Additional allocations remain possible when every spare is held.

CODE.sequence[d] The main read gates effect import. An effect must match the main sequence. A color pair admits separately matching mark runs. A color and depth effect instead needs a usable calibrated projection for slope and offset. Initialization failure clears the pending light sample.

CHECK.second[c,e] Exercise the fixture's malformed second plane after acquiring the first. Verify that the preceding result survives and that the untouched pair can still be read once. Hold three earlier scenes while rotating private destinations and inspect both resource and view identity. These are assertions to exercise, with no device result implied.

# BUS-07 | Transport material blocks, displacement and light
> player | BlockTicket SharedBlocks SharedLight AtlasStrips comparison texture pool | CAP-08 CAP-09 CAP-11 BUS-04 BUS-06 BUS-08
@a P tests/BlockTicket.h 19-52
@b P tests/SharedBlocks.h 25-74,92-187,219-246
@c P tests/SharedBlocks.h 285-327,373-400,418-428,468-503
@d P tests/SharedBlocks.h 533-556,579-644,654-707,736-785
@e P src/TransferBudget.h 7-19
@f P src/Addon.cpp 839-854
@g P tests/SharedLight.h 16-53,54-103,114-194,195-258
@h P tests/SharedLight.h 261-304,306-403
@i P tests/NativeStereo.h 1382-1389,1400-1458
@j P tests/LabEyes.h 632-655
@k P tests/LabEyes.h 324-333

## Pack material images by storage unit

CODE.pages[a,b,c] BlockPublisher groups BC1 and BC4 into eight-byte cells, BC2, BC3 and BC5 into sixteen-byte cells. Resource format must match the view or its typeless family. The GPU block path requires full four-by-four blocks. It packs by height on 2,048-cell rows. Extra authored mips can stop early, leaving the base level usable.

MATH.allocation[a,b] The common color heights of 1,024 and 1,536 plus 256 normal rows yield 20 and 56 MiB per allocated page respectively. Four lazy displacement pages at 2,048 square and four bytes per cell permit another 64 MiB. Two optional color pages at 2,048 by 256 allow 4 MiB more. These are logical payloads before private copies, resource overhead or a second capture lane.

CODE.seal[a,b,c] Displacement has a distinct limit of 192 fields. Block and color images share a 2,048 count. The producer keeps a page keyed while appending and publishes ready only after releasing one. Cancellation releases zero and fails the ticket. A ready page may be reclaimed at key one only with sole ticket ownership. A reader in progress prevents reuse.

CODE.read[d,i] NativeStereo deduplicates images across regular draws and surfaces, including vertex fields and extra maps. BlockReader verifies counts, format, extent, pitch and every tail rectangle. One ticket owns each group. After claiming ready to reading, the reader acquires key one, copies rectangular regions into private textures and releases zero. Failed group transfer clears that group's destinations.

## Price retention separately from transfer

CODE.pool[d,e,f,k] Each of two block readers can retain at most 6,336 entries, with separate 128 MiB field and 160 or 288 MiB payload allowances per reader. Across two fully populated readers those allowances total 576 or 832 MiB, excluding allocations outside these pools. Extra retention begins when the least of local headroom, commit headroom and available memory reaches 5,120 MiB. It can persist down to 4,096 MiB. Addon checks on entry and at intervals of at least ten seconds while capturing.

CODE.leases[d,h] A private block destination is reused only when free and matching its key. Ordinary idle storage ages out after four imports or twelve with extra capacity. LightPool separately keeps up to six leases per reader, clears slots on device or description change and can allocate outside those slots. Retaining a scene can keep a texture alive after pool eviction.

## Decode the special images

CODE.light[g,i] A primary t14 light must be BGRA8 UNORM with eligible source descriptor and area at least 512 squared. Additional roles include reflection, a square RG32F atlas, R32_FLOAT comparison data, a sun map and light patterns. The per-role readers validate the expected types. Optional normal and sun evidence depends on a private primary light.

CODE.atlas[g,h] For the atlas, strips of at most 256 rows carry raw 64-bit words. The direct shared BC1 representation uses four times the width and height. A fallback uses RGBA16_UINT sharing. Failure of a direct ticket disables that representation for subsequent publication. Ordinary failed tickets can disable the publisher. The NT handles are owned by LightHandle.

LIMIT.return[h,j] open claims a fresh ticket and key one. copy expects the matching immediate context. A wrong context can return false while the lease is still held until reset, destruction or a valid copy. A missing required comparison view contributes to the importer's incomplete condition.

CHECK.strip[c,d,g,h] Exercise a 513-square RG32F atlas with distinct last-row words in both transports. Compare private bytes across the final short strip. Separately corrupt one block tail coordinate and hold another page's lease. Inspect validation failures and verify that the valid prior private image stays unchanged.

# BUS-08 | From decoded rows to a scene the eyes can adopt
> player | CapturedBatch queuedBatch followingBatch importedBatch consumedBatch BuildScene | SRC-08 CAP-12 BUS-01 BUS-03 BUS-06 BUS-09 EYE-01
@a P tests/CapturedBatch.h 30-79,80-119
@b P tests/DrawBatch.h 1069-1109,1134-1204,1246-1278
@c P tests/LabEyes.h 454-481,494-525,546-548,570-626
@d P tests/LabEyes.h 632-691,877-896
@e P tests/LabEyes.h 257-297,943-994,1095-1155,1178-1216
@f P tests/LabEyes.h 815-851,1355-1375,2121-2130
@g P tests/DrawBatch.h 1655-1668

## Finish the CPU packet before waking the reader

CODE.rows[a,b] The worker finishes indices in joint staging order, then stably separates surface-only rows before fitting the regular mesh. It carries scene and lane IDs, camera, avatar, effects, intervening intervals, motion evidence and transfer tickets together. A corrected camera updates matched and effect metadata. Intervening intervals that cannot align to that camera lose their draws.

CODE.result[b,g] A required initial calibration without learned primary programs blocks publication. Diagnostic recalibration outside learning and required startup needs nonempty mesh vertices. Other accepted packets need fitted parts. The worker sets published and completed before the timestamp and queue exchange. readyForImport can therefore be true just before an actual take succeeds.

CODE.queue[a,b] publishBatch under batchMutex writes the atomic front unless ordered overlap already has a front or follower, in which case it exchanges the follower. Replacements are counted. The function notifies after releasing the lock. takeBatch moves the follower forward atomically with removing the current front. Preserving order depends on admission limits. This is a two-position queue, with replacement possible.

## Import before deciding to show

CODE.receive[c,d,e] beginImport refuses when this cycle already imported, a build future remains valid, failure is set or discard is active. After taking a packet, it records building and uses the low lane bit for reader caches. It copies shared lights, blocks and vertices, then attempts matched images and effects. Ordered times separately expose sealing to read, read to publication and publication to receipt.

CODE.withhold[d] A requested vertex ticket without a private buffer or comparison image without a private view makes this check incomplete. With a live scene, an incomplete or withheld disputed packet can release the producer by setting importedBatch while retaining both old eyes. A stopped or misplaced panorama refresh can also call rejectFront. Neither outcome means the new geometry was shown.

CODE.build[d,e] BuildScene owns the device, batch, private light views, optional reusable renderer and program cache. It initializes NativeStereo asynchronously. Continuous live replacement outside a fixed panorama, including eligible front refresh, can acknowledge import immediately after scheduling. On the first build the same early acknowledgement cannot be assumed.

## Decide once for the pair

CODE.adopt[e] prepare latches one map cutoff and checks a ready future. A completed obsolete scene can retire to spare storage and acknowledge import while the old pair remains held. In the ordinary replacement path, adoption moves geometry, lighting, time and sequence together. A newly queued packet can be deferred until after projection when a fresh walking pair is available.

LIMIT.ack[a,d,f] On the nonreplay right-eye path consumedBatch receives the scene ID and shown is assigned here only for a displaying owner. A hidden or stale private pair may also acknowledge consumption without presentation. During discard, retireIfClosed checks outstanding retirement and builder readiness before releasing caches. These counters cannot demonstrate an OpenXR submission.

CHECK.window[a,b,d,e,f] Hold pair ten live, publish eleven and twelve in order, then force eleven's comparison import to fail. Verify that twelve moves to the front, eleven can be acknowledged and ten remains the displayed scene. Cut off twelve at the map boundary while its builder runs. Check import, consumption, shown and display-pair identity separately.

# BUS-09 | From a requested pose to two finished world eyes
> player | headThread WorldThread WorldInbox WorldRequest PairWake Event | BOOT-01 BUS-08 BUS-10 EYE-01 TIME-01 XR-01
@a P src/Session.cpp 35-52,1557-1589,1678-1701
@b P src/Session.cpp 841-881,908-924,1830-1836,2042-2047
@c P src/WorldInbox.h 10-78
@d P src/WorldThread.h 34-96,116-149,244-274
@e P src/WorldThread.h 275-356,369-414
@f P src/WorldThread.h 441-479,496-527,558-580,593-632
@g P src/WorldThread.h 646-669,717-775,777-825,838-894
@h P src/PairWake.h 6-39
@i P CMakeLists.txt 173-190,1187-1196
@j P src/WorldPace.h 45-55

## Establish who renders the world

CODE.owner[a,d,e,i] Session defines GW2VR_HEAD_THREAD for the lab core outside simulation and eye audit. The session-start headThread setting and feature level at least 11.0 gate initialization. The separate worker obtains the headset adapter and creates its own D3D11 device and context, requesting levels 11.1 then 11.0. Its Eyes instance sets displays false. The headset retains its own display context.

CODE.pose[b,d] Session asks for a later pose at predicted display time plus world lead. xrLocateViews must succeed with two positions and orientations marked valid. Otherwise it uses the current poses with zero lead. The request also carries settings, room transform, frame metadata, output dimensions, format and separate prepare, geometry and hold choices. If the headset made no request during a refresh, Session posts an empty request.

CODE.inbox[c,d,g] WorldInbox has three storage positions but one pending request. A post swaps writing and pending under batchMutex and wakes batchChanged. take swaps in a posted request and extracts commands. Later poses replace a pending pose while the active reader retains its request. Recenter and missing-projection commands survive pose replacement. Missing projection advances a serial.

## Obtain a destination before issuing either eye

CODE.turn[f,g,i,j] A wanted, unused tick with no flying pair establishes availability. WorldPace::turn also requires the deadline or an allowed early window. The latter needs preparation, geometry, zero easing, own-load accounting, no discard and packet readiness. Waking a builder only requests another check. Timeline lead is test-only. Three exchange slots do not imply three simultaneous submissions. A failed draw drops the reserved slot and defers the due time four milliseconds.

CODE.live[d,g] The worker calls prepare when requested and requires geometry for a live result. Otherwise it needs hold permission and successful hold. It records visit, command serial, generation, request and lead times, room, size and whether this is a held image. The picture sequence comes from the eyes after drawing, so a newer request can reuse earlier geometry.

CODE.surfaces[e,g] Each eye has shared color, R16_FLOAT depth and tiled nearest-depth R32_FLOAT output. The optional before-water R16_FLOAT picture is lazy. Allocation changes advance an image revision. The worker draws both widened views and stores depth before ending the pair. The texture flags here use ordinary shared resources. Explicit completion tracking protects their reuse.

## Confirm the GPU result

CODE.proof[f,g,h] End precedes PairWake flush. A context supporting Flush1 can wake through a Windows event, with waits of one millisecond. Otherwise plain Flush submits the work. The worker polls its event query without flushing. S_OK promotes the slot. Pending for at least 100 ms triggers one additional Flush. More than 2,000 ms since submission raises failure.

CHECK.pause[c,f,g,h] Hold the display on generation A. Post requests B then C and a missing-projection command before the next take. Verify that C carries the new command serial, B is superseded and no late wake marks a still-pending slot ready. Include a long CPU build before submission to separate build time from the GPU timeout.

# BUS-10 | Return a displayed pair only after its last sample
> player | PairExchange HeadView DisplayRetirement GPU query Shown Resting | BUS-08 BUS-09 TIME-01 EYE-01 XR-01
@a P src/PairExchange.h 18-88,119-177
@b P src/HeadView.h 14-26,55-83,95-125,139-161
@c P src/HeadView.h 220-238,274-280
@d P src/DisplayRetirement.h 6-65
@e P src/Session.cpp 828-829,883-888,909-925,991-1019
@f P src/Session.cpp 1562-1571,1678-1698,1732-1746,2073-2087
@g P src/WorldThread.h 93-96,144-149,171-182,262-274

## Track ownership independently of the camera

CODE.states[a,g] PairExchange has three slots. begin moves Free to Drawing or returns minus one. sent moves Drawing to Sent and assigns increasing order. The completion transition promotes only uncancelled, open submissions newer than shownThrough. A dropped Sent slot still waits for proof. A dropped Drawing slot can return directly to Free.

CODE.take[a,b,f] At the display boundary Session leases one pair for both eyes. take selects the greatest order among Ready slots. Other unseen ready slots become Free and count as skipped. An earlier Shown slot becomes Resting. Without a ready replacement, take returns the existing shown index or minus one. A late completion below the selected order cannot resurrect an older image.

CODE.open[b,e,f] HeadView caches shader resource views by slot and image revision. A new revision reopens both eyes and every present optional solid handle. Failure stops the worker path. Selection alone does not establish a live world. Session also checks visit identity, held state, parking time, command serials, live status and status age below 1,000 ms.

## Track actual use on the display device

CODE.sample[c,e] draw marks use before warp. It can try the source position if following the current position fails. Session clears the target black when both attempts fail. A frame that called draw can therefore require retirement tracking even when no world pixels survived. After eye submissions, headView.mark precedes Flush.

CODE.marker[b,c,d] DisplayRetirement records a slot's last use as the next query serial. Eight markers can be outstanding. If full, it keeps that serial and sets missing. Otherwise it ends the corresponding query. A replaced slot is immediately returnable only when its last use is already covered by done, including a selected pair never sampled.

CODE.poll[b,d] poll walks completion queries in order without forcing a flush. A pending oldest marker blocks advancement. Once capacity exists, missing coverage triggers a single catch-up End and Flush even if there is no new picture. Only waiting slots covered by completed markers call rested to reenter Free.

## Distinguish a lease from displayed content

LIMIT.show[a,f,g] The exchange increments shown on selecting a new ready slot. Session calls world show after xrEndFrame with the pair only for projected geometry. The matching visit then contributes its picture sequence. A selection, command submission and actual optical display remain different observations.

CODE.failure[b,d,f,g] A failed display query or at least 2,000 ms continuously pending on the oldest query calls world.fail. The worker records the first reason and stops. After worker exit, Session retires display views, drops the pair, restores its fallback priority request and flags renderer change unless already discarding.

CHECK.saturation[a,b,d] Exercise eight outstanding marks, sample once more and replace the shown slot. Complete one query and issue no more display draws. Verify one catch-up marker and no reuse until that marker completes. Separately retire while a pair is Drawing and complete it later. The late completion must never become the selected image.

# BUS-11 | Publish a screen, a world or just the hand and HUD
> player | Bridge SharedFrames cameraOnly pointerTile panel UI supersession generation | SRC-04 SRC-09 SRC-10 BUS-06 BUS-12
@a P src/Bridge.h 30-65,98-112,138-174
@b P src/Addon.cpp 1877-1914
@c P src/Bridge.cpp 31-68,70-119,121-154
@d P src/Bridge.cpp 156-204,298-357
@e P src/Bridge.cpp 358-423
@f P src/Bridge.cpp 424-460
@g P src/HudHandoff.h 4-17
@h P src/PointerPatch.h 9-25
@i P tests/BridgeTests.cpp 631-642,686-702,725-775

## Consume the pending world exactly once

CODE.latch[a,b,d] onWorld first discards the pending token, then copies eligible color and linear depth privately and records camera, lens, registration and positive far distance. publish exchanges that distance for zero before trying the frame lock. A second publish without a qualifying world has no pending distance. The separate coverWorld route restores saved color to the game target and can issue another token.

CODE.epoch[c,d] A transition from having a world to losing it, or at least 1,000 ms since the previous publish attempt, increments generation. Desk motion, hand tracking, camera history and the flat-frame counter update before the frame lock. Contention can therefore advance the pose and invalidate an older world without delivering any new pixels.

CODE.output[b,d,e] The game back buffer needs an accepted single-sample, single-mip, single-slice 8-bit SDR family. A positive far plane additionally requires the saved world to belong to the publishing device for stereo. Camera-only transfer requires nativePair and ordinary gameplay. Otherwise choose full stereo or flat. A qualified flat-panel atlas must be stacked BGRA8 UNORM at the prescribed multiple of screen height.

## Select only the planes needed

CODE.layout[c,e,f,g] Ordinary stereo uses final screen, earlier world and linear depth in planes zero to two, optionally changed HUD in three. Flat uses final color with optional stacked panels in one. Camera-only uses zero for the depth crop and one for changed HUD. With neither pixel request it can publish just metadata.

CODE.pointer[e,f,h] Coordinates in the half-open unit square select the corresponding depth texel. A crop of at most 128 by 128 slides inside the actual depth extent. PointerRect.local rejects unrelated samples and returns texel-center coordinates inside the tile. Cropping changes neither the recorded full screen size nor the original cursor position.

CODE.hud[c,e,f] HUD checks include generation and freshness, screen extent, row layout, format and owner. copyHud copies the main area, optional lower window, lettering and a bounded region around valid isolated labels with a one-pixel guard. Upload depends on layout identity relative to the selected destination.

## Bound supersession

CODE.standby[d,e,f] A waiting packet normally blocks the producer. The exception requires a newer ordinary native HUD in the same generation, matching surfaces and at most 16,777,216 HUD texels. Two pending packets suppress another write while the newest remains current 90 ms ahead. A standby allocation exception postpones that attempt for 30 seconds. Only a completed write swaps the slots.

CODE.locks[c,f] Both producer and reader acquire key zero without waiting for the required range. A timeout returns false and the scope releases earlier keys. Other non-S_OK acquisition results throw. Nonempty copies trigger Flush. The successful write increments copied and marks ready. These legacy DXGI handles live with their textures.

CHECK.hidden[f,g,h,i] Alternate visible and hidden cursor packets while advancing HUD sequence. Verify that a hidden cursor with changed HUD touches only plane one and the next visible cursor returns its own depth crop. Change just the UI extent while a packet waits. The standby override should decline.

# BUS-12 | Read a coherent bridge sample through contention and maps
> player | Reader transfer HudHandoff Pickup generation staticSource cameraOnly | SRC-07 SRC-10 BUS-09 BUS-11 XR-01
@a P src/Bridge.cpp 31-33,104-154
@b P src/Bridge.cpp 463-499
@c P src/Bridge.cpp 501-564
@d P src/HudHandoff.h 4-35
@e P src/Bridge.cpp 567-604
@f P src/Session.cpp 1818-1850,1905-1913
@g P tests/BridgeTests.cpp 710-724,725-775,807-837,864-893

## First decide whether old content is still legal

CODE.reader[b,f] Session passes staticSource and geometrySelected into Reader.update. The latter argument is named keepFlat inside the reader. Session subsequently uses reader.frame, even when update returns false. A selected camera-only sample or the complete final, world and depth set qualifies as source. A fresh flat picture alone can leave immersive projection unavailable.

CODE.lock[a,b] The reader normally takes the frame lock. A nonstatic, already camera-only reader with keepFlat may use try_lock and increment busyWriter on contention. It still checks whether the held sample should be invalidated before returning false. This protects the display from a long producer Flush under those specific conditions.

CODE.age[a,b] A different generation always makes an incoming sample stale. For a nonstatic source an age of at least 1,000 ms also does. A previously held, generation-matching flat screen with neither depth nor world and zero zFar can survive the age check when keepFlat is true. A waiting packet does not receive that exemption.

CODE.reject[b,e] A stale front packet or camera-only packet after leaving the corresponding mode clears both ready flags. An older standby independently loses readiness on stale metadata or missing or expired HUD. reset clears generation-specific tracking and both slots, increments the generation and zeroes transfer counters.

## Follow the packet through both attempts

CODE.pickup[b,d] pickup tries latest first. Success with both ready clears both and counts Advanced. If latest is busy and the older read succeeds, Fallback clears only the older ready flag. Both busy leaves the queue intact. The newer packet remains first on the next attempt. Single success needs no fallback.

CODE.import[a,c,d] A hidden camera pointer without HUD can replace just frame metadata. Other reads open shared handles for the selected packet, caching an alternate set when switching compatible slots. Private textures and shader views remain on the XR device. Download of HUD is decided against copiedHud, which tracks the layout actually resident there.

CODE.sample[c,e] The required range is locked before copies. The final sample exposes no full-screen color for camera-only mode and no world view unless full stereo. A mapped hand can advance through latest only with compatible width, height, epoch and orbit. Incompatibility hides the cursor instead of projecting a newer compensated pixel onto older imagery.

## Distinguish a stalled writer from a lost world

CODE.transition[e,f] Session resets heading and surround on loss of source, invalid lens, generation change, demo or nonimmersive state. A separate world worker receives missingProjection and returns a serial. The direct renderer receives the corresponding call in its own thread. A valid sample after a gap can therefore need a new pair.

CHECK.map[b,d,g] Leave a world packet unread. Cross a map boundary while attempts to publish map and resumed gameplay both fail. The resumed reader must invalidate the old generation. Then deliver a complete world again. Separately stall the writer in a same-generation camera-only transfer and inspect busyWriter and the retained frame before declaring loss of source.
