#!/usr/bin/env python3
"""Tests of scripts/thermal-gate.py (A12): gate logic with injected clock/temperatures (pass at once, pass after
waiting, equality passes, bound exceeded with the lowest value kept, never waits past the bound), the zone lookup
and the CLI on a fake /sys/class/thermal (exit 0 / 4 / 2, JSON line appended), and the peak reader."""
import importlib.util, json, os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "../../scripts/thermal-gate.py")
spec = importlib.util.spec_from_file_location("tg", SCRIPT)
G = importlib.util.module_from_spec(spec); spec.loader.exec_module(G)
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


def run(temps, t_gate, poll, bound):
    clock = [0.0]; it = iter(temps)
    slept = []
    def sleep(s): slept.append(s); clock[0] += s
    return G.gate(lambda: next(it), sleep, lambda: clock[0], t_gate, poll, bound), slept, clock[0]


r, sl, _ = run([65.0], 70, 10, 600)
check("pass_immediately", r["result"] == "pass" and r["waited_s"] == 0 and r["samples"] == 1 and not sl)
r, sl, _ = run([75, 73, 70], 70, 10, 600)
check("equality_passes_after_wait", r["result"] == "pass" and r["temp_pass_c"] == 70 and r["waited_s"] == 20 and r["lowest_c"] == 70)
r, sl, t = run([80] * 100, 70, 10, 600)
check("bound_exceeded", r["result"] == "bound_exceeded" and r["temp_pass_c"] is None and t <= 600 and r["waited_s"] <= 600)
r, _, _ = run([80, 76, 74, 75] + [77] * 100, 70, 10, 40)
check("lowest_kept", r["result"] == "bound_exceeded" and r["lowest_c"] == 74)
r, _, t = run([80] * 100, 70, 7, 30)
check("never_past_bound", t <= 30 and r["samples"] == 5)

with tempfile.TemporaryDirectory() as R:
    for i, (ty, v) in enumerate([("acpitz", 50000), ("x86_pkg_temp", 66000)]):
        os.makedirs(f"{R}/thermal_zone{i}"); open(f"{R}/thermal_zone{i}/type", "w").write(ty + "\n"); open(f"{R}/thermal_zone{i}/temp", "w").write(f"{v}\n")
    check("zone_lookup", G.pkg_zone(R).endswith("thermal_zone1/temp") and G.read_c(G.pkg_zone(R)) == 66.0)
    out = os.path.join(R, "g.jsonl")
    cp = subprocess.run([sys.executable, SCRIPT, "gate", "--t-gate-c", "70", "--poll-s", "0.01", "--bound-s", "1", "--out", out, "--root", R], capture_output=True, text=True)
    check("cli_pass", cp.returncode == 0 and json.loads(open(out).read())["result"] == "pass")
    cp = subprocess.run([sys.executable, SCRIPT, "gate", "--t-gate-c", "60", "--poll-s", "0.01", "--bound-s", "0.05", "--out", out, "--root", R], capture_output=True, text=True)
    check("cli_bound_exit4", cp.returncode == 4 and json.loads(open(out).read().splitlines()[-1])["lowest_c"] == 66.0)
    os.makedirs(f"{R}/empty")
    cp = subprocess.run([sys.executable, SCRIPT, "gate", "--t-gate-c", "70", "--poll-s", "1", "--bound-s", "1", "--root", f"{R}/empty"], capture_output=True, text=True)
    check("cli_no_zone_exit2", cp.returncode == 2)
    sf = os.path.join(R, "s.txt")
    cp = subprocess.run([sys.executable, SCRIPT, "sample", "--interval-s", "0.02", "--duration-s", "0.1", "--out", sf, "--root", R], capture_output=True, text=True)
    cp2 = subprocess.run([sys.executable, SCRIPT, "peak", sf], capture_output=True, text=True)
    check("sample_and_peak", cp.returncode == 0 and cp2.stdout.startswith("peak_c=66.0 samples="))
print(f"tests/scripts/test_thermal_gate.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
