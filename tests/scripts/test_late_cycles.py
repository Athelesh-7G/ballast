#!/usr/bin/env python3
"""Tests of scripts/lib/late_cycles.py (A8f Task 2.1): join a gw LATE row with the lka row of the same cycle and
derive lateness, lka-side e2e (visible - release) and whether the command became visible after the deadline."""
import importlib.util, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("lc", os.path.join(HERE, "../../scripts/lib/late_cycles.py"))
L = importlib.util.module_from_spec(spec); spec.loader.exec_module(L)
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


gw = [{"cycle": "0", "late": "0", "fresh": "1", "e2e_us": "1300", "visible_us": "11300", "ts_us": "11310"},
      {"cycle": "1", "late": "1", "fresh": "0", "e2e_us": "0", "visible_us": "0", "ts_us": "25000"},
      {"cycle": "2", "late": "0", "fresh": "1", "e2e_us": "1200", "visible_us": "31200", "ts_us": "31210"}]
lka = [{"cycle": "0", "release_us": "10000", "ts_us": "10200", "visible_us": "11300", "compute_us": "1300"},
       {"cycle": "1", "release_us": "20000", "ts_us": "24100", "visible_us": "25200", "compute_us": "5200"},
       {"cycle": "2", "release_us": "30000", "ts_us": "30150", "visible_us": "31200", "compute_us": "1200"}]
out = L.late_cycles(gw, lka, deadline_us=5000)
check("finds_only_late_rows", [o["cycle"] for o in out] == [1])
o = out[0]
check("lateness_and_lka_e2e", o["lka_wake_lateness_us"] == 4100 and o["lka_visible_minus_release_us"] == 5200)
check("visible_after_deadline", o["visible_after_deadline"] is True and o["deadline_us_abs"] == 25000)
check("gw_fields_kept", o["gw_fresh"] == "0" and o["gw_e2e_us"] == "0")
check("missing_lka_row_reported", L.late_cycles(gw, lka[:1], 5000)[0]["lka_row"] is False)
lka2 = [dict(r) for r in lka]; lka2[1]["visible_us"] = "24900"
check("visible_before_deadline_flagged", L.late_cycles(gw, lka2, 5000)[0]["visible_after_deadline"] is False)
check("fresh_only_max_excludes_late", L.fresh_e2e_max(gw) == 1300)
print(f"tests/scripts/test_late_cycles.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
