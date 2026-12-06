#!/usr/bin/env python3
"""tests/ref/compare.py: the step C comparison harness (PROMPT 23 C4; docs/REFMODEL.md).

  compare.py DRIVER OUTDIR EVENTS...

For each ref-events file (tests/ref/EVENTS.md) it runs the C trace driver DRIVER (the real core_step) and the Python
reference model on the SAME file, writes OUTDIR/<base>.c.trace and OUTDIR/<base>.py.trace and compares them byte for
byte with cmp(1). When cmp reports a difference, every differing sequence is listed with its first differing line, the
event index (the step number of the last EV line before it) and the sequence name; a difference on a branch where the
model has exercised a PENDING reading (docs/REFMODEL_SCOPE.md) is reported as EXCLUDED-PENDING, the others as
DIVERGENCE (classified by hand in results/logs/stepc-divergences.txt). Sequences that exercised a PENDING reading are
counted separately. The driver's invariant evaluator (BI-1 ... BI-13 on every reached state) must report inv_fail=0.

Output: one summary line per file, the divergence rows, a total line. Exit 0 = every file identical or every
difference EXCLUDED-PENDING, invariants clean, driver without errors; 1 otherwise; 2 = usage."""
import os, re, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import refmodel as R  # noqa: E402


def split_seqs(lines):
    """[(name, first_line_index, [lines])] for the SEQ ... END blocks of a trace."""
    out = []; cur = None
    for i, l in enumerate(lines):
        if l.startswith("SEQ "):
            cur = (l.split()[1], i, []); out.append(cur)
        if cur is not None:
            cur[2].append(l)
    return out


def event_index(block, k):
    """step number of the EV line at or before block[k] (0 = the INIT line)."""
    for j in range(k, -1, -1):
        if block[j].startswith(("EV ", "ST ", "AC ", "B11 ")):
            return int(block[j].split()[1])
    return 0


def one(driver, outdir, events):
    base = os.path.splitext(os.path.basename(events))[0]
    ct, pt = os.path.join(outdir, base + ".c.trace"), os.path.join(outdir, base + ".py.trace")
    t0 = time.monotonic()
    with open(ct, "w") as f:
        r = subprocess.run([driver, events], stdout=f, stderr=subprocess.PIPE, text=True)
    t1 = time.monotonic()
    drv = r.stderr.strip().splitlines()
    summ = next((l for l in drv if l.startswith("refdrv: steps=")), "")
    rsum = next((l for l in drv if l.startswith("refdrv: recover_steps=")), "")      # C-13
    ok = r.returncode == 0 and bool(summ)
    inv = int(re.search(r"inv_fail=(\d+)", summ).group(1)) if summ else -1
    pylines = []; pend = []; probe = {}
    def write(s):
        pylines.append(s); pend.append(probe["model"].pending if probe.get("model") else ())
    with open(events) as f:
        R.run(f, write, probe=probe)
    with open(pt, "w") as f:
        f.write("".join(l + "\n" for l in pylines))
    t2 = time.monotonic()
    same = subprocess.run(["cmp", "-s", ct, pt]).returncode == 0
    rows = []
    pseq = set()
    pyseqs = split_seqs(pylines)
    for name, start, block in pyseqs:
        if any(pend[start:start + len(block)]):
            pseq.add(name)
    if not same:
        with open(ct) as f:
            clines = f.read().splitlines()
        cseqs = {n: (s, b) for n, s, b in split_seqs(clines)}
        for name, start, block in pyseqs:
            cb = cseqs.get(name, (0, []))[1]
            if cb == block:
                continue
            k = next((i for i in range(min(len(cb), len(block))) if cb[i] != block[i]), min(len(cb), len(block)))
            tags = pend[start + k] if start + k < len(pend) else pend[start + len(block) - 1]
            cls = "EXCLUDED-PENDING " + ",".join(tags) if tags else "DIVERGENCE"
            rows.append(f"{cls}\t{base}\t{name}\tevent={event_index(block if k < len(block) else cb, min(k, max(len(block), len(cb)) - 1))}"
                        f"\tline={k + 1}\n  core:  {cb[k] if k < len(cb) else '<end>'}\n  model: {block[k] if k < len(block) else '<end>'}")
    b11 = {}
    with open(ct) as f:
        for l in f:
            if l.startswith("B11 "):
                v = l.split()[2]; b11[v] = b11.get(v, 0) + 1
    hard = sum(1 for r_ in rows if r_.startswith("DIVERGENCE"))
    print(f"ref: {base}: seqs={len(pyseqs)} lines={len(pylines)} {'IDENTICAL' if same else 'DIFFERENT'} "
          f"divergences={hard} excluded_pending={len(rows) - hard} pending_seqs={len(pseq)} {summ.replace('refdrv: ', 'core: ')} {rsum.replace('refdrv: ', '')} "
          f"b11={','.join(f'{k}:{v}' for k, v in sorted(b11.items())) or '-'} t_c={t1 - t0:.1f}s t_py={t2 - t1:.1f}s")
    for r_ in rows:
        print(r_)
    if not ok:
        print(f"ref: {base}: DRIVER FAILED rc={r.returncode}: {' | '.join(drv[-3:])}")
    return ok and inv == 0 and hard == 0, hard, len(rows) - hard, len(pseq)


def main(argv):
    if len(argv) < 3:
        print(__doc__); return 2
    driver, outdir, files = argv[0], argv[1], argv[2:]
    good = True; tot = [0, 0, 0]
    for e in files:
        g, h, x, p = one(driver, outdir, e)
        good &= g; tot[0] += h; tot[1] += x; tot[2] += p
    print(f"ref: total files={len(files)} divergences={tot[0]} excluded_pending={tot[1]} pending_seqs={tot[2]} "
          f"-> {'PASS' if good else 'FAIL'}")
    return 0 if good else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
