"""Run from this directory with python -m unittest."""
import unittest

from compare import activity, air, load, rate


class TestComparison(unittest.TestCase):
    def test_airtime(self):
        self.assertAlmostEqual(air(128)[0], 1125 / 2.6)
        self.assertEqual(air(128)[3], 642)
        self.assertEqual(air(32)[3], 160.5)
        self.assertEqual(air(33)[3], 197)
        self.assertLess(air(8)[2], air(8)[0])
        self.assertGreater(air(32)[1], air(32)[3])

    def test_sweep_rates(self):
        self.assertAlmostEqual(rate(load("focused.csv"), "counter"), 9.27, places=2)
        self.assertAlmostEqual(rate(load("actions.csv"), "counter"), 9.27, places=2)
        self.assertEqual(len(load("band.csv")), 84)

    def test_action_windows(self):
        self.assertEqual(activity(load("actions.csv")), {
            "off_before": (0, 89), "still": (1, 68),
            "move1": (11, 92), "click1": (10, 84),
            "move2": (14, 88), "click2": (13, 86), "off_after": (0, 67),
        })


if __name__ == "__main__":
    unittest.main()
