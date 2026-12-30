"""Synthetic paired PresentMon runs. No game, GPU or capture privileges required."""
import csv
import io
import json
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from compare_game_runs import InputError, compare, main


class GameRuns(unittest.TestCase):
    hz = 10_000_000
    base = 2**54 + 17  # Lossy if absolute ticks are parsed through a float.
    columns = ("Application", "ProcessID", "SwapChainAddress", "msBetweenPresents", "Dropped", "QPCTime")

    def setUp(self):
        temp = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(temp.cleanup)
        self.manifest = Path(temp.name) / "windows.csv"
        self.ref = Path(temp.name) / "private.csv"
        self.windows, self.rows = [], []
        # The second pair runs in reverse order. The chain changes after reloading.
        for i, (on, ms) in enumerate(((0, 500), (1, 600), (1, 750), (0, 500), (0, 500), (1, 500))):
            start = self.base + 70 * i * self.hz
            self.windows.append((i+1, i//2+1, on, start, start+60*self.hz))
            for t in range(ms, 60001, ms):
                self.rows.append(("local.exe", 45678, "0xAA" if i < 2 else "0xBB",
                                  ms, int(t == ms), start+t*self.hz//1000))

    @staticmethod
    def save(path, header, rows):
        with path.open("w", encoding="utf-8-sig", newline="") as dst:
            writer = csv.writer(dst)
            writer.writerow(header)
            writer.writerows(rows)

    def run_check(self, windows=None, rows=None):
        self.save(self.manifest, ("run", "pair", "recording", "start_qpc", "end_qpc"),
                  self.windows if windows is None else windows)
        self.save(self.ref, self.columns, self.rows if rows is None else rows)
        return compare(self.manifest, self.ref, self.hz)

    def test_paired_deltas_and_private_output(self):
        result = self.run_check(windows=self.windows[::-1])
        self.assertEqual(result["distinct_primary_chains"], 2)
        first, second, third = result["pairs"]
        self.assertNotIn("max_end_s", first["off"])
        self.assertEqual((first["off"]["n"], first["off"]["seconds"]), (120, 60))
        self.assertEqual((second["off"]["run"], second["on"]["run"]), (4, 3))
        self.assertAlmostEqual(first["delta_pct"]["fps"], -100/6)
        self.assertAlmostEqual(second["delta_pct"]["low1_fps"], -100/3)
        self.assertEqual(third["delta_pct"]["p99_ms"], 0)
        summary = result["summary"]
        self.assertAlmostEqual(summary["delta_pct"]["p99_ms"]["mean"], 70/3)
        self.assertAlmostEqual(summary["delta_pct"]["fps"]["min"], -100/3)
        self.assertEqual(summary["off"]["low1_fps"]["median"], 2)
        out = io.StringIO()
        with redirect_stdout(out):
            main([str(self.manifest), str(self.ref), "--hz", str(self.hz)])
        self.assertEqual(json.loads(out.getvalue()), result)
        for private in ("local.exe", "45678", "0xAA", str(self.base), self.ref.name):
            self.assertNotIn(private, out.getvalue())

    def test_slowest_one_percent_rounds_up(self):
        # Two intervals become 400 and 600 ms, retaining total time and count.
        for i, ms in enumerate((400, 600)):
            row = self.rows[i]
            self.rows[i] = (*row[:3], ms, row[4], row[5] if i else row[5]-self.hz//10)
        self.columns = (*self.columns[:-1], "TimeInQPC")
        off = self.run_check()["pairs"][0]["off"]
        self.assertAlmostEqual(off["low1_fps"], 1000/550)
        self.assertEqual((off["fps"], off["p99_ms"], off["max_ms"]), (2, 500, 600))

    def test_three_modes(self):
        windows, data = [], []
        for i, mode in enumerate((0, 1, 2, 1, 2, 0, 2, 0, 1)):
            a = self.base + i * 70 * self.hz
            windows.append((i+1, i//3+1, mode, a, a+60*self.hz))
            ms = (500, 600, 750)[mode]
            for t in range(ms, 60001, ms):
                data.append(("local.exe", 45678, "0xAA", ms, 0, a+t*self.hz//1000))
        self.save(self.ref, self.columns, data)
        self.save(self.manifest, ("run", "pair", "recording", "start_qpc", "end_qpc"), windows[::-1])
        with self.assertRaises(InputError):
            compare(self.manifest, self.ref)
        out = io.StringIO()
        with redirect_stdout(out):
            main([str(self.manifest), str(self.ref), "--three-modes"])
        result = json.loads(out.getvalue())
        self.assertNotIn("pairs", result)
        self.assertEqual([b["off"]["run"] for b in result["blocks"]], [1, 6, 8])
        self.assertEqual([b["cli"]["run"] for b in result["blocks"]], [2, 4, 9])
        self.assertEqual([b["tray"]["run"] for b in result["blocks"]], [3, 5, 7])
        # Equal durations retain the earliest timestamps.
        self.assertEqual(result["blocks"][0]["off"]["max_end_s"], .5)
        self.assertEqual(result["blocks"][0]["off"]["low1_counts_10s"], [2, 0, 0, 0, 0, 0])
        stats = result["summary"]
        self.assertAlmostEqual(stats["cli_vs_off_pct"]["fps"]["mean"], -100/6)
        self.assertAlmostEqual(stats["tray_vs_off_pct"]["fps"]["mean"], -100/3)
        self.assertAlmostEqual(stats["tray_vs_cli_pct"]["low1_fps"]["mean"], -20)
        self.assertAlmostEqual(stats["tray_vs_cli_pct"]["p99_ms"]["mean"], 25)
        for bad in (windows[:-1], windows[:-1]+[(9, 3, 0, *windows[-1][3:])],
                    windows[:-1]+[(9, 3, 3, *windows[-1][3:])]):
            self.save(self.manifest, ("run", "pair", "recording", "start_qpc", "end_qpc"), bad)
            with self.assertRaises(InputError):
                compare(self.manifest, self.ref, three_modes=True)

    def test_slowest_intervals_at_bin_edges(self):
        windows, data = [], []
        for i in range(9):
            a = self.base + i * 70 * self.hz
            windows.append((i+1, i//3+1, i%3, a, a+60*self.hz))
            # Move the endpoints preceding 10 s and 60 s back by 50 and 75 ms.
            prev = 0
            for t in range(500, 60001, 500):
                end = {9500: 9450, 59500: 59425}.get(t, t)
                data.append(("local.exe", 45678, "0xAA", end-prev, 0, a+end*self.hz//1000))
                prev = end
        self.save(self.ref, self.columns, data)
        self.save(self.manifest, ("run", "pair", "recording", "start_qpc", "end_qpc"), windows)
        result = compare(self.manifest, self.ref, self.hz, three_modes=True)
        for b in result["blocks"]:
            for mode in ("off", "cli", "tray"):
                self.assertEqual(b[mode]["max_ms"], 575)
                self.assertEqual(b[mode]["max_end_s"], 60)
                self.assertEqual(b[mode]["low1_counts_10s"], [1, 0, 0, 0, 0, 1])

    def test_strict_manifest(self):
        a, b, *rest = self.windows
        for bad in (self.windows[:-1], self.windows+[b], [a, (1, *b[1:]), *rest],
                    [a, (2, 1, 0, *b[3:]), *rest], [a, (2, 1, 2, *b[3:]), *rest],
                    [a, (*b[:3], a[4]-1, a[4]-1+60*self.hz), *rest],
                    [a, (*b[:4], b[4]+1), *rest], [a, (*b[:3], str(b[3])+".5", b[4]), *rest]):
            with self.assertRaises(InputError):
                self.run_check(windows=bad)
        self.run_check()
        for hz in (0, self.hz+1):
            with self.assertRaises(InputError):
                compare(self.manifest, self.ref, hz)

    def test_gaps_and_corruption(self):
        rows = self.rows
        for bad in (rows[1:], rows[:-1], rows[:15]+rows[16:], rows[:16]+rows[15:],
                    rows[:15]+[rows[16], rows[15]]+rows[17:]):
            with self.assertRaises(InputError):
                self.run_check(rows=bad)
        for col, val in ((3, "NA"), (3, "NaN"), (3, "inf"), (3, 0), (3, -5), (3, 5001),
                         (3, 501), (5, rows[9][5]+1), (5, str(rows[9][5])+".1")):
            bad = rows.copy()
            bad[9] = (*rows[9][:col], val, *rows[9][col+1:])
            with self.assertRaises(InputError):
                self.run_check(rows=bad)

    def test_primary_chain_never_splices(self):
        other = [(*r[:2], "0xCC", *r[3:]) for r in self.rows[:120]]
        result = self.run_check(rows=self.rows+other[:10])
        off = result["pairs"][0]["off"]
        self.assertEqual((off["chains"], off["n"]), (2, 120))
        with self.assertRaises(InputError):  # tied primary
            self.run_check(rows=self.rows+other)
        with self.assertRaises(InputError):  # same tick on a different chain
            self.run_check(rows=self.rows[:5]+other[5:6]+self.rows[6:])

    def test_partial_boundaries_and_reload(self):
        # Exclude both 250 ms partial intervals. The right-edge witness arrives
        # out of order, after unrelated records from between runs.
        rows = [(*r[:5], r[5]+self.hz//4) for r in self.rows[:120]]
        first = (*rows[0][:5], self.base+self.hz//4)
        outside = [(*first[:3], "NA", 0, self.base+s*self.hz) for s in (63, 62, 62)]
        data = [first]+rows[:-1]+outside+self.rows[120:]
        off = self.run_check(rows=data+rows[-1:])["pairs"][0]["off"]
        self.assertEqual((off["n"], off["seconds"]), (119, 59.5))
        with self.assertRaises(InputError):
            self.run_check(rows=data)
        with self.assertRaises(InputError):
            self.run_check(rows=data[1:]+rows[-1:])
        foreign = (first[0], 999, *outside[0][2:])
        with self.assertRaises(InputError):
            self.run_check(rows=self.rows+[foreign])


if __name__ == "__main__":
    unittest.main()
