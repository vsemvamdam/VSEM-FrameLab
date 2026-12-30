"""Compare two compare_game_runs.py JSON files, baseline first. Python 3.9+."""
import argparse
import json
import math
import statistics
import sys
from pathlib import Path

if __package__:
    from .compare_game_runs import METRICS, SECONDS, InputError, require
else:
    from compare_game_runs import METRICS, SECONDS, InputError, require


# compare_game_runs requires a positive whole tick at up to 10 GHz.
MAX_HZ = 10**10
MIN_MS = 500 / MAX_HZ  # Half a tick before rounding.
MAX_MS = 5000


def unique_fields(items):
    result = dict(items)
    require(len(result) == len(items), "Duplicate JSON field")
    return result


def invalid_constant(_):
    raise InputError("Non-finite JSON value")


def read_report(path):
    # Loading bytes also accepts UTF-16 output redirected by Windows PowerShell.
    try:
        with path.open("rb") as src:
            raw = src.read(65537)
        require(len(raw) <= 65536, "Unexpected report size")
        return json.loads(raw, object_pairs_hook=unique_fields, parse_constant=invalid_constant)
    except InputError:
        raise
    except (OSError, ValueError, OverflowError, RecursionError):
        raise InputError("Unable to read game run report") from None


def index_of(record, field, limit):
    require(isinstance(record, dict), "Expected a JSON object")
    index = record.get(field)
    require(type(index) is int and 1 <= index <= limit, "Invalid pair or run number")
    return index


def check_run(run):
    count = run.get("n")
    require(type(count) is int and 0 < count <= SECONDS * MAX_HZ, "Invalid interval count")
    for key in (*METRICS, "seconds", "median_ms", "max_ms"):
        value = run.get(key)
        require(type(value) in (int, float) and 0 < value <= 2 * MAX_HZ, "Invalid run measurement")
    # compare_game_runs allows up to 5 seconds per Present. Partial intervals
    # at the two boundaries can leave a little less than a full minute.
    require(SECONDS - 2 * MAX_MS / 1000 <= run["seconds"] <= SECONDS + 1e-6 and
            math.isclose(count / run["seconds"], run["fps"], rel_tol=1e-9),
            "Inconsistent duration, count or FPS")
    require(MIN_MS <= run["median_ms"] <= run["p99_ms"] <= run["max_ms"] <= MAX_MS and
            run["low1_fps"] <= run["fps"] * (1 + 1e-9) and
            run["p99_ms"] * run["low1_fps"] <= 1000 + 1e-6 and
            run["max_ms"] * run["low1_fps"] >= 1000 - 1e-6,
            "Inconsistent frame times or 1% low")


def summarize(path, selected=None):
    data = read_report(path)
    require(isinstance(data, dict) and type(data.get("window_s")) is int and
            data["window_s"] == SECONDS, "Expected a 60-second run report")
    pairs = data.get("pairs")
    require(isinstance(pairs, list) and len(pairs) == 3, "Expected three pairs")
    by_id, runs = {}, set()
    for pair in pairs:
        number = index_of(pair, "pair", 3)
        require(number not in by_id, "Duplicate pair number")
        by_id[number] = pair
        for state in ("off", "on"):
            run = pair.get(state)
            index = index_of(run, "run", 6)
            require(index not in runs, "Duplicate run number")
            runs.add(index)
            check_run(run)

    # Select by pair number, independent of file order. Never copy input
    # summaries, precomputed percentages or arbitrary fields to the output.
    ids = sorted(by_id) if selected is None else [selected]
    chosen = [by_id[i] for i in ids]
    result = dict(pairs=ids)
    for state in ("off", "on"):
        result[state] = {k: statistics.fmean(p[state][k] for p in chosen) for k in METRICS}
    result["delta_pct"] = {
        k: statistics.fmean(100 * (p["on"][k] / p["off"][k] - 1) for p in chosen)
        for k in METRICS
    }
    return result


def compare(baseline_path, current_path, baseline_pair=None):
    require(baseline_pair is None or (type(baseline_pair) is int and baseline_pair in (1, 2, 3)),
            "Expected baseline pair 1, 2 or 3")
    baseline = summarize(baseline_path, baseline_pair)
    current = summarize(current_path)
    change = {}
    for state in ("off", "on"):
        change[state + "_pct"] = {
            k: 100 * (current[state][k] / baseline[state][k] - 1) for k in METRICS
        }
    change["paired_delta_pp"] = {
        k: current["delta_pct"][k] - baseline["delta_pct"][k] for k in METRICS
    }
    return dict(window_s=SECONDS, baseline=baseline, current=current, change=change)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path, help="Earlier three-pair report")
    parser.add_argument("current", type=Path, help="Later three-pair report")
    parser.add_argument("--baseline-pair", type=int, choices=(1, 2, 3),
                        help="Use one baseline pair with the same camera as all current runs")
    args = parser.parse_args(argv)
    try:
        result = compare(args.baseline, args.current, args.baseline_pair)
        print(json.dumps(result, indent=2, allow_nan=False))
    except InputError as exc:
        sys.exit(str(exc))


if __name__ == "__main__":
    main()
