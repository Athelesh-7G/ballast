#!/usr/bin/env python3
"""Tests of scripts/lib/candidate-configs.py (A9 Task 8): the six test container configurations (rc2/rc3 x masks
0x2/0x8; 1.4.0/1.5.0 with 0x8), always run_as_user 10, config.command + args with --port and the worker settings,
the A7 network envs and the /dev/socket mount; rendered by render-config.py into valid JSON."""
import importlib.util, json, os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("cc", os.path.join(HERE, "../../scripts/lib/candidate-configs.py"))
C = importlib.util.module_from_spec(spec); spec.loader.exec_module(C)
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


combos = C.combos()
check("six_combos", sorted((v, m) for v, m in combos) == sorted([("140", "0x8"), ("150", "0x8"), ("150rc2", "0x2"), ("150rc2", "0x8"), ("150rc3", "0x2"), ("150rc3", "0x8")]))
a = C.render_args("150rc2", "0x2", "POD", 18080)
check("non_root_uid_10", a[a.index("--run-as") + 1] == "10:10")
check("command_then_args", "--command=/telematics_agent" in a and "--arg=--port" in a and "--arg=18080" in a)
check("worker_settings_explicit_rc2", all(x in a for x in ("--arg=--worker", "--arg=on", "--arg=--worker-prio", "--arg=60", "--arg=--worker-period-us", "--arg=10000", "--arg=--worker-busy-us", "--arg=6000")))
check("rc3_busy_3500", "--arg=3500" in C.render_args("150rc3", "0x8", "POD", 18080))
check("selftest_flag_in_all", all("--arg=--selftest-prio-70" in C.render_args(v, m, "POD", 18080) for v, m in combos))
check("mask_is_hex_string", a[a.index("--cpu-affinity") + 1] == "0x2")
check("network_env_and_socket_mount", "PATH=/proc/boot:/system/lib" in a and "/dev/socket=/dev/socket" in a)
b = C.render_args("140", "0x8", "POD", 18080)
check("no_worker_args_for_140", not any("worker" in x for x in b) and C.image_ref("140").startswith("local/telematics-agent-140:"))
check("refuses_unknown_variant", raises(lambda: C.render_args("150rc9", "0x8", "POD", 18080)))
check("refuses_mask_not_in_plan_for_140", raises(lambda: C.render_args("140", "0x2", "POD", 18080)))
check("refuses_list_mask", raises(lambda: C.render_args("150rc2", "[1]", "POD", 18080)))
check("container_name_prefix", C.container_name("150rc2", "0x2").startswith("ballast-a9-"))
with tempfile.TemporaryDirectory() as d:
    r = subprocess.run([sys.executable, os.path.join(HERE, "../../scripts/lib/candidate-configs.py"), "--out", d, "--pod-id", "0000000000000000000000000000000000000000000000000000000000000000"], capture_output=True, text=True)
    files = sorted(os.listdir(d))
    check("cli_writes_six_files", r.returncode == 0 and len(files) == 6)
    j = json.load(open(os.path.join(d, files[0])))
    q = j["config"]["qnx"]
    check("rendered_json_fields", j["pod_sandbox_id"] == "0000000000000000000000000000000000000000000000000000000000000000" and q["security_context"]["run_as_user"] == 10 and q["resources"]["cpu_affinity"] in ("0x2", "0x8")
          and j["config"]["command"] == ["/telematics_agent"] and j["config"]["args"][:2] == ["--port", "18080"])
# A10 Task 7 (P-A9-1): data-directory mount for 1.4.0/1.5.0 at 0x8
dm = C.render_args("140", "0x8", "POD", 18080, data_mount=True)
check("data_mount_added", "/data/telematics=/data/ballast-cand/telematics" in dm and "/dev/socket=/dev/socket" in dm)
check("data_mount_name_distinct", C.container_name("140", "0x8", data_mount=True) != C.container_name("140", "0x8") and C.container_name("140", "0x8", data_mount=True).startswith("ballast-a10-"))
check("no_data_mount_by_default", not any("ballast-cand" in x for x in C.render_args("140", "0x8", "POD", 18080)))
check("data_mount_only_140_150", raises(lambda: C.render_args("150rc2", "0x8", "POD", 18080, data_mount=True)))
check("data_combos", sorted(C.data_combos()) == [("140", "0x8"), ("150", "0x8")])
print(f"tests/scripts/test_candidate_configs.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
