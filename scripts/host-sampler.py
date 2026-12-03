#!/usr/bin/env python3
"""scripts/host-sampler.py: A8b host-side scheduler sampler for the QEMU process (measurement only).

  python3 scripts/host-sampler.py --out DIR --duration S [--interval-ms 100] [--pidfile qnx-vm/output/qemu.pid]
                                  [--watch 0,2,4,6] [--missed-ms 150]
  test options: --proc ROOT, --sys ROOT, --no-pin

Before sampling it determines the host CPUs that share no physical core with the watched CPUs (the QEMU CPUs
0,2,4,6 and their SMT siblings are excluded), pins ITSELF there (os.sched_setaffinity) and reads the affinity
back; if no such CPU exists it exits 3 (STOP condition). It never changes any host setting.

Every interval (absolute schedule on the host monotonic clock) it appends to DIR/host.csv:
  kind=sample : actual interval since the previous sample and the sampler's own CPU time in it (overhead);
  kind=thread : for every QEMU thread (all TIDs of the pidfile's pid): comm, the CPU it last ran on (stat field
                39), schedstat run_time and run_delay (ns), voluntary and nonvoluntary context switches;
  kind=cpu    : for each watched CPU and its SMT siblings, /proc/stat deltas (USER_HZ ticks) of user, nice,
                system, idle, iowait, irq, softirq, steal, and scaling_cur_freq (kHz) of the watched CPUs.
Threads are keyed by (tid, start time = /proc/<pid>/task/<tid>/stat field 22), so a reused TID is a different
thread. DIR/events.csv gets appeared / exited / start_time_changed / unreadable events. A failed or partial read
writes empty fields and increments a counter; the sampler never aborts on a read error and ends only on its
duration or SIGTERM/SIGINT. DIR/meta.txt gets the setup, counters, coverage and overhead totals.
"""
import argparse
import os
import signal
import sys
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
CPU_FIELDS = ["user", "nice", "system", "idle", "iowait", "irq", "softirq", "steal"]
HEADER = ["seq", "t_ns", "kind", "tid", "start_time", "comm", "last_cpu", "run_time_ns", "run_delay_ns", "vol_cs",
          "nonvol_cs", "cpu"] + CPU_FIELDS + ["freq_khz", "interval_ns", "own_cpu_ns"]


def parse_cpu_list(text):
    """'0-1,4' -> {0, 1, 4}; raises ValueError on garbage."""
    out = set()
    for part in text.strip().split(","):
        if not part:
            continue
        if "-" in part:
            a, b = part.split("-")
            out.update(range(int(a), int(b) + 1))
        else:
            out.add(int(part))
    return out


def read_text(path):
    with open(path) as f:
        return f.read()


def choose_sampler_cpus(sys_root, watched):
    """Host CPUs that are online and share no physical core with any watched CPU. Returns (allowed, excluded)."""
    base = os.path.join(sys_root, "devices/system/cpu")
    online = parse_cpu_list(read_text(os.path.join(base, "online")))
    excluded = set()
    for c in watched:
        excluded |= parse_cpu_list(read_text(os.path.join(base, f"cpu{c}/topology/thread_siblings_list")))
        excluded.add(c)
    return sorted(online - excluded), sorted(excluded)


def parse_stat(text):
    """/proc/<pid>/task/<tid>/stat -> (comm, start_time, processor). comm may contain spaces and ')'."""
    l, r = text.index("("), text.rindex(")")
    comm = text[l + 1:r]
    rest = text[r + 2:].split()  # rest[0] is field 3 (state)
    return comm, int(rest[22 - 3]), int(rest[39 - 3])


def parse_status_ctxt(text):
    vol = nonvol = None
    for line in text.splitlines():
        if line.startswith("voluntary_ctxt_switches:"):
            vol = int(line.split()[1])
        elif line.startswith("nonvoluntary_ctxt_switches:"):
            nonvol = int(line.split()[1])
    if vol is None or nonvol is None:
        raise ValueError("ctxt switch lines missing")
    return vol, nonvol


def parse_proc_stat(text, cpus):
    out = {}
    for line in text.splitlines():
        p = line.split()
        if p and p[0].startswith("cpu") and p[0] != "cpu":
            c = int(p[0][3:])
            if c in cpus:
                out[c] = [int(x) for x in p[1:1 + len(CPU_FIELDS)]]
    return out


class Sampler:
    def __init__(self, proc_root, sys_root, pid, cpu_rows, freq_cpus):
        self.proc, self.sys, self.pid = proc_root, sys_root, pid
        self.cpu_rows, self.freq_cpus = sorted(cpu_rows), sorted(freq_cpus)
        self.known = {}          # tid -> (start_time, comm)
        self.prev_stat = None
        self.read_errors = 0
        self.seq = 0
        self.prev_t = None
        self.prev_own = None

    def _tdir(self, tid):
        return os.path.join(self.proc, str(self.pid), "task", str(tid))

    def sample(self, t_ns, own_ns):
        """Returns (rows, events). Never raises on a read error."""
        rows, events = [], []
        seq = self.seq
        self.seq += 1
        blank = {k: "" for k in HEADER}
        interval = "" if self.prev_t is None else t_ns - self.prev_t
        own = "" if self.prev_own is None else own_ns - self.prev_own
        self.prev_t, self.prev_own = t_ns, own_ns
        rows.append(dict(blank, seq=seq, t_ns=t_ns, kind="sample", interval_ns=interval, own_cpu_ns=own))
        try:
            tids = sorted(int(x) for x in os.listdir(os.path.join(self.proc, str(self.pid), "task")))
        except (OSError, ValueError):
            self.read_errors += 1
            events.append((t_ns, "unreadable", "", "", "task list"))
            tids = None
        seen = set()
        for tid in tids or []:
            row = dict(blank, seq=seq, t_ns=t_ns, kind="thread", tid=tid)
            d = self._tdir(tid)
            st = None
            try:
                comm, start, proc = parse_stat(read_text(os.path.join(d, "stat")))
                st = start
                row.update(start_time=start, comm=comm, last_cpu=proc)
            except (OSError, ValueError, IndexError):
                self.read_errors += 1
                events.append((t_ns, "unreadable", tid, self.known.get(tid, ("", ""))[1], "stat"))
            try:
                p = read_text(os.path.join(d, "schedstat")).split()
                row.update(run_time_ns=int(p[0]), run_delay_ns=int(p[1]))
            except (OSError, ValueError, IndexError):
                self.read_errors += 1
                events.append((t_ns, "unreadable", tid, row["comm"] or self.known.get(tid, ("", ""))[1], "schedstat"))
            try:
                v, nv = parse_status_ctxt(read_text(os.path.join(d, "status")))
                row.update(vol_cs=v, nonvol_cs=nv)
            except (OSError, ValueError, IndexError):
                self.read_errors += 1
                events.append((t_ns, "unreadable", tid, row["comm"] or self.known.get(tid, ("", ""))[1], "status"))
            rows.append(row)
            seen.add(tid)
            if st is None:
                continue  # identity unknown this sample; keep the previous key
            if tid not in self.known:
                events.append((t_ns, "appeared", tid, row["comm"], f"start_time={st}"))
            elif self.known[tid][0] != st:
                events.append((t_ns, "start_time_changed", tid, row["comm"], f"{self.known[tid][0]}->{st}"))
            self.known[tid] = (st, row["comm"])
        if tids is not None:
            for tid in sorted(set(self.known) - seen):
                events.append((t_ns, "exited", tid, self.known[tid][1], f"start_time={self.known[tid][0]}"))
                del self.known[tid]
        try:
            cur = parse_proc_stat(read_text(os.path.join(self.proc, "stat")), set(self.cpu_rows))
        except (OSError, ValueError):
            self.read_errors += 1
            events.append((t_ns, "unreadable", "", "", "/proc/stat"))
            cur = None
        for c in self.cpu_rows:
            row = dict(blank, seq=seq, t_ns=t_ns, kind="cpu", cpu=c)
            if cur is not None and c in cur and self.prev_stat is not None and c in self.prev_stat:
                for i, k in enumerate(CPU_FIELDS):
                    row[k] = cur[c][i] - self.prev_stat[c][i]
            elif cur is not None and c not in cur:
                self.read_errors += 1
            if c in self.freq_cpus:
                try:
                    row["freq_khz"] = int(read_text(os.path.join(self.sys, f"devices/system/cpu/cpu{c}/cpufreq/scaling_cur_freq")))
                except (OSError, ValueError):
                    self.read_errors += 1
                    events.append((t_ns, "unreadable", "", "", f"cpu{c} scaling_cur_freq"))
            rows.append(row)
        if cur is not None:
            self.prev_stat = cur
        return rows, events


def csv_line(values):
    return ",".join(str(v).replace(",", ";") for v in values) + "\n"


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--duration", type=float, required=True)
    ap.add_argument("--interval-ms", type=float, default=100.0)
    ap.add_argument("--missed-ms", type=float, default=150.0)
    ap.add_argument("--pidfile", default="qnx-vm/output/qemu.pid")
    ap.add_argument("--watch", default="0,2,4,6")
    ap.add_argument("--proc", default="/proc")
    ap.add_argument("--sys", default="/sys")
    ap.add_argument("--no-pin", action="store_true", help="tests only")
    a = ap.parse_args(argv)
    pidfile = a.pidfile if os.path.isabs(a.pidfile) else os.path.join(REPO, a.pidfile)
    try:
        pid = int(read_text(pidfile).strip())
        comm = read_text(os.path.join(a.proc, str(pid), "comm")).strip()
    except (OSError, ValueError) as e:
        print(f"host-sampler: cannot read QEMU pid ({type(e).__name__})", file=sys.stderr)
        return 2
    if not comm.startswith("qemu"):
        print(f"host-sampler: pid {pid} is '{comm}', not qemu", file=sys.stderr)
        return 2
    watched = sorted(parse_cpu_list(a.watch))
    allowed, excluded = choose_sampler_cpus(a.sys, watched)
    if not allowed:
        print("host-sampler: STOP: no host CPU outside the watched CPUs and their SMT siblings", file=sys.stderr)
        return 3
    if a.no_pin:
        readback = "not pinned (--no-pin, tests only)"
    else:
        os.sched_setaffinity(0, set(allowed))
        rb = sorted(os.sched_getaffinity(0))
        if rb != allowed:
            print(f"host-sampler: affinity readback {rb} != {allowed}", file=sys.stderr)
            return 3
        readback = ",".join(map(str, rb))
    os.makedirs(a.out, exist_ok=True)
    stop = {"flag": False}

    def on_sig(_s, _f):
        stop["flag"] = True
    signal.signal(signal.SIGTERM, on_sig)
    signal.signal(signal.SIGINT, on_sig)

    cpu_rows = sorted(set(watched) | set(excluded))
    s = Sampler(a.proc, a.sys, pid, cpu_rows, watched)
    interval = int(a.interval_ms * 1e6)
    missed_ns = int(a.missed_ms * 1e6)
    t0 = time.monotonic_ns()
    own0 = time.process_time_ns()
    end = t0 + int(a.duration * 1e9)
    n = missed = skipped = 0
    max_iv = 0
    nxt = t0
    with open(os.path.join(a.out, "host.csv"), "w") as fh, open(os.path.join(a.out, "events.csv"), "w") as fe:
        fh.write(csv_line(HEADER))
        fe.write(csv_line(["t_ns", "event", "tid", "comm", "detail"]))
        while not stop["flag"]:
            now = time.monotonic_ns()
            if now >= end:
                break
            if now < nxt:
                time.sleep((nxt - now) / 1e9)
                continue
            t = time.monotonic_ns()
            rows, evs = s.sample(t, time.process_time_ns())
            n += 1
            iv = rows[0]["interval_ns"]
            if iv != "":
                max_iv = max(max_iv, iv)
                if iv > missed_ns:
                    missed += 1
            for r in rows:
                fh.write(csv_line([r[k] for k in HEADER]))
            for e in evs:
                fe.write(csv_line(e))
            nxt += interval
            if time.monotonic_ns() > nxt + interval:  # fell behind: skip ahead, never burst
                lag = (time.monotonic_ns() - nxt) // interval
                skipped += lag
                nxt += lag * interval
    t1 = time.monotonic_ns()
    own = time.process_time_ns() - own0
    expected = (t1 - t0) // interval  # over the time actually sampled (the run script stops the sampler by signal)
    with open(os.path.join(a.out, "meta.txt"), "w") as fm:
        for k, v in [("qemu_pid", pid), ("qemu_comm", comm), ("watched_cpus", ",".join(map(str, watched))),
                     ("excluded_cpus_watched_and_smt_siblings", ",".join(map(str, excluded))),
                     ("sampler_cpus", ",".join(map(str, allowed))), ("affinity_readback", readback),
                     ("cpu_rows", ",".join(map(str, cpu_rows))), ("interval_ms", a.interval_ms),
                     ("missed_threshold_ms", a.missed_ms), ("requested_duration_s", a.duration),
                     ("actual_duration_s", f"{(t1 - t0) / 1e9:.3f}"), ("stopped_by_signal", int(stop["flag"])),
                     ("samples", n), ("expected_samples_over_actual_duration", expected),
                     ("coverage", f"{(n / expected) if expected else 0:.4f}"), ("missed_intervals", missed),
                     ("skipped_slots", skipped), ("max_interval_ns", max_iv), ("read_errors", s.read_errors),
                     ("own_cpu_ns_total", own), ("own_cpu_ms_per_s", f"{own / 1e6 / max((t1 - t0) / 1e9, 1e-9):.3f}"),
                     ("note", "sampler confounder: runs on separate cores but shares package power/thermal/frequency")]:
            fm.write(f"{k}={v}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
