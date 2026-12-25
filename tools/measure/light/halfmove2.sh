# halfmove2.sh TAG: as halfmove.sh, but the head turns fast enough (20 degrees in half a second, peak about 63 degrees a second)
# to pass the 2 degree limit of the half-size estimates WITHIN one world. The old one peaked at 19 and never did.
# Estimates at half resolution off (0) and on (1) by turns, turning (t) and leaning (l), twice. 8 recordings, 5 GB.
for r in a b; do for v in 0 1; do
python rec.py $1t$r-$v 92 150 900 1100 850 "flag light-memory 0" "flag steady-picture 0" "flag half-estimates $v" "wave yaw 20 2 2"
python rec.py $1l$r-$v 92 150 900 1100 850 "flag light-memory 0" "flag steady-picture 0" "flag half-estimates $v" "wave x 0.3 4 2"
done; done
