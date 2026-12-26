# k-build.sh: only builds work/keep. Refuses while QUIET is set.
[ -e /d/GW2VR/Claude/swarm/team/QUIET ] && { echo "QUIET is set, not started"; exit 1; }
P=/d/GW2VR/Claude/swarm/panes; G=/d/GW2VR/Claude/swarm/scratch/motion/gate
cd $P && [ "$(git branch --show-current)" = "${BRANCH:-work/keep}" ] || { echo "wrong branch"; exit 1; }
powershell -NoProfile -ExecutionPolicy Bypass -File ../build.ps1 -Name panes -Targets LightingCost,LitStereoTests > $G/k-build.txt 2>&1; tail -1 $G/k-build.txt
grep -q "build exit 0" $G/k-build.txt || { grep "error\|FAILED" $G/k-build.txt | head -8; exit 1; }
mkdir -p ../out/panes/${TO:-k}; cp -f ../out/panes/LightingCost.exe ../out/panes/LitStereoTests.exe ../out/panes/${TO:-k}/ && echo "copied to out/panes/${TO:-k}"
