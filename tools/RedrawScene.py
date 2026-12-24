"""Redraw one recorded pose with the current lighting pass and save PNGs.

  python tools/RedrawScene.py REPLAY OUT WORK NAME IMAGES META POSE [pair|left|lights|warm]

REPLAY is LitStereoTests.exe of the build under test. IMAGES holds the
recorded planes (NN-E-native.ppm and so on), META holds eyes.tsv and
camera.tsv. Both are only read. The needed planes are copied to WORK,
because the replay reads its current directory, and removed afterwards.

What this shows: the recorded raster of each eye (made by the build that
recorded it) after the CURRENT lighting, sky and gap repair. It does not
show water, particles, the HUD or changes to geometry replay, because the
recordings keep no draw lists. The recorded finished picture of the older
build is saved next to it under a name that says so.

Every mode starts with empty sky and light history, as after a map change.
With 'warm', POSE is a list such as 06,10: the earlier recorded poses are
replayed first into the same history and only the last one is saved.
"""
import shutil
import subprocess
import sys
from pathlib import Path

from PIL import Image

PLANES = {'clean.ppm', 'world.ppm', 'depth.f32', 'display.f32', 'native.ppm', 'native-depth.f32',
          'reference.ppm', 'reference-depth.f32', 'refracted-depth.f32', 'lights.bin'}
SIDES = ('left', 'right')


def redraw(replay, out, work, name, images, meta, pose, mode):
    images, meta = Path(images), Path(meta)
    poses = [f'{int(p):02}' for p in pose.split(',')]
    if len(poses) > 1 and mode != 'warm':
        raise SystemExit('Only warm accepts several poses')
    pose = poses[-1]
    stage, raw = Path(work)/'stage'/name, Path(work)/'raw'/name
    for folder in (stage, raw):
        shutil.rmtree(folder, ignore_errors=True)
        folder.mkdir(parents=True)
    try:
        for table in ('eyes.tsv', 'camera.tsv'):
            shutil.copyfile(meta/table, stage/table)
        for step in poses:
            for eye in ('0', '1') if mode == 'pair' else ('0',):
                for plane in PLANES:
                    source = images/f'{step}-{eye}-{plane}'
                    if source.exists():
                        shutil.copyfile(source, stage/source.name)
        # The recorder kept this plane for the left eye only. The replay
        # just asks whether the scene had a second, scene-reading pass,
        # and never opens the right eye's file. Both eyes share the scene.
        if mode == 'pair' and (stage/f'{pose}-0-refracted-depth.f32').exists():
            (stage/f'{pose}-1-refracted-depth.f32').touch()
        command = {'pair': '--gpu-study-pair', 'left': '--gpu-study', 'lights': '--gpu-study-light',
                   'warm': '--gpu-study-sequence'}[mode]
        run = subprocess.run([str(replay), command, str(raw), 'now', *(str(int(p)) for p in poses)], cwd=stage,
                             capture_output=True, text=True, timeout=110)
        if run.returncode:
            raise SystemExit(f'{name}: replay failed ({run.returncode}) {run.stdout[-300:]}{run.stderr[-300:]}')
        target = Path(out)/name
        target.mkdir(parents=True, exist_ok=True)
        for eye, side in enumerate(SIDES):
            now = raw/f'{pose}-{eye}-recheck-now.ppm'
            if now.exists():
                Image.open(now).save(target/f'now-lighting-{side}.png')
            old = images/f'{pose}-{eye}-final.ppm'
            if old.exists():
                Image.open(old).save(target/f'oldbuild-final-{side}.jpg', quality=93, subsampling=0)
        game = images/f'{pose}-0-world.ppm'
        if game.exists():
            Image.open(game).save(target/'game.png')
        print(f'{name}: {", ".join(sorted(p.name for p in target.iterdir()))}')
    finally:
        shutil.rmtree(stage, ignore_errors=True)
        shutil.rmtree(raw, ignore_errors=True)


if __name__ == '__main__':
    if len(sys.argv) not in (8, 9):
        raise SystemExit(__doc__)
    redraw(*sys.argv[1:8], sys.argv[8] if len(sys.argv) == 9 else 'left')
