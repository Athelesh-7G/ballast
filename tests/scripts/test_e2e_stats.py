#!/usr/bin/env python3
"""Tests of scripts/lib/e2e_stats.py (A9r Task 2.2): e2e statistics over ALL cycles that have an e2e value (late
cycles included), fresh-only as a secondary line, cycles never received counted as "no e2e" (e2e_us -1 or empty)."""
import importlib.util, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("es", os.path.join(HERE, "../../scripts/lib/e2e_stats.py"))
E = importlib.util.module_from_spec(spec); spec.loader.exec_module(E)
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


def r(e2e, fresh="1", late="0", warn="0"):
    return {"e2e_us": str(e2e), "fresh": fresh, "late": late, "warn": warn}


rows = [r(1300), r(1500), r(3200, warn="1"), r(5090, fresh="0", late="1"), r(-1, fresh="0", late="1"), r(1400)]
s = E.e2e_summary(rows)
check("late_cycle_in_all_max", s["all"]["max"] == 5090)
check("fresh_only_max_excludes_late", s["fresh_only"]["max"] == 3200)
check("no_e2e_counted_separately", s["no_e2e"] == 1 and s["all"]["n"] == 5 and s["fresh_only"]["n"] == 4)
check("cycles_late_warn_denominators", s["cycles"] == 6 and s["late"] == 2 and s["warn"] == 1)
check("percentiles_nearest_rank", s["all"]["p50"] == 1500 and s["fresh_only"]["p50"] == 1400)
check("empty_e2e_string_is_no_e2e", E.e2e_summary([r(""), r(900)])["no_e2e"] == 1)
check("all_never_received", E.e2e_summary([r(-1, "0", "1")])["all"]["n"] == 0 and E.e2e_summary([r(-1, "0", "1")])["all"]["max"] is None)
check("max_over_deadline_flag", E.max_over(s, 5000) is True and E.max_over(E.e2e_summary([r(1000)]), 5000) is False)
check("pool_runs", E.pool([rows, [r(6000, "0", "1")]])["all"]["max"] == 6000 and E.pool([rows, [r(6000, "0", "1")]])["cycles"] == 7)
check("rejects_non_integer", raises(lambda: E.e2e_summary([r("x")])))
print(f"tests/scripts/test_e2e_stats.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
