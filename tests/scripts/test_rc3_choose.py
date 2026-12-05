#!/usr/bin/env python3
"""Tests of scripts/a13-rc3-choose.py (PROMPT 20/21 rc3 tuning rule; written before the implementation).
Rule: among the ladder values (groups RC3-<busy_us>), choose the SMALLEST busy_us whose trials ALL have at least one
warning (lka e2e > the frozen warn_us, FRESH) and ZERO misses; every value needs >= the required number of valid
trials (2). No value qualifies -> no choice (exit 4). The summary's warn_us must equal the frozen value (exit 2 if not).
confirm: the confirmation trials of the chosen value must meet the same per-trial test (exit 0 / 4)."""
import importlib.util, json, os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "../../scripts/a13-rc3-choose.py")
spec = importlib.util.spec_from_file_location("rc", SCRIPT)
R = importlib.util.module_from_spec(spec); spec.loader.exec_module(R)
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


def rep(trials, warn=2400):
    return {"warn_us": warn, "trials": [{"trial_id": f"b/t{i:02d}", "group": g, "warnings": w, "misses": m, "complete": True}
                                        for i, (g, w, m) in enumerate(trials, 1)]}


L = [("RC3-2500", 0, 0), ("RC3-2500", 3, 0), ("RC3-3000", 5, 0), ("RC3-3000", 1, 0), ("RC3-3500", 40, 0), ("RC3-3500", 50, 0),
     ("RC3-4000", 300, 2), ("RC3-4000", 280, 0)]
c = R.choose(rep(L), 2400)
check("smallest_qualifying", c["chosen"] == 3000)
row = {r["busy_us"]: r for r in c["table"]}
check("table_all_values_sorted", [r["busy_us"] for r in c["table"]] == [2500, 3000, 3500, 4000])
check("one_trial_without_warning_disqualifies", not row[2500]["qualifies"] and row[2500]["min_warnings"] == 0)
check("a_miss_disqualifies", not row[4000]["qualifies"] and row[4000]["misses"] == 2)
check("larger_value_with_miss_does_not_block_smaller", c["chosen"] == 3000)
c = R.choose(rep([("RC3-2500", 0, 0), ("RC3-2500", 0, 0), ("RC3-3000", 2, 1), ("RC3-3000", 2, 0)]), 2400)
check("none_qualifies", c["chosen"] is None)
c = R.choose(rep([("RC3-2500", 1, 0), ("RC3-3000", 2, 0), ("RC3-3000", 2, 0)]), 2400)
check("too_few_trials_disqualify", c["chosen"] == 3000 and not {r["busy_us"]: r for r in c["table"]}[2500]["qualifies"])
c = R.choose(rep(L + [("C0", 0, 0)]), 2400)
check("non_ladder_groups_ignored", [r["busy_us"] for r in c["table"]] == [2500, 3000, 3500, 4000])
for name, r_, w in [("warn_mismatch_refused", rep(L, warn=3000), 2400), ("no_ladder_refused", rep([("C0", 1, 0)]), 2400)]:
    try:
        R.choose(r_, w); ok = False
    except ValueError:
        ok = True
    check(name, ok)
check("confirm_ok", R.confirm(rep([("RC3-3000", 4, 0), ("RC3-3000", 2, 0)]), 2400, 3000)["ok"])
check("confirm_fails_on_miss", not R.confirm(rep([("RC3-3000", 4, 1), ("RC3-3000", 2, 0)]), 2400, 3000)["ok"])
check("confirm_fails_on_no_warning", not R.confirm(rep([("RC3-3000", 0, 0), ("RC3-3000", 2, 0)]), 2400, 3000)["ok"])
check("confirm_needs_2", not R.confirm(rep([("RC3-3000", 4, 0)]), 2400, 3000)["ok"])
with tempfile.TemporaryDirectory() as d:
    js = os.path.join(d, "s.json"); json.dump(rep(L), open(js, "w"))
    cp = subprocess.run([sys.executable, SCRIPT, "choose", js, "--warn-us", "2400"], capture_output=True, text=True)
    check("cli_choose", cp.returncode == 0 and cp.stdout.strip().endswith("chosen_busy_us=3000"))
    json.dump(rep([("RC3-2500", 0, 0), ("RC3-2500", 0, 0)]), open(js, "w"))
    cp = subprocess.run([sys.executable, SCRIPT, "choose", js, "--warn-us", "2400"], capture_output=True, text=True)
    check("cli_none_exit4", cp.returncode == 4)
    json.dump(rep([("RC3-3000", 4, 0), ("RC3-3000", 2, 0)]), open(js, "w"))
    cp = subprocess.run([sys.executable, SCRIPT, "confirm", js, "--warn-us", "2400", "--busy-us", "3000"], capture_output=True, text=True)
    check("cli_confirm_ok", cp.returncode == 0)
    cp = subprocess.run([sys.executable, SCRIPT, "confirm", js, "--warn-us", "2500", "--busy-us", "3000"], capture_output=True, text=True)
    check("cli_warn_mismatch_exit2", cp.returncode == 2)
print(f"tests/scripts/test_rc3_choose.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
