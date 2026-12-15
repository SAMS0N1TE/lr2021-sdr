"""Offline CRC byte-order regression using the author's supplied test recordings."""
from pathlib import Path
import unittest
import numpy as np
from lora_decode import decode, load_iq8, DecodeError

ROOT = Path(__file__).resolve().parents[1] / "captures"
FS = 250000 / 3


def checked(x, strict=True):
    try:
        r = decode(x, FS, strict_crc_order=strict)
    except DecodeError:
        return None
    return r.get("payload") if r.get("header_ok") and r.get("crc_ok") else None


class CrcOrder(unittest.TestCase):
    def test_clean(self):
        files = sorted(ROOT.rglob("*.bin"))
        self.assertEqual(len(files), 12)
        for f in files:
            with self.subTest(file=f.name):
                x = load_iq8(f)
                original = checked(x, False)
                self.assertIsNotNone(original)
                self.assertTrue(checked(x) == original)

    def test_displaced_fill(self):
        x = load_iq8(ROOT / "live" / "cap_0002.bin")
        original = checked(x)
        self.assertIsNotNone(original)
        damaged = np.concatenate((x[:25631], x[25634:]))[:65000]

        def fill(j):
            return np.concatenate((damaged[:j], np.zeros(3, complex), damaged[j:]))

        self.assertTrue(checked(fill(25600)) == original)
        self.assertTrue(checked(fill(25631)) == original)
        legacy = checked(fill(25471), False)
        self.assertIsNotNone(legacy)
        self.assertEqual(sum(a != b for a, b in zip(legacy, original)), 38)
        strict = checked(fill(25471))
        self.assertTrue(strict is None or strict == original)


if __name__ == "__main__":
    unittest.main()
