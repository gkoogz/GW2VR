"""Check whether a GW2 camera could supply an eye. Numeric motion-host traces only."""

import argparse
from pathlib import Path

import numpy as np


def norm(a):
    return np.linalg.norm(a, axis=-1)


def unit(a):
    length = norm(a)
    if np.any(length < 1e-6):
        raise ValueError("degenerate frame")
    return a / length[..., None]


def dot(a, b):
    return np.sum(a * b, axis=-1)


def angle(a, b):
    return np.degrees(np.arccos(np.clip(dot(a, b), -1, 1)))


def col(rows, prefix):
    return np.column_stack([rows[prefix + i] for i in ("xyz" if len(prefix) == 1 else "XYZ")])


def orient(q):
    """Columns give eye right, up and *forward* in source right, up, forward.

    OpenXR uses back-positive Z. Change basis on both sides of the rotation.
    """
    x, y, z, w = np.moveaxis(unit(q), -1, 0)
    return np.stack([1 - 2*(y*y + z*z), 2*(x*y - w*z), -2*(x*z + w*y),
                     2*(x*y + w*z), 1 - 2*(x*x + z*z), -2*(y*z - w*x),
                     -2*(x*z - w*y), -2*(y*z + w*x), 1 - 2*(x*x + y*y)],
                    axis=-1).reshape((*q.shape[:-1], 3, 3))


def orbit_floor(eye, aim, side):
    """Position error even with exact aim, unconstrained height and any zoom >= 0."""
    forward = unit(aim * [1, 0, 1])
    right = np.cross([0, 1, 0], forward)
    return np.hypot(dot(eye, right) - side, np.maximum(0, dot(eye, forward)))


def coverage(lens, planes):
    """Clip the eye tangent rectangle to half-spaces a*x + b*y + c >= 0."""
    l, r, d, u = lens
    poly = [(l, d), (r, d), (r, u), (l, u)]
    for a, b, c in planes:
        output = []
        x, y = poly[-1]
        z = a*x + b*y + c
        for h, k in poly:
            s = a*h + b*k + c
            if (s >= 0) != (z >= 0):
                f = z/(z - s)
                output.append((x + f*(h - x), y + f*(k - y)))
            if s >= 0:
                output.append((h, k))
            x, y, z = h, k, s
        if len(output) < 3:
            return 0.0
        poly = output
    area = sum(x*b - y*a for (x, y), (a, b) in zip(poly, poly[1:] + poly[:1]))
    return max(0.0, min(1.0, area/(2*(r-l)*(u-d))))


def footprint(lens, game, rotation, origin, depth):
    """Zero for infinity, otherwise axial metres in the left eye.

    Count rays in the desktop projection. No occlusion, streaming, view masks
    or near/far clipping. Neither the game nor the simulator is modified.
    """
    h, v = game
    sides = np.array([[1, 0, h], [-1, 0, h], [0, 1, v], [0, -1, v]])
    planes = sides @ rotation
    if depth:
        planes[..., 2] += origin @ sides.T / depth
    if planes.ndim == 2:
        return coverage(lens, planes.tolist())
    return np.array([coverage(lens, a) for a in planes.tolist()])


def require(condition, reason):
    if not np.all(condition):
        raise ValueError(reason)


def read(camera, timing):
    data = []
    for path in (camera, timing):
        if path.stat().st_size > 7 * 1024 * 1024:
            raise ValueError("unexpected motion file size")
        rows = np.genfromtxt(path, names=True, ndmin=1, encoding="ascii")
        require(1 < len(rows) <= 8192, "invalid recording length")
        require(np.isfinite(np.stack([rows[k] for k in rows.dtype.names])), "nonfinite data")
        data.append(rows)
    a, p = data
    p = p[p['s'] > 0]
    t = a['t']
    require(len(t) == len(p) and len(t) <= 4096 and t[0] < .1 and 30 <= t[-1] < 30.2,
            "incomplete capture")
    require((np.diff(t) > 0) & (np.diff(t) < .15), "discontinuous clock")
    require((np.abs(p['s'] - t) < .00001) & (p['source'] == a['seq']) &
            (p['scene'] == a['scene']) & (a['scene'] > 0), "wrong timing trace")
    require((p['geometry'] == 1) & (p['thread'] == 1) & (p['failed'] == 0) &
            (p['projected'] == 1) & (a['held'] == 0) & (a['delayed'] == 0),
            "missing or delayed view")
    require(np.ptp(np.unwrap(a['desk'])) < .005, "desk moved during stationary run")
    require((a['orbit'] == a['orbit'][0]) & np.isin(a['orbit'], [0, 1]), "mixed modes")
    for k in ('w', 'h', 'requestedHz'):
        require((p[k] > 0) & (p[k] == p[k][0]), "invalid or changing display")
    require((p['sceneAge'] >= 0) & (p['pairAge'] >= 0), "negative age")
    for k in ('fov', 'aspect', 'left', 'right', 'down', 'up'):
        require(np.ptp(a[k]) < .00001, "changing lens")
    require((a['left'] < 0) & (a['down'] < 0) & (a['right'] > 0) & (a['up'] > 0) &
            (a['fov'] > 0) & (a['fov'] < np.pi) & (a['aspect'] > 0), "invalid lens")
    return a, p


def reconstruct(a):
    s, f, u = col(a, 'source'), col(a, 'f'), col(a, 'u')
    q = np.column_stack([a['q'+k] for k in 'xyzw'])
    for direction in (f, u, q):
        require(np.abs(norm(direction) - 1) < .001, "invalid orientation")
    require(np.abs(dot(f, u)) < .001, "invalid basis")
    r = unit(np.cross(u, f))
    basis = np.stack([r, unit(np.cross(f, r)), unit(f)], axis=-1)
    rotation = orient(q)
    world = basis @ rotation
    l, b = col(a, 'l') * [1, 1, -1], col(a, 'r') * [1, 1, -1]
    left = s + np.einsum("nij,nj->ni", basis, l)
    center = s + np.einsum("nij,nj->ni", basis, (l+b)*.5)
    require((norm(b-l) > .02) & (norm(b-l) < .12), "invalid eye spacing")
    require(norm(unit(b-l) - rotation[:, :, 0]) < .001, "eye offsets disagree with orientation")
    require(np.abs(norm(center - col(a, 'viewer')) - norm(col(a, 'lean'))) < .001,
            "lean and eye midpoint disagree")
    return s, f, left, center, world, rotation, l


def pinhole(origin, axes, lens):
    """3x4 world-to-clip map. Divide x,y by forward distance for NDC.

    These coordinates are avatar-relative. Avoid imposing a depth encoding,
    near/far plane or handedness convention on a prospective camera provider.
    """
    l, r, d, u = lens
    k = np.array([[2/(r-l), 0., -(r+l)/(r-l)],
                  [0., 2/(u-d), -(u+d)/(u-d)],
                  [0., 0., 1.]])
    view = np.swapaxes(axes, -1, -2)
    return k @ np.concatenate([view, -(view @ origin[..., None])], axis=-1)


def verify_eye(a, eye, world, lens):
    """Reproject the corners and center of an independent simulated eye."""
    # Derive the test rays from programmed yaw, pitch and roll rather than
    # reverse-transforming our own projection or reading the relative quaternion.
    yaw = a['desk'] + a['targetYaw']
    pitch, roll = a['targetPitch'], a['targetRoll']
    forward = np.column_stack([-np.sin(yaw)*np.cos(pitch), np.sin(pitch),
                               np.cos(yaw)*np.cos(pitch)])
    horizontal = unit(np.cross([0, 1, 0], forward))
    right = horizontal*np.cos(roll[:, None]) + np.cross(forward, horizontal)*np.sin(roll[:, None])
    up = np.cross(forward, right)
    lean = col(a, 'lean')
    # LOCAL metres are relative to the level desk, before head rotation.
    desk = a['desk']
    shift = np.column_stack([np.cos(desk)*lean[:, 0] + np.sin(desk)*lean[:, 2],
                             lean[:, 1], np.sin(desk)*lean[:, 0] - np.cos(desk)*lean[:, 2]])
    expected = col(a, 'viewer') + shift - .5*norm(col(a, 'r')-col(a, 'l'))[:, None]*right
    require(norm(expected - eye) < .001, "eye and expected lean disagree")
    project = pinhole(eye, world, lens)
    l, r, d, u = lens
    worst = 0.
    for x, y in [(-1, -1), (1, -1), (0, 0), (1, 1), (-1, 1)]:
        ray = forward + .5*(l+r + (r-l)*x)*right + .5*(d+u + (u-d)*y)*up
        for length in (1., 20.):
            point = expected + length*ray
            clip = project[..., :3] @ point[..., None] + project[..., 3:]
            require(clip[:, 2, 0] > 0, "point behind eye")
            ndc = clip[:, :2, 0]/clip[:, 2:, 0]
            worst = max(worst, float(np.max(np.abs(ndc - [x, y]))))
    return worst


def solid_angle(l, r, d, u):
    def integral(x, y):
        return np.arctan2(x*y, np.sqrt(1 + x*x + y*y))
    return integral(r, u) - integral(l, u) - integral(r, d) + integral(l, d)


def report(a, p):
    s, f, eye, center, world, rotation, local = reconstruct(a)
    t = a['t']
    target = world[:, :, 2]
    yaw = np.rad2deg(a['targetYaw'])
    tilt = np.rad2deg(a['targetPitch'])
    moving = (np.abs(np.gradient(yaw, t)) > 5) | (np.abs(np.gradient(tilt, t)) > 5)
    require(moving.sum() >= 25, "no head turns")
    side = dot(s, unit(np.cross([0, 1, 0], f)))
    gap = norm(center-s)
    delta = norm(eye-s)
    floor = orbit_floor(eye, target, side)
    err = angle(unit(f), target)
    native = np.degrees(np.unwrap(np.arctan2(f[:, 0], f[:, 2])))
    native = native[0] - native
    lens = [a[k][0] for k in ('left', 'right', 'down', 'up')]
    residual = verify_eye(a, eye, world, lens)
    require(residual < .0005, "head and display projections disagree")
    v = np.tan(a['fov'][0] * .5)
    game = (v * a['aspect'][0], v)
    inside = footprint(lens, game, np.eye(3), np.zeros(3), 0)
    print("Orbit" if a['orbit'][0] else "Fixed",
          f"{len(t)} samples, {len(np.unique(a['scene']))} scenes,"
          f" {len(np.unique(p['pair']))} pairs, {moving.sum()} moving")
    print(f"Submitted {int(p['w'][0])}x{int(p['h'][0])},"
          f" requested {int(p['requestedHz'][0])} Hz")
    print(f"Camera {np.degrees(2*np.arctan(game[0])):.2f} x"
          f" {np.degrees(2*np.arctan(game[1])):.2f} deg,"
          f" matching eye pose covers {inside:.2%} of left rectangle.")
    l, r, d, u = lens
    h = game[0]
    area = solid_angle(max(l, -h), min(r, h), max(d, -v), min(u, v))
    print(f"Angular overlap {area / solid_angle(*lens):.2%}."
          f" Left lens {np.degrees(np.arctan(r) - np.arctan(l)):.2f} x"
          f" {np.degrees(np.arctan(u) - np.arctan(d)):.2f} deg."
          f" Worst analytic residual {residual:.3g} NDC.")
    print("Hold       n    turn   gap_m  left_m   min_m err_deg")
    windows = [('neutral', 1.9, 2.9), ('lean+roll', 4.7, 5.42),
               ('30', 8.35, 8.95), ('75', 11.6, 12.35), ('120', 14.95, 15.65),
               ('up24', 21.28, 21.95), ('-46/-13', 25, 25.74), ('home', 28.9, 29.95)]
    holds = [(0, 0), (0, 0), (30, 0), (75, 0), (120, 0), (0, 24), (-46, -13), (0, 0)]
    for (label, start, end), (heading, elevation) in zip(windows, holds):
        pick = (t >= start) & (t <= end)
        require(pick.sum() >= 5, "missing hold")
        require((np.abs(yaw[pick] - heading) < .01) & (np.abs(tilt[pick] - elevation) < .01),
                "unexpected motion sequence")
        stats = [np.median(x[pick]) for x in (native, gap, delta, floor, err)]
        print(f"{label:9} {pick.sum():3}", ' '.join(f"{v:7.3f}" for v in stats))
    print("Turning frames                       median     p95")

    def quantiles(label, values):
        m, high = np.percentile(values[moving], [50, 95])
        print(f"{label:36} {m:7.3f} {high:7.3f}")

    quantiles("midpoint gap (m)", gap)
    quantiles("left gap (m)", delta)
    quantiles("best left gap, orbit only (m)", floor)
    quantiles("direction error (deg)", err)
    quantiles("age of captured scene (ms)", p['sceneAge'])
    quantiles("age of rendered pair (ms)", p['pairAge'])
    # What a perfect, unpredicted camera at scene time would miss if we
    # kept the measured age. A scenario only, not input latency.
    when = t - .001*p['sceneAge']
    require(when[moving] >= t[0], "no pose history at scene time")

    def lag(values):
        return np.column_stack([np.interp(when, t, axis) for axis in values.T])

    quantiles("same-age exact eye, gap (m)", norm(eye-lag(eye)))
    quantiles("same-age exact eye, angle (deg)", angle(target, unit(lag(target))))
    print("Left rectangle available (%)      p05  median     p95")
    for distance in (4, 12, 40, 0):
        values = footprint(lens, game, rotation[moving], local[moving], distance)
        stats = np.percentile(values*100, [5, 50, 95])
        label = f"{distance} m" if distance else "infinity"
        print(f"{label:30}", ' '.join(f"{x:7.2f}" for x in stats))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path, nargs="+",
                        help="camera-NN.tsv, next to its pace-NN.tsv")
    args = parser.parse_args()
    for path in args.trace:
        if not path.match("camera-0[1-6].tsv"):
            parser.error("expected camera-01.tsv through camera-06.tsv")
        try:
            report(*read(path, path.with_name(path.name.replace("camera-", "pace-"))))
        except (KeyError, ValueError, OSError) as exc:
            parser.error(str(exc))


if __name__ == "__main__":
    main()
