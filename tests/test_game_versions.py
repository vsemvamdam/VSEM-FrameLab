"""Offline comparison of two paired FrameLab game sessions."""
import io
import json
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from compare_game_runs import stats
from compare_game_versions import InputError, compare, main


def run(index, ms, spikes=False):
    n = 60000 // ms
    times = [ms] * n
    if spikes:
        # Equal numbers of fast and slow intervals keep mean FPS unchanged.
        tail = n // 50
        times[:tail] = [ms / 2] * tail
        times[-tail:] = [ms * 1.5] * tail
    return dict(run=index, chains=1, **stats(times))


def report():
    pairs = []
    for number, off, on in ((1, 10, 12), (2, 20, 20), (3, 5, 10)):
        a, b = (4, 3) if number == 2 else (2 * number - 1, 2 * number)
        pairs.append(dict(pair=number, off=run(a, off), on=run(b, on), delta_pct={"fps": 9999}))
    return dict(window_s=60, distinct_primary_chains=1, pairs=pairs[::-1],
                summary={"off": {"fps": {"mean": 9999}}}, extra="private.exe")


class GameVersions(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(temp.cleanup)
        self.old = Path(temp.name) / "private-before.json"
        self.new = Path(temp.name) / "private-after.json"
        self.old.write_text(json.dumps(report()), encoding="utf-16")
        current = report()
        for p in current["pairs"]:
            p["off"] = run(p["off"]["run"], 8)
            p["on"] = run(p["on"]["run"], 10, spikes=True)
        self.new.write_text(json.dumps(current), encoding="utf-8-sig")

    def test_recompute_pair_effects_and_change_in_means(self):
        result = compare(self.old, self.new)
        self.assertEqual(result["baseline"]["pairs"], [1, 2, 3])
        self.assertEqual(result["current"]["pairs"], [1, 2, 3])
        before = result["baseline"]["delta_pct"]
        self.assertAlmostEqual(before["fps"], (-100/6 + 0 - 50)/3)
        self.assertAlmostEqual(before["p99_ms"], 40)
        change = result["change"]
        self.assertAlmostEqual(change["off_pct"]["fps"], 100 * (125 / (350/3) - 1))
        self.assertAlmostEqual(change["on_pct"]["fps"], 100 * (100 / ((1000/12+50+100)/3) - 1))
        self.assertAlmostEqual(change["paired_delta_pp"]["fps"], -20 - before["fps"])
        self.assertAlmostEqual(change["paired_delta_pp"]["low1_fps"],
                               100 * ((1000/15)/125 - 1) - before["low1_fps"])
        self.assertAlmostEqual(change["paired_delta_pp"]["p99_ms"], 87.5 - 40)

    def test_select_baseline_by_id_and_cli_privacy(self):
        output = io.StringIO()
        with redirect_stdout(output):
            main([str(self.old), str(self.new), "--baseline-pair", "1"])
        data = json.loads(output.getvalue())
        self.assertEqual(data["baseline"]["pairs"], [1])
        self.assertEqual(data["current"]["pairs"], [1, 2, 3])
        self.assertAlmostEqual(data["change"]["off_pct"]["fps"], 25)
        self.assertAlmostEqual(data["change"]["on_pct"]["fps"], 20)
        self.assertAlmostEqual(data["change"]["paired_delta_pp"]["fps"], -20 + 100/6)
        self.assertNotIn("private", output.getvalue())
        self.assertEqual(compare(self.old, self.new, 2)["baseline"]["off"]["fps"], 50)
        for value in (0, 4, -1, True, 1.0, "2"):
            with self.assertRaises(InputError):
                compare(self.old, self.new, value)

    def test_identical_sessions_and_duplicate_fields(self):
        result = compare(self.old, self.old)
        self.assertEqual(result["baseline"], result["current"])
        self.assertTrue(all(v == 0 for group in result["change"].values() for v in group.values()))
        malformed = json.dumps(report()).replace('"window_s": 60', '"window_s": 59, "window_s": 60')
        self.new.write_text(malformed, encoding="utf-8")
        with self.assertRaises(InputError):
            compare(self.old, self.new)

    def test_check_all_pairs_even_when_selecting_one(self):
        for field, bad in (("run", 3), ("run", True), ("n", 0), ("n", 411),
                           ("seconds", 61), ("fps", 101), ("fps", float("inf")),
                           ("p99_ms", -1), ("p99_ms", 0), ("max_ms", 0),
                           ("low1_fps", False), ("low1_fps", 500), ("median_ms", None)):
            with self.subTest(field=field, bad=bad), self.assertRaises(InputError):
                obj = report()
                obj["pairs"][0]["on"][field] = bad
                self.old.write_text(json.dumps(obj), encoding="utf-8")
                compare(self.old, self.new, 1)
        obj = report()
        obj["pairs"][0]["off"].update(median_ms=1e-320, p99_ms=1e-320)
        self.old.write_text(json.dumps(obj), encoding="utf-8")
        with self.assertRaises(InputError):
            compare(self.old, self.new)

    def test_bad_reports_and_safe_diagnostics(self):
        obj = report()
        a, b, c = obj["pairs"]
        for items in ([a, b], [a, a, c], [a, b, None], [a, b, dict(c, pair=True)],
                      [a, b, dict(c, off={})], [a, b, dict(c, on=None)]):
            with self.assertRaises(InputError):
                self.new.write_text(json.dumps(dict(obj, pairs=items)), encoding="utf-8")
                compare(self.old, self.new)
        for bad in ("[]", "private.exe", '{"key":1,"key":2}', "["*5000,
                    " "*65537, json.dumps(dict(obj, window_s=59))):
            self.new.write_text(bad, encoding="utf-8")
            with self.assertRaises(SystemExit) as failure:
                main([str(self.old), str(self.new)])
            self.assertNotIn("private", str(failure.exception))
        with self.assertRaises(InputError):
            compare(self.old, self.new.with_name("private-missing.json"))


if __name__ == "__main__":
    unittest.main()
