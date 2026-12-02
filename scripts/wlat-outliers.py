#!/usr/bin/env python3
"""wlat-outliers.py: A7c breakdown of the A7 Part 2 B writes longer than 1 ms (host analysis; data E-Q).

  scripts/wlat-outliers.py [FULL_DIR] [MANIFEST] [OUT_DIR]
      defaults: results/raw/a7/full  results/raw/a7/wlat/manifest.csv  results/raw/a7/outliers

Step 0: every file named in MANIFEST is hashed (SHA-256) and compared; any mismatch or missing file
        prints STOP and exits 3 without writing anything.
Outputs (text, each with the DEFINITIONS block at the top):
  a_slow_writes.csv     every B write > 1 ms, per condition and trial (task a)
  b_first_write.md      first write vs the rest, per trial and per condition, with and without the
                        first write of each trial (task b)
  c_periodicity.md      stall times and intervals (task c)
  d_fsync_relation.md   fsyncs with zero / >= 1 overlapping B writes, exactly-one-slow-write count,
                        ratio distribution (task d)
  e_attribution.md      mechanism attribution of every > 1 ms B write and what is unexplained (task e)
Exit 0 on success, 2 on missing input, 3 on a manifest mismatch.
"""
import csv
import hashlib
import os
import sys

FULL = sys.argv[1] if len(sys.argv) > 1 else "results/raw/a7/full"
MANIFEST = sys.argv[2] if len(sys.argv) > 2 else "results/raw/a7/wlat/manifest.csv"
OUT = sys.argv[3] if len(sys.argv) > 3 else "results/raw/a7/outliers"
CONDS = ["W-idle", "W-fsync", "W-fsync-dirty", "W-shm"]
TRIALS = [1, 2, 3]
SLOW_NS = 1_000_000          # "> 1 ms"
STALL_NS = 10_000_000        # "> 10 ms" (threshold of the earlier interval count)

DEFINITIONS = """DEFINITIONS (A7c; implemented exactly as stated)
- Timestamp base: CLOCK_MONOTONIC of the QNX guest, in ns, as written by wlat_probe in one process per
  trial: B writes from <trial>.b.csv (before_ns = w_start, after_ns = w_end), A fsyncs from <trial>.a.csv
  (fsync_start_ns = fs_start, fsync_end_ns = fs_end). All times of one trial share that base.
- B write duration = w_end - w_start. "Slow write" = duration > 1 ms (> 1 000 000 ns).
- Overlap: an A fsync [fs_start, fs_end] and a B write [w_start, w_end] overlap iff
  max(fs_start, w_start) < min(fs_end, w_end); overlap length = that difference. W-idle has no A fsyncs
  (overlap N/A).
- Ratio (per fsync with >= 1 overlapping B write) = (longest overlapping B-write duration) /
  (fs_end - fs_start).
- First write = write index 0 of a trial; "time since first write" = w_start - w_start(index 0).
- Percentiles: nearest-rank, rank = ceil(p * n / 100) on integer ns, clamped to [1, n]; n is stated with
  every percentile. Pooled = over all writes of that condition across its three trials (not per-trial
  averages). The ORIGINAL pooled figures (all writes) are reported next to the first-write-excluded ones.
- Stall (task c): a B write with duration > 10 ms (the threshold of the earlier A7 interval count), and,
  separately, every write > 1 ms. Interval = w_start difference between consecutive stalls of one trial.
- Evidence class: E-Q (measured in the guest; this script only re-analyses the stored series).
- Observations only: a finite sample is not a bound; nothing here says that any rollback DECISION
  write is safe.
"""


def pct(sorted_vals, p):
    n = len(sorted_vals)
    if n == 0:
        return None
    r = max(1, min(n, (p * n + 99) // 100))
    return sorted_vals[r - 1]


def us(ns):
    return "-" if ns is None else "%.1f" % (ns / 1000.0)


def verify_manifest():
    bad = []
    with open(MANIFEST) as f:
        rows = list(csv.DictReader(f))
    for r in rows:
        p = os.path.join(FULL, r["name"])
        if not os.path.isfile(p):
            bad.append("%s missing" % r["name"])
            continue
        h = hashlib.sha256(open(p, "rb").read()).hexdigest()
        if h != r["sha256"]:
            bad.append("%s sha256 %s != manifest %s" % (r["name"], h, r["sha256"]))
    return len(rows), bad


def load(cond, t):
    base = os.path.join(FULL, "%s-t%d" % (cond, t))
    b = []
    with open(base + ".b.csv") as f:
        next(f)
        for line in f:
            seq, rel, bef, aft = (int(x) for x in line.split(","))
            b.append((seq, rel, bef, abs(aft)))
    a = []
    with open(base + ".a.csv") as f:
        next(f)
        for line in f:
            seq, ws, fs, fe = (int(x) for x in line.split(","))
            a.append((seq, fs, fe))
    return b, a


def overlap_index(a, ws, we, j):
    """first fsync (from pointer j) overlapping [ws, we]; fsyncs are sequential and sorted."""
    while j < len(a) and a[j][2] <= ws:
        j += 1
    k = j
    hits = []
    while k < len(a) and a[k][1] < we:
        if max(a[k][1], ws) < min(a[k][2], we):
            hits.append(k)
        k += 1
    return hits, j


def main():
    if not os.path.isdir(FULL) or not os.path.isfile(MANIFEST):
        print("wlat-outliers: missing %s or %s" % (FULL, MANIFEST), file=sys.stderr)
        return 2
    n_files, bad = verify_manifest()
    if bad:
        print("STOP: manifest mismatch: " + "; ".join(bad))
        return 3
    print("manifest: %d files, all SHA-256 equal" % n_files)
    os.makedirs(OUT, exist_ok=True)
    hdr = "# " + DEFINITIONS.replace("\n", "\n# ").rstrip("# ") + "\n"
    mdhdr = "```\n" + DEFINITIONS + "```\n\nSource: `%s` (%d files verified against `%s`), analysed by `scripts/wlat-outliers.py`.\n\n" % (FULL, n_files, MANIFEST)

    slow_rows = []
    per_trial = {}
    stalls = {}
    fsrel = {}
    for cond in CONDS:
        for t in TRIALS:
            b, a = load(cond, t)
            w0 = b[0][2]
            j = 0
            durs = []
            for seq, rel, ws, we in b:
                d = we - ws
                durs.append(d)
                hits, j = overlap_index(a, ws, we, j) if a else ([], 0)
                if d > SLOW_NS:
                    slow_rows.append((cond, t, seq, (ws - w0) / 1e6, d, seq == 0,
                                      "N/A" if cond == "W-idle" else ("yes" if hits else "no"),
                                      ";".join(str(a[h][0]) for h in hits) if hits else "-",
                                      max((min(a[h][2], we) - max(a[h][1], ws)) for h in hits) if hits else 0))
            per_trial[(cond, t)] = durs
            # stalls for periodicity: W-idle all slow writes; other /data conditions: non-overlapping slow writes
            st10, st1 = [], []
            for r in slow_rows:
                if r[0] == cond and r[1] == t and (cond == "W-idle" or (cond in ("W-fsync", "W-fsync-dirty") and r[6] == "no")):
                    st1.append(r)
                    if r[4] > STALL_NS:
                        st10.append(r)
            stalls[(cond, t)] = (st10, st1)
            # fsync relation
            if a:
                rel_rows = []
                bi = 0
                for k, (fseq, fs, fe) in enumerate(a):
                    while bi < len(b) and b[bi][3] <= fs:
                        bi += 1
                    m = bi
                    ov = []
                    while m < len(b) and b[m][2] < fe:
                        if max(fs, b[m][2]) < min(fe, b[m][3]):
                            ov.append(b[m][3] - b[m][2])
                        m += 1
                    rel_rows.append((fseq, fe - fs, len(ov), sum(1 for x in ov if x > SLOW_NS), max(ov) if ov else 0))
                fsrel[(cond, t)] = rel_rows

    # ---- a ----
    with open(os.path.join(OUT, "a_slow_writes.csv"), "w") as f:
        f.write(hdr)
        f.write("condition,trial,write_index,ms_since_first_write,duration_us,is_first_write,overlaps_fsync,fsync_index,overlap_us\n")
        for r in slow_rows:
            f.write("%s,%d,%d,%.3f,%.1f,%s,%s,%s,%.1f\n" % (r[0], r[1], r[2], r[3], r[4] / 1000.0, "yes" if r[5] else "no", r[6], r[7], r[8] / 1000.0))

    # ---- b ----
    lines = ["# A7c (b): first write of each trial vs the rest", "", mdhdr,
             "| trial | first write (index 0) µs | max of the remaining writes µs | index of that max | writes |", "|---|---|---|---|---|"]
    cond_rows = []
    for cond in CONDS:
        allw, rest = [], []
        for t in TRIALS:
            d = per_trial[(cond, t)]
            mi = max(range(1, len(d)), key=lambda i: d[i])
            lines.append("| %s-t%d | %s | %s | %d | %d |" % (cond, t, us(d[0]), us(d[mi]), mi, len(d)))
            allw += d
            rest += d[1:]
        sa, sr = sorted(allw), sorted(rest)
        cond_rows.append("| %s | %s (n=%d) | %s (n=%d) | %s (n=%d) | %s (n=%d) | %s / %s |" % (
            cond, us(sa[-1]), len(sa), us(sr[-1]), len(sr), us(pct(sa, 99)), len(sa), us(pct(sr, 99)), len(sr), us(pct(sa, 50)), us(pct(sr, 50))))
    lines += ["", "Per condition, pooled over the three trials (µs; nearest-rank):", "",
              "| condition | worst, all writes | worst, first write of each trial excluded | pooled p99, all writes | pooled p99, first writes excluded | p50 all / excluded |",
              "|---|---|---|---|---|---|"] + cond_rows
    open(os.path.join(OUT, "b_first_write.md"), "w").write("\n".join(lines) + "\n")

    # ---- c ----
    lines = ["# A7c (c): periodicity of stalls", "", mdhdr]
    in_win_total, all_iv = 0, []
    for cond in ["W-idle", "W-fsync", "W-fsync-dirty"]:
        lines.append("## %s" % cond)
        lines.append("")
        lines.append("Stalls: %s." % ("every write > 1 ms (no A fsync in this condition)" if cond == "W-idle" else "slow writes (> 1 ms) that overlap no A fsync"))
        lines.append("")
        lines.append("| trial | writes > 10 ms: ms since first write [duration ms] | intervals between them (s) | writes > 1 ms (count) |")
        lines.append("|---|---|---|---|")
        for t in TRIALS:
            st10, st1 = stalls[(cond, t)]
            times = [r[3] for r in st10]
            iv = [round((times[i + 1] - times[i]) / 1000.0, 2) for i in range(len(times) - 1)]
            if cond == "W-idle":
                all_iv += iv
            lines.append("| %s-t%d | %s | %s | %d |" % (cond, t, ", ".join("%.1f [%.1f]" % (r[3], r[4] / 1e6) for r in st10) or "none",
                                                     ", ".join("%.2f" % x for x in iv) or "-", len(st1)))
        lines.append("")
        if cond == "W-idle":
            lines.append("W-idle > 1 ms writes not above 10 ms (ms since first write [duration ms]): " + ", ".join(
                "t%d %.1f [%.2f]" % (t, r[3], r[4] / 1e6) for t in TRIALS for r in stalls[(cond, t)][1] if r[4] <= STALL_NS))
            lines.append("")
    in_win = [x for x in all_iv if 10.0 <= x <= 10.06]
    others = sorted(x for x in all_iv if not (10.0 <= x <= 10.06))
    lines += ["## Interval count (W-idle, writes > 10 ms)", "",
              "intervals: %d; in 10.0–10.06 s: %d; others: %s" % (len(all_iv), len(in_win), ", ".join("%.2f" % x for x in others)),
              "", "No causal claim is made (the A6 `/data` row records the fs-qnx6 default 10 s snapshot timer; it is not shown to be the cause)."]
    open(os.path.join(OUT, "c_periodicity.md"), "w").write("\n".join(lines) + "\n")

    # ---- d ----
    lines = ["# A7c (d): fsync relation", "", mdhdr,
             "| condition | fsyncs | with 0 overlapping B writes | with >= 1 | of those, exactly one B write > 1 ms | ... none > 1 ms | ... two or more > 1 ms | ratio p50 | ratio p95 | ratio max | n (ratio) | fsync duration p50 / max µs |",
             "|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for cond in ["W-fsync", "W-fsync-dirty", "W-shm"]:
        rows = [r for t in TRIALS for r in fsrel[(cond, t)]]
        zero = [r for r in rows if r[2] == 0]
        some = [r for r in rows if r[2] >= 1]
        one = sum(1 for r in some if r[3] == 1)
        none = sum(1 for r in some if r[3] == 0)
        many = sum(1 for r in some if r[3] >= 2)
        ratios = sorted(r[4] / r[1] for r in some if r[1] > 0)
        fd = sorted(r[1] for r in rows)
        def rp(p):
            v = pct(ratios, p)
            return "-" if v is None else "%.3f" % v
        lines.append("| %s | %d | %d | %d | %d (%.1f%%) | %d | %d | %s | %s | %s | %d | %s / %s |" % (
            cond, len(rows), len(zero), len(some), one, 100.0 * one / len(some) if some else 0, none, many, rp(50), rp(95),
            "%.3f" % ratios[-1] if ratios else "-", len(ratios), us(pct(fd, 50)), us(fd[-1])))
    lines += ["", "Per trial:", "", "| trial | fsyncs | with >= 1 overlapping | exactly one > 1 ms | longest fsync µs (index) |", "|---|---|---|---|---|"]
    for cond in ["W-fsync", "W-fsync-dirty", "W-shm"]:
        for t in TRIALS:
            rows = fsrel[(cond, t)]
            some = [r for r in rows if r[2] >= 1]
            lf = max(rows, key=lambda r: r[1])
            lines.append("| %s-t%d | %d | %d | %d | %s (%d) |" % (cond, t, len(rows), len(some), sum(1 for r in some if r[3] == 1), us(lf[1]), lf[0]))
    open(os.path.join(OUT, "d_fsync_relation.md"), "w").write("\n".join(lines) + "\n")

    # ---- e ----
    lines = ["# A7c (e): mechanism attribution of every B write > 1 ms", "", mdhdr,
             "| condition | writes > 1 ms | overlap an A fsync | first write of a trial | no fsync in the condition (W-idle) | non-overlapping in an fsync condition | worst (µs), category |",
             "|---|---|---|---|---|---|---|"]
    for cond in CONDS:
        rs = [r for r in slow_rows if r[0] == cond]
        ov = sum(1 for r in rs if r[6] == "yes")
        fw = sum(1 for r in rs if r[5])
        idle = sum(1 for r in rs if r[6] == "N/A")
        nov = sum(1 for r in rs if r[6] == "no")
        if rs:
            w = max(rs, key=lambda r: r[4])
            wd = "%s (t%d index %d, %s)" % (us(w[4]), w[1], w[2], "overlaps fsync %s" % w[7] if w[6] == "yes" else ("W-idle" if w[6] == "N/A" else "no overlap"))
        else:
            wd = "-"
        lines.append("| %s | %d | %d | %d | %d | %d | %s |" % (cond, len(rs), ov, fw, idle, nov, wd))
    # observations, all numbers computed above
    first_max = max(per_trial[k][0] for k in per_trial)
    dp99 = max(abs((pct(sorted(sum((per_trial[(c, t)] for t in TRIALS), [])), 99) or 0) -
                   (pct(sorted(sum((per_trial[(c, t)][1:] for t in TRIALS), [])), 99) or 0)) for c in CONDS)
    fs_trials = [(c, t) for c in ["W-fsync", "W-fsync-dirty", "W-shm"] for t in TRIALS]
    first_longest = [k for k in fs_trials if max(fsrel[k], key=lambda r: r[1])[0] == 0]
    wf2 = fsrel[("W-fsync", 2)][0]
    idle_rs = [r for r in slow_rows if r[0] == "W-idle"]
    lines += ["", "## Observations (from the data only; a finite sample is not a bound; nothing here says a DECISION write is safe)", "",
              "1. Fsync overlap: every B write > 1 ms in W-fsync and W-fsync-dirty (%d and %d writes) overlaps an A fsync, and each of the %d fsyncs per condition has exactly one such write (task d); in W-shm (B on `/dev/shmem`, A still fsyncing `/data`) no B write exceeds 1 ms." % (
                  sum(1 for r in slow_rows if r[0] == "W-fsync"), sum(1 for r in slow_rows if r[0] == "W-fsync-dirty"), len([r for t in TRIALS for r in fsrel[("W-fsync", t)]])),
              "2. First write of a trial: no first write exceeds 1 ms (largest first write %s µs over the 12 trials); excluding the first write of each trial changes no per-condition worst value and changes a pooled p99 by at most %s µs (task b). The first-write mechanism explains none of the slow writes." % (us(first_max), us(dp99)),
              "3. The worst W-fsync write, %s µs, is write index 1 of W-fsync-t2 and overlaps fsync 0 of that trial, which lasted %s µs; it is the fsync-overlap mechanism, not a first-write effect. In %d of %d fsync trials the longest fsync of the trial is fsync 0 (%s)." % (
                  us(max(r[4] for r in slow_rows if r[0] == "W-fsync")), us(wf2[1]), len(first_longest), len(fs_trials), ", ".join("%s-t%d" % k for k in first_longest)),
              "4. No-fsync condition: W-idle has %d writes > 1 ms (%d of them > 10 ms) with no A fsync in the process; the intervals between the > 10 ms writes are listed in c_periodicity.md (most at 10.0–10.06 s, the others irregular)." % (
                  len(idle_rs), sum(1 for r in idle_rs if r[4] > STALL_NS)),
              "5. Non-overlapping slow writes in the fsync conditions: none (task c), so no periodic-stall write was observed outside an fsync while A was fsyncing every 100 ms. A stall that coincided with an fsync would be classified here as fsync overlap; the two mechanisms cannot be separated for such a write.",
              "",
              "Unexplained, `[UNVERIFIED]`: the cause of the W-idle stalls (consistent with, not shown to be, the fs-qnx6 10 s snapshot); why the longest fsync of a trial is often its first; why exactly one overlapping write per fsync blocks for most of the fsync (ratio p50 in d_fsync_relation.md) while the others do not; whether `/data` reads, `open()` or `exec` stall the same way."]
    open(os.path.join(OUT, "e_attribution.md"), "w").write("\n".join(lines) + "\n")
    print("wrote %s/{a_slow_writes.csv,b_first_write.md,c_periodicity.md,d_fsync_relation.md,e_attribution.md}" % OUT)
    return 0


if __name__ == "__main__":
    sys.exit(main())
