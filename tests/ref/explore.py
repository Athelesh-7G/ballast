#!/usr/bin/env python3
"""tests/ref/explore.py: the bounded explorer of step C (PROMPT 23 C5; docs/REFMODEL.md).

  explore.py OUT [--depth D]       write every explored sequence as one ref-events file OUT (PUSH/POP tree)

Exhaustive, depth-bounded enumeration over a small abstract alphabet, from fixed prefixes, under every root variant.
Deterministic (no PRNG): roots, prefixes and the alphabet are enumerated in a fixed order. The reference model, run
in-process, maps each abstract symbol to a concrete event for the branch's state, skips symbols that do not apply to
it (listed below) and excludes a branch whose next event would exercise a PENDING reading (docs/REFMODEL_SCOPE.md);
those are counted, not emitted. The C driver and the model then replay OUT (tests/ref/compare.py); the driver runs the
BI-1 ... BI-13 evaluator on every reached state.

Alphabet (one event each; timestamps from the grid +5 ms, +200 ms, +1100 ms, samples at ts = now or stale):
  tick5 tick200 tick1100                 TICK after advancing now (a long tick is the timeout symbol)
  alive_ok alive_bad                      candidate_alive RUNNING / NOT_RUNNING, fresh (ts = now)
  alive_ok_stale alive_bad_stale          the same, stale (age = max age; Q-1)
  ready_t ready_f                         candidate_ready READY / NOT_READY
  prio_ok prio_bad                        candidate_priority OBSERVED below / above the cap
  route_ok                                route_confirmed OBSERVED at the expected backend
  hb_ok hb_miss                           every protected function: a complete window / an empty window (a = 0)
  mode_fresh mode_bad mode_old            MODE allowed / not allowed (newer seq, ts = now); allowed but aged
                                          mode_max_age (D8 stale mode)
  check_ok check_bad                      CHECK all ok with the current mode / digest failed (CHECK-awaiting only)
  jd                                      JD of the last emitted record (only if one is not durable)
  cmp_ok cmp_err cmp_mis                  completion of the oldest outstanding action: success / out=2 error /
                                          out=1 with the opposite observation (mismatch, where the kind has one)
  late                                    a second completion of the newest resolved action (duplicate, late,
                                          obsolete), only if one exists
  cunav                                   containment unavailable
Boundary symbols (PROMPT 23-B D4; exact SPEC boundaries, 1 us resolution):
  tick1                                   TICK after advancing now by 1 us (an admitted sample reaches its limit
                                          exactly at evaluation: §9.1 fresh iff age < max_age, Q-1)
  alive_lim_in alive_lim_out              candidate_alive RUNNING aged max_age - 1 us / max_age + 1 us at arrival
                                          (age exactly max_age is alive_ok_stale)
  hb_lim_at hb_lim_in hb_lim_out          every protected function: a complete window aged exactly max_age_ms /
                                          1 us inside / 1 us outside at arrival
  alive_pre_tsub alive_at_tsub            candidate_alive RUNNING with ts = t_sub - 1 / ts = t_sub (T-81, Q-42)
  f21_end f21_after                       TICK at the F-21 window end of the first co-located function
                                          (el = unknown_reaction_ms exactly, T-22 / T-42) / 1 us after; VALIDATE,
                                          PROMOTE, WATCH only, and only if that time is not before now
Placement (manifest cpu_affinity, the only core placement rule, Q-36) and mode absence are root variants.

World (BI-11): before every event in ROLLBACK the explorer sets the observed world from the branch's completions:
an item confirmed by an out=1 completion is as observed; an UNCONFIRMED item (timeout, out=2) is given the hidden
truth "no silent effect" (the leftover stays). For a truthful world BI-11's verdict does not depend on that choice
(UNCONFIRMED items are PASS_WITH_UNKNOWN whatever the world; soundness and completeness read confirmed and not_needed
items only), so one hidden-truth value suffices. BI-11 class counts at each entry into ROLLED_BACK / ATTENTION:
A PASS_WITH_UNKNOWN, B soundness FAIL, C completeness FAIL, D in-time confirmation unused (0 by construction: a
completion arriving before its deadline is always processed, §12.3 row 9)."""
import os, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import refmodel as R  # noqa: E402
import drive as D  # noqa: E402
import spec_examples as SX  # noqa: E402

DEPTH = 3
T0 = 10000000                                                          # START at 10 s: stale and aged timestamps stay >= 0
DT_US = 20000                                                          # prefix rounds: below LKA max_age_ms 30
GRID = {"tick5": 5000, "tick200": 200000, "tick1100": 1100000, "tick1": 1}
ALPHABET = ("tick5", "tick200", "tick1100", "alive_ok", "alive_bad", "alive_ok_stale", "alive_bad_stale", "ready_t",
            "ready_f", "prio_ok", "prio_bad", "route_ok", "hb_ok", "hb_miss", "mode_fresh", "mode_bad", "mode_old",
            "check_ok", "check_bad", "jd", "cmp_ok", "cmp_err", "cmp_mis", "late", "cunav",
            "tick1", "alive_lim_in", "alive_lim_out", "hb_lim_at", "hb_lim_in", "hb_lim_out", "alive_pre_tsub",
            "alive_at_tsub", "f21_end", "f21_after")
LIM = {"alive_lim_in": -1, "alive_lim_out": 1, "hb_lim_at": 0, "hb_lim_in": -1, "hb_lim_out": 1}  # age - max_age, us
START = ("EV 0 {now} START update=1 from=140 to=150 running=140 modes={modes} cpu={cpu} cap=60 recheck={rc} "
         "window_ms=1000 pre_s=1 hold_s=1 rbw_s=1 ev_s=4 wev_s=4 probe_ms=2000 ready_s=2")
PROFS = (SX.MIRROR, SX.LKA)


def ev(typ, now, **kw):
    return D.ev(typ, now, **kw)


# ---------------------------------------------------------------------------------------------- symbols -> events
def bad_mode(m):
    for mode in (R.DRIVE, R.PARKED):
        if m.m is not None and not (m.m["modes"] >> mode) & 1:
            return mode
    return None


def concrete(m, sym, now):
    """the concrete event line of symbol sym in model state m at time now, and the new now; None = not applicable."""
    if sym in GRID:
        now += GRID[sym]
        return ev("TICK", now), now
    term = m.state in R.TERMINAL
    if sym in ("alive_lim_in", "alive_lim_out", "alive_pre_tsub", "alive_at_tsub"):
        s = m.sigs[R.ALIVE]
        if not s.subscribed or term:
            return None
        if sym in LIM:
            ts = now - m.max_age_us(R.ALIVE) - LIM[sym]
        else:
            ts = s.t_sub - (1 if sym == "alive_pre_tsub" else 0)
        return (ev("SMP", now, sig=R.ALIVE, ts=ts, a=1), now) if ts >= 0 else None
    if sym in ("hb_lim_at", "hb_lim_in", "hb_lim_out"):
        if term or not m.sigs[4].subscribed:
            return None
        lines = []
        for f in range(m.nfn):
            ts = now - m.profs[f]["max_age_ms"] * 1000 - LIM[sym]
            lines.append(ev("SMP", now, sig=R.FN, fn=f, ts=ts, a=m.profs[f]["budget_samples"]))
        return lines, now
    if sym in ("f21_end", "f21_after"):
        if m.state not in ("VALIDATE", "PROMOTE", "WATCH"):
            return None
        f = next((f for f in range(m.nfn) if m.colocated(f) and m.sigs[4 + f].subscribed), None)
        if f is None:
            return None
        t = now - m.el(4 + f, now) + m.profs[f]["unknown_reaction_ms"] * 1000 + (1 if sym == "f21_after" else 0)
        return (ev("TICK", t), t) if t >= now else None
    if sym.startswith(("alive", "ready", "prio", "route")):
        sig = {"alive": R.ALIVE, "ready": R.READY, "prio": R.PRIO, "route": R.ROUTE}[sym.split("_")[0]]
        if not m.sigs[sig].subscribed or term:
            return None
        ts = now
        if sym.endswith("_stale"):
            ts = max(0, now - R.OTHER_MAX_AGE_MS * 1000)
        if sig == R.ALIVE:
            return ev("SMP", now, sig=sig, ts=ts, a=1 if "_ok" in sym else 2), now
        if sig == R.READY:
            return ev("SMP", now, sig=sig, ts=ts, a=1 if sym == "ready_t" else 2), now
        if sig == R.PRIO:
            cap = m.m["cap"]
            return ev("SMP", now, sig=sig, ts=ts, a=1, b=cap if sym == "prio_ok" else cap + 1), now
        exp = m.expected_backend()
        if exp is None:
            return None
        return ev("SMP", now, sig=sig, ts=ts, a=1, b=exp), now
    if sym in ("hb_ok", "hb_miss"):
        if term or not m.sigs[4].subscribed:
            return None
        lines = []
        for f in range(m.nfn):                                         # one event per function: the first only here,
            p = m.profs[f]                                             # the rest follow in expand() as a group
            lines.append(ev("SMP", now, sig=R.FN, fn=f, ts=now, a=p["budget_samples"] if sym == "hb_ok" else 0))
        return lines, now
    if sym.startswith("mode_"):
        if term or m.state == "IDLE":
            return None
        if sym == "mode_bad":
            mode = bad_mode(m)
            if mode is None:
                return None
            return ev("MODE", now, mode=mode, seq=m.mode_seq + 1, ts=now), now
        ts = now if sym == "mode_fresh" else max(0, now - m.cfg["mode_max_age_ms"] * 1000)
        return ev("MODE", now, mode=D.allowed_mode(m), seq=m.mode_seq + 1, ts=ts), now
    if sym.startswith("check_"):
        if not (m.state == "CHECK" and m.check_sub == "await") or not m.mode_known:
            return None
        return ev("CHECK", now, target=1, version=1, digest=1 if sym == "check_ok" else 0, mode=m.mode,
                  seq=m.mode_seq, ts=m.mode_ts), now
    if sym == "jd":
        if m.journal_broken or m.durable_upto >= m.next_rec - 1:
            return None
        return ev("JD", now, rec=m.next_rec - 1), now
    if sym.startswith("cmp_"):
        outst = sorted((a for a in m.actions.values() if a.status == "outstanding"), key=lambda a: a.aid)
        if not outst:
            return None
        a = outst[0]
        kw = D.ok_completion(m, a)
        if sym == "cmp_err":
            kw = {"tx": m.txid, "aid": a.aid, "kind": a.kind, "out": 2}
        elif sym == "cmp_mis":
            if a.kind == "route_switch":
                kw["backend"] = R.BE_PREV
            elif a.kind == "route_restore":
                kw["backend"] = R.BE_CAND
            elif a.kind in ("start", "stop_graceful", "stop_forced"):
                kw["running"] = 0 if a.kind == "start" else 1
            elif a.kind == "contain":
                kw["out"] = 4
            else:
                return None
        return ev("CMP", now, **kw), now
    if sym == "late":
        done = sorted((a for a in m.actions.values() if a.status != "outstanding"), key=lambda a: a.aid)
        if not done:
            return None
        a = done[-1]
        if a.vals is not None:
            o, b, r, mo, sq = a.vals
            return ev("CMP", now, tx=m.txid, aid=a.aid, kind=a.kind, out=o, backend=b, running=r, mode=mo, seq=sq), now
        return ev("CMP", now, **D.ok_completion(m, a)), now
    if sym == "cunav":
        return ev("CUNAV", now), now
    raise ValueError(sym)


# ---------------------------------------------------------------------------------------------- the world (BI-11)
def world(m):
    """the observed world after the branch's completions, hidden truth "no silent effect" (module docstring)."""
    if m.rb is None:
        return None
    route, _ra, rcause = m.rb["route"]
    stop, _sa, scause = m.rb["stop"]
    if route in ("restored", "not_needed"):
        prev, cand = 1, 0
    else:                                                              # mismatch observed, or UNCONFIRMED: leftover
        prev, cand = 0, 1
    if stop in ("graceful_done", "done", "not_needed"):
        running = 0
    else:
        running = 1
    closed = 1 if m.rb["contain"][0] == "done" else 0
    return {"prev": prev, "cand": cand, "closed": closed, "running": running}


def wline(w):
    return f"WORLD prev={w['prev']} cand={w['cand']} closed={w['closed']} running={w['running']}"


# ---------------------------------------------------------------------------------------------- the enumeration
class Ex:
    def __init__(self, out, depth):
        self.out = out; self.depth = depth
        self.nodes = 0; self.leaves = 0; self.excluded = 0; self.skipped = 0
        self.ex_tags = {}
        self.b11 = {"A": 0, "B": 0, "C": 0, "D": 0, "RB": 0, "PASS": 0}

    def step(self, m, line):
        """step a clone; None if it exercises a new PENDING reading (excluded)."""
        e = R.parse_ev(line)
        c = m.clone()
        c.step(e)
        if c.pending != m.pending:
            for t in c.pending:
                if t not in m.pending:
                    self.ex_tags[t] = self.ex_tags.get(t, 0) + 1
            return None, None
        new_world = None
        if c.state in ("ROLLBACK", "ROLLED_BACK", "ATTENTION") and world(c) != m.world:
            new_world = world(c)                                       # the world after this event, set before it
            c = m.clone(); c.world = new_world; c.step(e)              # (the world changes only the B11 output)
        was = m.state
        if was not in ("ROLLED_BACK", "ATTENTION") and c.state in ("ROLLED_BACK", "ATTENTION"):
            v, _r, cls = c.bi11(c.world)
            self.b11["PASS" if v == "PASS" else cls or "?"] = self.b11.get("PASS" if v == "PASS" else cls or "?", 0) + 1
        return c, new_world

    def expand(self, m, now, d):
        if d == self.depth:
            self.leaves += 1
            return
        any_child = False
        for sym in ALPHABET:
            r = concrete(m, sym, now)
            if r is None:
                self.skipped += 1
                continue
            lines, nnow = r
            lines = lines if isinstance(lines, list) else [lines]
            c = m; worlds = []; ok = True
            for ln in lines:
                c, w = self.step(c, ln)
                if c is None:
                    ok = False; break
                worlds.append(w)
            if not ok:
                self.excluded += 1
                continue
            any_child = True
            self.out.append("PUSH")
            for ln, w in zip(lines, worlds):
                if w is not None:
                    self.out.append(wline(w))
                self.out.append(ln)
            self.nodes += 1
            self.expand(c, nnow, d + 1)
            self.out.append("POP")
        if not any_child:
            self.leaves += 1


# ---------------------------------------------------------------------------------------------- prefixes
def at(state, phase=None, extra=None):
    def stop(m):
        return m.state == state and (phase is None or m.phase == phase) and (extra is None or extra(m))
    return stop


def durable(m):
    return m.durable_upto == m.next_rec - 1


def run_to(m, lines, now, stop, limit=4000):
    now = D.drive(m, lines, now, limit=limit, stop=lambda x: stop(x) or x.state in R.TERMINAL, dt=DT_US)
    return now, stop(m)


def send(m, lines, line):
    m.step(R.parse_ev(line)); lines.append(line)


def prefixes(restricted):
    """[(name, builder)]: builder(m, lines, now) -> (now, reached)."""
    P = []
    P.append(("check-await", lambda m, L, n: run_to(m, L, n, at("CHECK", extra=lambda x: x.check_sub == "await"
                                                                 and durable(x)))))
    if restricted:
        def check_hold(m, L, n):
            n, ok = run_to(m, L, n, at("CHECK", extra=lambda x: x.check_sub == "await" and durable(x)))
            send(m, L, ev("MODE", n, mode=bad_mode(m), seq=m.mode_seq + 1, ts=n))
            send(m, L, ev("CHECK", n, target=1, version=1, digest=1, mode=m.mode, seq=m.mode_seq, ts=m.mode_ts))
            send(m, L, ev("JD", n, rec=m.next_rec - 1))
            return n, m.state == "CHECK" and m.check_sub == "hold"
        P.append(("check-hold", check_hold))
    P.append(("import-wait", lambda m, L, n: run_to(m, L, n, at("IMPORT", "EFFECT_WAIT"))))
    if restricted:
        def start_prehold(m, L, n):
            n, ok = run_to(m, L, n, at("STAGE", "DONE_WAIT"))
            send(m, L, ev("MODE", n, mode=bad_mode(m), seq=m.mode_seq + 1, ts=n))
            return run_to(m, L, n, at("START", "PRE_HOLD"), limit=6)
        P.append(("start-prehold", start_prehold))
    P.append(("start-wait", lambda m, L, n: run_to(m, L, n, at("START", "EFFECT_WAIT"))))
    P.append(("validate-entry", lambda m, L, n: run_to(m, L, n, at("VALIDATE"))))
    P.append(("validate-near", lambda m, L, n: run_to(m, L, n, at("VALIDATE", extra=lambda x: x.hold_since
                                                                   is not None))))
    P.append(("promote-wait", lambda m, L, n: run_to(m, L, n, at("PROMOTE", "EFFECT_WAIT"))))
    P.append(("watch", lambda m, L, n: run_to(m, L, n, at("WATCH"))))

    def rb(cunav):
        def b(m, L, n):
            n, ok = run_to(m, L, n, at("WATCH"))
            if cunav:
                send(m, L, ev("CUNAV", n))
            n += 5000
            send(m, L, ev("SMP", n, sig=R.ALIVE, ts=n, a=2))
            send(m, L, ev("TICK", n))
            send(m, L, ev("JD", n, rec=m.next_rec - 1))
            return n, m.state == "ROLLBACK" and any(a.status == "outstanding" for a in m.actions.values())
        return b
    P.append(("rollback-watch", rb(False)))
    P.append(("rollback-cunav", rb(True)))
    def committed(m, L, n):
        n, ok = run_to(m, L, n, at("COMMITTED"))
        rm = lambda x: x.remove_aid in x.actions and x.actions[x.remove_aid].status == "outstanding"
        n = D.drive(m, L, n, limit=6, stop=rm, dt=DT_US)
        return n, m.state == "COMMITTED" and rm(m)
    P.append(("committed", committed))
    return P


def roots():
    """(name, policy, modes, recheck, cpu): both policies x unrestricted/restricted, plus a placement violation."""
    R_ = []
    for pol in ("full", "readiness_only"):
        R_.append((f"{pol}-u", pol, 6, 0, 3))
        R_.append((f"{pol}-r", pol, 2, 3, 3))
    R_.append(("full-placement", "full", 6, 0, 0))
    return R_


def build(depth):
    out = ["# ref-events 1: bounded explorer (tests/ref/explore.py), depth %d" % depth]
    ex = Ex(out, depth)
    stats = []
    cfg_lines = lambda pol: [SX.CFG.format(p=pol), "PROFS"] + list(PROFS)
    for rname, pol, modes, rc, cpu in roots():
        cfg = R.parse_kv(SX.CFG.format(p=pol).split()[1:], R.CFG_KEYS, "CFG")
        profs = [R.parse_kv(p.split()[1:], R.PROF_KEYS, "PROF") for p in PROFS]
        start = START.format(now=T0, modes=modes, cpu=cpu, rc=rc)
        plist = prefixes(modes != 6) if cpu != 0 else [("start", lambda m, L, n: (n, True))]
        for pname, builder in plist:
            m = R.Model(cfg, profs); L = [start]
            m.step(R.parse_ev(start))
            now, ok = builder(m, L, T0)
            if not ok or m.pending:
                stats.append(f"{rname}/{pname}: prefix NOT REACHED (state {m.state} {m.phase}) - not explored")
                continue
            n0, l0 = ex.nodes, ex.leaves
            out.extend(cfg_lines(pol) + [f"SEQ x-{rname}-{pname}"] + L)
            ex.expand(m, now, 0)
            out.append("END")
            stats.append(f"{rname}/{pname}: prefix {len(L)} events, state {m.state}/{m.phase}, "
                         f"explored events {ex.nodes - n0}, sequences {ex.leaves - l0}")
    return out, ex, stats


def main(argv):
    if not argv or argv[0].startswith("-"):
        print(__doc__); return 2
    depth = DEPTH
    if len(argv) == 3 and argv[1] == "--depth":
        depth = int(argv[2])
    t0 = time.monotonic()
    out, ex, stats = build(depth)
    open(argv[0], "w").write("\n".join(out) + "\n")
    for s in stats:
        print("explore: " + s)
    print(f"explore: alphabet {len(ALPHABET)} symbols, depth {depth}, grid +1 us/+5/+200/+1100 ms; "
          f"sequences {ex.leaves}, explored events {ex.nodes}, excluded-pending {ex.excluded} "
          f"({' '.join(f'{k}={v}' for k, v in sorted(ex.ex_tags.items())) or '-'}), "
          f"not-applicable {ex.skipped}; BI-11 entries " + " ".join(f"{k}={v}" for k, v in ex.b11.items())
          + f"; time {time.monotonic() - t0:.1f}s")
    return 1 if any("NOT REACHED" in s for s in stats) else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
