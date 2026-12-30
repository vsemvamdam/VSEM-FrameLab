"""Compare simultaneous FrameLab and PresentMon captures. Python 3.9+, offline."""
import argparse
import csv
import json
import math
import re
import statistics
import sys
from collections import Counter, defaultdict
from bisect import bisect_left
from pathlib import Path

SKIP = 1 | 2 | 8 | 16 | 128  # Gap, Hidden, Generated, Exclude, Repeat
MAX_ROWS = 1_250_000


class InputError(ValueError):
    """A diagnostic that contains no file or process identifiers."""


def require(ok, reason):
    if not ok:
        raise InputError(reason)


def read_clock(path):
    require(path.stat().st_size <= 65536, "Unexpected CLI log size")
    # Also support Windows PowerShell's UTF-16LE redirection.
    logs = path.read_bytes().replace(b"\0", b"")
    clocks = re.findall(rb"\bcapture_qpc=(\d+)\s+frequency=(\d+)\b", logs)
    require(len(clocks) == 1, "Expected one capture with --print-clock")
    base, hz = map(int, clocks[0])
    require(base > 0 and 1000 <= hz <= 10**10, "Invalid capture clock")
    return base, hz


def primary(frames):
    counts = Counter()
    best = stream = 0
    for t, ms, _, _, _, flags, chain, _, _ in frames:
        require(0 <= t < 86400000 and 0 <= ms <= 86400000 and 0 <= flags <= 255
                and 1 <= chain <= 4096, "Invalid FrameLab row")
        if not flags & SKIP:
            counts[chain] += 1
            if counts[chain] > best:
                best, stream = counts[chain], chain
    require(best, "No eligible FrameLab intervals")
    return stream


def nearest(ticks, q):
    """Unique closest tick, or None for an equal-distance tie."""
    i = bisect_left(ticks, q)
    if i == 0:
        return ticks[0]
    if i == len(ticks):
        return ticks[-1]
    a, b = ticks[i-1], ticks[i]
    if q - a == b - q:
        return None
    return a if q - a < b - q else b


def match(ticks, candidates, tolerance):
    # Requiring reciprocal neighbours gives a one-to-one mapping without
    # shifting the remaining series when either trace misses an event.
    left, right = sorted(ticks), sorted(candidates)
    pairs = {}
    if left and right:
        for q in right:
            p = nearest(left, q)
            if p is not None and abs(q - p) <= tolerance and nearest(right, p) == q:
                pairs[p] = q
    return pairs


def reference(path, ticks, lo, hi, hz, tolerance):
    """Pick a single chain by reciprocal overlap, retaining both unmatched tails."""
    chains = defaultdict(dict)
    best = {}
    winner = None
    tied = False
    bounds = {}
    target = None
    with path.open(encoding="utf-8-sig", newline="") as src:
        rows = csv.reader(src)
        header = [s.strip().lower() for s in next(rows)]
        require(len(set(header)) == len(header), "Duplicate CSV column")
        clock = "qpctime" if "qpctime" in header else "timeinqpc"
        names = clock, "msbetweenpresents", "processid", "swapchainaddress"
        require(all(k in header for k in names), "Expected --v1_metrics --qpc_time and PID/chain")
        columns = [header.index(k) for k in names]
        drop = header.index("dropped") if "dropped" in header else None
        for n, row in enumerate(rows, 1):
            require(n <= MAX_ROWS and len(row) == len(header), "Invalid CSV size or row")
            raw, dt, pid, chain = (row[i].strip() for i in columns)
            require(raw.isascii() and raw.isdecimal(), "Expected integer --qpc_time ticks")
            q = int(raw)
            require(pid.isdecimal() and chain and target in (None, pid), "Record a single PID")
            target = pid
            ms = None if dt.lower() in ("", "na", "n/a") else float(dt)
            require(ms is None or 0 <= ms <= 86400000, "Invalid PresentMon duration")
            first, last = bounds.get(chain, (q - round((ms or 0) * hz / 1000), -1))
            bounds[chain] = min(first, q), max(last, q)
            if lo <= q <= hi:
                timeline = chains[chain]
                require(not timeline or q > next(reversed(timeline)),
                        "Non-increasing PresentMon ticks in the selected window")
                discarded = None
                if drop is not None:
                    discarded = {"1": True, "0": False, "true": True,
                                 "false": False}[row[drop].strip().lower()]
                timeline[q] = ms, discarded
    for chain, timeline in sorted(chains.items(), key=lambda e: -len(e[1])):
        if len(timeline) < len(best):
            break
        pairs = match(ticks, timeline, tolerance)
        if len(pairs) > len(best):
            winner, best, tied = chain, pairs, False
        elif len(pairs) == len(best):
            tied = True
    require(best, "No paired Present timestamps within tolerance")
    require(not tied, "Ambiguous reference chain")
    begin, end = bounds[winner]
    require(begin <= lo and end >= hi, "PresentMon does not cover the requested window")
    return chains[winner], len(chains), best


def stats(values):
    values.sort()
    n = len(values)
    if not n:
        return {"n": 0}
    slow = (n + 99) // 100
    total = math.fsum(values)
    return dict(n=n, seconds=total / 1000, fps=1000 * n / total,
                low1_fps=1000 * slow / math.fsum(values[-slow:]),
                median_ms=statistics.median(values), p99_ms=values[(99*n - 1)//100],
                max_ms=values[-1])


def compare(session, log, csv_path, warm, length, tolerance_ms=.5):
    require(0 <= warm < 86400 and 0 < length <= 86400 - warm, "Invalid time window")
    require(0 <= tolerance_ms <= 1, "Tolerance must be between 0 and 1 ms")
    require(max(session.stat().st_size, csv_path.stat().st_size) <= 256 << 20, "File too large")
    base, hz = read_clock(log)
    lo, hi = base + round(warm * hz), base + round((warm + length) * hz)
    with session.open(encoding="utf-8-sig") as src:
        lab = json.load(src)
    frames = lab["frames"]
    require(lab["FrameLab"] == 1 and lab["meta"][:2] == [0, 0]
            and len(frames) <= MAX_ROWS, "Expected a live Present session")
    stream = primary(frames)
    peaks = {e[1] for e in lab["episodes"]}
    selected = {}
    first = last = None
    for i, (t, ms, _, _, _, flags, chain, _, _) in enumerate(frames):
        if chain != stream:
            continue
        q = base + round(t * hz / 1000)
        if first is None:
            first = q - round(ms * hz / 1000)
        require(last is None or q > last, "Non-increasing FrameLab ticks")
        last = q
        if lo <= q <= hi:
            selected[q] = ms, flags, i in peaks
    require(first <= lo and last >= hi, "FrameLab does not cover the requested window")
    pm, count, pairs = reference(csv_path, selected, lo, hi, hz, math.floor(tolerance_ms * hz / 1000))
    offsets = sorted(abs(k-v) for k, v in pairs.items())
    foreground_disagreements = 0
    matched = hidden = gaps = drops = compared = disagreements = peak_count = peak_pairs = 0
    left, right, errors = [], [], []
    for q, (ms, flags, peak) in selected.items():
        hidden += bool(flags & 2)
        gaps += bool(flags & 1)
        drops += bool(flags & 4)
        peak_count += peak
        if q not in pairs:
            continue
        matched += 1
        pm_tick = pairs[q]
        other, discarded = pm[pm_tick]
        if discarded is not None:
            compared += 1
            disagreements += discarded != bool(flags & 4)
        if other is None or min(ms, other) <= 0:
            continue
        errors.append(abs(ms - other))
        peak_pairs += peak
        # Use one common foreground mask. Include discarded Presents on this axis.
        if (not flags & SKIP and max(ms, other) <= 5000
                and ms <= (q - lo) * 1000 / hz + .001
                and other <= (pm_tick - lo) * 1000 / hz + .001):
            left.append(ms)
            right.append(other)
            foreground_disagreements += discarded is not None and discarded != bool(flags & 4)
    require(left, "No paired foreground intervals")
    errors.sort()
    return dict(warm_s=warm, length_s=length, reference_chains=count,
                lab_endpoints=len(selected), pm_endpoints=len(pm), exact_ticks=offsets.count(0),
                paired_ticks=matched, tolerance_ms=tolerance_ms,
                median_offset_us=statistics.median(offsets)*1e6/hz,
                p99_offset_us=offsets[(99*matched - 1)//100]*1e6/hz,
                max_offset_us=offsets[-1]*1e6/hz,
                lab_only=len(selected)-matched, pm_only=len(pm)-matched,
                lost_full_run=lab["meta"][2], invalid_full_run=lab["meta"][3],
                hidden=hidden, gaps=gaps, lab_dropped=drops, drops_compared=compared,
                drop_disagreements=disagreements, foreground_drop_disagreements=foreground_disagreements,
                episode_peaks=peak_count,
                paired_peaks=peak_pairs, duration_pairs=len(errors),
                median_abs_ms=statistics.median(errors),
                p99_abs_ms=errors[(99*len(errors) - 1)//100], max_abs_ms=errors[-1],
                foreground_lab=stats(left), foreground_pm=stats(right))


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("session", type=Path)
    ap.add_argument("clock_log", type=Path)
    ap.add_argument("presentmon_csv", type=Path)
    ap.add_argument("--warm", type=float, default=4)
    ap.add_argument("--length", type=float, required=True)
    ap.add_argument("--tolerance-ms", type=float, default=.5, help="Pairing cap in ms (0 for exact QPC)")
    a = ap.parse_args()
    try:
        result = compare(a.session, a.clock_log, a.presentmon_csv, a.warm, a.length, a.tolerance_ms)
        print(json.dumps(result, indent=2, allow_nan=False))
    except InputError as exc:
        sys.exit(str(exc))
    except (ValueError, OSError, KeyError, IndexError, TypeError, StopIteration,
            csv.Error, OverflowError, RecursionError) as exc:
        # Never echo a raw row, file name or identifier to a shared report.
        sys.exit("Comparison failed. Check clock, window, single PID and PresentMon CSV. "
                 + type(exc).__name__)
