#!/usr/bin/env python3
"""Tests of scripts/host-power.py (PROMPT 24, user decision 2026-12-06: AC-online and power-profile timing
precondition), written before the script. Fake sysfs trees under a temp dir (--root) and a fake profile
(BALLAST_POWER_PROFILE); fail closed on anything missing or unexpected."""
import json, os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "../../scripts/host-power.py")
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


def tree(d, supplies):
    for name, files in supplies.items():
        os.makedirs(os.path.join(d, name), exist_ok=True)
        for k, v in files.items():
            open(os.path.join(d, name, k), "w").write(v + "\n")


def run(root, profile, *extra):
    env = dict(os.environ)
    if profile is None:
        env.pop("BALLAST_POWER_PROFILE", None); env["BALLAST_POWER_PROFILE_CMD"] = "false"
    else:
        env["BALLAST_POWER_PROFILE"] = profile
    cp = subprocess.run([sys.executable, SCRIPT, "check", "--root", root, *extra], capture_output=True, text=True, env=env)
    try:
        j = json.loads(cp.stdout)
    except ValueError:
        j = {}
    return cp.returncode, j


with tempfile.TemporaryDirectory() as t:
    ok = os.path.join(t, "ok"); tree(ok, {"ADP1": {"type": "Mains", "online": "1"}, "BAT1": {"type": "Battery", "status": "Charging", "capacity": "80"}})
    rc, j = run(ok, "performance")
    check("ok_ac_and_performance", rc == 0 and j.get("ok") is True and j.get("ac_online") == "1" and j.get("power_profile") == "performance")
    check("supplies_recorded", j.get("supplies", {}).get("BAT1", {}).get("status") == "Charging" and j["supplies"]["ADP1"]["type"] == "Mains")
    rc, j = run(ok, "balanced")
    check("profile_not_performance_fails", rc == 5 and j.get("ok") is False and j.get("power_profile") == "balanced")
    rc, j = run(ok, None)
    check("profile_unreadable_fails", rc == 5 and j.get("power_profile") is None)
    off = os.path.join(t, "off"); tree(off, {"ADP1": {"type": "Mains", "online": "0"}, "BAT1": {"type": "Battery", "status": "Discharging", "capacity": "19"}})
    rc, j = run(off, "performance")
    check("ac_offline_fails", rc == 5 and j.get("ac_online") == "0" and j.get("ok") is False)
    nom = os.path.join(t, "nomains"); tree(nom, {"BAT1": {"type": "Battery", "online": "1"}, "ucsi": {"type": "USB", "online": "1"}})
    rc, j = run(nom, "performance")
    check("no_mains_supply_fails_closed", rc == 5 and j.get("ac_online") is None)
    two = os.path.join(t, "two"); tree(two, {"ADP0": {"type": "Mains", "online": "0"}, "ADP1": {"type": "Mains", "online": "1"}})
    rc, j = run(two, "performance")
    check("any_mains_online_counts", rc == 0 and j.get("ac_online") == "1")
    bad = os.path.join(t, "bad"); tree(bad, {"ADP1": {"type": "Mains", "online": "yes"}})
    rc, j = run(bad, "performance")
    check("garbage_online_fails", rc == 5)
    rc, j = run(os.path.join(t, "missing"), "performance")
    check("missing_root_fails", rc == 5 and j.get("ok") is False)
print(f"tests/scripts/test_host_power.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
