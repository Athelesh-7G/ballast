#!/usr/bin/env python3
"""scripts/sim-side-by-side.py: two simulator traces side by side (docs/SIM_SPEC.md S-36; PROMPT 19 Task 7).

  scripts/sim-side-by-side.py A B [--from N] [--width N] [--around K]

Aligns the two traces by core step number (the second field of the EV, ST and AC lines; the simulator's own W, F, M,
I and RC lines stay with the step they follow) and prints them in two columns. The first step whose EV/ST/AC lines
differ is announced on the first line ("# first diverging step: N", or "# no difference") and each of its rows is
marked with ">>". --from N looks for that step only among steps >= N (scenario 10: step 0 differs only by the
policy named in INIT, so --from 1 finds the first behavioural divergence). --around K prints only the K steps before and after that step (for a readable excerpt, e.g. the
scenario 10 policy difference). Long lines are cut at the column width and end with "~". Read-only; exit 0 unless
an input cannot be read (exit 2)."""
import argparse, itertools, sys


def blocks(path):
    """Return (header lines, {step: [lines]}, {step: [EV/ST/AC lines]}, footer lines)."""
    head, foot, by, core = [], [], {}, {}
    step = None
    for ln in open(path).read().splitlines():
        if ln.startswith("# end ") or ln.startswith("# inv "):
            foot.append(ln)
            continue
        if ln.startswith("#") and step is None:
            head.append(ln)
            continue
        f = ln.split(" ", 2)
        if f[0] in ("EV", "ST", "AC") and len(f) > 1 and f[1].isdigit():
            step = int(f[1])
            core.setdefault(step, []).append(ln)
        by.setdefault(step if step is not None else -1, []).append(ln)
    return head, by, core, foot


def cut(s, w):
    return s if len(s) <= w else s[: w - 1] + "~"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--from", dest="start", type=int, default=0)
    ap.add_argument("--width", type=int, default=78)
    ap.add_argument("--around", type=int, default=None)
    o = ap.parse_args()
    try:
        ha, ba, ca, fa = blocks(o.a)
        hb, bb, cb, fb = blocks(o.b)
    except OSError as e:
        print("error: %s" % e, file=sys.stderr)
        return 2
    steps = sorted(set(ba) | set(bb))
    first = next((s for s in sorted(set(ca) | set(cb)) if s >= o.start and ca.get(s) != cb.get(s)), None)
    print("# first diverging step: %d" % first if first is not None else "# no difference")
    w = o.width

    def row(mark, step, l, r):
        print("%s %5s | %-*s | %s" % (mark, step, w, cut(l, w), cut(r, w)))

    for x, y in itertools.zip_longest(ha, hb, fillvalue=""):
        row("  ", "", x, y)
    for s in steps:
        if o.around is not None and first is not None and abs(s - first) > o.around:
            continue
        if o.around is not None and first is None:
            continue
        mark = ">>" if s == first else "  "
        for x, y in itertools.zip_longest(ba.get(s, []), bb.get(s, []), fillvalue=""):
            row(mark, s if s >= 0 else "", x, y)
    for x, y in itertools.zip_longest(fa, fb, fillvalue=""):
        row("  ", "", x, y)
    return 0


if __name__ == "__main__":
    sys.exit(main())
