#!/usr/bin/env python3
"""scripts/analyze-wake.py: A8c idle-wake attribution analysis (Prompt 12 Task 5.4 + Amendment 1 items 4-6), and
(--study a8d) the A8d floor-adjusted analysis of the platform-noise variants (Prompt 13 Task 4; see main_a8d).

Numbers come only from raw data: results/raw/a8c/a8c-W*/ (wakeprobe CSV, meta, host sampler), the A8 R-A lka CSVs
(results/raw/a8/<run>/lka_steer.csv) and the A8b H-3 lka CSVs (results/raw/a8b/<run>/harness/lka_steer.csv, valid
runs per results/qnx/a8b/summary.json). Metric: wake lateness in integer µs = woke - target, the same definition for
wakeprobe (lateness_us) and lka_steer (ts_us - release_us). Datasets, thresholds, intervals, rate ratios and the
classification follow the pre-registered rules in docs/VEHICLE_HARNESS.md §13.1. Host per-vCPU numbers use the
observed mapping (results/qnx/a8c/vcpu-map.json) and are not used in any classification.
Writes results/qnx/a8c/summary.json and summary.md (or --out DIR).
"""
import argparse, csv, glob, hashlib, importlib.util, json, math, os, sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "scripts", "lib"))
import exactci  # noqa: E402

_spec = importlib.util.spec_from_file_location("an", os.path.join(REPO, "scripts", "analyze-noise.py"))
an = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(an)

DATASETS = ["A1s", "A1n", "A2", "A3", "B", "C"]
COMPARISONS = [("B", "A1s", "keep-hot"), ("C", "A1s", "1:1 pinning"), ("A1s", "A1n", "sampler")]
HARNESS = ["A8 R-A", "A8b H-3n", "A8b H-3s"]


def nearest_rank(sorted_vals, p):
    return an.nearest_rank(sorted_vals, p)


def dataset_stats(lat, cfg):
    a = cfg["analysis"]
    s = sorted(lat)
    n = len(s)
    out = {"n": n, "p50": nearest_rank(s, 50), "p99": nearest_rank(s, 99), "p99.9": nearest_rank(s, 99.9), "max": s[-1] if s else None,
           "min": s[0] if s else None, "above": {}, "rate_per_100k": {}, "underpowered": {}}
    for t in a["thresholds_us"]:
        k = sum(1 for x in s if x > t)
        out["above"][str(t)] = k
        out["rate_per_100k"][str(t)] = exactci.rate_per(k, n, 100000, 1 - a["confidence"])
        out["underpowered"][str(t)] = k < a["underpowered_below"]
    return out


def read_wake_csv(path):
    hdr, rows = {}, []
    with open(path) as f:
        for line in f:
            if line.startswith("#"):
                if "=" in line:
                    k, v = line[1:].strip().split("=", 1)
                    hdr[k] = v
                continue
            if line.startswith("c,"):
                continue
            c, tg, wk, la = line.strip().split(",")
            rows.append((int(c), int(tg), int(wk)))
    return hdr, rows


def validity(meta, hdr, rows, host, target_log, cfg):
    r = cfg["runs"]
    v = {}
    v["timing_before"] = meta.get("timing_before") == "TIMING-READY"
    if meta.get("variant") == "V-A":
        v["variant_readback"] = meta.get("variant_readback") == "OK"
        v["variant_restored"] = meta.get("variant_restored") == "TIMING-READY"
    v["timing_after"] = meta.get("timing_after") == "TIMING-READY"
    v["run_exit_0"] = meta.get("run_exit") == "0"
    v["target_clean"] = meta.get("target_clean") == "yes" and meta.get("target_files_left") == "no"
    v["guest_file_fetched"] = meta.get("guest_files") == "1" and "fetch_mismatch" not in meta
    v["placement_readback"] = bool(hdr) and hdr.get("placement", "").endswith("-> OK") and hdr.get("mlockall") == "EOK"
    n = r["expected_wakes"]
    v["wakes_complete"] = bool(hdr) and hdr.get("wakes_done") == str(n) and hdr.get("recorded") == str(n) and len(rows) == n
    v["no_overflow"] = bool(hdr) and hdr.get("drops") == "0" and hdr.get("stopped_by_signal") == "0" and hdr.get("sleep_error") == "0"
    if rows and hdr:
        period = (rows[1][1] - rows[0][1]) if len(rows) > 1 else 0
        measured = (rows[-1][2] - int(hdr["t0_us"]) + period) / 1e6
        v["duration"] = abs(measured - r["duration_s"]) <= r["duration_tolerance_s"]
    else:
        v["duration"] = False
    if meta.get("sampler") == "yes":
        v["sampler_coverage"] = bool(host) and float(host["meta"].get("coverage", 0)) >= cfg["sampler"]["min_coverage"]
    if meta.get("hot") == "yes":
        v["spinhot_readback"] = "spinhot running" in target_log and "-> OK" in target_log and "spinhot stopped by signal" in target_log
    v["valid"] = all(v.values())
    return v


def classify_harness(a1s, h, below):
    """Idle-wake hypothesis, A1s against one harness set (pre-registered boundary)."""
    if a1s["k"] < below or h["k"] < below:
        return "INCONCLUSIVE (underpowered)"
    ia, ih = exactci.poisson_exact(a1s["k"]), exactci.poisson_exact(h["k"])
    ia = (ia[0] / a1s["n"], ia[1] / a1s["n"])
    ih = (ih[0] / h["n"], ih[1] / h["n"])
    rel = exactci.relation(ia, ih)
    if rel in ("overlap", "above"):
        return "SUPPORTED"
    if rel == "below":
        return "CONTRADICTED"
    return "INCONCLUSIVE"


def classify_cmp(x, ref, below, label):
    """X vs reference: 'REDUCES' only if X's interval lies entirely below the reference's (pre-registered)."""
    if x["k"] < below or ref["k"] < below:
        return "INCONCLUSIVE (underpowered)"
    ix, ir = exactci.poisson_exact(x["k"]), exactci.poisson_exact(ref["k"])
    ix = (ix[0] / x["n"], ix[1] / x["n"])
    ir = (ir[0] / ref["n"], ir[1] / ref["n"])
    return f"{label} REDUCES the tail" if exactci.relation(ix, ir) == "below" else f"{label} does NOT reduce it"


def runs_needed(k, n, wakes_per_run, below):
    """Additional runs the observed rate would need to reach `below` events (recommendation only)."""
    if k >= below:
        return 0
    rate = k / n if k > 0 else exactci.poisson_exact(0)[1] / n
    total = math.ceil(below / rate)
    return max(0, math.ceil(total / wakes_per_run) - math.ceil(n / wakes_per_run))


def linfit(xs, ys):
    """Least-squares line y = a + b x; returns (a, b, max |residual|)."""
    n = len(xs)
    mx, my = sum(xs) / n, sum(ys) / n
    sxx = sum((x - mx) ** 2 for x in xs)
    b = sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / sxx
    a = my - b * mx
    return a, b, max(abs(y - (a + b * x)) for x, y in zip(xs, ys))


def excess_stats(lat, floor, thresholds=(100, 250, 500, 1000)):
    """EXPLORATORY (post hoc, not pre-registered): lateness above the run's own floor (its minimum)."""
    e = sorted(x - floor for x in lat)
    return {"floor_us": floor, "excess_p50": nearest_rank(e, 50), "excess_p99": nearest_rank(e, 99), "excess_p99.9": nearest_rank(e, 99.9),
            "excess_max": e[-1], "excess_above": {str(t): sum(1 for x in e if x > t) for t in thresholds}, "n": len(e)}


def lka_lateness_t(path):
    with open(path) as f:
        rows = [r for r in csv.DictReader(l for l in f if not l.startswith("#"))]
    return [int(r["ts_us"]) - int(r["release_us"]) for r in rows], int(rows[0]["release_us"])


def host_summary(hdir, vmap):
    h = an.host_analysis(hdir)
    inv = {str(t): k for k, t in vmap.items()}
    th = {}
    for t in h["threads"]:
        g = inv.get(str(t["tid"]))
        if g is None:
            continue
        th["guest_cpu" + g] = {"tid": t["tid"], "run_delay_ms_per_s": round(t["run_delay_ms_per_s"], 3),
                               "run_delay_max_ms_per_100ms": round(t["run_delay_ms_per_100ms_sample"]["max"], 3),
                               "nonvol_cs_per_s": round(t["nonvol_cs_per_s"], 2), "migrations": t["migrations_between_samples"],
                               "host_cpus_seen": t["host_cpus_seen"]}
    fr = [(c["freq_khz_min"], c["freq_khz_max"]) for k, c in h["per_cpu"].items() if k in ("0", "2", "4", "6") and c["freq_khz_min"]]
    return {"vcpu_threads": th, "freq_khz_min": min(x[0] for x in fr) if fr else None, "freq_khz_max": max(x[1] for x in fr) if fr else None,
            "coverage": h["meta"].get("coverage"), "sampler_own_cpu_ms_per_s": h["meta"].get("own_cpu_ms_per_s")}


def merge_host(hs):
    """Per dataset: per guest CPU, the min-max over runs of each host number."""
    out = {}
    for h in hs:
        for g, t in h["vcpu_threads"].items():
            o = out.setdefault(g, {"tid": set(), "run_delay_ms_per_s": [], "run_delay_max_ms_per_100ms": [], "nonvol_cs_per_s": [], "migrations": []})
            o["tid"].add(t["tid"])
            for k in ("run_delay_ms_per_s", "run_delay_max_ms_per_100ms", "nonvol_cs_per_s", "migrations"):
                o[k].append(t[k])
    res = {g: {"tids": sorted(o["tid"]), **{k: [min(v), max(v)] for k, v in o.items() if k != "tid"}} for g, o in sorted(out.items())}
    fr = [(h["freq_khz_min"], h["freq_khz_max"]) for h in hs if h["freq_khz_min"]]
    return {"vcpu_threads": res, "freq_khz_range": [min(x[0] for x in fr), max(x[1] for x in fr)] if fr else None}


def sha(path):
    return hashlib.sha256(open(path, "rb").read()).hexdigest()


# ---------------------------------------------------------------------------------------------------------------
# A8d (Prompt 13): floor-adjusted wake analysis. The A8c path above is unchanged (its summary must stay byte-identical).
# Primary metric: EXCESS = lateness - the run's own floor (its minimum lateness), counted strictly above 500 µs.
# ---------------------------------------------------------------------------------------------------------------
_his_spec = importlib.util.spec_from_file_location("his", os.path.join(REPO, "scripts", "host-idle-snapshot.py"))
his = importlib.util.module_from_spec(_his_spec)
_his_spec.loader.exec_module(his)


def floor_excess(lat):
    f = min(lat)
    return f, [x - f for x in lat]


def a8d_stats(runs_lat, cfg):
    """Pooled over the given runs (one dataset), each run against its own floor."""
    a = cfg["analysis"]
    alpha = 1 - a["confidence"]
    floors, ex, la = [], [], []
    for l in runs_lat:
        f, e = floor_excess(l)
        floors.append(f)
        ex += e
        la += l
    ex.sort()
    la.sort()
    n = len(ex)
    out = {"n": n, "floors_us": floors, "excess_above": {}, "abs_above": {}, "rate_per_100k": {}}
    for t in sorted({a["primary_excess_us"], *a["secondary_excess_us"]}):
        k = sum(1 for x in ex if x > t)
        out["excess_above"][str(t)] = k
        out["rate_per_100k"][f"excess_{t}"] = exactci.rate_per(k, n, 100000, alpha)
    for t in a["absolute_us"]:
        k = sum(1 for x in la if x > t)
        out["abs_above"][str(t)] = k
        out["rate_per_100k"][f"abs_{t}"] = exactci.rate_per(k, n, 100000, alpha)
    for p, name in ((50, "p50"), (99, "p99"), (99.9, "p99.9")):
        out[f"excess_{name}"] = nearest_rank(ex, p)
        out[f"lat_{name}"] = nearest_rank(la, p)
    out["excess_max"], out["lat_max"], out["lat_min"] = ex[-1], la[-1], la[0]
    return out


def _iv(k, n, alpha=0.05):
    lo, hi = exactci.poisson_exact(k, alpha)
    return lo / n, hi / n


def stability(a, b, alpha=0.05):
    """N0a vs N0b on the primary metric: stable iff their exact Poisson rate intervals overlap (pre-registered)."""
    rel = exactci.relation(_iv(a["k"], a["n"], alpha), _iv(b["k"], b["n"], alpha))
    return {"N0a": exactci.rate_per(a["k"], a["n"], 100000, alpha), "N0b": exactci.rate_per(b["k"], b["n"], 100000, alpha),
            "relation_N0a_to_N0b": rel, "overlap": rel == "overlap", "stable": rel == "overlap"}


def classify_a8d(v, ref, stable, below=10, alpha=0.05, not_run=None):
    """Pre-registered boundaries (docs/VEHICLE_HARNESS.md §14.1): disjoint intervals are classified whatever the count."""
    if not_run:
        return f"NOT RUN ({not_run})"
    if not stable:
        return "INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap)"
    rel = exactci.relation(_iv(v["k"], v["n"], alpha), _iv(ref["k"], ref["n"], alpha))
    if rel == "below":
        return "DECREASES"
    if rel == "above":
        return "INCREASES"
    if v["k"] >= below and ref["k"] >= below:
        return "NO DETECTABLE DIFFERENCE"
    return "INCONCLUSIVE (overlapping intervals, fewer than 10 events in a dataset)"


def rate_ratio_a8d(k1, n1, k2, n2, alpha=0.05):
    """Variant/N0 with the exact conditional-binomial interval; a 0 count is 'not estimable' with the bound allowed."""
    r = exactci.rate_ratio(k1, n1, k2, n2, alpha)
    if k1 == 0 and k2 > 0:
        r = dict(r, estimable=False, ratio=None, lo=None, note="not estimable (k1 = 0); the data allow only the upper bound")
    return r


def idle_delta_summary(a, b, cpus=range(8), vcpu_cpus=(0, 2, 4, 6)):
    """Host idle-state change between the start and end snapshots of one run; deep states = latency > 0."""
    dl = his.deltas(a, b)
    el = (b["host_mono_ns"] - a["host_mono_ns"]) / 1e9
    du = {str(c): sum(v["usage"] for v in dl.get(str(c), {}).values() if v["latency_us"] > 0) for c in cpus}
    dt = {str(c): sum(v["time_us"] for v in dl.get(str(c), {}).values() if v["latency_us"] > 0) for c in cpus}
    frac = {c: (t / (el * 1e6) if el > 0 else None) for c, t in dt.items()}
    vf = [frac[str(c)] for c in vcpu_cpus if frac.get(str(c)) is not None]
    return {"elapsed_s": el, "deep_usage_total": sum(du.values()), "deep_usage_per_cpu": du, "deep_time_us_per_cpu": dt,
            "deep_time_frac_per_cpu": frac, "deep_time_frac_vcpu_cpus_mean": (sum(vf) / len(vf)) if vf else None,
            "per_state": dl, "freq_khz": {c: [a["cpus"][c]["cur_freq_khz"], b["cpus"][c]["cur_freq_khz"]] for c in b["cpus"] if c in a["cpus"]},
            "temp_max_c": [his.max_temp_c(a), his.max_temp_c(b)], "snapshot_errors": a["errors"] + b["errors"]}


def a8d_validity(meta, hdr, rows, hostmeta, tlog, snaps, cfg, cond):
    v = validity(meta, hdr, rows, hostmeta, tlog, cfg)
    v.pop("valid")
    lim = cfg["host"]["max_temp_c"]
    v["snapshot_pair"] = len(snaps) == 2
    temps = [his.max_temp_c(s) for s in snaps]
    v["temperature_below_limit"] = len(temps) == 2 and all(t is not None and t < lim for t in temps)
    v["host_setting_readback"] = meta.get("min_perf_pct") == str(cond["min_perf_pct"])
    v["idle_precheck"] = meta.get("precheck_deep") == cond["deep_idle"]
    v["guest_tick"] = bool(hdr) and hdr.get("clockperiod_nsec") == str(cond["tick_ns"])
    if cond["deep_idle"] == "flat":
        v["deep_flat_during_run"] = v["snapshot_pair"] and idle_delta_summary(snaps[0], snaps[1])["deep_usage_total"] == 0
    v["valid"] = all(v.values())
    return v


def harness_offline_row(lka_lat, e2e_fresh, warn_flags, start_s, line, same_boot):
    """EXPLORATORY offline row for one harness run; no causal claim. line = (intercept_us, slope_us_per_s) of A8c."""
    floor = min(lka_lat)
    e = sorted(e2e_fresh)
    pred = round(line[0] + line[1] * start_s, 3) if same_boot else None
    return {"guest_start_s": round(start_s, 3), "floor_us": floor, "warnings": sum(1 for f in warn_flags if f == "1"),
            "e2e_p50": nearest_rank(e, 50), "e2e_p99": nearest_rank(e, 99), "same_boot_as_a8c_line": same_boot,
            "a8c_predicted_floor_us": pred, "residual_us": None if pred is None else round(floor - pred, 3)}


def split_at_wrap(lat, jump=500, window=100):
    """POST-HOC DEVIATION (user decision 2026-12-03; not pre-registered): split a run where the 1 ms tick phase wraps.
    A split is at the first wake i whose lateness is more than `jump` µs below the minimum of the earlier wakes of the
    current part AND whose following `window` wakes (from i) have a lower median also more than `jump` below it, so a
    single early wake never splits. Returns [(start, end)] index ranges."""
    parts, start, mn = [], 0, None
    for i, x in enumerate(lat):
        if mn is not None and x < mn - jump:
            w = sorted(lat[i:i + window])
            if w[(len(w) - 1) // 2] < mn - jump:
                parts.append((start, i))
                start, mn = i, x
                continue
        mn = x if mn is None else min(mn, x)
    parts.append((start, len(lat)))
    return parts


def line_check(floor, t_s, line):
    """A part's floor against the A8c line a + b t, allowing whole 1000 µs wraps (k = nearest whole number)."""
    pred = line[0] + line[1] * t_s
    k = round((pred - floor) / 1000.0)
    return {"predicted_us": pred, "wraps": k, "predicted_wrapped_us": pred - 1000 * k, "residual_us": floor - (pred - 1000 * k)}


def _gw_rows(path):
    with open(path) as f:
        return [r for r in csv.DictReader(l for l in f if not l.startswith("#"))]


def _snaps(path):
    if not os.path.exists(path):
        return []
    return [json.loads(l) for l in open(path) if l.strip()]


def main_a8d(args):
    cfg = json.load(open(args.config))
    a = cfg["analysis"]
    below, alpha = a["underpowered_below"], 1 - a["confidence"]
    prim = str(a["primary_excess_us"])
    vmap = json.load(open(cfg["sampler"]["vcpu_map"]))["mapping_guest_cpu_to_tid"]
    a8c = json.load(open("results/qnx/a8c/summary.json"))
    fl = a8c["exploratory"]["floor_vs_guest_time"]
    line = (fl["fit_intercept_us"], fl["fit_slope_us_per_s"])
    boot = a["floor_refit"]["boot_id"]
    runs, inputs = [], {}
    for d in sorted(glob.glob(os.path.join(args.raw, "a8d-W*"))):
        meta = an.read_kv(os.path.join(d, "meta.txt"))
        cond = cfg["conditions"][meta["condition"]]
        g = glob.glob(os.path.join(d, "guest", "*_wake_cpu*.csv"))
        hdr, rows = read_wake_csv(g[0]) if g else ({}, [])
        if g:
            inputs[os.path.relpath(g[0])] = sha(g[0])
        sn = _snaps(os.path.join(d, "idle.jsonl"))
        if sn:
            inputs[os.path.relpath(os.path.join(d, "idle.jsonl"))] = sha(os.path.join(d, "idle.jsonl"))
        host = host_summary(os.path.join(d, "host"), vmap) if os.path.isdir(os.path.join(d, "host")) else None
        hostmeta = {"meta": an.read_kv(os.path.join(d, "host", "meta.txt"))} if host else None
        tlog = open(os.path.join("results", "logs", f"a8d-run-{meta['run_id']}.txt")).read()
        v = a8d_validity(meta, hdr, rows, hostmeta, tlog, sn, cfg, cond)
        lat = [wk - tg for _, tg, wk in rows]
        runs.append({"run_id": meta["run_id"], "condition": meta["condition"], "validity": v, "boot_id": meta.get("boot_id"),
                     "guest_first_target_s": round(rows[0][1] / 1e6, 6) if rows else None,
                     "floor_us": min(lat) if lat else None, "stats": a8d_stats([lat], cfg) if lat else None,
                     "idle": idle_delta_summary(sn[0], sn[1]) if len(sn) == 2 else None, "sampler": host,
                     "host_meta": {k: meta.get(k) for k in ("min_perf_pct", "no_turbo", "governor_cpu0", "epp_cpu0", "precheck_deep", "precheck_deep_usage", "variant_tag")},
                     "header": {k: hdr.get(k) for k in ("placement", "mlockall", "t0_us", "wakes_done", "drops", "clockperiod_nsec", "getres_monotonic_ns", "qtime_flags", "cps_syspage")},
                     "_lat": lat, "_tg": [tg for _, tg, _ in rows]})
    ds = {}
    for c in cfg["run_order"]:
        rr = [r for r in runs if r["condition"] == c and r["validity"]["valid"]]
        ds[c] = {"runs": [r["run_id"] for r in rr], "all_runs": [r["run_id"] for r in runs if r["condition"] == c],
                 "skipped": cfg["conditions"][c].get("skipped"), "stats": a8d_stats([r["_lat"] for r in rr], cfg) if rr else None,
                 "floors": [{"run": r["run_id"], "guest_first_target_s": r["guest_first_target_s"], "floor_us": r["floor_us"]} for r in rr]}
    n0 = [r for r in runs if r["condition"] in a["stability_pair"] and r["validity"]["valid"]]
    ds["N0"] = {"runs": [r["run_id"] for r in n0], "pooled_from": a["stability_pair"], "stats": a8d_stats([r["_lat"] for r in n0], cfg) if n0 else None}
    kk = lambda name, t: {"k": ds[name]["stats"]["excess_above"][t], "n": ds[name]["stats"]["n"]}
    p, q = a["stability_pair"]
    stab = stability(kk(p, prim), kk(q, prim), alpha) if ds[p]["stats"] and ds[q]["stats"] else {"stable": False, "note": "N0a or N0b has no valid run"}
    cls = {}
    for t in [prim] + [str(x) for x in a["secondary_excess_us"]]:
        cls[t] = {}
        for x in a["comparisons"]:
            skip = cfg["conditions"][x].get("skipped")
            if skip or not ds[x]["stats"] or not ds["N0"]["stats"]:
                cls[t][x] = {"classification": classify_a8d(None, None, True, not_run=skip) if skip else "INCONCLUSIVE (no valid runs)"}
                continue
            X, R = kk(x, t), kk("N0", t)
            cls[t][x] = {"variant": exactci.rate_per(X["k"], X["n"], 100000, alpha), "N0": exactci.rate_per(R["k"], R["n"], 100000, alpha),
                         "rate_ratio": rate_ratio_a8d(X["k"], X["n"], R["k"], R["n"], alpha),
                         "classification": classify_a8d(X, R, stab["stable"], below, alpha)}
    # floor line refit over every run of the current boot with the 1 ms tick (A8b H-3 and A8c points read from A8c)
    pts = [(pt["first_target_s"], pt["floor_us"], pt["run"]) for pt in fl["points"]]
    excl = []
    for r in runs:
        if not r["validity"]["valid"]:
            continue
        if r["boot_id"] == boot and r["header"]["clockperiod_nsec"] == str(cfg["guest_tick_ns"]):
            pts.append((r["guest_first_target_s"], r["floor_us"], r["run_id"]))
        else:
            excl.append(r["run_id"])
    ra, rb, rres = linfit([x[0] for x in pts], [x[1] for x in pts])
    a8d_pts = [{"run": r["run_id"], "guest_first_target_s": r["guest_first_target_s"], "floor_us": r["floor_us"],
                "a8c_line_predicted_us": round(line[0] + line[1] * r["guest_first_target_s"], 3),
                "residual_vs_a8c_line_us": round(r["floor_us"] - (line[0] + line[1] * r["guest_first_target_s"]), 3)}
               for r in runs if r["validity"]["valid"] and r["run_id"] not in excl]
    refit = {"a8c_line": {"intercept_us": line[0], "slope_us_per_s": line[1], "n_points": fl["n_points"], "max_abs_residual_us": fl["fit_max_abs_residual_us"]},
             "refit": {"intercept_us": round(ra, 3), "slope_us_per_s": round(rb, 6), "max_abs_residual_us": round(rres, 3), "n_points": len(pts),
                       "seconds_per_1000us_of_drift": round(1000 / rb, 1) if rb else None},
             "a8d_points_vs_a8c_line": a8d_pts, "excluded_runs": excl, "boot_id": boot}
    # offline harness table (EXPLORATORY; no causal claim)
    a8b = json.load(open("results/qnx/a8b/summary.json"))
    hsets = {"A8 R-A": [os.path.join("results", "raw", "a8", r) for r in a["harness_offline"]["A8 R-A"]]}
    for sc, name in (("H3n", "A8b H-3n"), ("H3s", "A8b H-3s")):
        hsets[name] = [os.path.join("results", "raw", "a8b", x["run_id"], "harness") for x in a8b["runs"] if x["scenario"] == sc and x["validity"]["valid"]]
    harness = {}
    for name, dirs in hsets.items():
        harness[name] = []
        for hd in dirs:
            lp, gp = os.path.join(hd, "lka_steer.csv"), os.path.join(hd, "actuator_gw.csv")
            inputs[lp], inputs[gp] = sha(lp), sha(gp)
            with open(lp) as f:
                lrows = [r for r in csv.DictReader(l for l in f if not l.startswith("#"))]
            gw = _gw_rows(gp)
            row = harness_offline_row([int(r["ts_us"]) - int(r["release_us"]) for r in lrows], [int(r["e2e_us"]) for r in gw if r["fresh"] == "1"],
                                      [r["warn"] for r in gw], int(lrows[0]["release_us"]) / 1e6, line, lrows[0]["boot_id"] == boot)
            row["warnings_e2e_gt_warn_us"] = sum(1 for r in gw if int(r["e2e_us"]) > a["harness_offline"]["warn_us"])
            row.update(run=os.path.relpath(hd), boot_id=lrows[0]["boot_id"], a8c_fit_in_sample=name.startswith("A8b"))
            harness[name].append(row)
    # POST-HOC DEVIATION (user decision 2026-12-03, after run a8d-WN0a-20261203T155824 showed a tick-phase wrap inside
    # the run): each run is split at a wrap (split_at_wrap) and every part uses its own floor; each part's floor is
    # checked against the A8c line (line_check). The pre-registered result above is unchanged and reported beside it.
    dev = {"note": "POST HOC, not pre-registered (user decision 2026-12-03): a run is split where the 1 ms tick phase wraps (floor drop > 500 µs, confirmed by the median of the next 100 wakes); each part uses its own floor; each part's floor is checked against the A8c line allowing whole 1000 µs wraps",
           "runs": {}, "datasets": {}}
    for r in runs:
        if not r["validity"]["valid"]:
            continue
        pp = split_at_wrap(r["_lat"])
        r["_parts"] = [r["_lat"][b:e] for b, e in pp]
        dev["runs"][r["run_id"]] = [dict(start=b, end=e, first_target_s=round(r["_tg"][b] / 1e6, 6), floor_us=min(r["_lat"][b:e]),
                                         **{k: round(v, 3) if isinstance(v, float) else v for k, v in line_check(min(r["_lat"][b:e]), r["_tg"][b] / 1e6, line).items()})
                                    for b, e in pp]
    for c in cfg["run_order"] + ["N0"]:
        srcs = a["stability_pair"] if c == "N0" else [c]
        rr = [r for r in runs if r["condition"] in srcs and r["validity"]["valid"]]
        dev["datasets"][c] = {"runs": [r["run_id"] for r in rr], "split_runs": [r["run_id"] for r in rr if len(r["_parts"]) > 1],
                              "stats": a8d_stats([x for r in rr for x in r["_parts"]], cfg) if rr else None}
    dk = lambda name, t: {"k": dev["datasets"][name]["stats"]["excess_above"][t], "n": dev["datasets"][name]["stats"]["n"]}
    dev["stability"] = stability(dk(p, prim), dk(q, prim), alpha) if dev["datasets"][p]["stats"] and dev["datasets"][q]["stats"] else {"stable": False, "note": "N0a or N0b has no valid run"}
    dev["classification"] = {}
    for t in [prim] + [str(x) for x in a["secondary_excess_us"]]:
        dev["classification"][t] = {}
        for x in a["comparisons"]:
            skip = cfg["conditions"][x].get("skipped")
            if skip or not dev["datasets"][x]["stats"] or not dev["datasets"]["N0"]["stats"]:
                dev["classification"][t][x] = {"classification": classify_a8d(None, None, True, not_run=skip) if skip else "INCONCLUSIVE (no valid runs)"}
                continue
            X, R = dk(x, t), dk("N0", t)
            dev["classification"][t][x] = {"variant": exactci.rate_per(X["k"], X["n"], 100000, alpha), "N0": exactci.rate_per(R["k"], R["n"], 100000, alpha),
                                           "rate_ratio": rate_ratio_a8d(X["k"], X["n"], R["k"], R["n"], alpha),
                                           "classification": classify_a8d(X, R, dev["stability"]["stable"], below, alpha)}
    upts = [(pt["first_target_s"], pt["floor_us"]) for pt in fl["points"]]
    for rid, parts in dev["runs"].items():
        if rid in excl:
            continue
        upts += [(x["first_target_s"], x["floor_us"] + 1000 * x["wraps"]) for x in parts]
    ua, ub, ures = linfit([x[0] for x in upts], [x[1] for x in upts])
    dev["refit_unwrapped"] = {"intercept_us": round(ua, 3), "slope_us_per_s": round(ub, 6), "max_abs_residual_us": round(ures, 3), "n_points": len(upts),
                              "seconds_per_1000us_of_drift": round(1000 / ub, 1) if ub else None,
                              "method": "A8c points plus every A8d part (1 ms tick, this boot) with floor + 1000 x wraps, wraps from line_check"}
    for r in runs:
        for k in ("_lat", "_tg", "_parts"):
            r.pop(k, None)
    out = {"generated_by": "scripts/analyze-wake.py --study a8d", "config": args.config, "config_sha256": sha(args.config),
           "metric": "excess = wake lateness - the run's own floor (minimum lateness of the run), integer µs; lateness = woke - target (wakeprobe lateness_us, CLOCK_MONOTONIC)",
           "primary": f"excess > {prim} µs", "secondary": [f"excess > {x} µs" for x in a["secondary_excess_us"]], "continuity": [f"absolute lateness > {x} µs" for x in a["absolute_us"]],
           "runs": runs, "datasets": ds, "stability": stab, "classification": cls, "floor_refit": refit, "harness_offline": harness, "deviation_split_at_wrap": dev,
           "pre_registration": "docs/VEHICLE_HARNESS.md §14.1", "inputs_sha256": inputs, "underpowered_below": below, "confidence": a["confidence"]}
    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, "summary.json"), "w") as f:
        json.dump(out, f, indent=1, sort_keys=True)
    with open(os.path.join(args.out, "summary.md"), "w") as f:
        f.write(render_md_a8d(out, cfg))
    print(f"wrote {args.out}/summary.json and summary.md ({len(runs)} runs)")
    return 0


def _rng(v):
    v = [x for x in v if x is not None]
    if not v:
        return "n/a"
    return f"{min(v)}" if min(v) == max(v) else f"{min(v)}–{max(v)}"


def render_md_a8d(o, cfg):
    a = cfg["analysis"]
    th = [str(a["primary_excess_us"])] + [str(x) for x in a["secondary_excess_us"]]
    L = ["# A8d platform-noise variants: generated summary", "", f"Generated by `{o['generated_by']}` from raw data (inputs and sha256 in summary.json). Metric: {o['metric']}. "
         f"Primary: {o['primary']}; secondary: {', '.join(o['secondary'])}; continuity: {', '.join(o['continuity'])}. Pre-registration: {o['pre_registration']}.", "",
         "## Runs", "", "| run | condition | valid | guest first target s | floor µs | n | excess >250 | >500 | >1000 | abs >1000 | excess p50 | p99 | p99.9 | max | lateness max | min_perf_pct | deep usage CPUs 0-7 | deep time frac CPUs 0,2,4,6 (mean) | freq kHz CPUs 0,2,4,6 start/end | max temp C start/end |",
         "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for r in o["runs"]:
        s = r["stats"] or {}
        ea, ab = s.get("excess_above", {}), s.get("abs_above", {})
        bad = ",".join(k for k, b in r["validity"].items() if b is False and k != "valid")
        i = r["idle"] or {}
        fq = _rng([x for c in ("0", "2", "4", "6") for x in (i.get("freq_khz", {}).get(c) or [])])
        fr_ = i.get("deep_time_frac_vcpu_cpus_mean")
        L.append(f"| `{r['run_id']}` | {r['condition']} | {'valid' if r['validity']['valid'] else 'INVALID: ' + bad} | {r['guest_first_target_s']} | {r['floor_us']} | {s.get('n')} | "
                 f"{ea.get('250')} | {ea.get('500')} | {ea.get('1000')} | {ab.get('1000')} | {s.get('excess_p50')} | {s.get('excess_p99')} | {s.get('excess_p99.9')} | {s.get('excess_max')} | {s.get('lat_max')} | "
                 f"{r['host_meta']['min_perf_pct']} | {i.get('deep_usage_total')} | {'n/a' if fr_ is None else round(fr_, 4)} | {fq} | {i.get('temp_max_c')} |")
    L += ["", "## Datasets (valid runs; N0 = N0a + N0b as pre-registered; nothing else pooled)", "",
          "| dataset | runs | n | floors µs | excess >250 | >500 | >1000 | abs >1000 | excess p50 | p99 | p99.9 | max | lateness p50 | p99 | p99.9 | max | rate excess >500 per 100k [95 %] | rate excess >250 | rate excess >1000 | rate abs >1000 |",
          "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for name, d in o["datasets"].items():
        s = d["stats"]
        if not s:
            L.append(f"| {name} | 0 | | {'NOT RUN: ' + d['skipped'] if d.get('skipped') else 'no valid run'} | | | | | | | | | | | | | | | | |")
            continue
        rp = s["rate_per_100k"]
        L.append(f"| {name} | {len(d['runs'])} | {s['n']} | {', '.join(map(str, s['floors_us']))} | {s['excess_above']['250']} | {s['excess_above']['500']} | {s['excess_above']['1000']} | {s['abs_above']['1000']} | "
                 f"{s['excess_p50']} | {s['excess_p99']} | {s['excess_p99.9']} | {s['excess_max']} | {s['lat_p50']} | {s['lat_p99']} | {s['lat_p99.9']} | {s['lat_max']} | "
                 f"{fr(rp['excess_500'])} | {fr(rp['excess_250'])} | {fr(rp['excess_1000'])} | {fr(rp['abs_1000'])} |")
    st = o["stability"]
    L += ["", "## Session stability (N0a vs N0b, primary metric)", "",
          (f"N0a {fr(st['N0a'])}, N0b {fr(st['N0b'])} per 100k; intervals {'overlap: session STABLE' if st['stable'] else 'do not overlap: session UNSTABLE (every comparison INCONCLUSIVE)'}."
           if "N0a" in st else st.get("note", "")), ""]
    L += ["## Rate ratios and classification (pre-registered boundaries, docs/VEHICLE_HARNESS.md §14.1)", "",
          "| threshold | comparison | variant rate per 100k [95 %] | N0 rate per 100k [95 %] | rate ratio variant/N0 [95 %] | classification |", "|---|---|---|---|---|---|"]
    for t in th:
        lab = f"excess > {t} µs" + (" (PRIMARY)" if t == th[0] else " (secondary)")
        for x, c in o["classification"][t].items():
            if "variant" not in c:
                L.append(f"| {lab} | {x} vs N0 | | | | {c['classification']} |")
                continue
            L.append(f"| {lab} | {x} vs N0 | {fr(c['variant'])} | {fr(c['N0'])} | {frr(c['rate_ratio'])} | {c['classification']} |")
    d = o["deviation_split_at_wrap"]
    L += ["", "## DEVIATION (POST HOC, not pre-registered; user decision 2026-12-03): runs split at a tick-phase wrap", "", d["note"] + ".", "",
          "| run | part | wakes | first target s | part floor µs | A8c line µs | wraps | line − 1000 × wraps µs | residual µs |", "|---|---|---|---|---|---|---|---|---|"]
    for rid, parts in d["runs"].items():
        for i, x in enumerate(parts):
            L.append(f"| `{rid}` | {i + 1} of {len(parts)} | {x['start']}–{x['end'] - 1} | {x['first_target_s']} | {x['floor_us']} | {x['predicted_us']} | {x['wraps']} | {x['predicted_wrapped_us']} | {x['residual_us']} |")
    L += ["", "| dataset (deviation) | runs | split runs | n | part floors µs | excess >250 | >500 | >1000 | excess p50 | p99 | p99.9 | max | rate excess >500 per 100k [95 %] | rate excess >250 | rate excess >1000 |",
          "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for name, x in d["datasets"].items():
        s = x["stats"]
        if not s:
            L.append(f"| {name} | 0 | | | | | | | | | | | | | |")
            continue
        rp = s["rate_per_100k"]
        L.append(f"| {name} | {len(x['runs'])} | {', '.join(x['split_runs']) or 'none'} | {s['n']} | {', '.join(map(str, s['floors_us']))} | {s['excess_above']['250']} | {s['excess_above']['500']} | {s['excess_above']['1000']} | "
                 f"{s['excess_p50']} | {s['excess_p99']} | {s['excess_p99.9']} | {s['excess_max']} | {fr(rp['excess_500'])} | {fr(rp['excess_250'])} | {fr(rp['excess_1000'])} |")
    ds_ = d["stability"]
    L += ["", ("Deviation session stability: " + (f"N0a {fr(ds_['N0a'])}, N0b {fr(ds_['N0b'])} per 100k; intervals {'overlap: STABLE' if ds_['stable'] else 'do not overlap: UNSTABLE'}." if "N0a" in ds_ else ds_.get("note", ""))), "",
          "| threshold | comparison (deviation) | variant rate per 100k [95 %] | N0 rate per 100k [95 %] | rate ratio variant/N0 [95 %] | classification (same boundaries) |", "|---|---|---|---|---|---|"]
    for t in th:
        lab = f"excess > {t} µs" + (" (PRIMARY)" if t == th[0] else " (secondary)")
        for x, c in d["classification"][t].items():
            if "variant" not in c:
                L.append(f"| {lab} | {x} vs N0 | | | | {c['classification']} |")
                continue
            L.append(f"| {lab} | {x} vs N0 | {fr(c['variant'])} | {fr(c['N0'])} | {frr(c['rate_ratio'])} | {c['classification']} |")
    u = d["refit_unwrapped"]
    L += ["", f"Deviation refit (unwrapped): floor = {u['intercept_us']} + {u['slope_us_per_s']} × t µs, {u['n_points']} points, max |residual| {u['max_abs_residual_us']} µs, {u['seconds_per_1000us_of_drift']} s per 1000 µs ({u['method']})."]
    f = o["floor_refit"]
    L += ["", "## Floor line, as pre-registered (run minimum per run; guest boot " + f["boot_id"] + ")", "",
          f"A8c line: floor = {f['a8c_line']['intercept_us']} + {f['a8c_line']['slope_us_per_s']} × t µs ({f['a8c_line']['n_points']} points, max |residual| {f['a8c_line']['max_abs_residual_us']} µs). "
          f"Refit with the A8d runs (1 ms tick): floor = {f['refit']['intercept_us']} + {f['refit']['slope_us_per_s']} × t µs, {f['refit']['n_points']} points, max |residual| {f['refit']['max_abs_residual_us']} µs, "
          f"{f['refit']['seconds_per_1000us_of_drift']} s per 1000 µs. Excluded (other boot or other tick): {', '.join(f['excluded_runs']) or 'none'}.", "",
          "| A8d run | guest first target s | floor µs | A8c line predicts µs | residual µs |", "|---|---|---|---|---|"]
    L += [f"| `{x['run']}` | {x['guest_first_target_s']} | {x['floor_us']} | {x['a8c_line_predicted_us']} | {x['residual_vs_a8c_line_us']} |" for x in f["a8d_points_vs_a8c_line"]]
    L += ["", "## Offline harness floor table (EXPLORATORY, existing data, no causal claim)", "",
          "| set | run | boot | guest start s | floor (min lka wake lateness) µs | warnings (warn flag) | e2e > 3000 µs | e2e p50 | e2e p99 | A8c line predicts µs | residual µs |", "|---|---|---|---|---|---|---|---|---|---|---|"]
    for name, rows in o["harness_offline"].items():
        for x in rows:
            pred = "n/a (other boot)" if x["a8c_predicted_floor_us"] is None else f"{x['a8c_predicted_floor_us']}{' (in-sample)' if x['a8c_fit_in_sample'] else ''}"
            L.append(f"| {name} | `{x['run']}` | {x['boot_id'][:8]} | {x['guest_start_s']} | {x['floor_us']} | {x['warnings']} | {x['warnings_e2e_gt_warn_us']} | {x['e2e_p50']} | {x['e2e_p99']} | {pred} | {x['residual_us'] if x['residual_us'] is not None else 'n/a'} |")
    L += ["", "## Host idle-state deltas per run (deep states = latency > 0; start and end snapshot only; observational)", "",
          "| run | condition | elapsed s | deep usage CPU 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | deep time frac CPU 0 | 2 | 4 | 6 |", "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for r in o["runs"]:
        i = r["idle"]
        if not i:
            L.append(f"| `{r['run_id']}` | {r['condition']} | no snapshot pair | | | | | | | | | | | | |")
            continue
        du, fz = i["deep_usage_per_cpu"], i["deep_time_frac_per_cpu"]
        L.append(f"| `{r['run_id']}` | {r['condition']} | {round(i['elapsed_s'], 3)} | " + " | ".join(str(du[str(c)]) for c in range(8)) + " | "
                 + " | ".join("n/a" if fz[str(c)] is None else str(round(fz[str(c)], 4)) for c in (0, 2, 4, 6)) + " |")
    return "\n".join(L) + "\n"


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--study", choices=("a8c", "a8d"), default="a8c")
    ap.add_argument("--raw")
    ap.add_argument("--config")
    ap.add_argument("--out")
    args = ap.parse_args(argv)
    dflt = {"a8c": ("results/raw/a8c", "config/wake.json", "results/qnx/a8c"), "a8d": ("results/raw/a8d", "config/wake-a8d.json", "results/qnx/a8d")}[args.study]
    args.raw, args.config, args.out = args.raw or dflt[0], args.config or dflt[1], args.out or dflt[2]
    os.chdir(REPO)
    if args.study == "a8d":
        return main_a8d(args)
    cfg = json.load(open(args.config))
    a = cfg["analysis"]
    below = a["underpowered_below"]
    vm = json.load(open(cfg["variant_va"]["vcpu_map"]))
    vmap = vm["mapping_guest_cpu_to_tid"]
    runs, inputs = [], {}
    for d in sorted(glob.glob(os.path.join(args.raw, "a8c-W*"))):
        meta = an.read_kv(os.path.join(d, "meta.txt"))
        g = glob.glob(os.path.join(d, "guest", "*_wake_cpu*.csv"))
        hdr, rows = read_wake_csv(g[0]) if g else ({}, [])
        if g:
            inputs[os.path.relpath(g[0])] = sha(g[0])
        host = host_summary(os.path.join(d, "host"), vmap) if os.path.isdir(os.path.join(d, "host")) else None
        hostmeta = {"meta": an.read_kv(os.path.join(d, "host", "meta.txt"))} if host else None
        tlog = open(os.path.join("results", "logs", f"a8c-run-{meta['run_id']}.txt")).read()
        v = validity(meta, hdr, rows, hostmeta, tlog, cfg)
        lat = [wk - tg for _, tg, wk in rows]
        expl = dict(excess_stats(lat, min(lat)), first_target_s=rows[0][1] / 1e6) if lat else None
        runs.append({"run_id": meta["run_id"], "condition": meta["condition"], "cpu": int(meta["cpu"]), "validity": v,
                     "stats": dataset_stats(lat, cfg) if lat else None, "host": host, "variant_readback": meta.get("variant_readback"),
                     "header": {k: hdr.get(k) for k in ("placement", "mlockall", "t0_us", "wakes_done", "drops", "period_us", "clockperiod_nsec", "getres_monotonic_ns", "qtime_flags", "cps_syspage")},
                     "exploratory": expl, "_lat": lat})
    # datasets (valid runs only, each within its own condition)
    ds = {}
    for c in DATASETS:
        rr = [r for r in runs if r["condition"] == c and r["validity"]["valid"]]
        lat = [x for r in rr for x in r["_lat"]]
        ds[c] = {"runs": [r["run_id"] for r in rr], "stats": dataset_stats(lat, cfg) if lat else None,
                 "host": merge_host([r["host"] for r in rr if r["host"]]) if any(r["host"] for r in rr) else None}
    # harness sets, same metric
    a8b = json.load(open("results/qnx/a8b/summary.json"))
    hsets = {"A8 R-A": [os.path.join("results", "raw", "a8", r, "lka_steer.csv") for r in a["harness_sets"]["A8 R-A"]]}
    for sc, name in (("H3n", "A8b H-3n"), ("H3s", "A8b H-3s")):
        hsets[name] = [os.path.join("results", "raw", "a8b", x["run_id"], "harness", "lka_steer.csv") for x in a8b["runs"] if x["scenario"] == sc and x["validity"]["valid"]]
    hs = {}
    for name, paths in hsets.items():
        lat = []
        per = []
        for p in paths:
            inputs[p] = sha(p)
            l, t1 = lka_lateness_t(p)
            per.append({"file": p, "stats": dataset_stats(l, cfg), "exploratory": dict(excess_stats(l, min(l)), first_target_s=t1 / 1e6)})
            lat += l
        hs[name] = {"files": paths, "per_run": per, "stats": dataset_stats(lat, cfg)}
    # comparisons and classification
    cls = {"harness": {}, "comparisons": {}}
    for thr in (a["primary_us"], a["secondary_us"]):
        t = str(thr)
        A = {"k": ds["A1s"]["stats"]["above"][t], "n": ds["A1s"]["stats"]["n"]} if ds["A1s"]["stats"] else {"k": 0, "n": 0}
        for name in HARNESS:
            H = {"k": hs[name]["stats"]["above"][t], "n": hs[name]["stats"]["n"]}
            cls["harness"].setdefault(t, {})[name] = {
                "A1s": exactci.rate_per(A["k"], A["n"]), "harness": exactci.rate_per(H["k"], H["n"]),
                "rate_ratio_A1s_over_harness": exactci.rate_ratio(A["k"], A["n"], H["k"], H["n"]),
                "classification": classify_harness(A, H, below) if A["n"] else "INCONCLUSIVE (no data)"}
        for x, ref, label in COMPARISONS:
            if not ds[x]["stats"] or not ds[ref]["stats"]:
                cls["comparisons"].setdefault(t, {})[f"{x} vs {ref}"] = {"classification": "INCONCLUSIVE (no data)"}
                continue
            X = {"k": ds[x]["stats"]["above"][t], "n": ds[x]["stats"]["n"]}
            R = {"k": ds[ref]["stats"]["above"][t], "n": ds[ref]["stats"]["n"]}
            cls["comparisons"].setdefault(t, {})[f"{x} vs {ref}"] = {
                x: exactci.rate_per(X["k"], X["n"]), ref: exactci.rate_per(R["k"], R["n"]),
                "rate_ratio": exactci.rate_ratio(X["k"], X["n"], R["k"], R["n"]), "classification": classify_cmp(X, R, below, label)}
    rec = None
    if ds["A1s"]["stats"] and ds["A1s"]["stats"]["underpowered"][str(a["primary_us"])]:
        k = ds["A1s"]["stats"]["above"][str(a["primary_us"])]
        rec = {"k": k, "n": ds["A1s"]["stats"]["n"], "additional_runs_of_12000_wakes": runs_needed(k, ds["A1s"]["stats"]["n"], cfg["runs"]["expected_wakes"], below),
               "basis": "observed rate" if k else "upper 95 % bound of the rate (0 events observed)"}
    # EXPLORATORY (post hoc; not pre-registered; not used in the classification): the per-run floor (minimum lateness)
    # against guest time, over every run of this guest boot (A8c wake runs and A8b H-3 harness runs share boot_id);
    # and lateness above each run's own floor, per dataset.
    pts = [(r["exploratory"]["first_target_s"], r["exploratory"]["floor_us"], r["run_id"]) for r in runs if r["exploratory"] and r["validity"]["valid"]]
    pts += [(x["exploratory"]["first_target_s"], x["exploratory"]["floor_us"], x["file"]) for name in ("A8b H-3n", "A8b H-3s") for x in hs[name]["per_run"]]
    fa, fb, fres = linfit([p[0] for p in pts], [p[1] for p in pts])
    expl = {"note": "EXPLORATORY, post hoc, not pre-registered; no classification is drawn from it",
            "floor_vs_guest_time": {"points": [{"run": p[2], "first_target_s": round(p[0], 3), "floor_us": p[1]} for p in sorted(pts)],
                                    "fit_intercept_us": round(fa, 3), "fit_slope_us_per_s": round(fb, 6), "fit_max_abs_residual_us": round(fres, 3),
                                    "n_points": len(pts), "slope_ppm": round(fb, 6), "seconds_per_1000us_of_drift": round(1000 / fb, 1)},
            "A8_RA_other_boot": [{"file": x["file"], "first_target_s": round(x["exploratory"]["first_target_s"], 3), "floor_us": x["exploratory"]["floor_us"]} for x in hs["A8 R-A"]["per_run"]],
            "excess_by_dataset": {}}
    for c in DATASETS:
        rr = [r for r in runs if r["condition"] == c and r["validity"]["valid"]]
        if not rr:
            continue
        ex = sorted(x - r["exploratory"]["floor_us"] for r in rr for x in r["_lat"])
        expl["excess_by_dataset"][c] = {"n": len(ex), "floors_us": [r["exploratory"]["floor_us"] for r in rr], "excess_p50": nearest_rank(ex, 50),
                                        "excess_p99": nearest_rank(ex, 99), "excess_p99.9": nearest_rank(ex, 99.9), "excess_max": ex[-1],
                                        "excess_above": {str(t): sum(1 for x in ex if x > t) for t in (100, 250, 500, 1000)}}
    for name in HARNESS:
        ex = []
        for x, p in zip(hs[name]["per_run"], hs[name]["files"]):
            l, _ = lka_lateness_t(p)
            ex += [v - x["exploratory"]["floor_us"] for v in l]
        ex.sort()
        expl["excess_by_dataset"][name] = {"n": len(ex), "floors_us": [x["exploratory"]["floor_us"] for x in hs[name]["per_run"]], "excess_p50": nearest_rank(ex, 50),
                                           "excess_p99": nearest_rank(ex, 99), "excess_p99.9": nearest_rank(ex, 99.9), "excess_max": ex[-1],
                                           "excess_above": {str(t): sum(1 for x in ex if x > t) for t in (100, 250, 500, 1000)}}
    for r in runs:
        del r["_lat"]
    out = {"generated_by": "scripts/analyze-wake.py", "config_sha256": sha(args.config), "vcpu_map": {"file": cfg["variant_va"]["vcpu_map"], "sha256": sha(cfg["variant_va"]["vcpu_map"]), "mapping": vmap},
           "metric": "wake lateness, integer µs = woke - target (wakeprobe lateness_us; lka_steer ts_us - release_us); both CLOCK_MONOTONIC via bvq_now_us after bvq_sleep_until_us",
           "metric_differences": "lka_steer does its work after each wake and runs with actuator_gw and vehicle_plant on CPU 2; wakeprobe does no work; harness runs are 60 s (6000 wakes), wakeprobe runs 120 s (12000 wakes)",
           "runs": runs, "datasets": ds, "exploratory": expl, "harness": hs, "classification": cls, "underpowered_recommendation_A1s_primary": rec,
           "inputs_sha256": inputs, "thresholds_us": a["thresholds_us"], "primary_us": a["primary_us"], "secondary_us": a["secondary_us"],
           "underpowered_below": below, "confidence": a["confidence"]}
    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, "summary.json"), "w") as f:
        json.dump(out, f, indent=1, sort_keys=True)
    with open(os.path.join(args.out, "summary.md"), "w") as f:
        f.write(render_md(out))
    print(f"wrote {args.out}/summary.json and summary.md ({len(runs)} runs)")
    return 0


def fr(r):
    return "n/a" if r["rate"] is None else f"{r['rate']:.2f} [{r['lo']:.2f}, {r['hi']:.2f}]"


def frr(r):
    f = lambda x: "∞" if x is None else f"{x:.3f}"
    if not r["estimable"]:
        return r["note"] + (f"; lower bound {f(r['lo'])}" if r["lo"] is not None else "")
    return f"{r['ratio']:.3f} [{f(r['lo'])}, {f(r['hi'])}]"


def render_md(o):
    L = ["# A8c idle-wake attribution: generated summary", "", f"Generated by `{o['generated_by']}` from raw data (inputs and sha256 in summary.json). Metric: {o['metric']}.", "",
         f"Differences in definition/context: {o['metric_differences']}.", "",
         f"Observed vCPU mapping (guest CPU -> QEMU tid): {o['vcpu_map']['mapping']} (`{o['vcpu_map']['file']}`).", "", "## Runs", "",
         "| run | condition | CPU | valid | n | >500 | >1000 | >1500 | >2000 | p50 | p99 | p99.9 | max |", "|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for r in o["runs"]:
        s = r["stats"] or {}
        ab = s.get("above", {})
        bad = ",".join(k for k, b in r["validity"].items() if b is False and k != "valid")
        L.append(f"| `{r['run_id']}` | {r['condition']} | {r['cpu']} | {'valid' if r['validity']['valid'] else 'INVALID: ' + bad} | {s.get('n')} | {ab.get('500')} | {ab.get('1000')} | {ab.get('1500')} | {ab.get('2000')} | {s.get('p50')} | {s.get('p99')} | {s.get('p99.9')} | {s.get('max')} |")
    L += ["", "## Datasets (valid runs pooled only within their own dataset) and harness sets", "",
          "| dataset | runs | n | >500 | >1000 | >1500 | >2000 | p50 | p99 | p99.9 | max | rate >1000 per 100k [95 %] | rate >500 per 100k [95 %] | underpowered >1000 / >500 |",
          "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    rows = [(k, len(v["runs"]), v["stats"]) for k, v in o["datasets"].items()] + [(k, len(v["files"]), v["stats"]) for k, v in o["harness"].items()]
    for name, nr, s in rows:
        if not s:
            L.append(f"| {name} | {nr} | 0 | | | | | | | | | | | |")
            continue
        ab = s["above"]
        L.append(f"| {name} | {nr} | {s['n']} | {ab['500']} | {ab['1000']} | {ab['1500']} | {ab['2000']} | {s['p50']} | {s['p99']} | {s['p99.9']} | {s['max']} | {fr(s['rate_per_100k']['1000'])} | {fr(s['rate_per_100k']['500'])} | {s['underpowered']['1000']} / {s['underpowered']['500']} |")
    L += ["", "## Classification (pre-registered boundaries, docs/VEHICLE_HARNESS.md §13.1)", ""]
    for t, lab in ((str(o["primary_us"]), "PRIMARY > 1000 µs"), (str(o["secondary_us"]), "SECONDARY > 500 µs")):
        L += [f"### {lab}", "", "| comparison | rate A [95 %] per 100k | rate B [95 %] per 100k | rate ratio A/B [95 %] | classification |", "|---|---|---|---|---|"]
        for name, c in o["classification"]["harness"][t].items():
            L.append(f"| idle-wake hypothesis: A1s vs {name} | {fr(c['A1s'])} | {fr(c['harness'])} | {frr(c['rate_ratio_A1s_over_harness'])} | {c['classification']} |")
        for name, c in o["classification"]["comparisons"][t].items():
            x, ref = name.split(" vs ")
            if x not in c:
                L.append(f"| {name} | | | | {c['classification']} |")
                continue
            L.append(f"| {name} | {fr(c[x])} | {fr(c[ref])} | {frr(c['rate_ratio'])} | {c['classification']} |")
        L.append("")
    rec = o["underpowered_recommendation_A1s_primary"]
    L += ["Underpowered recommendation (A1s, > 1000 µs): " + ("not needed (A1s has at least the required events)" if rec is None else
          f"{rec['k']} events in {rec['n']} wakes; about {rec['additional_runs_of_12000_wakes']} additional 120 s runs would be needed ({rec['basis']}); not run."), ""]
    e = o["exploratory"]
    f = e["floor_vs_guest_time"]
    L += ["## EXPLORATORY (post hoc, not pre-registered; no classification drawn from it)", "",
          f"Per-run floor (minimum wake lateness) against guest CLOCK_MONOTONIC time of the run's first target, {f['n_points']} runs of this guest boot (A8c wake runs and A8b H-3 harness runs): "
          f"least-squares line floor = {f['fit_intercept_us']} + {f['fit_slope_us_per_s']} × t µs, max |residual| {f['fit_max_abs_residual_us']} µs.", "",
          "| run | first target (guest s) | floor µs |", "|---|---|---|"]
    L += [f"| `{p['run']}` | {p['first_target_s']} | {p['floor_us']} |" for p in f["points"]]
    L += ["", "A8 R-A (previous guest boot, not in the fit): " + "; ".join(f"{x['file']} t {x['first_target_s']} s floor {x['floor_us']} µs" for x in e["A8_RA_other_boot"]), "",
          "Lateness above each run's own floor (excess = lateness − run minimum), per dataset:", "",
          "| dataset | n | floors µs | excess p50 | p99 | p99.9 | max | excess >100 | >250 | >500 | >1000 |", "|---|---|---|---|---|---|---|---|---|---|---|"]
    for name, x in e["excess_by_dataset"].items():
        ab = x["excess_above"]
        L.append(f"| {name} | {x['n']} | {', '.join(map(str, x['floors_us']))} | {x['excess_p50']} | {x['excess_p99']} | {x['excess_p99.9']} | {x['excess_max']} | {ab['100']} | {ab['250']} | {ab['500']} | {ab['1000']} |")
    L.append("")
    L += ["## Host per dataset (observed mapping; not used in any classification)", "",
          "| dataset | guest CPU | tid | run_delay ms/s (min-max over runs) | max run_delay per 100 ms | nonvol cs/s | migrations | host freq kHz (dataset) |", "|---|---|---|---|---|---|---|---|"]
    for name, v in o["datasets"].items():
        h = v["host"]
        if not h:
            L.append(f"| {name} | (no sampler) | | | | | | |")
            continue
        for g, t in h["vcpu_threads"].items():
            L.append(f"| {name} | {g[-1]} | {','.join(map(str, t['tids']))} | {t['run_delay_ms_per_s'][0]}–{t['run_delay_ms_per_s'][1]} | {t['run_delay_max_ms_per_100ms'][0]}–{t['run_delay_max_ms_per_100ms'][1]} | {t['nonvol_cs_per_s'][0]}–{t['nonvol_cs_per_s'][1]} | {t['migrations'][0]}–{t['migrations'][1]} | {h['freq_khz_range'][0]}–{h['freq_khz_range'][1]} |")
    return "\n".join(L) + "\n"


if __name__ == "__main__":
    sys.exit(main())
