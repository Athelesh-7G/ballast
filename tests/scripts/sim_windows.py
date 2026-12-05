#!/usr/bin/env python3
"""tests/scripts/sim_windows.py: reaction-window analysis on the simulated clock (PROMPT 19-B step R5; docs/SIM_SPEC.md
S-34, S-38). Evidence class E-H; every time below is on the simulated clock, not a QNX measurement.

  tests/scripts/sim_windows.py [--sim build/host/sim/sim] [--seeds A..B] [--ticks US,US,...]

Decision it informs: whether the core plus a tick-driven driver can meet the plan §9.2 windows (UNKNOWN observed in
[t0 + max_age, +5 ms]; outcome in [t0 + reaction, +5 ms]) for F-05a, F-05b, F-06 (both profiles, VALIDATE and WATCH)
and F-21 (candidate_alive, candidate_priority, a protected heartbeat), and the largest TICK period that does.
For every TICK period and seed it runs each window scenario (`--tick-us`), reads the simulator's `M` line (S-34) and
reports, per scenario, PASS/OUTSIDE counts and the worst lateness after each window's lower bound. The plan windows
are fixed at +5 ms (SIM_WINDOW_US); they are never widened here."""
import argparse, os, re, subprocess, sys, tempfile

SCEN = ["F-05a", "F-05a-watch", "F-05b", "F-05b-watch", "F-06", "F-06-mirror", "F-21-alive", "F-21-priority",
        "F-21-lka"]
M = re.compile(r"^M (\S+) t0=(\d+) unknown_at=(\d+) window=(\d+)\.\.(\d+) decision_at=(\d+) window=(\d+)\.\.(\d+) "
               r"result=(PASS|OUTSIDE) simulated clock, not a QNX measurement$", re.M)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sim", default="build/host/sim/sim")
    ap.add_argument("--seeds", default="1..50")
    ap.add_argument("--ticks", default="1000,2000,4000,5000,5001,5500,6000,8000,10000")
    a = ap.parse_args()
    lo, hi = (int(x) for x in a.seeds.split(".."))
    ticks = [int(x) for x in a.ticks.split(",")]
    fd, tmp = tempfile.mkstemp(prefix="sim-windows-", suffix=".txt")
    os.close(fd)
    print("# sim_windows: plan §9.2 reaction windows vs TICK period; seeds %d..%d; E-H, simulated clock, not a QNX "
          "measurement" % (lo, hi))
    print("# columns: tick_us scenario runs pass outside missing worst_unknown_late_us worst_decision_late_us "
          "(lateness = observed - window lower bound; the window allows 0..5000)")
    meets, lka_v = {}, {}
    try:
        for t in ticks:
            all_ok = True
            for sc in SCEN:
                n = ok = out = miss = 0
                wu = wd = None
                for seed in range(lo, hi + 1):
                    p = subprocess.run([a.sim, "--scenario", sc, "--seed", str(seed), "--policy", "full", "--out", tmp,
                                        "--tick-us", str(t)], capture_output=True, text=True)
                    n += 1
                    m = M.search(open(tmp).read()) if os.path.exists(tmp) else None
                    if not m:
                        miss += 1
                        continue
                    ul, dl = int(m.group(3)) - int(m.group(4)), int(m.group(6)) - int(m.group(7))
                    if sc == "F-21-lka":  # decision relative to the VALIDATE entry (first instant a decision exists)
                        tr = open(tmp).read()
                        st = re.search(r"^ST (\d+) START VALIDATE$", tr, re.M)
                        ev = st and re.search(r"^EV %s (\d+) " % st.group(1), tr, re.M)
                        if ev:
                            dv = int(m.group(6)) - int(ev.group(1))
                            lka_v[t] = dv if lka_v.get(t) is None else max(lka_v[t], dv)
                    wu = ul if wu is None else max(wu, ul)
                    wd = dl if wd is None else max(wd, dl)
                    if m.group(9) == "PASS":
                        ok += 1
                    else:
                        out += 1
                if sc != "F-21-lka" and (out or miss):
                    all_ok = False
                print("tick_us=%d %-13s runs=%d pass=%d outside=%d missing=%d worst_unknown_late_us=%s "
                      "worst_decision_late_us=%s" % (t, sc, n, ok, out, miss, wu, wd))
            meets[t] = all_ok
    finally:
        if os.path.exists(tmp):
            os.remove(tmp)
    good = [t for t in ticks if meets[t]]
    print("# every window met (all scenarios except F-21-lka, see below) for tick_us in: %s" % good)
    print("# largest tested tick_us meeting every window: %s" % (max(good) if good else "none"))
    print("# F-21-lka (protected heartbeat that never publishes; t0 = t_sub = core_init): reported separately, "
          "see SPEC_QUESTIONS Q-43")
    for t in ticks:
        print("F-21-lka tick_us=%d worst (decision_at - VALIDATE entry) us=%s" % (t, lka_v.get(t)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
