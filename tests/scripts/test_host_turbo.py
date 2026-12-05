#!/usr/bin/env python3
"""Tests of scripts/host-turbo.py (PROMPT 21, P-A12-2 host turbo-off precondition; written before the implementation),
on a fake sysfs cpu directory (--root / BALLAST_SYSFS_CPU; the real /sys is never written).
check: exit 0 only when intel_pstate/no_turbo reads exactly "1"; exit 5 for "0", a missing file or garbage (fail
closed); prints one JSON line {no_turbo, scaling_driver, ok}. sample: appends one JSON line {label, no_turbo,
scaling_driver, freq_khz: {cpu: [samples]}} with N samples per CPU (diagnostic only; never decides validity)."""
import json, os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "../../scripts/host-turbo.py")
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


def fake(root, no_turbo, cpus=(0, 1, 2), driver="intel_pstate"):
    os.makedirs(f"{root}/intel_pstate", exist_ok=True)
    if no_turbo is not None:
        open(f"{root}/intel_pstate/no_turbo", "w").write(no_turbo)
    for c in cpus:
        os.makedirs(f"{root}/cpu{c}/cpufreq", exist_ok=True)
        open(f"{root}/cpu{c}/cpufreq/scaling_cur_freq", "w").write(f"{1000000 + c}\n")
        open(f"{root}/cpu{c}/cpufreq/scaling_driver", "w").write(driver + "\n")


def run(*a, env=None):
    return subprocess.run([sys.executable, SCRIPT, *a], capture_output=True, text=True, env=env)


with tempfile.TemporaryDirectory() as d:
    for name, val, want in [("on_1_ok", "1\n", 0), ("off_0_refused", "0\n", 5), ("garbage_refused", "yes\n", 5), ("empty_refused", "", 5)]:
        r = f"{d}/{name}"; fake(r, val)
        cp = run("check", "--root", r)
        j = json.loads(cp.stdout) if cp.stdout.strip() else {}
        check(f"check_{name}", cp.returncode == want and j.get("ok") is (want == 0))
    r = f"{d}/missing"; fake(r, None)
    cp = run("check", "--root", r)
    check("check_missing_file_refused", cp.returncode == 5 and json.loads(cp.stdout)["no_turbo"] is None)
    r = f"{d}/env"; fake(r, "0\n")
    cp = run("check", env={**os.environ, "BALLAST_SYSFS_CPU": r})
    check("env_hook_used", cp.returncode == 5)
    r = f"{d}/ok"; fake(r, "1\n")
    cp = run("check", "--root", r)
    check("check_reports_driver", json.loads(cp.stdout)["scaling_driver"] == "intel_pstate")
    out = f"{d}/s.jsonl"
    cp = run("sample", "--root", r, "--cpus", "0,2", "--n", "3", "--interval-s", "0.01", "--label", "start", "--out", out)
    j = json.loads(open(out).read().splitlines()[-1]) if os.path.exists(out) else {}
    check("sample_line", cp.returncode == 0 and j.get("label") == "start" and j.get("no_turbo") == "1"
          and j.get("freq_khz") == {"0": [1000000] * 3, "2": [1000002] * 3})
    cp = run("sample", "--root", r, "--cpus", "0,7", "--n", "1", "--interval-s", "0.01", "--label", "end", "--out", out)
    j = json.loads(open(out).read().splitlines()[-1])
    check("sample_missing_cpu_null_not_crash", cp.returncode == 0 and j["freq_khz"]["7"] == [None] and len(open(out).read().splitlines()) == 2)
    r = f"{d}/off"; fake(r, "0\n")
    cp = run("sample", "--root", r, "--cpus", "0", "--n", "1", "--interval-s", "0.01", "--label", "x", "--out", f"{d}/o.jsonl")
    check("sample_records_off_and_exit0", cp.returncode == 0 and json.loads(open(f"{d}/o.jsonl").read())["no_turbo"] == "0")
    cp = run("sample", "--root", r, "--cpus", "0", "--n", "0", "--interval-s", "0.01", "--label", "x", "--out", f"{d}/o.jsonl")
    check("sample_n0_usage_error", cp.returncode == 2)
print(f"tests/scripts/test_host_turbo.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
