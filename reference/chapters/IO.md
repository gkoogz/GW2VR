# IO-01 | Which DLL a Windows process actually loaded
> base | DLL search System32 loader dependency redirection runtime MSVC | BOOT-01 BOOT-02 BOOT-07 IO-02 IO-03 PKG-04 PKG-06
@a W io.search
@b W io.load
@c W io.runtime
@d P src/host/Proxy.cpp 47-63,75-104,174-193,198-226
@e P src/host/SystemD3D.h 7-22
@f P src/host/GrLoader.cpp 76-101
@g P CMakeLists.txt 7-20
@h P installer/Probe.cpp 434-451

## Separate the request from the resolved image

SPEC.selection[a] A full path selects a specific library location. A bare name invokes the process's search rules. For an unpackaged desktop process those rules can consider redirection, API sets, side-by-side manifests, the loaded-module list, known DLLs and a package dependency graph before the executable directory. A file beside the game establishes a candidate.

SPEC.dependencies[a,b] Dependent names receive their own resolution. LOAD_WITH_ALTERED_SEARCH_PATH on an absolute module path starts the directory portion of the alternate search with that module's directory. The LOAD_LIBRARY_SEARCH flags offer another mechanism. DLL_LOAD_DIR temporarily includes the named module's folder for dependencies. SYSTEM32 is narrower than DEFAULT_DIRS, which also includes the application directory and user directories.

CODE.split[d,e,f] When the proxy runs, its own module path supplies the folder and role. System forwarding and optional successor loading specify paths with altered search. The core load combines DLL_LOAD_DIR with SYSTEM32. The managed Good Render load combines DLL_LOAD_DIR with DEFAULT_DIRS. Private D3D device construction explicitly seeks the system module and caches the device creation function.

INFER.failure[a,b,d,e,f] An observed system device on the headset side does not identify the DLL that handled game startup. Likewise a successful proxy load leaves the core's imports unresolved until that core loads. Resolve each edge independently. One missing transitive dependency can give a different result on two machines with identical package bytes.

## Locate the real redistributable dependency

SPEC.runtime[c] For the compatible family of recent Microsoft C++ toolsets, the redistributable must be at least as new as the newest relevant tools used by the components. A common major runtime number alone is insufficient evidence of compatibility.

CODE.notice[f,g,h] The project requests a static multithreaded C++ runtime for its targets. The installer separately compares three system DLL versions with the Good Render linker version. The Good Render load path maps ERROR_MOD_NOT_FOUND to a runtime explanation. Neither that error nor the linker heuristic names a particular missing dependency.

CHECK.chain[a,b,d,e,f] Compare the observed image paths for the game import, optional successor, system graphics library, core and managed renderer. At a failing edge record the exact loading API, flags, resolved parent, dependency status and immediate error. Distinguish a disabled marker, a missing image, a module which loaded without the expected export and a successfully started renderer which never produced a callback.

# IO-02 | Loader lock, borrowed modules and deliberate pinning
> base | DllMain GetModuleHandleExW PIN unload lifetime overlay coexistence | IO-01 IO-03 IO-04 BOOT-03 BOOT-06 BOOT-07 BOOT-09
@a W io.dll
@b W io.module
@c W io.pin
@d W io.modules
@e P src/host/Proxy.cpp 75-103,202-235,289-307,388-392
@f P src/host/Host.cpp 165-202,211-223
@g P src/host/GrLoader.cpp 76-82,112-145
@h P src/panes/InputThread.cpp 66-75,173-185,369-382
@i P src/panes/WindowCapture.cpp 860-878,883-902
@j P src/DragAxis.h 2880-2894

## Establish the execution context before waiting

SPEC.lock[a] Windows invokes DllMain with the loader lock held. Microsoft's guidance recommends minimal work there, deferring initialization, avoiding nested library loads and avoiding synchronization with other threads. A lock held by a different thread that also needs the loader can turn a wait into a deadlock.

CODE.start[e] The proxy's DllMain remembers its own module on process attach and returns. The core load is deferred until a swap-chain callback. System and successor lookups can still load libraries while forwarding exports. Being outside this proxy's DllMain does not establish what code called the export.

SPEC.references[b,c] A GetModuleHandle result is borrowed. An unqualified basename can be ambiguous when multiple locations supplied matching names. GetModuleHandleEx can identify the containing module from an address. UNCHANGED_REFCOUNT leaves its reference count alone. A successful PIN holds the module for the rest of the process.

## Distinguish discovery from lifetime protection

SPEC.enumeration[d] Windows reports module-list storage in bytes. A caller can compare required size with supplied capacity to detect a short list. Concurrent module loads and unloads can interfere with the enumeration. A single call does not create permanent ownership of the images it observed.

CODE.coexist[f,g] otherLoader scans at most 1,024 handles and treats enumeration failure as a reason to be patient. Matching non-system loader names without the host marker can defer local Good Render startup by 5,000 ms. The separate foreign check accepts a served link or a different GoodRender.dll module. A transient observation can change the next tick's state.

CODE.pin[e,h,i,j] Factory watching requires a successful pin before altering a table. The input worker obtains an unchanged-reference module for normal hook setup. On a 500 ms shutdown wait failure it requests a pin and abandons the loop. Capture can similarly request a pin before detaching a late worker. Drag teardown requests one when callback access has not drained.

LIMIT.timeout[h,i,j] These fallback calls do not branch on pin success. Requesting residency does not prove that the thread completed, the callback became unreachable or all allocations were released. Conversely, a still-loaded module after cleanup can be intentional.

CHECK.lifecycle[c,e,h,i] In a controlled helper, distinguish ordinary join, delayed completion and timeout. Observe module identity, pin result, last callback, worker termination and logical stop separately. A repeat-start failure in a session marked spent has a different cause from a module missing at initial load.

# IO-03 | What crosses a 64-bit graphics export boundary
> base | ABI x64 GetProcAddress ordinals exports registers GetLastError | IO-01 IO-02 BOOT-02 BOOT-03 BOOT-06
@a W io.abi
@b W io.export
@c W io.error
@d P src/host/ProxyStubs.asm 1-41,93-106
@e P src/host/Proxy.cpp 20-46,104-146,204-235,326-386
@f P src/host/Proxy.def 1-32
@g P CMakeLists.txt 120-137
@h P src/host/Entry.h 6-19

## Resolve the incoming contract before following the call

SPEC.arguments[a] The default Microsoft x64 convention assigns the first four argument positions to registers. Integer and pointer positions use RCX, RDX, R8 and R9. Floating-point positions use the corresponding XMM registers. Later arguments live on the stack after the space reserved by the caller. Those input registers may change across another call.

CODE.first[d,e] On an unresolved assembly entry, first reserves 0x88 stack bytes, saves the four integer and four vector registers, passes an index to gw2vrResolve and restores the incoming registers and stack before jumping to the resolved address. A populated slot jumps directly. Neither route needs a C++ signature for the untyped forwarded name.

SPEC.exports[b] GetProcAddress matches named exports exactly, including case. An ordinal uses a number associated with the export table. Sparse ordinal numbering can lead to a non-null value even for an absent function, so an address by itself can be weak evidence about the intended entry.

CODE.numbers[d,e,f,g] The build generates numbered NONAME entries and matching stubs. At runtime byNumber uses the selected system image's export table, checks the ordinal index and looks for a matching name in the proxy's role-specific list. A recognized name resolves back through the proxy's named entry. It does not infer a name from equality of function addresses.

## Separate dispatch failures from host-start failures

CODE.routes[e,f,h] An ordinary assembly name resolves directly to the system role. Typed graphics wrappers can first consult the optional chained module. If resolution fails, a missing stub returns E_NOTIMPL. That fallback is declared with an HRESULT return and cannot establish identical failure semantics for every undocumented signature. The separate core startup contract carries its own size, ABI and result enum.

SPEC.errors[c] Windows last-error state belongs to the calling thread. Consult it immediately when a function's documented result makes it meaningful. Another API on the same thread can overwrite it, including on success. A wrapper can also restore the incoming value deliberately.

CODE.zero[e] onSwapChain records the loader error as zero when it has a module, then queries the start export. If that export is missing, the failure note can still show zero. The wrapper later restores the saved incoming thread error. This is a distinct incident from failure to load the file.

CHECK.probe[b,c,e,f] With a test module lacking the startup entry, observe the module handle, export result, logged number and caller's preserved error separately. For dispatch, compare a supported typed name, its matching ordinal and an untyped system name. Record the selected role and final module before interpreting return codes.

# IO-04 | A shared object name cannot identify its producer
> base | MumbleLink mapping GoodRender Nexus mutex Local Global session | IO-02 IO-05 BOOT-05 BOOT-08 SRC-06 SRC-07 PKG-07 USER-04
@a W io.map
@b W io.name
@c W io.mutex
@d W io.view
@e P src/host/Mumble.h 12-31,38-78
@f P third_party/good_render/good_render.h 230-284,290-321
@g P src/host/Instance.h 7-25
@h P src/IconPlace.cpp 31-47
@i P installer/Flow.cpp 5-16,37-46
@k P installer/Probe.cpp 453-460
@j P src/host/Host.cpp 125-128,334-342,490-504

## Learn what succeeds before interpreting the bytes

SPEC.scope[b,c] Client processes normally use a session namespace for named kernel objects. Local and Global distinguish session scope from a shared system namespace. A named mutex creation can return an existing object and report ERROR_ALREADY_EXISTS. That object persists while a handle remains. Name, ownership of a mutex wait and identity of a producer are different facts.

SPEC.mapping[a,d] CreateFileMapping with INVALID_HANDLE_VALUE and a size requests paging-file backing. A new mapping starts with zeroed pages. Opening an existing named mapping preserves its size. Mapping a view is a subsequent operation. Coherent views of the same local backing enable sharing, with no promise that an entire application-level record changed in one operation.

CODE.instance[g,i,k] Instance::claim uses a Local name incorporating the game PID and treats an existing mutex as a competing instance. It need not acquire the mutex to hold the name. Setup instead creates a Global mutex derived from eight digest characters of a normalized, lowercased folder path and waits with zero timeout. Canonicalization failure selects lexical normalization. A second process looking at the same installation is a different problem from two modules in one process.

## Follow three independent uses of mapped state

CODE.game[e,j] The host requests 5,460 bytes under MumbleLink or a selected command-line name, unless disabled. It can be first to create the mapping. Failure to obtain a view still leaves callers an aligned blank buffer. Presence samples the owner PID and changing tick, then derives motion and gameplay. A non-null data pointer is insufficient.

CODE.service[f] Good Render uses a PID-qualified GW2GoodRender.v1 block. The v1 suffix describes the shared layout. A separate range advertises supported Moment versions. A subscriber claims a slot and sets its callback last. View failure closes the mapping handle. Normal close unmaps and closes. An allocated block can have no serving producer.

CODE.overlay[h] The icon placement helper periodically tries opening DL_NEXUS_LINK_ plus the game PID for reading. It closes that handle immediately and reads a QuickAccess rectangle from a changed Nexus imgui.ini separately. The shared name can be present while rectangle data are missing or stale.

CHECK.signature[e,f,h,j] Compare a newly created blank game page, a moving tick with another PID, an existing Good Render mapping with zero served versions and a readable Nexus name without a settings file. Record mapping status, view status, owner, version interval, tick change and first usable callback independently. Each case can explain a different apparently missing feature.

# IO-05 | Account, registry view and folder determine which state changes
> base | LocalAppData RoamingAppData HKCU HKLM WOW64 profiles ReplaceFileW | IO-06 IO-07 USER-01 USER-02 PKG-03 PKG-09 PKG-13
@a W io.known
@b W io.reg
@c W io.profile
@d W io.move
@e P installer/Probe.cpp 60-72,375-395,404-439,461-484
@f P installer/Flow.cpp 60-78
@g P src/host/Host.cpp 109-120
@h P src/Addon.cpp 2684-2704
@i P src/Settings.cpp 117-121,231-251,345-364
@j P src/distribution/Service.cpp 43-79,82-97,119-132
@k P src/IconPlace.cpp 49-78

## Decide which identity selected each path

SPEC.user[a,b] A null token passed to SHGetKnownFolderPath requests the current user's folder. For redirected registry keys a process normally sees its own architecture's view. The WOW64 selection flags request a particular view and do not change shared keys. A registry result needs both a hive and the relevant view.

CODE.discovery[e,f] Setup queries the current user's registration path and both machine Uninstall views, plus the two machine views for the ArenaNet location. Its OpenXR notice targets the 64-bit machine view. It can discover a game from graphics XML below RoamingAppData. Registration deliberately writes the 64-bit view in the selected user or machine hive.

CODE.graphics[e,k] A separate runtime helper reads APPDATA from the process environment and forms a specific graphics XML filename. It checks a write timestamp when DPI exceeds 96. Discovery uses a known-folder call and scans multiple filenames. Success finding a game through an XML file leaves the icon alignment reader's actual input unresolved.

CODE.ownership[g,h,j] The standalone host resolves the GW2VR settings root below the game installation and redirects its own Good Render settings below runtime/GoodRender. The distribution worker resolves LocalAppData for its private GW2VR directory. A profile copied between game directories can change VR preferences independently of that user's local activation and play counter.

## Distinguish first write, replacement and fallback

SPEC.replace[c,d] ReplaceFile can generate a backup on the same volume. Its merge-ignore flag tolerates some metadata failures. Documented failure states differ in which names remain. MoveFileEx with replacement requests replacement of an existing destination when access permits. It does not take a separate backup filename.

CODE.save[i] Settings::write closes a temporary file before touching the main name. If the old file starts with the keyed marker, it tries ReplaceFileW with the .bak name. Otherwise or after failure it falls back to MoveFileExW with replacement. Success on that second call does not establish a freshly updated backup.

CODE.read[i] The next load prefers a keyed main file, then a keyed backup, then legacy text. isKeyed checks only the first whitespace-delimited word. A syntactically plausible but incomplete main file can win over a richer backup. An orphan .tmp is outside this selection.

CHECK.reconcile[e,f,g,h,i,j] Compare two disposable installation roots under one account, then model the same root under a different known-folder result. Track chosen settings, registration hive and view, local activation root and backup bytes after each save. A persistent app-list entry and a changed active profile can both be valid observations.

# IO-06 | File identity, sharing rights and the limits of a rename
> base | CreateFileW sharing volume serial index ReFS reparse FlushFileBuffers | IO-05 IO-07 IO-08 PKG-03 PKG-07 PKG-08 PKG-13 PKG-16
@a W io.fileid
@b W io.createfile
@c W io.flush
@d W io.move
@e W io.rename
@f P installer/Probe.cpp 73-80,253-283,325-365,375-382
@g P installer/Apply.cpp 6-35,205-251
@h P src/distribution/Delivery.cpp 147-201,293-318,371-386
@i P src/distribution/LicenseStore.cpp 36-58,87-135
@j P tests/LicenseStoreTests.cpp 123-150

## A path string can answer the wrong question

SPEC.identity[a] BY_HANDLE_FILE_INFORMATION provides a volume serial and high and low parts of a file index. Microsoft describes comparing these values from two open handles to test identity on one machine. It explicitly qualifies this on ReFS, where that 64-bit index is not guaranteed unique and FileIdInfo exposes a 128-bit identifier.

CODE.equality[f,h] Discovery compares the game executable identity to collapse duplicate candidates. The updater checks both directory and executable identity around parent exit. Delivery separately compares game and private storage ancestors to reject overlap. All three use the shorter identity. Their claims are bounded by the filesystem and what remained open during the comparison.

SPEC.sharing[b] A CreateFileW request specifies desired access and what sharing the caller will permit. Delete access includes rename. FILE_FLAG_OPEN_REPARSE_POINT requests the reparse point itself when applicable. A caller must still establish what object it obtained. A final-component flag alone gives no evidence about other components previously resolved.

CODE.holds[f,h,i] The discovery identity helper requests no data access and permits read, write and delete sharing. The updater instead retains selected directory handles without delete sharing. Its verified staged image permits read sharing. The installer after game exit attempts a separate read of the game executable with no sharing. Each constrains a different interval.

## Decide how much completion a return code buys

SPEC.files[c,d,e] FlushFileBuffers asks for the specified file's buffered data to be written. MoveFileEx has a separate write-through option. FILE_RENAME_INFO carries a byte length and replacement choice. Refusing replacement causes a collision with an existing target to fail. None of these contracts groups unrelated files and registry values into one operation.

CODE.operations[g,i] Installer writes are flushed before their write-through moves and final digest checks. The journal coordinates reversal. License import writes, flushes, seeks, compares and requests a rename on the same temporary file handle. Its replacement flag depends on prior inspection. An access conflict can occur after the verification step.

CHECK.share[f,i,j] Hold a disposable destination open for reading with only read sharing. Verify a second read, then observe a replacement attempt and compare original bytes. Release the handle and repeat. Distinguish a failed write probe, a failed final rename and a successful rename followed by a later verification failure. Preserve the filesystem type and relevant share flags.

# IO-07 | Consent, dialog completion and shell launch are separate
> base | UAC asInvoker TaskDialogIndirect runas ShellExecuteExW COM STA | IO-05 IO-06 IO-08 PKG-02 PKG-04 PKG-09 PKG-12 PKG-13
@a W io.uac
@b W io.shell
@c W io.shellex
@d W io.task
@e W io.uiprompt
@f W io.com
@g W io.dialog
@h P installer/setup.manifest 2-9
@i P installer/Main.cpp 64-84,179-204,232-263,272-298
@j P installer/Ui.cpp 10-38,41-78,80-105
@k P src/distribution/LicenseStore.cpp 137-174,180-209
@l P src/distribution/Service.cpp 128-143
@m P installer/Probe.cpp 356-373
@n P installer/Flow.cpp 37-63

## Distinguish an administrative request from an elevated process

SPEC.elevation[a,b,c] asInvoker requests the starting process's permission level. The shell's runas verb requests administrative launch through UAC. SEE_MASK_NOCLOSEPROCESS requests a process handle, which the caller must close if supplied. Some shell operations can complete without returning such a handle.

CODE.retry[h,i,m,n] Setup requests asInvoker and checks the token on entry. A denied write probe or machine-scope requirement can lead the interactive path to offer elevation. It reconstructs the options with /go, invokes ShellExecuteExW with runas and requires a process handle. It waits for that child, reads its exit code and closes the handle. A missing handle maps to Cancelled.

SPEC.dialog[d,e] TaskDialogIndirect uses common controls version six and returns an HRESULT separately from the selected button, radio choice and verification checkbox. A button callback can return S_FALSE to keep the page open. This makes pressing a button different from completing an action.

CODE.events[i,j] show maps dialog API failure to IDCANCEL. During progress, cancellation asks the worker to stop, disables the button and returns S_FALSE. Later a timer can reenable the control and issue a closing click after completion. In a failure investigation retain the original HRESULT and actual worker result as well as the button ID.

## The picker and browser can outlive a click

SPEC.apartment[f,g] COM initialization belongs to the calling thread. Repeating compatible initialization can return S_FALSE and still requires a balancing uninitialize. An incompatible model can return RPC_E_CHANGED_MODE. The modal interface distinguishes cancellation by its HRESULT.

CODE.picker[i,j,k] Ordinary setup calls CoInitializeEx without branching on the result. Its browse helper can return an empty path after creation failure or cancellation. License selection instead checks apartment initialization on its worker, maps cancellation separately and uses a message-only timer window to request closure during shutdown.

CODE.open[b,i,l] ShellExecuteW success is indicated by a value greater than 32. The checkout worker tests this value. Interactive setup asks the shell to open a runtime link or log without following through to installation or viewing. Opening a URL cannot establish that a purchase, prerequisite installation or file import completed.

CHECK.responses[b,c,i,j,k] In a mock shell and dialog harness compare a failed task dialog, cancelled picker, elevation return without a process handle and successful browser opening followed by no further action. Preserve which program could still be running and which code path can actually observe its result.

# IO-08 | Process identifiers, inherited handles and signal ordering
> base | CreateProcessW parent PID PROC_THREAD_ATTRIBUTE_HANDLE_LIST events | IO-06 IO-07 PKG-09 PKG-10 PKG-17 OS-13
@a W io.process
@b W io.procid
@c W io.inherit
@d W io.event
@e W io.wait
@f W ms.waitmulti
@g P src/distribution/Delivery.cpp 237-291,293-318
@h P installer/Probe.cpp 253-275,285-319,324-355
@i P installer/Main.cpp 85-107,130-164,300-305
@j P tests/DeliveryTests.cpp 236-279

## Place the first and last observable facts

SPEC.process[a,b] CreateProcessW can return before initialization finishes. A required library can still fail to load. A PID identifies a process through its lifetime. Process and primary thread handles can remain valid until closed after termination. The numeric ID, a handle held across a wait and a completed transaction therefore offer different evidence.

SPEC.handles[c,d] The handle-list process attribute selects real inheritable handles and requires inheritance enabled for the child creation call. A manual-reset event remains signaled until reset. It can release a waiter which starts after the signal. Passing a decimal value in text does not by itself confer an inherited handle.

CODE.transfer[g,h] The game's launcher constructs a two-entry list with separate ready and accepted events. It sends their values in the child's environment and retains its own handles. Setup checks inheritance flags and initial nonsignaled state before using them. It also inspects parent creation time, direct ancestry and image identity. These checks have independent failure paths.

## Resolve simultaneous signals by array order

SPEC.order[e,f] A zero-time single-object wait tests current state. In a wait for any of several objects, Windows selects the first signaled member in array order when more than one qualifies. Timeout and failure have distinct results outside the ordinary successful object indices.

INFER.parent[f,g] The game lists child exit first and readiness second. If both are signaled at the same observation, the readiness branch loses. Even a readiness result triggers another immediate child-liveness check. A helper that exited cleanly without starting its wait can still leave the game reporting Unconfirmed.

INFER.child[d,f,h] The child lists acceptance before parent exit. If both qualify when checked, acceptance wins. The later unbounded wait can already be satisfied by that same parent's exit. An earlier parent exit observed alone fails the initial handshake. Arrival order and array order both matter in a reproduction.

CODE.other[i] Installed-copy removal takes a different route. The first program returns after launching a temporary copy. That child may wait up to 15 seconds on the original PID if it can open the process. It does not implement the updater's acceptance exchange.

CHECK.signals[g,h,j] In a synthetic helper, test silent exit, readiness followed by immediate exit, accepted readiness with a long-running parent and both events visible at the next wait. Record wait-array indices and the final installed digest. Scheduling is an intermediate observation even when the parent-side handshake succeeded.

# IO-09 | What Windows verifies for a license or an update
> base | BCrypt CNG ECDSA P256 SHA256 MSDelta caller buffer status | IO-06 IO-10 PKG-11 PKG-13 PKG-14 PKG-16 USER-17
@a W io.import
@b W io.verify
@c W io.delta
@d P src/distribution/Trust.cpp 10-52,55-90
@e P src/distribution/LicenseStore.cpp 65-85,212-234,246-255
@f P src/distribution/Manifest.cpp 45-74,76-114
@g P src/distribution/Service.cpp 171-182,280-325
@h P src/distribution/Delivery.cpp 320-341,353-369
@i P tests/ManifestTests.cpp 121-158

## Keep format, authority and verification results distinct

SPEC.key[a,b] Windows CNG exposes separate operations for importing a public key and verifying a signature. The ECC public input includes a header followed by key data. For ECDSA the caller passes the digest of the message under the agreed hash algorithm. The API can return a distinct invalid-signature status. It does not select a release channel, product or license policy.

CODE.import[d,g] The distribution layer requires lowercase hexadecimal public coordinates, constructs the P-256 public blob and attempts the import. Its key holder destroys an imported key when it goes out of scope. A malformed field and a provider or import failure can all leave an authority unusable. Startup also checks for a configuration conflict before enabling its actions.

CODE.calls[d,e,f] The two readers use different envelope tags, bounds and authority objects. Both pass an exact byte slice for SHA-256 processing and decode the signature into a fixed buffer. The helper maps an empty body, failed conversion, hashing failure or failed verification to false. It does not propagate the provider status to the menu.

INFER.message[d,e,f,g,h] A license status of Invalid can arise before verification, including a length or line-ending mismatch. An update status of Unverified can come from syntax checks after a valid signature. The visible label is insufficient to localize a provider error. Retain the failed operation and status category without recording private input bytes.

## Follow the verified length into the destination buffer

SPEC.delta[c] The Windows SDK declaration for ApplyDeltaProvidedB distinguishes the source, delta and caller-provided target storage. The last argument counts target bytes. The function returns a Boolean status. A caller retaining that memory controls when to expose it to the next step.

CODE.target[f,h] The updater requires a signed length, matching base and patch digests, permitted delta metadata and a matching declared target size before allocating that output. A successful MSDelta result still passes through the full artifact length and digest comparison. Only the accepted candidate is exchanged into the output.

CHECK.cases[e,f,h,i] Separate a missing authority, malformed document, valid document at the installed version, missing transport response and reconstructed bytes inconsistent with the signed target. Record which operations ran and whether any publishable output survived. The caller should never treat the Boolean delta success alone as permission to launch a setup program.

# IO-10 | WinHTTP has a callback lifetime beyond a request handle
> base | WinHttpOpen NO_PROXY WinHttpReadData callback deadline drain TLS | IO-08 IO-09 PKG-12 PKG-15 PKG-16 BOOT-09
@a W io.httpopen
@b W io.httptime
@c W io.httpredirect
@d W io.httpread
@e W io.httpclose
@f W io.httpflag
@g P src/distribution/HttpTransfer.h 8-82
@h P src/distribution/Delivery.cpp 29-87,111-145
@i P src/distribution/Service.cpp 216-261
@j P tests/HttpTransferTests.cpp 23-73,74-123
@k W io.httpconnect
@l W io.httprequest

## Decide whether a failure predates payload verification

SPEC.route[a,b] NO_PROXY requests direct resolution. WinHttpSetTimeouts accepts separate millisecond values for name resolution, connecting, sending and receiving. The asynchronous session flag requires completion handling. The four timeout arguments do not specify an overall limit on all redirects, retries, callbacks and cleanup.

SPEC.protocol[f,k,l] Selecting the default HTTPS port, 443, does not establish secure transport by itself. The request's SECURE flag asks for TLS semantics. Session options restrict permitted versions and Windows Schannel configuration can restrict them further. An accepted option cannot establish which protocol was negotiated.

CODE.request[g,h] The worker requests direct mode with timeouts of 4, 5, 5 and 8 seconds. It asks for TLS 1.2, including 1.3 when the SDK flag exists. A failed option call gets a 1.2-only attempt. It requests a secure GET, disables built-in redirection, authentication and cookies and queries numeric status after header completion. A browser with different proxy settings can follow a different route.

SPEC.length[c,d] WinHttpQueryHeaders reports string lengths in bytes excluding the terminating wide null on success. An asynchronous WinHttpReadData caller supplies a null bytes-read output and observes the callback instead. A zero-length read completion marks the end of the response. An outstanding request can also complete with an error notification.

CODE.buffer[g,h] The location path divides the returned byte count by the wide character size after a divisibility check. The body path issues one bounded read and waits for the expected callback before proceeding. The callback records length and status, then signals the worker. A completed send alone carries no proof of a valid status or body.

## Keep the code and its state alive

SPEC.teardown[e,f] Closing an asynchronous request can cancel work while the callback remains reachable after close returns. The session option WINHTTP_OPTION_UNLOAD_NOTIFY_EVENT supplies an event that Windows sets after the session's last callback has completed. That event must remain open until signaled.

CODE.ownership[g,h,i] The transfer owns both its block and event handles. Local destruction closes request and connection before the session. When the session was established, the transfer requests an infinite wait for the unload event before releasing its events. It does not inspect the wait result. Stopping the distribution service joins its worker. A stop check in the normal poll loop is therefore separate from final callback retirement.

CHECK.split[g,h,j] A local test peer can stop after accepting, pause partway through headers or provide no body. Measure cancellation request, last callback, event observation and worker return separately. Repeat with a complete response spanning several blocks and with a malformed response. The fixture's cancellation and deadline thresholds describe the test harness. They do not bound every production shutdown.

# IO-11 | A message can traverse several window procedures
> base | HWND GWLP_WNDPROC subclass CallWindowProc dispatch overlay | BOOT-04 BOOT-05 BOOT-06 IO-12 IO-14 IO-15 HUD-07
@a W io.setproc
@b W io.callproc
@c W io.iswindow
@d P src/host/Host.cpp 230-272,503-509
@e P src/host/Window.cpp 30-43,113-134,285-307,345-394
@f P src/host/Window.cpp 437-443
@g P src/host/MenuInput.h 8-24,54-59
@h P src/Addon.cpp 76-91

## Identify the predecessor before counting handlers

SPEC.chain[a,b] Changing GWLP_WNDPROC subclasses a window. Messages a subclass does not handle should continue to the prior procedure through CallWindowProc. That prior value may be meaningful only to the Windows helper. The helper can also perform character-set conversion. Directly interpreting every prior value as an ordinary function address is unsafe.

SPEC.result[a,c] SetWindowLongPtr returns the previous value on success. Zero can also indicate failure, so the documented disambiguation clears last error before the call and checks it afterward. A positive IsWindow check is momentary. Handles can be recycled and windows on another thread can disappear.

CODE.install[d,e] attach checks whether the window is Unicode and records the currently installed procedure. It also looks up the class procedure and uses it as the game's own destination when its address falls within the executable image. Otherwise that destination falls back to the current procedure. A stored predecessor can therefore differ from the destination intended for game-only steering.

LIMIT.ready[a,e] The attachment path publishes a current window and issues SetWindowLongPtr before logging readiness. It does not inspect the replacement return. That log line is weaker evidence than observing the new procedure receive an actual message. A later overlay can also change the first procedure reached.

## Follow an event through the chain

CODE.sequence[e,g,h] The procedure snapshots its predecessor. A matching thread-local camera dispatch goes directly to that predecessor. Otherwise close and focus notices precede registered callbacks. The add-on callback can consume sizing and pane messages before ordinary shortcut handling. The host checks its own shortcuts and menu before passing unclaimed messages.

CODE.callback[e,f] Within the add-on callback convention zero means consumed. Within sendToGame a missing destination returns zero, while a called procedure returning zero is normalized to one. A trace with only the integer return and no function identity can invert the interpretation.

CODE.detach[e] Detach restores the saved procedure only when GW2VR is still first. Otherwise it records that its procedure remains in the chain and forwards while inactive. Reattachment checks for an already present layer before inserting again. WM_NCDESTROY clears the stored window in the matching record.

CHECK.order[b,c,e,h] In a disposable host window instrument a predecessor, GW2VR and a later overlay. Compare an unhandled message, a consumed message and a release. Detach in both orders. Look for duplicate delivery, missing releases, stale destination handles or a forwarding cycle after reattachment.

# IO-12 | A posted layout change still needs a matching presentation
> base | PostMessageW SetWindowPos WM_NCCALCSIZE timeout layout resize | IO-11 IO-13 OS-10 HUD-06 USER-08 LIFE-06
@a W io.post
@b W io.sendtimeout
@c W io.setpos
@d W io.nccalc
@e W io.setproc
@f P src/AspectWindow.h 42-65,77-117,119-161,185-209
@g P src/AspectWindow.h 210-267,269-333
@h P src/Addon.cpp 76-91,2292-2300,2318-2321

## Separate request, dispatch and application

SPEC.post[a,b] PostMessage queues work for the thread that created the destination window and returns without waiting for processing. SendMessageTimeout has a synchronous return path. For a receiver on the same queue it calls the procedure directly and ignores the timeout. A numeric timeout is meaningful only with the actual dispatch relationship.

CODE.request[f,h] The game-frame path requests a layout for an active immersive mode other than Depth, subject to available window callbacks. AspectWindow tracks the target handle, selected layout, issue time and Waiting state. Failure posting the command becomes Refused. A queued command carries little payload because the desired state can change before dispatch.

CODE.owner[f,g] The handler requires the selected target and current request state. Installation requires a process-owned top-level window, a nonminimized state and execution on its owning thread. A waiting change can be cancelled after 2,500 ms or when no longer requested. A late dispatch can therefore encounter a zero request and restore instead.

## Relate the outer frame to what the game draws

SPEC.frame[c,d,e] Some style changes need a frame update. SetWindowPos with SWP_FRAMECHANGED causes WM_NCCALCSIZE even without a size change. A procedure handling that message can determine the client area. The lParam structure depends on wParam. Position, activation and stacking order can be controlled separately.

CODE.fit[f,g] The add-on saves original style and placement, removes selected frame bits and requests a monitor-sized outer rectangle without activation or Z-order change. On an exact matching proposed outer rectangle it supplies the smaller client box inside it. It verifies both client dimensions and the screen position of its origin. A width below 800 or height below 600 is refused.

CODE.return[f,g,h] Applied geometry still needs both reported buffer and client dimensions to match the expected pair. A continuing mismatch beyond 1,800 ms requests restoration and marks failure. Focus loss or minimization clears the mismatch timer. A different monitor, minimized state or missing foreground can change the evaluation. stop uses a 1,000 ms SendMessageTimeout request and then clears its target without branching on that result.

CHECK.timeline[a,b,f,g] In a hidden-window fixture separate command acceptance, command dispatch, client measurement and matching buffer report. Delay one step at a time. A queue stall and a game continuing to present its old dimensions trigger different guards. Verify style and placement after stopping, including the minimized case.

# IO-13 | A desktop pixel, a client pixel and an interface scale
> base | DPI DWM GetWindowRect ClientToScreen coordinate virtualization | IO-12 IO-14 IO-18 IO-19 HUD-06 HUD-13 USER-04
@a W env.dpi
@b W io.dpicontext
@c W io.dpiMon
@d W io.rect
@e W io.client
@f W io.clienttoscreen
@g P src/IconPlace.cpp 49-78
@h P src/IconPlace.h 65-73
@i P src/panes/WindowList.cpp 45-69,180-196
@j P src/panes/WindowCapture.cpp 608-614,803-823
@k P src/panes/DeskWorker.cpp 86-108,333-343
@l P src/AspectWindow.h 107-117,215-237

## Write down the reference space before subtracting rectangles

SPEC.geometry[d,e,f] GetClientRect starts at local zero and reports width and height in right and bottom. ClientToScreen translates a point into screen coordinates. GetWindowRect instead reports an outer rectangle, can include invisible resize borders and is virtualized for DPI. DWM extended frame bounds omit those borders and are not adjusted for DPI. The bottom-right pixel of a RECT is excluded.

SPEC.awareness[a,b] GetDpiForWindow depends on the target window. An unaware target reports 96, a system-aware one reports system DPI and a per-monitor-aware one reports its monitor DPI. An invalid window can return zero. SetThreadDpiAwarenessContext changes the calling thread and returns its previous context or null on invalid input.

CODE.panes[i,j,k] The capture and desktop workers request per-monitor awareness version two. They do not check the previous context result. The window description and desktop geometry favor DWM bounds with GetWindowRect fallback. The capture state check obtains width and height directly from GetWindowRect. Even simultaneous valid results can refer to different rectangles.

LIMIT.query[c,i,j] WindowList tries a dynamically resolved GetDpiForMonitor call before falling back to window DPI and finally 96. Microsoft cautions against this monitor API on a per-monitor-aware calling thread. This is a concrete reason to compare returned DPI with observed captured geometry. It does not prove any particular machine returned a wrong value.

## Avoid applying the same multiplier twice

CODE.preference[g,h] The game icon helper samples window DPI but applies dpi divided by 96 only above 96 when the XML option indicates the game follows scaling. A missing or partial setting can leave the previous choice intact. That is an application alignment policy and can differ from the desktop's scaling policy.

MATH.example[g,h,i] With a measured 1,440-pixel window and reported 144 DPI, the pane description computes logical width as 1,440 times 96 divided by 144, or 960. A game icon with scaling enabled instead gets a factor of 1.5. Both calculations can be correct while a target point scaled in both directions at the wrong stage misses.

CHECK.transfer[d,i,j,k,l] Move a synthetic window between differently scaled monitors, including an origin left of the primary. Preserve signed coordinates, client origin, outer bounds, DWM bounds, capture dimensions and logical width before and after the change. Compare corner hits before adjusting a projected cursor or eye calibration.

# IO-14 | Foreground, keyboard focus and mouse capture can diverge
> base | GetForegroundWindow GetFocus GetCapture drag release WM_KILLFOCUS | IO-11 IO-13 IO-15 IO-18 OXR-05 HUD-07 CTL-05
@a W io.act
@b W io.focus
@c W io.capture
@d W io.release
@e P src/host/Window.cpp 44-96,149-165,200-256,258-273
@f P src/host/Window.cpp 285-343
@g P src/host/MenuInput.h 24-57
@h P src/Addon.cpp 2270-2289,2318-2320,2380-2388

## Ask the right question of the right thread

SPEC.focus[a,b] The foreground window is the one the user is currently working with. During activation changes the foreground query can temporarily return null. GetFocus instead observes the keyboard destination associated with the calling thread's queue. A null focus result on a helper thread can coexist with a focused game on another queue.

SPEC.capture[c,d] SetCapture targets a window belonging to the calling thread and returns the previous capture window. Foreground status constrains delivery when the cursor moves outside the window. GetCapture reports the calling thread's capture. A null result leaves open whether another thread captured the pointer. The user can still change foreground during a drag.

CODE.gates[h] The add-on compares the swap-chain output window to GetForegroundWindow when qualifying play, updating the requested client layout and reporting foreground status. Some decisions separately require Mumble focus and an awake XR session. An active session alone cannot settle the operating-system input question.

## Trace one press across a menu boundary

CODE.press[e] The host keeps separate bit masks for game-owned and menu-owned buttons. A press can start in the menu when its mouse flag or an existing menu press is active and the game owns no button. Once the game holds a button, entering the menu does not transfer that drag. The release follows the recorded owner.

CODE.take[e,g] The ordinary menu route requests capture outside the inbox lock only when the current thread reports none. It remembers whether the game window then holds capture. Release is conditional on that remembered request and current capture still matching. The separate physical widget route can hold its press without claiming a new game camera capture.

CODE.loss[e,f] WM_KILLFOCUS or application deactivation clears menu ownership, sends releases for down shortcuts and resets pending input. publishInput skips stale menu flags if a focus reset occurred during drawing. A release consumed by a registered callback can still be forwarded internally to the menu to clear its held state.

CHECK.drag[a,c,d,e,f] In a synthetic window start a drag in the game and cross the menu, then reverse the direction for a menu press. Repeat with deactivation between press and release. Observe each queue's capture, foreground HWND, internal owner masks, shortcut release and next frame's button state. A missing up event and a stale rendered button are different failures.

# IO-15 | Raw input has a header, a payload and a caller
> base | WM_INPUT GetRawInputData RID_HEADER RID_INPUT RAWMOUSE RIM_INPUT | IO-11 IO-14 IO-16 IO-17 HUD-07 CTL-05 CTL-11
@a W io.rawregister
@b W io.raw
@c W io.rawdata
@d W io.rawmouse
@e P src/host/Window.cpp 276-307
@f P src/DragAxis.h 2621-2649,2650-2687,2783-2794,2850-2878
@g P src/host/MenuInput.h 32-56

## The host and the game ask different questions

SPEC.owner[a] Windows directs each raw device class to at most one registered window in a process. A later registration can change that destination. Microsoft specifically warns libraries that registration can interfere with an application's input processing. A second listener which registers its own receiver can change the behavior under investigation.

SPEC.read[b,c] WM_INPUT supplies a handle in lParam. RID_HEADER retrieves identifying fields. RID_INPUT retrieves the packet. A successful size query with null data returns zero and writes the required byte count. A successful copy returns bytes copied. An error returns unsigned minus one. Foreground RIM_INPUT requires default window processing for cleanup.

CODE.menu[e] After earlier callbacks and menu handling, the host can divert WM_INPUT to DefWindowProc when separate Settings ownership is inactive. It takes this route only if the inbox wants the mouse, no game button is held and a header read returned exactly the expected size and identified a mouse. A short header leaves that shortcut unavailable.

CODE.caller[f] The drag code records the main executable's image interval and requests a hook on GetRawInputData. In player builds readMouse calls the original first. It leaves size queries, header reads, failed or undersized results, unexpected header sizes and returns to callers outside the image interval alone. A research probe can answer earlier in other builds.

## Follow the units into Settings

SPEC.motion[d] RAWMOUSE uses flags to distinguish signed relative movement from absolute positions. The system pointer speed setting does not scale raw movement as it does legacy mouse messages. Treating adjacent cursor positions as interchangeable with two raw deltas can change inferred sensitivity.

CODE.widget[f,g] With an active window, a complete foreground packet and the Settings route free of conflicting drags, physical relative counts move the hand. Absolute input uses the cursor position instead. A widget packet or movement without button flags can be consumed by clearing absolute flags, motion and button fields while retaining the returned byte count. A raw release can match an earlier press even after hover ends.

CHECK.payload[c,e,f,g] In a packet fixture vary caller interval, command, foreground code and declared size independently. Repeat a widget press with the raw release arriving after its window release. Compare return value, data bytes and hand movement. A successful full-length copy containing zero motion is a distinct outcome from a header-only read or failed copy.

# IO-16 | Which keyboard event has actually arrived?
> base | GetKeyState GetAsyncKeyState RegisterHotKey WH_KEYBOARD_LL WH_MOUSE_LL AltTab | IO-14 IO-15 IO-18 HUD-11 HUD-15
@a W io.key
@b W io.async
@c W io.keydown
@d W io.keyproc
@e W io.mouseproc
@f W io.regkey
@g W io.rawlist
@h P src/host/Window.cpp 149-187
@i P src/panes/InputThread.cpp 17-28,53-102,103-145,169-251
@j P src/panes/InputThread.cpp 256-327,333-355

## Three views of a held key

SPEC.state[a,b,c] WM_KEYDOWN records scan code in bits 16 through 23, extended identity in bit 24 and the prior down state in bit 30. GetKeyState changes with the calling thread's consumption of messages. GetAsyncKeyState uses its high bit for current down state. A failed asynchronous query can return zero, including on an inactive desktop.

CODE.chord[h] The host compares nine bits starting at bit 16 with the stored scan code. On a new press it requires exact Ctrl, Alt and Shift states from the message queue. A repeat cannot start a chord after the modifiers changed. An already active shortcut consumes repeated downs and its release, even if the modifiers have since changed.

SPEC.hooks[d,e] Both low-level hooks need a message loop on their installing thread. A keyboard callback precedes the asynchronous state update for the changing key. Excessive callback delay can silently remove a hook on Windows 7 and later. Windows 10 version 1709 and later cap the effective timeout at one second.

CODE.event[i,j] The helper takes the key identity and transition from the callback data. It consults the opposite Alt key for an Alt release and samples additional modifiers for panel keys. The window callback separately uses message bits and queued state. A new Alt press over 200 ms after installation and over 50 ms after the last heard down can flag a missed callback under its additional guards.

## Distinguish a refusal from a missing callback

SPEC.devices[g] GetRegisteredRawInputDevices returns the number of structures written on success. An insufficient array returns minus one and provides the required count. A failed query leaves registration status unresolved.

CODE.keeper[i,j] The 64-entry query treats failure or selected keyboard registrations as a reason to avoid the hook. That can produce GameReads. Otherwise an installed hook waits for observed activity. An installation failure or exhausted retry allowance can produce Refused. A new foreground transition can refresh the allowance.

SPEC.claim[f] RegisterHotKey with a null window posts WM_HOTKEY to the registering thread. MOD_NOREPEAT suppresses auto-repeat notifications. Existing registrations commonly block a claim. Microsoft reserves F12 for the debugger.

CODE.home[i,j] The separate return shortcut maps a scan code through a keyboard layout. It accepts unmodified function keys through F24, which includes F12. Eligibility does not establish successful registration. The helper releases a displaced claim and delays another attempt after failure.

CHECK.routes[h,i,j] Simulate a held key followed by a modifier, an ordinary first down, a refused home claim and a failed raw registration query. Record shortcut transitions, homeKey readiness and AltTab state separately. A working local chord can coexist with both global paths unavailable.

# IO-17 | Input accepted, movement delivered and click observed
> base | SendInput MOUSEINPUT CameraPackets GetMessageExtraInfo SetCursorPos ClipCursor UIPI | IO-12 IO-15 IO-16 IO-18 HUD-12 CTL-03 CTL-11
@a W io.input
@b W io.mouseinput
@c W io.cursor
@d W io.cursorclip
@e W io.post
@f P src/DragAxis.h 208-236,1515-1541,2641-2649,2737-2746
@g P src/panes/DeskWorker.cpp 120-126,196-211,261-267,292-298
@h P src/panes/InputThread.cpp 148-172

## Separate the notification from the movement

SPEC.stream[a,b,e] PostMessage queues a window message. SendInput inserts an ordered sequence into the input stream and reports the number inserted. MOUSEINPUT describes motion in dx and dy and provides a separate extra value. The insertion count does not report how a window interpreted that value or what action a game took.

CODE.motion[f] An initiating orbit reserves packed movement and posts a wake-up. A pending reservation can absorb another request. For an eligible relative move, the code initializes an empty mouse input, marks it as movement and carries an identifier in dwExtraInfo. It stores the requested displacement privately. The zero-initialized input itself carries no requested turn in dx or dy.

CODE.slots[f] CameraPackets accepts a nonzero vector within 48 counts on each axis. A 16-bit serial selects one of 16 slots using its low four bits. A matching identifier can be claimed once. The read rejects a clock strictly later than the recorded 85 ms deadline. Reuse can replace an unread entry even sooner.

CODE.consume[f] A matching foreground raw mouse packet must carry the tag with neither absolute motion nor button flags. After taking the slot, the reader validates the current left orbit or the ordinary orbit's state and deadline. It can write zero movement and count a stale move even after SendInput reported success.

## A desktop click uses different evidence

SPEC.access[a,c,d] Windows restricts inserted events to targets at equal or lower integrity. The result and last error do not uniquely identify blocking by UIPI. The cursor is shared. SetCursorPos takes screen coordinates, can fail and can land inside an existing clipping rectangle even if the requested point was outside it.

CODE.desktop[g,h] The desk helper places the cursor, publishes the selected window, enters Using and sends a tagged left-down and left-up pair. It does not check the cursor result or insertion count on this path. The mouse callback distinguishes the helper's tag from player movement when publishing hand state.

CHECK.outcome[a,c,f,g] With fake clocks and input ports, accept one camera event then expire its slot before a matching read. Separately allow a pane hit but clamp the resulting cursor position or return zero inserted events. Compare relativeMoves, delivered, staleMoves, desk mode and the target's received click. No single success value covers that chain.

# IO-18 | Returning focus when Windows can refuse activation
> base | SetForegroundWindow AllowSetForegroundWindow ShowWindowAsync WindowFromPoint ElevatedFront KeptFocus | IO-13 IO-14 IO-16 IO-17 IO-19 HUD-08 HUD-12
@a W io.fore
@b W io.allows
@c W io.show
@d W io.frompoint
@e W io.setpos
@f P src/panes/DeskWorker.cpp 7-47,53-89,127-181,196-235
@g P src/panes/DeskWorker.cpp 238-298,300-323
@h P src/panes/InputThread.cpp 230-240
@i P src/panes/Board.h 106-118

## Permission and the observed foreground window

SPEC.policy[a,b] Windows limits which process can set the foreground. Active menus, a lock held by the foreground process and recent user interaction all matter. Meeting the documented conditions can still end in refusal. AllowSetForegroundWindow requires existing authority and a grant can lapse on further user input or another grant.

CODE.shortcut[h] When the helper receives its registered home hotkey away from the game, it calls AllowSetForegroundWindow with the current process ID. It requests a desk return without checking the grant result. The deciding evidence comes from the later foreground checks.

SPEC.pending[c,d,e] A successful ShowWindowAsync starts an operation on the target queue. Asynchronous window positioning can likewise defer a requested change across queues. WindowFromPoint samples which window contains the point and excludes hidden or disabled windows. The sample has no hold on future window positions or activation.

## Entering a pane and returning to the game are asymmetric

CODE.enter[f] Entry first validates window, thread and process identity. It can refuse unavailable input, swapped buttons, elevated or unqueryable targets under specific checks, a hung target or a failed restore. The foreground predicate accepts a common root owner or process. Selection can therefore succeed while a dialog belonging to the application is in front.

CODE.attempt[f] The general bring path asks for activation and checks for up to 60 ms. It can try twice more using a small temporary layered window and a click with further foreground checks. It hides that window on exit. A covered destination can still refuse use. A temporary topmost request is undone on leaving.

CODE.return[g,i] A consumed click requesting Home must belong to the current focus serial and still qualify for ownership. After any game restore, the helper rechecks who is in front. It can make one direct activation request, waiting 500 ms if accepted or 120 ms otherwise. It avoids the helper click sequence on this route.

CODE.answer[f,g] The game itself must be foreground to receive restored client-relative pointer placement. After leaving, the helper answers success, ElevatedFront or KeptFocus from the observed foreground. Leaving by itself disarms input and lowers a temporary topmost window without choosing a foreground target.

CHECK.race[a,c,f,g] In a fake window service let restore succeed asynchronously while a third application gains foreground. Contrast a click return with a registered shortcut. Record serial, ownership before and after restore, number of activation attempts, final foreground and answer. Reject any test that equates a queued restore with a successful return.

# IO-19 | A window can be listed, covered and unable to supply pixels
> base | EnumWindows IsWindowVisible DWMWA_CLOAKED GetWindowTextW display affinity NoPicture | IO-12 IO-13 IO-18 IO-20 IO-22 HUD-09 HUD-10
@a W io.enum
@b W io.visible
@c W io.windowtext
@d W io.wintid
@e W io.dwm
@f W io.affinity
@g W io.setaffinity
@h P src/panes/WindowList.cpp 24-44,72-103,125-178,180-218
@i P src/panes/WindowCapture.cpp 251-254,349-378,803-824,1119-1129
@j W io.iswindow

## Discovery answers a narrower question than visibility

SPEC.enumerate[a,b,e] On Windows 8 and later EnumWindows covers top-level desktop application windows. A false callback can end enumeration early. IsWindowVisible tests visibility style through the parent chain. A fully covered window can pass. The Desktop Window Manager separately reports cloaking by an application, by the shell or by inheritance.

CODE.filter[h] The collection stops at 4,096 handles or earlier if collection fails. The worker excludes its own process, invisible, shell, cloaked and untitled candidates and recognized SteamVR processes. Explicit app-window style wins the remaining style test. Otherwise the window must be unowned and lack tool-window and no-activate flags. Recognition of SteamVR depends on retrieving the executable name.

SPEC.title[c] Reading window text in the same process can send WM_GETTEXT. A cross-process query can retrieve a caption but cannot generally inspect another application's control contents. An absent caption leaves the title path without identifying text.

CODE.describe[h] Examination skips the process's own windows before checking title length. Description reads into 256 wide characters, replaces control characters with spaces and separately records elevation, display affinity, scale and dimensions. Icon lookup can try timed messages, the class icon and an extracted program icon. An icon cannot certify caption contents.

## A previous handle or picture can outlive its meaning

SPEC.identity[d,j] GetWindowThreadProcessId supplies the creating thread and optionally the process. An invalid handle yields a zero thread ID. IsWindow is only a point-in-time check. A destroyed window's handle can be recycled.

SPEC.protection[f,g] Microsoft documents conditions on successful affinity queries, including a layered window and desktop composition. WDA_MONITOR can leave an empty representation while WDA_EXCLUDEFROMCAPTURE can omit the window altogether on supporting versions. These controls apply to specific capture interfaces. They offer no blanket guarantee of confidentiality.

CODE.state[h,i] The worker rechecks thread and process against the request. It marks guarded only on a successful nonzero affinity read. A later guarded result can end the session and set NoPicture while a prior view remains available as stale. A failed query supplies no affirmative statement of permission.

CHECK.change[h,i] Simulate a listed window with a live image. Return a guarded result, then a failed affinity query, then a different thread at the same handle across successive state checks. Record session closure, stale flag and refusal code alongside whether a previous picture remains readable. Avoid capturing real private content for this test.

# IO-20 | Starting Windows capture and requesting a border change
> base | GraphicsCapture.dll ActivateActCtx GraphicsCaptureSession CreateForWindow IsBorderRequired | IO-01 IO-02 IO-19 IO-21 IO-22 HUD-09
@a W io.actctx
@b W io.actctxoff
@c W io.capsupport
@d W io.caphwnd
@e W io.capthread
@f W io.capcursor
@g W io.capborder
@h P src/panes/SystemCapture.h 7-46
@i P src/panes/WindowCapture.cpp 560-583,608-633,641-673,688-706
@j P src/panes/WindowCapture.cpp 394-426,777-802,825-841

## One dependency inside a process with a local graphics loader

SPEC.binding[a,b] An activation context on the calling thread can redirect side-by-side bindings, including libraries resolved during a load. Activating pushes a stack entry. The cookie identifies its paired deactivation, normally in reverse order. Its scope is narrower than a process-wide replacement of DLL search behavior.

CODE.manifest[h] The capture helper creates a temporary manifest naming the system d3d11.dll, tries to activate it around a load of the system GraphicsCapture.dll and deactivates on return. It releases the context and attempts to delete the manifest. The function returns the library handle. File creation, full write, context construction and activation can all fail before that load.

CODE.start[i,j] The worker chooses the headset adapter by both LUID halves and creates a separate BGRA-capable device. WindowsDesktop retains a static result from the manifest helper but does not directly test that handle. It checks three dynamically resolved functions, activation factories, device support and the wrapped device in sequence. CaptureTrouble records the failing step and code.

## What successful setup permits

SPEC.version[c,d,e] GraphicsCaptureSession.IsSupported answers a device capability question. The free-threaded pool introduced in Windows 10 version 1809 removes the DispatcherQueue dependency. Microsoft lists version 1903, build 18362, for creating an item directly from a window handle. Pool support alone cannot establish that interop route.

SPEC.consent[f,g] Cursor inclusion and the capture border are different session properties. Borderless capture requires user consent through the documented access request and associated package capability. A denied request can leave the border visible even when setting the property succeeds. Another application can also require the border.

CODE.options[i] Creation uses the item size, two buffers and a free-threaded pool. The code tries optional interfaces for cursor and border suppression and ignores their setter results. It returns StartCapture status. This sequence contains no request for borderless access.

CODE.failure[j] A failed window start with E_INVALIDARG or a vanished window marks that refusal as local. Other failed starts can accumulate toward a worker shutdown after three counted failures. A successful open resets the count. A per-window attempt limit and 1,000 ms retry delay also apply.

CHECK.layer[h,i,j] In a mock capture service vary the manifest handle, a missing activation factory, support false, unsupported optional interfaces and a rejected border change. Record the first failing stage, StartCapture result and border observation separately. A visible border alongside a live pane can be consistent with every required call succeeding.

# IO-21 | Windows capture frames have a lifetime and two extents
> base | Direct3D11CaptureFramePool TryGetNextFrame ContentSize Recreate SystemRelativeTime | IO-19 IO-20 IO-22 HUD-09 ENV-11 BUS-01
@a W io.capguide
@b W io.capnext
@c W io.capresize
@d W io.timeabi
@e P src/panes/WindowCapture.cpp 305-312,472-498,499-550,641-648
@f P src/panes/WindowCapture.cpp 675-687,708-735,845-850
@g P src/panes/WindowCapture.h 25-34,55-73

## Borrow the surface, then keep an independent result

SPEC.frame[a,b] TryGetNextFrame can return null from an empty pool. A returned frame checks a buffer out of the pool for its lifetime. The capture surface uses the pool dimensions. Larger content is clipped. Smaller content can leave undefined pixels around the valid rectangle. ContentSize supplies the intended extent for copying.

CODE.newest[e,f] The worker reserves a free transfer slot before polling. It tries up to eight acquisitions, releasing a previous frame when a newer one arrives. An empty result or a failed acquisition ends the loop. A previously acquired frame can still win. Failure to extract its texture, content size or time, or a dimension below one, releases it and returns false.

CODE.copy[e,f] Copy bounds use the smaller of content and remaining texture extent after offsets. A start outside the texture or either bounded dimension below 32 fails. A successful send schedules a copy, possibly through a reduced image, ends a query and flushes. The worker releases the capture frame separately from later polling of that transfer query.

SPEC.time[a,d] SystemRelativeTime uses the performance-counter clock. The Windows ABI TimeSpan duration counts 100 ns units. The raw duration therefore needs conversion before comparison with milliseconds derived from the counter frequency.

MATH.age[e,f,g] A timestamp of 12,500,000 units represents 1,250 ms. At 1,291 ms on the worker clock the inferred age is 41 ms, exceeding the strict 40 ms threshold for early polling. An age of exactly 40 ms takes the usual pacing branch.

## Diagnose a clipped edge that never regrows

SPEC.discard[a,c] Recreate replaces the frame pool with the specified device, pixel format, buffer count and size. Existing frames are discarded. Queue continuity across that operation is unsafe to assume.

CODE.resize[e,f] After an eligible content change remains for 150 ms the worker calls resize. Capture releases its frame and returns whether Recreate succeeded. The caller updates poolWidth and poolHeight without testing that result. The first observed texture size and the last requested size can therefore describe different realities.

CHECK.growth[e,f] Start with an 800 by 600 pool. Supply 1,024 by 768 content and force Recreate to fail. Hold that content size steady and compare recorded pool size, actual texture description, copied rectangle and subsequent resize attempts. A further size change can reveal a retry path that an unchanged oversized frame would miss.

# IO-22 | A popup picture can start as an entire monitor
> base | CreateForMonitor MonitorFromWindow IntersectRect menuIds Piece popup privacy | IO-13 IO-18 IO-19 IO-20 IO-21 HUD-09 HUD-12
@a W io.capmon
@b W io.monwin
@c W io.rectint
@d W io.dwm
@e W io.rect
@f P src/panes/DeskWorker.cpp 74-118
@g P src/panes/Types.h 8-12,99-107
@h P src/panes/PaneRoom.cpp 402-420,431-432,448-459
@i P src/panes/WindowCapture.cpp 239-250,394-417,472-498,740-770
@j P src/panes/WindowCapture.cpp 813-840,934-952,1119-1129,1145-1149
@k P src/panes/WindowCapture.cpp 641-642,694-706

## Locate the active popup path

CODE.select[f,g] The desktop worker enumerates windows until reaching the selected one. It considers visible related windows, filters known cloaks, transparent styles and unsuitable captions, and keeps up to three qualifying rectangles at least 32 by 16 pixels. The identifiers combine the menu range with low handle bits. Thread and process travel separately with each request.

CODE.request[g,h,i,j] PaneRoom places these menus among ordinary wishes at rank zero and 30 requested pictures per second. The worker selects piece for IDs at or above menuIds. Drawing retrieves them through Reader::window. The empty WindowCapture::popups and Reader::popup methods would give a misleading answer if inspected in isolation.

SPEC.monitor[a,b] CreateForMonitor targets a display. MonitorFromWindow selects the monitor having the largest intersecting area. The nearest-monitor fallback applies when there is no intersection. A minimized source uses the window rectangle from before minimization.

SPEC.rectangle[c,d,e] DWM extended frame bounds are in screen space. A fallback GetWindowRect may have different border and DPI behavior. IntersectRect computes rectangular overlap. The result says nothing about which application supplied the displayed pixels inside it.

## Reason about what the capture device can see

CODE.crop[i,j,k] Piece saves one monitor rectangle at startup and creates a capture item for that monitor. It acquires the whole frame before querying current popup bounds. An empty intersection releases the frame. Otherwise the monitor origin is subtracted to obtain texture offsets and the overlap determines copy size. Its resize method simply reports success.

INFER.scope[a,b,i] A popup straddling displays can lose part of its contents. A move wholly off the chosen monitor can leave no intersection. Unrelated visible content inside a sampled rectangle could be included. The cropped output width does not establish the original capture scope.

MATH.cost[i,j,k] The room estimate uses window dimensions. A 320 by 200 menu contributes 512,000 bytes to its two full-size queue terms. Two 3,840 by 2,160 monitor buffers at four bytes per pixel have a nominal payload of 66,355,200 bytes. Actual allocation, sharing and residency require separate measurement.

CHECK.extent[f,h,i,j] Use synthetic monitor textures with distinct corner colors. Move a popup across the join, then fully onto the other monitor. Compare stored monitor, sampled rectangle, forwarded picture dimensions and stale state. Include a 20-pixel-high menu that can enter the candidate list yet fail the 32-pixel copy minimum.
