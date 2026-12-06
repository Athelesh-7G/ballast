#!/usr/bin/env python3
"""Tests of scripts/contain-analyze.py (PROMPT 24 E3), written before the script: probe-output parsing, the BEFORE and
AFTER late windows (lka release time joined to the actuator_gw e2e by cycle; late = e2e > 5000 us), the R-eff
classification (BEFORE == 0 -> UNINFORMATIVE, else AFTER > 0 -> NOT-EFFECTIVE, else EFFECTIVE), the kill lifecycle
summary, per-configuration aggregation (R-op separate from R-eff) and the CLI (--classify; refuses to overwrite)."""
import importlib.util, json, os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "../../scripts/contain-analyze.py")
spec = importlib.util.spec_from_file_location("ca", SCRIPT)
A = importlib.util.module_from_spec(spec); spec.loader.exec_module(A)
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


SCHED_OK = """contain_probe run=r1 boot_id=abc euid=0 op=schedset abilities=planned pid=4242
placement=uid=0 cpu=2 prio=70 runmask_set=0(EOK) run=0x4 inherit=0x4 setsched=0(EOK) policy=FIFO prio=70 -> OK
abilities_call=procmgr_ability(0, ADN_ROOT|AOP_ALLOW|AOP_LOCK|AID_PRIORITY, ADN_ROOT|AOP_ALLOW|AOP_LOCK|AID_SCHEDULE, ADN_ROOT|AOP_ALLOW|AOP_LOCK|AID_SIGNAL, EOL) rc=0(EOK)
target open_rc=0(EOK) info_rc=0(EOK) uid=10 euid=10 num_threads=2 flags=0x0
before tid=1 policy=RR prio=10
before tid=2 policy=FIFO prio=60
before threads=2 end_rc=3(No such process)
thread tid=1 before_policy=RR before_prio=10 set_rc=0(EOK) after_policy=RR after_prio=1
thread tid=2 before_policy=FIFO before_prio=60 set_rc=0(EOK) after_policy=FIFO after_prio=1
schedset open_rc=0(EOK) threads=2 enum_end_rc=3(No such process) to_prio=1
op_result=OK
t_start_us=10000000 t_done_us=10000180 op_us=180
"""
SCHED_EPERM = SCHED_OK.replace("set_rc=0(EOK) after_policy=RR after_prio=1", "set_rc=1(Operation not permitted) after_policy=RR after_prio=10") \
    .replace("op_result=OK", "op_result=FAIL op_error=Operation not permitted step=SchedSet tid=1")
KILL_OK = """contain_probe run=r2 boot_id=abc euid=0 op=kill abilities=planned pid=4242
placement=uid=0 cpu=2 prio=70 -> OK
abilities_call=procmgr_ability(0, ...) rc=0(EOK)
target open_rc=0(EOK) info_rc=0(EOK) uid=10 euid=10 num_threads=2 flags=0x0
kill sig=9(SIGKILL) rc=0(EOK)
kill_track t_zombie_us=10000900 t_gone_us=10002900 polls=3 timeout=0 timeout_ms=5000 poll_interval=1ms(nanosleep)
op_result=OK
t_start_us=10000000 t_done_us=10000900 op_us=900 zombie_us=900 gone_us=2900
"""
KILL_EPERM = """contain_probe run=r3 boot_id=abc euid=0 op=kill abilities=nosignal pid=4242
placement=uid=0 cpu=2 prio=70 -> OK
abilities_call=procmgr_ability(0, ...) rc=0(EOK)
kill sig=9(SIGKILL) rc=1(Operation not permitted)
kill_track t_zombie_us=-1 t_gone_us=-1 polls=0 timeout=0 timeout_ms=5000 poll_interval=1ms(nanosleep)
op_result=FAIL op_error=Operation not permitted step=kill
t_start_us=10000000 t_done_us=-1 op_us=-1 zombie_us=-1 gone_us=-1
"""

# ---- parsing
p = A.parse_probe(SCHED_OK)
check("parse_op_ok", p["op"] == "schedset" and p["abilities"] == "planned" and p["op_result"] == "OK" and p["op_us"] == 180)
check("parse_placement_whole_line", p["placement"].endswith("-> OK") and "AID_SIGNAL" in p["abilities_call"])
check("parse_threads", [(t["tid"], t["before_prio"], t["after_prio"]) for t in p["threads"]] == [(1, 10, 1), (2, 60, 1)])
check("parse_target_uid", p["target_uid"] == 10 and p["target_euid"] == 10)
q = A.parse_probe(SCHED_EPERM)
check("parse_fail_error_exact", q["op_result"] == "FAIL" and q["op_error"] == "Operation not permitted" and q["step"] == "SchedSet")
k = A.parse_probe(KILL_OK)
check("parse_kill", k["kill_sig"] == "9(SIGKILL)" and k["zombie_us"] == 900 and k["gone_us"] == 2900 and k["t_done_us"] == 10000900)
ke = A.parse_probe(KILL_EPERM)
check("parse_kill_fail", ke["op_result"] == "FAIL" and ke["op_error"] == "Operation not permitted" and ke["t_done_us"] == -1)

# ---- windows: lka releases every 10000 us from t0 = 7,000,000; e2e per cycle from the gw rows
lka = [{"cycle": str(c), "release_us": str(6_000_000 + c * 10_000)} for c in range(700)]
def gw(late_before, late_after, t_start=10_000_000, t_done=10_000_180):
    rows = []
    for c in range(700):
        rel = 6_000_000 + c * 10_000
        e = 3000
        if t_start - 2_000_000 <= rel < t_start and c % 50 == 0 and late_before:
            e = 6000
        if t_done <= rel < t_done + 2_000_000 and c % 50 == 1 and late_after:
            e = 5001
        rows.append({"cycle": str(c), "e2e_us": str(e)})
    return rows
w = A.windows(lka, gw(True, False), 10_000_000, 10_000_180)
check("before_window_count", w["before"]["n"] == 200 and w["before"]["late"] == 4 and w["after"]["late"] == 0)
check("after_window_starts_at_done", w["after"]["n"] == 200 and w["after"]["first_release_us"] >= 10_000_180)
w2 = A.windows(lka, gw(True, True), 10_000_000, 10_000_180)
check("after_late_counted_strict", w2["after"]["late"] == 4)
g3 = gw(False, False); g3[290]["e2e_us"] = "5000"; g3[291]["e2e_us"] = "-1"; g3[292]["e2e_us"] = ""
w3 = A.windows(lka, g3, 10_000_000, 10_000_180)
check("equal_5000_not_late_and_no_e2e_counted", w3["before"]["late"] == 0 and w3["before"]["no_e2e"] == 2)
check("window_complete_flags", w["before"]["complete"] and w["after"]["complete"]
      and not A.windows(lka, gw(False, False), 8_000_000, 8_000_000)["before"]["complete"])  # 6.0-8.0 s lies in the warm-up (measured from 8.0 s)
check("after_window_failed_op_uses_start", A.windows(lka, gw(False, False), 10_000_000, -1)["after"]["first_release_us"] >= 10_000_000)

# ---- classification
check("classify_effective", A.classify(3, 0) == "EFFECTIVE")
check("classify_not_effective", A.classify(3, 1) == "NOT-EFFECTIVE")
check("classify_uninformative_first", A.classify(0, 0) == "UNINFORMATIVE" and A.classify(0, 2) == "UNINFORMATIVE")

# ---- lifecycle
def st(state, pid, attempt=0, exit_code=0, signaled="0", cid="c" * 64):
    return {"status": {"id": cid, "state": state, "exit_code": exit_code, "metadata": {"attempt": attempt},
                       "annotations": {"com.qnx.containers.container.status.pid": str(pid), "com.qnx.containers.container.status.signaled": signaled}}}
lc = A.lifecycle({"before": {"status": st(1, 4242), "pid_alive": True},
                  "after": {"status": st(2, 4242, exit_code=9, signaled="1"), "pid_alive": False},
                  "end": {"status": st(2, 4242, exit_code=9, signaled="1"), "pid_alive": False}})
check("lifecycle_basic", lc["id_same"] and lc["state_before"] == "RUNNING" and lc["state_after"] == "EXITED" and not lc["restarted"]
      and lc["exit_code_after"] == 9 and lc["signaled_after"] == "1" and lc["pid_alive_after"] is False)
lr = A.lifecycle({"before": {"status": st(1, 4242), "pid_alive": True}, "after": {"status": st(1, 5555, attempt=1), "pid_alive": False},
                  "end": {"status": st(1, 5555, attempt=1), "pid_alive": False}})
check("lifecycle_restart_detected", lr["restarted"] and lr["pid_after"] == 5555 and lr["attempt_after"] == 1)
check("lifecycle_missing", A.lifecycle(None) is None)

# ---- CLI over a synthetic block
def write_trial(blk, i, cond, valid, probe, gwrows, lcy=None, slot=None, att=1, repeat_of=None):
    td = os.path.join(blk, f"t{i:02d}-{cond}-on" + ("" if att == 1 else f"-a{att}")); os.makedirs(td)
    run = f"r{i}{'' if att == 1 else 'a'}"
    json.dump({"trial_id": f"blk/t{i:02d}", "run_id": run, "condition": cond, "valid": valid, "slot": slot or i, "attempt": att,
               "repeat_of_slot": repeat_of, "environment": {"guest_boot_id": "abc"}}, open(os.path.join(td, "trial.json"), "w"))
    open(os.path.join(td, "contain-probe.txt"), "w").write(probe)
    with open(os.path.join(td, f"ballast_run_{run}_lka_steer.csv"), "w") as f:
        f.write("run_id,cycle,release_us\n" + "".join(f"{run},{r['cycle']},{r['release_us']}\n" for r in lka))
    with open(os.path.join(td, f"ballast_run_{run}_actuator_gw.csv"), "w") as f:
        f.write("run_id,cycle,e2e_us\n" + "".join(f"{run},{r['cycle']},{r['e2e_us']}\n" for r in gwrows))
    if lcy is not None:
        json.dump(lcy, open(os.path.join(td, "contain-lifecycle.json"), "w"))
    return td

with tempfile.TemporaryDirectory() as d:
    blk = os.path.join(d, "a15k-b1-s3-X"); os.makedirs(blk)
    write_trial(blk, 1, "K-schedset-planned", True, SCHED_OK, gw(True, False))
    write_trial(blk, 2, "K-schedset-noschedule", True, SCHED_EPERM, gw(True, True))
    tk = write_trial(blk, 3, "K-kill-planned", True, KILL_OK, gw(True, False, 10_000_000, 10_000_900),
                     {"before": {"status": st(1, 4242), "pid_alive": True}, "after": {"status": st(2, 4242, exit_code=9, signaled="1"), "pid_alive": False},
                      "end": {"status": st(2, 4242, exit_code=9, signaled="1"), "pid_alive": False}})
    write_trial(blk, 4, "K-schedset-planned", True, SCHED_OK, gw(False, False))                # UNINFORMATIVE, repeated
    write_trial(blk, 6, "K-schedset-planned", True, SCHED_OK, gw(True, False), repeat_of=4)    # its repeat: a new slot
    write_trial(blk, 5, "K-kill-nosignal", False, KILL_EPERM, gw(True, True))                  # INVALID trial: excluded
    cp = subprocess.run([sys.executable, SCRIPT, "--classify", tk], capture_output=True, text=True)
    check("cli_classify", cp.returncode == 0 and cp.stdout.startswith("R-eff=EFFECTIVE before=4 after=0"))
    # the runner classifies BEFORE it writes trial.json: --classify DIR --run-id RUN needs only the probe output and CSVs
    os.rename(os.path.join(tk, "trial.json"), os.path.join(tk, "trial.json.hold"))
    cp = subprocess.run([sys.executable, SCRIPT, "--classify", tk, "--run-id", "r3"], capture_output=True, text=True)
    check("cli_classify_without_trial_json", cp.returncode == 0 and cp.stdout.startswith("R-eff=EFFECTIVE before=4 after=0"))
    cp = subprocess.run([sys.executable, SCRIPT, "--classify", tk], capture_output=True, text=True)
    check("cli_classify_without_trial_json_needs_run_id", cp.returncode == 2)
    os.rename(os.path.join(tk, "trial.json.hold"), os.path.join(tk, "trial.json"))
    oj, om = os.path.join(d, "o.json"), os.path.join(d, "o.md")
    cp = subprocess.run([sys.executable, SCRIPT, "--out-json", oj, "--out-md", om, blk], capture_output=True, text=True)
    check("cli_ok", cp.returncode == 0)
    j = json.load(open(oj)) if os.path.exists(oj) else {}
    g = {(x["op"], x["abilities"]): x for x in j.get("configs", [])}
    sp = g.get(("schedset", "planned"), {})
    check("agg_rop_separate", sp.get("r_op") == {"OK": 3} and g.get(("schedset", "noschedule"), {}).get("r_op") == {"FAIL Operation not permitted (SchedSet)": 1})
    check("agg_reff_final_attempts", sp.get("r_eff") == {"EFFECTIVE": 2} and sp.get("uninformative_repeated") == 1)
    check("agg_latency", sp.get("op_us", {}).get("n") == 3 and sp["op_us"]["max"] == 180)
    check("agg_not_effective", g.get(("schedset", "noschedule"), {}).get("r_eff") == {"NOT-EFFECTIVE": 1})
    kp = g.get(("kill", "planned"), {})
    check("agg_kill_latencies", kp.get("zombie_us", {}).get("max") == 900 and kp.get("gone_us", {}).get("max") == 2900)
    check("kill_lifecycle_rows", len(j.get("kill_lifecycle", [])) == 1 and j["kill_lifecycle"][0]["id_same"])
    check("invalid_excluded_listed", ("kill", "nosignal") not in g and len(j.get("invalid", [])) == 1)
    check("md_labels", os.path.exists(om) and "R-op" in open(om).read() and "R-eff" in open(om).read())
    cp = subprocess.run([sys.executable, SCRIPT, "--out-json", oj, "--out-md", om, blk], capture_output=True, text=True)
    check("cli_refuses_overwrite", cp.returncode == 3)
print(f"tests/scripts/test_contain_analyze.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
