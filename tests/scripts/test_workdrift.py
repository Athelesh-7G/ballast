#!/usr/bin/env python3
"""Tests of scripts/lib/workdrift.py (A8f Task 2.2): work part per cycle = compute_us - (ts_us - release_us) (as in
scripts/analyze-harness.py), split into thirds by cycle order; p50/p99 (nearest rank) of the first and last third;
relative drift of p50 = (last - first) / first; the maximum absolute drift over runs against a threshold."""
import importlib.util, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("wd", os.path.join(HERE, "../../scripts/lib/workdrift.py"))
W = importlib.util.module_from_spec(spec); spec.loader.exec_module(W)
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


def raises(f):
    try:
        f()
    except ValueError:
        return True
    return False


def row(c, rel, late, work, inj="0"):
    return {"cycle": str(c), "release_us": str(rel), "ts_us": str(rel + late), "compute_us": str(late + work), "injected": inj}


rows = [row(i, i * 10000, 100, 1000 if i < 300 else 1200) for i in range(900)]
d = W.drift(rows)
check("work_part_definition", W.work_parts([row(0, 0, 150, 900)]) == [900])
check("thirds_sizes", d["n_first"] == 300 and d["n_last"] == 300)
check("p50_first_last", d["first"]["p50"] == 1000 and d["last"]["p50"] == 1200)
check("relative_drift", abs(d["drift_p50_rel"] - 0.2) < 1e-12)
check("cycle_order_not_file_order", W.drift(list(reversed(rows)))["drift_p50_rel"] == d["drift_p50_rel"])
check("injected_rows_excluded", W.work_parts([row(0, 0, 100, 900), row(1, 10000, 100, 9000, inj="1")]) == [900])
rows2 = [row(i, i * 10000, 100, 1000 - (100 if i >= 600 else 0)) for i in range(900)]
check("negative_drift", abs(W.drift(rows2)["drift_p50_rel"] + 0.1) < 1e-12)
s = W.summarize({"a": W.drift(rows), "b": W.drift(rows2)}, 0.20)
check("max_abs_and_threshold_equal_not_above", abs(s["max_abs_drift_p50_rel"] - 0.2) < 1e-12 and s["runs_above_threshold"] == [] and s["max_run"] == "a")
s = W.summarize({"a": W.drift(rows), "b": W.drift(rows2)}, 0.15)
check("above_threshold_listed", s["runs_above_threshold"] == ["a"])
check("needs_three_rows", raises(lambda: W.drift(rows[:2])))
print(f"tests/scripts/test_workdrift.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
