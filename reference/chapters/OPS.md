
# OPS-01 | Resolve a player build from the files outward
> operation | revision baseline artifact installed setup B P GIT gateway rollback deployment receipt | BOOT-01 PKG-01 LAB-01 NEXT-01

@a E PKG26
@b P CMakeLists.txt 1-21,158-188
@c P src/Session.cpp 39-53
@d B tools/Bench.py 76-122
@e E D095

## Which thing is being examined?

RECORD.install[a] The day-zero identity describes a standalone player playtest, version 0.9.51.26. The five managed paths in that receipt include a proxy, player DLL, a renderer dependency, a license file and a setup executable. Establish file identity by path, byte length and digest. The copy verified at this observation says nothing about the modules loaded in some earlier process.

CODE.graph[b,c] The build requires a 64-bit Windows target using MSVC and selects C++17. CMake pins an OpenXR SDK archive by digest. A shader-baking target generates a header before renderer compilation. The standalone core's renderer function includes source from the tests tree and sets LAB and fixed-shader definitions. The source selects the head thread by additional guards. An excluded test target and a source shared by tests and the player have different implications.

RECORD.separation[a,e] The day-zero timing host seal and the last work experiment are different binary identities. Even equal Git revision fields cannot make their simulator or input digests equal. An exact statement about a run must cite the run's own receipt. A newer worktree can contain source which never executed in that interval.

## Order of checks

CHECK.provenance[a,b,c] Determine the install's actual entry point, selected core, dependent library identity and build profile. Recover the revision, compiler flags and generated inputs. Compare the receipt for the observed process. Record each discrepancy or unknown. A file version, package name or current branch alone is insufficient.

CHECK.cleanup[a,d] Before another simulator session, verify the normal game's original files can be restored, no other trial is active, the intended lab is in scope, and the measurement platform is authorized. A report or a status command is independent of a new experiment. Keep recovery possible if evidence validation fails.

LIMIT.reference[b,d] A reference-only edit can change a Git revision observed by a build receipt without changing any player source. Refresh the bench verification by its normal guarded route when required. Never relabel an old binary by editing its seal. Independent artifact evidence remains valid within its recorded scope.
