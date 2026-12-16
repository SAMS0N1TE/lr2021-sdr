# SPDX-License-Identifier: MIT
import pathlib
import random
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / 'tools'))
import lr2021_flrc_fsk as F  # noqa: E402

SYNC = bytes.fromhex('D391A6C5')


def label(tag, j):
    return bytes([76, 83, tag, j]) + bytes((k * 37 + tag * 17 + j * 7) & 255 for k in range(4, 12))


# Bytes an SX1262 read after the wire sync while an LR2021 sent 12-byte FLRC frames.
CAPTURED = [
    ('1/2', 121, 'f9e76f30d148e5bf2c2047f33ab5e8be7d648927db8ce5611291'),
    ('3/4', 123, 'f77a2311f8e3197503fcabfaa77f106db7d8'),
    ('2/3', 125, 'ef870f5d95880c65361982e96383b8384e160275'),
]

# Payloads an SX1262 sent that an LR2021 decoded in FLRC.
SENT = [
    ('1/2', '4c53210000991ecaa2d1d242',
     '6f0c20f2f9e76f30ff1437bd5555e79fc7e8be5adf4f60a161e01ad0def555'),
    ('3/4', '4c53210100299d0278ce58fb', '6f0c20f2f77a22e43ff4a5fa2dab38b8bd68242cf855'),
    ('2/3', '4c53210200d913799ddcab2e',
     '6f0c20f2ef870f605b2cc1ddaf41cdd7d1277c1919637bd555'),
]


class FlrcFsk(unittest.TestCase):
    def test_sync(self):
        self.assertEqual(F.rx_sync(SYNC).hex().upper(), '6F0C20F2')

    def test_wire_round_trip(self):
        data = bytes(range(256))
        self.assertEqual(F.from_wire(F.to_wire(data)), data)

    def test_captured_frames(self):
        for cr, tag, frame in CAPTURED:
            out, errors = F.decode(bytes.fromhex(frame), SYNC, 12, cr)
            self.assertEqual(out, label(tag, 1), cr)
            self.assertEqual(errors, 0)

    def test_sent_frames(self):
        for cr, msg, wire in SENT:
            sync, body = F.encode(bytes.fromhex(msg), SYNC, cr)
            self.assertEqual(sync.hex().upper(), 'AAA43EE2')
            self.assertEqual(body.hex(), wire, cr)

    def test_corrects_wire_errors(self):
        rnd = random.Random(7)
        for cr in ('1/2', '3/4', '2/3'):
            msg = bytes(rnd.randrange(256) for _ in range(24))
            body = bytearray(F.encode(msg, SYNC, cr)[1][4:])
            for k in rnd.sample(range(16, 8 * len(body) - 16), 2):
                body[k // 8] ^= 128 >> (k % 8)
            out, errors = F.decode(bytes(body), SYNC, len(msg), cr)
            self.assertEqual(out, msg, cr)
            self.assertEqual(errors, 2, cr)


if __name__ == '__main__':
    unittest.main()
