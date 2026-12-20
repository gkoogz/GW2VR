# Lion’s Arch geometry measurements

[Test findings](../../docs/Culling.md) cover both live Ultra runs. Local evidence is kept outside version control. The folders under `results` use the configured shadow distance as the folder name. They contain relative coordinates, a reduced timing trace and measurements. The two columns in `paired.txt` compare identical reference samples. The files under each distance describe all supported samples for that run, so the denominators differ.

Run the following in this directory with Python, NumPy and SciPy.

```powershell
python -B test_metrics.py
python -B AimEnvelope.py results/5012.5 results/10000
```

The remaining analysis tools require full local simulator recordings. These large per-eye files and the original unfiltered logs are excluded from the package. A walk recording contains `trace.txt` and `eyes` with paired primary and final depth planes in `depthKEY-L.bin` and `depthKEY-R.bin`. The intermediate caster depths use `tierKEY-L.bin` and `tierKEY-R.bin`. The independent reference folder contains the earlier seven-window trace and `build/eyes/tagsKEY-L.bin` and its right-eye counterpart. The high 16 bits identify the source sequence and the low 16 bits the frame-local mesh family.

```powershell
python -B WhichView.py REFERENCE
python -B ThreeTierDepth.py WALK
python -B MeasureRegisteredRear.py WALK --reference REFERENCE --keys 28 106 126 --physical --tier --sensitivity
python -B CompareRearWitnesses.py WALK_A WALK_B --reference REFERENCE --keys 126
python -B MeasureLightReach.py WALK --reference REFERENCE
python -B MeasureBoxes.py WALK --reference REFERENCE
```

The reference IDs and masks are specific to the plaza capture. For another capture, identify the landmarks and camera poses again before interpreting the measurements. A depth match is consistent with a surface at the right distance. It does not establish object identity or prove correct materials.
