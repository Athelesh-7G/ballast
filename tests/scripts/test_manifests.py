#!/usr/bin/env python3
"""Tests of scripts/lib/manifest_check.py and the committed templates config/manifests/*.json (A10 Task 8): plan §3.4
field names, cpu_affinity a LIST converting to the A9 test-config masks ([1] -> 0x2, [3] -> 0x8), no candidate on CPU 0
or 2, priority_cap 60, run_as 10:10, readiness port/path of the agent, placeholders only in the committed templates,
and the filler replacing them (scripts/make-manifests.sh logic)."""
import glob, importlib.util, json, os, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); REPO = os.path.join(HERE, "../..")
spec = importlib.util.spec_from_file_location("mc", os.path.join(REPO, "scripts/lib/manifest_check.py")); M = importlib.util.module_from_spec(spec); spec.loader.exec_module(M)
spec = importlib.util.spec_from_file_location("cc", os.path.join(REPO, "scripts/lib/candidate-configs.py")); CC = importlib.util.module_from_spec(spec); spec.loader.exec_module(CC)
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


def raises(f):
    try:
        f()
    except ValueError:
        return True
    return False


check("mask_conversion", M.mask([1]) == "0x2" and M.mask([3]) == "0x8" and M.mask([1, 3]) == "0xa")
check("mask_refuses_bad", raises(lambda: M.mask([])) and raises(lambda: M.mask("3")) and raises(lambda: M.mask([4])) and raises(lambda: M.mask([1, 1])))
check("forbidden_cpus", M.forbidden([0]) and M.forbidden([2, 3]) and not M.forbidden([1]) and not M.forbidden([3]))
T = sorted(glob.glob(os.path.join(REPO, "config/manifests/*.json")))
names = sorted(os.path.basename(t) for t in T)
check("five_templates", names == ["telematics-1.5.0-rc2.comfort.json", "telematics-1.5.0-rc2.steering.json", "telematics-1.5.0-rc3.comfort.json",
                                   "telematics-1.5.0-rc3.steering.json", "telematics-1.5.0.json"])
want = {"telematics-1.5.0.json": ("150", "0x8"), "telematics-1.5.0-rc2.steering.json": ("150rc2", "0x2"), "telematics-1.5.0-rc2.comfort.json": ("150rc2", "0x8"),
        "telematics-1.5.0-rc3.steering.json": ("150rc3", "0x2"), "telematics-1.5.0-rc3.comfort.json": ("150rc3", "0x8")}
for t in T:
    d = json.load(open(t)); n = os.path.basename(t); v, m = want[n]
    errs = M.check_template(d)
    check(f"{n}: plan fields and rules ({errs})", errs == [])
    check(f"{n}: mask equals the A9 test config ({m})", M.mask(d["placement"]["cpu_affinity"]) == m and m in CC.VARIANTS[v]["masks"])
    check(f"{n}: image_ref equals the A9 image", d["package"]["image_ref"] == CC.image_ref(v) and d["version"]["to"] == CC.VARIANTS[v]["tag"])
    check(f"{n}: priority_cap 60, run_as 10:10", d["placement"]["priority_cap"] == 60 and d["placement"]["security_context"] == {"run_as_user": 10, "run_as_group": 10})
    check(f"{n}: readiness matches the agent", d["readiness"]["port"] == CC.PORT and d["readiness"]["path"] == "/health")
    check(f"{n}: placeholders present", d["package"]["file"] == M.PH_FILE and d["package"]["sha256"] == M.PH_SHA)
bad = json.load(open(T[0])); bad["placement"]["cpu_affinity"] = [2]
check("check_refuses_cpu2", any("CPU 0 or 2" in e for e in M.check_template(bad)))
bad = json.load(open(T[0])); bad["placement"]["cpu_affinity"] = [1, 3]
check("check_refuses_multi_cpu_0xa (plan §511: non-cluster mask)", any("single CPU" in e for e in M.check_template(bad)))
bad = json.load(open(T[0])); bad["placement"]["cpu_affinity"] = "0x8"
check("check_refuses_mask_string", any("list" in e for e in M.check_template(bad)))
bad = json.load(open(T[0])); bad["extra"] = 1; del bad["policy"]
e = M.check_template(bad)
check("check_refuses_unknown_and_missing_fields", any("extra" in x for x in e) and any("policy" in x for x in e))
bad = json.load(open(T[0])); bad["placement"]["priority_cap"] = 63
check("check_refuses_prio_cap", any("priority_cap" in x for x in M.check_template(bad)))
d = json.load(open(T[0]))
f = M.fill(d, "telematics-agent-150-1.5.0.tar", "ab" * 32)
check("fill_replaces_placeholders", f["package"]["file"] == "telematics-agent-150-1.5.0.tar" and f["package"]["sha256"] == "ab" * 32 and d["package"]["file"] == M.PH_FILE)
check("fill_refuses_bad_sha", raises(lambda: M.fill(d, "x.tar", "zz")))
check("filled_has_no_placeholder", "@" not in json.dumps(f))
print(f"tests/scripts/test_manifests.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
