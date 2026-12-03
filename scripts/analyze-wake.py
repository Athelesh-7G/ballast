#!/usr/bin/env python3
"""scripts/analyze-wake.py: A8c idle-wake attribution analysis (Prompt 12 Task 5.4 + Amendment 1 items 4-6).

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


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--raw", default="results/raw/a8c")
    ap.add_argument("--config", default="config/wake.json")
    ap.add_argument("--out", default="results/qnx/a8c")
    args = ap.parse_args(argv)
    os.chdir(REPO)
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
