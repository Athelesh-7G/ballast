#!/usr/bin/env python3
"""Tests of scripts/a13-warn-freeze.py (PROMPT 20/21 D-6; written before the implementation).
D-6: warn_us = max(1.25 x pooled C0 p99.9, 1.1 x pooled C0 max), rounded UP to the next 100 us, computed from the
pooled all-cycles C0 statistics of scripts/summarize.py; it must be below 5000 us, else STOP (exit 4). Exact
arithmetic (no float rounding trap); refuses to overwrite an existing frozen file (exit 3); bad input exit 2."""
import importlib.util, json, os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "../../scripts/a13-warn-freeze.py")
spec = importlib.util.spec_from_file_location("wf", SCRIPT)
W = importlib.util.module_from_spec(spec); spec.loader.exec_module(W)
checks = fails = 0
INF = float("inf")


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


r = W.freeze_value(1600, 2000)
check("max_dominates_exact_float_trap", r["value"] == 2200 and r["ok"])          # 1.1*2000 = 2200 exactly (float gives 2200.0000000000005)
r = W.freeze_value(2000, 2000)
check("p999_dominates", r["value"] == 2500 and r["ok"])                           # 1.25*2000 = 2500 vs 2200
check("round_up_next_100", W.freeze_value(1601, 1000)["value"] == 2100)          # 2001.25 -> 2100
check("exact_multiple_kept", W.freeze_value(1680, 100)["value"] == 2100)         # 2100.0 exactly
check("max_rounding", W.freeze_value(100, 2103)["value"] == 2400)                # 2313.3 -> 2400
r = W.freeze_value(3999, 4000)
check("at_limit_5000_stops", r["value"] == 5000 and not r["ok"])                 # 4998.75 -> 5000, not below 5000
check("just_below_ok", W.freeze_value(3000, 4090)["value"] == 4500 and W.freeze_value(3000, 4090)["ok"])
r = W.freeze_value(1600, INF)
check("censored_max_stops", r["value"] is None and not r["ok"])
for name, a in [("none_p999_error", (None, 2000)), ("negative_error", (-1, 2000)), ("bool_error", (True, 2000))]:
    try:
        W.freeze_value(*a); ok = False
    except ValueError:
        ok = True
    check(name, ok)


def report(p999, vmax, n=12000, trials=(("b/t01", "C0", 6000, True), ("b/t02", "C0", 6000, True), ("b/t03", "C1", 6000, True)), invalid=()):
    return {"label": "PILOT", "warmup": 200, "measured": 6000,
            "table": [{"group": "C0", "trials": 2, "cycles": n, "pooled_all": {"n": n, "p999": {"value": p999, "n": n}, "max": {"value": vmax, "n": n}}},
                      {"group": "C1", "trials": 1, "cycles": 6000, "pooled_all": {"n": 6000, "p999": {"value": 9, "n": 6000}, "max": {"value": 99999, "n": 6000}}}],
            "trials": [{"trial_id": t, "group": g, "cycles": c, "complete": ok} for t, g, c, ok in trials], "invalid": list(invalid)}


g = W.from_report(report(1689, 2103))
check("from_report_c0_only", g["p999"] == 1689 and g["max"] == 2103 and g["n"] == 12000 and g["trial_ids"] == ["b/t01", "b/t02"] and g["cycles"] == [6000, 6000])
try:
    W.from_report(report(None, 2103, n=900)); ok = False
except ValueError:
    ok = True
check("p999_missing_refused", ok)
try:
    W.from_report({"table": [], "trials": []}); ok = False
except ValueError:
    ok = True
check("no_c0_refused", ok)
with tempfile.TemporaryDirectory() as d:
    js = os.path.join(d, "s.json"); md = os.path.join(d, "warn.md")
    json.dump(report(1689, 2103), open(js, "w"))
    cp = subprocess.run([sys.executable, SCRIPT, js, "--out-md", md, "--source", "cmd here"], capture_output=True, text=True)
    t = open(md).read() if os.path.exists(md) else ""
    check("cli_writes_md", cp.returncode == 0 and "warn_us = 2400" in t and "1689" in t and "2103" in t and "b/t01" in t and "cmd here" in t
          and cp.stdout.strip().endswith("warn_us=2400"))
    cp = subprocess.run([sys.executable, SCRIPT, js, "--out-md", md, "--source", "x"], capture_output=True, text=True)
    check("cli_refuses_overwrite_exit3", cp.returncode == 3 and "warn_us = 2400" in open(md).read())
    md2 = os.path.join(d, "w2.md"); json.dump(report(4000, 4500), open(js, "w"))
    cp = subprocess.run([sys.executable, SCRIPT, js, "--out-md", md2, "--source", "x"], capture_output=True, text=True)
    check("cli_limit_exit4_no_file", cp.returncode == 4 and not os.path.exists(md2))
    open(js, "w").write("{")
    cp = subprocess.run([sys.executable, SCRIPT, js, "--out-md", os.path.join(d, "w3.md"), "--source", "x"], capture_output=True, text=True)
    check("cli_bad_json_exit2", cp.returncode == 2)
print(f"tests/scripts/test_warn_freeze.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
