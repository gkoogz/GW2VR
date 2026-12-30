# PKG-01 | Build four embedded resources and install five files
> player | Setup package embed checksum fixture GoodRender licenses installer | BOOT-01 BOOT-07 PKG-02 PKG-05 PKG-11 OPS-01
@a E PKG26
@b P installer/CMakeLists.txt 1-33,35-87,90-113,118-141
@c P installer/Embed.cmake 1-44,45-64
@d P installer/Payloads.cpp 7-23
@e P installer/Main.cpp 272-311,321-346
@f P installer/Flow.cpp 5-16,35-45
@g P installer/Licences.cmake 1-33
@h P installer/Checksum.cmake 1-3
@i P src/host/GoodRenderRelease.cmake 1-2
@j P tests/InstallerE2E.cpp 229-253

## Trace the artifact from the configuration

RECORD.identity[a] The day-zero receipt identifies the GW2VR-Setup target, Release configuration and BUILD_TESTING off. It reports an installed 12,110,336-byte setup executable matching the installer digest, a 10,726,400-byte standalone core and a 167,424-byte proxy. It also records the Good Render DLL, bundled notices and fixed-shader digest. This identifies one package and its observation boundary.

CODE.rows[b,c,h] The build creates a per-target, per-configuration list. The first entry has an empty destination because planning will choose the loader slot. The others target the standalone core, runtime/GoodRender.dll and LICENSES.txt below addons/GW2VR. Embed computes each size and SHA-256, assigns RCDATA IDs beginning at 101 and generates a table plus resource script. A separate post-build step writes the executable's .sha256 sidecar.

CODE.render[b,c,i] The real target requires the proxy, core and a supplied Good Render binary. During embedding a non-stand-in must have exactly one row at the expected Good Render path matching the pinned 1.14.1 digest. Merely finding a file at the configured location satisfies an earlier and weaker check.

CODE.notices[g] Licences combines matching project and third-party texts, including named sections for Good Render, Dear ImGui, the add-on API header, OpenXR loader and MinHook. The list comes from matching files in the source tree. A section title does not establish runtime loading of the named component.

## Distinguish three different validations

CODE.container[d,e] openPackage reads embedded data, checks sizes and hashes and obtains the Good Render linker version and licence text. The ordinary modifying path then reads its own executable with a 256 MiB ceiling and adds that file as the fifth payload under setup/GW2VR-Setup.exe. The generated install record is a separate transaction output.

CODE.kind[b,c,f] Only a non-stand-in Release build gets the production version-resource kind. With testing enabled and Good Render absent, CMake selects GW2VR-Setup-Fixture and embeds a stub. carryOut rejects test packages when Gw2.dat exceeds one MiB. SetupTestA and SetupTestB have separate definitions for fault injection and different payload lists.

LIMIT.verify[d,e,j] /verify checks the embedded package and modern dialog support. It can succeed with a test-files marker before game discovery, transaction planning or installed-file validation. Comparing the trusted receipt against actual managed files is a separate check. The shippedTest fixture also specifies import-table, export, notice and round-trip assertions.

CHECK.boundary[b,c,d,e,f] In a disposable build vary one input at a time. A missing dependency with testing off should stop configuration. Wrong real Good Render bytes should stop embedding. A mismatched resource and table should fail openPackage. A self-consistent stand-in can reach verification yet fail the large-archive gate.

# PKG-02 | Setup entry, consent, cancellation and exit codes
> player | wWinMain TaskDialogIndirect quiet verify elevation setup log | PKG-01 PKG-03 PKG-04 PKG-07 PKG-09 PKG-10
@a P installer/Core.h 108-123
@b P installer/Core.cpp 448-520
@c P installer/Main.cpp 14-50,64-84,272-346
@d P installer/Main.cpp 120-177,179-268
@e P installer/Ui.cpp 8-39,41-78,100-105
@f P installer/Flow.cpp 94-135,138-185,203-239
@g P installer/setup.manifest 2-9
@h P tests/InstallerTests.cpp 108-127

## Identify the entry before interpreting the result

CODE.parser[a,b] The default mode is Install with registration enabled. Ordinary options are case-insensitive and normalize hyphen prefixes. Different explicit modes conflict. /dir and /log require values. Chaining, downgrade, settings deletion, keeping older copies disabled and skipping registration are independent choices. The /waitpid grammar is a narrow separate form. Production parsing rejects test-only options.

CODE.start[c,g] Setup requests asInvoker in its manifest. It selects system DLL search, parses arguments and determines actual elevation. Ordinary paths initialize apartment-threaded COM and open a log. It resolves explicit paths before moving the working directory to the system directory. The update-on-exit route omits shared temporary logging.

CODE.logging[c] The ordinary default is GW2VR-Setup.log under the path returned by GetTempPathW. An existing log over one MiB is recreated. Smaller logs append local timestamps and UTF-8 lines. Opening failure silently disables logging. A missing log alone cannot establish that setup never ran.

CODE.early[c,e] /verify returns before ordinary game selection. modernControls checks the loaded common controls library, version at least six and the TaskDialogIndirect entry point. /licences or /licenses writes the embedded text to a temporary GW2VR-Licences.txt and requests a shell open. That branch returns Done even if the helper could not open a file.

## Follow the interactive decision

CODE.preview[d,f] A preview can lead to choosing a folder, updating or repairing, removing, or approving a loader chain or older version. Chain and downgrade dialogs default to cancellation. Preview details omit directory steps and suppress a drop followed by replacement at the same path. The later transaction recomputes the plan.

CODE.wait[d,e,f] withProgress starts a worker and displays progress through a callback timer. Closing a running page sets the cancellation request and disables the button. The owner joins the worker. GameRunning can enter a separate wait page that checks for closure at roughly one-second intervals. NeedsAdmin can prompt a runas relaunch with /go and propagate the child's exit code.

## Decode the result, including partial outcomes

CODE.codes[a,c,d,f] Done is zero, Failed one, Cancelled two, BadCommand three, NoGame four and GameRunning five. NeedsAdmin is six, NeedsChain seven, NewerInstalled eight, NotRestored nine, FilesLeft ten, Damaged eleven and Busy twelve. Removal can finish while preserving changed files. Registration failure can accompany a successful file operation.

CHECK.grammar[b,c,d,h] Round-trip a path containing spaces and a trailing separator through quoteArg and CommandLineToArgvW. Distinguish conflicting modes, absent values and a production test-only option from a valid command with an invalid game directory. The former should fail parsing. The latter reaches folder handling and in quiet mode returns NoGame.

# PKG-03 | Find a game installation and establish folder identity
> player | discovery Steam Epic ArenaNet GFXSettings Gw2.dat Gw2-64.exe | PKG-02 PKG-04 PKG-05 PKG-10
@a P installer/Probe.cpp 60-80,233-251,375-431
@b P installer/Find.cpp 7-53,129-165,166-179
@c P installer/Core.cpp 31-49
@d P installer/Main.cpp 120-130,179-205,289-298,323-341
@e P installer/Ui.cpp 80-99
@f P installer/Flow.cpp 187-202
@g P tests/InstallerTests.cpp 75-91,261-262,326-338

## Validate the candidate regardless of where it came from

CODE.header[a] isGame requires an absolute directory, a regular Gw2.dat and a readable Gw2-64.exe. It reads up to 4,096 bytes, checks the DOS signature, locates a complete NT header inside that read and requires the NT signature and AMD64 machine type. This identifies a plausible installation layout. It does not inspect the archive contents or establish the executable's origin.

CODE.identity[a] findGames filters every candidate through isGame and deduplicates using the executable's volume serial and high and low file index. It normalizes retained paths. Multiple equivalent spellings can collapse to one choice. A failure to obtain identity prevents that particular sameFile comparison from establishing equality.

## Trace the discovery inputs

CODE.local[a,b] Discovery tries the setup executable's directory, then three levels above it to cover the installed setup copy. Under roaming application data it considers Guild Wars 2 graphics XML files whose lowercased names start with gfxsettings and whose extension matches .xml. The extractor looks for the literal INSTALLPATH tag and Value attribute and decodes five named entities.

CODE.steam[a,b,c] Steam roots come from the current user's SteamPath and the machine's WOW6432Node InstallPath. The library reader handles both numeric old entries and newer path fields under libraryfolders. Each candidate library uses steamapps/appmanifest_1284210.acf. The installation leaf must be a plain single relative component before joining it under steamapps/common.

CODE.launchers[a,b] Setup also considers matching uninstall entries, both machine views for the ArenaNet path and its parent, Epic .item manifests under ProgramData and two Program Files locations. Epic needs an InstallLocation and a LaunchExecutable whose leaf matches Gw2-64.exe. Source comments identify real ArenaNet and Epic launcher behavior as unconfirmed.

LIMIT.parsing[a,b] The text readers impose size and nesting limits. The VDF walker can emit values as it goes. XML extraction is a targeted string search. Discovery can miss a valid installation after a format change, and every successful extraction still faces the filesystem check.

## Resolve zero, one or many

CODE.selection[d,e,f] A caller-specified directory is made absolute and validated. Quiet discovery without one needs exactly one candidate and prints candidates on ambiguity. Interactive selection shows up to eight radio options plus browsing. Browse requests an existing executable, uses its parent and validates again. The dedicated setup test build requires an explicit valid root.

CHECK.multiple[a,d,g] Construct two valid fixture roots, expose one through multiple discovery paths and the other through one. Expect two distinct results and NoGame for ambiguous quiet discovery. Remove the second archive and repeat. A malformed Steam leaf or unrelated Epic executable must not manufacture another valid installation.

# PKG-04 | What the setup runtime notices actually test
> player | OpenXR ActiveRuntime XR_RUNTIME_JSON VC runtime GoodRender linker | BOOT-01 BOOT-07 PKG-01 PKG-02 XR-01
@a P installer/Probe.cpp 101-131,147-177,434-451
@b P installer/Probe.h 10-22,43-47
@c P installer/Find.cpp 55-72,96-126,166-172,181-215
@d P installer/Payloads.cpp 7-22
@e P installer/Main.cpp 179-190,204-213
@f P installer/Flow.cpp 35-78,138-154
@g P tests/InstallerTests.cpp 90-106,251-262
@h P installer/Core.cpp 123-132

## Resolve the runtime named in the registry

CODE.source[a,c,e] The interactive welcome path reads the machine's 64-bit SOFTWARE/Khronos/OpenXR/1 ActiveRuntime value. It separately asks whether XR_RUNTIME_JSON exists. That flag adds a warning that another runtime can be selected. The parser still examines the registry-selected file.

CODE.states[c] No registry value yields None. A nonempty path starts Broken and needs readable text with a nonempty nested runtime.library_path. The reader normalizes path separators and resolves a relative path containing a separator against the JSON location. Such a result must identify a regular file. A bare library name can reach Ready without that filesystem test.

CODE.name[c] The display name uses runtime.name when available. Otherwise a path containing oculus can produce the Meta Quest Link label. Other cases fall back to the manifest filename. The string is truncated to sixty characters. Name and readiness are separate results.

LIMIT.scope[a,c,f] This code parses a targeted subset of metadata. It does not open a runtime session, enumerate headsets, measure view timing or confirm the library can load. The transaction does not condition file installation on Ready. An apparently successful setup and a later XR initialization error can coexist.

## Understand the independent C++ runtime warning

CODE.linker[a,b,d] openPackage takes linker information from the embedded Good Render image. The PE reader checks AMD64, optional header type, a section-count ceiling and section bounds before combining major times 100 plus minor. This check concerns the external renderer even though setup itself uses a static runtime.

CODE.version[a,h] runtimeNotice inspects msvcp140.dll, vcruntime140.dll and vcruntime140_1.dll in the system known folder. It takes the oldest fixed file version and substitutes zero for absent version information. Numeric dotted comparison against linker major and minor determines whether to show a missing or too-old notice.

CODE.link[b,e,f] The runtime hyperlink asks ShellExecuteW to open Microsoft's x64 redistributable link. The welcome page also exposes bundled notices. The method does not consume an installation result or retest dependency loading before proceeding.

CHECK.matrix[a,c,g,h] Feed the parser a relative runtime library whose existence probe fails, then a bare library name and an override flag with an empty registry value. Compare Broken, Ready and None plus override text. For the C++ notice, vary the oldest component independently of the other two. A version match cannot substitute for a successful renderer load.

# PKG-05 | Identify managed files when install.txt cannot be trusted
> player | manifest rebuild version resources GetAddonDef HostAbi ownership | PKG-01 PKG-03 PKG-06 PKG-08 PKG-09
@a P installer/Core.h 19-69,102-106
@b P installer/Core.cpp 14-76,91-107
@c P installer/Core.cpp 134-178,188-247,428-434
@d P installer/Probe.cpp 43-47,101-145,147-189,191-230
@e P tests/InstallerTests.cpp 40-73,151-159,289-299

## Read the installation record as data

CODE.schema[a,c] Under addons/GW2VR/setup, install.txt describes version, scope, loader slot, managed files, previous moves and created directories. A file row carries a digest, byte count and path. A move carries a digest, original name, saved name and reason. This record belongs to the installed folder. The package and the network release manifest have different readers.

CODE.bounds[b,c] The parser requires the version-one header, final end line and trailing newline, caps text at one MiB and allows at most 4,096 lines. Version and a supported slot must be present. Scope can be absent, defaulting to user. One unexpected row invalidates the record. Digests use 64 lowercase hexadecimal characters and sizes must parse completely.

CODE.paths[a,b,c] relative limits decoded paths to 200 wide characters and rejects empty components, trailing dots or spaces, reserved names and forbidden characters. File rows must identify a loader slot or a file below the home directory. Move reasons impose different path rules for disabled add-ons, named loader successors and copies ending in .before. These are lexical tests.

## Decide what currently occupies a name

CODE.snapshot[c,d] look explicitly probes slots, successor files, payloads and prior record entries. It searches top-level add-on DLLs and disabled copies, then walks the home subtree with a counter stopping before entry 50,000. matters restricts inspection. A large unrelated recording need not be hashed. A skipped or inaccessible tree can leave incomplete information.

CODE.identity[b,d] inspect limits reads to 256 MiB and can record a present but unreadable object. It uses image headers, export names, version strings and two legacy markers. GW2VR_HostAbi identifies the standalone product. GetAddonDef with product or marker identifies the old add-on. A GW2VR product without that add-on export can count as ours. The remaining heuristics distinguish Nexus, ArcDPS, ReShade, Microsoft and others.

CODE.scope[b,c] isOurs accepts a current standalone identification or, outside loader slots, a matching path and digest in the manifest. A record alone cannot confer ownership of a slot. The image classification itself is heuristic. Neither the product string nor an export name verifies provenance.

## Rebuild only what the snapshot supports

CODE.rebuild[a,c] Missing or invalid records trigger reconstruction using recognized files, the core's version, disabled and set-aside names and existing loader successors. With some identified managed files, rebuild also records expected package digests for unmarked payload paths. Current bytes must still match that expectation for digest-based ownership. Saved directory and version information may be incomplete.

CHECK.collision[b,c,e] Supply the plan builder a syntactically valid file row naming a foreign loader with its actual digest. Check all three modes preserve that loader in the one-occupied-slot fixture. Separately truncate the record and compare reconstructed moves, directories and retained files with the original. The fixture covers selected layouts and leaves more complex histories open.

# PKG-06 | Repair, downgrade and share the two loader positions
> player | plan dxgi d3d11 chain Nexus ReShade migration before repair | BOOT-02 BOOT-03 PKG-05 PKG-07 PKG-09 PKG-10
@a P installer/Core.h 19-30,78-101
@b P installer/Core.cpp 27-29,123-132,249-284,288-318
@c P installer/Core.cpp 319-368,370-398,428-446
@d P installer/Probe.cpp 191-214
@e P installer/Flow.cpp 35-62,126-133,169-185
@f P tests/InstallerTests.cpp 129-159,266-288,300-313

## Determine whether the plan can proceed

CODE.scope[a,c,d] makePlan starts from the recorded or rebuilt state. A reparse flag on one of the checked add-on directories blocks an elevated plan. A failed directory identity comparison or different volume can block either privilege level. Enumeration checks addons, home, runtime and setup. This flag does not assert that every descendant was checked for redirection.

CODE.version[b,c,e] Install and Repair both call install. A higher known installed version blocks either unless downgrade is enabled. The comparator processes dotted groups numerically, skips nondigits inside a group and treats missing trailing groups as zero. Uninstall skips this comparison. A refusal for a newer version returns NewerInstalled, separately from chain consent.

CODE.slot[a,b] Look first for an owned dxgi.dll, then an owned d3d11.dll, then a free dxgi.dll, then a free d3d11.dll. The recognized legacy d3d11_chainload.dll is outside this new placement order. If the first two are occupied by other files, planning selects dxgi.dll and requires chain consent unless the prior record already carries a chain from that position.

## Reason about collisions in simulated order

CODE.builder[b,c] The builder mutates an in-memory map as it adds operations. Missing folders are added first. When dependencies change or the held proxy differs, it schedules removal of the owned proxy. Redundant owned loader positions are vacated and their successors restored if present. Subsequent decisions see those earlier changes.

CODE.legacy[b,c] A top-level DLL classified as the old GW2VR Nexus add-on moves to a .nexus.disabled name. A foreign file occupying an internal payload name can move to .before. Name selection tries the bare suffix, then eight digest characters, then numbers starting at two. Matching payload digests need no replacement. Obsolete managed files are dropped if still owned.

CODE.successor[a,b,c,e] A chain saves the current loader under its stem plus _gw2vr_next.dll. If a successor already exists, a different kind, a different product for Other, or an unreadable successor blocks the plan as ChainBusy. Otherwise setup can discard the prior successor and save the current loader. This choice does not compare their version numbers.

CODE.last[c,e] The revised record includes the chosen proxy digest and slot. A changed record is written before placing a missing proxy. A late planning block clears all pending operations. carryOut maps NeedsChain to its own status while ChainBusy, Link and OtherDrive take the generic failure path with distinct dialog text.

CHECK.repair[b,c,f] Model a chained loader that replaced the proxy during its own update. Check repair saves those current bytes and removal restores them. Repeat with a different kind of existing successor. Expect an empty blocked plan in that case. On an unchanged managed fixture the second repair should propose no writes.

# PKG-07 | From folder lock to the last cancellable operation
> player | mutex setup apply staging write probes progress gameRunning | PKG-02 PKG-05 PKG-06 PKG-08 PKG-10
@a P installer/Flow.cpp 5-16,35-78,114-133
@b P installer/Probe.cpp 253-283,321-323,356-365,453-460
@c P installer/Apply.h 11-35
@d P installer/Apply.cpp 6-35,163-214,215-251
@e P installer/Core.h 19-29,81-88
@f P tests/InstallerE2E.cpp 97-147

## Revalidate the preview

CODE.lock[a,b] carryOut attempts a Global mutex named GW2VR-Setup- plus the first eight hexadecimal characters of a SHA-256 over the lowercased canonical root, falling back to a lexically normalized path. It accepts ownership or abandonment on a zero-time wait. Busy also covers creation or wait failure. This name is a coordination aid and does not independently establish folder identity.

CODE.open[b] The ordinary running check combines a process snapshot with write-open probes on the three loader positions and core. A matching game image identity or a sharing violation can block setup. An inaccessible matching process can also count as busy. Failure to create the process snapshot alone does not block this ordinary path. Unattended updates tighten the checks.

CODE.access[a,b] writeError probes the game, addons, home and setup folders where visible, requesting a new delete-on-close file. Access denied maps to NeedsAdmin. Other probe errors map to Failed. Recovery precedes a new snapshot and plan. An existing machine registration can require elevation even when file creation succeeded.

## Prepare the transaction beside the destination

CODE.steps[c,d,e] An empty plan returns immediately. Otherwise apply creates GW2VR-Setup.tmp below the game root and turns the plan into directory changes and moves. A Drop becomes a move to old- with the operation index. A Put writes new- with its index. A Move or Drop lacking the expected original digest fails early.

CODE.bytes[d] Files::write requests exclusive creation, writes chunks up to one MiB, flushes and closes. Each staged file is read back and hashed against the payload digest or a computed digest for generated text. The blockedFile flag can mean a readback mismatch or selected virus-related write errors. It cannot identify which program caused a change.

CODE.stop[a,c,d] Cancellation is polled before staging each Put. After writing journal.new, apply rechecks a supplied running callback and cancellation before publishing journal.txt by rename. Either can still return early and clean staging. The subsequent rename loop has no cancellation poll. A late button press does not guarantee a Cancelled result. PKG-10 distinguishes the one entry path that supplies the second running check.

CODE.rename[d] Every move checks its current source digest again. MoveFileExW requests write-through without replacing an existing destination. A sharing violation gets up to ten retries with 100 ms sleeps. Directory removal errors are logged and tolerated. File failures enter the undo path after journal publication.

CHECK.boundary[a,d,f] Use a fake Watch and filesystem to flip the running flag just before publication, then repeat with cancellation flipped during the first committed rename. The first case should return GameRunning without executing the moves. The second should complete or undo based on file results. Independent guard fixtures cover held mutex, loaded files and bad package bytes.

# PKG-08 | Journal deletion, interruption and incomplete recovery
> player | journal.txt rollback crash undo NotRestored recovery SHA256 | PKG-05 PKG-07 PKG-09 OPS-01
@a P installer/Apply.cpp 37-92,94-126
@b P installer/Apply.cpp 127-161,163-174,205-251
@c P installer/Apply.h 20-35
@d P installer/Flow.cpp 41-65,94-133
@e P tests/InstallerTests.cpp 162-181,182-238
@f P tests/InstallerE2E.cpp 71-96

## Locate the commit point

CODE.commit[b,d] apply rehashes every file moved out of staging at its final location. A mismatch raises a blocked-file failure. Deleting journal.txt after these checks commits the file changes. Even a failure to delete that journal triggers undo. Registration happens later. Progress can reach 98 during renames and 100 after a successful nonempty file transaction.

CODE.record[a,b] The journal describes the entire intended sequence of moves and directory operations, including steps that may never execute. There is no persistent index of the last completed rename. A surviving journal causes recovery to walk all entries backward. An interrupted operation can therefore be distinguishable from a completed one even when all expected payload bytes are already present.

CODE.reader[a,b] A reparse point at the work directory or an unreadable or invalid published journal yields NotRestored. The parser requires a versioned header, exact terminating line, allowed relative names and recognized operations. It checks digest field length for moves. The installation record's stricter lowercase hexadecimal check should not be attributed to this reader.

## Reconstruct what can be put back

CODE.reverse[a] A directory creation is undone by attempting removal, tolerating an absent or nonempty folder. An absent removed directory is recreated. For a move, an existing source causes undo to skip that entry. If both names are absent it can log a missing source and continue. A changed destination of a staged new file is preserved when its digest no longer matches.

LIMIT.result[a,b,c,d] A skipped move need not populate stuck. The result distinguishes reported filesystem failures from several conservative skips. An empty stuck list does not prove byte-for-byte recovery under concurrent edits. The UI can also announce recovery based on prior work-directory presence even if no published journal existed.

CODE.retry[a,b,c] When a reverse operation fails, undo records its path and continues. A remaining stuck entry or failure removing the journal produces NotRestored. Otherwise an in-process rollback restores the original failure result. Recovery on a later run can attempt the same journal again before any fresh plan.

CODE.cleanup[b] clearWork targets new- and old- prefixes and journal.new, then attempts to remove the folder. A cleanup error after commit can leave residue and a successful file outcome. On recovery the return from clearWork is ignored. A remaining directory can still cause the next create-directory attempt to fail.

CHECK.crash[e,f] The fixtures model a single failed change, persistent failures and interrupted execution at successive operations. Compare the preimage, clean committed result and second recovery digest. Also test an invalid journal path and a changed staged destination. Distinguish an explicit refusal, a logged preservation and a complete reversal before calling a recovery successful.

# PKG-09 | Removal can return before the files leave the game folder
> player | Uninstall registration HKCU HKLM setupCopy settings reenable | PKG-02 PKG-05 PKG-06 PKG-07 PKG-08 PKG-13
@a P installer/Probe.h 49-56
@b P installer/Probe.cpp 453-485
@c P installer/Flow.cpp 60-78,94-114,156-168
@d P installer/Main.cpp 85-118,120-132,204-220,298-324
@e P installer/Core.cpp 195-221,400-446
@f P tests/InstallerE2E.cpp 44-69,202-227
@g P tests/InstallerTests.cpp 266-288,300-322

## Registration follows file commit

CODE.entry[a,b,c] Setup uses the 64-bit view of the Windows Uninstall branch with a GW2VR- suffix derived from folderId. An ordinary user install selects the current user's hive. A machine install uses the machine hive and removes the corresponding user entry. /noregister bypasses this stage.

CODE.values[b,c] The key supplies display metadata, location and icon, quoted uninstall and quiet commands for the installed setup copy, and a ModifyPath with /repair even though NoRepair is set to one. EstimatedSize is the summed payload byte count shifted right ten bits and capped. It excludes later player data.

CODE.failure[b,c] Value-write failure attempts to remove the incomplete key. carryOut records an unregistered warning while retaining a successful install result. Explicit unregistration discards the deletion return. A successful removal code alone cannot establish the current contents of the app list.

## Trace the process that actually removes the installed copy

CODE.relaunch[d] When the requested mode is Uninstall and the current program matches the managed setup copy by file identity, continueFromTemp tries a GUID-named temporary directory. It copies the executable and launches the quoted command with /after and the original PID. On launch success the parent allows foreground activation, closes both child handles and returns Done without waiting.

CODE.after[d] The child attempts to open the previous process and waits up to 15,000 ms if it can. It proceeds without checking that wait result. A later ordinary run attempts to delete earlier temporary executables and their directories by prefix, skipping its current folder. Copy or launch failure falls back to the current process path.

## Reconcile the final folder

CODE.delete[c,d,e] Uninstall drops identified loaders and owned files. Generated host.txt and matching GW2VR log names, plus the install record, are removal candidates. Deleting settings additionally selects paths beginning with settings.ini, windows.ini and files beneath runtime/GoodRender. The older settings.txt falls outside that rule. LocalAppData is outside this plan.

CODE.restore[c,e] Saved moves run newest first. An occupied original name leaves the saved file in place. The choice to keep old copies disabled suppresses reactivation of OldAddon rows. Restore uses the saved file's current snapshot and does not require its bytes still match the original move record. The plan attempts directory removals deepest first.

CHECK.roundtrip[b,c,d,f,g] For a synthetic installed-copy uninstall, observe parent exit, child activity, work-directory disappearance, registry entry and final file digest separately. Repeat with a newer loader occupying a restoration name. A FilesLeft result can indicate deliberate preservation. Comparing only the parent's zero exit misses both cancellation and retained files.

# PKG-10 | Setup receives a request to update after game exit
> player | waitpid processBusy GW2VR_UPDATE_HANDOFF GameExit acknowledge | PKG-02 PKG-03 PKG-07 PKG-08 PKG-17
@a P installer/Core.cpp 448-469
@b P installer/Main.cpp 120-177,272-305,321-346
@c P installer/Probe.cpp 253-283,285-324,325-355
@d P installer/Probe.h 28-40
@e P installer/Flow.cpp 37-64
@f P installer/Apply.cpp 205-215
@g P tests/InstallerE2E.cpp 149-200

## Reject ambiguous or interactive requests

CODE.arguments[a,b] /waitpid selects a five-argument form in fixed order with /quiet, /dir, an explicit absolute location and a nonzero decimal PID following /waitpid. Leading zeroes, values above UINT32_MAX and extra switches fail. A production executable also requires GW2VR_UPDATE_HANDOFF. The isolated test build can exercise the PID checks without this environment entry.

CODE.preflight[b] Setup does not open the usual temporary log or remove old temporary setup copies for this route. It validates the game root and package. Before waiting it refuses a visible existing work directory, checks directory access without writing probe files and previews the plan. Missing subdirectories are allowed. A planning block returns Failed here. Required elevation returns NeedsAdmin without prompting.

## Confirm who asked and who is still running

CODE.parent[c] GameExit opens the given process for synchronization and limited queries. Creation time must precede the helper's. The expected filename and directory and executable identities must match. A strict process snapshot also checks that this PID is the direct parent and searches for competing games. An inconclusive strict enumeration can block the handoff.

CODE.signals[b,c] The receiver reads two decimal handle values from a small environment entry. Both must be distinct, inheritable and initially unsignaled in the zero-time check. It signals readiness and waits up to 10,000 ms for acceptance or parent exit, requiring the acceptance result. A failed protocol returns through GameRunning even when the root cause was acknowledgment.

CODE.wait[c,d] The subsequent wait targets the same open process handle with no timeout. Setup does not issue a game termination request. After exit it validates the game layout again, opens the expected executable with zero sharing and checks for a reparse point or identity change. The GameExit object retains this handle during the file operation.

## Locate both later checks

CODE.repeat[b,c,e,f] busy compares current folder and file identities and checks processes and file sharing. quiet installs this as Watch.running. carryOut calls it under the folder mutex. apply checks again after writing journal.new and before publishing the journal. Ordinary quiet and interactive jobs rely on the earlier gameRunning fallback and do not populate that later callback.

CHECK.race[b,c,g] In synthetic roots, distinguish a matching game started by someone else, a stale PID, a correct direct parent targeting the other root and a competing relaunch. Check the old folder digest while waiting. The direct, uncontested case should update only after parent exit. Fixture success alone would leave the production two-event requirement unverified.

# PKG-11 | Compiled distribution support and actual release capabilities
> player | GW2VR_DISTRIBUTION checkout issuer updater preview ProForever | BOOT-01 PKG-01 PKG-12 PKG-13 PKG-14 PKG-18
@a P CMakeLists.txt 72-99,181-192,693-712,1186-1198
@b P src/distribution/BuildRelease.cpp.in 1-10
@c P src/distribution/Service.cpp 20-28,171-215
@d P src/ProMode.h 8-62
@e P src/distribution/Trust.cpp 28-41,55-59,69-78
@f P src/Addon.cpp 502-520,2017-2022,2700-2704,2801-2809
@g P src/VrMenu.cpp 118-184,383-393,625-630
@h P tests/ServiceTests.cpp 8-11,98-155
@i E PKG26

## Follow the target that carries the release inputs

CODE.compile[a,b] GW2VRCore defines GW2VR_PLAYER_RELEASE, GW2VR_DISTRIBUTION and GW2VR_STANDALONE. It compiles a generated BuildRelease.cpp and links the distribution library, including verification, delivery, local license and service code. The motion timing host has a different definition and linkage list. An experiment using that target cannot establish the release client's capabilities.

CODE.defaults[a,b] Both public-key inputs and the checkout string default empty. GW2VR_COMMERCIAL_APPROVED defaults off. Supplied keys must each be 128 lowercase hexadecimal characters and distinct. A supplied checkout must match the required HTTPS payment-link pattern. Approval requires all three values. The generated function also carries four project version components.

OPEN.artifact[a,b,i] The day-zero package receipt identifies a particular setup and installed core. It does not enumerate these four configuration inputs. To establish exactly which capabilities that binary exposed, match a retained build configuration or recorded initial service view to that same core digest. The default configuration below describes the source branch.

## Resolve startup independently for each capability

CODE.keys[c,d,e] Release::initial rejects a shared nonempty issuer and updater. Each usable authority also needs a valid imported public key. Activation depends on the issuer. Checking updates needs the updater plus a valid installed version. A version needs at least one nonzero component and each must fit 16 bits.

CODE.sales[c,d] Leaving preview requires approval, both capabilities and a buy.stripe.com HTTPS payment link whose final segment is 8 to 128 ASCII letters, digits, underscores or hyphens. Purchase also needs Free access and idle activation. With empty default inputs the initial view is preview, desktop windows remain allowed and start does not create a distribution worker.

CODE.surface[d,f,g] The add-on starts the service before opening Good Render and stops it on cleanup. A visible view adds the update tab. Preview copy describes a planned one-time price and unavailable purchases. The menu contains other text for confirmed ownership, existing access, checking and activation errors. Copy in the executable cannot establish a live offer.

CODE.worker[c,d] Either activation or checking can start a worker in preview. Activation support queues a local Load. Update-only support waits for a request. If worker creation fails, startup disables the action flags and marks supported activation unavailable. The capability and approval fields still govern desktop access.

CHECK.matrix[c,d,h] Compare synthetic releases with neither authority, only the updater, both but no approval and a fully configured approved fixture. Assert the distinct action and window predicates, worker calls and absence of automatic checkout. ServiceTests supplies its own buildRelease definition, so that test cannot certify the shipped inputs.

# PKG-12 | How a Pro result reaches windows, shortcuts and reminders
> player | Service PlayClock reminder windowsAllowed pane hotkeys PlayTime | PKG-11 PKG-13 PKG-15 PKG-17 PKG-18
@a P src/distribution/Service.h 11-75
@b P src/distribution/Service.cpp 18-28,80-98,115-168
@c P src/distribution/Service.cpp 216-279,280-327,329-369
@d P src/ProMode.h 28-62,64-101
@e P src/Addon.cpp 502-520,570-583,1709,2060-2071
@f P src/Addon.cpp 2150-2162,2240-2250,2270-2291,2700-2704
@g P src/VrMenu.cpp 147-184,389-392,402-424,625-630
@h P tests/ServiceTests.cpp 131-155,190-224,225-274
@i P src/GamePhase.h 55-72

## Keep the foreground state separate from the worker

CODE.requests[a,c,d] The UI submits one foreground action at a time. request checks the current predicates and worker before changing state. A mutex protects the pending task and elapsed-time save request. The worker publishes a single result with release ordering. collect reads it with acquire ordering on a later tick, clears working and maps the task result.

CODE.ownership[b,c,d] A verified load grants ProForever and a missing license sets Free. Other load failures need not grant either. Cancellation of activation restores the previous activation status. Verification clears purchase failure and resets tracking. A purchase request only asks the shell to open the reviewed link from an apartment-initialized worker after additional checks. A return above 32 records opening, with no implied license grant.

CODE.panes[d,e,f,g] The permission predicate allows desktop windows outside enabled commercial mode or with owned access. The add-on combines that permission with the saved panes preference in a settings copy. When tick reports a change it updates the atomic permission, reconfigures XR and rebinds keys. The saved preference remains available. A panel request separately needs active capture.

## Count only qualifying play

CODE.active[d,f,i] Active play requires an eligible offer, World phase, Mumble tick age at most 300 ms on the phase clock capped at 100 ms per frame, current process, awake XR capture, a map, focus, no open map overlay, no demo and the swap-chain output window in the foreground. Adjacent eligible samples advance the clock by at most 1,000 ms. Longer gaps and backward time add nothing.

CODE.quiet[c,d,f] Combat and text entry can delay display independently of the play counter. Opening needs a quiet sample, including no live pane, settings menu, stop, pending text input or initial button drag. The worker must be idle. At ten hours of qualifying play, presentation consumes the interval. An interrupted reminder does not build a backlog. Display times out at 15 seconds.

CODE.store[b,c,d] PlayTime.bin stores one elapsed millisecond count. Out-of-range or structurally unsuitable values read as zero. The service requests saves at 60,000 ms increments, threshold, reset or shutdown with unsaved tracked time. The worker performs writes. The saved marker advances when a save is queued and does not confirm persistence.

CODE.end[a,c] stop drops pending foreground work, requests cancellation, queues a final eligible elapsed save and joins. The worker checks the save request before its exit branch. State and counters reset after joining. A native operation already in flight can affect shutdown duration.

CHECK.clock[c,d,f,h] Start the fake counter two seconds below threshold. Advance one second, stall 2.5 seconds, advance another second during combat and then supply quiet gameplay. Expect the due value to persist until the quiet sample, then a single reminder and zero checkpoint. Details should open the information view without initiating checkout.

# PKG-13 | Local activation, picker shutdown and durable replacement
> player | license picker LocalAppData Pro.gw2vrlicense CNG FileRenameInfo | PKG-09 PKG-11 PKG-12 PKG-18
@a P src/distribution/Service.cpp 43-79,119-133,280-306
@b P src/distribution/LicenseStore.h 8-21
@c P src/distribution/LicenseStore.cpp 18-86,87-135
@d P src/distribution/LicenseStore.cpp 137-175,180-209,212-255
@e P src/distribution/Trust.h 6-17
@f P src/distribution/Trust.cpp 28-53,69-90
@g P tests/LicenseStoreTests.cpp 81-122,123-162

## Locate the files without confusing their roles

CODE.root[a,c,d] Native storage starts from the Windows LocalAppData known folder, requires an absolute fixed drive path and holds directory handles while rejecting redirected components. A Load can report Missing without creating the GW2VR subdirectory. Activation can create it. The managed filename is Pro.gw2vrlicense independent of the name on the user's selected attachment.

CODE.picker[b,d] On a requested activation the service worker opens a COM apartment and creates an ownerless FileOpenDialog. It requests an existing filesystem path, no shortcut dereferencing, no recent-list addition and a .gw2vrlicense filter. The actual import checks the extension again case-insensitively. A missing authority short-circuits before showing a dialog.

CODE.shutdown[d] A message-only window with a 100 ms timer polls the stop flag and requests dialog closure on the worker. Destruction clears user data, kills the timer, drains queued timer messages for that window, destroys it and reposts any intercepted quit. This path relies on message dispatch and makes no fixed-time shutdown guarantee.

## Distinguish file selection, verification and installation

CODE.read[a,c,d] The selected source may be on a fixed or removable drive. Saving requires fixed storage. The path walk holds each parent without delete sharing. The file must be a single-link disk file, without directory, reparse, offline or recall attributes. A missing selected file maps to ReadError. A missing saved file can indicate Free access.

CODE.verify[c,e,f] The signed form is exactly 174 bytes with LF endings, a GW2VR-PRO-1 tag, 32 lowercase hexadecimal identifier characters and 128 signature characters. Verification hashes the first two lines with SHA-256 and checks the decoded signature under the issuer's imported P-256 key. A well-formed body alone has a separate Unsigned result. Verification uses the local file and build authority.

CODE.replace[c] An identical verified prior file needs no rewrite. An unreadable prior file blocks replacement. For a change, save creates a random temporary file beside the target, writes, flushes, seeks and compares all bytes. One handle-based rename commits. Failure before commit requests deletion of the temporary file without first truncating the old license.

CODE.ui[a,d] Missing and Verified both map to idle activation. Access distinguishes them. Invalid, Unsigned and ReadError remain distinguishable, while picker, storage and authority failures map to unavailable. Cancellation during a requested activation restores the previous status in collect.

CHECK.commit[c,d,g] In the synthetic store, hold the original verified file open without delete sharing and import a second valid attachment. Expect SaveError with the first still readable and verified. Release the hold and repeat. Contrast that result with a bad extension, an unsigned body and a missing selection.

# PKG-14 | From reviewed setup bytes to a usable update manifest
> mixed | signed release manifest builder metadata MSDelta version upgrade | PKG-01 PKG-06 PKG-11 PKG-15 PKG-16 PKG-18
@a P commerce/updates/builder.py 18-42,71-117,119-169
@b P commerce/updates/metadata.py 75-111
@c P src/distribution/Manifest.h 10-40
@d P src/distribution/Manifest.cpp 9-35,45-83
@e P src/distribution/Trust.cpp 28-53,55-78
@f P src/distribution/Delivery.cpp 353-370,388-391
@g P src/ProMode.h 13-25,48-59
@h P tests/ManifestTests.cpp 110-158,169-191
@i P src/distribution/Service.cpp 144-154,307-324

## Separate release preparation from the installed client

CODE.producer[a,b] The repository's Python package function checks the reviewed SHA-256 against actual setup bytes and validates the version resource. It expects the production kind, fixed file and product versions, setup filename, selected strings and translation. The internal byte-oriented function also supports synthetic fixtures. Its use alone does not establish a reviewed installer.

CODE.bundle[a] The Windows builder checks its signing key against the update pin and requires a distinct license pin. It accepts at most eight prior installers. It skips duplicate content and deltas at least as large as the target. Each retained delta must reconstruct exactly. It stages setup, sorted delta metadata and GW2VR.update, then renames the output directory to a previously absent name.

LIMIT.publish[a,f] The packaging function ends at local output. The client seeks a latest release asset at a compiled repository location. Neither operation establishes that an operator published matching assets, that the public release points to them or that the installed client carries that authority.

## Verify a bounded document before using its rows

CODE.envelope[c,d,e,f] delivery::check clears its output and rejects an absent authority or invalid installed version before fetching. The reader accepts at most 2,048 bytes, checks the GW2VR-UPDATE-1 tag, final LF and 128 lowercase hexadecimal signature characters, then verifies the signed body under the supplied update authority before parsing artifact entries.

CODE.version[d,g] The target has exactly four canonical decimal components, each at most 65,535, with leading zeroes rejected in multi-digit groups and all-zero versions invalid. Newer compares major through build in order. These rules are stricter than setup's comparison of local dotted strings.

CODE.rows[c,d] The required setup row has a positive length through 64 MiB and a 64-character lowercase hexadecimal digest. Up to eight optional patch rows identify unique base digests different from the target. Each patch must be smaller than the complete setup. A ninth row, duplicate base, malformed size or extra empty line invalidates the document.

CODE.result[c,d,i] A valid equal or older release returns Current and leaves the output empty. Only Available transfers the parsed manifest to the caller. The service also compares latest against installed before enabling installation. Invalid or authority errors can appear as Unverified. That message alone cannot separate signature failure from a disallowed row.

CHECK.cases[d,h] Compare correctly signed synthetic documents for an equal target, a newer full-only target, eight distinct patch bases and a repeated base. Assert both status and whether output retained any usable length. The interop entry consumes fixture artifacts and still leaves actual public hosting and release pins unconfirmed.

# PKG-15 | Update transport, redirect policy and cancellation waits
> player | WinHTTP TLS github redirect deadline response drain HTTP GET | PKG-11 PKG-12 PKG-14 PKG-16 PKG-17
@a P src/distribution/Delivery.cpp 11-18,29-88,90-145
@b P src/distribution/Delivery.cpp 320-341,345-369,388-395
@c P src/distribution/Delivery.h 14-48
@d P src/distribution/HttpTransfer.h 8-82
@e P src/distribution/Service.cpp 144-155,216-237,329-358
@f P tests/DeliveryTests.cpp 107-125,151-180
@g P tests/HttpTransferTests.cpp 23-73,74-123

## Establish what causes traffic

CODE.entry[a,b,c,e] CheckUpdate queues a check for the latest GW2VR.update asset under a fixed GitHub releases path. InstallOnExit separately fetches a version-tagged artifact. These requests use the compiled Network implementation. Offline tests inject a Source. The standard path in this code exposes no address or transport picker to the settings menu.

CODE.options[a,d] Each get starts an asynchronous WinHTTP session with user agent GW2VR-Updater/1 and NO_PROXY. It requests TLS 1.2 plus 1.3 when the latter flag is compiled in, with a 1.2 fallback. The HTTPS GET disables automatic cookies, redirects and authentication, requests a high auto-logon security level and caps response headers at 32,768 bytes.

CODE.redirects[a] The outer loop allows at most four requests. It handles 301, 302, 303, 307 and 308 explicitly. A GitHub destination is accepted only on the latest-manifest path and must select a canonical four-component tag in the same repository. Relative redirects require the current GitHub host.

CODE.assets[a] Allowed asset hosts are release-assets.githubusercontent.com, objects.githubusercontent.com and github-releases.githubusercontent.com. Absolute redirects require the literal HTTPS prefix. Location has an 8,192-character ceiling and rejects control, whitespace, non-ASCII, fragment and backslash characters. Temporary asset queries can be retained in memory for the following request.

## Follow the return path even on timeout

CODE.body[a,b,c,d] Only status 200 enters body reading. The 16,384-byte buffer requests at most remaining capacity plus one byte per read. append rejects overflow even without Content-Length. Zero bytes ends transfer. A body exactly within the limit can still fail document or artifact verification later.

CODE.deadlines[a,d] The configured WinHTTP timeout arguments are 4,000, 5,000, 5,000 and 8,000 ms. The outer fetch loop and each individual get also create their own 45,000 ms deadlines. A later hop can still spend time inside get before fetch notices its own deadline has passed.

CODE.drain[a,d,e] A callback updates status and byte count, then signals the worker. Waits poll in 25 ms increments for the expected completion while active. Request and connection wrappers close before the transfer object. Its destructor closes the session and waits indefinitely on the unload notification before freeing events. The service joins this worker, so 45 seconds is not a hard unload bound.

CHECK.separate[f,g] A scripted Source can distinguish four-hop exhaustion, overflow and invalid signed data. The loopback fixture tests multi-block reads, incomplete headers, blocked-body cancellation and elapsed time through drain. Its local unencrypted peer cannot certify the live TLS route or release availability.

# PKG-16 | Delta selection, full fallback and a locked setup image
> player | MSDelta RAW base SHA256 stage retire LocalAppData GW2VR-Update | PKG-01 PKG-13 PKG-14 PKG-15 PKG-17
@a P src/distribution/Service.cpp 43-79,99-108,144-156
@b P src/distribution/Delivery.cpp 147-201,202-235,371-386
@c P src/distribution/Delivery.cpp 90-93,293-341
@d P src/distribution/Manifest.h 10-20,25-39
@e P src/distribution/Manifest.cpp 36-42,76-114
@f P tests/DeliveryTests.cpp 126-153,181-234
@g P tests/ManifestTests.cpp 85-108,151-158

## Establish the two filesystem roots

CODE.roots[a,b] The service accepts the current executable's parent only when the filename matches Gw2-64.exe. Its private directory is GW2VR under LocalAppData. Delivery requires both paths to be absolute, on fixed drives, with acceptable components. It holds ancestor directories, rejects reparse points and checks identities in both directions to exclude containment or aliasing between these roots.

CODE.base[b,c,d,e] The optional base is the installed addons/GW2VR/setup/GW2VR-Setup.exe. A nonempty bounded read and matching actual SHA-256 select a delta. Its name uses GW2VR-, the base digest and .delta. Matching a displayed version alone is insufficient. Failing to obtain a suitable base still permits a complete setup download.

CODE.retire[b,c] When a base is readable and its hash differs from the target, retire visits only the corresponding old GW2VR-Update- directory. It requires a single-link staged setup with bytes identical to the installed base before requesting file and directory deletion. This can happen before the new transfer succeeds. It does not sweep unrelated staging directories.

## Separate a missing patch from an invalid result

CODE.fetch[c,e] Failure to fetch the selected delta permits the full version-tagged installer request. Once the fetch returns data successfully, failure applying those bytes returns Invalid immediately. A complete setup download likewise needs the signed length and digest. A transport failure and an invalid payload therefore follow different paths.

CODE.apply[d,e] Manifest::apply reselects against the actual base, checks patch length and digest, then inspects the MSDelta header. It requires raw-only file type set, raw file type, no flags, exact target size and no embedded target hash. ApplyDeltaProvidedB writes into a target-sized buffer. Full target verification precedes swap into the output. Failure clears it.

CODE.stage[b,c] The target directory name incorporates the signed full digest. A fresh directory takes an exclusively created, flushed GW2VR-Setup.exe. An already existing directory must already contain an acceptable image. The code reopens read-only with read sharing, requires a single link, rehashes and keeps the handle through the launcher. It will not overwrite a stale staged copy.

CHECK.matrix[c,e,f,g] Use an offline Source and counting launcher. A missing patch should issue a second request. An in-budget bad patch should return Invalid without that request. An unmatched base should request only the full installer. A changed preexisting stage should remain intact with StageFailed even after a valid full download.

# PKG-17 | The updater can schedule a helper without proving installation
> player | CreateProcessW HANDLE_LIST ready accept scheduled Unconfirmed | PKG-02 PKG-07 PKG-10 PKG-12 PKG-15 PKG-16
@a P src/distribution/Delivery.cpp 11-18,237-291,293-318,371-396
@b P src/distribution/Delivery.h 9-19,37-48
@c P src/distribution/Service.cpp 144-156,307-325,345-358
@d P src/ProMode.h 48-60
@e P src/VrMenu.cpp 118-145
@f P installer/Probe.cpp 289-319,325-355
@g P tests/DeliveryTests.cpp 236-279
@h P tests/ServiceTests.cpp 190-224

## Trace a single install request to process creation

CODE.request[c,d] The request must still be allowed by the current view. It needs an available newer version and canInstall. Submitting sets Checking and clears canInstall. The worker checks the retained manifest against the compiled installed version, resolves the game and private storage and attempts installation. On ordinary return it clears the retained manifest.

CODE.command[a,b] stage quotes the verified executable and game directory and supplies /quiet, /dir and /waitpid with the current process ID. A command length at or above 32,767 wide characters fails staging. Production calls start directly. A replacement Launch callback belongs to the integration-test interface.

CODE.handles[a] start creates two anonymous, initially unsignaled manual-reset events that allow inheritance. A process attribute list limits inherited handles to this pair. The child environment carries GW2VR_UPDATE_HANDOFF with their decimal values plus SystemRoot, TEMP and TMP. Missing, empty or excessively long required inherited strings abort launch.

CODE.create[a] CreateProcessW receives the explicit executable, mutable command buffer, custom Unicode environment, extended startup information, no-window flag and the system directory as working directory. Setup is launched as a child without a shell elevation prompt. Creation failure produces LaunchFailed.

## Decode the result at the correct boundary

CODE.accept[a,f] After launch the caller waits on child exit and readiness, polling at 100 ms intervals against a 10,000 ms deadline. It requires readiness, a still-running child and no stop request before signaling acceptance. A timeout, early exit, stop or failure to signal can yield Unconfirmed. The helper independently waits for that acceptance before waiting for game exit.

CODE.return[a,c,d,e] A successful acceptance signal produces Scheduled. The UI advises closing the game and checking the installed version on return. Scheduled and Unconfirmed both suppress another CheckUpdate request in the same service state. Launch, stage and transport errors generally collapse to Failed. An invalid release or missing authority can surface as Unverified.

LIMIT.completion[a,f] The game-side handles close when start returns. There is no final installer exit result here. The receiving process can still reject a changed image identity, relaunch, permission change or later transaction failure. A later check of installed bytes and version is necessary to establish which copy became active.

CHECK.twoends[g,h] The synthetic host test distinguishes a child exiting successfully without readiness from SetupTestB acknowledging. It checks the untouched game before exit and then waits separately for staged bytes to reach the installed setup path. Preserve both checkpoints. The fake service test addresses UI request suppression independently of process behavior.

# PKG-18 | Where the separate fulfillment service meets the player
> mixed | commerce webhook Stripe checkout SMTP SQLite delivery redelivery | PKG-01 PKG-11 PKG-12 PKG-13 PKG-14
@a P commerce/README.md 1-5,13-15,36-38
@b P commerce/host.py 27-43,46-75,78-102
@c P commerce/service.py 15-67,70-88,91-134
@d P commerce/payments.py 5-8,53-94,96-135
@e P commerce/ledger.py 15-60,80-129,131-162,163-202
@f P commerce/test_service.py 245-284,496-514
@g P src/distribution/Service.cpp 119-155
@h P installer/CMakeLists.txt 1-33,35-87

## Identify which process owns which decision

REPORT.status[a] The commerce README describes local testing and prerequisites still outstanding before sales. This is the repository's reported state. No public checkout availability, account provisioning, approval or deployment follows from these files.

CODE.boundary[b,c,g,h] Setup does not embed these Python processes. The player's purchase action asks a shell to open a configured link. Import reads an attachment locally. The separate operator-side code provides a WSGI factory and worker. Its live ledger factory defaults to test mode and rejects initialization outside the explicitly selected live mode.

CODE.receive[c,d] The webhook expects POST at /stripe/webhook with identity-encoded JSON, a declared length up to 256 KiB and a signature over the original request. It invokes the provider SDK and checks the single timestamp within 300 seconds either way. Request failures return distinct client errors. Input I/O or database errors can return 503. An authenticated but ineligible event can return 204 without an order.

CODE.order[d,e] The accepted checkout must meet mode, payment link, completed and paid status, SKU, USD and 999-cent total checks. The order table makes event, session and payment intent unique. Refund and dispute notifications can place a matching order and queued redelivery on hold.

## Follow delivery and failure across separate transactions

CODE.recheck[b,c,d] The worker retrieves expanded line items and latest charge on each claim. It requires exactly one fixed-price, one-time item, the configured product, no added tax or discount, successful capture and no refund or dispute. Delivery uses the retrieved customer details email. A staged license and recipient are checked again before sending.

CODE.ledger[c,e] A claim gets a 120-second lease. Preparing mail saves signed bytes and recipient together. The sending step checks the lease and stored values before submission. Provider failures back off from 60 seconds up to one hour. Eight failures move a stage to review. A validation rejection can go directly to review.

CODE.mail[b,c,e] The adapter asks for authenticated SMTP over TLS on port 465. A successful send precedes recording acceptance and removing the active recipient. This leaves a crash interval in which the same attachment and message identifier could be retried. Acceptance does not establish inbox receipt or successful activation.

CODE.resend[c,e] Private redelivery requires a recorded successful delivery and verified original attachment. It limits accepted repeats to three in a rolling day and requires a 15-minute gap. Reused request identifiers are duplicates. A later lookup must match the original receipt and attachment. A server-side hold has no mechanism here to retract an already imported offline file.

CHECK.retry[c,e,f] With synthetic retrieval and mail only, fail one submission and advance the fake clock through the retry boundary. Compare attachment bytes and message identifiers across attempts. Then submit duplicate redelivery requests concurrently. Assert one queued case, distinguish limited and ineligible results and keep client activation as an independent observation.
