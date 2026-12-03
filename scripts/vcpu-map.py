#!/usr/bin/env python3
"""A8c Task 4: observed QEMU vCPU-thread -> guest-CPU mapping (no sudo).

For each guest CPU k in 0..3, twice: the A8b hiccup tool runs in the guest as a pure spinner pinned to CPU k at FIFO 5
(below sshd and ham; threshold far above any gap, so it records nothing) for 10 s; the host reads
/proc/<qemu>/task/<tid>/schedstat run_time of every QEMU TID before and after. The TID whose run_time grew by at
least 80 % of 10 s is that vCPU's thread (scripts/lib/vcpumap.py). Mapping valid only for this QEMU process.

  scripts/vcpu-map.py            run and write results/raw/a8c/vcpumap-<ts>/ and results/qnx/a8c/vcpu-map.json
Exit: 0 mapping ok; 3 mapping ambiguous/inconsistent (STOP); 4 precondition failed; 5 guest unresponsive (STOP).
"""
import datetime, hashlib, json, os, subprocess, sys, time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "scripts", "lib"))
import vcpumap  # noqa: E402

T = os.path.join(REPO, "scripts", "target.sh")
TD = "/tmp/ballast_a8b"
SPIN_S, PRIO, REPEATS = 10, 5, 2


def sh(args, timeout):
    p = subprocess.run(args, capture_output=True, text=True, timeout=timeout)
    return p.returncode, p.stdout + p.stderr


def snapshot(pid):
    snap = {}
    for tid in sorted(os.listdir(f"/proc/{pid}/task"), key=int):
        try:
            with open(f"/proc/{pid}/task/{tid}/schedstat") as f:
                ss = vcpumap.parse_schedstat(f.read())
            with open(f"/proc/{pid}/task/{tid}/comm") as f:
                comm = f.read().strip()
            with open(f"/proc/{pid}/task/{tid}/stat") as f:
                st = f.read().rsplit(")", 1)[1].split()
            snap[int(tid)] = {"run_time_ns": ss[0] if ss else None, "comm": comm, "start_time": st[19], "last_cpu": int(st[36])}
        except OSError:
            continue
    return snap


def main():
    ts = datetime.datetime.now().strftime("%Y%m%dT%H%M%S")
    raw = os.path.join(REPO, "results", "raw", "a8c", f"vcpumap-{ts}")
    os.makedirs(raw)
    log = open(os.path.join(raw, "log.txt"), "w")

    def say(s):
        print(s); log.write(s + "\n"); log.flush()

    rc, out = sh([os.path.join(REPO, "scripts", "pin-qemu.sh"), "--verify"], 120)
    tb = "TIMING-READY" if "VERDICT: TIMING-READY" in out else "NOT-READY"
    say("timing_before: " + tb)
    if tb != "TIMING-READY":
        return 4
    pid = int(open(os.path.join(REPO, "qnx-vm", "output", "qemu.pid")).read().strip())
    comm = open(f"/proc/{pid}/comm").read().strip()
    start = open(f"/proc/{pid}/stat").read().rsplit(")", 1)[1].split()[19]
    say(f"qemu pid {pid} comm {comm} start_time {start}")
    if comm != "qemu-system-x86":
        return 4
    want = [l.split()[0] for l in open(os.path.join(REPO, "build", "a8b", "SHA256SUMS")) if l.split()[1] == "hiccup"][0]
    rc, out = sh([T, "ssh", "root", f"openssl dgst -sha256 {TD}/hiccup; pidin -f an | grep -E 'hiccup|calprobe|wakeprobe|spinhot|lka_steer|actuator_gw|vehicle_plant' | grep -v grep || echo CLEAN"], 60)
    say("target: " + out.strip().replace("\n", " | "))
    if want not in out or "CLEAN" not in out:
        return 4
    trials = []
    for rep in range(1, REPEATS + 1):
        for k in range(4):
            rid = f"a8c-map-{ts}-k{k}-r{rep}"
            b = snapshot(pid)
            t0 = time.monotonic_ns()
            cmd = (f"{TD}/hiccup --run-id {rid} --cpu {k} --prio {PRIO} --duration-s {SPIN_S} --threshold-us 100000000 "
                   f"--capacity 16 --hist-bins 16 --tolerance 1e-4; echo exit=$?; f=/dev/shmem/ballast_diag_{rid}_hiccup_cpu{k}.csv; "
                   f"grep '^#' $f; rm -f $f")
            try:
                rc, out = sh([T, "ssh", "root", cmd], SPIN_S + 30)
            except subprocess.TimeoutExpired:
                say(f"STOP: guest unresponsive for more than {SPIN_S + 30} s (look at the QEMU console)")
                return 5
            t1 = time.monotonic_ns()
            a = snapshot(pid)
            with open(os.path.join(raw, f"{rid}.guest.txt"), "w") as f:
                f.write(out)
            deltas = {tid: a[tid]["run_time_ns"] - b[tid]["run_time_ns"] for tid in a if tid in b and a[tid]["start_time"] == b[tid]["start_time"]}
            tr = {"k": k, "rep": rep, "run_id": rid, "host_window_ns": t1 - t0, "guest_exit": out.split("exit=")[1].split()[0] if "exit=" in out else None,
                  "placement": next((l for l in out.splitlines() if l.startswith("# placement=")), None), "deltas_ns": deltas,
                  "before": b, "after": a}
            trials.append(tr)
            with open(os.path.join(raw, f"{rid}.host.json"), "w") as f:
                json.dump(tr, f, indent=1, sort_keys=True)
            say(f"k={k} rep={rep} exit={tr['guest_exit']} window_ms={(t1 - t0) / 1e6:.1f} top={sorted(deltas.items(), key=lambda x: -x[1])[:2]} {tr['placement']}")
    rc, out = sh([os.path.join(REPO, "scripts", "pin-qemu.sh"), "--verify"], 120)
    say("timing_after: " + ("TIMING-READY" if "VERDICT: TIMING-READY" in out else "NOT-READY"))
    rc2, out2 = sh([T, "ssh", "root", "pidin -f an | grep -E 'hiccup' | grep -v grep || echo CLEAN; ls /dev/shmem | grep ballast_diag_a8c || echo NOFILES"], 60)
    say("target_after: " + out2.strip().replace("\n", " | "))
    m = vcpumap.mapping([{"k": t["k"], "deltas_ns": t["deltas_ns"]} for t in trials], SPIN_S * 10**9)
    bad_place = [t["run_id"] for t in trials if not (t["placement"] and t["placement"].endswith("-> OK") and t["guest_exit"] == "0")]
    status = m["status"] if not bad_place else "readback_failed"
    res = {"generated_by": "scripts/vcpu-map.py", "raw_dir": os.path.relpath(raw, REPO), "qemu_pid": pid, "qemu_comm": comm,
           "qemu_start_time_ticks": start, "spin_s": SPIN_S, "spinner_prio": PRIO, "fraction": vcpumap.FRACTION, "repeats": REPEATS,
           "status": status, "mapping_guest_cpu_to_tid": m["map"], "per_trial_identification": m["per_trial"],
           "readback_failed_trials": bad_place,
           "trials": [{"k": t["k"], "rep": t["rep"], "run_id": t["run_id"], "guest_exit": t["guest_exit"], "placement": t["placement"],
                       "host_window_ns": t["host_window_ns"], "run_time_delta_ns_by_tid": {str(x): y for x, y in sorted(t["deltas_ns"].items())}}
                      for t in trials],
           "comm_by_tid": {str(tid): v["comm"] for tid, v in trials[-1]["after"].items()},
           "timing_before": tb, "timing_after": "TIMING-READY" if "VERDICT: TIMING-READY" in out else "NOT-READY",
           "note": "OBSERVED for this QEMU process only (pid and start time above); it can change after a QEMU restart."}
    os.makedirs(os.path.join(REPO, "results", "qnx", "a8c"), exist_ok=True)
    with open(os.path.join(REPO, "results", "qnx", "a8c", "vcpu-map.json"), "w") as f:
        json.dump(res, f, indent=1, sort_keys=True)
    say(f"mapping status {status}: {m['map']}")
    return 0 if status == "ok" else 3


if __name__ == "__main__":
    sys.exit(main())
