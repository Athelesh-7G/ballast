#!/usr/bin/env python3
"""B2 Task 4 (part 1) and Task 6 (part 2): differential check of the C manifest parser against
scripts/lib/manifest_check.py (docs/MANIFEST_FORMAT.md §9, §10).

Usage: scripts/manifest-differential.py [--mfcheck PATH] [--extra-corpus DIR]
  Inputs: (1) the 9 templates of config/manifests/, (2) the hand-written negatives below, (3) the systematic mutation
  set of docs/MANIFEST_FORMAT.md §10 (generated here; its per-template counts are asserted against the table in that
  document), and (4) only with --extra-corpus: every *.hex file in DIR (hex text, whitespace ignored, '#' comment lines
  allowed), decoded to raw manifest bytes. Every input goes to the C parser (one `mfcheck batch` process) and to
  manifest_check.check_template (this one Python process).
  Exit 0 iff: the counts match the document; every template is accepted by both; every hand-written negative is
  rejected by C; no input is accepted by C and rejected by Python; and every input rejected by C but accepted by Python
  falls into a row P-D1 ... P-D12 of §9. The report (markdown tables) goes to stdout. manifest_check.py is not edited.
"""
import json, os, re, subprocess, sys
from collections import Counter, defaultdict

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
sys.path.insert(0, os.path.join(REPO, "scripts", "lib"))
import manifest_check  # noqa: E402

TDIR = os.path.join(REPO, "config", "manifests")
DOC = os.path.join(REPO, "docs", "MANIFEST_FORMAT.md")
STR_MAX = 127

# §9 rows: the C error codes whose C-reject / Python-accept disagreement each row explains
ROW_OF_CODE = {
    "MF_E_DUP_KEY": "P-D1", "MF_E_NON_ASCII": "P-D2", "MF_E_ESCAPE": "P-D3", "MF_E_STR_LONG": "P-D4",
    "MF_E_TOO_LONG": "P-D5", "MF_E_TYPE": "P-D6", "MF_E_DEPTH": "P-D6", "MF_E_RANGE": "P-D7",
    "MF_E_NUM_RANGE": "P-D7", "MF_E_NUM": "P-D8", "MF_E_LITERAL": "P-D8", "MF_E_RECHECK": "P-D9",
    "MF_E_EMPTY_STR": "P-D10", "MF_E_PATH": "P-D11", "MF_E_ARRAY_LONG": "P-D12",
}
ROW_TEXT = {
    "P-D1": "duplicate key", "P-D2": "non-ASCII text", "P-D3": "escape sequence", "P-D4": "string over 127 bytes",
    "P-D5": "input over 4096 bytes", "P-D6": "type of an unchecked field", "P-D7": "range of an unchecked number",
    "P-D8": "number form or literal", "P-D9": "precondition_recheck contents", "P-D10": "empty string",
    "P-D11": "path without '/'", "P-D12": "array over 4 elements",
}
DECISION = "C stricter, fail closed; plan silent or plan wins (§9); no proposal"


def py_check(data, allowed):
    """(accepted, classes): manifest_check.check_template on the bytes decoded as UTF-8."""
    try:
        d = json.loads(data.decode("utf-8"))
    except UnicodeDecodeError:
        return False, {"ENCODING"}
    except ValueError:
        return False, {"SYNTAX"}
    try:
        errs = manifest_check.check_template(d, allowed)
    except Exception as e:  # a checker crash is a reject (the CLI exits non-zero), reported as its own class
        return False, {f"EXCEPTION:{type(e).__name__}"}
    return (not errs), {py_class(e) for e in errs}


def py_class(msg):
    m = msg.lower()
    if "unknown field" in m or "missing field" in m:
        return "KEY"
    if "not an object" in m or "must be a list" in m:
        return "TYPE"
    if "cpu_affinity" in m or "cpu in" in m or "repeated cpu" in m:
        return "CPU"
    if "priority_cap" in m:
        return "CAP"
    if "security_context" in m:
        return "RUN_AS"
    if "migrat" in m or "release" in m:
        return "MIGRATION"
    if "vehicle_mode" in m:
        return "MODE"
    if "package" in m:
        return "PACKAGE"
    return "OTHER"


def structural(t):
    """§10 S1 ... S9, in order"""
    i = t.index(b"{") + 1
    def rep(old, new):
        assert old in t, old
        return t.replace(old, new, 1)
    m = re.search(rb'"image_ref": "([^"]*)"', t)
    s5 = t[:m.start(1)] + b"a" * (STR_MAX + 1) + t[m.end(1):]
    m = re.search(rb'"service": "', t)
    s7 = t[:m.end()] + b"\xff" + t[m.end() + 1:]
    return [
        ("S1-duplicate-key", t[:i] + b'"update_id": "dup", ' + t[i:]),
        ("S2-unknown-key", t[:i] + b'"zz_unknown": 1, ' + t[i:]),
        ("S3-nesting", rep(b'"run_as_user": 10', b'"run_as_user": {"a": {"b": 10}}')),
        ("S4-number-range", rep(b'"priority_cap": 60', b'"priority_cap": 4294967296')),
        ("S5-string-length", s5),
        ("S6-nul", t[:i] + b"\x00" + t[i:]),
        ("S7-invalid-utf8", s7),
        ("S8-trailing", t + b"x"),
        ("S9-empty", b""),
    ]


def mutations(t):
    n = len(t)
    out = []
    for k in range(n):
        out.append((f"del@{k}", t[:k] + t[k + 1:]))
    for k in range(n):
        out.append((f"flip@{k}", t[:k] + bytes([t[k] ^ 1]) + t[k + 1:]))
    for k in range(n):
        out.append((f"trunc@{k}", t[:k]))
    out.extend(structural(t))
    return out


def negatives(base):
    """hand-written negatives (each rejected by C); derived from telematics-1.5.0.json"""
    def r(old, new):
        assert old in base, old
        return base.replace(old, new, 1)
    big = base + b" " * (4097 - len(base))
    five = b'["START", "PROMOTE", "START", "PROMOTE", "START"]'
    return [
        ("N01-dup-key", r(b'{\n  "update_id"', b'{\n  "service": "x", "update_id"')),
        ("N02-non-ascii-service", r(b'"telematics-agent"', '"télematics-agent"'.encode())),
        ("N03-escape", r(b'"telematics-agent"', b'"telematics\\u002dagent"')),
        ("N04-long-service", r(b'"telematics-agent"', b'"' + b"s" * 128 + b'"')),
        ("N05-too-long", big),
        ("N06-service-number", r(b'"telematics-agent"', b"5")),
        ("N07-window-string", r(b'"window_ms": 1000', b'"window_ms": "1000"')),
        ("N08-readiness-zero", r(b'"readiness_timeout_s": 30', b'"readiness_timeout_s": 0')),
        ("N09-port-70000", r(b'"port": 18080', b'"port": 70000')),
        ("N10-window-2^32", r(b'"window_ms": 1000', b'"window_ms": 4294967296')),
        ("N11-window-negative", r(b'"window_ms": 1000', b'"window_ms": -1')),
        ("N12-window-fraction", r(b'"window_ms": 1000', b'"window_ms": 1.5')),
        ("N13-service-true", r(b'"telematics-agent"', b"true")),
        ("N14-window-NaN", r(b'"window_ms": 1000', b'"window_ms": NaN')),
        ("N15-recheck-unknown", r(b'"START",\n      "PROMOTE"', b'"STOP"')),
        ("N16-recheck-not-list", re.sub(rb'"precondition_recheck": \[[^\]]*\]', b'"precondition_recheck": "START"',
                                        base, count=1)),
        ("N17-empty-service", r(b'"telematics-agent"', b'""')),
        ("N18-relative-path", r(b'"/health"', b'"health"')),
        ("N19-recheck-five", re.sub(rb'"precondition_recheck": \[[^\]]*\]', b'"precondition_recheck": ' + five,
                                    base, count=1)),
        ("N20-cap-61", r(b'"priority_cap": 60', b'"priority_cap": 61')),
        ("N21-cpu-two", re.sub(rb'"cpu_affinity": \[[^\]]*\]', b'"cpu_affinity": [1, 3]', base, count=1)),
        ("N22-cpu-forbidden", re.sub(rb'"cpu_affinity": \[[^\]]*\]', b'"cpu_affinity": [2]', base, count=1)),
        ("N23-root", r(b'"run_as_user": 10', b'"run_as_user": 0')),
        ("N24-mode-lowercase", r(b'"DRIVE"', b'"drive"')),
        ("N25-missing-service", r(b'\n  "service": "telematics-agent",', b"")),
        ("N26-unknown-key", r(b'{\n  "update_id"', b'{\n  "extra": 1, "update_id"')),
        ("N27-package-mixed", r(b'"@PACKAGE_FILE@"', b'"telematics-agent-150.tar"')),
        ("N28-migration-both-modes", r(b'"to": "1.5.0"', b'"to": "2.0.0"')),
        ("N29-top-level-array", b"[" + base + b"]"),
        ("N30-trailing", base + b"}"),
        ("N31-empty", b""),
        ("N32-nul", r(b'"telematics-agent"', b'"telematics\x00agent"')),
        ("N33-invalid-utf8", r(b'"telematics-agent"', b'"telematics\xc3agent"')),
        ("N34-service-object", r(b'"telematics-agent"', b'{"a": 1}')),
        ("N35-tab-in-string", r(b'"telematics-agent"', b'"telematics\tagent"')),
    ]


def doc_counts():
    rows = {}
    for line in open(DOC, encoding="utf-8"):
        m = re.match(r"\| `(telematics-[^`]+\.json)` \| (\d+) \| (\d+) \| (\d+) \| (\d+) \| 9 \| (\d+) \|", line)
        if m:
            rows[m.group(1)] = (int(m.group(2)), int(m.group(6)))
    return rows


def run_c(tool, mask, inputs):
    payload = "".join(data.hex() + "\n" for _, _, data in inputs)
    r = subprocess.run([tool, "batch", "--cpus", hex(mask)], input=payload, capture_output=True, text=True)
    if r.returncode != 0:
        raise SystemExit(f"FAIL mfcheck batch exited {r.returncode}: {r.stderr.strip()}")
    lines = r.stdout.splitlines()
    if len(lines) != len(inputs):
        raise SystemExit(f"FAIL mfcheck returned {len(lines)} results for {len(inputs)} inputs")
    out = []
    for ln in lines:
        code, name, cls, off = ln.split()
        out.append((int(code), name, cls, int(off)))
    return out


def read_corpus(d):
    items = []
    for f in sorted(os.listdir(d)):
        if not f.endswith(".hex"):
            continue
        txt = "".join(l.split("#", 1)[0] for l in open(os.path.join(d, f), encoding="ascii"))
        items.append((f, bytes.fromhex("".join(txt.split()))))
    return items


def main(argv):
    tool = os.path.join(REPO, "build", "host", "parse", "mfcheck")
    extra = None
    a = argv[1:]
    while a:
        if a[0] == "--mfcheck" and len(a) > 1:
            tool, a = a[1], a[2:]
        elif a[0] == "--extra-corpus" and len(a) > 1:
            extra, a = a[1], a[2:]
        else:
            print(__doc__, file=sys.stderr)
            return 2
    allowed = manifest_check.allowed_cpus()
    mask = sum(1 << c for c in allowed)
    names = sorted(f for f in os.listdir(TDIR) if f.endswith(".json"))
    if len(names) != 9:
        print(f"FAIL expected 9 templates, found {len(names)}")
        return 1
    want = doc_counts()
    inputs = []  # (set, label, bytes)
    fails = []
    print("# manifest differential: C parser (mfcheck) vs scripts/lib/manifest_check.py")
    print(f"allowed candidate CPUs {sorted(allowed)} (config/functions.json) -> mask {hex(mask)}\n")
    print("| Template | bytes | mutations generated | documented (§10) |\n|---|---|---|---|")
    total = 0
    for name in names:
        t = open(os.path.join(TDIR, name), "rb").read()
        inputs.append(("template", name, t))
        muts = mutations(t)
        total += len(muts)
        doc = want.get(name)
        print(f"| `{name}` | {len(t)} | {len(muts)} | {doc[1] if doc else 'MISSING'} |")
        if not doc or doc != (len(t), len(muts)) or len(muts) != 3 * len(t) + 9:
            fails.append(f"count mismatch for {name}: generated {len(muts)} (n={len(t)}), document {doc}")
        inputs.extend(("mutation", f"{name}:{lbl}", data) for lbl, data in muts)
    print(f"| **all** | | **{total}** | **{sum(v[1] for v in want.values())}** |\n")
    base = open(os.path.join(TDIR, "telematics-1.5.0.json"), "rb").read()
    negs = negatives(base)
    inputs.extend(("negative", lbl, data) for lbl, data in negs)
    if extra:
        corp = read_corpus(extra)
        inputs.extend(("corpus", lbl, data) for lbl, data in corp)
        print(f"extra corpus {os.path.relpath(extra, REPO)}: {len(corp)} inputs\n")
    if fails:
        print("\n".join("FAIL " + f for f in fails))
        return 1

    cres = run_c(tool, mask, inputs)
    tally = Counter()
    by_set = defaultdict(Counter)
    disagree = defaultdict(list)   # row -> labels (C reject, Python accept)
    unexplained = []               # C reject, Python accept, no row
    c_acc_py_rej = []              # must be empty
    cls_pairs = Counter()          # (C class, Python classes) for reject/reject
    for (kind, lbl, data), (code, cname, ccls, off) in zip(inputs, cres):
        pacc, pcls = py_check(data, allowed)
        cacc = code == 0
        key = ("C accept" if cacc else "C reject") + " / " + ("Py accept" if pacc else "Py reject")
        tally[key] += 1
        by_set[kind][key] += 1
        if kind == "template" and not (cacc and pacc):
            fails.append(f"template {lbl} not accepted by both (C {cname}@{off}, Python {sorted(pcls)})")
        if kind == "negative" and cacc:
            fails.append(f"hand-written negative {lbl} accepted by C")
        if cacc and not pacc:
            c_acc_py_rej.append((kind, lbl, sorted(pcls)))
        elif not cacc and pacc:
            row = ROW_OF_CODE.get(cname)
            (disagree[row].append((kind, lbl, cname, off)) if row else unexplained.append((kind, lbl, cname, off)))
        elif not cacc and not pacc:
            cmp = ccls if ccls != "RANGE" else "CAP"  # C RANGE on priority_cap is Python's CAP class
            cls_pairs[(ccls, ",".join(sorted(pcls)), "same" if (ccls in pcls or cmp in pcls) else "differs")] += 1

    print("## Accept / reject by input set\n")
    sets = ["template", "negative", "mutation"] + (["corpus"] if extra else [])
    keys = ["C accept / Py accept", "C reject / Py reject", "C reject / Py accept", "C accept / Py reject"]
    print("| Set | " + " | ".join(keys) + " | total |\n|---|" + "---|" * (len(keys) + 1))
    for s in sets:
        print(f"| {s} | " + " | ".join(str(by_set[s][k]) for k in keys) + f" | {sum(by_set[s].values())} |")
    print("| **all** | " + " | ".join(str(tally[k]) for k in keys) + f" | {sum(tally.values())} |\n")

    print("## Disagreements: C rejects, Python accepts (each must fall into a §9 row)\n")
    print("| Row | Class (§9) | C codes | Count | Examples | Decision |\n|---|---|---|---|---|---|")
    for row in sorted(disagree, key=lambda r: int(r.split("D")[1])):
        items = disagree[row]
        codes = ",".join(sorted({c for _, _, c, _ in items}))
        ex = "; ".join(f"{l} ({c}@{o})" for _, l, c, o in items[:2])
        print(f"| {row} | {ROW_TEXT[row]} | {codes} | {len(items)} | {ex} | {DECISION} |")
    if not disagree:
        print("| - | none | | 0 | | |")
    print(f"\nUnexplained C-reject / Python-accept inputs: {len(unexplained)}")
    for k, l, c, o in unexplained[:20]:
        print(f"  UNEXPLAINED {k} {l}: C {c}@{o}")
    print(f"C-accept / Python-reject inputs (must be 0): {len(c_acc_py_rej)}")
    for k, l, p in c_acc_py_rej[:20]:
        print(f"  C-ACCEPT {k} {l}: Python {p}")

    print("\n## Both reject: C class vs Python classes (informational: C reports the first error in byte order,"
          " Python every violation)\n")
    print("| C class | Python classes | agreement | count |\n|---|---|---|---|")
    for (cc, pc, ag), n in sorted(cls_pairs.items(), key=lambda kv: (-kv[1], kv[0])):
        print(f"| {cc} | {pc} | {ag} | {n} |")

    if unexplained:
        fails.append(f"{len(unexplained)} C-reject/Python-accept inputs outside §9")
    if c_acc_py_rej:
        fails.append(f"{len(c_acc_py_rej)} inputs accepted by C and rejected by Python")
    if fails:
        print("\n" + "\n".join("FAIL " + f for f in fails))
        print("# manifest-differential: FAIL")
        return 1
    print(f"\n# manifest-differential: PASS ({sum(tally.values())} inputs)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
