# alone.sh "command" ...: waits until nobody builds, the game is closed and no QUIET is set, sets QUIET, keeps it fresh, runs the commands, takes it away. Removes only its own.
Q=/d/GW2VR/Claude/swarm/team/QUIET; cd /d/GW2VR/Claude/swarm/scratch/motion
busy() { [ -e $Q ] || powershell -NoProfile -Command "if(Get-Process cl,ninja,link,Gw2-64,LitStereoTests,BakeStereo,ctest -ErrorAction SilentlyContinue){exit 0};exit 1"; }
n=0; while [ $n -lt 4 ]; do if busy; then n=0; else n=$((n+1)); fi; sleep 4; done
[ -e $Q ] && { echo "QUIET came first"; exit 1; }
echo "fixer 2, card alone" > $Q; ( while :; do sleep 60; [ -e $Q ] && touch $Q; done ) & k=$!; trap 'kill $k 2>/dev/null; grep -q "fixer 2" $Q 2>/dev/null && rm -f $Q; echo "QUIET away $(date +%T)"' EXIT
echo "alone from $(date +%T)"; sleep 3; for c in "$@"; do eval "$c"; done
