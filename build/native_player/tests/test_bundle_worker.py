import hashlib
import io
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

build = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(build / 'native_player'), str(build / 'linux_player')]
import desktop_bundles as desktop
import bundle_worker as linux


class WorkerTest(unittest.TestCase):
    def test_windows_retries_a_failed_bundle_on_the_next_request(self):
        raw = b'original bundle'
        key = hashlib.sha256(raw).hexdigest() + '-00000000'
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            dest = folder / (key + '.winbundle')
            failure = folder / (key + '.error')

            def batches(inbox, stop):
                request = inbox / (key + '.request')
                request.write_bytes(raw)
                yield [request]
                self.assertFalse(request.exists() or dest.exists())
                self.assertIn('MemoryError', failure.read_text())
                request.write_bytes(raw)
                yield [request]
                self.assertFalse(request.exists() or failure.exists())
                self.assertEqual(dest.read_bytes(), b'desktop bundle')

            with patch.object(desktop, 'request_batches', batches), \
                    patch.object(desktop, 'convert_bundle', side_effect=[MemoryError(), b'desktop bundle']), \
                    patch('sys.stderr', new_callable=io.StringIO) as log:
                desktop.serve(folder, None)
                self.assertIn(key, log.getvalue())
                self.assertIn('MemoryError', log.getvalue())

    def test_windows_collects_after_publication_and_on_failure(self):
        raw = bytes(2 << 20)
        digest = hashlib.sha256(raw).hexdigest()
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            dest = folder / (digest + '-00000000.winbundle')
            request = folder / 'pending' / dest.with_suffix('.request').name
            bad = request.with_name(digest + '-00000001.request')

            def batches(inbox, stop):
                request.write_bytes(raw)
                yield [request]
                self.assertEqual(dest.read_bytes(), raw)
                self.assertFalse(request.exists())
                request.write_bytes(raw)
                bad.write_bytes(raw + raw)
                yield [request, bad]

            with patch.object(desktop, 'request_batches', batches), \
                    patch.object(desktop, 'convert_bundle', return_value=raw) as convert, \
                    patch.object(desktop, 'gc') as gc, patch('sys.stderr', new_callable=io.StringIO) as log:
                desktop.serve(folder, None)
                convert.assert_called_once()
                self.assertEqual(gc.collect.call_count, 2)
                self.assertFalse(request.exists() or bad.exists())
                self.assertIn('digest differs', (folder / bad.with_suffix('.error').name).read_text())
                self.assertIn(bad.stem, log.getvalue())

    def test_linux_accumulates_small_conversions_and_skips_cache_hits(self):
        raw = bytes(1 << 20)

        def request(crc):
            return struct.pack('<QI', len(raw), crc) + raw

        source = io.BytesIO(request(1) + request(1) + request(2))
        replies = io.BytesIO()
        with TemporaryDirectory() as tmp, patch.object(desktop, 'gc') as gc, \
                patch.object(linux, 'convert_bundle', return_value=raw) as convert:
            linux.serve(source, replies, Path(tmp))
            self.assertEqual(convert.call_count, 2)
            gc.collect.assert_called_once_with()
            replies.seek(0)
            for crc in (1, 1, 2):
                status, length = struct.unpack('<II', replies.read(8))
                self.assertEqual(status, 0)
                path = Path(replies.read(length).decode())
                self.assertTrue(path.name.endswith(f'-{crc:08x}.linuxbundle'))
                self.assertEqual(path.read_bytes(), raw)
