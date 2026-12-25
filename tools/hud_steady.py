# How steady is the separated interface of a recorded frame?
#   python hud_steady.py <HudSteady.exe> <recording without extension> <scratch folder> [pictures] [skip=x0,y0,x1,y1]
# 1. Separate the recorded interface (fixed plane and windows).
# 2. Put exactly that interface over other scenery (moved, bright, dark, mirrored),
#    as the game would have, and separate it again.
# 3. The interface did not change, so every difference is a fault: opacity that
#    follows the scenery flickers while the camera moves and shows as a fringe
#    over the other eye's scenery.
# Figures are over the pixels that carry interface in either result.
import os, subprocess, sys
import numpy as np

exe, rec, scratch = sys.argv[1:4]
pictures = 'pictures' in sys.argv[4:]
# The minimap is taken whole from the game's own draws, which a recorded
# picture does not hold. skip=x0,y0,x1,y1 leaves its place out of the figures.
skip = [[int(v) for v in a[5:].split(',')] for a in sys.argv[4:] if a.startswith('skip=')]
skip = skip[0] if skip else None
os.makedirs(scratch, exist_ok=True)

def lane(name):
    raw = np.fromfile(name, dtype=np.uint8)
    w, h, fmt = np.frombuffer(raw[:12].tobytes(), dtype=np.uint32)
    px = raw[12:].reshape(int(h), int(w), 4)
    return px, int(fmt)

def save(name, px, fmt):
    with open(name, 'wb') as f:
        np.array([px.shape[1], px.shape[0], fmt], dtype=np.uint32).tofile(f)
        np.ascontiguousarray(px).tofile(f)

def separate(prefix):
    out = os.path.join(scratch, 'sheet.raw')
    r = subprocess.run([exe, prefix, rec, out], capture_output=True, text=True)
    if r.returncode:
        sys.exit('HudSteady failed: ' + r.stdout + r.stderr)
    raw = np.fromfile(out, dtype=np.uint8)
    # For comparing two builds bit for bit: one line per separated sheet.
    if os.environ.get('HUD_STEADY_HASHES'):
        import hashlib
        with open(os.environ['HUD_STEADY_HASHES'], 'a') as f:
            f.write(hashlib.sha256(raw.tobytes()).hexdigest() + '\n')
    w, rows, extra, sep = (int(v) for v in np.frombuffer(raw[:16].tobytes(), dtype=np.uint32))
    h = rows  # of the whole sheet
    body = raw[16:].astype(np.float32) / 255
    os.remove(out)
    return body, w, extra, sep

world8, fmt = lane(rec + '.world')
hud8, _ = lane(rec + '.hud')
ui8, _ = lane(rec + '.ui')
H, W = world8.shape[:2]
bgr = fmt in (87, 90, 91)
def rgb(px):  # float RGB of a recorded picture
    c = px[..., :3].astype(np.float32) / 255
    return c[..., ::-1] if bgr else c
def back(c):  # and the way back, as the game's target would hold it
    q = np.clip(np.rint(c * 255), 0, 255).astype(np.uint8)
    out = np.full((H, W, 4), 255, dtype=np.uint8)
    out[..., :3] = q[..., ::-1] if bgr else q
    return out

def planes(body, w, extra):
    sheet = body.reshape(-1, w, 4)
    main = sheet[:H]
    pane = np.zeros_like(main)
    pane[H - extra:] = sheet[H:H + extra]
    return main, pane

body, w, extra, sep = separate(rec)
main1, pane1 = planes(body, w, extra)
scene = rgb(world8)
def compose(under):
    fixed = main1[..., :3] + (1 - main1[..., 3:]) * under
    return fixed, pane1[..., :3] + (1 - pane1[..., 3:]) * fixed

fixed, final = compose(scene)
err = np.abs(final - rgb(ui8)).max(axis=2)
art1 = (main1[..., 3] > 2 / 255) | (pane1[..., 3] > 2 / 255)
print('Recorded frame %d x %d, windows separate %d. Interface on %.1f%% of it.' % (W, H, sep, 100 * art1.mean()))
print('Back over its own scenery against the game picture: mean %.4f, over 2/255 %.2f%%, over 0.1 %.3f%% of interface pixels.'
      % (err[art1].mean(), 100 * (err[art1] > 2 / 255).mean(), 100 * (err[art1] > .1).mean()))
lost = (np.abs(rgb(ui8) - scene).max(axis=2) > 6 / 255) & ~art1
print('Changed by the game but not taken: %.3f%% of the picture.' % (100 * lost.mean()))

ys, xs = np.mgrid[0:H, 0:W]
variants = {
    'moved':  np.roll(scene, (36, 64), axis=(0, 1)),
    'bright': 1 - (1 - scene) * .35,
    'dark':   scene * .3,
    'mirror': scene[:, ::-1],
}
alphas = {'fixed': [main1[..., 3]], 'windows': [pane1[..., 3]]}
worst = None
for name, under in variants.items():
    f2, u2 = compose(under)
    prefix = os.path.join(scratch, 'v')
    save(prefix + '.world', back(under), fmt)
    save(prefix + '.hud', back(f2), fmt)
    save(prefix + '.ui', back(u2), fmt)
    b2, _, e2, _ = separate(prefix)
    main2, pane2 = planes(b2, w, e2)
    for ext in ('.world', '.hud', '.ui'):
        os.remove(prefix + ext)
    for label, a, b in (('fixed', main1, main2), ('windows', pane1, pane2)):
        art = (a[..., 3] > 2 / 255) | (b[..., 3] > 2 / 255)
        if skip:
            art[skip[1]:skip[3], skip[0]:skip[2]] = False
        if not art.any():
            continue
        da = np.abs(a[..., 3] - b[..., 3])
        black = np.abs(a[..., :3] - b[..., :3]).max(axis=2)
        white = np.abs((a[..., :3] + 1 - a[..., 3:]) - (b[..., :3] + 1 - b[..., 3:])).max(axis=2)
        seen = np.maximum(black, white)
        alphas[label].append(b[..., 3])
        print('%-6s %-7s opacity differs: mean %.4f, over 0.1 %.2f%%, over 0.25 %.2f%%. Seen over black or white: over 0.1 %.2f%%, worst %.2f. (%d px)'
              % (name, label, da[art].mean(), 100 * (da[art] > .1).mean(), 100 * (da[art] > .25).mean(),
                 100 * (seen[art] > .1).mean(), seen[art].max(), art.sum()))
        if label == 'fixed' and (worst is None or (da > .1).sum() > (worst[1] > .1).sum()):
            worst = (name, da, b)
for label, stack in alphas.items():
    s = np.stack(stack)
    art = s.max(axis=0) > 2 / 255
    if skip:
        art[skip[1]:skip[3], skip[0]:skip[2]] = False
    spread = s.max(axis=0) - s.min(axis=0)
    if art.any():
        print('%-7s opacity range over all scenery: over 0.1 on %.2f%%, over 0.25 on %.2f%% of its pixels.'
              % (label, 100 * (spread[art] > .1).mean(), 100 * (spread[art] > .25).mean()))
    if label == 'fixed':
        fixedSpread = spread
# A camera pan: the same interface over scenery that moves 48 x 27 pixels per
# frame, the frames given to one session in their order. Here the true opacity
# is known, it is the one the interface was laid down with. Flicker is the
# change of the answer from one frame to the next.
def pan(count):
    names = []
    for k in range(count):
        under = np.roll(scene, (27 * k, 48 * k), axis=(0, 1))
        f2, u2 = compose(under)
        prefix = os.path.join(scratch, 'pan%d' % k)
        save(prefix + '.world', back(under), fmt)
        save(prefix + '.hud', back(f2), fmt)
        save(prefix + '.ui', back(u2), fmt)
        names.append(prefix)
    return names
frames = 8
names = pan(frames)
last = None
for n in (frames - 2, frames - 1, frames):
    b2, _, e2, _ = separate(','.join(names[:n]))
    alpha = planes(b2, w, e2)[0][..., 3]
    art = (main1[..., 3] > 2 / 255) | (alpha > 2 / 255)
    if skip:
        art[skip[1]:skip[3], skip[0]:skip[2]] = False
    wrong = np.abs(alpha - main1[..., 3])[art]
    line = 'pan, frame %d: opacity against the true one: mean %.4f, over 0.1 %.2f%%, over 0.25 %.2f%%.' % (
        n, wrong.mean(), 100 * (wrong > .1).mean(), 100 * (wrong > .25).mean())
    if last is not None:
        step = np.abs(alpha - last)[art]
        line += ' Against the frame before: mean %.4f, over 0.1 %.2f%%, over 0.25 %.2f%%.' % (
            step.mean(), 100 * (step > .1).mean(), 100 * (step > .25).mean())
    print(line)
    before, last = last, alpha
for prefix in names:
    for ext in ('.world', '.hud', '.ui'):
        os.remove(prefix + ext)
# The interface itself changes while the camera pans: a box closes, a bar
# empties. Each frame's interface is the recorded one at a strength, so the
# true opacity is known again. What earlier frames proved is then out of date:
# the frames in their order must not be worse than the last frame alone.
def fading(title, strengths, report):
    names = []
    for k, s in enumerate(strengths):
        under = np.roll(scene, (27 * k, 48 * k), axis=(0, 1))
        f2 = s * main1[..., :3] + (1 - s * main1[..., 3:]) * under
        u2 = pane1[..., :3] + (1 - pane1[..., 3:]) * f2
        prefix = os.path.join(scratch, 'fade%d' % k)
        save(prefix + '.world', back(under), fmt)
        save(prefix + '.hud', back(f2), fmt)
        save(prefix + '.ui', back(u2), fmt)
        names.append(prefix)
    for n in report:
        true = strengths[n - 1] * main1[..., 3]
        line = '%s, frame %d at strength %.1f:' % (title, n, strengths[n - 1])
        for label, group in (('alone', names[n - 1:n]), ('in order', names[:n])):
            b2, _, e2, _ = separate(','.join(group))
            alpha = planes(b2, w, e2)[0][..., 3]
            art = (true > 2 / 255) | (alpha > 2 / 255)
            if skip:
                art[skip[1]:skip[3], skip[0]:skip[2]] = False
            wrong = np.abs(alpha - true)[art]
            line += ' %s mean %.4f, over 0.1 %.2f%%, over 0.25 %.2f%%;' % (
                label, wrong.mean(), 100 * (wrong > .1).mean(), 100 * (wrong > .25).mean())
        print(line)
    for prefix in names:
        for ext in ('.world', '.hud', '.ui'):
            os.remove(prefix + ext)
fading('jump', [1] * 6 + [.5] * 5, (7, 8, 9, 11))
fading('fade', [1] * 4 + [.9, .8, .7, .6, .5, .4], (5, 7, 10))
# A camera that stands still shows the same picture again and again. That
# proves nothing new, so the answer must stay the one of a single frame.
b3, _, e3, _ = separate(','.join([rec] * 6))
still = np.abs(planes(b3, w, e3)[0][..., 3] - main1[..., 3])
art = main1[..., 3] > 2 / 255
if skip:
    art[skip[1]:skip[3], skip[0]:skip[2]] = False
print('still, the recorded frame six times against once: opacity differs: mean %.4f, over 0.1 %.2f%%, worst %.2f.'
      % (still[art].mean(), 100 * (still[art] > .1).mean(), still[art].max()))
if pictures:
    from PIL import Image
    pink = np.array([1, 0, 1], dtype=np.float32)
    sheet = planes(b2, w, e2)[0]
    over = sheet[..., :3] + (1 - sheet[..., 3:]) * pink
    Image.fromarray((np.clip(over, 0, 1) * 255).astype(np.uint8)).save(os.path.join(scratch, 'pan-over-pink.png'))
    Image.fromarray((np.clip(np.abs(alpha - main1[..., 3]) * 4, 0, 1) * 255).astype(np.uint8)).save(os.path.join(scratch, 'pan-wrong.png'))
    Image.fromarray((np.clip(np.abs(alpha - before) * 4, 0, 1) * 255).astype(np.uint8)).save(os.path.join(scratch, 'pan-step.png'))
# Where it happens: a coarse map of unsteady pixels, in thousands per cell.
gy, gx = 9, 16
cells = (fixedSpread > .1).reshape(gy, H // gy, gx, W // gx).sum(axis=(1, 3))
print('Unsteady fixed-plane pixels per %d x %d cell:' % (W // gx, H // gy))
for row in cells:
    print(' '.join('%5d' % v for v in row))
if pictures:
    from PIL import Image
    Image.fromarray((np.clip(fixedSpread * 4, 0, 1) * 255).astype(np.uint8)).save(os.path.join(scratch, 'spread.png'))
    pink = np.array([1, 0, 1], dtype=np.float32)
    over = main1[..., :3] + (1 - main1[..., 3:]) * pink
    Image.fromarray((np.clip(over, 0, 1) * 255).astype(np.uint8)).save(os.path.join(scratch, 'fixed-over-pink.png'))
    over = pane1[..., :3] + (1 - pane1[..., 3:]) * pink
    Image.fromarray((np.clip(over, 0, 1) * 255).astype(np.uint8)).save(os.path.join(scratch, 'windows-over-pink.png'))
    Image.fromarray((np.clip(rgb(ui8), 0, 1) * 255).astype(np.uint8)).save(os.path.join(scratch, 'game.png'))
    Image.fromarray((main1[..., 3] * 255).astype(np.uint8)).save(os.path.join(scratch, 'fixed-opacity.png'))
