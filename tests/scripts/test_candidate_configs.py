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
# A11 (Prompt 17 Tasks 4-5): rc4, rc5, 2.0.0 at 0x8; P-A9-1 retest variants X (same path both sides) and Y (TA_DATA_BASE)
check("a11_variants_known", all(v in C.VARIANTS for v in ("150rc4", "150rc5", "200")) and C.image_ref("200") == "local/telematics-agent-200:2.0.0"
      and C.image_ref("150rc4") == "local/telematics-agent-150rc4:1.5.0-rc4" and C.image_ref("150rc5") == "local/telematics-agent-150rc5:1.5.0-rc5")
check("a11_combos_unchanged_a9_six", len(C.combos()) == 6)
x = C.render_args("140", "0x8", "POD", 18080, data_variant="X")
check("variant_x_same_path_both_sides", "/data/telematics=/data/telematics" in x and not any(e.startswith("TA_DATA_BASE") for e in x) and "/dev/socket=/dev/socket" in x)
y = C.render_args("200", "0x8", "POD", 18080, data_variant="Y")
check("variant_y_same_path_and_env", "/data/ballast-cand/telematics=/data/ballast-cand/telematics" in y and "TA_DATA_BASE=/data/ballast-cand" in y)
check("a11_names", C.container_name("140", "0x8", data_variant="X") == "ballast-a11-ta140-m8-dX" and C.container_name("150rc4", "0x8") == "ballast-a11-ta150rc4-m8")
check("a11_rc4_rc5_no_data_no_worker", not any("/data" in e or "worker" in e for e in C.render_args("150rc4", "0x8", "POD", 18080) + C.render_args("150rc5", "0x8", "POD", 18080)))
check("a11_refuses_data_variant_for_rc4", raises(lambda: C.render_args("150rc4", "0x8", "POD", 18080, data_variant="X")))
check("a11_refuses_bad_data_variant", raises(lambda: C.render_args("140", "0x8", "POD", 18080, data_variant="Q")))  # A13: Z became a real variant (D-3)
z = C.render_args("140", "0x8", "POD", 18080, data_variant="Z")
check("a13_variant_z_shmem_same_path_and_env", "/dev/shmem/telematics=/dev/shmem/telematics" in z and "TA_DATA_BASE=/dev/shmem" in z and "/dev/socket=/dev/socket" in z
      and C.render_args("200", "0x8", "POD", 18080, data_variant="Z").count("TA_DATA_BASE=/dev/shmem") == 1)
check("a11_refuses_both_mount_kinds", raises(lambda: C.render_args("140", "0x8", "POD", 18080, data_mount=True, data_variant="X")))
check("a11_mask_only_0x8", raises(lambda: C.render_args("200", "0x2", "POD", 18080)))
r = subprocess.run([sys.executable, os.path.join(HERE, "../../scripts/lib/candidate-configs.py"), "--data-variant", "Y", "--args", "200", "0x8", "POD"], capture_output=True, text=True)
check("a11_cli_data_variant", r.returncode == 0 and "TA_DATA_BASE=/data/ballast-cand" in r.stdout.split("\n"))
print(f"tests/scripts/test_candidate_configs.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
