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
# A11 Task 2.1: the allowed candidate CPUs are a system-level set read from config/functions.json (every function
# profile's allowed_candidate_cpus must be equal); no hard-coded list.
AL = M.allowed_cpus()
check("allowed_set_from_functions_json", AL == frozenset({1, 3}))
check("forbidden_cpus", M.forbidden([0], AL) and M.forbidden([2, 3], AL) and M.forbidden([5], AL) and not M.forbidden([1], AL) and not M.forbidden([3], AL))
with tempfile.TemporaryDirectory() as td:
    fj = json.load(open(os.path.join(REPO, "config/functions.json")))
    fj["functions"]["lka_steer"]["allowed_candidate_cpus"] = [3]
    pth = os.path.join(td, "f.json"); json.dump(fj, open(pth, "w"))
    check("allowed_set_refuses_unequal_profiles", raises(lambda: M.allowed_cpus(pth)))
    del fj["functions"]["lka_steer"]["allowed_candidate_cpus"]; json.dump(fj, open(pth, "w"))
    check("allowed_set_refuses_missing_key", raises(lambda: M.allowed_cpus(pth)))
    fj["functions"]["lka_steer"]["allowed_candidate_cpus"] = [1, 3]; fj["functions"]["mirror_ctl"]["allowed_candidate_cpus"] = [1, 3]; json.dump(fj, open(pth, "w"))
    check("allowed_set_custom_file", M.allowed_cpus(pth) == frozenset({1, 3}))
    for f in fj["functions"].values(): f["allowed_candidate_cpus"] = [3]
    json.dump(fj, open(pth, "w")); t0 = json.load(open(os.path.join(REPO, "config/manifests/telematics-1.5.0-rc2.steering.json")))
    check("check_uses_given_allowed_set", any("allowed" in e for e in M.check_template(t0, M.allowed_cpus(pth))))
T = sorted(glob.glob(os.path.join(REPO, "config/manifests/*.json")))
names = sorted(os.path.basename(t) for t in T)
check("nine_templates (A10 five + A11 rc4, rc5, tampered, 2.0.0.parked)", names == ["telematics-1.5.0-rc2.comfort.json", "telematics-1.5.0-rc2.steering.json", "telematics-1.5.0-rc3.comfort.json",
                                   "telematics-1.5.0-rc3.steering.json", "telematics-1.5.0-rc4.json", "telematics-1.5.0-rc5.json",
                                   "telematics-1.5.0-tampered.json", "telematics-1.5.0.json", "telematics-2.0.0.parked.json"])
want = {"telematics-1.5.0.json": ("150", "0x8"), "telematics-1.5.0-rc2.steering.json": ("150rc2", "0x2"), "telematics-1.5.0-rc2.comfort.json": ("150rc2", "0x8"),
        "telematics-1.5.0-rc3.steering.json": ("150rc3", "0x2"), "telematics-1.5.0-rc3.comfort.json": ("150rc3", "0x8"),
        "telematics-1.5.0-rc4.json": ("150rc4", "0x8"), "telematics-1.5.0-rc5.json": ("150rc5", "0x8"),
        "telematics-1.5.0-tampered.json": ("150", "0x8"), "telematics-2.0.0.parked.json": ("200", "0x8")}
for t in T:
    d = json.load(open(t)); n = os.path.basename(t); v, m = want[n]
    errs = M.check_template(d)
    check(f"{n}: plan fields and rules ({errs})", errs == [])
    check(f"{n}: mask equals the A9 test config ({m})", M.mask(d["placement"]["cpu_affinity"]) == m and m in CC.VARIANTS[v]["masks"])
    check(f"{n}: image_ref equals the A9 image", d["package"]["image_ref"] == CC.image_ref(v) and d["version"]["to"] == CC.VARIANTS[v]["tag"])
    check(f"{n}: priority_cap 60, run_as 10:10", d["placement"]["priority_cap"] == 60 and d["placement"]["security_context"] == {"run_as_user": 10, "run_as_group": 10})
    check(f"{n}: readiness matches the agent", d["readiness"]["port"] == CC.PORT and d["readiness"]["path"] == "/health")
    check(f"{n}: placeholders present", d["package"]["file"] == M.PH_FILE and d["package"]["sha256"] == M.PH_SHA)
for cpu, name in ((0, "cpu0"), (2, "cpu2"), (5, "unknown_cpu5")):
    bad = json.load(open(T[0])); bad["placement"]["cpu_affinity"] = [cpu]
    check(f"check_refuses_{name}", len(M.check_template(bad)) > 0 and any("allowed" in e or "unknown CPU" in e for e in M.check_template(bad)))
for cpu in (1, 3):
    ok = json.load(open(T[0])); ok["placement"]["cpu_affinity"] = [cpu]
    check(f"check_accepts_cpu{cpu}", M.check_template(ok) == [])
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
# A11 Task 6: vehicle modes per update class (plan §277, scenario 13): PARKED-only is a valid manifest; 2.0.0 (data
# migration from 1.4.0's v1 cache) must declare from/running_version 1.4.0 and vehicle_mode ["PARKED"] only.
pk = json.load(open(os.path.join(REPO, "config/manifests/telematics-1.5.0.json"))); pk["requires"]["vehicle_mode"] = ["PARKED"]
check("parked_only_accepted", M.check_template(pk) == [])
v2 = json.load(open(os.path.join(REPO, "config/manifests/telematics-2.0.0.parked.json")))
check("v200_declares_140_parked", v2["version"] == {"from": "1.4.0", "to": "2.0.0"} and v2["requires"] == {"running_version": "1.4.0", "vehicle_mode": ["PARKED"]}
      and v2["placement"]["cpu_affinity"] == [3] and v2["placement"]["priority_cap"] == 60)
b = json.loads(json.dumps(v2)); b["requires"]["running_version"] = "1.5.0"
check("v200_refuses_running_version_150", any("running_version" in e for e in M.check_template(b)))
b = json.loads(json.dumps(v2)); b["version"]["from"] = "1.5.0"
check("v200_refuses_from_150", any("version.from" in e for e in M.check_template(b)))
b = json.loads(json.dumps(v2)); b["requires"]["vehicle_mode"] = ["PARKED", "DRIVE"]
check("v200_refuses_drive", any("PARKED" in e for e in M.check_template(b)))
check("v150_drive_still_allowed", M.check_template(json.load(open(os.path.join(REPO, "config/manifests/telematics-1.5.0.json")))) == [])
# tampered package: the manifest carries the PRISTINE digest; verifying the delivered (tampered) archive fails closed
tp = json.load(open(os.path.join(REPO, "config/manifests/telematics-1.5.0-tampered.json")))
check("tampered_template_is_150", tp["package"]["image_ref"] == CC.image_ref("150") and tp["version"] == {"from": "1.4.0", "to": "1.5.0"} and M.is_tampered_template("x/telematics-1.5.0-tampered.json")
      and not M.is_tampered_template("telematics-1.5.0.json"))
check("tampered_archive_name", M.tampered_archive_name("telematics-agent-150-1.5.0.tar") == "telematics-agent-150-1.5.0-tampered.tar")
with tempfile.TemporaryDirectory() as td:
    a = os.path.join(td, "telematics-agent-150-1.5.0.tar"); open(a, "wb").write(bytes(range(256)) * 64)
    t = os.path.join(td, M.tampered_archive_name(os.path.basename(a))); bb = bytearray(open(a, "rb").read()); bb[8192] ^= 1; open(t, "wb").write(bb)
    good = M.fill(tp, os.path.basename(a), M._sha(a))
    check("verify_pristine_ok", M.verify_package(good, a) == [])
    bad = M.fill(tp, os.path.basename(t), M._sha(a))
    e = M.verify_package(bad, t)
    check("verify_tampered_fails_closed", len(e) == 1 and "sha256" in e[0])
    check("verify_missing_archive_fails", len(M.verify_package(good, os.path.join(td, "nope.tar"))) == 1)
    check("verify_name_mismatch_fails", any("file" in x for x in M.verify_package(good, t)))
    pl = json.loads(json.dumps(tp))
    check("verify_placeholder_fails", len(M.verify_package(pl, a)) >= 1)
    o = os.path.join(td, "m.json")
    rc = M.main(["fill", os.path.join(REPO, "config/manifests/telematics-1.5.0-tampered.json"), a, o, "--file", os.path.basename(t)])
    f = json.load(open(o))
    check("cli_fill_file_override_keeps_pristine_digest", rc == 0 and f["package"]["file"] == os.path.basename(t) and f["package"]["sha256"] == M._sha(a))
    check("cli_verify_tampered_exit_1", M.main(["verify", o, t]) == 1 and M.main(["verify", os.path.join(td, "m.json"), a]) == 1)
    o2 = os.path.join(td, "m2.json"); M.main(["fill", os.path.join(REPO, "config/manifests/telematics-1.5.0-tampered.json"), a, o2])
    check("cli_verify_pristine_exit_0", M.main(["verify", o2, a]) == 0)
print(f"tests/scripts/test_manifests.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
