#!/usr/bin/env python3
"""tests/scripts/sim_sweep.py: healthy-rollout sweep (PROMPT 19-B step R3; SPEC Q-42; docs/SIM_SPEC.md S-37).

  tests/scripts/sim_sweep.py [--sim build/host/sim/sim] [--seeds A..B] [--trace FILE]

For every healthy scenario below x every seed x both policies, runs the simulator in sweep mode (`--sweep`: start
duration uniform over [0, start timeout), candidate signals also published in START, delivery delayed up to
SIM_SWEEP_DELAY_US) and requires:
  - the run ends normally (exit 0: result SIM_OK, no invariant FAIL) in the expected terminal state (COMMITTED);
  - no `DECISION rollback` at all (a healthy candidate is never rolled back);
  - every candidate-scoped sample taken before VALIDATE entry and delivered after it is answered by
    `NOTE stale_sample` with the signal's ref (SPEC T-81), or, once the transaction's ignored-event NOTE cap is
    reached (SPEC §12.4), counted in the terminal record's `suppressed`.
Stops at the first failed run (prints it, exit 1). Otherwise prints per-(scenario, policy) lines and a total with
the exercise counts (samples taken in START per signal, pre-epoch samples delivered after entry per signal, start
duration range), all computed from the traces. Evidence class E-H, simulated clock, not a QNX measurement."""
import argparse, os, re, subprocess, sys, tempfile

# scenario -> policies in which the candidate is healthy (expected COMMITTED), with the reason
HEALTHY = [
    ("1", ("full", "readiness_only"), "clean rollout, E-BOTH, model good"),
    ("8", ("full", "readiness_only"), "clean rollout, E-MIRROR, model good (no crash point)"),
    ("12-cpu3", ("full", "readiness_only"), "rc2 on CPU 3: within mirror_ctl's budget"),
    ("10", ("readiness_only",), "rc2 on CPU 1 under readiness_only: readiness evidence healthy (plan scenario 10)"),
    ("12-cpu1", ("readiness_only",), "rc2 on CPU 1 under readiness_only: readiness evidence healthy"),
]
SIGS = {"candidate_ready": 0, "candidate_alive": 1, "candidate_priority": 2}
# SPEC §12.4: only the first ignored_note_cap ignored-event NOTEs of a transaction are emitted (the simulator uses the
# SPEC §14.2 example configuration, ignored_note_cap = 16); later ignored events only count in `suppressed`.
NOTE_CAP = 16
IGNORED_NOTES = ("out_of_order_time", "now_out_of_range", "stale_sample", "future_timestamp", "invalid_sample",
                 "not_subscribed", "mode_stale", "unknown_completion", "invalid_completion", "late_completion",
                 "obsolete_completion", "duplicate_completion", "conflicting_completion", "duplicate_durable",
                 "unknown_record", "conflicting_journal", "busy", "unexpected_event", "duplicate_event")
IGN_RE = re.compile(r"^AC \d+ \d+ J rec=\d+ tx=\d+ type=NOTE name=(%s) " % "|".join(IGNORED_NOTES))
EV = re.compile(r"^EV (\d+) (\d+) (.*)$")


def analyse(path):
    """Return dict with times and per-signal counts, or raise ValueError with the reason."""
    step_t, start_entry, val_step, val_t = {}, None, None, None
    eff_start_step, cmp_start_t = None, None
    lines = open(path).read().splitlines()
    for ln in lines:
        m = EV.match(ln)
        if m:
            step_t[int(m.group(1))] = int(m.group(2))
            if " CMP " in ln and "kind=start " in ln:
                cmp_start_t = int(m.group(2))
        elif ln.startswith("ST ") and ln.endswith(" STAGE START"):
            start_entry = step_t[int(ln.split()[1])]
        elif ln.startswith("ST ") and ln.endswith(" START VALIDATE"):
            val_step = int(ln.split()[1]); val_t = step_t[val_step]
        elif ln.startswith("AC ") and " EFF kind=start " in ln:
            eff_start_step = int(ln.split()[1])
    if start_entry is None or val_step is None or eff_start_step is None or cmp_start_t is None:
        raise ValueError("no START -> VALIDATE path in the trace")
    in_start = {k: 0 for k in SIGS}
    late = {k: 0 for k in SIGS}
    pending = []  # (signal, step) of pre-epoch samples delivered after entry without their NOTE
    suppressed_ok = 0  # such samples whose NOTE the §12.4 cap suppressed
    ign = 0  # ignored-event NOTEs emitted so far
    for i, ln in enumerate(lines):
        if IGN_RE.match(ln):
            ign += 1
        m = EV.match(ln)
        if not m or " SMP sig=candidate_" not in ln:
            continue
        sig = re.search(r"sig=(\w+)", ln).group(1)
        if sig not in SIGS:
            continue
        step, ts = int(m.group(1)), int(re.search(r" ts=(\d+)", ln).group(1))
        if start_entry <= ts < val_t:
            in_start[sig] += 1
            if step > val_step:
                late[sig] += 1
                # the NOTE of this step must follow before the next EV line
                j, ok = i + 1, False
                while j < len(lines) and not lines[j].startswith("EV "):
                    if lines[j].startswith("AC %d " % step) and (
                            "name=stale_sample ref=%d" % SIGS[sig] in lines[j]):
                        ok = True
                    j += 1
                if not ok:
                    if ign >= NOTE_CAP:
                        suppressed_ok += 1
                    else:
                        pending.append((sig, step))
    term = re.search(r"type=DECISION name=commit .* suppressed=(\d+)", "\n".join(lines))
    if suppressed_ok and (not term or int(term.group(1)) < suppressed_ok):
        pending.append(("suppressed count below the NOTEs missing past the cap", suppressed_ok))
    return {"start_us": cmp_start_t - step_t[eff_start_step], "in_start": in_start, "late": late,
            "unanswered": pending, "suppressed": suppressed_ok}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sim", default="build/host/sim/sim")
    ap.add_argument("--seeds", default="1..200")
    ap.add_argument("--trace", default=None, help="trace file to reuse (default: a temporary file)")
    a = ap.parse_args()
    lo, hi = (int(x) for x in a.seeds.split(".."))
    fd, tmp = (None, a.trace) if a.trace else tempfile.mkstemp(prefix="sim-sweep-", suffix=".txt")
    if fd is not None:
        os.close(fd)
    tot_runs, tot_in, tot_late, smin, smax, tot_sup = 0, {k: 0 for k in SIGS}, {k: 0 for k in SIGS}, None, None, 0
    print("# sim_sweep: healthy-rollout sweep, sweep mode (S-37), seeds %d..%d; E-H, simulated clock, not a QNX measurement" % (lo, hi))
    try:
        for scen, pols, why in HEALTHY:
            for pol in pols:
                runs, rb = 0, 0
                for seed in range(lo, hi + 1):
                    cmd = [a.sim, "--scenario", scen, "--seed", str(seed), "--policy", pol, "--out", tmp, "--sweep"]
                    p = subprocess.run(cmd, capture_output=True, text=True)
                    summary = p.stdout.strip()
                    end = re.search(r" end=(\w+)", summary)
                    fail = None
                    if p.returncode != 0:
                        fail = "exit %d: %s %s" % (p.returncode, summary, p.stderr.strip())
                    elif not end or end.group(1) != "COMMITTED":
                        fail = "end=%s, expected COMMITTED" % (end.group(1) if end else "?")
                    else:
                        body = open(tmp).read()
                        if "type=DECISION name=rollback" in body:
                            fail = "DECISION rollback in a healthy run"
                        else:
                            try:
                                r = analyse(tmp)
                            except ValueError as e:
                                fail = str(e)
                            else:
                                if r["unanswered"]:
                                    fail = "pre-epoch sample delivered after entry without NOTE stale_sample: %s" % r["unanswered"][:3]
                    if fail:
                        print("FAIL scenario=%s policy=%s seed=%d: %s" % (scen, pol, seed, fail))
                        print("     reproduce: %s" % " ".join(cmd))
                        print("# sim_sweep: FAIL")
                        return 1
                    runs += 1
                    for k in SIGS:
                        tot_in[k] += r["in_start"][k]
                        tot_late[k] += r["late"][k]
                    tot_sup += r["suppressed"]
                    smin = r["start_us"] if smin is None else min(smin, r["start_us"])
                    smax = r["start_us"] if smax is None else max(smax, r["start_us"])
                tot_runs += runs
                print("scenario=%s policy=%s seeds=%d..%d runs=%d committed=%d unexpected_rollbacks=0  (%s)" % (scen, pol, lo, hi, runs, runs, why))
    finally:
        if fd is not None and os.path.exists(tmp):
            os.remove(tmp)
    print("exercised: samples taken in START: " + " ".join("%s=%d" % (k, tot_in[k]) for k in SIGS))
    print("exercised: taken before VALIDATE entry, delivered after it (each answered by NOTE stale_sample, or counted"
          " in `suppressed` past the SPEC §12.4 NOTE cap): " + " ".join("%s=%d" % (k, tot_late[k]) for k in SIGS) +
          " (of which NOTE suppressed by the cap: %d)" % tot_sup)
    print("exercised: start duration (EFF start -> CMP start) min=%d us max=%d us" % (smin, smax))
    print("# sim_sweep: PASS runs=%d unexpected_rollbacks_of_healthy_candidates=0" % tot_runs)
    return 0


if __name__ == "__main__":
    sys.exit(main())
