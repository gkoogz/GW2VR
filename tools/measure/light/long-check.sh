# long-check.sh: builds work/long-estimates and tests it: off = bit for bit 785a384, on = the tool's loose way, full test run with it off and on. No timing; gives way to QUIET.
Q=/d/GW2VR/Claude/swarm/team/QUIET; M=/d/GW2VR/Claude/swarm/scratch/motion; G=$M/gate; O=/d/GW2VR/Claude/swarm/out/panes
free() { n=0; while [ $n -lt 4 ]; do if [ -e $Q ]; then n=0; else n=$((n+1)); fi; sleep 5; done; }
cd /d/GW2VR/Claude/swarm/panes; [ "$(git branch --show-current)" = work/long-estimates ] || exit 1; free
powershell -NoProfile -ExecutionPolicy Bypass -File ../build.ps1 -Name panes -Targets GW2VRLab,GW2VRCore,LightingCost,LitStereoTests > $G/long-build.txt 2>&1; tail -1 $G/long-build.txt; grep -q "build exit 0" $G/long-build.txt || { grep "error\|FAILED" $G/long-build.txt | head -5; exit 1; }
mkdir -p $O/long; cp -f $O/LightingCost.exe $O/LitStereoTests.exe $O/long/; free
sed 's/for e in ready k/for e in ready long/' $M/k-same.sh > $M/long-same.sh; bash $M/long-same.sh > $G/long-same.txt; awk '{print $1, $(NF-2), $NF}' $G/long-same.txt | sort | uniq -c
cd $O/long
for s in "" lasting-estimates; do while :; do free; env ${s:+GW2VR_SWITCH_ON=$s} ./LitStereoTests.exe > $G/long-test${s:+-on}.txt 2>&1 & p=$!; cut=0; while kill -0 $p 2>/dev/null; do [ -e $Q ] && { kill $p; cut=1; break; }; sleep 1; done; wait $p; r=$?; [ $cut = 0 ] && break; done; echo "tests ${s:-as shipped}: exit $r $(grep -i 'stereo failed' $G/long-test${s:+-on}.txt | cut -c1-200)"; done; date +%T
