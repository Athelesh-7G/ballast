#!/usr/bin/env python3
"""Tests of scripts/lib/runlevel.py (A8f Task 4): per-run event table, run-level bootstrap of the pooled rate
(resample runs with replacement, fixed seed), comparison with the exact Poisson interval, interval relations."""
import importlib.util, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("rl", os.path.join(HERE, "../../scripts/lib/runlevel.py"))
R = importlib.util.module_from_spec(spec); spec.loader.exec_module(R)
checks = fails = 0


def raises(f):
    try:
        f()
    except ValueError:
        return True
    return False


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


runs = [("a", 30, 12000), ("b", 4, 12000), ("c", 3, 12000)]
t = R.table(runs, 100000)
check("table_rates", t[0]["rate"] == 250.0 and t[1]["k"] == 4 and len(t) == 3)
b1 = R.bootstrap(runs, 2000, 7, 0.95, 100000)
b2 = R.bootstrap(runs, 2000, 7, 0.95, 100000)
check("deterministic_with_seed", b1 == b2)
check("pooled_point", abs(b1["pooled_rate"] - 37 / 36000 * 1e5) < 1e-9)
check("interval_contains_point_and_ordered", b1["lo"] <= b1["pooled_rate"] <= b1["hi"] and b1["lo"] < b1["hi"])
check("interval_within_run_extremes", b1["lo"] >= 3 / 12000 * 1e5 - 1e-9 and b1["hi"] <= 30 / 12000 * 1e5 + 1e-9)
check("seed_and_resamples_recorded", b1["seed"] == 7 and b1["resamples"] == 2000)
check("different_seed_changes_draws", R.bootstrap(runs, 2000, 8, 0.95, 100000)["draws_sha256"] != b1["draws_sha256"])
same = [("a", 10, 12000)] * 4
bs = R.bootstrap(same, 500, 1, 0.95, 100000)
check("identical_runs_zero_width", bs["lo"] == bs["hi"] == 10 / 12000 * 1e5)
zero = [("a", 0, 6000)] * 8
check("all_zero_runs", R.bootstrap(zero, 500, 1, 0.95, 100000)["hi"] == 0.0)
p = R.poisson(37, 36000, 0.95, 100000)
check("poisson_matches_exactci", p["k"] == 37 and p["lo"] < p["rate"] < p["hi"])
check("wider_flag", R.wider({"lo": 1.0, "hi": 9.0}, {"lo": 2.0, "hi": 5.0}) is True and R.wider({"lo": 2.0, "hi": 4.0}, {"lo": 1.0, "hi": 5.0}) is False)
check("relation_below_above_overlap", R.relation((0, 1), (2, 3)) == "below" and R.relation((4, 5), (2, 3)) == "above" and R.relation((1, 2.5), (2, 3)) == "overlap")
check("relation_touching_is_overlap", R.relation((0, 2), (2, 3)) == "overlap")
check("rejects_empty_and_bad_conf", raises(lambda: R.bootstrap([], 10, 1, 0.95, 1)) and raises(lambda: R.bootstrap(runs, 10, 1, 1.5, 1)))
print(f"tests/scripts/test_runlevel.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
