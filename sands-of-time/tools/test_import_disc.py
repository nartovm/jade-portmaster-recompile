import hashlib
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import import_disc as disc


def make_disc(bad=None):
    data = bytearray(48 * disc.SECTOR)
    data[65536:65556] = data[67564:67584] = disc.MAGIC
    struct.pack_into('<II', data, 65556, 34, 2048)

    def entry(sector, offset, name, start, size, link=0, flags=0):
        pos = sector * disc.SECTOR + offset
        struct.pack_into('<HHIIBB', data, pos, 0, link, start, size, flags, len(name))
        data[pos+14:pos+14+len(name)] = name

    entry(34, 0, b'default.xbe', 40, 4, 8)
    entry(34, 32, bad or b'VIDEO', 35, 2048, 8 if bad == b'loop' else 0, 16)
    entry(35, 0, b'test', 41, 5)
    data[40*2048:40*2048+4] = b'test'
    data[41*2048:41*2048+5] = b'hello'
    return data


class TestDisc(unittest.TestCase):
    def test_import(self):
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            data = make_disc()
            archive, dest = folder / 'test.zip', folder / 'retail'
            with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as z:
                z.writestr('../test.iso', data)
            with patch.multiple(disc, ISO_SIZE=len(data), REQUIRED={'video', 'default.xbe'}):
                with self.assertRaisesRegex(ValueError, 'SHA-256'):
                    disc.import_disc(archive, dest)
                self.assertFalse(dest.exists())
                with patch.object(disc, 'XBE', hashlib.sha256(b'test').hexdigest()):
                    disc.import_disc(archive, dest)
                self.assertEqual((dest/'VIDEO/test').read_bytes(), b'hello')
                with self.assertRaises(FileExistsError):
                    disc.import_disc(archive, dest)

    def test_bare_iso(self):
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            data = make_disc()
            archive, dest = folder / 'Disc.ISO', folder / 'retail'
            archive.write_bytes(data)
            with patch.multiple(disc, REQUIRED={'video', 'default.xbe'}, XBE=hashlib.sha256(b'test').hexdigest()):
                with self.assertRaisesRegex(ValueError, 'whole Xbox disc'):
                    disc.import_disc(archive, dest)
                self.assertFalse(dest.exists())
                with patch.object(disc, 'ISO_SIZE', len(data)):
                    disc.import_disc(archive, dest)
            self.assertEqual((dest/'VIDEO/test').read_bytes(), b'hello')
            self.assertEqual(archive.read_bytes(), data)
            self.assertEqual(json.loads(dest.with_suffix('.json').read_text())['iso_sha256'], hashlib.sha256(data).hexdigest())

    def test_second_form(self):
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            data = make_disc()
            archive, dest = folder / 'test.zip', folder / 'retail'
            with zipfile.ZipFile(archive, 'w') as z:
                z.writestr('test.iso', data)
            digest = hashlib.sha256(b'test').hexdigest()
            with patch.multiple(disc, ISO_SIZE=len(data), REQUIRED={'video', 'default.xbe'},
                                XBE_2=digest):
                with self.assertRaisesRegex(ValueError, 'SHA-256'):
                    disc.import_disc(archive, dest)
                self.assertFalse(dest.exists())
                with patch.object(disc, 'ISO_2', hashlib.sha256(data).hexdigest()):
                    disc.import_disc(archive, dest)
                report = json.loads(dest.with_suffix('.json').read_text())
                self.assertEqual(report['xbe_sha256'], digest)

    def test_bad_directory(self):
        for bad in (b'..', b'/abs', b'loop', b'a/b'):
            with self.subTest(bad=bad), tempfile.TemporaryFile() as f:
                f.write(make_disc(bad))
                f.flush()
                with self.assertRaises(ValueError):
                    disc.index_disc(f)

    def test_messages(self):
        with tempfile.TemporaryDirectory() as work:
            for name, data, said in (('a.iso', b'short', 'whole Xbox disc'), ('a.zip', b'no zip', 'Neither'), ('b.iso', None, 'No such file')):
                path = Path(work) / name
                if data is not None:
                    path.write_bytes(data)
                with patch('sys.argv', ['import_disc.py', str(path)]), patch.object(disc, 'import_disc', self.fresh(work)):
                    with self.assertRaisesRegex(SystemExit, said):
                        disc.main()

    @staticmethod
    def fresh(work, real=disc.import_disc):
        return lambda image, dest: real(image, Path(work) / 'retail')


if __name__ == '__main__':
    unittest.main()
