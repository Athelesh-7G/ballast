#!/usr/bin/env python3
"""Smoke test of scripts/a13-pilot-observations.py (PROMPT 23 C1): a synthetic two-block summary with known slope,
monotonicity, block difference, correlation, skipped-wake ranking and D-6 value; C2 rows must be ignored."""
import importlib.util, json, os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "../../scripts/a13-pilot-observations.py")
spec = importlib.util.spec_from_file_location("obs", SCRIPT)
O = importlib.util.module_from_spec(spec); spec.loader.exec_module(O)
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


def trial(run, i, g, e2e, w50, w99, sk):
    return {"trial_id": f"{run}/t{i:02d}", "group": g, "complete": True, "cycles": 6000, "e2e_all": {"p50": e2e},
            "wake_p50_us": w50, "wake_p99_us": w99, "plant_skipped_wakes": sk}


T = [trial("a13-b1-s1-X", 1, "C0", 1000, 10, 20, 5), trial("a13-b1-s1-X", 2, "C2", 9999, 9999, 9999, 900),
     trial("a13-b1-s1-X", 3, "C1", 1020, 30, 40, 7), trial("a13-b2-s1-Y", 1, "C0", 1500, 510, 515, 6),
     trial("a13-b2-s1-Y", 2, "R0-cpu3", 1490, 500, 505, 800), trial("a13-b2-s1-Y", 3, "C3", 1480, 490, 530, 8)]
REP = {"warn_us": 3100, "trials": T,
       "table": [{"group": "C0", "pooled_all": {"n": 12000, "p999": {"value": 1600}, "max": {"value": 2000}}}]}
a = O.analyse(REP)
check("c2_excluded", all(r["cond"] != "C2" for r in a["rows"]) and len(a["rows"]) == 5)
b = {x["block"]: x for x in a["blocks"]}
check("blocks_found", sorted(b) == ["b1", "b2"])
check("slope_b1_10_per_trial", abs(b["b1"]["slope_wake_p50"] - 10.0) < 1e-9)
check("slope_b2_minus_10", abs(b["b2"]["slope_wake_p50"] + 10.0) < 1e-9)
check("monotonic_directions", b["b1"]["monotonic"] == "strictly increasing" and b["b2"]["monotonic"] == "strictly decreasing")
check("gap_max_and_count", b["b2"]["gap_max"] == 40 and b["b2"]["gap_over_tol"] == 1 and b["b1"]["gap_over_tol"] == 0)
check("c0_block_means", b["b1"]["c0_mean_wake_p50"] == 10 and b["b2"]["c0_mean_e2e_p50"] == 1500)
check("correlation_positive", a["corr"] > 0.99)
check("skipped_top2_all_trials", [s for s, _, _ in a["skipped_top2"]] == [900, 800])
check("d6_exact_rule", a["d6"]["value"] == 2200 and a["d6"]["frozen"] == 3100)  # max(1.25 x 1600 = 2000, 1.1 x 2000 = 2200) = 2200 (exact)
check("not_monotonic", O.monotonic([1, 3, 2]) == "not monotonic")
# PROMPT 23-B D5: trial order = rank among the non-C2 trials of a block; every consecutive difference with its sign;
# "monotonic" only if all differences share one sign (a 0 tie allowed, resolution stated), else a TREND with the
# pairs against the slope's sign; per-condition block means; the overall count of p99 - p50 > 12 us and the max.
check("rank_skips_c2", [r["rank"] for r in a["rows"] if r["block"] == "b1"] == [1, 2])
check("slope_vs_rank_b1_20", abs(b["b1"]["slope_rank"] - 20.0) < 1e-9 and abs(b["b2"]["slope_rank"] + 10.0) < 1e-9)
check("diffs_b2_signed", b["b2"]["drift"]["diffs"] == [-10, -10] and b["b1"]["drift"]["diffs"] == [20])
check("drift_monotonic_both", b["b1"]["drift"]["kind"] == "monotonic increasing"
      and b["b2"]["drift"]["kind"] == "monotonic decreasing")
d = O.drift([1, 3, 2, 4])
check("drift_trend_pairs", d["kind"] == "trend" and d["diffs"] == [2, -1, 2] and d["against"] == [(2, 3)])
d = O.drift([1, 1, 2])
check("drift_tie_zero_allowed", d["kind"] == "monotonic increasing" and d["ties"] == 1)
d = O.drift([5, 5, 5])
check("drift_all_ties_flat", d["kind"] == "flat")
d = O.drift([3, 1, 1, 0])
check("drift_decreasing_with_tie", d["kind"] == "monotonic decreasing" and d["ties"] == 1 and d["against"] == [])
check("gap_overall", a["gap_over_tol_all"] == 1 and a["gap_max_all"] == 40 and a["gap_n_all"] == 5)
cm = {(x["block"], x["cond"]): x for x in a["cond_means"]}
check("cond_means_per_block", cm[("b2", "R0-cpu3")]["mean_e2e_p50"] == 1490 and cm[("b1", "C1")]["mean_wake_p50"] == 30
      and ("b1", "C2") not in cm and len(cm) == 5)
with tempfile.TemporaryDirectory() as d:
    js = os.path.join(d, "p.json"); json.dump(REP, open(js, "w")); md = os.path.join(d, "o.md")
    cp = subprocess.run([sys.executable, SCRIPT, js, "--out-md", md], capture_output=True, text=True)
    check("cli_ok_writes_md", cp.returncode == 0 and os.path.exists(md) and "| b2 | 3 | 3 | C3 |" in cp.stdout
          and "b2 wake p50 in rank order: 510, 500, 490; differences: -10, -10" in cp.stdout)
    cp = subprocess.run([sys.executable, SCRIPT, js, "--out-md", md], capture_output=True, text=True)
    check("cli_refuses_overwrite", cp.returncode == 3)
    json.dump({"trials": [trial("nob", 1, "C0", 1, 1, 1, 1)]}, open(js, "w"))
    cp = subprocess.run([sys.executable, SCRIPT, js], capture_output=True, text=True)
    check("cli_bad_input_exit2", cp.returncode == 2)
print(f"tests/scripts/test_a13_pilot_observations.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
