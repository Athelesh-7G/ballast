#!/usr/bin/env python3
"""Tests of scripts/host-idle-snapshot.py on a fake sysfs tree (A8d Task 3). Positive and negative."""
import importlib.util
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "../../scripts/host-idle-snapshot.py")
spec = importlib.util.spec_from_file_location("his", SCRIPT)
his = importlib.util.module_from_spec(spec)
spec.loader.exec_module(his)
checks = fails = 0


def check(name, cond):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
    print(("ok   " if cond else "FAIL ") + name)


STATES = [("POLL", 0, 0), ("C1E", 2, 4), ("C6", 170, 500), ("C10", 230, 700)]


def raises(f):
    try:
        f()
    except ValueError:
        return True
    return False


def w(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def make_tree(root, cpus=8, usage=None, freq=1000000, temps=(("x86_pkg_temp", "53000"), ("acpitz", "50000")), skip_cpuidle_cpu=None, throttle=None, no_throttle_cpu=None):
    usage = usage or {}
    throttle = throttle or {}
    for c in range(cpus):
        base = f"{root}/sys/devices/system/cpu/cpu{c}"
        w(f"{base}/cpufreq/scaling_cur_freq", f"{freq + c}\n")
        if c != no_throttle_cpu:
            ct, pt = throttle.get(c, (5, 7))
            w(f"{base}/thermal_throttle/core_throttle_count", f"{ct}\n"); w(f"{base}/thermal_throttle/package_throttle_count", f"{pt}\n")
        if c == skip_cpuidle_cpu:
            continue
        for i, (n, lat, res) in enumerate(STATES):
            s = f"{base}/cpuidle/state{i}"
            w(f"{s}/name", n + "\n"); w(f"{s}/latency", f"{lat}\n"); w(f"{s}/residency", f"{res}\n"); w(f"{s}/disable", "0\n")
            u = usage.get((c, i), 10 * (i + 1))
            w(f"{s}/usage", f"{u}\n"); w(f"{s}/time", f"{u * 100}\n")
    for z, (t, v) in enumerate(temps):
        w(f"{root}/sys/class/thermal/thermal_zone{z}/type", t + "\n")
        w(f"{root}/sys/class/thermal/thermal_zone{z}/temp", v + "\n")


def main():
    with tempfile.TemporaryDirectory() as d:
        make_tree(d)
        s = his.read_snapshot(d, range(8), "start")
        check("reads_all_cpus", sorted(s["cpus"]) == [str(c) for c in range(8)])
        st = s["cpus"]["0"]["states"]
        check("reads_states_in_order", [x["name"] for x in st] == ["POLL", "C1E", "C6", "C10"])
        check("reads_latency_usage_time", st[2]["latency_us"] == 170 and st[2]["usage"] == 30 and st[2]["time_us"] == 3000)
        check("reads_cur_freq", s["cpus"]["3"]["cur_freq_khz"] == 1000003)
        check("reads_thermal", [(z["type"], z["temp_mC"]) for z in s["thermal"]] == [("x86_pkg_temp", 53000), ("acpitz", 50000)])
        check("max_temp_c", his.max_temp_c(s) == 53.0)
        check("no_errors_on_complete_tree", s["errors"] == [])
        check("label_and_clocks_present", s["label"] == "start" and isinstance(s["host_mono_ns"], int) and "T" in s["wall"])
    # deltas and deep states (latency > 0)
    with tempfile.TemporaryDirectory() as d1, tempfile.TemporaryDirectory() as d2:
        make_tree(d1)
        make_tree(d2, usage={(0, 0): 99, (2, 2): 35})
        a, b = his.read_snapshot(d1, range(8)), his.read_snapshot(d2, range(8))
        dl = his.deltas(a, b)
        check("delta_usage", dl["2"]["C6"]["usage"] == 5 and dl["2"]["C6"]["time_us"] == 500)
        check("delta_zero_elsewhere", dl["5"]["C10"]["usage"] == 0)
        check("poll_is_not_deep", his.deep_usage_increase(a, b, range(8)) == 5)  # cpu0 POLL +89 ignored
        check("deep_states_by_latency", his.deep_state_names(a["cpus"]["0"]) == ["C1E", "C6", "C10"])
        check("deep_increase_restricted_to_cpus", his.deep_usage_increase(a, b, [0, 1]) == 0)
        check("deep_time_fraction", abs(his.deep_time_us(a, b, [2]) - 500) < 1e-9)
    # negative: a missing cpuidle directory, an unreadable temperature, a counter that goes backwards
    with tempfile.TemporaryDirectory() as d:
        make_tree(d, skip_cpuidle_cpu=4, temps=(("x86_pkg_temp", "bogus"),))
        s = his.read_snapshot(d, range(8))
        check("missing_cpuidle_reported", any("cpu4" in e and "cpuidle" in e for e in s["errors"]) and s["cpus"]["4"]["states"] == [])
        check("bad_temp_is_none_and_reported", s["thermal"][0]["temp_mC"] is None and any("thermal_zone0" in e for e in s["errors"]))
        check("max_temp_none_when_unreadable", his.max_temp_c(s) is None)
    with tempfile.TemporaryDirectory() as d1, tempfile.TemporaryDirectory() as d2:
        make_tree(d1, usage={(1, 1): 50})
        make_tree(d2, usage={(1, 1): 40})
        try:
            his.deltas(his.read_snapshot(d1, range(8)), his.read_snapshot(d2, range(8)))
            check("backwards_counter_raises", False)
        except ValueError:
            check("backwards_counter_raises", True)
    # CLI: one JSON line appended per call; temperature limit exit code; deep-flat comparison of the last two lines
    with tempfile.TemporaryDirectory() as d, tempfile.TemporaryDirectory() as o:
        make_tree(d)
        out = os.path.join(o, "snap.jsonl")
        r1 = subprocess.run([sys.executable, SCRIPT, "--root", d, "--out", out, "--label", "start", "--max-temp-c", "95"], capture_output=True, text=True)
        r2 = subprocess.run([sys.executable, SCRIPT, "--root", d, "--out", out, "--label", "end", "--max-temp-c", "95"], capture_output=True, text=True)
        lines = open(out).read().splitlines()
        check("cli_appends_one_line_per_call", r1.returncode == 0 and r2.returncode == 0 and len(lines) == 2 and json.loads(lines[1])["label"] == "end")
        r3 = subprocess.run([sys.executable, SCRIPT, "--deep-flat", out], capture_output=True, text=True)
        check("cli_deep_flat_ok_when_unchanged", r3.returncode == 0 and "deep_usage_increase 0" in r3.stdout)
        r4 = subprocess.run([sys.executable, SCRIPT, "--root", d, "--out", out, "--label", "hot", "--max-temp-c", "50"], capture_output=True, text=True)
        check("cli_temp_limit_exit_3", r4.returncode == 3 and "TEMPERATURE LIMIT" in r4.stdout and len(open(out).read().splitlines()) == 3)
        make_tree(d, usage={(6, 3): 999})
        subprocess.run([sys.executable, SCRIPT, "--root", d, "--out", out, "--label", "x"], capture_output=True, text=True)
        r5 = subprocess.run([sys.executable, SCRIPT, "--deep-flat", out], capture_output=True, text=True)
        check("cli_deep_flat_fails_when_deep_usage_rises", r5.returncode == 1)
        r6 = subprocess.run([sys.executable, SCRIPT, "--deep-rises", out], capture_output=True, text=True)
        check("cli_deep_rises_ok_when_rising", r6.returncode == 0)
        r7 = subprocess.run([sys.executable, SCRIPT, "--root", d, "--out", out, "--cpus", "0-7,x"], capture_output=True, text=True)
        check("cli_rejects_bad_cpu_list", r7.returncode == 2)
    # A8f Task 3: thermal throttle counters and package temperature
    with tempfile.TemporaryDirectory() as d:
        make_tree(d)
        s0 = his.read_snapshot(d, range(8), "start")
        check("reads_throttle_counters", s0["cpus"]["2"]["throttle"] == {"core_throttle_count": 5, "package_throttle_count": 7})
        check("reads_package_temperature", s0["package_temp_mC"] == 53000)
        make_tree(d)
        r = his.throttle_increased(s0, his.read_snapshot(d, range(8), "end"))
        check("no_increase_when_counters_equal", r["increased"] is False and r["unreadable"] == [])
        make_tree(d, throttle={3: (5, 9)})
        r = his.throttle_increased(s0, his.read_snapshot(d, range(8), "end"))
        check("package_increase_detected", r["increased"] is True and r["per_cpu"]["3"] == {"core_throttle_count": 0, "package_throttle_count": 2})
        make_tree(d, throttle={0: (6, 7)})
        check("core_increase_detected", his.throttle_increased(s0, his.read_snapshot(d, range(8), "end"))["increased"] is True)
        make_tree(d, throttle={1: (4, 7)})
        check("decreasing_counter_is_an_error", raises(lambda: his.throttle_increased(s0, his.read_snapshot(d, range(8), "end"))))
    with tempfile.TemporaryDirectory() as d:
        make_tree(d, no_throttle_cpu=5, temps=(("acpitz", "50000"),))
        s1 = his.read_snapshot(d, range(8), "start")
        check("missing_counters_recorded_as_none_with_error", s1["cpus"]["5"]["throttle"] is None and any("cpu5 thermal_throttle" in e for e in s1["errors"]))
        check("no_package_zone_gives_none", s1["package_temp_mC"] is None)
        r = his.throttle_increased(s1, his.read_snapshot(d, range(8), "end"))
        check("unreadable_cpu_listed_not_increase", r["unreadable"] == ["5"] and r["increased"] is False)
        check("old_snapshot_without_counters_is_unreadable", his.throttle_increased({"cpus": {"0": {"states": []}}}, s1)["unreadable"] == [str(c) for c in range(8)])
        out = os.path.join(d, "t.jsonl")
        make_tree(d)
        subprocess.run([sys.executable, SCRIPT, "--root", d, "--out", out, "--label", "a"], capture_output=True, text=True)
        subprocess.run([sys.executable, SCRIPT, "--root", d, "--out", out, "--label", "b"], capture_output=True, text=True)
        check("cli_throttle_check_ok_when_flat", subprocess.run([sys.executable, SCRIPT, "--throttle-check", out], capture_output=True, text=True).returncode == 0)
        make_tree(d, throttle={2: (9, 7)})
        subprocess.run([sys.executable, SCRIPT, "--root", d, "--out", out, "--label", "c"], capture_output=True, text=True)
        check("cli_throttle_check_fails_on_increase", subprocess.run([sys.executable, SCRIPT, "--throttle-check", out], capture_output=True, text=True).returncode == 1)
    print(f"tests/scripts/test_host_idle_snapshot.py: {checks} checks, {fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
