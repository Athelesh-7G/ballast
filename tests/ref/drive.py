#!/usr/bin/env python3
"""tests/ref/drive.py: a deterministic "happy" responder for ref-events sequences (PROMPT 23 C4 input source (2), and
the prefix driver of the C5 explorer).

  drive.py corpus STARTFILE OUT      one sequence per START line of STARTFILE (simexport manifest output: the fuzz
                                     corpus manifests the real parser accepts), driven to a terminal state under both
                                     policies, written as a ref-events file OUT

The responder reads only the reference model's state (never the core): it makes every emitted record durable (JD),
completes the oldest outstanding action successfully (CMP), answers CHECK with all checks ok and the current mode
sample, keeps the vehicle mode fresh for a restricted manifest, and otherwise sends one fresh PASS sample per
subscribed signal followed by a TICK, DT_US later each round. No PRNG."""
import os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import refmodel as R  # noqa: E402
import spec_examples as SX  # noqa: E402

DT_US = 100000
MAX_EVENTS = 20000


def ev(typ, now, **kw):
    d = {"type": typ, "now": now}
    for k in R.EV_KEYS[typ]:
        d[k] = kw.get(k, 0)
    return R.render_ev(0, d)


def allowed_mode(m):
    """the vehicle mode the responder reports: the lowest allowed one (PARKED before DRIVE)."""
    for mode in (R.PARKED, R.DRIVE):
        if m.m is None or (m.m["modes"] >> mode) & 1:
            return mode
    return R.PARKED


def ok_completion(m, a):
    kw = {"tx": m.txid, "aid": a.aid, "kind": a.kind, "out": 1}
    if a.kind == "route_switch":
        kw.update(backend=R.BE_CAND, mode=m.mode, seq=m.mode_seq)
    elif a.kind == "route_restore":
        kw.update(backend=R.BE_PREV)
    elif a.kind == "start":
        kw.update(running=1)
    return kw


def samples(m, now):
    """one fresh PASS sample per subscribed signal (§9.3 value tables), in signal order."""
    out = []
    for i, s in enumerate(m.sigs):
        if not s.subscribed:
            continue
        if i >= 4:
            p = m.profs[i - 4]
            out.append(ev("SMP", now, sig=R.FN, fn=i - 4, ts=now, a=p["budget_samples"]))
        elif i == R.ROUTE:
            exp = m.expected_backend()
            if exp is not None:
                out.append(ev("SMP", now, sig=R.ROUTE, ts=now, a=1, b=exp))
        else:
            out.append(ev("SMP", now, sig=i, ts=now, a=1))
    return out


def happy(m, now, dt=DT_US):
    """the next events of the happy path for model state m at time now (rounds dt apart): (event lines, new now)."""
    if not m.journal_broken and m.durable_upto < m.next_rec - 1:
        return [ev("JD", now, rec=m.next_rec - 1)], now
    outst = sorted((a for a in m.actions.values() if a.status == "outstanding"), key=lambda a: a.aid)
    if outst:
        return [ev("CMP", now, **ok_completion(m, outst[0]))], now
    if m.state == "CHECK" and m.check_sub == "await":
        pre = [] if m.mode_known else [ev("MODE", now, mode=allowed_mode(m), seq=m.mode_seq + 1, ts=now)]
        mode, seq, ts = (m.mode, m.mode_seq, m.mode_ts) if m.mode_known else (allowed_mode(m), m.mode_seq + 1, now)
        return pre + [ev("CHECK", now, target=1, version=1, digest=1, mode=mode, seq=seq, ts=ts)], now
    now += dt
    pre = []
    if m.state not in R.TERMINAL and m.state != "ROLLBACK" and (not m.mode_known or now - m.mode_ts >= 1000000):
        pre = [ev("MODE", now, mode=allowed_mode(m), seq=m.mode_seq + 1, ts=now)]
    return pre + samples(m, now) + [ev("TICK", now)], now


def done(m):
    return m.state in R.TERMINAL and (m.reported or m.journal_broken)


def drive(m, lines, now, limit=MAX_EVENTS, stop=done, dt=DT_US):
    """feed happy-path events to m (appending the event lines to lines) until stop(m) or limit events."""
    n = 0
    while not stop(m) and n < limit:
        evs, now = happy(m, now, dt)
        for e in evs:
            m.step(R.parse_ev(e)); lines.append(e); n += 1
    return now


def corpus(startfile, out):
    starts = [l.strip() for l in open(startfile) if l.startswith("EV ") and " START " in l]
    L = ["# ref-events 1: fuzz-corpus manifests accepted by the real parser, happy path (tests/ref/drive.py corpus)"]
    for k, sl in enumerate(starts):
        for pol in ("full", "readiness_only"):
            cfg = R.parse_kv(SX.CFG.format(p=pol).split()[1:], R.CFG_KEYS, "CFG")
            profs = [R.parse_kv(SX.MIRROR.split()[1:], R.PROF_KEYS, "PROF")]
            m = R.Model(cfg, profs)
            start = " ".join(sl.split()[:2] + ["1000"] + sl.split()[3:])
            lines = [start]
            m.step(R.parse_ev(start))
            drive(m, lines, 1000)
            if not done(m):
                raise SystemExit(f"drive.py: corpus sequence {k} ({pol}) did not reach a reported terminal state")
            L += [SX.CFG.format(p=pol), "PROFS", SX.MIRROR, f"SEQ corpus{k}-{'ro' if pol != 'full' else 'full'}-{m.state}"]
            L += lines + ["END"]
    open(out, "w").write("\n".join(L) + "\n")
    print(f"drive.py: {len(starts)} corpus manifests x 2 policies written to {out}")
    return 0


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "corpus":
        sys.exit(corpus(sys.argv[2], sys.argv[3]))
    print(__doc__); sys.exit(2)
