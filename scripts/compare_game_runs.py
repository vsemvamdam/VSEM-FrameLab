"""Compare three pairs or three blocks of 60-second runs in one PresentMon v1 QPC CSV. Python 3.9+."""
import argparse
import csv
import json
import statistics
import sys
from bisect import bisect_left
from dataclasses import dataclass, field
from pathlib import Path

if __package__:
    from .compare_presentmon import InputError, require, stats
else:
    from compare_presentmon import InputError, require, stats


SECONDS = 60
METRICS = ("fps", "low1_fps", "p99_ms")
MANIFEST = ("run", "pair", "recording", "start_qpc", "end_qpc")


def integer(text):
    require(text.isascii() and text.isdecimal() and len(text) <= 19, "Expected unsigned integers")
    value = int(text)
    require(value < 2**63, "Integer out of range")
    return value


def csv_rows(path, columns, reference=False):
    with path.open(encoding="utf-8-sig", newline="") as src:
        rows = csv.reader(src, strict=True)
        header = [s.strip().lower() for s in next(rows, [])]
        if reference:
            columns += ("qpctime" if "qpctime" in header else "timeinqpc",)
        require(len(header) == len(set(header)) and all(k in header for k in columns),
                "Missing or duplicate CSV columns")
        indices = [header.index(k) for k in columns]
        for row in rows:
            require(len(row) == len(header), "Incomplete CSV row")
            yield tuple(row[i].strip() for i in indices)


@dataclass
class Chain:
    count: int = 0
    last: int = -1
    complete: bool = True
    values: list = field(default_factory=list)

    def add(self, q, ms, ticks, start):
        # Count even malformed intervals so a broken primary cannot silently
        # lose the selection to a smaller secondary chain.
        self.count += 1
        previous = q - ticks
        continuous = previous <= start if self.last < 0 else previous == self.last
        if ticks <= 0 or previous < 0 or not continuous:
            self.complete = False
        if self.complete and previous >= start:
            self.values.append(ms)
        self.last = q


@dataclass
class Window:
    run: int
    pair: int
    recording: int
    start: int
    end: int
    chains: dict = field(default_factory=dict)
    after: dict = field(default_factory=dict)

    def measure(self):
        require(self.chains, "Empty run")
        count = max(c.count for c in self.chains.values())
        winners = [key for key, c in self.chains.items() if c.count == count]
        require(len(winners) == 1, "Ambiguous primary swap chain")
        key = winners[0]
        chain = self.chains[key]
        require(chain.complete and chain.values, "Invalid or discontinuous Present intervals")
        # If no Present landed exactly on the right boundary, the next
        # interval on this same chain must start at the last observed Present.
        require(chain.last == self.end or
                (key in self.after and self.after[key][1] == chain.last),
                "Incomplete coverage at the end of a run")
        return key, dict(run=self.run, chains=len(self.chains), **stats(chain.values))


def read_windows(path, hz, modes=2):
    expected = 3 * modes
    windows = []
    runs, states = set(), set()
    for row in csv_rows(path, MANIFEST):
        w = Window(*map(integer, row))
        require(w.run in range(1, expected + 1) and w.run not in runs, "Invalid or duplicate run number")
        require(w.pair in (1, 2, 3) and w.recording in range(modes) and
                (w.pair, w.recording) not in states, "Invalid or duplicate block and recording mode")
        require(w.end - w.start == SECONDS * hz, "Each run must last exactly 60 seconds")
        runs.add(w.run)
        states.add((w.pair, w.recording))
        windows.append(w)
    require(len(windows) == expected, f"Expected {expected} runs")
    windows.sort(key=lambda w: w.start)
    require(all(a.end <= b.start for a, b in zip(windows, windows[1:])), "Overlapping runs")
    return windows


def read_presents(path, windows, hz):
    ends = [w.end for w in windows]
    target = None
    columns = ("processid", "swapchainaddress", "msbetweenpresents")
    for pid, chain, text, raw in csv_rows(path, columns, reference=True):
        pid, q = integer(pid), integer(raw)
        require(0 < pid < 2**32 and target in (None, pid), "Record a single process")
        target = pid
        i = bisect_left(ends, q)
        inside = i < len(windows) and windows[i].start < q
        # Reloads can reorder rows outside the windows. Only retain the
        # nearest following endpoint per chain for the boundary check.
        follows = i > 0 and q - ends[i-1] <= 5 * hz
        if not inside and not follows:
            continue
        require(chain, "Missing swap chain")
        key = chain.lower()
        try:
            ms = float(text)
        except ValueError:
            ms = 0
        ticks = round(ms * hz / 1000) if 0 < ms <= 5000 else 0
        if inside:
            w = windows[i]
            if key not in w.chains:
                w.chains[key] = Chain()
            w.chains[key].add(q, ms, ticks, w.start)
        if follows:
            after = windows[i-1].after
            if key not in after or q < after[key][0]:
                after[key] = q, q - ticks


def compare(manifest, presentmon, hz=10_000_000, *, three_modes=False):
    require(type(hz) is int and 1000 <= hz <= 10**10, "Invalid clock frequency")
    groups = ("off", "cli", "tray") if three_modes else ("off", "on")
    contrasts = (("cli_vs_off_pct", "cli", "off"),
                 ("tray_vs_off_pct", "tray", "off"),
                 ("tray_vs_cli_pct", "tray", "cli")) if three_modes else (("delta_pct", "on", "off"),)
    windows = read_windows(manifest, hz, len(groups))
    read_presents(presentmon, windows, hz)
    runs, primary = {}, set()
    for w in windows:
        key, runs[w.pair, w.recording] = w.measure()
        primary.add(key)

    blocks = []
    id_key = "block" if three_modes else "pair"
    for index in (1, 2, 3):
        block = {id_key: index}
        block.update({name: runs[index, mode] for mode, name in enumerate(groups)})
        for name, a, b in contrasts:
            block[name] = {k: 100 * (block[a][k] / block[b][k] - 1) for k in METRICS}
        blocks.append(block)

    # Compute the three effects separately inside each block. In particular
    # tray / CLI has a different denominator from the two control comparisons.
    summary = {}
    for group in (*groups, *(item[0] for item in contrasts)):
        summary[group] = {}
        for k in METRICS:
            values = [block[group][k] for block in blocks]
            summary[group][k] = dict(mean=statistics.fmean(values), median=statistics.median(values),
                                     min=min(values), max=max(values))
    result = dict(window_s=SECONDS, distinct_primary_chains=len(primary))
    result["blocks" if three_modes else "pairs"] = blocks
    result["summary"] = summary
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path, help="CSV columns: " + ",".join(MANIFEST))
    parser.add_argument("presentmon", type=Path, help="One process with --v1_metrics --qpc_time")
    parser.add_argument("--hz", type=int, default=10_000_000, help="QPC ticks per second")
    parser.add_argument("--three-modes", action="store_true",
                        help="Nine runs: three blocks with recording=0 off, 1 CLI, 2 tray")
    args = parser.parse_args(argv)
    try:
        result = compare(args.manifest, args.presentmon, args.hz, three_modes=args.three_modes)
        print(json.dumps(result, allow_nan=False, indent=2))
    except InputError as exc:
        sys.exit(str(exc))
    except (ValueError, OSError, OverflowError, csv.Error):
        sys.exit("Unable to read manifest or PresentMon data")


if __name__ == "__main__":
    main()
