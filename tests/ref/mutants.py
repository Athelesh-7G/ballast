#!/usr/bin/env python3
"""tests/ref/mutants.py OUT [-j N] [--only M01,M02,...] [--suite ii] [--worktree] [--append]: run the fixed mutant
list of tests/ref/MUTANTS.md (PROMPT 23 C6). --only runs a subset (never adds mutants), --suite ii runs only the model
comparison, --worktree copies the tracked files of the working tree instead of `git archive HEAD` (to check an
uncommitted change before its commit), --append appends to OUT (PROMPT 23-B D4).

For the baseline M00 (no edit) and each mutant: a fresh copy of the committed tree (`git archive HEAD`, extracted into
its own directory under one `mktemp -d` root; nothing is ever deleted), the mechanical replacement (the `-` text must
occur exactly once in the file), then suite (i) the existing tests and suite (ii) `make ref-check`, each stopping at its
first failing command. Writes the kill table and the deciding lines of every failing suite to OUT; the full logs stay
in the copies (paths in OUT). The baseline must pass both suites, or the run stops (no kill is claimed). Exit 0 when
the run completed (survivors are reported, not an error), 1 when the baseline failed or a mutant could not be applied."""
import concurrent.futures as cf, os, re, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "../.."))
SUITE_I = [["make", "--no-print-directory", "test-core"],
           ["make", "--no-print-directory", "build/host/sim/test_sim_scenarios"],
           ["build/host/sim/test_sim_scenarios"],
           ["make", "--no-print-directory", "sim-golden"],
           ["make", "--no-print-directory", "props"]]
SUITE_II = [["make", "--no-print-directory", "ref-check"]]


def parse():
    text = open(os.path.join(HERE, "MUTANTS.md")).read()
    block = re.search(r"```mutants\n(.*?)```", text, re.S).group(1).splitlines()
    out = []
    for l in block:
        if re.match(r"M\d\d ", l):
            mid, f, what = l.split(" ", 2)
            out.append({"id": mid, "file": f, "what": what})
        elif l.startswith("- "):
            out[-1]["old"] = l[2:].replace("\\n", "\n")
        elif l.startswith("+ "):
            out[-1]["new"] = l[2:].replace("\\n", "\n")
    return out


def run_suite(d, cmds, log):
    with open(log, "w") as f:
        for c in cmds:
            f.write("$ " + " ".join(c) + "\n"); f.flush()
            r = subprocess.run(c, cwd=d, stdout=f, stderr=subprocess.STDOUT)
            if r.returncode:
                f.write(f"# FAILED rc={r.returncode}\n")
                return " ".join(c), r.returncode
    return None, 0


def tail_of(log, n=4):
    lines = [l.rstrip() for l in open(log) if l.strip()]
    keep = [l for l in lines if re.search(r"FAIL|DIVERGENCE|divergences=[1-9]|inv_fail=[1-9]|ERR |assert|Error", l)]
    return (keep or lines)[-n:]


WORKTREE = False
SUITES = ("i", "ii")


def one(root, m):
    d = os.path.join(root, m["id"])
    os.mkdir(d)
    if WORKTREE:
        subprocess.run(f"cd {ROOT} && git ls-files -z | tar --null -T - -c | tar -x -C {d}", shell=True, check=True)
    else:
        subprocess.run(f"git -C {ROOT} archive HEAD | tar -x -C {d}", shell=True, check=True)
    if "old" in m:
        p = os.path.join(d, m["file"])
        s = open(p).read()
        if s.count(m["old"]) != 1:
            return dict(m, status="NOT-APPLIED", d=d)
        open(p, "w").write(s.replace(m["old"], m["new"]))
    t0 = time.monotonic()
    fi = run_suite(d, SUITE_I, os.path.join(d, "suite-i.log"))[0] if "i" in SUITES else None
    t1 = time.monotonic()
    fii = run_suite(d, SUITE_II, os.path.join(d, "suite-ii.log"))[0] if "ii" in SUITES else None
    t2 = time.monotonic()
    return dict(m, d=d, fi=fi, fii=fii, ti=t1 - t0, tii=t2 - t1)


def main(argv):
    if not argv:
        print(__doc__); return 2
    global WORKTREE, SUITES
    out = argv[0]
    jobs, only, append, a = 4, None, False, argv[1:]
    while a:
        k = a.pop(0)
        if k == "-j":
            jobs = int(a.pop(0))
        elif k == "--only":
            only = a.pop(0).split(",")
        elif k == "--suite":
            SUITES = (a.pop(0),)
        elif k == "--worktree":
            WORKTREE = True
        elif k == "--append":
            append = True
        else:
            print(__doc__); return 2
    muts = parse()
    if only:
        unknown = [x for x in only if x not in [m["id"] for m in muts]]
        if unknown:
            print("mutants.py: not in the fixed list: " + ",".join(unknown)); return 2
        muts = [m for m in muts if m["id"] in only]
    root = tempfile.mkdtemp(prefix="ballast-mutants-")
    head = subprocess.run(["git", "-C", ROOT, "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
    src = f"the tracked working-tree files (HEAD {head} + uncommitted changes)" if WORKTREE else f"HEAD {head}"
    L = [f"# stepc C6 mutants: tests/ref/MUTANTS.md ({len(muts)} mutants: {','.join(m['id'] for m in muts)}) on copies of "
         f"{src} under {os.path.basename(root)} (mktemp -d); suites {'+'.join(SUITES)}; {time.strftime('%Y-%m-%dT%H:%M:%S%z')}",
         "# suite (i): " + (" ; ".join(" ".join(c) for c in SUITE_I) if "i" in SUITES else "not run"),
         "# suite (ii): " + ("make ref-check" if "ii" in SUITES else "not run")]
    base = one(root, {"id": "M00", "file": "-", "what": "baseline, no edit"})
    st = lambda s, f: "not run" if s not in SUITES else ("PASS" if not f else "FAIL " + f)
    L.append(f"M00 baseline: suite (i) {st('i', base['fi'])} ({base['ti']:.0f} s), "
             f"suite (ii) {st('ii', base['fii'])} ({base['tii']:.0f} s)")
    if base["fi"] or base["fii"]:
        L.append("# BASELINE FAILED: no kill is claimed")
        open(out, "a" if append else "w").write("\n".join(L) + "\n"); print("\n".join(L)); return 1
    with cf.ThreadPoolExecutor(jobs) as ex:
        res = list(ex.map(lambda m: one(root, m), muts))
    L.append("")
    L.append("| id | rule | (i) existing tests | (ii) model comparison + exploration | verdict |")
    L.append("|---|---|---|---|---|")
    bad = 0
    for r in res:
        if r.get("status") == "NOT-APPLIED":
            bad += 1
            L.append(f"| {r['id']} | {r['what']} | - | - | NOT APPLIED |"); continue
        ki = "not run" if "i" not in SUITES else (f"KILLED ({r['fi']})" if r["fi"] else "survived")
        kii = "not run" if "ii" not in SUITES else ("KILLED" if r["fii"] else "survived")
        by = "+".join(x for x, f in (("(i)", r["fi"]), ("(ii)", r["fii"])) if f)
        L.append(f"| {r['id']} | {r['what']} | {ki} | {kii} | {'KILLED-BY ' + by if by else 'SURVIVED'} |")
    L.append("")
    for r in res:
        if r.get("status") == "NOT-APPLIED":
            continue
        L.append(f"## {r['id']} (suite i {r['ti']:.0f} s, suite ii {r['tii']:.0f} s)")
        for s, f in (("i", r["fi"]), ("ii", r["fii"])):
            if f:
                L += [f"  ({s}) " + l[:220] for l in tail_of(os.path.join(r["d"], f"suite-{s}.log"))]
    open(out, "a" if append else "w").write("\n".join(L) + "\n")
    print("\n".join(L[:len(muts) + 8]))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
