"""Synthetic ticks exercise the offline comparator without ETW or administrator rights."""
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from compare_presentmon import compare, match


class Comparison(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.session, self.log, self.ref = (Path(temp.name) / name for name in
                                            ("game.json", "clock.txt", "reference.csv"))
        self.base = 2**54 + 17  # absolute QPC must not be rounded via binary64
        self.log.write_text(f"capture_qpc={self.base} frequency=10000000\n", encoding="utf-16")
        self.rows = [f"local.exe,45678,0x1234,{i/1000},10,{int(i==30)},{self.base+i*10000}"
                     for i in range(10, 71, 10)]
        self.header = "Application,ProcessID,SwapChainAddress,TimeInSeconds,msBetweenPresents,Dropped,QPCTime"
        self.lab = dict(FrameLab=1, meta=[0, 0, 0, 0, 0], episodes=[[2, 2, 2, 3, 7]],
                        frames=[[i, 10, -1, -1, -1, f, 1, 0, 0] for i, f in
                                zip(range(10, 71, 10), [0, 2, 4, 0, 0, 1, 0])])

    def run_check(self, tolerance=.5):
        self.session.write_text(json.dumps(self.lab), encoding="utf-8")
        self.ref.write_text("\n".join([self.header] + self.rows), encoding="utf-8-sig")
        return compare(self.session, self.log, self.ref, .01, .05, tolerance)

    def test_same_mask_and_chain(self):
        self.rows += [f"local.exe,45678,0x5678,0,1,0,{self.base+i*10000+1}" for i in range(5, 71, 2)]
        r = self.run_check()
        self.assertEqual((r["reference_chains"], r["exact_ticks"], r["duration_pairs"]), (2, 6, 6))
        self.assertEqual((r["gaps"], r["hidden"], r["lab_dropped"]), (1, 1, 1))
        self.assertEqual((r["foreground_lab"]["n"], r["foreground_pm"]["fps"]), (3, 100))
        self.assertEqual((r["paired_peaks"], r["drop_disagreements"]), (1, 0))
        for private in ("local.exe", "45678", "0x1234", str(self.base)):
            self.assertNotIn(private, json.dumps(r))

    def test_one_tick_is_not_equal(self):
        self.header = self.header.replace("QPCTime", "TimeInQPC")
        self.rows[3] = self.rows[3].rsplit(",", 1)[0] + f",{self.base+400001}"
        self.rows[2] = self.rows[2].replace(",10,1,", ",10.125,0,")
        r = self.run_check()
        self.assertEqual((r["exact_ticks"], r["paired_ticks"], r["max_offset_us"]), (5, 6, .1))
        r = self.run_check(0)
        self.assertEqual((r["lab_only"], r["pm_only"], r["drop_disagreements"]), (1, 1, 1))
        self.assertAlmostEqual(r["max_abs_ms"], .125)

    def test_mutual_neighbours_and_boundaries(self):
        self.assertEqual(match([100, 200], [150], 50), {})
        self.assertEqual(match([100], [95, 105], 5), {})
        self.assertEqual(match([100, 200, 300], [99, 105, 304], 4), {100: 99, 300: 304})
        self.assertEqual(match([100, 200, 300], [99, 105, 304], 3), {100: 99})
        self.rows = [self.rows[0], self.rows[0]] + self.rows
        with self.assertRaises(ValueError):
            self.run_check()
        self.rows[:2] = [f"local.exe,45678,0x1234,0,0,0,{self.base}"] * 2
        self.assertEqual(self.run_check()["paired_ticks"], 6)

    def test_reject_invalid_clock_or_rows(self):
        good = self.rows.copy()
        for bad in (good[:-2], good + good[-2:-1], [good[0]+".5"] + good[1:],
                    [good[0].replace("45678", "555")] + good[1:],
                    [s.replace("0x1234", "0xAAA") for s in good] + good):
            self.rows = bad
            with self.assertRaises(ValueError):
                self.run_check()
        self.rows = good
        self.lab["frames"] = self.lab["frames"][:-2]
        with self.assertRaises(ValueError):
            self.run_check()


if __name__ == "__main__":
    unittest.main()
