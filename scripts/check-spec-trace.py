#!/usr/bin/env python3
"""scripts/check-spec-trace.py: SPEC/TRACE self-review checker (B1 Task 2).

  scripts/check-spec-trace.py [--plan PROJECT_PLAN.md] [--spec docs/SPEC.md] [--trace docs/TRACE.md] [--tests core/tests]
                              [--rules DOC:PREFIX:TESTDIR ...]
                              (default docs/MANIFEST_FORMAT.md:M:parse/tests and docs/JOURNAL_FORMAT.md:J:parse/tests)

Fails (exit 1, one line per problem) if
  - a SPEC transition row (table whose header starts "| T-id |") has an empty plan_ref (last cell) or a duplicate T-id;
  - a row of the plan's §6.3 transition table (rows numbered P63-01.. in order) has no row in the TRACE table
    "plan §6.3 row → T-id", has an empty T-id list there, or its From cell differs from the plan's;
  - the TRACE mapping has a row for a plan row that does not exist, or names a T-id the SPEC does not define;
  - an invariant BI-1..BI-13 is missing or unclassified in the SPEC or TRACE invariant table (header starts
    "| BI |"), has a class other than CORE-EXECUTABLE / EXTERNAL / SPECIFIED-LATER, or the two classes differ;
  - (B2) a SPEC T-row has no positive or no negative test in the TRACE test tables (header starts "| requirement |";
    rows whose requirement cell starts "SPEC §6 T-nn"), or a C test named in a row whose requirement starts "SPEC"
    is not registered as {"name", ...} in a .c file of --tests (cells naming a .sh / .py script are not C tests);
  - (B2 Task 4) for each --rules DOC:PREFIX:TESTDIR: a rule **PREFIX-n** defined in DOC has no TRACE test row whose
    requirement cell starts "<DOC stem> PREFIX-n", or that row has no positive or no negative test, or a test named
    there is not registered in a .c file of TESTDIR, or such a row names a rule DOC does not define.
Prints "OK: ..." and exits 0 otherwise. Read-only."""
import argparse, os, re, sys

CLASSES = {"CORE-EXECUTABLE", "EXTERNAL", "SPECIFIED-LATER"}
REPO = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")


def cells(line):
    return [c.strip() for c in line.strip().strip("|").split("|")]


def tables(text):
    """Yield (header_cells, [row_cells...]) for every markdown table."""
    lines = text.splitlines()
    i = 0
    while i < len(lines):
        if lines[i].startswith("|") and i + 1 < len(lines) and re.match(r"^\|\s*-", lines[i + 1]):
            head, rows, j = cells(lines[i]), [], i + 2
            while j < len(lines) and lines[j].startswith("|"):
                rows.append(cells(lines[j])); j += 1
            yield head, rows
            i = j
        else:
            i += 1


def plan_rows(text):
    m = re.search(r"^### 6\.3 .*?$(.*?)^###? ", text, re.M | re.S)
    if not m:
        return None
    for head, rows in tables(m.group(1)):
        if head and head[0] == "From":
            return [r[0] for r in rows]
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--plan", default=os.path.join(REPO, "PROJECT_PLAN.md"))
    ap.add_argument("--spec", default=os.path.join(REPO, "docs/SPEC.md"))
    ap.add_argument("--trace", default=os.path.join(REPO, "docs/TRACE.md"))
    ap.add_argument("--tests", default=os.path.join(REPO, "core/tests"))
    ap.add_argument("--rules", action="append", metavar="DOC:PREFIX:TESTDIR")
    a = ap.parse_args()
    if a.rules is None:
        a.rules = [os.path.join(REPO, f"docs/{doc}.md") + f":{pfx}:" + os.path.join(REPO, "parse/tests")
                   for doc, pfx in (("MANIFEST_FORMAT", "M"), ("JOURNAL_FORMAT", "J"))]
    plan, spec, trace = (open(p, encoding="utf-8").read() for p in (a.plan, a.spec, a.trace))
    errs = []
    prow = plan_rows(plan)
    if not prow:
        errs.append("plan: §6.3 transition table not found")
        prow = []
    tids, nt = {}, 0
    for head, rows in tables(spec):
        if head and head[0] == "T-id":
            for r in rows:
                nt += 1
                tid = r[0]
                if tid in tids:
                    errs.append(f"SPEC: duplicate {tid}")
                tids[tid] = r
                if len(r) < 2 or not r[-1]:
                    errs.append(f"SPEC: {tid} has no plan_ref")
    if not tids:
        errs.append("SPEC: no transition table (header '| T-id |')")
    mapping = {}
    for head, rows in tables(trace):
        if head and head[0] == "plan row":
            for r in rows:
                mapping[r[0]] = r
    for k, frm in enumerate(prow, 1):
        pid = f"P63-{k:02d}"
        r = mapping.get(pid)
        if r is None:
            errs.append(f"TRACE: plan row {pid} ({frm}) has no T-id mapping"); continue
        if r[1] != frm:
            errs.append(f"TRACE: {pid} From '{r[1]}' differs from the plan's '{frm}'")
        ids = [x.strip() for x in r[-1].split(",") if x.strip()]
        if not ids:
            errs.append(f"TRACE: plan row {pid} has an empty T-id list")
        for x in ids:
            if x not in tids:
                errs.append(f"TRACE: {pid} names {x}, which the SPEC does not define")
    for pid in sorted(mapping):
        m = re.match(r"P63-(\d+)$", pid)
        if not m or not 1 <= int(m.group(1)) <= len(prow):
            errs.append(f"TRACE: mapping row {pid} has no plan §6.3 row")

    def bi_table(text, where):
        out = {}
        for head, rows in tables(text):
            if head and head[0] == "BI":
                for r in rows:
                    out[r[0]] = r[1] if len(r) > 1 else ""
        if not out:
            errs.append(f"{where}: no invariant table (header '| BI |')")
        return out
    sb, tb = bi_table(spec, "SPEC"), bi_table(trace, "TRACE")
    for i in range(1, 14):
        b = f"BI-{i}"
        for where, t in (("SPEC", sb), ("TRACE", tb)):
            c = t.get(b)
            if not c:
                errs.append(f"{where}: {b} is unclassified")
            elif c not in CLASSES:
                errs.append(f"{where}: {b} has unknown class '{c}'")
        if sb.get(b) and tb.get(b) and sb[b] != tb[b]:
            errs.append(f"{b}: SPEC class '{sb[b]}' differs from TRACE class '{tb[b]}'")
    # (B2) every T-row has a positive and a negative test; every named C test is registered in --tests
    def registered_in(d):
        out = set()
        for root, _, files in os.walk(d):
            for f in files:
                if f.endswith(".c"):
                    out |= set(re.findall(r'\{\s*"([A-Za-z0-9_]+)"\s*,', open(os.path.join(root, f), encoding="utf-8").read()))
        return out
    registered = registered_in(a.tests)
    pos, neg, named = {}, {}, 0
    for head, rows in tables(trace):
        if not head or head[0] != "requirement" or len(head) < 3:
            continue
        for r in rows:
            if len(r) < 3 or not r[0].startswith("SPEC"):
                continue
            for cell in (r[1], r[2]):
                if re.search(r"\.(sh|py)\b", cell):
                    continue
                for n in re.findall(r"`([A-Za-z0-9_]+)`", cell):
                    named += 1
                    if n not in registered:
                        errs.append(f"TRACE: test {n} ({r[0]}) is not registered in {a.tests}")
            m = re.match(r"SPEC §6 (T-\d+)\b", r[0])
            if m:
                pos[m.group(1)] = pos.get(m.group(1), 0) + len(re.findall(r"`[^`]+`", r[1]))
                neg[m.group(1)] = neg.get(m.group(1), 0) + len(re.findall(r"`[^`]+`", r[2]))
    for tid in tids:
        if tid not in pos:
            errs.append(f"TRACE: {tid} has no test row")
            continue
        if not pos[tid]:
            errs.append(f"TRACE: {tid} has no positive test")
        if not neg[tid]:
            errs.append(f"TRACE: {tid} has no negative test")
    # (B2 Task 4) format-document rules: every rule has a TRACE row with registered positive and negative tests
    rule_summary = []
    for spec_arg in a.rules:
        parts = spec_arg.rsplit(":", 2)
        if len(parts) != 3 or not re.match(r"^[A-Z]+$", parts[1]):
            errs.append(f"--rules: '{spec_arg}' is not DOC:PREFIX:TESTDIR"); continue
        doc, pfx, tdir = parts
        if not os.path.isfile(doc) or not os.path.isdir(tdir):
            errs.append(f"--rules: {doc} or {tdir} does not exist"); continue
        stem = os.path.splitext(os.path.basename(doc))[0]
        defined = sorted(set(re.findall(rf"\*\*({pfx}-\d+)\*\*", open(doc, encoding="utf-8").read())),
                         key=lambda x: int(x.split("-")[1]))
        if not defined:
            errs.append(f"--rules: {doc} defines no rule **{pfx}-n**"); continue
        reg = registered_in(tdir)
        rpos, rneg, rnamed = {}, {}, 0
        for head, rows in tables(trace):
            if not head or head[0] != "requirement" or len(head) < 3:
                continue
            for r in rows:
                m = re.match(rf"{re.escape(stem)} ({pfx}-\d+)\b", r[0]) if len(r) >= 3 else None
                if not m:
                    continue
                rid = m.group(1)
                if rid not in defined:
                    errs.append(f"TRACE: row '{r[0]}' names {rid}, which {stem} does not define"); continue
                for cell in (r[1], r[2]):
                    for n in re.findall(r"`([A-Za-z0-9_]+)`", cell):
                        rnamed += 1
                        if n not in reg:
                            errs.append(f"TRACE: test {n} ({r[0]}) is not registered in {tdir}")
                rpos[rid] = rpos.get(rid, 0) + len(re.findall(r"`[^`]+`", r[1]))
                rneg[rid] = rneg.get(rid, 0) + len(re.findall(r"`[^`]+`", r[2]))
        for rid in defined:
            if rid not in rpos:
                errs.append(f"TRACE: {stem} {rid} has no test row"); continue
            if not rpos[rid]:
                errs.append(f"TRACE: {stem} {rid} has no positive test")
            if not rneg[rid]:
                errs.append(f"TRACE: {stem} {rid} has no negative test")
        rule_summary.append(f"{len(defined)} {stem} rules with positive and negative tests ({rnamed} named, registered)")
    if errs:
        print("\n".join(errs))
        return 1
    print(f"OK: {len(prow)} plan §6.3 rows mapped, {nt} T-rows with plan_ref, 13 invariants classified, "
          f"{len(tids)} T-rows with positive and negative tests, {named} named C tests registered"
          + "".join(f"; {x}" for x in rule_summary))
    return 0


if __name__ == "__main__":
    sys.exit(main())
