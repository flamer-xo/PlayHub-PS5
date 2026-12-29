import io
import sys
import unittest
import urllib.error
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import importlib.util

spec = importlib.util.spec_from_file_location(
    'bootstrap_framework',
    Path(__file__).resolve().parents[1] / 'scripts/bootstrap-framework.py',
)
bootstrap_framework = importlib.util.module_from_spec(spec)
spec.loader.exec_module(bootstrap_framework)


class _Resp:
    def __init__(self, body: bytes):
        self._body = body

    def read(self) -> bytes:
        return self._body

    def __enter__(self):
        return self

    def __exit__(self, *args):
        return False


class BootstrapRetryTest(unittest.TestCase):
    def test_retries_transient_503_then_succeeds(self):
        calls = []

        def fake_open(url, timeout=30):
            calls.append(url)
            if len(calls) < 3:
                raise urllib.error.HTTPError(url, 503, 'Service Unavailable', {}, io.BytesIO())
            return _Resp(b'ok-bytes')

        with mock.patch('urllib.request.urlopen', side_effect=fake_open), mock.patch('time.sleep') as sleep_mock:
            out = bootstrap_framework.fetch_with_retry('https://raw.githubusercontent.com/example/file', attempts=5, base_delay=0.1)
        self.assertEqual(out, b'ok-bytes')
        self.assertEqual(len(calls), 3)
        self.assertEqual([c.args[0] for c in sleep_mock.call_args_list], [0.1, 0.2])

    def test_fails_fast_on_404(self):
        calls = []

        def fake_open(url, timeout=30):
            calls.append(url)
            raise urllib.error.HTTPError(url, 404, 'Not Found', {}, io.BytesIO())

        with mock.patch('urllib.request.urlopen', side_effect=fake_open), mock.patch('time.sleep') as sleep_mock:
            with self.assertRaises(urllib.error.HTTPError) as ctx:
                bootstrap_framework.fetch_with_retry('https://raw.githubusercontent.com/example/missing', attempts=5)
        self.assertEqual(ctx.exception.code, 404)
        self.assertEqual(len(calls), 1)
        sleep_mock.assert_not_called()

    def test_raises_after_five_failed_attempts(self):
        calls = []

        def fake_open(url, timeout=30):
            calls.append(url)
            raise urllib.error.HTTPError(url, 503, 'Service Unavailable', {}, io.BytesIO())

        with mock.patch('urllib.request.urlopen', side_effect=fake_open), mock.patch('time.sleep') as sleep_mock:
            with self.assertRaises(urllib.error.HTTPError):
                bootstrap_framework.fetch_with_retry('https://raw.githubusercontent.com/example/down', attempts=5, base_delay=0.5)
        self.assertEqual(len(calls), 5)
        self.assertEqual(sleep_mock.call_count, 4)


if __name__ == '__main__':
    unittest.main()
