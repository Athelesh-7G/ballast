#!/usr/bin/env python3
"""Tests of the parsers in scripts/a11-summary.py (A11 Task 5): CHECK lines (first failure, order), the rc5 health
window (target clock span, exact-body count) and the rootfs link line."""
import importlib.util, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("s", os.path.join(HERE, "../../scripts/a11-summary.py"))
S = importlib.util.module_from_spec(spec); spec.loader.exec_module(S)
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


log = "x\nCHECK PASS a_start Running pid 5\nnoise CHECK PASS not_at_line_start\nCHECK FAIL a_cache {'errno': 90}\nCHECK PASS later x\n"
c = S.parse_checks(log)
check("checks_parsed_in_order", [x["name"] for x in c] == ["a_start", "a_cache", "later"] and c[1]["detail"] == "{'errno': 90}")
check("first_failure", S.first_failure(c)["name"] == "a_cache" and S.first_failure([{"name": "a", "ok": True, "detail": ""}]) is None)
w = S.parse_window('t_start=100\n{"ready":false,"reason":"not_ready"} code=503\n{"ready":true} code=503\nx code=200\nt_end=131\n')
check("window", w == {"polls": 3, "exact_503_body": 1, "span_s": 31})
check("window_missing_clock", S.parse_window("a code=503\n")["span_s"] is None)
l = S.parse_link("   lrwxrwxrwx  1 root root 16 2026-12-04 13:34 /d/x/bundle/rootfs/data/telematics -> /data/telematics\n")
check("link", l == {"path_in_rootfs": "/data/telematics", "target": "/data/telematics", "mode": "lrwxrwxrwx", "owner": "root:root"})
check("link_absent", S.parse_link("nothing here\n") is None)
# A11 Task 7 parsers
vt = ("--- S1 set PARKED\nvmode: set PARKED req_seq=1 at 100 us; plant published mode=PARKED mode_seq=1 at plant_ts_us=120 (+20 us)\n"
      "vstatus at 5\nplant: rc=OK gen=3 alive=1 mode=PARKED mode_seq=1 v=0.000000 plant_ts_us=130\nlka: rc=OK gen=1 alive=1 heartbeat=1 cycle=1 done=0\n"
      "mirror: rc=OK gen=4 alive=1 state=RUNNING heartbeat=23 cycle=22 release_us=1 completion_us=2 response_us=1 late_total=0 warn_total=0 now_us=9 age_us=7 max_age_us=150000 stale=0\n"
      "vstatus exit=0\nvstatus at 6\nplant: rc=UNAVAILABLE\nmirror: rc=INVALID now_us=10 stale=1\nvstatus exit=0\n")
b2 = S.parse_vstatus(vt)
check("vstatus_blocks", len(b2) == 2 and b2[0]["step"] == "S1" and b2[0]["plant"] == {"rc": "OK", "gen": "3", "alive": "1", "mode": "PARKED", "mode_seq": "1", "v": "0.000000", "plant_ts_us": "130"}
      and b2[0]["mirror"]["heartbeat"] == "23" and b2[1]["plant"] == {"rc": "UNAVAILABLE"} and b2[1]["mirror"]["stale"] == "1")
check("vmode_set", S.parse_vmode_set(vt) == [{"mode": "PARKED", "req_seq": 1, "published_mode": "PARKED", "mode_seq": 1, "confirm_us": 20}])
rows = [{"ts_us": "1", "mode": "DRIVE"}, {"ts_us": "2", "mode": "PARKED"}, {"ts_us": "3", "mode": "PARKED"}, {"ts_us": "4", "mode": "DRIVE"}, {"ts_us": "5", "mode": "PARKED"}]
check("parked_windows", S.mode_windows(rows, "PARKED") == [(2, 4), (5, None)])
check("in_windows", S.in_windows(3, [(2, 4)]) and not S.in_windows(4, [(2, 4)]) and S.in_windows(9, [(5, None)]) and not S.in_windows(1, [(2, 4)]))
print(f"tests/scripts/test_a11_summary.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
