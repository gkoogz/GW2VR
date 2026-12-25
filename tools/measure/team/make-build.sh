# make-build.sh number "what is new" COMMIT...   (commit ids that were reported as ready, never a branch: 012 took unfinished work along)
#    conductor only: merge the branches into host, build, file it in team/builds/<number>
cd /d/GW2VR/Claude/swarm; n=$1; new=$2; shift 2
for b in "$@"; do case $b in feature/*) echo "give commit ids, not branches"; exit 1;; esac; grep -q "^$b " team/builds/cleared.txt 2>/dev/null && { echo "cleared: $(grep "^$b " team/builds/cleared.txt)"; continue; }; git -C host log -3 --format=%s $b | grep -i "in work\|not yet built" && { echo "$b is unfinished work"; exit 1; }; done
for b in "$@"; do (cd host; git merge --no-edit $b 2>&1 | tail -1; git diff --name-only --diff-filter=U | sed "s/^/CONFLICT in /"); [ -z "$(git -C host diff --name-only --diff-filter=U)" ] || { echo "resolve it, then run this again"; exit 1; }; done
if (cd host; git grep -q -E '^(<<<<<<<|>>>>>>>)' -- src tests CMakeLists.txt); then echo "MERGE CONFLICT"; exit 1; fi
made="$(git -C host log -1 --format=%h), $(for b in "$@"; do echo -n "$(git -C host log -1 --format=%h $b) "; done)" # what went in, noted BEFORE the build
powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1 -Name host -Targets GW2VRDesk 2>&1 | grep -aE "build exit|error" > team/builds/last.txt; cat team/builds/last.txt
grep -q "build exit 0" team/builds/last.txt || exit 1
if ! python team/check-shaders.py | grep "^host " | tee /dev/stderr | grep -q " 0 damaged"; then echo "DAMAGED SHADERS, no build filed"; exit 1; fi
mkdir -p team/builds/$n; cp out/host/rig/GW2VRDesk.dll team/builds/$n/
echo "build $n, 25 Dec $(date +%H:%M), host $made; new: $new" | tee team/builds/$n/NOTES.md; sha256sum team/builds/$n/GW2VRDesk.dll
