#!/usr/bin/env python3
"""fsync-stats.py: recompute fsync (and write) latency statistics from fsync_probe CSV files.

Usage:  scripts/fsync-stats.py [DIR]        (default DIR: results/raw/a6)

Input:  DIR/c-<condition>-t<trial>.csv as written by workloads/probes/fsync_probe.c
        ("# setup ..." line, header "seq,t_ms,write_us,fsync_us,overrun", one row per sample,
        "# summary fsync_us n=.. p50=.. p95=.. p99=.. max=.. gt10ms=.. overruns=.." line).
        Nothing else is read (the *-dirtier.txt files are ignored).
Output: per trial and pooled per condition: n, p50, p95, p99, max (µs), count > 10 ms, overruns,
        for fsync_us; the same for write_us (the write() before each fsync, for reference).
        Each trial's fsync figures are compared with the probe's own "# summary" line.
Percentiles: nearest-rank, rank = ceil(p/100 * n) computed in integers, clamped to [1, n]
        (the same method as fsync_probe.c pct()).
Evidence: the samples were measured inside the QNX guest, so every number is E-Q, whichever
        machine runs this script.
Exit:   0 if every file parsed and every trial matches its probe summary; 1 on a mismatch;
        2 on a missing or unparsable input.
"""
import os
import re
import sys

NAME = re.compile(r"^c-([a-z]+)-t(\d+)\.csv$")
SUMMARY = re.compile(r"^# summary fsync_us n=(\d+) p50=(-?\d+) p95=(-?\d+) p99=(-?\d+) max=(-?\d+) gt10ms=(\d+) overruns=(\d+)")


def pct(sorted_vals, p):
    n = len(sorted_vals)
    if n == 0:
        return -1
    r = (p * n + 99) // 100  # ceil(p*n/100) for integer p
    r = max(1, min(n, r))
    return sorted_vals[r - 1]


def stats(vals):
    s = sorted(vals)
    return {
        "n": len(s),
        "p50": pct(s, 50),
        "p95": pct(s, 95),
        "p99": pct(s, 99),
        "max": s[-1] if s else -1,
        "gt10ms": sum(1 for v in s if v > 10000),
    }


def fmt(st):
    return "n=%d p50=%d p95=%d p99=%d max=%d gt10ms=%d" % (st["n"], st["p50"], st["p95"], st["p99"], st["max"], st["gt10ms"])


def load(path):
    fs, wr, over, summary = [], [], 0, None
    header = False
    with open(path, encoding="ascii") as f:
        for line in f:
            line = line.rstrip("\n")
            if line.startswith("#"):
                m = SUMMARY.match(line)
                if m:
                    summary = tuple(int(x) for x in m.groups())
                continue
            if line == "seq,t_ms,write_us,fsync_us,overrun":
                header = True
                continue
            if not line:
                continue
            parts = line.split(",")
            if not header or len(parts) != 5:
                raise ValueError("unexpected row in %s: %r" % (path, line))
            wr.append(int(parts[2]))
            fs.append(int(parts[3]))
            over += int(parts[4])
    if not header:
        raise ValueError("no CSV header in %s" % path)
    return fs, wr, over, summary


def main():
    d = sys.argv[1] if len(sys.argv) > 1 else "results/raw/a6"
    if not os.path.isdir(d):
        print("fsync-stats: no directory %s" % d, file=sys.stderr)
        return 2
    trials = {}
    for name in sorted(os.listdir(d)):
        m = NAME.match(name)
        if m:
            trials.setdefault(m.group(1), []).append((int(m.group(2)), os.path.join(d, name)))
    if not trials:
        print("fsync-stats: no c-<condition>-t<n>.csv files in %s" % d, file=sys.stderr)
        return 2
    print("# fsync-stats dir=%s percentile=nearest-rank ceil(p*n/100) units=µs evidence=E-Q (measured in the QNX guest)" % d)
    rc = 0
    for cond in sorted(trials):
        pool_fs, pool_wr, pool_over = [], [], 0
        for t, path in sorted(trials[cond]):
            try:
                fs, wr, over, summary = load(path)
            except (OSError, ValueError) as e:
                print("fsync-stats: %s" % e, file=sys.stderr)
                return 2
            st = stats(fs)
            mine = (st["n"], st["p50"], st["p95"], st["p99"], st["max"], st["gt10ms"], over)
            verdict = "no probe summary" if summary is None else ("matches probe summary" if summary == mine else "MISMATCH probe summary %s" % (summary,))
            if summary is not None and summary != mine:
                rc = 1
            print("%s t%d fsync_us %s overruns=%d | %s" % (cond, t, fmt(st), over, verdict))
            print("%s t%d write_us %s" % (cond, t, fmt(stats(wr))))
            pool_fs += fs
            pool_wr += wr
            pool_over += over
        print("%s POOLED fsync_us %s overruns=%d (trials=%d)" % (cond, fmt(stats(pool_fs)), pool_over, len(trials[cond])))
        print("%s POOLED write_us %s" % (cond, fmt(stats(pool_wr))))
    return rc


if __name__ == "__main__":
    sys.exit(main())
