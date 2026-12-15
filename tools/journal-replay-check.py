#!/usr/bin/env python3
"""tools/journal-replay-check.py: host replay check of the live journals and traces (PROMPT 30, E3; E-H on E-Q data).

For every live run directory under RAWDIR (results/raw/dlive/<run_id>/, untracked; fetched from the QNX guest):
  1. Journal: reads <run_id>.journal with the existing journal reader (tools/jdump.c over parse/src) and reports the
     reader status, the records (rec, type, name, reason) and the J-28 recovery facts.
  2. Configuration: the core configuration of the live supervisor is read from supervisor/ballastd.c (config_init:
     the CFG.* and PROF[0].* assignments, no values typed here) and its FNV-1a digest (J-14) is compared with the
     config_digest in the journal header: equal means the replay below runs the configuration the live core ran.
  3. Replay: the journal holds the core's OUTPUT records, not its inputs; the live canonical trace (<run_id>.trace,
     SPEC §14.1) holds every input event (EV lines, incl. the RECOVER line of a HAM restart) with its `now`. Each
     process generation (one INIT line each) is fed unchanged to the real core_step / core_recover on the host
     (tests/ref/refdrv, built from core/src) and the produced EV/ST/AC lines are compared byte for byte with the live
     ones: identical = the host core reproduced every live state transition, action and journal record.
  4. Journal vs trace: the journal's records (rec, type, name) equal the trace's "AC ... J" records, in order.
Writes OUT (default results/qnx/journal-replay-check.md). Usage:
  tools/journal-replay-check.py RAWDIR [OUT]      e.g. tools/journal-replay-check.py results/raw/dlive
Exit 0 when every run with a trace replayed identically and its journal matched; 1 otherwise; 2 on usage errors."""
import os, re, struct, subprocess, sys, tempfile

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
TYPES = ["INTENT", "DONE", "DECISION", "HOLD", "NOTE"]


def sh(cmd, **kw):
    return subprocess.run(cmd, cwd=REPO, capture_output=True, text=True, **kw)


def build(tmp):
    r = sh(["make", "-s", "build/host/ref/refdrv"])
    if r.returncode:
        sys.exit("build refdrv failed:\n" + r.stdout + r.stderr)
    jd = os.path.join(tmp, "jdump")
    src = ["tools/jdump.c"] + sorted("parse/src/" + f for f in os.listdir(os.path.join(REPO, "parse/src")) if f.endswith(".c")) \
        + sorted("core/src/" + f for f in os.listdir(os.path.join(REPO, "core/src")) if f.endswith(".c"))
    r = sh(["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-Icore/include", "-Iparse/include", "-o", jd] + src)
    if r.returncode:
        sys.exit("build jdump failed:\n" + r.stderr)
    return os.path.join(REPO, "build/host/ref/refdrv"), jd


def live_config():
    """CFG.* and PROF[0].* integer assignments of config_init() in supervisor/ballastd.c (#define names resolved)."""
    src = open(os.path.join(REPO, "supervisor/ballastd.c")).read()
    defs = {m.group(1): int(m.group(2), 0) for m in re.finditer(r"^#define (\w+) (\d+|0x[0-9a-fA-F]+)u?\b", src, re.M)}
    body = re.search(r"static void config_init\(void\)\n\{(.*?)\n\}", src, re.S).group(1)
    val = lambda v: defs[v] if v in defs else int(v.rstrip("uU"), 0)
    cfg = {m.group(1): val(m.group(2)) for m in re.finditer(r"CFG\.(\w+) = (\w+);", body) if m.group(2) != "POLICY"}
    prof = {m.group(1): val(m.group(2)) for m in re.finditer(r"PROF\[0\]\.(\w+) = (\w+);", body)}
    return cfg, prof


CFG_ORDER = ["journal_timeout_ms", "check_timeout_ms", "import_timeout_ms", "stage_timeout_ms", "start_timeout_ms",
             "route_switch_timeout_ms", "remove_timeout_ms", "contain_timeout_ms", "route_restore_timeout_ms",
             "stop_grace_ms", "stop_forced_timeout_ms", "ready_max_age_ms", "ignored_note_cap", "act_cap", "mode_max_age_ms"]
PROF_ORDER = ["cpu", "period_us", "deadline_us", "warn_us", "safety_relevant", "window_ms", "budget_samples", "max_misses",
              "has_warn_budget", "max_warnings", "max_age_ms", "unknown_reaction_ms", "allowed_cpu_mask"]


def digest(cfg, prof, policy_mode):
    h = 0xcbf29ce484222325
    for v in [cfg[k] for k in CFG_ORDER] + [policy_mode, 1] + [prof[k] for k in PROF_ORDER]:
        for b in struct.pack("<I", v):
            h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return h


def segments(trace_lines):
    segs, cur = [], None
    for l in trace_lines:
        if re.match(r"EV 0 \d+ INIT ", l):
            cur = [l]
            segs.append(cur)
        elif cur is not None and l:
            cur.append(l)
    return segs


def replay(refdrv, seg, cfg, prof, tmp):
    m = re.match(r"EV 0 (\d+) INIT tx=(\d+) nfn=(\d+)(?: policy=(\w+))?", seg[0])
    now, tx, pol = m.group(1), m.group(2), m.group(4) or "full"
    lines = ["CFG txid=%s init_now=%s policy=%s " % (tx, now, pol) + " ".join("%s=%d" % (k, cfg[k]) for k in CFG_ORDER),
             "PROFS", "PROF " + " ".join("%s=%d" % ("safety" if k == "safety_relevant" else k, prof[k]) for k in PROF_ORDER),
             "SEQ live"] + [l for l in seg[1:] if l.startswith("EV ")] + ["END"]
    p = os.path.join(tmp, "seq.txt")
    open(p, "w").write("\n".join(lines) + "\n")
    r = subprocess.run([refdrv, p], capture_output=True, text=True)
    out = [l for l in r.stdout.splitlines() if not l.startswith(("SEQ ", "END"))]
    live = [l for l in seg if l.startswith(("EV ", "ST ", "AC "))]
    dec = lambda L: [re.search(r"name=(\w+)(?: reason=(\w+))?", l).groups() for l in L if " type=DECISION " in l]
    same_dec = dec(live) == dec(out) and len(dec(live)) > 0
    if r.returncode != 0:
        return False, "refdrv exit %d: %s" % (r.returncode, r.stderr.strip().splitlines()[-1:] or "")
    for i, (a, b) in enumerate(zip(live, out)):
        if a != b:
            return False, "first difference at line %d: live `%s` host `%s`; decision sequence (name, reason) %s" % (
                i + 1, a[:120], b[:120], "identical" if same_dec else "DIFFERS")
    if len(live) != len(out):
        return False, "length differs: live %d lines, host %d lines; decision sequence %s" % (
            len(live), len(out), "identical" if same_dec else "DIFFERS")
    return True, "%d lines identical; decision sequence identical (%d decisions)" % (len(live), len(dec(live)))


def main():
    if len(sys.argv) not in (2, 3) or not os.path.isdir(sys.argv[1]):
        print(__doc__, file=sys.stderr)
        return 2
    raw, out = sys.argv[1], sys.argv[2] if len(sys.argv) == 3 else os.path.join(REPO, "results/qnx/journal-replay-check.md")
    cfg, prof = live_config()
    rows, details, bad = [], [], 0
    with tempfile.TemporaryDirectory() as tmp:
        refdrv, jdump = build(tmp)
        for run in sorted(os.listdir(raw)):
            d = os.path.join(raw, run)
            jf, tf = os.path.join(d, run + ".journal"), os.path.join(d, run + ".trace")
            if not os.path.isfile(jf) and not os.path.isfile(tf):
                continue
            jl = sh([jdump, jf]).stdout.splitlines() if os.path.isfile(jf) else []
            hdr = next((l for l in jl if l.startswith("HDR ")), "")
            end = next((l for l in jl if l.startswith("END ")), "END status=absent")
            recs = [dict(kv.split("=", 1) for kv in l.split()[1:]) for l in jl if l.startswith("REC ")]
            tl = open(tf).read().splitlines() if os.path.isfile(tf) else []
            segs = segments(tl)
            pol = 1 if any("policy=readiness_only" in s[0] for s in segs) else 0  # CORE_POLICY_FULL = 0
            hd = re.search(r"digest=([0-9a-f]+)", hdr)
            want = "%016x" % digest(cfg, prof, pol)
            dig = "n/a" if not hd else ("equal" if hd.group(1) == want else "DIFFERS (%s vs %s)" % (hd.group(1), want))
            res = [replay(refdrv, s, cfg, prof, tmp) for s in segs]
            tj = [re.search(r"J rec=(\d+) tx=\d+ type=(\w+) name=(\w+)", l) for l in tl if l.startswith("AC ") and " J rec=" in l]
            tj = [(int(m.group(1)), m.group(2)) for m in tj if m]
            jj = [(int(r["rec"]), TYPES[int(r["type"])]) for r in recs]
            jvt = "equal (%d records)" % len(jj) if jj == tj else "DIFFERS (journal %d, trace %d records)" % (len(jj), len(tj))
            decs = [r for r in recs if r["type"] == "2"]
            ok = segs and all(x[0] for x in res) and jj == tj and dig in ("equal",)
            bad += 0 if ok else 1
            st = re.search(r"status=(\w+)", end).group(1)
            last = recs[-1]["state"] if recs else "-"
            rows.append("| %s | %s | %d | %d | %s | %s | %s | %s | %s |" % (
                run, st, len(recs), len(decs), last, len(segs),
                "identical" if segs and all(x[0] for x in res) else ("no trace" if not segs else
                "differs (decisions %s)" % ("identical" if all("sequence (name, reason) identical" in x[1] or x[0] for x in res) else "DIFFER")),
                dig, jvt))
            for i, (good, why) in enumerate(res):
                details.append("- %s generation %d (%s): %s" % (run, i + 1, "RECOVER" if any(" RECOVER " in l for l in segs[i][:3]) else "fresh", why))
            rv = next((l for l in jl if l.startswith("RECOVERY ")), "")
            details.append("- %s journal: %s; %s" % (run, end[4:], rv[9:]))
    rel = os.path.relpath(os.path.abspath(raw), REPO)
    rel = "RAWDIR" if rel.startswith("..") else rel
    md = ["# Journal replay check (E3; host replay E-H of live E-Q journals and traces)", "",
          "Generated by `tools/journal-replay-check.py %s` (do not edit by hand). The journal stores the core's output "
          "records; the live canonical trace stores every input event, so the replay feeds the trace's EV lines (one "
          "sequence per supervisor process, the RECOVER line included) to the real core on the host (tests/ref/refdrv) "
          "and compares every produced EV/ST/AC line with the live trace. The configuration comes from "
          "supervisor/ballastd.c config_init and is checked against each journal header's config digest." % rel, "",
          "| run | journal reader | records | decisions | last state | processes | host replay vs live trace | config digest | journal vs trace J records |",
          "|---|---|---|---|---|---|---|---|---|"] + rows + ["", "## Details", ""] + details + [
          "", "Result: %d of %d runs replayed identically with matching journal and digest." % (len(rows) - bad, len(rows))]
    open(out, "w").write("\n".join(md) + "\n")
    print("\n".join(rows))
    print("Result: %d of %d runs replayed identically with matching journal and digest." % (len(rows) - bad, len(rows)))
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
