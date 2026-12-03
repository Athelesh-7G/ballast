#!/usr/bin/env python3
"""scripts/analyze-a8e.py: A8e analysis (Prompt 14; pre-registered in docs/VEHICLE_HARNESS.md §15.1). Standard library.
Reads results/raw/a8e/a8e-{V0a,V1,V0b,CHOT}-*/ (scripts/run-a8e.sh; results/raw/a8e/functional/ is never read) and
results/raw/a8e/a8e-W{K2,K3}-*/ (scripts/run-wake.sh --study a8e), config/a8e.json and config/wake-a8e.json.
Writes results/qnx/a8e/summary.json and summary.md (or --out DIR).

Harness metric: lka wake lateness per cycle = ts_us - release_us (lka_steer.csv; scripts/analyze-harness.py), cut by
the WRAP RULE (scripts/lib/a8e_logic.py) into segments with their own floor; EXCESS = lateness - segment floor; events
strictly above 500 (primary), 250 and 1000 µs per 100000 included cycles with exact Poisson 95 % intervals. LATE and
warnings from actuator_gw.csv (late, warn = e2e > warn_us); e2e and rx_delay over FRESH rows (as in A8)."""
import argparse, csv, glob, hashlib, importlib.util, json, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "lib"))
import a8e_logic as L  # noqa: E402
import exactci  # noqa: E402
spec = importlib.util.spec_from_file_location("aw", os.path.join(HERE, "analyze-wake.py"))
aw = importlib.util.module_from_spec(spec); spec.loader.exec_module(aw)
spec = importlib.util.spec_from_file_location("his", os.path.join(HERE, "host-idle-snapshot.py"))
his = importlib.util.module_from_spec(spec); spec.loader.exec_module(his)
RAW = "results/raw/a8e"
E2E_MODE = "all"
INPUTS = []


def kv(path):
    d = {}
    if os.path.exists(path):
        INPUTS.append(path)
        for line in open(path):
            if "=" in line and not line.startswith("#"):
                k, v = line.rstrip("\n").split("=", 1)
                d[k] = v
    return d


def csv_rows(path):
    INPUTS.append(path)
    with open(path) as f:
        return list(csv.DictReader(l for l in f if not l.startswith("#")))


def snaps(path):
    if not os.path.exists(path):
        return []
    INPUTS.append(path)
    return [json.loads(l) for l in open(path) if l.strip()]


def pstats(vals):
    v = sorted(vals)
    return {"n": len(v), "p50": L.nearest_rank(v, 50), "p99": L.nearest_rank(v, 99), "p99.9": L.nearest_rank(v, 99.9), "max": v[-1] if v else None}


def host_view(sn):
    if len(sn) != 2:
        return None
    d = aw.idle_delta_summary(sn[0], sn[1])
    return {"deep_usage_total": d["deep_usage_total"], "deep_time_frac_vcpu_cpus_mean": d["deep_time_frac_vcpu_cpus_mean"],
            "temp_max_c": d["temp_max_c"], "freq_khz_cpus_0246": [f for c in ("0", "2", "4", "6") for f in d["freq_khz"][c]], "elapsed_s": d["elapsed_s"]}


def harness_run(d, cfg):
    m = kv(os.path.join(d, "meta.txt"))
    hd = os.path.join(d, "harness")
    if not all(os.path.exists(os.path.join(hd, f)) for f in ("lka_steer.csv", "actuator_gw.csv", "vehicle_plant.csv")):
        return {"run_id": m.get("run_id"), "condition": m.get("condition"), "boot_id": m.get("boot_id"), "keephot": m.get("keephot"),
                "validity": {"outputs_present": False, "valid": False}, "stop_reason": m.get("stop_reason"), "missing_outputs": True}
    pm = {p: kv(os.path.join(hd, f"{p}.meta")) for p in ("lka_steer", "actuator_gw", "vehicle_plant")}
    lr = sorted(csv_rows(os.path.join(hd, "lka_steer.csv")), key=lambda r: int(r["cycle"]))
    gr = csv_rows(os.path.join(hd, "actuator_gw.csv"))
    INPUTS.append(os.path.join(hd, "vehicle_plant.csv"))
    a = cfg["analysis"]
    lat = [int(r["ts_us"]) - int(r["release_us"]) for r in lr]
    w = L.wrap_rule(lat, a["wrap_block"], a["wrap_jump_us"])
    th = [a["primary_excess_us"]] + a["secondary_excess_us"]
    es = L.excess_stats(w, th)
    t0 = int(pm["lka_steer"]["t0_us"])
    span = (int(lr[-1]["ts_us"]) - t0 + 10000) / 1e6 if lr else 0.0
    sn = snaps(os.path.join(d, "idle.jsonl"))
    temps = [his.max_temp_c(s) for s in sn]
    hot = m.get("condition") == "V1"
    v = L.harness_validity(m, pm, {"lka_steer": len(lr), "actuator_gw": len(gr)}, span, temps, cfg, hot)
    fresh = [r for r in gr if r["fresh"] == "1"]
    ncyc = len(gr)
    win = [sum(1 for r in gr if k <= int(r["cycle"]) < k + a["warn_window_cycles"] and r["warn"] == "1") for k in range(0, ncyc, a["warn_window_cycles"])]
    seg_pts = [{"start": s, "end": e, "floor_us": f, "t_s": int(lr[s]["release_us"]) / 1e6} for (s, e), f in zip(w["segments"], w["floors_us"])]
    for p in ("harness-readback.txt", "keephot-hold.txt", "keephot-readback.txt", "keephot-stop.txt"):
        if os.path.exists(os.path.join(d, p)):
            INPUTS.append(os.path.join(d, p))
    return {"run_id": m.get("run_id"), "condition": m.get("condition"), "harness_run_id": m.get("harness_run_id"), "boot_id": m.get("boot_id"),
            "keephot": m.get("keephot"), "validity": v, "guest_t0_s": t0 / 1e6, "cycles": ncyc,
            "late": sum(r["late"] == "1" for r in gr), "warn": sum(r["warn"] == "1" for r in gr), "max_warn_per_window": max(win) if win else 0,
            "e2e_us_fresh": pstats(int(r["e2e_us"]) for r in fresh), "rx_delay_us_fresh": pstats(int(r["rx_delay_us"]) for r in fresh),
            **({"e2e_us_all": pstats(int(r["e2e_us"]) for r in gr if r["e2e_us"] not in ("", None) and int(r["e2e_us"]) >= 0),
                "no_e2e": sum(1 for r in gr if r["e2e_us"] in ("", None) or int(r["e2e_us"]) < 0)} if E2E_MODE == "all" else {}),
            "lka_wake_lateness_us": pstats(lat), "wraps": len(w["wraps"]), "wrap_blocks": w["wraps"], "excluded_wakes": w["n_excluded"],
            "segments": seg_pts, "excess": es, "work_iters": int(pm["lka_steer"].get("work_iters", 0)),
            "calib_round_medians_us": pm["lka_steer"].get("calib_round_medians_us"),
            "placement_self": {p: pm[p].get("placement") for p in pm}, "placement_readback": m.get("placement_readback"),
            "keephot_readbacks": {k: m.get(k) for k in ("keephot_start_readback", "keephot_mid_readback", "keephot_stop")}, "host": host_view(sn)}


def wake_run(d, wcfg, cfg):
    m = kv(os.path.join(d, "meta.txt"))
    f = glob.glob(os.path.join(d, "guest", "*_wake_cpu*.csv"))
    hdr, rows = aw.read_wake_csv(f[0]) if len(f) == 1 else ({}, [])
    if len(f) == 1:
        INPUTS.append(f[0])
    sn = snaps(os.path.join(d, "idle.jsonl"))
    logp = f"results/logs/a8e-run-{m.get('run_id')}.txt"
    tlog = open(logp).read() if os.path.exists(logp) else ""
    if tlog:
        INPUTS.append(logp)
    cond = wcfg["conditions"][m["condition"]]
    v = aw.a8d_validity(m, hdr, rows, None, tlog, sn, wcfg, cond)
    v["boot"] = m.get("boot_id") == cfg["analysis"]["boot_id"]
    v["valid"] = all(x for k, x in v.items() if k != "valid")
    a = cfg["analysis"]
    lat = [wk - tg for _, tg, wk in rows]
    w = L.wrap_rule(lat, a["wrap_block"], a["wrap_jump_us"])
    es = L.excess_stats(w, [a["primary_excess_us"]] + a["secondary_excess_us"])
    seg_pts = [{"start": s, "end": e, "floor_us": fl, "t_s": rows[s][1] / 1e6} for (s, e), fl in zip(w["segments"], w["floors_us"])]
    return {"run_id": m.get("run_id"), "condition": "W-" + m["condition"], "cpu": int(m["cpu"]), "boot_id": m.get("boot_id"), "validity": v,
            "wakes": len(rows), "lateness_us": pstats(lat), "wraps": len(w["wraps"]), "excluded_wakes": w["n_excluded"], "segments": seg_pts,
            "excess": es, "rate_excess_500": exactci.rate_per(es["above"]["500"], es["n"], 100000) if es["n"] else None, "host": host_view(sn),
            "spinhot_lines": [l for l in tlog.splitlines() if l.startswith("spinhot")][:4]}


def cal_run(d, cfg):
    m = kv(os.path.join(d, "meta.txt"))
    f = [x for x in glob.glob(os.path.join(d, "guest", "*_calprobe_*.csv")) if not x.endswith("_exec.csv")]
    hdr, reps = {}, []
    if len(f) == 1:
        for line in open(f[0]):
            if line.startswith("# ") and "=" in line:
                k, v = line[2:].rstrip("\n").split("=", 1)
                hdr[k] = v
        ex = {}
        for r in csv_rows(f[0][:-4] + "_exec.csv"):
            ex.setdefault(int(r["rep"]), []).append(int(r["exec_us"]))
        for r in csv_rows(f[0]):
            e = sorted(ex.get(int(r["rep"]), []))
            reps.append({"rep": int(r["rep"]), "calib_rc": int(r["calib_rc"]), "work_iters": int(r["work_iters"]),
                         "calib_medians_us": [int(r["calib_med0_us"]), int(r["calib_med1_us"]), int(r["calib_med2_us"])],
                         "exec_n": len(e), "exec_p50_us": L.nearest_rank(e, 50), "exec_max_us": e[-1] if e else None})
    sn = snaps(os.path.join(d, "idle.jsonl"))
    temps = [his.max_temp_c(s) for s in sn]
    v = L.calprobe_validity(m, hdr, reps, temps, cfg)
    c = cfg["analysis"]["calibration"]
    verdict = L.calibration_verdict([r["work_iters"] for r in reps], [r["exec_p50_us"] for r in reps], c["max_spread_rel"], c["min_within"], c["target_us"], c["tolerance_rel"]) if len(reps) == 30 else None
    for p in ("keephot-hold.txt", "keephot-readback.txt", "keephot-stop.txt"):
        if os.path.exists(os.path.join(d, p)):
            INPUTS.append(os.path.join(d, p))
    return {"run_id": m.get("run_id"), "condition": "C-hot", "boot_id": m.get("boot_id"), "validity": v, "header": {k: hdr.get(k) for k in ("placement", "mlockall", "config_sha256", "period_us", "work_us")},
            "reps": reps, "verdict": verdict, "host": host_view(sn)}


def pool(runs, cfg):
    a = cfg["analysis"]
    if not runs:
        return None
    k = {t: sum(r["excess"]["above"][t] for r in runs) for t in runs[0]["excess"]["above"]}
    n = sum(r["excess"]["n"] for r in runs)
    return {"runs": [r["run_id"] for r in runs], "n_included": n, "cycles": sum(r["cycles"] for r in runs),
            "excluded_wakes": sum(r["excluded_wakes"] for r in runs), "wraps": sum(r["wraps"] for r in runs),
            "excess_above": k, "rate_per_100k": {t: exactci.rate_per(k[t], n, 100000, 1 - a["confidence"]) for t in k},
            "late": sum(r["late"] for r in runs), "warn": sum(r["warn"] for r in runs),
            "max_warn_per_window": max(r["max_warn_per_window"] for r in runs),
            "excess_p50_max_per_run": [[r["excess"]["p50"], r["excess"]["p99.9"], r["excess"]["max"]] for r in runs],
            "e2e_max_per_run": [r["e2e_us_fresh"]["max"] for r in runs], "e2e_p99_9_per_run": [r["e2e_us_fresh"]["p99.9"] for r in runs],
            **({"e2e_all_max_per_run": [r["e2e_us_all"]["max"] for r in runs], "e2e_all_p99_9_per_run": [r["e2e_us_all"]["p99.9"] for r in runs],
                "no_e2e": sum(r["no_e2e"] for r in runs)} if E2E_MODE == "all" else {})}


def sha(p):
    return hashlib.sha256(open(p, "rb").read()).hexdigest()


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="results/qnx/a8e")
    ap.add_argument("--raw", default="results/raw/a8e", help="raw directory (tests only; default results/raw/a8e)")
    ap.add_argument("--e2e-mode", choices=("all", "fresh"), default="all",
                    help="all (A9r correction, default): e2e over ALL cycles with an e2e value as the primary columns, fresh-only "
                         "secondary; fresh: the A8e output as committed (reproduces results/qnx/a8e/summary.*)")
    args = ap.parse_args(argv)
    global RAW
    RAW = args.raw
    global E2E_MODE
    E2E_MODE = args.e2e_mode
    cfg = json.load(open("config/a8e.json")); wcfg = json.load(open(cfg["wake_exploratory"]["config"]))
    a = cfg["analysis"]; alpha = 1 - a["confidence"]
    hr = [harness_run(d, cfg) for d in sorted(glob.glob(os.path.join(RAW, "a8e-V*-*")))]
    wr = [wake_run(d, wcfg, cfg) for d in sorted(glob.glob(os.path.join(RAW, "a8e-WK*-*")))]
    cr = [cal_run(d, cfg) for d in sorted(glob.glob(os.path.join(RAW, "a8e-CHOT-*")))]
    val = lambda c: [r for r in hr if r["condition"] == c and r["validity"]["valid"]]
    ds = {c: pool(val(c), cfg) for c in ("V0a", "V1", "V0b")}
    ds["V0"] = pool(val("V0a") + val("V0b"), cfg)
    P = str(a["primary_excess_us"])
    kk = lambda c, t=P: {"k": ds[c]["excess_above"][t], "n": ds[c]["n_included"]}
    st = L.stability(kk("V0a"), kk("V0b"), alpha) if ds["V0a"] and ds["V0b"] else {"stable": False, "note": "V0a or V0b has no valid run"}
    cls = {}
    for t in [P] + [str(x) for x in a["secondary_excess_us"]]:
        if ds["V1"] and ds["V0"]:
            cls[t] = {"V1": exactci.rate_per(ds["V1"]["excess_above"][t], ds["V1"]["n_included"], 100000, alpha),
                      "V0": exactci.rate_per(ds["V0"]["excess_above"][t], ds["V0"]["n_included"], 100000, alpha),
                      "rate_ratio_V1_over_V0": aw.rate_ratio_a8d(ds["V1"]["excess_above"][t], ds["V1"]["n_included"], ds["V0"]["excess_above"][t], ds["V0"]["n_included"], alpha),
                      "classification": L.classify(kk("V1", t), kk("V0", t), st["stable"], a["underpowered_below"], alpha)}
    v1 = [r for r in hr if r["condition"] == "V1"]
    vv = L.validation_verdict([{"valid": r["validity"]["valid"], "late": r.get("late", 0), "warn": r.get("warn", 0),
                                "placement_ok": r.get("placement_readback") == "OK" and r["validity"].get("self_reported_placement", False)} for r in v1],
                              cls.get(P, {}).get("classification"), cfg["conditions"]["V1"]["runs"])
    bounds = {}
    for c in ("V1", "V0"):
        if ds[c]:
            for what in ("warn", "late"):
                p = L.upper_one_sided(ds[c][what], ds[c]["cycles"], alpha)
                bounds[f"{c}_{what}"] = dict(L.window_bounds(p, a["warn_window_cycles"], a["windows_for_rollback"]), k=ds[c][what], n_cycles=ds[c]["cycles"])
    a8b = json.load(open("results/qnx/a8b/summary.json"))
    cal_ref = {s: x["calprobe"][s]["work_iters"]["spread_rel_to_median"] for x in a8b["runs"] if x["scenario"] == "CAL" for s in ("C-idle", "C-load")}
    pts = [(s["t_s"], s["floor_us"]) for r in hr + wr if r["validity"]["valid"] and r["boot_id"] == a["boot_id"] for s in r["segments"]]
    up = L.unwrap_floors(pts)
    fit = L.linfit(up) if len(up) >= 2 else None
    if fit:
        fit = dict(fit, slope_us_per_s=round(fit["slope"], 6), intercept_us=round(fit["intercept"], 3), max_abs_residual_us=round(fit["max_abs_residual"], 3),
                   seconds_per_1000us=round(1000 / fit["slope"], 1) if fit["slope"] else None, boot_id=a["boot_id"], points=[[t, f] for t, f in up], method=a["_floor_fit"])
    INPUTS.extend(["config/a8e.json", cfg["wake_exploratory"]["config"], "results/qnx/a8b/summary.json"])
    o = {"generated_by": "scripts/analyze-a8e.py", "pre_registration": "docs/VEHICLE_HARNESS.md §15.1", "config_sha256": sha("config/a8e.json"),
         "metric": "lka wake lateness EXCESS above the segment floor (WRAP RULE: blocks of 100 wakes, wrap between blocks whose minima differ by > 500 µs, the two blocks excluded); events strictly above the threshold per 100000 included cycles",
         "harness_runs": hr, "wake_runs": wr, "calibration_runs": cr, "datasets": ds, "stability": st, "classification": cls,
         "validation": vv, "zero_event_bounds": bounds, "calibration_reference_a8b": cal_ref, "floor_fit_new_boot": fit,
         "inputs_sha256": {p: sha(p) for p in sorted(set(INPUTS))}}
    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, "summary.json"), "w") as f:
        json.dump(o, f, indent=1, sort_keys=True, ensure_ascii=False); f.write("\n")
    with open(os.path.join(args.out, "summary.md"), "w") as f:
        f.write(render(o, cfg))
    print(f"wrote {args.out}/summary.json and summary.md ({len(hr)} harness, {len(wr)} wake, {len(cr)} calibration runs)")


def fr(x):
    return f"{x['rate']:.2f} [{x['lo']:.2f}, {x['hi']:.2f}]"


def frr(x):
    return f"{x['ratio']:.3f} [{x['lo']:.3f}, {x['hi']:.3f}]" if x["estimable"] else x["note"] + (f" (upper {x['hi']:.4f})" if x.get("hi") is not None else "")


def render(o, cfg):
    a = cfg["analysis"]
    L_ = ["# A8e keep-hot validation with the real harness: generated summary", "",
          f"Generated by `{o['generated_by']}` from raw data (inputs and sha256 in summary.json). Pre-registration: {o['pre_registration']}. Metric: {o['metric']}.", "",
          "## Harness runs", "",
          "| run | condition | valid | keep-hot | guest t0 s | cycles | wraps | excluded wakes | segment floors µs | excess >250 | >500 | >1000 | excess p50/p99.9/max | LATE | warnings | max warn/100 cycles | e2e p50/p99/p99.9/max | rx_delay p50/p99/max | readback harness / keep-hot | deep entries | deep frac 0,2,4,6 | temp °C start/end |",
          "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for r in o["harness_runs"]:
        if r.get("missing_outputs"):
            L_.append(f"| `{r['run_id']}` | {r['condition']} | INVALID: outputs missing ({r.get('stop_reason')}) |" + " |" * 19); continue
        e = r["excess"]; h = r["host"] or {}; g = r["e2e_us_fresh"]; x = r["rx_delay_us_fresh"]; kr = r["keephot_readbacks"]
        bad = [k for k, v in r["validity"].items() if v is False]
        L_.append(f"| `{r['run_id']}` | {r['condition']} | {'valid' if r['validity']['valid'] else 'INVALID: ' + ','.join(bad)} | {r['keephot']} | {r['guest_t0_s']} | {r['cycles']} | {r['wraps']} | {r['excluded_wakes']} | "
                  f"{', '.join(str(s['floor_us']) for s in r['segments'])} | {e['above']['250']} | {e['above']['500']} | {e['above']['1000']} | {e['p50']}/{e['p99.9']}/{e['max']} | {r['late']} | {r['warn']} | {r['max_warn_per_window']} | "
                  f"{g['p50']}/{g['p99']}/{g['p99.9']}/{g['max']} | {x['p50']}/{x['p99']}/{x['max']} | {r['placement_readback']} / {kr['keephot_mid_readback'] or '-'} | {h.get('deep_usage_total')} | "
                  f"{('%.4f' % h['deep_time_frac_vcpu_cpus_mean']) if h else ''} | {'/'.join('%.0f' % t for t in h.get('temp_max_c', []))} |")
    L_ += ["", "## Datasets (valid runs; V0 = V0a + V0b, used only if V0a and V0b agree; nothing else pooled)", "",
           "| dataset | runs | cycles | included cycles | wraps | excluded | excess >250 | >500 | >1000 | rate >500 per 100k [95 %] | rate >250 | rate >1000 | LATE | warnings | max warn/100 cycles | e2e max per run | e2e p99.9 per run |",
           "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for c in ("V0a", "V1", "V0b", "V0"):
        d = o["datasets"][c]
        if not d:
            L_.append(f"| {c} | 0 | | | | | | | | | | | | | | | |"); continue
        q = d["rate_per_100k"]; k = d["excess_above"]
        L_.append(f"| {c} | {len(d['runs'])} | {d['cycles']} | {d['n_included']} | {d['wraps']} | {d['excluded_wakes']} | {k['250']} | {k['500']} | {k['1000']} | {fr(q['500'])} | {fr(q['250'])} | {fr(q['1000'])} | "
                  f"{d['late']} | {d['warn']} | {d['max_warn_per_window']} | {', '.join(map(str, d['e2e_max_per_run']))} | {', '.join(map(str, d['e2e_p99_9_per_run']))} |")
    if E2E_MODE == "all":
        L_ += ["", "## e2e over ALL cycles (A9r correction; primary from A9r on: the e2e columns above are fresh-only)", "",
               "| run | condition | cycles | LATE | warnings | no e2e | e2e ALL p50/p99/p99.9/max µs | e2e fresh-only p50/p99/p99.9/max µs |", "|---|---|---|---|---|---|---|---|"]
        for r in o["harness_runs"]:
            if r.get("missing_outputs"):
                continue
            ga, gf = r["e2e_us_all"], r["e2e_us_fresh"]
            L_.append(f"| `{r['run_id']}` | {r['condition']} | {r['cycles']} | {r['late']} | {r['warn']} | {r['no_e2e']} | {ga['p50']}/{ga['p99']}/{ga['p99.9']}/{ga['max']} | {gf['p50']}/{gf['p99']}/{gf['p99.9']}/{gf['max']} |")
    st = o["stability"]
    L_ += ["", "## Session stability (V0a vs V0b, primary)", "",
           (f"V0a {fr(st['V0a'])}, V0b {fr(st['V0b'])} per 100k; intervals {'overlap: STABLE' if st['stable'] else 'do not overlap: UNSTABLE (the comparison is INCONCLUSIVE)'}." if "V0a" in st else st.get("note", "")),
           "", "## Classification V1 vs V0 (pre-registered boundaries)", "",
           "| threshold | V1 rate per 100k [95 %] | V0 rate per 100k [95 %] | rate ratio V1/V0 [95 %] | classification |", "|---|---|---|---|---|"]
    for t, x in o["classification"].items():
        lab = f"excess > {t} µs" + (" (PRIMARY)" if t == str(a["primary_excess_us"]) else " (secondary)")
        L_.append(f"| {lab} | {fr(x['V1'])} | {fr(x['V0'])} | {frr(x['rate_ratio_V1_over_V0'])} | {x['classification']} |")
    vv = o["validation"]
    L_ += ["", "## VALIDATION CRITERION (P-A8-7, P-A8-9)", "", f"Verdict: **{vv['verdict']}** ({vv['n_v1_runs']} V1 runs).", ""]
    names = {"1_zero_late_and_warnings": "(1) all 8 V1 runs have 0 LATE cycles and 0 warnings", "2_primary_decreases": "(2) V1-vs-V0 primary classification is DECREASES",
             "3_placement_kept": "(3) harness placements and priorities kept in every V1 run", "4_all_valid": "(4) every V1 run is valid"}
    for k, v in vv["parts"].items():
        L_.append(f"- {names[k]}: {'met' if v else 'not met'}")
    L_ += ["", "## Upper bounds (one-sided exact 95 %, per cycle) and implied window bounds", "",
           "| dataset / event | count | cycles | upper bound per cycle | P(window of 100 cycles has >= 1) | P(>= 1 of 10 windows) |", "|---|---|---|---|---|---|"]
    for k, b in o["zero_event_bounds"].items():
        L_.append(f"| {k} | {b['k']} | {b['n_cycles']} | {b['p_cycle']:.3e} | {b['p_window']:.4f} | {b['p_false_rollback_10_windows']:.4f} |")
    L_ += ["", "## Calibration under keep-hot (C-hot)", ""]
    for c in o["calibration_runs"]:
        bad = [k for k, v in c["validity"].items() if v is False]
        L_ += [f"Run `{c['run_id']}`: {'valid' if c['validity']['valid'] else 'INVALID: ' + ','.join(bad)}; placement `{c['header']['placement']}`.", "",
               "| rep | work_iters | calibration round medians µs | exec p50 µs | exec max µs |", "|---|---|---|---|---|"]
        for r in c["reps"]:
            L_.append(f"| {r['rep']} | {r['work_iters']} | {', '.join(map(str, r['calib_medians_us']))} | {r['exec_p50_us']} | {r['exec_max_us']} |")
        v = c["verdict"]
        if v:
            L_ += ["", f"CALIBRATION CRITERION: spread/median of the 30 counts {v['spread_rel_to_median']:.4f} (limit {v['max_rel']}, [ASSUMPTION]); per-repetition execution p50 within 15 % of 1000 µs: {v['within_15pct']} of 30 (need {v['min_within']}). Verdict: **{v['verdict']}**. "
                   f"A8b reference (`results/qnx/a8b/summary.json`): C-idle {o['calibration_reference_a8b']['C-idle']:.3f}, C-load {o['calibration_reference_a8b']['C-load']:.3f}."]
    L_ += ["", "## W-K2 / W-K3 (EXPLORATORY, never pooled)", "",
           "| run | condition | guest CPU | valid | wakes | wraps | excluded | segment floors µs | excess >250 | >500 | >1000 | excess p50/p99.9/max | rate >500 per 100k [95 %] | deep entries | temp °C start/end |",
           "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for r in o["wake_runs"]:
        e = r["excess"]; h = r["host"] or {}
        bad = [k for k, v in r["validity"].items() if v is False]
        L_.append(f"| `{r['run_id']}` | {r['condition']} | {r['cpu']} | {'valid' if r['validity']['valid'] else 'INVALID: ' + ','.join(bad)} | {r['wakes']} | {r['wraps']} | {r['excluded_wakes']} | {', '.join(str(s['floor_us']) for s in r['segments'])} | "
                  f"{e['above']['250']} | {e['above']['500']} | {e['above']['1000']} | {e['p50']}/{e['p99.9']}/{e['max']} | {fr(r['rate_excess_500']) if r['rate_excess_500'] else ''} | {h.get('deep_usage_total')} | {'/'.join('%.0f' % t for t in h.get('temp_max_c', []))} |")
    f = o["floor_fit_new_boot"]
    L_ += ["", f"## Floor line of the new guest boot (EXPLORATORY; boot {a['boot_id']})", "",
           (f"floor = {f['intercept_us']} + {f['slope_us_per_s']} × t µs ({f['n_points']} segment floors, max |residual| {f['max_abs_residual_us']} µs; {f['seconds_per_1000us']} s per 1000 µs). Method: {f['method']}." if f else "no fit (fewer than 2 points)"), ""]
    return "\n".join(L_) + "\n"


if __name__ == "__main__":
    main()
