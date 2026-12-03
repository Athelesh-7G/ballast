#!/usr/bin/env python3
"""Tests of scripts/host-sampler.py on simulated /proc and /sys trees (A8b Task 5.1). Positive and negative."""
import importlib.util
import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("hs", os.path.join(HERE, "../../scripts/host-sampler.py"))
hs = importlib.util.module_from_spec(spec)
spec.loader.exec_module(hs)

checks = fails = 0


def check(name, cond):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
    print(("ok   " if cond else "FAIL ") + name)


def stat_line(tid, comm, start, cpu):
    f = ["S"] + ["0"] * 50          # f[0] = field 3
    f[22 - 3] = str(start)
    f[39 - 3] = str(cpu)
    return f"{tid} ({comm}) " + " ".join(f) + "\n"


def mk_task(proc, pid, tid, comm, start, cpu, rt=1000, rd=50, vol=3, nonvol=1):
    d = os.path.join(proc, str(pid), "task", str(tid))
    os.makedirs(d, exist_ok=True)
    open(os.path.join(d, "stat"), "w").write(stat_line(tid, comm, start, cpu))
    open(os.path.join(d, "schedstat"), "w").write(f"{rt} {rd} 7\n")
    open(os.path.join(d, "status"), "w").write(f"Name:\t{comm}\nvoluntary_ctxt_switches:\t{vol}\nnonvoluntary_ctxt_switches:\t{nonvol}\n")


def mk_tree(root):
    proc, sysr = os.path.join(root, "proc"), os.path.join(root, "sys")
    os.makedirs(os.path.join(proc, "100", "task"))
    open(os.path.join(proc, "100", "comm"), "w").write("qemu-system-x86\n")
    mk_task(proc, 100, 100, "qemu-system-x86", 5000, 0)
    mk_task(proc, 100, 101, "CPU 0/KVM", 5001, 2)
    lines = ["cpu  1 2 3 4 5 6 7 8 0 0"] + [f"cpu{c} {10*c} 0 {c} 100 0 1 2 0 0 0" for c in range(12)]
    open(os.path.join(proc, "stat"), "w").write("\n".join(lines) + "\n")
    base = os.path.join(sysr, "devices/system/cpu")
    os.makedirs(base)
    open(os.path.join(base, "online"), "w").write("0-11\n")
    for c in range(12):
        os.makedirs(os.path.join(base, f"cpu{c}/topology"))
        os.makedirs(os.path.join(base, f"cpu{c}/cpufreq"))
        sib = f"{c - c % 2}-{c - c % 2 + 1}" if c < 8 else str(c)
        open(os.path.join(base, f"cpu{c}/topology/thread_siblings_list"), "w").write(sib + "\n")
        open(os.path.join(base, f"cpu{c}/cpufreq/scaling_cur_freq"), "w").write(f"{4000000 + c}\n")
    return proc, sysr


def main():
    root = tempfile.mkdtemp()
    try:
        proc, sysr = mk_tree(root)
        # CPU choice: SMT siblings of 0,2,4,6 are 1,3,5,7 -> sampler on 8..11
        allowed, excl = hs.choose_sampler_cpus(sysr, [0, 2, 4, 6])
        check("cpus_outside_siblings", allowed == [8, 9, 10, 11] and excl == list(range(8)))
        open(os.path.join(sysr, "devices/system/cpu/online"), "w").write("0-7\n")
        allowed2, _ = hs.choose_sampler_cpus(sysr, [0, 2, 4, 6])
        check("no_cpu_left_is_empty", allowed2 == [])
        open(os.path.join(sysr, "devices/system/cpu/online"), "w").write("0-11\n")
        check("parse_cpu_list", hs.parse_cpu_list("0-2,5,7-8") == {0, 1, 2, 5, 7, 8})
        c, st, p = hs.parse_stat("42 (a) b (c) " + " ".join(["S"] + ["0"] * 18 + ["777"] + ["0"] * 16 + ["3"] + ["0"] * 5))
        check("parse_stat_comm_with_paren_and_space", c == "a) b (c" and st == 777 and p == 3)

        s = hs.Sampler(proc, sysr, 100, [0, 1, 2, 3, 4, 5, 6, 7], [0, 2, 4, 6])
        rows, ev = s.sample(1_000_000, 10)
        kinds = [r["kind"] for r in rows]
        check("first_sample_rows", kinds.count("sample") == 1 and kinds.count("thread") == 2 and kinds.count("cpu") == 8)
        check("first_sample_appeared_events", sorted(e[2] for e in ev if e[1] == "appeared") == [100, 101])
        th = [r for r in rows if r["kind"] == "thread" and r["tid"] == 101][0]
        check("thread_fields", th["comm"] == "CPU 0/KVM" and th["last_cpu"] == 2 and th["run_delay_ns"] == 50 and th["nonvol_cs"] == 1)
        cpu0 = [r for r in rows if r["kind"] == "cpu" and r["cpu"] == 0][0]
        check("first_cpu_delta_empty_freq_read", cpu0["user"] == "" and cpu0["freq_khz"] == 4000000)
        cpu1 = [r for r in rows if r["kind"] == "cpu" and r["cpu"] == 1][0]
        check("sibling_has_no_freq", cpu1["freq_khz"] == "")

        # thread appears; /proc/stat advances
        mk_task(proc, 100, 102, "CPU 1/KVM", 6000, 4)
        lines = ["cpu  1 2 3 4 5 6 7 8 0 0"] + [f"cpu{c} {10*c + 5} 0 {c} 110 0 1 2 0 0 0" for c in range(12)]
        open(os.path.join(proc, "stat"), "w").write("\n".join(lines) + "\n")
        rows, ev = s.sample(1_100_000, 30)
        check("thread_appears", [(e[1], e[2]) for e in ev] == [("appeared", 102)])
        cpu2 = [r for r in rows if r["kind"] == "cpu" and r["cpu"] == 2][0]
        check("cpu_deltas", cpu2["user"] == 5 and cpu2["idle"] == 10 and cpu2["irq"] == 0)
        check("interval_and_overhead", rows[0]["interval_ns"] == 100_000 and rows[0]["own_cpu_ns"] == 20)

        # thread exits
        shutil.rmtree(os.path.join(proc, "100", "task", "101"))
        rows, ev = s.sample(1_200_000, 40)
        check("thread_exits", [(e[1], e[2]) for e in ev] == [("exited", 101)])

        # TID reused with a new start time
        mk_task(proc, 100, 102, "CPU 1/KVM", 9999, 6)
        rows, ev = s.sample(1_300_000, 50)
        check("tid_reuse_detected", [(e[1], e[2]) for e in ev] == [("start_time_changed", 102)])

        # unreadable entry: stat replaced by a directory, schedstat removed; the sampler must not raise
        d = os.path.join(proc, "100", "task", "102")
        os.remove(os.path.join(d, "stat"))
        os.makedirs(os.path.join(d, "stat"))
        os.remove(os.path.join(d, "schedstat"))
        e0 = s.read_errors
        rows, ev = s.sample(1_400_000, 60)
        th = [r for r in rows if r["kind"] == "thread" and r["tid"] == 102][0]
        check("unreadable_events", sorted(e[4] for e in ev if e[1] == "unreadable" and e[2] == 102) == ["schedstat", "stat"])
        check("unreadable_empty_fields", th["start_time"] == "" and th["run_delay_ns"] == "" and th["nonvol_cs"] == 1)
        check("unreadable_counted", s.read_errors == e0 + 2)
        check("unreadable_not_exited", not any(e[1] == "exited" and e[2] == 102 for e in ev))

        # whole task directory unreadable and /proc/stat missing: still no exception
        os.rename(os.path.join(proc, "100", "task"), os.path.join(proc, "100", "task_gone"))
        os.rename(os.path.join(proc, "stat"), os.path.join(proc, "stat_gone"))
        rows, ev = s.sample(1_500_000, 70)
        check("task_list_unreadable_no_raise", any(e[4] == "task list" for e in ev) and any(e[4] == "/proc/stat" for e in ev))
        check("task_list_unreadable_no_false_exit", not any(e[1] == "exited" for e in ev))
        os.rename(os.path.join(proc, "100", "task_gone"), os.path.join(proc, "100", "task"))
        os.rename(os.path.join(proc, "stat_gone"), os.path.join(proc, "stat"))

        # end to end (no pinning in tests), short duration
        pidf = os.path.join(root, "qemu.pid")
        open(pidf, "w").write("100\n")
        out = os.path.join(root, "out")
        rc = hs.main(["--out", out, "--duration", "0.35", "--pidfile", pidf, "--proc", proc, "--sys", sysr, "--no-pin"])
        meta = dict(l.strip().split("=", 1) for l in open(os.path.join(out, "meta.txt")))
        check("main_runs", rc == 0 and int(meta["samples"]) >= 3 and meta["sampler_cpus"] == "8,9,10,11")
        check("main_files", os.path.getsize(os.path.join(out, "host.csv")) > 0 and os.path.exists(os.path.join(out, "events.csv")))
        # negative: pid is not qemu
        open(os.path.join(proc, "100", "comm"), "w").write("bash\n")
        check("not_qemu_refused", hs.main(["--out", out + "2", "--duration", "0.1", "--pidfile", pidf, "--proc", proc, "--sys", sysr, "--no-pin"]) == 2)
        open(os.path.join(proc, "100", "comm"), "w").write("qemu-system-x86\n")
        # negative: no free CPU
        open(os.path.join(sysr, "devices/system/cpu/online"), "w").write("0-7\n")
        check("no_free_cpu_stop", hs.main(["--out", out + "3", "--duration", "0.1", "--pidfile", pidf, "--proc", proc, "--sys", sysr, "--no-pin"]) == 3)
    finally:
        shutil.rmtree(root)
    print(f"tests/scripts/test_host_sampler.py: {checks} checks, {fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
