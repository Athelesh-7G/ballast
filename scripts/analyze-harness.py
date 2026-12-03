#!/usr/bin/env python3
"""A8: analyse vehicle-harness runs (results/raw/a8/<run_id>/) into results/qnx/a8/summary.{md,json}.

    analyze-harness.py RUN_ID... [--exclude RUN_ID ...] [--out DIR]

Evidence class of every number: E-Q (measured in the QNX guest). Percentiles are nearest-rank.
Inputs per run: lka_steer.csv/.meta (absent when lka was killed), actuator_gw.csv/.meta, vehicle_plant.csv/.meta.
Standard library only.
"""
import argparse
import csv
import hashlib
import json
import math
import os
import sys

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
RAW = os.path.join(REPO, "results", "raw", "a8")
E2E_MODE = "all"


def nr(vals, p):
    """nearest-rank percentile"""
    if not vals:
        return None
    s = sorted(vals)
    k = max(1, math.ceil(p / 100.0 * len(s)))
    return s[k - 1]


def stats(vals):
    if not vals:
        return {"n": 0}
    return {"n": len(vals), "min": min(vals), "p50": nr(vals, 50), "p95": nr(vals, 95), "p99": nr(vals, 99), "max": max(vals)}


def meta(path):
    d = {}
    if not os.path.exists(path):
        return None
    for line in open(path, encoding="utf-8"):
        if "=" in line:
            k, v = line.rstrip("\n").split("=", 1)
            d[k] = v
    return d


def rows(path):
    if not os.path.exists(path):
        return None
    with open(path, newline="", encoding="utf-8") as f:
        return list(csv.DictReader(f))


def sha(path):
    return hashlib.sha256(open(path, "rb").read()).hexdigest() if os.path.exists(path) else None


def analyse(run_id):
    d = os.path.join(RAW, run_id)
    scen = run_id.split("-")[1]
    lm, gm, pm = meta(os.path.join(d, "lka_steer.meta")), meta(os.path.join(d, "actuator_gw.meta")), meta(os.path.join(d, "vehicle_plant.meta"))
    lr, gr, pr = rows(os.path.join(d, "lka_steer.csv")), rows(os.path.join(d, "actuator_gw.csv")), rows(os.path.join(d, "vehicle_plant.csv"))
    files = {f: sha(os.path.join(d, f)) for f in sorted(os.listdir(d))}
    t0 = int(gm["t0_us"])
    period = 10000
    deadline = 5000
    cps = int(gm["cycles_per_sec"])
    ncyc = int(gm["final_cycle"]) + 1
    out = {"run_id": run_id, "scenario": scen, "files_sha256": files, "t0_us": t0, "cycles_planned": ncyc,
           "boot_id": gm["boot_id"], "config_sha256": gm["config_sha256"],
           "placement": {"lka_steer": lm["placement"] if lm else "n/a (killed: no meta)", "actuator_gw": gm["placement"], "vehicle_plant": pm["placement"]},
           "mlockall": {"lka_steer": lm["mlockall"] if lm else None, "actuator_gw": gm["mlockall"], "vehicle_plant": pm["mlockall"]},
           "complete": {"lka_steer": (lm["complete"] == "1") if lm else False, "actuator_gw": gm["complete"] == "1", "vehicle_plant": pm["complete"] == "1"},
           "rows": {"lka_steer": len(lr) if lr is not None else 0, "actuator_gw": len(gr), "vehicle_plant": len(pr)}}
    # ---- lka
    if lr is not None:
        lat = [int(r["ts_us"]) - int(r["release_us"]) for r in lr]
        out["lka"] = {
            "compute_us": stats([int(r["compute_us"]) for r in lr if r["injected"] == "0"]),
            "wake_lateness_us": stats(lat),
            "visible_to_post_publish_us": stats([int(r["post_publish_us"]) - int(r["visible_us"]) for r in lr if int(r["post_publish_us"]) >= 0]),
            "stale_plant": sum(r["stale_plant"] == "1" for r in lr), "inactive": sum(r["inactive"] == "1" for r in lr),
            "cmd_lost": int(lr[-1]["cmd_lost"]) if lr else 0, "injected_cycles": [int(r["cycle"]) for r in lr if r["injected"] == "1"],
            "work_part_us": stats([int(r["compute_us"]) - (int(r["ts_us"]) - int(r["release_us"])) for r in lr if r["injected"] == "0"]),
            "work_iters": int(lm["work_iters"]), "calibration": {k: lm[k] for k in ("calib_round_medians_us", "calib_2e6_iters_us") if k in lm},
        }
    # ---- gw
    fresh = [r for r in gr if r["fresh"] == "1"]
    late = [r for r in gr if r["late"] == "1"]
    handl = {}
    for r in gr:
        handl[r["ts_us"]] = int(r["handler_cycles"])
    trans, prev = [], "ACTIVE"
    for r in gr:
        if r["fn_state"] != prev:
            c = int(r["cycle"])
            trans.append({"cycle": c, "release_ms_after_t0": c * period / 1000.0, "from": prev, "to": r["fn_state"]})
            prev = r["fn_state"]
    windows = []
    for w in range(0, ncyc, 100):
        seg = [r for r in gr if w <= int(r["cycle"]) < w + 100]
        windows.append({"late": sum(r["late"] == "1" for r in seg), "warn": sum(r["warn"] == "1" for r in seg), "n": len(seg)})
    out["gw"] = {
        "fresh": len(fresh), "late": len(late), "warn": sum(r["warn"] == "1" for r in gr),
        "gw_late_handling": sum(r["gw_late_handling"] == "1" for r in gr),
        "e2e_us_fresh": stats([int(r["e2e_us"]) for r in fresh]),
        **({"e2e_us_all": stats([int(r["e2e_us"]) for r in gr if r["e2e_us"] not in ("", None) and int(r["e2e_us"]) >= 0]),
            "no_e2e": sum(1 for r in gr if r["e2e_us"] in ("", None) or int(r["e2e_us"]) < 0)} if E2E_MODE == "all" else {}),
        "rx_delay_us_fresh": stats([int(r["rx_delay_us"]) for r in fresh]),
        "handler_us_per_handling": stats([round(v * 1e6 / cps, 3) for v in handl.values()]),
        "ring_depth_max": max(int(r["ring_depth"]) for r in gr),
        "discarded": int(gm["discarded"]), "dup_ignored": int(gm["dup_ignored"]), "dec_rejected": int(gm["dec_rejected"]),
        "race_discarded": int(gm["race_discarded"]), "malformed": int(gm["malformed"]),
        "wakes": {"cmd": int(gm["wake_cmd"]), "timer": int(gm["wake_timer"]), "other": int(gm["wake_other"])},
        "final_state": gm["final_state"], "transitions": trans,
        "windows_1s": {"count": len(windows), "max_late": max(w["late"] for w in windows), "max_warn": max(w["warn"] for w in windows),
                       "windows_with_late_or_warn": sum(1 for w in windows if w["late"] or w["warn"])},
    }
    # ---- plant (window [t0, t0 + duration])
    t_end = t0 + ncyc * period
    win = [r for r in pr if t0 <= int(r["ts_us"]) <= t_end]
    dep = next((r for r in win if abs(float(r["e_y"])) > 0.85), None)
    tlcs = [float(r["tlc_ms"]) for r in win if float(r["tlc_ms"]) >= 0]
    modes, pm_prev = [], None
    for r in pr:
        if r["mode"] != pm_prev:
            modes.append({"ts_ms_after_t0": (int(r["ts_us"]) - t0) / 1000.0, "mode": r["mode"]})
            pm_prev = r["mode"]
    out["plant"] = {
        "rows_in_window": len(win), "max_abs_e_y_m": max(abs(float(r["e_y"])) for r in win),
        "departure_ms_after_t0": (int(dep["ts_us"]) - t0) / 1000.0 if dep else None,
        "min_tlc_ms": min(tlcs) if tlcs else None, "lag_events": int(pm["lag_events"]), "max_lag_us": int(pm["max_lag_us"]),
        "plant_age_ms": stats([float(r["plant_age_ms"]) for r in win]), "skipped_wakes": int(pm["skipped_wakes"]),
        "act_unavailable": int(pm["act_unavailable"]), "mode_changes": modes,
        "e_y_final_m": float(win[-1]["e_y"]) if win else None, "s_final_m": float(win[-1]["s"]) if win else None,
    }
    # ---- scenario specifics
    if scen == "RB":
        first_late = None
        for i, r in enumerate(gr):
            if r["late"] == "1" and all(x["late"] == "1" for x in gr[i:]):
                first_late = int(r["cycle"])
                break
        ev = {"first_of_persistent_late_cycles": first_late}
        if first_late is not None:
            d0 = t0 + first_late * period + deadline  # deadline of the first missing command
            ev["first_missing_deadline_ms_after_t0"] = (d0 - t0) / 1000.0
            for t in trans:
                if t["cycle"] >= first_late:
                    ev[f"to_{t['to']}_cycle"] = t["cycle"]
                    ev[f"to_{t['to']}_ms_after_first_missing_deadline"] = (t0 + t["cycle"] * period + deadline - d0) / 1000.0
            zero = next((r for r in gr if int(r["cycle"]) >= first_late and r["fn_state"] == "UNAVAILABLE" and float(r["applied_delta"]) == 0.0), None)
            if zero:
                ev["applied_delta_zero_cycle"] = int(zero["cycle"])
                ev["applied_delta_zero_ms_after_first_missing_deadline"] = (t0 + int(zero["cycle"]) * period + deadline - d0) / 1000.0
            if dep:
                ev["departure_ms_after_first_missing_deadline"] = (int(dep["ts_us"]) - d0) / 1000.0
            un = next((t for t in trans if t["to"] == "UNAVAILABLE" and t["cycle"] >= first_late), None)
            if un:
                tu = t0 + un["cycle"] * period + deadline
                near = min(pr, key=lambda r: abs(int(r["ts_us"]) - tu))
                ev["at_unavailable"] = {"e_y_m": float(near["e_y"]), "tlc_ms": float(near["tlc_ms"]), "s_m": float(near["s"])}
        out["scenario_RB"] = ev
    if scen == "RC":
        parked = [r for r in pr if r["mode"] == "PARKED"]
        out["scenario_RC"] = {
            "parked_rows": len(parked),
            "parked_v_values": sorted({r["v"] for r in parked}),
            "parked_e_y_range_m": [min(float(r["e_y"]) for r in parked), max(float(r["e_y"]) for r in parked)] if parked else None,
            "parked_s_range_m": [min(float(r["s"]) for r in parked), max(float(r["s"]) for r in parked)] if parked else None,
            "lka_inactive_cycles": out["lka"]["inactive"] if "lka" in out else None,
        }
    if scen == "RD":
        def at(c):
            r = next((x for x in gr if int(x["cycle"]) == c), None)
            return {k: r[k] for k in ("cycle", "cmd_seq", "fresh", "late", "discarded", "dup_ignored", "dec_rejected", "fn_state")} if r else None
        out["scenario_RD"] = {"cycle_300": at(300), "cycle_301": at(301), "cycle_600": at(600), "cycle_601": at(601), "cycle_900": at(900), "cycle_901": at(901)}
    return out


def fmt(s, unit=""):
    if not s or s.get("n", 0) == 0:
        return "n/a"
    return f"n={s['n']} min {s['min']} p50 {s['p50']} p95 {s['p95']} p99 {s['p99']} max {s['max']}{unit}"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("runs", nargs="+")
    ap.add_argument("--exclude", nargs="*", default=[])
    ap.add_argument("--out", default=os.path.join(REPO, "results", "qnx", "a8"))
    ap.add_argument("--e2e-mode", choices=("all", "fresh"), default="all",
                    help="all (A9r correction, default): primary e2e over ALL cycles with an e2e value, fresh-only secondary, "
                         "'no e2e' counted; fresh: the earlier fresh-only output (reproduces summaries written before A9r)")
    a = ap.parse_args()
    global E2E_MODE
    E2E_MODE = a.e2e_mode
    res = [analyse(r) for r in a.runs]
    ra = [r for r in res if r["scenario"] == "RA"]
    pooled = {}
    if ra:
        def pool(key, sub):
            vals = []
            for r in ra:
                d = os.path.join(RAW, r["run_id"])
                rr = rows(os.path.join(d, key + ".csv"))
                vals += sub(rr, r)
            return stats(vals)
        pooled = {
            "runs": [r["run_id"] for r in ra],
            "lka_compute_us": pool("lka_steer", lambda rr, r: [int(x["compute_us"]) for x in rr]),
            "lka_wake_lateness_us": pool("lka_steer", lambda rr, r: [int(x["ts_us"]) - int(x["release_us"]) for x in rr]),
            "gw_e2e_us_fresh": pool("actuator_gw", lambda rr, r: [int(x["e2e_us"]) for x in rr if x["fresh"] == "1"]),
            **({"gw_e2e_us_all": pool("actuator_gw", lambda rr, r: [int(x["e2e_us"]) for x in rr if x["e2e_us"] not in ("", None) and int(x["e2e_us"]) >= 0])}
               if E2E_MODE == "all" else {}),
            "gw_rx_delay_us_fresh": pool("actuator_gw", lambda rr, r: [int(x["rx_delay_us"]) for x in rr if x["fresh"] == "1"]),
            "visible_to_post_publish_us": pool("lka_steer", lambda rr, r: [int(x["post_publish_us"]) - int(x["visible_us"]) for x in rr]),
            "late_total": sum(r["gw"]["late"] for r in ra), "warn_total": sum(r["gw"]["warn"] for r in ra),
            "cycles_total": sum(r["gw"]["fresh"] + r["gw"]["late"] for r in ra),
            "handler_us_max": max(r["gw"]["handler_us_per_handling"]["max"] for r in ra),
        }
    os.makedirs(a.out, exist_ok=True)
    doc = {"generator": "scripts/analyze-harness.py", "evidence_class": "E-Q", "percentiles": "nearest-rank",
           "excluded_runs": a.exclude, "runs": res, "pooled_RA": pooled}
    with open(os.path.join(a.out, "summary.json"), "w", encoding="utf-8") as f:
        json.dump(doc, f, indent=1, sort_keys=True)
        f.write("\n")
    L = ["# A8 vehicle harness: first QNX baseline (E-Q)", "",
         "Generated by `scripts/analyze-harness.py` from `results/raw/a8/<run_id>/` (ignored by git; sha256 of every input file in `summary.json`). "
         "Evidence class E-Q (QNX 8.0.5 guest in QEMU, pinned, TIMING-READY). Percentiles nearest-rank; times in µs unless stated. "
         "Illustrative consequence model; simplified kinematics; lane-assist contribution only; no driver model; not validated vehicle dynamics.", ""]
    if a.exclude:
        L += ["Excluded (development smoke runs, not part of the baseline): " + ", ".join(f"`{x}`" for x in a.exclude), ""]
    if pooled:
        L += ["## R-A baseline, pooled over " + ", ".join(f"`{x}`" for x in pooled["runs"]), "",
              f"- cycles {pooled['cycles_total']}; LATE {pooled['late_total']}; warnings (e2e > 3000 µs) {pooled['warn_total']}",
              *([f"- e2e_us (ALL cycles with an e2e value, late included; visible_us − release_us): {fmt(pooled['gw_e2e_us_all'])}",
                 f"- e2e_us (fresh-only, secondary): {fmt(pooled['gw_e2e_us_fresh'])}"] if E2E_MODE == "all" else
                [f"- e2e_us (FRESH; visible_us − release_us): {fmt(pooled['gw_e2e_us_fresh'])}"]),
              f"- lka compute_us (finished − release): {fmt(pooled['lka_compute_us'])}",
              f"- lka wake lateness (woke − release): {fmt(pooled['lka_wake_lateness_us'])}",
              f"- gw rx_delay_us (handled − visible_us): {fmt(pooled['gw_rx_delay_us_fresh'])}",
              f"- visible_us → post_publish_us: {fmt(pooled['visible_to_post_publish_us'])} (boundary resolution, A3)",
              f"- gw handler time max over the three runs: {pooled['handler_us_max']} µs (observed, not a WCET bound)", ""]
    for r in res:
        g, p = r["gw"], r["plant"]
        L += [f"## {r['run_id']} ({r['scenario']})", "",
              f"- planned cycles {r['cycles_planned']}; rows lka {r['rows']['lka_steer']}, gw {r['rows']['actuator_gw']}, plant {r['rows']['vehicle_plant']}; "
              f"complete {r['complete']}; mlockall {r['mlockall']}",
              f"- placement: gw `{r['placement']['actuator_gw']}`; plant `{r['placement']['vehicle_plant']}`; lka `{r['placement']['lka_steer']}`",
              f"- gw: FRESH {g['fresh']}, LATE {g['late']}, warn {g['warn']}, gw_late_handling {g['gw_late_handling']}; discarded {g['discarded']}, "
              f"dup_ignored {g['dup_ignored']}, dec_rejected {g['dec_rejected']}, race_discarded {g['race_discarded']}, malformed {g['malformed']}; "
              f"ring depth max {g['ring_depth_max']}; wakes {g['wakes']}; final state {g['final_state']}",
              f"- 1 s windows: {g['windows_1s']['count']}, max LATE per window {g['windows_1s']['max_late']}, max warnings per window {g['windows_1s']['max_warn']}, "
              f"windows with any {g['windows_1s']['windows_with_late_or_warn']}",
              *([f"- e2e_us (ALL cycles with an e2e value): {fmt(g['e2e_us_all'])}; cycles without e2e (never received): {g['no_e2e']}",
                 f"- e2e_us (fresh-only, secondary): {fmt(g['e2e_us_fresh'])}"] if E2E_MODE == "all" else [f"- e2e_us (FRESH): {fmt(g['e2e_us_fresh'])}"]),
              f"- gw handler time per handling (µs): {fmt(g['handler_us_per_handling'])}",
              f"- state transitions: " + ("; ".join(f"cycle {t['cycle']} ({t['release_ms_after_t0']} ms) {t['from']}→{t['to']}" for t in g["transitions"]) or "none"),
              f"- plant: max |e_y| {p['max_abs_e_y_m']:.6f} m; departure {p['departure_ms_after_t0']} ms after t0; min TLC {p['min_tlc_ms']} ms; "
              f"lag events {p['lag_events']} (max {p['max_lag_us']} µs); skipped 1 ms wakes {p['skipped_wakes']}; plant_age_ms {fmt(p['plant_age_ms'])}"]
        if "lka" in r:
            k = r["lka"]
            L += [f"- lka: compute_us {fmt(k['compute_us'])}; work part (finished − woke) {fmt(k['work_part_us'])}; work_iters {k['work_iters']} {k['calibration']}; "
                  f"stale {k['stale_plant']}, inactive {k['inactive']}, cmd_lost {k['cmd_lost']}, injected cycles {k['injected_cycles']}"]
        for key in ("scenario_RB", "scenario_RC", "scenario_RD"):
            if key in r:
                L += [f"- {key}: `{json.dumps(r[key], sort_keys=True)}`"]
        L += [""]
    with open(os.path.join(a.out, "summary.md"), "w", encoding="utf-8") as f:
        f.write("\n".join(L))
    print("\n".join(L))
    return 0


if __name__ == "__main__":
    sys.exit(main())
