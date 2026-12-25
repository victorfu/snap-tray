"""Exercise the local CDP transfer without launching Chrome or touching a profile."""
import base64
import importlib.util
import io
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('bridge', ROOT / 'tools/scroll-probe/chrome-host.py')
host = importlib.util.module_from_spec(spec)
spec.loader.exec_module(host)
PNG = (ROOT / 'resources/icons/sizeallcursor.png').read_bytes()


class TransferTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.directory = Path(temp.name)
        self.payload = base64.b64encode(PNG).decode()
        self.metrics = dict(width=8, height=8, view=4, originalView=4, dpr=2,
                            fixed=0, sticky=0, panes=0, preloaded=0, tiles=1, captureMs=10, chars=len(self.payload))
        self.offset = 0

    def exchange(self, channel, request, **options):
        if request == 'measure':
            return self.metrics
        if request == 'chunk':
            data = self.payload[self.offset:self.offset + host.CHUNK]
            self.offset += len(data)
            return dict(offset=self.offset - len(data), chunk=data)
        self.assertEqual(request, 'commit')
        self.assertFalse((self.directory / 'candidate.png').exists())
        return dict(ready=True)

    def test_chunked_retina(self):
        with patch.object(host, 'CHUNK', 128), patch.object(host, 'ask', self.exchange):
            host.transfer(None, self.directory, {})
        self.assertEqual((self.directory / 'candidate.png').read_bytes(), PNG)

    def test_viewport_count_bound_to_geometry(self):
        self.metrics.update(view=6, originalView=6)
        report = {'engine': 'viewport'}
        with patch.object(host, 'ask', self.exchange):
            with self.assertRaisesRegex(ValueError, 'invalid_tiles'):
                host.transfer(None, self.directory, report)
            self.metrics['tiles'] = 2
            host.transfer(None, self.directory, report)
        self.assertEqual((self.directory / 'candidate.png').read_bytes(), PNG)

    def test_preload_requires_matching_listener(self):
        self.metrics['preloaded'] = 1
        with patch.object(host, 'ask', self.exchange):
            with self.assertRaisesRegex(ValueError, 'invalid_preload'):
                host.transfer(None, self.directory, {})
            host.transfer(None, self.directory, {}, preload=True)
        self.assertEqual((self.directory / 'candidate.png').read_bytes(), PNG)

    def test_reject_corrupt_or_stale(self):
        for fault in ['scale', 'crc', 'offset', 'cancel', 'budget', 'stale']:
            self.offset = 0

            def reply(channel, request, **options):
                value = self.exchange(channel, request).copy()
                if request == 'measure' and fault == 'scale':
                    value['dpr'] = 1
                if request == 'measure' and fault == 'budget':
                    value['width'] = host.LIMIT
                if request == 'chunk' and fault == 'offset':
                    value['offset'] += 4
                if request == 'chunk' and fault == 'crc':
                    value['chunk'] = self.payload[:-4] + 'AAAA'
                if request == 'commit' and fault == 'cancel':
                    raise EOFError
                if request == 'commit' and fault == 'stale':
                    value['ready'] = False
                return value

            with self.subTest(fault=fault), patch.object(host, 'ask', reply):
                with self.assertRaises((ValueError, EOFError)):
                    host.transfer(None, self.directory, {})
                self.assertEqual(list(self.directory.iterdir()), [])

    def test_geometry_mode_keeps_its_small_limit(self):
        msg = io.BytesIO()
        host.send(msg, {'chunk': 'a' * 2048})
        msg.seek(0)
        with self.assertRaises(ValueError):
            host.receive(msg)


if __name__ == '__main__':
    unittest.main()
