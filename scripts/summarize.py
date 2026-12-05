#!/usr/bin/env python3
"""scripts/summarize.py: plan §10.2 summaries of C0-C3 / R0 trials from raw files only (A13 Task 6; P-A12-1).

  scripts/summarize.py --warn-us N [--deadline-us 5000] [--period-us 10000] [--warmup 200] [--measured 6000]
                       [--bootstrap-b 10000] [--seed 1] [--out-md F] [--out-json F] [--d4 GROUP_ON GROUP_OFF] DIR...

Every DIR is searched (recursively) for trial directories: a directory with trial.json (written by
scripts/run-conditions.sh) and the raw CSVs ballast_run_<run_id>_{lka_steer,actuator_gw,mirror_ctl}.csv and
ballast_run_<run_id>_vehicle_plant.meta. Trials are grouped by trial.json "group" (the condition, e.g. C0, or C0:on).
A trial with "valid": false is excluded and listed with its reason.

Per trial (measured window = lka cycles warmup .. warmup+measured-1; warm-up and tail cycles never counted):
  cycles (denominator), misses = gw LATE rows + measured cycles without a verdict row (reported apart),
  warnings = FRESH and e2e_us > --warn-us (equality is not a warning; recomputed, the gw's own column is not used),
  e2e over ALL cycles (mean over finite values, p50, p95, p99, max; a LATE cycle without a command has no e2e
  value and is CENSORED at +inf, i.e. "> deadline"), a fresh-only secondary line, period jitter (max |delta ts_us -
  period|), wake latency (ts_us - release_us) p50/p99/max, mirror_ctl over the same time window (response_us
  stats, its own late/warn columns), plant skipped_wakes (from the plant .meta). p99.9 is not reported per trial.
Pooled per group: p50, p95, p99, p99.9, max, each with its n, plus a histogram (100 us bins); misses and warnings
  with their denominators. Percentiles are nearest-rank.
Uncertainty: the trial is the unit. With fewer than 30 valid trials in any group the report is labelled PILOT and
  NO interval is computed (P-A12-1). Otherwise a trial-level cluster bootstrap (--bootstrap-b resamples, 95 %,
  percentile method) is computed for the pooled p50/p95/p99/p99.9 and the miss rate.
Table: C0 -> C1 -> C2 -> C3 (+ R0-cpu3) side by side; R0-cpu1 is the same configuration as C2 (reused, not re-run).
--d4 ON OFF: D-4 telemetry rule (PROMPT 20): ON is kept iff, for plant skipped_wakes, misses and warnings, the
  largest ON trial value is <= the largest OFF trial value (within the OFF run-to-run spread or better).
Exit: 0 ok; 1 no valid trial or a raw-data error (DataError); 2 usage. Evidence class: whatever the raw files are
(E-Q for QNX runs); this script measures nothing."""
import argparse, csv, json, math, os, random, sys

ORDER = ["C0", "C1", "C2", "C3", "R0-cpu3"]
FULL_SCALE_TRIALS = 30
HIST_BIN_US = 100


class DataError(Exception):
    pass


def nearest_rank(sorted_vals, p):
    """Nearest-rank percentile of an ascending list (p in [0, 1]); None for an empty list."""
    n = len(sorted_vals)
    if n == 0:
        return None
    k = max(1, math.ceil(p * n))
    return sorted_vals[min(k, n) - 1]


def fmt_us(v, deadline_us):
    if v is None:
        return "n/a"
    if v == math.inf:
        return f"> {deadline_us} (censored)"
    if isinstance(v, float) and not v.is_integer():
        return f"{v:.1f}"
    return str(int(v))


def _csv(path):
    with open(path, newline="") as f:
        return list(csv.DictReader(f))


def _meta(path):
    out = {}
    if os.path.exists(path):
        for line in open(path):
            if "=" in line:
                k, v = line.rstrip("\n").split("=", 1)
                out[k] = v
    return out


def find_trials(dirs):
    found = []
    for d in dirs:
        for root, _subdirs, files in os.walk(d):
            if "trial.json" in files:
                found.append(root)
    return sorted(found)


def load_trial(d):
    meta = json.load(open(os.path.join(d, "trial.json")))
    run = meta["run_id"]
    p = lambda s: os.path.join(d, f"ballast_run_{run}_{s}")
    t = {"dir": d, "meta": meta, "lka": [], "gw": [], "mirror": [], "plant_meta": {}}
    if meta.get("valid", True):
        for k, f in (("lka", "lka_steer.csv"), ("gw", "actuator_gw.csv"), ("mirror", "mirror_ctl.csv")):
            if not os.path.exists(p(f)):
                raise DataError(f"{d}: missing {os.path.basename(p(f))}")
            t[k] = _csv(p(f))
        t["plant_meta"] = _meta(p("vehicle_plant.meta"))
    return t


def _window(warmup, measured):
    return warmup, warmup + measured


def _gw_by_cycle(t):
    by = {}
    for r in t["gw"]:
        c = int(r["cycle"])
        if c in by:
            raise DataError(f"{t['dir']}: two verdict rows for cycle {c}")
        by[c] = r
    return by


def window_e2e(t, warmup=200, measured=6000):
    """All-cycles e2e values of the measured window (+inf for a cycle with no command value)."""
    lo, hi = _window(warmup, measured)
    gw = _gw_by_cycle(t)
    out = []
    for r in t["lka"]:
        c = int(r["cycle"])
        if lo <= c < hi:
            g = gw.get(c)
            e = int(g["e2e_us"]) if g is not None else -1
            out.append(e if e >= 0 else math.inf)
    return out


def _stats(vals):
    s = sorted(vals)
    fin = [v for v in s if v != math.inf]
    return {"n": len(s), "censored": len(s) - len(fin), "mean": (sum(fin) / len(fin)) if fin else None, "mean_over": len(fin),
            "p50": nearest_rank(s, 0.50), "p95": nearest_rank(s, 0.95), "p99": nearest_rank(s, 0.99), "max": s[-1] if s else None}


def trial_metrics(t, warn_us, warmup=200, measured=6000, deadline_us=5000, period_us=10000):
    lo, hi = _window(warmup, measured)
    gw = _gw_by_cycle(t)
    lka = sorted((r for r in t["lka"] if lo <= int(r["cycle"]) < hi), key=lambda r: int(r["cycle"]))
    cyc = [int(r["cycle"]) for r in lka]
    if len(set(cyc)) != len(cyc):
        raise DataError(f"{t['dir']}: duplicate lka cycle rows")
    all_v, fresh_v = [], []
    late = missing = warnings = 0
    for c in cyc:
        g = gw.get(c)
        if g is None:
            missing += 1; all_v.append(math.inf); continue
        e, fresh = int(g["e2e_us"]), int(g["fresh"])
        late += int(g["late"])
        all_v.append(e if e >= 0 else math.inf)
        if fresh:
            fresh_v.append(e)
            if e > warn_us:
                warnings += 1
    ts = [int(r["ts_us"]) for r in lka]
    rel = [int(r["release_us"]) for r in lka]
    jit = [abs((ts[i] - ts[i - 1]) - period_us * (cyc[i] - cyc[i - 1])) for i in range(1, len(ts))]
    wake = sorted(ts[i] - rel[i] for i in range(len(ts)))
    m_lo = rel[0] if rel else 0
    m_hi = (rel[-1] + period_us) if rel else 0
    mir = [r for r in t["mirror"] if m_lo <= int(r["release_us"]) < m_hi]
    mresp = [int(r["response_us"]) for r in mir]
    ms = _stats(mresp)
    ms.update({"late": sum(int(r["late"]) for r in mir), "warn": sum(int(r["warn"]) for r in mir)})
    n = len(cyc)
    sk = t["plant_meta"].get("skipped_wakes")
    return {"trial_id": t["meta"]["trial_id"], "group": t["meta"].get("group", t["meta"]["condition"]), "cycles": n, "complete": n == measured,
            "misses": late + missing, "late": late, "missing_verdicts": missing, "miss_rate": (late + missing) / n if n else None,
            "warnings": warnings, "warn_us": warn_us, "e2e_all": _stats(all_v), "e2e_fresh": _stats(fresh_v),
            "jitter_max_abs_us": max(jit) if jit else None, "wake_p50_us": nearest_rank(wake, 0.5), "wake_p99_us": nearest_rank(wake, 0.99),
            "wake_max_us": wake[-1] if wake else None, "mirror": ms, "plant_skipped_wakes": int(sk) if sk is not None else None,
            "_all": all_v, "_fresh": fresh_v, "_mirror": mresp}


def _pct(vals, p):
    s = sorted(vals)
    return {"value": nearest_rank(s, p), "n": len(s)}


def _pooled(vals):
    return {"n": len(vals), "p50": _pct(vals, 0.50), "p95": _pct(vals, 0.95), "p99": _pct(vals, 0.99), "p999": _pct(vals, 0.999),
            "max": {"value": max(vals) if vals else None, "n": len(vals)}}


def histogram(vals, bin_us=HIST_BIN_US):
    fin = [v for v in vals if v != math.inf]
    top = int(max(fin) // bin_us) + 1 if fin else 0
    counts = [0] * top
    for v in fin:
        counts[int(v // bin_us)] += 1
    return {"bin_us": bin_us, "counts": counts, "censored": len(vals) - len(fin)}


def cluster_bootstrap(units, stat, B=10000, seed=1, alpha=0.05):
    """Trial-level (cluster) bootstrap: each resample draws len(units) whole trials with replacement; percentile CI."""
    rng = random.Random(seed)
    k = len(units)
    vals = []
    for _ in range(B):
        vals.append(stat([units[rng.randrange(k)] for _ in range(k)]))
    vals = sorted(vals)
    lo = vals[max(0, math.floor(alpha / 2 * B))]
    hi = vals[min(B - 1, math.ceil((1 - alpha / 2) * B) - 1)]
    return lo, hi


def summarize(trial_dirs, warn_us, warmup=200, measured=6000, deadline_us=5000, period_us=10000, bootstrap_b=10000, seed=1):
    groups, invalid, per_trial = {}, [], []
    for d in trial_dirs:
        t = load_trial(d)
        if not t["meta"].get("valid", True):
            invalid.append({"trial_id": t["meta"]["trial_id"], "reason": t["meta"].get("invalid_reason")})
            continue
        m = trial_metrics(t, warn_us, warmup, measured, deadline_us, period_us)
        per_trial.append(m)
        groups.setdefault(m["group"], []).append(m)
    if not per_trial:
        raise DataError("no valid trial")
    label = "FULL" if min(len(v) for v in groups.values()) >= FULL_SCALE_TRIALS else "PILOT"
    out = {}
    for g, ms in groups.items():
        allv = [x for m in ms for x in m["_all"]]
        fr = [x for m in ms for x in m["_fresh"]]
        mir = [x for m in ms for x in m["_mirror"]]
        cyc = sum(m["cycles"] for m in ms)
        e = {"trials": len(ms), "cycles": cyc, "misses": sum(m["misses"] for m in ms), "late": sum(m["late"] for m in ms),
             "missing_verdicts": sum(m["missing_verdicts"] for m in ms), "warnings": sum(m["warnings"] for m in ms),
             "pooled_all": _pooled(allv), "pooled_fresh": _pooled(fr), "histogram": histogram(allv), "censored": allv.count(math.inf),
             "mirror": {"pooled": _pooled(mir), "late": sum(m["mirror"]["late"] for m in ms), "warn": sum(m["mirror"]["warn"] for m in ms),
                        "cycles": len(mir)},
             "skipped_wakes": [m["plant_skipped_wakes"] for m in ms], "interval": None}
        if label == "FULL":
            units = [m["_all"] for m in ms]
            iv = {}
            for name, p in (("p50", 0.5), ("p95", 0.95), ("p99", 0.99), ("p999", 0.999)):
                iv[name] = cluster_bootstrap(units, lambda tr, p=p: nearest_rank(sorted(x for u in tr for x in u), p), B=bootstrap_b, seed=seed)
            mu = [(m["misses"], m["cycles"]) for m in ms]
            iv["miss_rate"] = cluster_bootstrap(mu, lambda tr: sum(a for a, _ in tr) / sum(b for _, b in tr), B=bootstrap_b, seed=seed)
            e["interval"] = iv
        out[g] = e
    for m in per_trial:
        for k in ("_all", "_fresh", "_mirror"):
            m.pop(k)
    table = [{"group": g, **out[g]} for g in ORDER if g in out] + [{"group": g, **out[g]} for g in sorted(out) if g not in ORDER]
    return {"label": label, "warn_us": warn_us, "deadline_us": deadline_us, "warmup": warmup, "measured": measured,
            "groups": out, "table": table, "trials": per_trial, "invalid": invalid}


def d4_decision(rep, on, off):
    tr = {g: [m for m in rep["trials"] if m["group"] == g] for g in (on, off)}
    res, worse = {}, []
    for k in ("plant_skipped_wakes", "misses", "warnings"):
        a = [m[k] for m in tr[on]]; b = [m[k] for m in tr[off]]
        if None in a or None in b or not a or not b:
            raise DataError(f"D-4: {k} missing in a trial")
        res[k] = {"on": a, "off": b, "on_max": max(a), "off_max": max(b), "off_min": min(b)}
        if max(a) > max(b):
            worse.append(k)
    return {"decision": "OFF" if worse else "ON", "worse": worse, "metrics": res,
            "rule": "ON kept iff max(ON) <= max(OFF) for plant_skipped_wakes, misses and warnings"}


def render_md(rep):
    D = rep["deadline_us"]
    f = lambda v: fmt_us(v, D)
    L = [f"Label: **{rep['label']}**" + (" (fewer than 30 trials per condition: no confidence interval is reported, P-A12-1)"
                                         if rep["label"] == "PILOT" else " (trial-level cluster bootstrap, 95 % interval)"),
         f"Measured window: lka cycles {rep['warmup']}..{rep['warmup'] + rep['measured'] - 1} per trial; warn threshold "
         f"{rep['warn_us']} us (FRESH and e2e > warn); miss = gw LATE (e2e > {D} us or no command by the deadline) or no verdict row.",
         "R0-cpu1 is the same configuration as C2 (rc2 on CPU 1) and reuses its trials: R0-cpu1 = C2.", "",
         "### Side by side (all cycles; percentiles nearest-rank, each with its n)", "",
         "| group | trials | misses / cycles | warnings / cycles | p50 | p95 | p99 | p99.9 | max | n | censored |",
         "|---|---|---|---|---|---|---|---|---|---|---|"]
    for r in rep["table"]:
        p = r["pooled_all"]
        L.append(f"| {r['group']} | {r['trials']} | {r['misses']} / {r['cycles']} | {r['warnings']} / {r['cycles']} | {f(p['p50']['value'])} | "
                 f"{f(p['p95']['value'])} | {f(p['p99']['value'])} | {f(p['p999']['value'])} | {f(p['max']['value'])} | {p['n']} | {r['censored']} |")
    L += ["", "### Fresh-only secondary line (FRESH cycles only)", "", "| group | n | p50 | p95 | p99 | p99.9 | max |", "|---|---|---|---|---|---|---|"]
    for r in rep["table"]:
        p = r["pooled_fresh"]
        L.append(f"| {r['group']} | {p['n']} | {f(p['p50']['value'])} | {f(p['p95']['value'])} | {f(p['p99']['value'])} | {f(p['p999']['value'])} | {f(p['max']['value'])} |")
    L += ["", "### mirror_ctl over the same window (response_us; its own deadline/warn columns)", "",
          "| group | late / cycles | warn / cycles | p50 | p99 | max | n |", "|---|---|---|---|---|---|---|"]
    for r in rep["table"]:
        m = r["mirror"]; p = m["pooled"]
        L.append(f"| {r['group']} | {m['late']} / {m['cycles']} | {m['warn']} / {m['cycles']} | {fmt_us(p['p50']['value'], 40000)} | "
                 f"{fmt_us(p['p99']['value'], 40000)} | {fmt_us(p['max']['value'], 40000)} | {p['n']} |")
    if rep["label"] == "FULL":
        L += ["", "### 95 % intervals (trial-level cluster bootstrap)", "", "| group | p50 | p95 | p99 | p99.9 | miss rate |", "|---|---|---|---|---|---|"]
        for r in rep["table"]:
            iv = r["interval"]
            L.append(f"| {r['group']} | " + " | ".join(f"[{f(iv[k][0])}, {f(iv[k][1])}]" for k in ("p50", "p95", "p99", "p999"))
                     + f" | [{iv['miss_rate'][0]:.6f}, {iv['miss_rate'][1]:.6f}] |")
    else:
        L += ["", "No confidence interval: PILOT data (P-A12-1); the bootstrap is implemented and unit-tested but not applied."]
    L += ["", "### Per trial", "", "| trial | group | cycles | misses (late + no verdict) | warnings | mean | p50 | p95 | p99 | max | jitter max | wake p50/p99/max | mirror late | plant skipped_wakes |",
          "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for m in rep["trials"]:
        a = m["e2e_all"]
        L.append(f"| {m['trial_id']} | {m['group']} | {m['cycles']}{'' if m['complete'] else ' INCOMPLETE'} | {m['misses']} ({m['late']} + {m['missing_verdicts']}) | "
                 f"{m['warnings']} | {f(a['mean'])} (n={a['mean_over']}) | {f(a['p50'])} | {f(a['p95'])} | {f(a['p99'])} | {f(a['max'])} | "
                 f"{f(m['jitter_max_abs_us'])} | {f(m['wake_p50_us'])}/{f(m['wake_p99_us'])}/{f(m['wake_max_us'])} | {m['mirror']['late']} | {m['plant_skipped_wakes']} |")
    if rep["invalid"]:
        L += ["", "### Excluded (invalid) trials", ""] + [f"- {x['trial_id']}: {x['reason']}" for x in rep["invalid"]]
    L += ["", "### Histograms (all cycles, 100 us bins; censored = no command by the deadline)", ""]
    for r in rep["table"]:
        h = r["histogram"]
        nz = [f"{i * h['bin_us']}-{(i + 1) * h['bin_us'] - 1}: {c}" for i, c in enumerate(h["counts"]) if c]
        L.append(f"- {r['group']}: " + "; ".join(nz) + f"; censored: {h['censored']}")
    return "\n".join(L) + "\n"


def main(argv):
    ap = argparse.ArgumentParser(description="plan 10.2 summaries from raw trial directories")
    ap.add_argument("--warn-us", type=int, required=True)
    ap.add_argument("--deadline-us", type=int, default=5000)
    ap.add_argument("--period-us", type=int, default=10000)
    ap.add_argument("--warmup", type=int, default=200)
    ap.add_argument("--measured", type=int, default=6000)
    ap.add_argument("--bootstrap-b", type=int, default=10000)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--out-md"); ap.add_argument("--out-json")
    ap.add_argument("--d4", nargs=2, metavar=("GROUP_ON", "GROUP_OFF"))
    ap.add_argument("dirs", nargs="+")
    a = ap.parse_args(argv)
    if a.warn_us <= 0 or a.deadline_us <= 0 or a.period_us <= 0 or a.warmup < 0 or a.measured <= 0 or a.bootstrap_b <= 0:
        ap.error("thresholds, period, window and bootstrap count must be positive")
    try:
        rep = summarize(find_trials(a.dirs), a.warn_us, a.warmup, a.measured, a.deadline_us, a.period_us, a.bootstrap_b, a.seed)
        if a.d4:
            rep["d4"] = d4_decision(rep, a.d4[0], a.d4[1])
    except DataError as e:
        print(f"summarize: {e}", file=sys.stderr)
        return 1
    md = render_md(rep)
    if a.d4:
        d = rep["d4"]
        md += "\n### D-4 telemetry decision\n\n" + f"Rule: {d['rule']}. Decision: **{d['decision']}**" + (f" (worse: {', '.join(d['worse'])})" if d["worse"] else "") + "\n\n"
        md += "".join(f"- {k}: ON {v['on']} (max {v['on_max']}); OFF {v['off']} (min {v['off_min']}, max {v['off_max']})\n" for k, v in d["metrics"].items())
    if a.out_md:
        open(a.out_md, "w").write(md)
    if a.out_json:
        json.dump(rep, open(a.out_json, "w"), indent=1, default=lambda o: None)
    sys.stdout.write(md)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
