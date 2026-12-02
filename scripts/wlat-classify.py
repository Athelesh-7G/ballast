#!/usr/bin/env python3
"""wlat-classify.py: A7 Part 2 offline analysis of wlat_probe trials (host; data are E-Q).

  scripts/wlat-classify.py [FULL_DIR] [OUT_DIR]
      defaults: results/raw/a7/full (local, ignored, never staged)  results/raw/a7/wlat (committed subset)

Per trial (files <COND>-t<N>.{meta.txt,a.csv,b.csv,pidin-start.txt,pidin-end.txt} from scripts/a7-wlat.sh):
VALIDITY (any failure -> INVALID, listed with its reason, excluded from pooling):
  * participating threads (W-idle: B; W-fsync, W-shm: A+B; W-fsync-dirty: A+B+dirtier) ran and the
    others are NOT_RUN; for each: set-runmask rc 0, SchedSet rc 0, every get-only read rc 0, each pair of
    reads identical (mask-unchanged rule), established and final runmask == requested mask, established
    and final policy FIFO with the requested priority, and the host pidin snapshots at start and end show
    the requested runmask and priority (policy f) for that tid;
  * controller: sem_wait rc 0, zero spurious wakes, wake timestamp >= the latest participating worker's
    end timestamp; its pidin entries are recorded and flagged if they differ from its own readback;
  * handshake rc 0, no failed write/fsync, B write count = expected releases.
CLASSIFICATION: a B write [before, after] is "overlapping" if it intersects any A fsync interval
  [fsync_start, fsync_end]; otherwise "non-overlapping". W-idle has no fsync intervals: overlap N/A.
STATISTICS: nearest-rank percentiles (rank = ceil(p*n/100)) on integer ns, printed in us with one
  decimal; counts > 1 ms, > 5 ms, > 10 ms; B release lateness (before - release) p99 and max.
OUTPUTS (OUT_DIR): summary.md; <trial>.fsync.csv (every A fsync interval); <trial>.overlap_gt1ms.csv
  (every overlapping B write longer than 1 ms); hist.csv (log2 us bins, both classes, per trial and
  pooled); manifest.csv (name, bytes, rows, sha256 of every FULL_DIR file).
ADEQUACY: each fsync condition must pool >= 300 overlapping B writes over its VALID trials, and every
  condition needs 3 valid trials; otherwise it is flagged UNDERPOWERED / INSUFFICIENT.
Exit 0 if every condition present is valid and adequate, 1 otherwise, 2 on missing input.
"""
import collections
import hashlib
import math
import os
import re
import sys

FULL = sys.argv[1] if len(sys.argv) > 1 else "results/raw/a7/full"
OUT = sys.argv[2] if len(sys.argv) > 2 else "results/raw/a7/wlat"
CONDS = ["W-idle", "W-fsync", "W-fsync-dirty", "W-shm"]
PART = {"W-idle": ["B"], "W-fsync": ["A", "B"], "W-fsync-dirty": ["A", "B", "dirtier"], "W-shm": ["A", "B"]}
ALL = ["A", "B", "dirtier"]
SCHED_FIFO = 1


def pct(s, p):
    if not s:
        return None
    r = max(1, min(len(s), (p * len(s) + 99) // 100))
    return s[r - 1]


def us(v):
    return "-" if v is None else "%.1f" % (v / 1000.0)


def stats(vals):
    s = sorted(vals)
    return {"n": len(s), "p50": pct(s, 50), "p95": pct(s, 95), "p99": pct(s, 99), "max": s[-1] if s else None,
            "gt1": sum(1 for v in s if v > 1000000), "gt5": sum(1 for v in s if v > 5000000), "gt10": sum(1 for v in s if v > 10000000)}


def kv(line):
    return dict(re.findall(r"(\w+)=(\S+)", line))


def parse_meta(path):
    m = {"threads": {}}
    with open(path) as f:
        for line in f:
            line = line.strip()
            if line.startswith("cond="):
                m["head"] = kv(line)
            elif line.startswith("t0="):
                m["t"] = kv(line)
            elif line.startswith("controller "):
                m["ctl"] = kv(line)
            elif line.startswith("thread "):
                d = kv(line)
                m["threads"][d["name"]] = d
            elif line.startswith("counts "):
                m["counts"] = kv(line)
    return m


def parse_pidin(path):
    """runmask/inherit per tid from 'rmasks', priority+policy letter per tid from the plain listing."""
    masks, prio, tid = {}, {}, None
    with open(path) as f:
        for line in f:
            mm = re.match(r"^\s*\d+\s+(\d+)\s+\S+\s+(\d+)([a-z])\s+\S+", line)
            if mm:
                prio[int(mm.group(1))] = (int(mm.group(2)), mm.group(3))
                continue
            mm = re.match(r"^\s*\d+\s+(\d+)\s+\S+\s*$", line)
            if mm:
                tid = int(mm.group(1))
                masks.setdefault(tid, {})
                continue
            mm = re.match(r"^\s*Runmask\s*:\s*0x([0-9a-fA-F]+)", line)
            if mm and tid is not None:
                masks[tid]["run"] = int(mm.group(1), 16)
            mm = re.match(r"^\s*Inherit Mask\s*:\s*0x([0-9a-fA-F]+)", line)
            if mm and tid is not None:
                masks[tid]["inh"] = int(mm.group(1), 16)
    return masks, prio


def read_csv(path, ncols):
    rows = []
    with open(path) as f:
        next(f)
        for line in f:
            parts = line.strip().split(",")
            if len(parts) == ncols:
                rows.append([int(x) for x in parts])
    return rows


def hx(s):
    return int(s, 16)


def validate(cond, m, ps, pe):
    reasons, flags = [], []
    part = PART[cond]
    for name in ALL:
        t = m["threads"].get(name)
        if t is None:
            reasons.append("%s missing from meta" % name)
            continue
        if name not in part:
            if t.get("ran") != "0":
                reasons.append("%s ran but should not" % name)
            continue
        if t.get("ran") != "1":
            reasons.append("%s did not run" % name)
            continue
        want, wp, tid = hx(t["want_mask"]), int(t["want_prio"]), int(t["tid"])
        for k in ("setrm_rc", "schedset_rc", "init1_rc", "init2_rc", "est1_rc", "est2_rc", "fin1_rc", "fin2_rc"):
            if t[k] != "0":
                reasons.append("%s %s=%s" % (name, k, t[k]))
        for a, b in (("init1", "init2"), ("est1", "est2"), ("fin1", "fin2")):
            if t[a + "_run"] != t[b + "_run"] or t[a + "_inh"] != t[b + "_inh"]:
                reasons.append("%s mask changed between reads %s/%s (FAIL of the mask-unchanged rule)" % (name, a, b))
        for a in ("est1", "fin1"):
            if hx(t[a + "_run"]) != want:
                reasons.append("%s %s runmask %s != requested 0x%x" % (name, a, t[a + "_run"], want))
        for a in ("est", "fin"):
            if int(t[a + "_policy"]) != SCHED_FIFO or int(t[a + "_prio"]) != wp:
                reasons.append("%s %s policy/prio %s/%s != FIFO/%d" % (name, a, t[a + "_policy"], t[a + "_prio"], wp))
        for label, (mk, pr) in (("pidin-start", ps), ("pidin-end", pe)):
            if mk.get(tid, {}).get("run") != want:
                reasons.append("%s %s runmask %s != 0x%x" % (name, label, hex(mk.get(tid, {}).get("run", -1)), want))
            if pr.get(tid) != (wp, "f"):
                reasons.append("%s %s prio %s != %df" % (name, label, pr.get(tid), wp))
    c = m["ctl"]
    ends = [int(m["threads"][n]["end_ts"]) for n in part if n in m["threads"] and m["threads"][n].get("ran") == "1"]
    wake = int(c["wake_ts"])
    if c["sem_wait_rc"] != "0":
        reasons.append("controller sem_wait rc %s" % c["sem_wait_rc"])
    if int(c["spurious_wakes"]) != 0:
        reasons.append("controller spurious wakes %s" % c["spurious_wakes"])
    if ends and wake < max(ends):
        reasons.append("controller woke %d ns before the latest worker end" % (max(ends) - wake))
    cw = hx(c["want_mask"])
    for label, (mk, pr) in (("pidin-start", ps), ("pidin-end", pe)):
        e = mk.get(1, {})
        if e.get("run") != cw or e.get("inh") != cw:
            flags.append("controller %s masks run %s inh %s (set 0x%x)" % (label, hex(e.get("run", -1)), hex(e.get("inh", -1)), cw))
    if m["t"]["go_rc"] != "0" or m["t"]["release_rc"] != "0":
        reasons.append("handshake go_rc %s release_rc %s" % (m["t"]["go_rc"], m["t"]["release_rc"]))
    cnt = m["counts"]
    if cnt["a_errors"] != "0" or cnt["dirty_errors"] != "0":
        reasons.append("write/fsync errors a=%s dirty=%s" % (cnt["a_errors"], cnt["dirty_errors"]))
    exp_b = int(m["head"]["dur_s"]) * 1000000 // int(m["head"]["b_period_us"])
    if abs(int(cnt["b_writes"]) - exp_b) > 1:
        reasons.append("b_writes %s != expected %d" % (cnt["b_writes"], exp_b))
    return reasons, flags, (wake, max(ends) if ends else None)


def classify(a_rows, b_rows):
    iv = sorted((r[2], r[3]) for r in a_rows)
    ov, nov, lat, ovrec, failed = [], [], [], [], 0
    j = 0
    for seq, rel, bef, aft in b_rows:
        if aft < 0:
            failed += 1
            aft = -aft
        d = aft - bef
        lat.append(bef - rel)
        while j < len(iv) and iv[j][1] < bef:
            j += 1
        hit = j < len(iv) and iv[j][0] <= aft
        (ov if hit else nov).append(d)
        if hit and d > 1000000:
            ovrec.append((seq, rel, bef, aft, d, iv[j][0], iv[j][1]))
    return ov, nov, lat, ovrec, failed


def hist(vals):
    h = collections.Counter()
    for v in vals:
        x = v / 1000.0
        k = -1 if x < 1 else int(math.floor(math.log2(x)))
        h[k] += 1
    return h


def srow(s):
    return "%d | %s | %s | %s | %s | %d | %d | %d" % (s["n"], us(s["p50"]), us(s["p95"]), us(s["p99"]), us(s["max"]), s["gt1"], s["gt5"], s["gt10"])


def main():
    if not os.path.isdir(FULL):
        print("no %s" % FULL, file=sys.stderr)
        return 2
    os.makedirs(OUT, exist_ok=True)
    trials = collections.defaultdict(list)
    for fn in sorted(os.listdir(FULL)):
        mm = re.match(r"^(W-[a-z-]+)-t(\d+)\.meta\.txt$", fn)
        if mm:
            trials[mm.group(1)].append(int(mm.group(2)))
    md = ["# A7 Part 2: write() latency with measured fsync overlap (E-Q; informal platform facts, not claims)", "",
          "Source: `%s` (local full series, see manifest.csv) analysed by `scripts/wlat-classify.py`. Units: µs; percentiles nearest-rank." % FULL, ""]
    histrows = ["scope,class,bin_lo_us,bin_hi_us,count"]
    rc = 0
    pooled_all = {}
    for cond in CONDS:
        if cond not in trials:
            continue
        md += ["## %s" % cond, "",
               "| trial | valid | B writes | A fsyncs | overlapping | ovl n | ovl p50 | ovl p95 | ovl p99 | ovl max | ovl >1ms | ovl >5ms | ovl >10ms | non-ovl n | non p50 | non p95 | non p99 | non max | non >1ms | non >5ms | non >10ms | lateness p99 | lateness max |",
               "|" + "---|" * 23]
        P = {"ov": [], "nov": [], "lat": [], "b": 0, "a": 0, "valid": 0}
        topo, invalid = [], []
        for t in sorted(trials[cond]):
            tag = "%s-t%d" % (cond, t)
            base = os.path.join(FULL, tag)
            m = parse_meta(base + ".meta.txt")
            ps, pe = parse_pidin(base + ".pidin-start.txt"), parse_pidin(base + ".pidin-end.txt")
            a_rows, b_rows = read_csv(base + ".a.csv", 4), read_csv(base + ".b.csv", 4)
            reasons, flags, (wake, lastend) = validate(cond, m, ps, pe)
            ov, nov, lat, ovrec, failed = classify(a_rows, b_rows)
            if failed:
                reasons.append("%d failed B writes" % failed)
            valid = not reasons
            so, sn, sl = stats(ov), stats(nov), stats(lat)
            ovl = "N/A" if cond == "W-idle" else str(len(ov))
            md.append("| %s | %s | %d | %d | %s | %s | %s | %s | %s |" % (tag, "yes" if valid else "**INVALID**", len(b_rows), len(a_rows), ovl,
                      srow(so) if cond != "W-idle" else "N/A | - | - | - | - | - | - | -", srow(sn), us(sl["p99"]), us(sl["max"])))
            # topology record
            for name in ALL:
                th = m["threads"][name]
                if th.get("ran") != "1":
                    topo.append("| %s | %s | NOT RUN | | | | | | |" % (tag, name))
                    continue
                tid = int(th["tid"])
                topo.append("| %s | %s (tid %d) | init %s/%s | setrm rc %s, SchedSet rc %s errno %s | est %s FIFO %s | fin %s FIFO %s | pidin-start %s %s | pidin-end %s %s | end_ts %s |" % (
                    tag, name, tid, th["init1_run"], th["init1_inh"], th["setrm_rc"], th["schedset_rc"], th["schedset_errno"], th["est1_run"], th["est_prio"],
                    th["fin1_run"], th["fin_prio"], hex(ps[0].get(tid, {}).get("run", -1)), ps[1].get(tid), hex(pe[0].get(tid, {}).get("run", -1)), pe[1].get(tid), th["end_ts"]))
            c = m["ctl"]
            topo.append("| %s | controller (tid 1) | init %s/%s | set run+inh 0x4 rc %s | est %s/%s policy %s prio %s | sem_wait rc %s, spurious %s | pidin-start %s/%s %s | pidin-end %s/%s %s | wake %d %s latest worker end %s (%+d ns) |" % (
                tag, c["init1_run"], c["init1_inh"], c["set_rc"], c["est1_run"], c["est1_inh"], c["est_policy"], c["est_prio"], c["sem_wait_rc"], c["spurious_wakes"],
                hex(ps[0].get(1, {}).get("run", -1)), hex(ps[0].get(1, {}).get("inh", -1)), ps[1].get(1), hex(pe[0].get(1, {}).get("run", -1)), hex(pe[0].get(1, {}).get("inh", -1)), pe[1].get(1),
                wake, ">=" if lastend is not None and wake >= lastend else "<", lastend, wake - (lastend or 0)))
            for fl in flags:
                topo.append("| %s | controller flag | %s | | | | | | |" % (tag, fl))
            if not valid:
                invalid.append("%s: %s" % (tag, "; ".join(reasons)))
                rc = 1
            else:
                P["valid"] += 1
                P["ov"] += ov
                P["nov"] += nov
                P["lat"] += lat
                P["b"] += len(b_rows)
                P["a"] += len(a_rows)
            # committed subset
            with open(os.path.join(OUT, tag + ".fsync.csv"), "w") as f:
                f.write("seq,write_start_ns,fsync_start_ns,fsync_end_ns,fsync_us\n")
                for r in a_rows:
                    f.write("%d,%d,%d,%d,%.1f\n" % (r[0], r[1], r[2], r[3], (r[3] - r[2]) / 1000.0))
            with open(os.path.join(OUT, tag + ".overlap_gt1ms.csv"), "w") as f:
                f.write("seq,release_ns,before_ns,after_ns,write_us,fsync_start_ns,fsync_end_ns\n")
                for r in ovrec:
                    f.write("%d,%d,%d,%d,%.1f,%d,%d\n" % (r[0], r[1], r[2], r[3], r[4] / 1000.0, r[5], r[6]))
            for cls, vals in (("overlapping", ov), ("non-overlapping", nov)):
                for k, n in sorted(hist(vals).items()):
                    lo, hi = (0, 1) if k < 0 else (2 ** k, 2 ** (k + 1))
                    histrows.append("%s,%s,%s,%s,%d" % (tag, cls, lo, hi, n))
        so, sn, sl = stats(P["ov"]), stats(P["nov"]), stats(P["lat"])
        md.append("| **pooled (%d valid)** | | %d | %d | %s | %s | %s | %s | %s |" % (P["valid"], P["b"], P["a"], "N/A" if cond == "W-idle" else str(so["n"]),
                  srow(so) if cond != "W-idle" else "N/A | - | - | - | - | - | - | -", srow(sn), us(sl["p99"]), us(sl["max"])))
        for cls, vals in (("overlapping", P["ov"]), ("non-overlapping", P["nov"])):
            for k, n in sorted(hist(vals).items()):
                lo, hi = (0, 1) if k < 0 else (2 ** k, 2 ** (k + 1))
                histrows.append("%s-pooled,%s,%s,%s,%d" % (cond, cls, lo, hi, n))
        adequate = P["valid"] >= 3 and (cond == "W-idle" or so["n"] >= 300)
        if not adequate:
            rc = 1
        md += ["", "Adequacy: %d valid trials; pooled overlapping writes %s (rule: 3 valid trials%s) -> **%s**" % (
            P["valid"], "N/A" if cond == "W-idle" else so["n"], "" if cond == "W-idle" else " and >= 300 overlapping",
            "ADEQUATE" if adequate else ("UNDERPOWERED" if P["valid"] >= 3 else "INSUFFICIENT VALID TRIALS")), ""]
        md += ["Topology (requested: A and B runmask 0x4 FIFO 65/70, dirtier 0x8 FIFO 10, controller run+inh 0x4):", "",
               "| trial | thread | initial (inherited) run/inh | set calls | established | final | host pidin start | host pidin end | timing |", "|---|---|---|---|---|---|---|---|---|"] + topo + [""]
        md += ["INVALID trials: " + ("none" if not invalid else ""), ""] + ["- " + x for x in invalid] + [""]
        pooled_all[cond] = (so, sn, P)
    md += ["A6 reference (E-Q, `results/raw/a6`): the plain write() before each fsync had pooled p50 62 µs (idle) and 41 µs (background writer)."]
    with open(os.path.join(OUT, "summary.md"), "w") as f:
        f.write("\n".join(md) + "\n")
    with open(os.path.join(OUT, "hist.csv"), "w") as f:
        f.write("\n".join(histrows) + "\n")
    man = ["name,bytes,rows,sha256"]
    for fn in sorted(os.listdir(FULL)):
        p = os.path.join(FULL, fn)
        b = open(p, "rb").read()
        man.append("%s,%d,%d,%s" % (fn, len(b), b.count(b"\n"), hashlib.sha256(b).hexdigest()))
    with open(os.path.join(OUT, "manifest.csv"), "w") as f:
        f.write("\n".join(man) + "\n")
    print("\n".join(md))
    return rc


if __name__ == "__main__":
    sys.exit(main())
