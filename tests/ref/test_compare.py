#!/usr/bin/env python3
"""tests/ref/test_compare.py OUTDIR: self-test of the comparison harness (compare.py) with a fake driver.

The fake driver replays an events file through the reference model (so it agrees with it) and can alter one output
line or report an invariant failure. Checks: identical -> pass; one altered line -> one DIVERGENCE row naming the
sequence, the event index and the line; inv_fail > 0 -> fail; a difference after a PENDING reading ->
EXCLUDED-PENDING and pass. Since C-9 no model reading is PENDING-tagged (PD-3 ... PD-6 were decided), so that check
tags its CHECK event with the test-only tag PD-TEST through an in-process wrapper of `Model.step` (the harness path is
unchanged; PD-1 and any future ambiguity use it). Files are written to OUTDIR (never deleted). Exit 0 = all checks pass."""
import contextlib, io, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import compare as C  # noqa: E402
import spec_examples as SX  # noqa: E402

FAKE = '''import sys
sys.path.insert(0, {here!r})
import refmodel as R
alter, inv = {alter!r}, {inv}
out = []
R.run(open(sys.argv[1]), out.append)
for i, l in enumerate(out):
    if alter and l == alter[0]:
        l = alter[1]
    print(l)
print("refdrv: steps=1 errors=0 inv_fail=%d b11 pass=0 fail=0 ne=0 pwu=0" % inv, file=sys.stderr)
'''


def fake(outdir, name, alter=None, inv=0):
    p = os.path.join(outdir, name)
    with open(p, "w") as f:
        f.write("#!" + sys.executable + "\n" + FAKE.format(here=HERE, alter=alter, inv=inv))
    os.chmod(p, 0o755)
    return p


def run(driver, outdir, events):
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        res = C.one(driver, outdir, events)
    return res, buf.getvalue()


def main(argv):
    if len(argv) != 1:
        print(__doc__); return 2
    outdir = argv[0]
    os.makedirs(outdir, exist_ok=True)
    ev = os.path.join(outdir, "st.events")
    open(ev, "w").write(SX.events_text())
    bad = 0
    def check(what, cond, text=""):
        nonlocal bad
        print(("ok   " if cond else "FAIL ") + what)
        if not cond:
            bad += 1; print(text)
    (g, h, x, p), out = run(fake(outdir, "same.py"), outdir, ev)
    check("identical traces pass", g and h == 0 and x == 0 and "IDENTICAL" in out, out)
    target = next(l for l in SX.examples()[1][4] if l.startswith("AC 14 "))   # spec-ex2, step 14
    (g, h, x, p), out = run(fake(outdir, "alter.py", alter=(target, target + " X")), outdir, ev)
    check("an altered line is one DIVERGENCE with sequence, event index and line",
          not g and h == 1 and "DIVERGENCE\tst\tspec-ex2\tevent=14\t" in out and "model: " + target in out, out)
    (g, h, x, p), out = run(fake(outdir, "inv.py", inv=1), outdir, ev)
    check("inv_fail > 0 fails even with identical traces", not g and h == 0, out)
    pe = os.path.join(outdir, "pd.events")
    L = [SX.CFG.format(p="full"), "PROFS", SX.MIRROR, "SEQ pdtest",
         "EV 1 1000 START update=1 from=1 to=2 running=1 modes=6 cpu=3 cap=60 recheck=0 window_ms=1000 pre_s=1 hold_s=0 "
         "rbw_s=0 ev_s=30 wev_s=5 probe_ms=2000 ready_s=30",
         "EV 2 2000 JD rec=2", "EV 3 3000 CHECK target=1 version=1 digest=1 mode=1 seq=1 ts=9999", "EV 4 4000 TICK", "END"]
    open(pe, "w").write("\n".join(L) + "\n")
    orig = C.R.Model.step
    def tagged(self, e):                                   # test-only PENDING tag on the CHECK event
        r = orig(self, e)
        if e["type"] == "CHECK":
            self.pend("PD-TEST")
        return r
    C.R.Model.step = tagged
    try:
        (g, h, x, p), out = run(fake(outdir, "alter-pd.py", alter=("EV 4 4000 TICK", "EV 4 4000 TICK X")), outdir, pe)
    finally:
        C.R.Model.step = orig
    check("a difference after a PENDING reading is EXCLUDED-PENDING and passes",
          g and h == 0 and x == 1 and p == 1 and "EXCLUDED-PENDING PD-TEST\tpd\tpdtest\tevent=4" in out, out)
    (g, h, x, p), out = run(fake(outdir, "alter-nopd.py", alter=("EV 4 4000 TICK", "EV 4 4000 TICK X")), outdir, pe)
    check("the same difference without the tag is a DIVERGENCE (Q-51 is a SPEC rule now, never excluded)",
          not g and h == 1 and x == 0 and "DIVERGENCE\tpd\tpdtest\tevent=4" in out, out)
    print(f"test_compare: {5 - bad} of 5 checks pass")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
