"""Checks for the surface-based lighting breakdown in AttributeChanges."""
import unittest
from unittest.mock import patch

import numpy as np

import AttributeChanges as audit


class CameraChanges(unittest.TestCase):
    def test_actual_time_not_render_count(self):
        ms = [0, 5, 54, 94, 118, 159, 300, 398, 500, 902]
        views = [dict(frame=i) for i in range(len(ms))]
        data = {v['frame']: dict(opaque=1, lit=1, graded=1) for v in views}
        # Missing pass interrupts the comparison. No result across a capture
        # hitch. The closest earlier view can be several updates back.
        del data[6]['lit']
        def pairs(dt):
            return [(a['frame'], b['frame']) for a, b in audit.separated(views, data, ms, 5, dt)]
        self.assertEqual(pairs(100), [(3, 1), (4, 1), (5, 2), (8, 7)])
        self.assertEqual(pairs(0), [(2, 1), (3, 2), (4, 3), (5, 4), (8, 7), (9, 8)])
        for bad in (-1, np.nan):
            with self.assertRaises(ValueError):
                pairs(bad)

    def test_projection(self):
        hit = np.array([[0, 0, 1], [0, 0, 0], [0, 0, -.01], [0, 0, -.011],
                        [2, 1, -2], [2, 1.1, -2], [-2.1, 0, -2]])
        np.testing.assert_array_equal(audit.camera_zones(hit, [1., .5]), [0, 0, 0, 2, 2, 1, 1])
        for bad in (np.nan, -1, 0):
            with self.assertRaises(ValueError):
                audit.camera_zones(hit, [1., bad])

    def test_both_directions(self):
        start, end = np.indices((3, 3))
        result = audit.camera_region(start, end)
        np.testing.assert_array_equal(result, [[1, 0, 0], [0, 3, 2], [0, 2, 4]])
        self.assertEqual(set(result.ravel()), set(range(len(audit.REGIONS))))

    def test_world_crossing_with_offset(self):
        eye = np.array([40., 5., 7.])
        cameras = np.array([[40., 5., 8.5], [40., 5., 7.5]])
        axes = audit.basis(np.zeros(2), np.zeros(2))
        relative = np.array([[[0., 0., 1.], [3., 0., 5.], [0., 0., 1.505]]])
        now = dict(frame=1, origin=eye, location=relative)
        observed = audit.partition(now, dict(frame=0), cameras, axes, np.ones((2, 2)))
        np.testing.assert_array_equal(observed, [[0, 4, 0]])

    def test_unchanged_surface_required(self):
        shape = (1, 4)
        im = np.zeros((4, 16), 'u1')
        old, new = [dict(frame=i, image=im) for i in range(2)]
        table = {0: {}, 1: {}}
        # All four patches have a final change, but only the first has
        # stable material, matching depth and the leading change at light.
        for i in table:
            for stage in ('opaque', 'lit', 'graded'):
                data = [0, 15, 0, 0] if stage == 'opaque' else [80, 80, 80, 0]
                if stage == 'graded':
                    data[-1] = 80
                a = np.repeat(np.array(data, 'u1'), 4)*i
                table[i][stage] = np.broadcast_to(a[None, :, None], (4, 16, 3))
        with patch.object(audit, 'project', return_value=(np.zeros((*shape, 2), 'f'), None)):
            common = np.array([[True, True, False, True]])
            r = audit.contributions(new, old, table, common, common, np.zeros(shape, 'i'))
        self.assertEqual(r['by_camera']['cross_origin'], dict(stable=2, lit=1))
        self.assertEqual(r['residual']['cross_origin'], dict(total=80, over6=1, over12=1, over24=1))
        self.assertEqual(r['contributions']['graded'], 1)


if __name__ == '__main__':
    unittest.main()
