"""Incident studies consume the lighting inputs instead of post-effect masks."""
import struct
import tempfile
import unittest
from pathlib import Path

from StudyWorld import list_inputs, poses, verify_lighting


class IncidentStudy(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        (self.root/'camera.tsv').write_text('0 1 2 3 4 5 6 7 8 9 1000\n')
        (self.root/'eyes.tsv').write_text('0 0 ' + '1 '*19 + '6\n')
        for name in ('world.ppm', 'depth.f32', 'clean.ppm', 'reference.ppm',
                     'reference-depth.f32', 'native.ppm', 'native-depth.f32', 'lights.bin'):
            (self.root/('00-0-'+name)).write_bytes(b'example')
        self.packet = self.root/'00-0-incident.bin'

    def test_unmeasured_not_a_comparison(self):
        for data in (b'VLI1', struct.pack('<4sIII', b'VLI1', 64, 48, 0),
                     struct.pack('<4sIII', b'VLA1', 64, 48, 1)):
            self.packet.write_bytes(data)
            self.assertFalse(list(poses(self.root, incident=True)))

    def test_inputs_include_both_normal_fields(self):
        self.packet.write_bytes(struct.pack('<4sIII', b'VLI1', 64, 48, 1))
        def identity():
            return next(list_inputs([self.root], incident=True))['id']
        ids=[identity()]
        for name in ('eye-directions.ppm', 'reference-directions.ppm'):
            f=self.root/('00-0-'+name)
            f.write_bytes(bytes(65536))
            ids.append(identity())
            data=bytearray(65536)
            data[7013]=1
            f.write_bytes(data)
            ids.append(identity())
        self.assertEqual(len(set(ids)),len(ids))

    def test_reusing_a_folder_cannot_relabel_a_different_picture(self):
        self.packet.write_bytes(struct.pack('<4sIII', b'VLI1', 64, 48, 1))
        originals = list(list_inputs([self.root], incident=True))
        verify_lighting(originals)
        self.packet.write_bytes(struct.pack('<4sIII', b'VLI1', 64, 48, 65))
        with self.assertRaisesRegex(ValueError, 'changed or missing'):
            verify_lighting(originals)
        current = list(list_inputs([self.root], incident=True))
        verify_lighting(current)
        (self.root/'00-0-refracted-depth.f32').write_bytes(bytes(16))
        with self.assertRaisesRegex(ValueError, 'changed or missing'):
            verify_lighting(current)

    def test_distinct_light_records(self):
        def sample(flags):
            self.packet.write_bytes(struct.pack('<4sIII', b'VLI1', 64, 48, flags))
            inputs = list(list_inputs([self.root, self.root], incident=True))
            self.assertEqual(len(inputs), 1)
            return inputs[0]['id']
        self.assertNotEqual(sample(1), sample(1 | 64))
        self.assertFalse(list(poses(self.root)))
        (self.root/'00-0-lights.bin').unlink()
        self.assertFalse(list(poses(self.root, incident=True)))


if __name__ == '__main__':
    unittest.main()
