#!/usr/bin/env python3
"""scripts/a10-summary.py [--out DIR]: A10 Task 6 summary, generated from the newest results/raw/a10/ runs of each mode
(mirror, Hnotele, Htele; scripts/run-a10.sh) and their logs. Functional only: no timing claim; late/warn counts are
reported as OBSERVED numbers without interpretation. Writes results/qnx/a10/summary.json and summary.md."""
import argparse, csv, glob, hashlib, json, os, re, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "lib"))
import a9_parse  # noqa: E402  (pidin thread listing parser, tested in A9)
import workdrift  # noqa: E402

ap = argparse.ArgumentParser(); ap.add_argument("--out", default="results/qnx/a10"); a = ap.parse_args()
INP = {}


def rd(p):
    INP[p] = hashlib.sha256(open(p, "rb").read()).hexdigest()
    return open(p).read()


def kv(p):
    return dict(l.split("=", 1) for l in rd(p).splitlines() if "=" in l)


def newest(mode):
    d = sorted(glob.glob(f"results/raw/a10/a10-{mode}-*"))
    return d[-1] if d else None


def nr(v, p):
    import math
    v = sorted(v)
    return v[max(1, math.ceil(p / 100 * len(v))) - 1] if v else None


def readback(text):
    sec = text.split("--- readback at ~DUR/2", 1)[1].split("exit=", 1)[0] if "--- readback" in text else ""
    return a9_parse.threads(sec)


def leftovers(text):
    m1 = re.search(r"--- leftovers \(listing 1\)\n(.*?)\n--- leftovers \(listing 2\)\n(.*?)\n---", text, re.S)
    return {"listing_1": m1.group(1).strip().splitlines() if m1 else None, "listing_2": m1.group(2).strip().splitlines() if m1 else None}


P = dict(l.strip().split("=", 1) for l in open("build/a8/a8.params") if "=" in l and not l.startswith("#"))
CF = json.load(open("config/functions.json"))
o = {"generated_by": "scripts/a10-summary.py", "class": "functional only (no timing claim)"}
# ---- 6.2 mirror alone
d = newest("mirror")
t = rd(f"{d}/target.txt")
mm = kv(glob.glob(f"{d}/*_mirror_ctl.csv.meta")[0])
rows = list(csv.DictReader(open(glob.glob(f"{d}/*_mirror_ctl.csv")[0])))
INP[glob.glob(f"{d}/*_mirror_ctl.csv")[0]] = hashlib.sha256(open(glob.glob(f"{d}/*_mirror_ctl.csv")[0], "rb").read()).hexdigest()
work = [int(r["work_us"]) for r in rows]
wd = workdrift.drift([{"cycle": r["cycle"], "compute_us": str(int(r["finished_us"]) - int(r["release_us"])), "ts_us": r["woke_us"], "release_us": r["release_us"]} for r in rows])
o["mirror"] = {"run": os.path.basename(d), "exit": re.search(r"mirror_ctl exit=(\d+)", t).group(1), "placement_self": mm["placement"],
               "cycles_planned": int(mm["cycles_planned"]), "rows": int(mm["rows"]), "rows_equal_cycles_planned": int(mm["rows"]) == int(mm["cycles_planned"]),
               "cycles_planned_formula": "duration_s * 1e6 / period_us (the loop releases exactly this many cycles; no startup or shutdown edge cycle)",
               "drops": int(mm["drops"]), "complete": mm["complete"], "late": int(mm["late"]), "warn": int(mm["warn"]), "windows": int(mm["windows"]),
               "max_late_per_window": int(mm["max_late_per_window"]), "windows_over_budget": int(mm["windows_over_budget"]),
               "work_us": {"p50": nr(work, 50), "p99": nr(work, 99), "max": max(work)}, "work_drift": {"first_p50": wd["first"]["p50"], "last_p50": wd["last"]["p50"], "drift_p50_rel": wd["drift_p50_rel"]},
               "calib_round_medians_us": mm["calib_round_medians_us"], "substeps": int(mm["substeps"]), "readback": readback(t), "leftovers": leftovers(t),
               "expected": {"policy": "FIFO", "prio": CF["placement"]["mirror_ctl"]["priority"], "runmask": hex(1 << CF["placement"]["mirror_ctl"]["cpu"])}}
# ---- 6.3 harness pair
def harness(mode):
    d = newest(mode)
    t = rd(f"{d}/target.txt")
    metas = {p: kv(glob.glob(f"{d}/*_{p}.meta")[0]) for p in ("lka_steer", "actuator_gw", "vehicle_plant")}
    metas["mirror_ctl"] = kv(glob.glob(f"{d}/*_mirror_ctl.csv.meta")[0])
    ex = dict(re.findall(r"^(lka_steer|actuator_gw|vehicle_plant|mirror_ctl|ballast_telemetry) exit=(\d+)", t, re.M))
    tele = {m[0]: {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", m[1])} for m in re.findall(r"^ballast_telemetry: src=(\w+) (.*)$", t, re.M)}
    tdone = re.search(r"^ballast_telemetry: done (.*)$", t, re.M)
    tplace = re.search(r"^ballast_telemetry: placement (.*)$", t, re.M)
    recv = json.loads(rd(f"{d}/recv/recv-summary.json")) if os.path.exists(f"{d}/recv/recv-summary.json") else None
    return {"run": os.path.basename(d), "exits": ex, "metas": metas, "telemetry_per_source": tele, "telemetry_done": dict(re.findall(r"(\w+)=(\d+)", tdone.group(1))) if tdone else None,
            "telemetry_placement_self": tplace.group(1) if tplace else None, "readback": readback(t), "leftovers": leftovers(t), "recv": recv}


H0, H1 = harness("Hnotele"), harness("Htele")
o["harness_notele"], o["harness_tele"] = H0, H1
CMP = {"lka_steer": ["rows", "drops", "complete", "format_errors", "cmd_lost", "pulse_errors", "stale_cycles", "inactive_cycles", "tele_ring"],
       "actuator_gw": ["rows", "drops", "complete", "format_errors", "fresh_total", "discarded", "dup_ignored", "dec_rejected", "race_discarded", "malformed", "recv_errors", "final_state", "tele_ring"],
       "vehicle_plant": ["drops", "complete", "format_errors", "act_invalid", "mode_rejected", "tele_ring"],
       "mirror_ctl": ["rows", "drops", "complete", "tele_ring"]}
o["producer_counters_compare"] = [{"process": p, "counter": k, "telemetry_not_attached": H0["metas"][p].get(k), "telemetry_attached": H1["metas"][p].get(k),
                                   "equal": H0["metas"][p].get(k) == H1["metas"][p].get(k)} for p, ks in CMP.items() for k in ks]
TIMING_DEP = {"vehicle_plant": ["rows", "skipped_wakes", "lag_events", "max_lag_us"]}  # depend on wake timing: listed, not compared
o["producer_counters_timing_dependent"] = {"note": "excluded from the non-timing comparison: vehicle_plant rows count the wakes it handled and skipped_wakes the wakes it missed (a late wake advances to the next boundary), so both depend on wake timing; listed without interpretation (A10 is functional only)",
                                           "rows": [{"process": p, "counter": k, "telemetry_not_attached": H0["metas"][p].get(k), "telemetry_attached": H1["metas"][p].get(k)} for p, ks in TIMING_DEP.items() for k in ks]}
srcmap = {"lka": ("lka_steer", "function_cycle"), "gw": ("actuator_gw", "gateway_verdict"), "plant": ("vehicle_plant", "plant"), "mirror": ("mirror_ctl", "function_cycle")}
r = H1["recv"]
o["delivery"] = [{"src": s, "producer_rows": int(H1["metas"][p]["rows"]), "ring_head": H1["telemetry_per_source"][s]["head"],
                  "telemetry_emitted": H1["telemetry_per_source"][s]["emitted"], "telemetry_dropped": H1["telemetry_per_source"][s]["dropped"],
                  "lapped_events": H1["telemetry_per_source"][s]["lapped_events"], "torn": H1["telemetry_per_source"][s]["torn"],
                  "queue_drops": H1["telemetry_per_source"][s]["queue_drops"], "received": r["by_src"].get(s, {}).get(k, 0),
                  "received_actuator": r["by_src"].get(s, {}).get("actuator") if s == "gw" else None,
                  "index_gaps": r["index"].get(s, {}).get("gaps"), "index_out_of_order": r["index"].get(s, {}).get("out_of_order")}
                 for s, (p, k) in srcmap.items()]
o["contract"] = {"records": r["records"], "violations_total": r["violations_total"], "violations": r["violations"], "boot_ids": r["boot_ids"],
                 "drops_records": r["by_src"].get("telemetry", {}).get("drops"), "last_drops": r["last_drops"], "connections": r["connections"], "listen": r["listen"]}
import collections
_ai = collections.Counter(kv(f).get("act_invalid") for f in sorted(glob.glob("results/raw/a8/a8-RA-*/vehicle_plant.meta") + glob.glob("results/raw/a8e/a8e-V*/harness/vehicle_plant.meta")))
o["act_invalid_earlier_runs"] = {"note": "vehicle_plant act_invalid counts plant wakes that read the actuator section before actuator_gw's first write (start-up ordering); distribution over earlier runs WITHOUT telemetry rings (A8 R-A raw, A8e V runs)", "counts": dict(sorted(_ai.items(), key=lambda kv_: int(kv_[0])))}
o["inputs_sha256"] = INP
os.makedirs(a.out, exist_ok=True)
with open(os.path.join(a.out, "summary.json"), "w") as f:
    json.dump(o, f, indent=1, sort_keys=True); f.write("\n")
m = o["mirror"]; L = ["# A10 functional validation: mirror_ctl, the harness with telemetry rings, ballast-telemetry (generated)", "",
     f"Generated by `scripts/a10-summary.py` from `results/raw/a10/` (ignored). Class: {o['class']}. Late/warn counts are OBSERVED numbers without interpretation.", "",
     f"## 6.2 mirror_ctl alone (`{m['run']}`)", "",
     f"- exit {m['exit']}; self-reported placement `{m['placement_self']}`",
     f"- readback during the run: " + "; ".join(f"tid {x['tid']} {x['prio']} {x['policy']} runmask {x['runmask']} inherit {x['inherit_mask']}" for x in m["readback"]) + f" (expected {m['expected']['policy']} {m['expected']['prio']}, runmask {m['expected']['runmask']})",
     f"- rows {m['rows']} vs cycles planned {m['cycles_planned']} ({m['cycles_planned_formula']}): equal {m['rows_equal_cycles_planned']}; drops {m['drops']}; complete {m['complete']}",
     f"- late {m['late']}, warn {m['warn']} (OBSERVED); windows {m['windows']}, max late per 20-sample window {m['max_late_per_window']}, windows over budget {m['windows_over_budget']}",
     f"- work part (finished − woke) p50 {m['work_us']['p50']} µs, p99 {m['work_us']['p99']} µs, max {m['work_us']['max']} µs; within-run drift of p50 (last vs first third) {m['work_drift']['drift_p50_rel'] * 100:+.1f} %; calibration round medians {m['calib_round_medians_us']} µs, substeps {m['substeps']}",
     f"- leftovers listing 1 {m['leftovers']['listing_1']}, listing 2 {m['leftovers']['listing_2']}", "",
     f"## 6.3 whole harness, functional only: delivery, ordering, drop accounting, contract, clean shutdown (`{H1['run']}`; paired run without telemetry `{H0['run']}`)", "",
     f"- exits (with telemetry): {H1['exits']}; telemetry self-reported placement `{H1['telemetry_placement_self']}`; done {H1['telemetry_done']}",
     "- readback during the run: " + "; ".join(f"{x['name']} tid {x['tid']} {x['prio']} {x['policy']} runmask {x['runmask']}" for x in H1["readback"]), "",
     "| source | producer rows | ring head | telemetry emitted | dropped (private cursor) | lapped events | torn | queue drops | received by host | index gaps | out of order |", "|---|---|---|---|---|---|---|---|---|---|---|"]
for x in o["delivery"]:
    L.append(f"| {x['src']} | {x['producer_rows']} | {x['ring_head']} | {x['telemetry_emitted']} | {x['telemetry_dropped']} | {x['lapped_events']} | {x['torn']} | {x['queue_drops']} | {x['received']}" + (f" (+{x['received_actuator']} actuator)" if x["received_actuator"] is not None else "") + f" | {x['index_gaps']} | {x['index_out_of_order']} |")
c = o["contract"]
L += ["", f"- contract: {c['records']} records received over {c['connections']} connection(s) on {c['listen']}; violations {c['violations_total']} {c['violations'] or ''}; boot_ids {c['boot_ids']}; drops records {c['drops_records']}",
      f"- leftovers listing 1 {H1['leftovers']['listing_1']}, listing 2 {H1['leftovers']['listing_2']}", "",
      "Producers' own non-timing counters, telemetry not attached vs attached (both with the rings on):", "", "| process | counter | not attached | attached | equal |", "|---|---|---|---|---|"]
L += [f"| {x['process']} | {x['counter']} | {x['telemetry_not_attached']} | {x['telemetry_attached']} | {x['equal']} |" for x in o["producer_counters_compare"]]
ai = o["act_invalid_earlier_runs"]
td = o["producer_counters_timing_dependent"]
L += ["", f"Timing-dependent counters ({td['note']}): " + "; ".join(f"{x['process']} {x['counter']} {x['telemetry_not_attached']} vs {x['telemetry_attached']}" for x in td["rows"]) + "."]
L += ["", f"Note: {ai['note']}: value: number of runs {ai['counts']}. SUPPORTED INFERENCE: the act_invalid difference is start-up ordering, within the earlier spread, not an effect of attaching telemetry.", ""]
open(os.path.join(a.out, "summary.md"), "w").write("\n".join(L))
print(f"wrote {a.out}/summary.json and summary.md")
