#!/usr/bin/env python3
"""a7-placement-report.py: build the A7 P/D/A/O matrix and the S3 mask-unchanged proofs.

  scripts/a7-placement-report.py [DIR]     (default results/raw/a7/placement)

Reads, per case TAG (S1-P ... S2-O), the files written by scripts/a7-placement.sh:
  TAG.ctrlog.txt   sched_ctr's own report (container logs)
  TAG.pidin1.txt   pidin -p PID rmasks before the native reads
  TAG.readback.txt inspect_probe readback: RB lines (rm1, rm2 = two ThreadCtlExt runmask reads;
                   inh1, inh2 = two inherit-mask reads)
  TAG.pidin2.txt   pidin -p PID rmasks after
For every thread the four-value proof requires pidin1 == rm1 == rm2 == pidin2 for the runmask, and
pidin1 == inh1 == inh2 == pidin2 for the inherit mask where the inherit read returned 0. Prints a
markdown matrix, one proof line per thread, and "PROOF: ALL PASS" or "PROOF: FAIL (...)".
Exit 0 when every proof passes, 1 on any proof failure or missing file.
"""
import os
import re
import sys

D = sys.argv[1] if len(sys.argv) > 1 else "results/raw/a7/placement"
TAGS = ["S1-P", "S1-D", "S1-A", "S1-O", "S2-P", "S2-D", "S2-A", "S2-O"]
CASE = {"P": "cpu_affinity 0x8, no-set-runmask", "D": "no cpu_affinity, no-set-runmask",
        "A": "no cpu_affinity, set-runmask 3 (0x8)", "O": "cpu_affinity 0x2, set-runmask 3 (0x8)"}


def read(tag, kind):
    p = os.path.join(D, "%s.%s.txt" % (tag, kind))
    with open(p, encoding="utf-8", errors="replace") as f:
        return f.read()


def pidin_masks(text):
    out, tid = {}, None
    for line in text.splitlines():
        m = re.match(r"^\s*\d+\s+(\d+)\s", line)
        if m:
            tid = int(m.group(1))
            out[tid] = {}
            continue
        m = re.match(r"^\s*Runmask\s*:\s*0x([0-9a-fA-F]+)", line)
        if m and tid is not None:
            out[tid]["run"] = int(m.group(1), 16)
        m = re.match(r"^\s*Inherit Mask\s*:\s*0x([0-9a-fA-F]+)", line)
        if m and tid is not None:
            out[tid]["inh"] = int(m.group(1), 16)
    return out


def rb(text):
    out = {}
    for line in text.splitlines():
        if not line.startswith("RB "):
            continue
        kv = dict(re.findall(r"(\w+)=(\S+)", line))
        tid = int(kv["tid"])
        out[tid] = {
            "policy": kv["policy"], "prio": int(kv["priority"]),
            "rm1": int(kv["rm1"], 16), "rc1": kv["rc1"], "rm2": int(kv["rm2"], 16), "rc2": kv["rc2"],
            "inh1": int(kv["inh1"], 16), "irc1": kv["irc1"], "inh2": int(kv["inh2"], 16), "irc2": kv["irc2"],
        }
    return out


def selfrep(text):
    s = {"fifo63": None, "fifo70": None, "set_runmask": None, "threads": [], "self": {}}
    for line in text.splitlines():
        m = re.search(r"step=schedset who=main fifo=(\d+) rc=(-?\d+) errno=(\d+)\(([^)]*)\)", line)
        if m:
            s["fifo%s" % m.group(1)] = "rc=%s %s" % (m.group(2), m.group(4))
        m = re.search(r"step=set_runmask who=main requested=(0x[0-9a-f]+) rc=(-?\d+) errno=\d+\(([^)]*)\) previous_runmask=(0x[0-9a-f]+)", line)
        if m:
            s["set_runmask"] = "req %s rc=%s %s (previous %s)" % (m.group(1), m.group(2), m.group(3), m.group(4))
        if "step=set_runmask who=main skipped" in line:
            s["set_runmask"] = "not called"
        m = re.search(r"step=pthread_create fifo=(\d+) rc=(\d+)\(([^)]*)\) tid=(-?\d+)", line)
        if m:
            s["threads"].append("FIFO %s %s tid %s" % (m.group(1), m.group(3), m.group(4)))
        m = re.search(r"step=runmask_read who=(\w+) tid=(\d+) rc=0 rb1_runmask=(0x[0-9a-f]+) rb1_inherit=(0x[0-9a-f]+) rb2_runmask=(0x[0-9a-f]+) rb2_inherit=(0x[0-9a-f]+)(.*)", line)
        if m:
            who, tid = m.group(1), int(m.group(2))
            if who in ("thread", "main_after_runmask_step"):
                s["self"][tid] = (int(m.group(3), 16), int(m.group(4), 16), int(m.group(5), 16), int(m.group(6), 16), "SELF-READ-CHANGED" in m.group(7))
        if "runmask not self-reported" in line:
            s["self"]["not_reported"] = line.strip()
    return s


def main():
    fails, rows, proofs = [], [], []
    for tag in TAGS:
        try:
            ctr, p1, r, p2 = read(tag, "ctrlog"), read(tag, "pidin1"), read(tag, "readback"), read(tag, "pidin2")
        except OSError as e:
            fails.append("%s missing (%s)" % (tag, e))
            continue
        a, b, c, sr = pidin_masks(p1), rb(r), pidin_masks(p2), selfrep(ctr)
        if not b:
            fails.append("%s: no RB lines" % tag)
            continue
        cells = []
        for tid in sorted(b):
            x = b[tid]
            run_ok = a.get(tid, {}).get("run") == x["rm1"] == x["rm2"] == c.get(tid, {}).get("run") and x["rc1"] == "0" and x["rc2"] == "0"
            inh_read = x["irc1"] == "0" and x["irc2"] == "0"
            inh_ok = (a.get(tid, {}).get("inh") == x["inh1"] == x["inh2"] == c.get(tid, {}).get("inh")) if inh_read else None
            ok = run_ok and (inh_ok is not False)
            if not ok:
                fails.append("%s tid %d" % (tag, tid))
            selfv = sr["self"].get(tid)
            proofs.append("%s tid=%d runmask: pidin-before=0x%x read1=0x%x read2=0x%x pidin-after=0x%x -> %s | inherit: pidin-before=0x%x read1=0x%x read2=0x%x pidin-after=0x%x -> %s | self-report %s"
                          % (tag, tid, a.get(tid, {}).get("run", -1), x["rm1"], x["rm2"], c.get(tid, {}).get("run", -1), "PASS" if run_ok else "FAIL",
                             a.get(tid, {}).get("inh", -1), x["inh1"], x["inh2"], c.get(tid, {}).get("inh", -1),
                             "PASS" if inh_ok else ("FAIL" if inh_ok is False else "not readable (irc %s/%s)" % (x["irc1"], x["irc2"])),
                             ("run 0x%x inh 0x%x (rb2 run 0x%x inh 0x%x)%s" % (selfv[0], selfv[1], selfv[2], selfv[3], " SELF-READ-CHANGED" if selfv[4] else "")) if selfv else "-"))
            cells.append("t%d %s%d run 0x%x inh 0x%x" % (tid, x["policy"][0], x["prio"], x["rm1"], x["inh1"]))
        s, case = tag.split("-")
        rows.append("| %s | %s | %s | %s | %s | %s | %s |" % (tag, "uid 10" if s == "S1" else "uid 0", CASE[case], sr["fifo63"], sr["fifo70"], sr["set_runmask"], "; ".join(cells)))
    print("| case | identity | configuration | FIFO 63 | FIFO 70 | main-thread runmask call | inspected threads (tid policy+prio, runmask, inherit mask) |")
    print("|---|---|---|---|---|---|---|")
    for r in rows:
        print(r)
    print()
    for p in proofs:
        print(p)
    print()
    print("PROOF: ALL PASS (%d threads)" % len(proofs) if not fails else "PROOF: FAIL (%s)" % ", ".join(fails))
    return 0 if not fails else 1


if __name__ == "__main__":
    sys.exit(main())
