#!/usr/bin/env python3
"""scripts/analyze-noise.py: A8b baseline-noise analysis (Prompt 11 rev 2 Task 5.4/5.5 + Amendment 1).

  python3 scripts/analyze-noise.py [--raw results/raw/a8b] [--a8-raw results/raw/a8] [--out results/qnx/a8b]

Numbers only from raw files. Percentiles are nearest-rank. Writes summary.json and summary.md.

Overlap rules (Amendment 1):
- The run window of an H-2 run is the span in which all three detectors ran: [max anchor_start, min anchor_end]
  on the common CLOCK_MONOTONIC axis, mapped to [0, D]. Every gap interval is first clipped to it.
- Two gaps on different CPUs overlap iff max(start_a, start_b) < min(end_a, end_b) (strict).
- Anchor uncertainty: e_p = max(anchor_start_err_ns, anchor_end_err_ns) of process p. A pair (a, b) uses
  e_pair = max(e_a, e_b) and expands BOTH gap lists to [start - e_pair, end + e_pair] (then clips to the window);
  the k=3 episodes use the largest e of the three for all three. Every result is given unexpanded and expanded.
- Null model: one trial draws u uniformly from [0, D) and shifts ALL intervals of ONE CPU by u in time modulo D
  (lengths kept; an interval crossing the window end is split into two pieces); the other CPU is not moved. This is
  a shift of timestamps, not a rotation of the list order. NULL_TRIALS trials per (pair, direction, shifted CPU,
  expansion mode); the random generator of each is seeded with the string "<seed>|<run>|<pair>|<dir>|<shifted>|<mode>"
  (Python random.Random, string seeding is deterministic), seed from config/diag.json analysis.null_seed.
"""
import argparse
import bisect
import csv
import glob
import hashlib
import json
import math
import os
import random
import sys
from fractions import Fraction

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))


# ---------- generic statistics ----------
def nearest_rank(sorted_vals, p):
    if not sorted_vals:
        return None
    k = max(1, math.ceil(Fraction(str(p)) * len(sorted_vals) / 100))  # nearest rank, exact (p in percent)
    return sorted_vals[min(k, len(sorted_vals)) - 1]


def stats(vals, ps=(50, 99, 99.9)):
    v = sorted(vals)
    out = {"n": len(v), "min": v[0] if v else None, "max": v[-1] if v else None}
    for p in ps:
        out[f"p{p:g}"] = nearest_rank(v, p)
    return out


# ---------- interval logic (pure; tested) ----------
def clip(intervals, w0, w1):
    """Clip (s, e[, tag]) intervals to [w0, w1]; drop those with no positive length inside."""
    out = []
    for iv in intervals:
        s, e = max(iv[0], w0), min(iv[1], w1)
        if e > s:
            out.append((s, e) + tuple(iv[2:]))
    return out


def expand(intervals, e):
    return [(iv[0] - e, iv[1] + e) + tuple(iv[2:]) for iv in intervals]


def union(intervals):
    """Sorted, merged union of intervals; touching intervals are merged (no positive-length gap between them)."""
    out = []
    for s, e in sorted((iv[0], iv[1]) for iv in intervals):
        if out and s <= out[-1][1]:
            if e > out[-1][1]:
                out[-1][1] = e
        else:
            out.append([s, e])
    return [(s, e) for s, e in out]


def overlaps_union(iv, u_starts, u_ends, u):
    """True iff iv strictly overlaps a component of the union u (sorted, disjoint)."""
    i = bisect.bisect_right(u_ends, iv[0])  # first component with end > iv.start
    return i < len(u) and u[i][0] < iv[1]


def overlap_count(a_list, b_list):
    """Number of intervals of a_list (counted by tag if a tag is given, else individually) that strictly overlap
    at least one interval of b_list."""
    u = union(b_list)
    us, ue = [x[0] for x in u], [x[1] for x in u]
    hit = set()
    for k, iv in enumerate(a_list):
        if overlaps_union(iv, us, ue, u):
            hit.add(iv[2] if len(iv) > 2 else k)
    return len(hit)


def intersect_unions(u1, u2):
    i = j = 0
    out = []
    while i < len(u1) and j < len(u2):
        s, e = max(u1[i][0], u2[j][0]), min(u1[i][1], u2[j][1])
        if e > s:
            out.append((s, e))
        if u1[i][1] < u2[j][1]:
            i += 1
        else:
            j += 1
    return union(out)


def episodes(lists):
    """Maximal spans during which every list in `lists` is inside a gap at once."""
    cur = union(lists[0])
    for l in lists[1:]:
        cur = intersect_unions(cur, union(l))
    return cur


def time_shift(intervals, u, w0, d):
    """Shift every interval by u in time modulo the window [w0, w0 + d]; lengths preserved; an interval that
    crosses the window end is split in two. The tag (third element, or the list index) is kept on every piece."""
    out = []
    for k, iv in enumerate(intervals):
        tag = iv[2] if len(iv) > 2 else k
        ln = iv[1] - iv[0]
        s = (iv[0] - w0 + u) % d
        if s + ln <= d:
            out.append((w0 + s, w0 + s + ln, tag))
        else:
            out.append((w0 + s, w0 + d, tag))
            out.append((w0, w0 + s + ln - d, tag))
    return out


def null_fraction(a_list, b_list, w0, d, shift_which, trials, seed_str):
    """Chance overlap fraction of a_list against b_list: shift one list (shift_which 'a' or 'b') by a uniform
    u in [0, d) per trial. a_list must be tagged or indexed; the denominator is len(a_list)."""
    rng = random.Random(seed_str)
    n = len(a_list)
    tagged_a = [(iv[0], iv[1], k) for k, iv in enumerate(a_list)]
    fr = []
    for _ in range(trials):
        u = rng.random() * d
        if shift_which == "b":
            c = overlap_count(tagged_a, time_shift(b_list, u, w0, d))
        else:
            c = overlap_count(time_shift(tagged_a, u, w0, d), b_list)
        fr.append(c / n if n else 0.0)
    fr.sort()
    return {"mean": sum(fr) / len(fr) if fr else None, "p95": nearest_rank(fr, 95), "trials": trials, "seed": seed_str}


# ---------- file readers ----------
def read_kv(path):
    out = {}
    if os.path.exists(path):
        for line in open(path):
            if "=" in line:
                k, v = line.rstrip("\n").split("=", 1)
                out[k] = v
    return out


def read_hiccup(path):
    hdr, gaps = {}, []
    with open(path) as f:
        for line in f:
            if line.startswith("# ") and "=" in line:
                k, v = line[2:].rstrip("\n").split("=", 1)
                hdr[k] = v
            elif line.startswith("idx,") or line.startswith("#"):
                continue
            else:
                p = line.rstrip("\n").split(",")
                gaps.append((int(p[4]), int(p[5])))
    return hdr, gaps


def read_csv(path):
    with open(path) as f:
        return list(csv.DictReader(f))


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


# ---------- analyses ----------
def hiccup_summary(hdr, gaps, bins_us):
    lens = sorted((e - s) / 1000.0 for s, e in gaps)
    out = {"cpu": int(hdr["cpu"]), "gaps": len(gaps), "drops": int(hdr["drops"]), "timebase_valid": int(hdr["timebase_valid"]),
           "timebase_rel_err": float(hdr["timebase_rel_err"]), "anchor_err_ns": max(int(hdr["anchor_start_err_ns"]), int(hdr["anchor_end_err_ns"])),
           "duration_s": (int(hdr["anchor_end_mono_ns"]) - int(hdr["anchor_start_mono_ns"])) / 1e9,
           "iter_min_ns": int(hdr["iter_min_ns"]), "iter_median_ns": int(hdr["iter_median_ns"]), "iterations": int(hdr["iterations"]),
           "threshold_us": int(hdr["threshold_us"]), "placement": hdr["placement"], "mlockall": hdr.get("mlockall"),
           "tick": {k: hdr.get(k) for k in ("clockperiod_rc", "clockperiod_nsec", "getres_rc", "getres_monotonic_ns", "qtime_nsec_inc",
                                             "qtime_flags", "qtime_global_clockcycles", "cps_syspage", "cps_measured")},
           "max_gap_us": lens[-1] if lens else None, "p99_gap_us": nearest_rank(lens, 99), "p50_gap_us": nearest_rank(lens, 50)}
    for b in bins_us:
        out[f"gaps_gt_{b}us"] = sum(1 for x in lens if x > b)
    return out


def overlap_analysis(procs, run_id, seed, trials):
    """procs: list of dicts {cpu, hdr, gaps}. Returns pair tables, episodes, nulls, unexpanded and expanded."""
    w0 = max(int(p["hdr"]["anchor_start_mono_ns"]) for p in procs)
    w1 = min(int(p["hdr"]["anchor_end_mono_ns"]) for p in procs)
    d = w1 - w0
    e = {p["cpu"]: max(int(p["hdr"]["anchor_start_err_ns"]), int(p["hdr"]["anchor_end_err_ns"])) for p in procs}
    clipped = {p["cpu"]: clip(p["gaps"], w0, w1) for p in procs}
    res = {"window_ns": [w0, w1], "D_s": d / 1e9, "e_ns": {str(k): v for k, v in e.items()}, "pairs": [], "k3": {}}
    cpus = sorted(clipped)
    for i in range(len(cpus)):
        for j in range(i + 1, len(cpus)):
            a, b = cpus[i], cpus[j]
            ep = max(e[a], e[b])
            row = {"pair": f"{a}-{b}", "e_pair_ns": ep}
            for mode, ex in (("unexpanded", 0), ("expanded", ep)):
                A = clip(expand(clipped[a], ex), w0, w1)
                B = clip(expand(clipped[b], ex), w0, w1)
                r = {}
                for (x, X), (y, Y) in (((a, A), (b, B)), ((b, B), (a, A))):
                    c = overlap_count(X, Y)
                    key = f"{x}->{y}"
                    r[key] = {"gaps": len(X), "overlapping": c, "fraction": (c / len(X)) if X else None}
                    for sh in ("other", "self"):
                        r[key][f"null_shift_{sh}"] = null_fraction(X, Y, w0, d, "b" if sh == "other" else "a", trials,
                                                                    f"{seed}|{run_id}|{a}-{b}|{key}|{sh}|{mode}")
                ep2 = episodes([A, B])
                r["episodes_k2"] = {"count": len(ep2), "total_us": sum(t - s for s, t in ep2) / 1000.0}
                row[mode] = r
            res["pairs"].append(row)
    if len(cpus) == 3:
        emax = max(e.values())
        for mode, ex in (("unexpanded", 0), ("expanded", emax)):
            L = [clip(expand(clipped[c], ex), w0, w1) for c in cpus]
            ep3 = episodes(L)
            res["k3"][mode] = {"e_ns": ex, "count": len(ep3), "total_us": sum(t - s for s, t in ep3) / 1000.0}
    return res


def host_analysis(hdir):
    meta = read_kv(os.path.join(hdir, "meta.txt"))
    rows = read_csv(os.path.join(hdir, "host.csv"))
    events = read_csv(os.path.join(hdir, "events.csv"))
    hz = os.sysconf("SC_CLK_TCK")
    samples = [r for r in rows if r["kind"] == "sample"]
    t_first, t_last = int(samples[0]["t_ns"]), int(samples[-1]["t_ns"])
    span = (t_last - t_first) / 1e9
    ivs = sorted(int(r["interval_ns"]) / 1e6 for r in samples if r["interval_ns"])
    own = [int(r["own_cpu_ns"]) for r in samples if r["own_cpu_ns"]]
    th = {}
    for r in rows:
        if r["kind"] != "thread":
            continue
        th.setdefault((r["tid"], r["start_time"]), []).append(r)
    threads = []
    qemu_rt_by_cpu = {}
    qemu_rt_total = 0
    for (tid, st), rs in sorted(th.items(), key=lambda x: int(x[0][0])):
        rs = [r for r in rs if r["run_time_ns"] and r["run_delay_ns"] and r["nonvol_cs"]]
        if len(rs) < 2:
            continue
        t0, t1 = int(rs[0]["t_ns"]), int(rs[-1]["t_ns"])
        sec = max((t1 - t0) / 1e9, 1e-9)
        rt = int(rs[-1]["run_time_ns"]) - int(rs[0]["run_time_ns"])
        rd = int(rs[-1]["run_delay_ns"]) - int(rs[0]["run_delay_ns"])
        nv = int(rs[-1]["nonvol_cs"]) - int(rs[0]["nonvol_cs"])
        vo = int(rs[-1]["vol_cs"]) - int(rs[0]["vol_cs"])
        cpus_seen = [r["last_cpu"] for r in rs if r["last_cpu"] != ""]
        mig = sum(1 for x, y in zip(cpus_seen, cpus_seen[1:]) if x != y)
        rd_per_sample = sorted((int(b["run_delay_ns"]) - int(a["run_delay_ns"])) / 1e6 for a, b in zip(rs, rs[1:]))
        for a, b in zip(rs, rs[1:]):
            d = int(b["run_time_ns"]) - int(a["run_time_ns"])
            qemu_rt_by_cpu[b["last_cpu"]] = qemu_rt_by_cpu.get(b["last_cpu"], 0) + d
            qemu_rt_total += d
        threads.append({"tid": int(tid), "start_time": st, "comm": rs[0]["comm"], "seconds": round(sec, 3),
                        "cpu_util": rt / 1e9 / sec, "run_delay_ms_per_s": rd / 1e6 / sec, "nonvol_cs_per_s": nv / sec,
                        "vol_cs_per_s": vo / sec, "migrations_between_samples": mig,
                        "host_cpus_seen": sorted(set(int(c) for c in cpus_seen)),
                        "run_delay_ms_per_100ms_sample": {"p50": nearest_rank(rd_per_sample, 50), "p99": nearest_rank(rd_per_sample, 99),
                                                          "max": rd_per_sample[-1] if rd_per_sample else None}})
    top = sorted(threads, key=lambda t: -t["cpu_util"])[:4]
    for t in threads:
        t["likely_vcpu_thread"] = t in top
    cpus = {}
    for r in rows:
        if r["kind"] != "cpu":
            continue
        c = cpus.setdefault(r["cpu"], {"busy": 0, "irq": 0, "softirq": 0, "steal": 0, "idle": 0, "n": 0, "freq": []})
        if r["user"] != "":
            c["busy"] += sum(int(r[k]) for k in ("user", "nice", "system", "irq", "softirq", "steal"))
            c["irq"] += int(r["irq"]); c["softirq"] += int(r["softirq"]); c["steal"] += int(r["steal"]); c["idle"] += int(r["idle"])
            c["n"] += 1
        if r["freq_khz"]:
            c["freq"].append(int(r["freq_khz"]))
    percpu = {}
    for k, c in sorted(cpus.items(), key=lambda x: int(x[0])):
        busy_s = c["busy"] / hz
        q = qemu_rt_by_cpu.get(k, 0) / 1e9
        percpu[k] = {"busy_s_per_s": busy_s / span, "qemu_runtime_s_per_s_by_last_cpu": q / span,
                     "non_qemu_busy_s_per_s_approx": (busy_s - q) / span,
                     "irq_ticks_per_s": c["irq"] / span, "softirq_ticks_per_s": c["softirq"] / span, "steal_ticks_per_s": c["steal"] / span,
                     "freq_khz_min": min(c["freq"]) if c["freq"] else None, "freq_khz_max": max(c["freq"]) if c["freq"] else None}
    watched = [c for c in meta.get("watched_cpus", "").split(",") if c]
    busy_w = sum(cpus[c]["busy"] for c in watched if c in cpus) / hz
    ev_counts = {}
    for e in events:
        ev_counts[e["event"]] = ev_counts.get(e["event"], 0) + 1
    return {"meta": {k: meta.get(k) for k in ("sampler_cpus", "affinity_readback", "samples", "expected_samples_over_actual_duration",
                                               "coverage", "missed_intervals", "skipped_slots", "read_errors", "own_cpu_ms_per_s", "stopped_by_signal")},
            "span_s": span, "user_hz": hz,
            "interval_ms": {"p50": nearest_rank(ivs, 50), "p99": nearest_rank(ivs, 99), "max": ivs[-1] if ivs else None},
            "own_cpu_ms_per_sample": {"p50": nearest_rank(sorted(x / 1e6 for x in own), 50), "max": max(own) / 1e6 if own else None},
            "threads": threads, "events": ev_counts,
            "event_list": [e for e in events if e["event"] != "appeared" or int(e["t_ns"]) > t_first],
            "per_cpu": percpu,
            "watched_busy_minus_all_qemu_s_per_s": (busy_w - qemu_rt_total / 1e9) / span}


def harness_analysis(d):
    lka = read_csv(os.path.join(d, "lka_steer.csv"))
    gw = read_csv(os.path.join(d, "actuator_gw.csv"))
    lat = [int(r["ts_us"]) - int(r["release_us"]) for r in lka]
    work = [int(r["compute_us"]) - (int(r["ts_us"]) - int(r["release_us"])) for r in lka]
    e2e = [int(r["e2e_us"]) for r in gw if r["fresh"] == "1"]
    late = sum(1 for r in gw if r["late"] == "1")
    warn = int(gw[-1]["warn"]) if gw and "warn" in gw[-1] else None
    return {"lka_rows": len(lka), "gw_rows": len(gw), "wake_lateness_us": stats(lat), "e2e_us": stats(e2e),
            "work_part_us": stats(work, (50, 99)), "late": late, "warnings": sum(1 for r in gw if int(r["e2e_us"] or 0) > 3000 and r["fresh"] == "1"),
            "gw_warn_column_last": warn}


def calprobe_analysis(gdir):
    out = {}
    for f in sorted(glob.glob(os.path.join(gdir, "*_calprobe_*.csv"))):
        if f.endswith("_exec.csv"):
            continue
        name = f.rsplit("_calprobe_", 1)[1][:-4]
        hdr = {}
        rows = []
        with open(f) as fh:
            lines = [l for l in fh]
        for l in lines:
            if l.startswith("# ") and "=" in l:
                k, v = l[2:].rstrip("\n").split("=", 1)
                hdr[k] = v
        rows = list(csv.DictReader([l for l in lines if not l.startswith("#")]))
        ex = {}
        for r in read_csv(f[:-4] + "_exec.csv"):
            ex.setdefault(int(r["rep"]), []).append(int(r["exec_us"]))
        reps = []
        for r in rows:
            k = int(r["rep"])
            e = sorted(ex.get(k, []))
            reps.append({"rep": k, "start_ns": int(r["start_ns"]), "end_ns": int(r["end_ns"]), "calib_rc": int(r["calib_rc"]),
                         "work_iters": int(r["work_iters"]), "calib_medians_us": [int(r["calib_med0_us"]), int(r["calib_med1_us"]), int(r["calib_med2_us"])],
                         "exec_n": len(e), "exec_p50_us": nearest_rank(e, 50), "exec_max_us": e[-1] if e else None, "exec_min_us": e[0] if e else None})

        def agg(vals):
            v = sorted(x for x in vals if x is not None)
            return {"n": len(v), "median": nearest_rank(v, 50), "p95": nearest_rank(v, 95), "min": v[0] if v else None,
                    "max": v[-1] if v else None, "spread": (v[-1] - v[0]) if v else None,
                    "spread_rel_to_median": ((v[-1] - v[0]) / nearest_rank(v, 50)) if v and nearest_rank(v, 50) else None}
        out[name] = {"header": {k: hdr.get(k) for k in ("placement", "mlockall", "config_sha256", "period_us", "work_us", "reps", "exec_n")},
                     "reps": reps, "work_iters": agg(r["work_iters"] for r in reps), "exec_p50_us": agg(r["exec_p50_us"] for r in reps),
                     "exec_max_us": agg(r["exec_max_us"] for r in reps), "calib_final_round_median_us": agg(r["calib_medians_us"][2] for r in reps),
                     "ns_per_iter_at_exec_p50": agg((r["exec_p50_us"] * 1000.0 / r["work_iters"]) if r["work_iters"] else None for r in reps)}
    return out


def validity(meta, scenario, cfg, hic, host, harness, cal):
    tol = float(cfg["runs"]["duration_tolerance_s"])
    req = float(meta.get("requested_duration_s", 0))
    v = {"timing_before": meta.get("timing_before") == "TIMING-READY", "timing_after": meta.get("timing_after") == "TIMING-READY",
         "run_exit_0": meta.get("run_exit") == "0", "target_clean": meta.get("target_clean") == "yes" and meta.get("target_files_left") == "no",
         "no_fetch_mismatch": "fetch_mismatch" not in meta}
    if scenario == "H0":
        v["duration"] = abs(float(meta.get("wall_s", -1)) - req) <= tol
    if scenario in ("H1", "H2"):
        want = len(cfg["hiccup"]["h1_cpus" if scenario == "H1" else "h2_cpus"])
        v["all_detectors"] = len(hic) == want
        v["duration"] = bool(hic) and all(abs(h["duration_s"] - req) <= tol for h in hic)
        v["no_drops_timebase_valid"] = bool(hic) and all(h["drops"] == 0 and h["timebase_valid"] == 1 for h in hic)
    if scenario in ("H3s", "H3n"):
        n = int(req * 1000000 / 10000)
        v["duration"] = harness is not None and harness["lka_rows"] == n and harness["gw_rows"] == n
    if scenario == "CAL":
        reps, exn = int(cfg["calprobe"]["reps"]), int(cfg["calprobe"]["exec_n"])
        v["calprobe_complete"] = cal is not None and set(cal) == {"C-idle", "C-load"} and all(
            len(c["reps"]) == reps and all(r["calib_rc"] == 0 and r["exec_n"] == exn for r in c["reps"]) for c in cal.values())
        v["load_spinners_no_drops_timebase_valid"] = bool(hic) and all(h["drops"] == 0 and h["timebase_valid"] == 1 for h in hic)
    if scenario != "H3n":
        cov = float(host["meta"]["coverage"]) if host and host["meta"].get("coverage") else 0.0
        v["sampler_coverage"] = cov >= float(cfg["sampler"]["min_coverage"])
    v["valid"] = all(v.values())
    return v


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--raw", default="results/raw/a8b")
    ap.add_argument("--a8-raw", default="results/raw/a8")
    ap.add_argument("--a8-ra-runs", default="a8-RA-20261203T024202,a8-RA-20261203T024315,a8-RA-20261203T024428")
    ap.add_argument("--config", default="config/diag.json")
    ap.add_argument("--out", default="results/qnx/a8b")
    ap.add_argument("--exclude", default="", help="comma-separated run ids excluded (reported, not analysed)")
    a = ap.parse_args(argv)
    os.chdir(REPO)
    cfg = json.load(open(a.config))
    seed, trials, bins = cfg["analysis"]["null_seed"], int(cfg["analysis"]["null_trials"]), cfg["analysis"]["gap_bins_us"]
    excl = [x for x in a.exclude.split(",") if x]
    runs = []
    inputs = {}
    for d in sorted(glob.glob(os.path.join(a.raw, "a8b-*"))):
        rid = os.path.basename(d)
        if rid in excl:
            continue
        meta = read_kv(os.path.join(d, "meta.txt"))
        sc = meta.get("scenario")
        for f in sorted(glob.glob(os.path.join(d, "**", "*"), recursive=True)):
            if os.path.isfile(f):
                inputs[os.path.relpath(f, REPO)] = sha256(f)
        hic_files = sorted(glob.glob(os.path.join(d, "guest", "*_hiccup_cpu*.csv")))
        procs = []
        hic = []
        for f in hic_files:
            hdr, gaps = read_hiccup(f)
            hic.append(hiccup_summary(hdr, gaps, bins))
            procs.append({"cpu": int(hdr["cpu"]), "hdr": hdr, "gaps": gaps})
        host = host_analysis(os.path.join(d, "host")) if os.path.exists(os.path.join(d, "host", "host.csv")) else None
        harness = harness_analysis(os.path.join(d, "harness")) if os.path.exists(os.path.join(d, "harness", "lka_steer.csv")) else None
        cal = calprobe_analysis(os.path.join(d, "guest")) if sc == "CAL" else None
        ov = overlap_analysis(procs, rid, seed, trials) if sc == "H2" and len(procs) == 3 else None
        runs.append({"run_id": rid, "scenario": sc, "meta": meta, "hiccup": hic, "host": host, "harness": harness, "calprobe": cal,
                     "overlap": ov, "validity": validity(meta, sc, cfg, hic, host, harness, cal)})
    a8 = {}
    for rid in [x for x in a.a8_ra_runs.split(",") if x]:
        d = os.path.join(a.a8_raw, rid)
        for f in ("lka_steer.csv", "actuator_gw.csv"):
            inputs[os.path.relpath(os.path.join(d, f), REPO)] = sha256(os.path.join(d, f))
        a8[rid] = harness_analysis(d)
    out = {"generated_by": "scripts/analyze-noise.py", "config": a.config, "config_sha256": sha256(a.config),
           "null_model": {"seed": seed, "trials": trials, "rule": "time shift modulo D of one CPU's intervals, split at the window end; per-trial generator seeded with '<seed>|<run>|<pair>|<dir>|<shifted>|<mode>'"},
           "percentiles": "nearest-rank", "excluded": excl, "runs": runs, "a8_ra": a8, "inputs_sha256": inputs}
    os.makedirs(a.out, exist_ok=True)
    with open(os.path.join(a.out, "summary.json"), "w") as f:
        json.dump(out, f, indent=1, sort_keys=True, default=str)
    with open(os.path.join(a.out, "summary.md"), "w") as f:
        f.write(render_md(out, cfg))
    print(f"wrote {a.out}/summary.json and summary.md ({len(runs)} runs; invalid: {[r['run_id'] for r in runs if not r['validity']['valid']]})")
    return 0


def f1(x, n=1):
    return "—" if x is None else (f"{x:.{n}f}" if isinstance(x, float) else str(x))


def render_md(o, cfg):
    L = ["# A8b baseline-noise investigation (measurement only)", "",
         f"Generated by `scripts/analyze-noise.py` from `results/raw/a8b/<run_id>/` and `results/raw/a8/` (both ignored by git; sha256 of every input in `summary.json`). "
         "Guest numbers are E-Q (QNX 8.0.5 guest under QEMU/KVM), host numbers E-H. Percentiles nearest-rank. "
         f"Null model: {o['null_model']['trials']} trials, seed {o['null_model']['seed']} ({o['null_model']['rule']}).", ""]
    L += ["## Run validity", "", "| run | scenario | valid | failed checks |", "|---|---|---|---|"]
    for r in o["runs"]:
        bad = [k for k, v in r["validity"].items() if k != "valid" and not v]
        L.append(f"| `{r['run_id']}` | {r['scenario']} | {'yes' if r['validity']['valid'] else 'NO'} | {', '.join(bad) or '—'} |")
    if o["excluded"]:
        L += ["", "Excluded: " + ", ".join(f"`{x}`" for x in o["excluded"])]
    L += ["", "## Hiccup detectors (gaps between consecutive ClockCycles() reads > threshold)", "",
          "| run | sc | cpu | dur s | gaps >50 µs | >100 | >500 | >1000 | >2000 | p50 µs | p99 µs | max µs | iter min/median ns | anchor e ns | timebase rel err | drops |",
          "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for r in o["runs"]:
        for h in r["hiccup"]:
            L.append(f"| `{r['run_id']}` | {r['scenario']} | {h['cpu']} | {h['duration_s']:.3f} | {h['gaps']} | {h['gaps_gt_100us']} | {h['gaps_gt_500us']} | "
                     f"{h['gaps_gt_1000us']} | {h['gaps_gt_2000us']} | {f1(h['p50_gap_us'])} | {f1(h['p99_gap_us'])} | {f1(h['max_gap_us'])} | "
                     f"{h['iter_min_ns']}/{h['iter_median_ns']} | {h['anchor_err_ns']} | {h['timebase_rel_err']:.2e} | {h['drops']} |")
    L += ["", "## Cross-CPU overlap (H-2)", "",
          "Overlap: max(start) < min(end). Expanded: both lists of a pair widened by e_pair = max(e_a, e_b); k=3 uses the largest e of the three. "
          "Null: one CPU's gaps shifted in time by u ~ U[0, D) modulo D; `shift other` = the second CPU shifted, `shift self` = the first.", ""]
    for r in o["runs"]:
        ov = r["overlap"]
        if not ov:
            continue
        L += [f"### `{r['run_id']}` (window D = {ov['D_s']:.3f} s; e per CPU ns: {ov['e_ns']})", "",
              "| pair | mode | e_pair ns | direction | gaps | overlapping | fraction | null mean (shift other) | null p95 (shift other) | null mean (shift self) | null p95 (shift self) |",
              "|---|---|---|---|---|---|---|---|---|---|---|"]
        for p in ov["pairs"]:
            for mode in ("unexpanded", "expanded"):
                for k, v in p[mode].items():
                    if k == "episodes_k2":
                        continue
                    no, ns = v["null_shift_other"], v["null_shift_self"]
                    L.append(f"| {p['pair']} | {mode} | {p['e_pair_ns'] if mode == 'expanded' else 0} | {k} | {v['gaps']} | {v['overlapping']} | {f1(v['fraction'], 4)} | "
                             f"{f1(no['mean'], 4)} | {f1(no['p95'], 4)} | {f1(ns['mean'], 4)} | {f1(ns['p95'], 4)} |")
        L += ["", "| episodes | mode | e ns | count | total µs |", "|---|---|---|---|---|"]
        for p in ov["pairs"]:
            for mode in ("unexpanded", "expanded"):
                L.append(f"| k=2 pair {p['pair']} | {mode} | {p['e_pair_ns'] if mode == 'expanded' else 0} | {p[mode]['episodes_k2']['count']} | {p[mode]['episodes_k2']['total_us']:.1f} |")
        for mode in ("unexpanded", "expanded"):
            k3 = ov["k3"].get(mode)
            if k3:
                L.append(f"| k=3 (1,2,3) | {mode} | {k3['e_ns']} | {k3['count']} | {k3['total_us']:.1f} |")
        L.append("")
    L += ["## Host: QEMU threads (E-H)", "",
          "run_delay = time runnable but waiting for a host CPU (schedstat). `vCPU?` marks the four threads with the most CPU time (inference: the vCPU threads; QEMU here does not name its threads). "
          "Migrations are counted between 100 ms samples only (a lower bound).", "",
          "| run | sc | tid | vCPU? | cpu util | run_delay ms/s | run_delay per 100 ms p99 / max ms | nonvol cs/s | vol cs/s | migrations | host CPUs seen |",
          "|---|---|---|---|---|---|---|---|---|---|---|"]
    for r in o["runs"]:
        h = r["host"]
        if not h:
            continue
        for t in h["threads"]:
            if t["cpu_util"] < 0.001 and not t["likely_vcpu_thread"]:
                continue
            rd = t["run_delay_ms_per_100ms_sample"]
            L.append(f"| `{r['run_id']}` | {r['scenario']} | {t['tid']} | {'yes' if t['likely_vcpu_thread'] else ''} | {t['cpu_util']:.3f} | {t['run_delay_ms_per_s']:.3f} | "
                     f"{f1(rd['p99'], 3)} / {f1(rd['max'], 3)} | {t['nonvol_cs_per_s']:.1f} | {t['vol_cs_per_s']:.1f} | {t['migrations_between_samples']} | {t['host_cpus_seen']} |")
    L += ["", "| run | sc | thread events | sampler CPUs | coverage | missed | interval p50/p99/max ms | sampler CPU ms/s | watched busy − all QEMU s/s |", "|---|---|---|---|---|---|---|---|---|"]
    for r in o["runs"]:
        h = r["host"]
        if not h:
            continue
        m = h["meta"]
        L.append(f"| `{r['run_id']}` | {r['scenario']} | {h['events']} | {m['affinity_readback']} | {m['coverage']} | {m['missed_intervals']} | "
                 f"{f1(h['interval_ms']['p50'], 2)}/{f1(h['interval_ms']['p99'], 2)}/{f1(h['interval_ms']['max'], 2)} | {m['own_cpu_ms_per_s']} | {h['watched_busy_minus_all_qemu_s_per_s']:.4f} |")
    L += ["", "| run | sc | host CPU | busy s/s | QEMU s/s (by last CPU) | non-QEMU busy s/s (approx.) | irq/softirq/steal ticks/s | freq kHz min–max |", "|---|---|---|---|---|---|---|---|"]
    for r in o["runs"]:
        h = r["host"]
        if not h:
            continue
        for c, v in h["per_cpu"].items():
            L.append(f"| `{r['run_id']}` | {r['scenario']} | {c} | {v['busy_s_per_s']:.3f} | {v['qemu_runtime_s_per_s_by_last_cpu']:.3f} | {v['non_qemu_busy_s_per_s_approx']:.3f} | "
                     f"{v['irq_ticks_per_s']:.2f}/{v['softirq_ticks_per_s']:.2f}/{v['steal_ticks_per_s']:.2f} | {f1(v['freq_khz_min'])}–{f1(v['freq_khz_max'])} |")
    L += ["", "## Harness baseline: H-3s (with sampler) vs H-3n (without) vs A8 R-A (E-Q)", "",
          f"Same committed binaries and config (`scripts/run-harness.sh RA 60`). No warm-up cycles discarded (as in A8). Gate reference: C0 pinned max {cfg['analysis']['gate_c0_pinned_max_ms']} ms [GATE].", "",
          "| run | set | wake lateness p50/p99/p99.9/max µs | e2e p50/p99/p99.9/max µs | warnings (e2e > 3000) | LATE | work part p50 µs |", "|---|---|---|---|---|---|---|"]

    def hrow(name, setn, h):
        w, e = h["wake_lateness_us"], h["e2e_us"]
        return (f"| `{name}` | {setn} | {w['p50']}/{w['p99']}/{w['p99.9']}/{w['max']} | {e['p50']}/{e['p99']}/{e['p99.9']}/{e['max']} | {h['warnings']} | {h['late']} | {h['work_part_us']['p50']} |")
    for r in o["runs"]:
        if r["harness"]:
            L.append(hrow(r["meta"].get("harness_run_id", r["run_id"]) + f" ({r['run_id']})", r["scenario"], r["harness"]))
    for k, h in o["a8_ra"].items():
        L.append(hrow(k, "A8 R-A", h))
    L += ["", "## Calibration repeatability (CAL; E-Q)", ""]
    for r in o["runs"]:
        if not r["calprobe"]:
            continue
        for setn, c in r["calprobe"].items():
            L += [f"### `{r['run_id']}` {setn} ({c['header']['placement']})", "",
                  "| rep | work_iters | calib round medians µs | exec p50 µs | exec max µs | exec min µs |", "|---|---|---|---|---|---|"]
            for x in c["reps"]:
                L.append(f"| {x['rep']} | {x['work_iters']} | {x['calib_medians_us']} | {x['exec_p50_us']} | {x['exec_max_us']} | {x['exec_min_us']} |")
            L += ["", "| quantity | n | median | p95 | min | max | spread | spread/median |", "|---|---|---|---|---|---|---|---|"]
            for q in ("work_iters", "calib_final_round_median_us", "exec_p50_us", "exec_max_us", "ns_per_iter_at_exec_p50"):
                v = c[q]
                L.append(f"| {q} | {v['n']} | {f1(v['median'], 4)} | {f1(v['p95'], 4)} | {f1(v['min'], 4)} | {f1(v['max'], 4)} | {f1(v['spread'], 4)} | {f1(v['spread_rel_to_median'], 4)} |")
            L.append("")
    return "\n".join(L) + "\n"


if __name__ == "__main__":
    sys.exit(main())
