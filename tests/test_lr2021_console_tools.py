# SPDX-License-Identifier: MIT
"""Exercise console responses and saved waterfall data without a serial port."""
import pathlib
import sys
import tempfile
import unittest
import zlib
from unittest.mock import Mock, patch

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / 'tools'))
import lr2021_tx_upload as upload
import lr2021_waterfall as viewer


class Upload(unittest.TestCase):
    def run_upload(self, command, replies, error=None):
        payload = bytes(128)
        crc = zlib.crc32(payload)
        clock = Mock()
        clock.monotonic.side_effect = (i / 100 for i in range(5000))
        pending = bytearray()
        seen = []
        accepted = bytearray()

        def read(count):
            data = pending[:count]
            del pending[:count]
            return bytes(data)

        def write(data):
            text = data.decode('ascii').strip()
            if text.startswith('lora ' + command):
                seen.append(text)
                if len(seen) <= len(replies):
                    pending.extend(replies[len(seen) - 1])
                    return
            op = text.split()
            if op[2] == 'begin':
                ack = 'next=0 size=128'
            elif op[2] == 'chunk':
                self.assertEqual(int(op[3]), len(accepted))
                accepted.extend(bytes.fromhex(op[4]))
                ack = f'next={len(accepted)}'
            elif op[2] == 'commit':
                self.assertEqual(accepted, payload)
                ack = f'ready bytes=128 crc32={crc:08X}'
            else:
                self.fail('Unexpected console command')
            pending.extend(f'lrtx-upload: {ack}\r\n'.encode())

        # Read short pieces to split the busy response across several reads.
        port = Mock(in_waiting=7, read=read, write=write)
        serial = Mock()
        serial.serial_for_url.return_value = port
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp) / 'test.iq8'
            path.write_bytes(payload)
            args = ['upload', str(path), '--port', 'mock']
            if command == 'lrtx-send':
                args.extend(['--send', '19200'])
            with patch.dict(sys.modules, {'serial': serial, 'serial.tools': serial.tools}), \
                    patch.object(sys, 'argv', args), patch.object(upload, 'time', clock), \
                    patch('builtins.print'):
                if error:
                    with self.assertRaises(error):
                        upload.main()
                else:
                    upload.main()
        port.close.assert_called_once()
        self.assertEqual(len(set(seen)), 1)
        return len(seen)

    def test_retries_only_rejected_operations(self):
        for op in ('begin', 'chunk 64', 'commit'):
            with self.subTest(op=op):
                self.assertEqual(self.run_upload('lrtx-upload ' + op,
                                 [b'echo\r\nlrtx-upload: busy\r\n'] * 4), 5)

    def test_busy_limit(self):
        self.assertEqual(self.run_upload('lrtx-upload begin',
                         [b'lrtx-upload: busy\r\n'] * 6, RuntimeError), 5)

    def test_no_retry_after_ambiguous_reply_or_error(self):
        for reply, error in [(b'', TimeoutError), (b'lrtx-upload: busy', TimeoutError),
                             (b'lrtx-upload: error size\r\n', RuntimeError)]:
            with self.subTest(reply=reply):
                self.assertEqual(self.run_upload('lrtx-upload begin', [reply], error), 1)

    def test_send_is_never_retried(self):
        self.assertEqual(self.run_upload('lrtx-send', [b'lrtx-upload: busy\r\n'], TimeoutError), 1)


class Waterfall(unittest.TestCase):
    def test_weak_fixture_is_opt_in(self):
        try:
            import lr2021_decode_temperature_capture as converter
        except ImportError:
            self.skipTest('NumPy is required for the capture converter')
        with tempfile.TemporaryDirectory() as tmp:
            source = pathlib.Path(tmp) / 'test.iq8'
            source.write_bytes(bytes(16))
            for options, extra in [({}, []), ({'weak_fixture': True},
                                  ['-Y', 'minsnr=6', '-Y', 'minlevel=-40'])]:
                with patch.object(converter.subprocess, 'run', return_value=Mock(stdout='', stderr='')) as run:
                    report = converter.decode(source, source, **options)
                self.assertEqual(run.call_args.args[0][9:], extra)
                self.assertEqual(report['decoder_arguments'][8:], extra)

    def test_segment_normalization(self):
        try:
            import numpy as np
        except ImportError:
            self.skipTest('NumPy is required for waterfall data')
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp) / 'row.npz'
            for nseg in range(1, 11):
                # Full-scale bin-centred tone, quantized in half-dB steps.
                code = round(2 * (106.36447 + 10 * np.log10(nseg)))
                row = bytes([code]) + bytes(255)
                output = ([row], [1.0], [1.0], 250000, 0, 0, 'done')
                argv = ['viewer', 'mock', 'waterfall', '--nseg', str(nseg), '--save', str(path)]
                with patch.object(viewer, 'open_port'), patch.object(sys, 'argv', argv), \
                        patch.object(viewer, 'waterfall', return_value=output), patch('builtins.print'):
                    viewer.main()
                with np.load(path) as saved:
                    self.assertEqual(saved['nseg'], nseg)
                    self.assertEqual(saved['rows'][0, 128], code / 2)
                    self.assertAlmostEqual(saved['rows_dbfs'][0, 128], 0, delta=.25)
                    self.assertEqual(saved['freq'][128], 0)


if __name__ == '__main__':
    unittest.main()
