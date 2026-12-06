#!/usr/bin/env python3
"""tests/ref/recprefix.py: journal-prefix recovery sequences from a core trace (C-13; docs/REFMODEL.md "Recovery").

  recprefix.py EVENTS TRACE OUT            write OUT: one ref-events sequence per distinct recovery input over
                                           every journal prefix of every branch (all prefixes counted)
  recprefix.py --check RECEVENTS EVENTS TRACE   cross-check against a C-generated file (simexport RECOVER_OUT)
  recprefix.py --ok RECEVENTS RECTRACE OUT      (C-17) the same recovery sequences, each effect of the recovery step
                                           completed successfully (CMP out=1, route_restore backend=1, stops
                                           running=0, in issue order, 1 ms apart), then the two TICKs
  recprefix.py --conv PARENT_TRACE CHILD_TRACE  (C-17) every child sequence P/rI (a crash after record I of P's
                                           recovery, resumed) must end with the terminal record of P: same outcome,
                                           contain, route, stop, shortfall, left (SPEC §12.8 RV-7, BI-7 (2))

The journal of a sequence is its `AC ... J` lines in order (every J action is one journal record, JOURNAL_FORMAT.md);
PUSH / POP in TRACE share prefixes as in the explorer, so each prefix of each branch is enumerated once (the empty
prefix once per SEQ); a prefix whose (CFG, PROF, RECOVER) input was already written is counted, not written again. For each prefix the J-28 facts are rebuilt from the J lines (last rec, highest aid of an INTENT or
DONE, the INTENT kinds, a DECISION reject / commit / terminal, the last DECISION rollback's reason) and written as
"EV 1 1000000 RECOVER ..." plus two TICKs (+10 s, +20 s), with the CFG / PROF lines of the source sequence in EVENTS.
The explorer has no journal bytes, so this is how its prefixes are built; on the core trace of a recovery events file
(rec-*.events) it gives every prefix of the journal a recovery run wrote (a second crash during the recovery's
rollback: RV-2 (c), RV-7 on journals); --check shows on the simulator streams that
it gives the same RECOVER lines as the real reader j_recovery_input over the journal bytes. Stdlib only."""
import sys

FWD = ("import", "stage", "start", "route_switch", "remove_previous")
RBK = ("route_restore", "stop_graceful", "stop_forced")  # C-16 J-28: rollback-kind DONEs after the last DECISION rollback
NODONE = (("route_restore", "-"), ("stop_graceful", "-"), ("stop_forced", "-"))


def cfg_of(events):
    cfg = {}; cur = []; prof = []
    for l in open(events):
        l = l.rstrip("\n")
        if l.startswith("CFG "):
            cur = [l]; prof = []
        elif l == "PROFS":
            prof = []
        elif l.startswith("PROF "):
            prof.append(l)
        elif l.startswith("SEQ "):
            cfg[l.split()[1]] = (cur[0], list(prof))
    return cfg


def render(f):
    """the RECOVER fields of running facts f = (tx, last, aid, kinds, terminal, last rollback reason, rollback DONEs)"""
    if f is None:
        return "tx=- last=0 aid=0 intents=- terminal=0 recovery=0 route_restore=- stop_graceful=- stop_forced=-", None
    tx, last, aid, kinds, term, rb, dn = f
    ks = ",".join(k for k in FWD if k in kinds) or "-"
    ds = " ".join(f"{k}={v}" for k, v in dn)
    return (f"tx={tx} last={last} aid={aid} intents={ks} terminal={term} recovery={1 if rb == 'recovery' else 0} {ds}",
            tx)


def add(f, d):
    """J-28 facts after one more journal record d (the AC J line's key=value pairs)"""
    tx, last, aid, kinds, term, rb, dn = f if f is not None else (None, 0, 0, frozenset(), 0, None, NODONE)
    tx = d["tx"]; last = int(d["rec"])
    if d["type"] in ("INTENT", "DONE"):
        aid = max(aid, int(d["aid"]))
    if d["type"] == "INTENT":
        kinds = kinds | {d["name"]}
    if d["type"] == "DONE" and d["name"] in RBK and rb is not None:  # C-16: after a DECISION rollback only
        dn = tuple((k, f"{d['result']}:{d['cause']}" if k == d["name"] else v) for k, v in dn)
    if d["type"] == "DECISION":
        if d["name"] == "rollback":
            rb = d["reason"]; dn = NODONE
        elif d["name"] in ("reject", "commit", "terminal"):
            term = 1
    return (tx, last, aid, kinds, term, rb, dn)


def gen(trace):
    """yield (seq, i, (fields, tx)) for the empty prefix of every SEQ and after every J line, PUSH/POP-aware; in the
    trace of a recovery run the facts start from its RECOVER line (an earlier DECISION rollback of another reason is
    not needed: only whether the LAST one has reason recovery matters, J-28)"""
    seq = None; f = None; stack = []; i = 0
    for l in open(trace):
        if l.startswith("SEQ "):
            seq = l.split()[1]; f = None; stack = []; i = 0
            yield seq, i, render(f); i += 1
        elif " RECOVER " in l and l.startswith("EV "):
            # a recovery run (C-13 second-crash source): its journal is the prefix the RECOVER line summarises, then
            # the J lines that follow; the prefix ending at the RECOVER input itself is the first-crash case, not repeated
            d = dict(kv.split("=", 1) for kv in l.split()[4:])
            if d["tx"] != "-":
                ks = frozenset() if d["intents"] == "-" else frozenset(d["intents"].split(","))
                # the input's last DECISION rollback: reason recovery, or (C-16) a rollback of another reason when the
                # input carries rollback-kind DONEs; the DONEs themselves continue from the input
                dn = tuple((k, d[k]) for k in RBK)
                rb = "recovery" if d["recovery"] == "1" else ("other" if dn != NODONE else None)
                f = (d["tx"], int(d["last"]), int(d["aid"]), ks, int(d["terminal"]), rb, dn)
        elif l.startswith("PUSH"):
            stack.append(f)
        elif l.startswith("POP"):
            f = stack.pop()
        elif l.startswith("AC ") and l.split(None, 4)[3] == "J":
            f = add(f, dict(kv.split("=", 1) for kv in l.split()[4:]))
            yield seq, i, render(f); i += 1


def write(events, trace, out):
    """one sequence per DISTINCT (CFG, PROF lines, RECOVER fields): core_recover is a pure function of them (SPEC
    §12.8 RV-7), so a repeated input would repeat the same output; every prefix is enumerated and counted"""
    cfg = cfg_of(events); n = 0; seen = set()
    with open(out, "w") as fo:
        for seq, i, (fields, tx) in gen(trace):
            n += 1
            c, profs = cfg[seq]
            if tx is not None:
                c = " ".join(f"txid={tx}" if t.startswith("txid=") else t for t in c.split())
            key = (c, tuple(profs), fields)
            if key in seen:
                continue
            seen.add(key)
            fo.write(c + "\nPROFS\n" + "".join(p + "\n" for p in profs))
            fo.write(f"SEQ {seq}/r{i}\nEV 1 1000000 RECOVER {fields}\nEV 2 11000000 TICK\nEV 3 21000000 TICK\nEND\n")
    print(f"recprefix: {out}: {n} journal prefixes enumerated, {len(seen)} distinct recovery inputs written")


def seqs(path):
    """{seq: [lines]} of a trace or events file, in order"""
    out = {}; cur = None; order = []
    for l in open(path):
        l = l.rstrip("\n")
        if l.startswith("SEQ "):
            cur = l.split()[1]; out[cur] = []; order.append(cur)
        elif cur is not None:
            out[cur].append(l)
    return out, order


def ok(recevents, rectrace, out):
    """the recovery sequences of RECEVENTS with every effect of the recovery step (step 1 of RECTRACE) completed"""
    tr, _ = seqs(rectrace); n = 0
    with open(out, "w") as fo:
        head = []
        for l in open(recevents):
            l = l.rstrip("\n")
            if l.startswith("SEQ "):
                seq = l.split()[1]
                fo.write("".join(h + "\n" for h in head)); head = []
                fo.write(l + "\n")
            elif " RECOVER " in l:
                fo.write(l + "\n"); t = 1001000; k = 2
                for a in tr[seq]:
                    w = a.split()
                    if w[:2] == ["AC", "1"] and w[3] == "EFF":
                        d = dict(kv.split("=", 1) for kv in w[4:])
                        x = {"route_restore": " backend=1", "stop_graceful": " running=0",
                             "stop_forced": " running=0"}.get(d["kind"], "")
                        fo.write(f"EV {k} {t} CMP tx={d['tx']} kind={d['kind']} aid={d['aid']} out=1{x}\n")
                        t += 1000; k += 1
                fo.write(f"EV {k} 11000000 TICK\nEV {k + 1} 21000000 TICK\nEND\n"); n += 1
            elif l.startswith("EV ") or l == "END":
                continue
            else:
                head.append(l)
    print(f"recprefix --ok: {out}: {n} recovery sequences with successful completions")


def terminal(lines):
    t = [l for l in lines if l.startswith("AC ") and " type=DECISION name=terminal " in l]
    if not t:
        return None
    return " ".join(x for x in t[-1].split()[5:] if not x.startswith(("rec=", "ignored=", "suppressed=")))


def conv(parent, child):
    """RV-7 / BI-7 (2): a resumed recovery ends with its parent's terminal fields; returns the number that differ"""
    pt, _ = seqs(parent); ct, order = seqs(child)
    same = differ = noterm = 0; rolled = 0; empty = completed = noparent = 0
    for c in order:
        p = c.rsplit("/r", 1)[0]
        rl = next((l for l in ct[c] if " RECOVER " in l), "")
        if " tx=- " in rl:
            empty += 1; continue  # the empty journal prefix of the SEQ: no transaction
        a, b = terminal(pt.get(p, [])), terminal(ct[c])
        if a is None:
            noparent += 1; continue  # the parent recovery wrote no terminal record (its own input was terminal)
        if " terminal=1 " in rl and b is None:
            completed += 1; continue  # the crash after the terminal record: RV-2 (b), the parent's terminal stands
        if b is None:
            noterm += 1
        elif a == b:
            same += 1; rolled += "outcome=ROLLED_BACK" in a
        else:
            differ += 1
            if differ <= 5:
                print(f"  {c}: parent {a} | resumed {b}")
    print(f"recprefix --conv {child}: resumed {same + differ + noterm}, identical result {same} "
          f"(ROLLED_BACK {rolled}), differing {differ}, without a terminal record {noterm}; completed prefix "
          f"{completed}, empty prefix {empty}, parent without terminal {noparent}")
    return 1 if differ or noterm else 0


def check(recevents, events, trace):
    c = {}
    seq = None
    for l in open(recevents):
        if l.startswith("SEQ "):
            seq = l.split()[1]
        elif " RECOVER " in l:
            c[seq] = l.split(" RECOVER ", 1)[1].rstrip("\n")
    p = {f"{s}/r{i}": fields for s, i, (fields, _) in gen(trace)}
    same = sum(1 for k in c if p.get(k) == c[k])
    missing = [k for k in c if k not in p]
    diff = [k for k in c if k in p and p[k] != c[k]]
    extra = len([k for k in p if k not in c])
    print(f"recprefix --check {recevents}: C prefixes {len(c)}, identical {same}, differing {len(diff)}, "
          f"C-only {len(missing)}, trace-only {extra} (journal records lost to a crash or a power cut)")
    for k in (diff + missing)[:5]:
        print(f"  {k}: C {c.get(k)} | trace {p.get(k)}")
    return 0 if not diff and not missing else 1


if __name__ == "__main__":
    a = sys.argv[1:]
    if len(a) == 4 and a[0] == "--check":
        sys.exit(check(a[1], a[2], a[3]))
    if len(a) == 4 and a[0] == "--ok":
        sys.exit(ok(a[1], a[2], a[3]))
    if len(a) == 3 and a[0] == "--conv":
        sys.exit(conv(a[1], a[2]))
    if len(a) != 3:
        print(__doc__); sys.exit(2)
    write(*a)
