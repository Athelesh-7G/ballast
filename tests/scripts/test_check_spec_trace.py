#!/usr/bin/env python3
"""Tests of scripts/check-spec-trace.py (B1 Task 2 self-review): the SPEC/TRACE consistency checker.
It must fail when a SPEC transition row (T-id) has no plan_ref, when a plan §6.3 row has no T-id in the TRACE
mapping (or the mapping's From cell differs from the plan's), when the mapping names a T-id that the SPEC does not
define, when the mapping has a row for a plan row that does not exist, and when an invariant BI-1..BI-13 is
unclassified, classified with an unknown class, or classified differently in SPEC and TRACE. A consistent fixture
passes; the real repository files are checked by the last case."""
import os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, "../../scripts/check-spec-trace.py")
REPO = os.path.join(HERE, "../..")
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


PLAN = """# plan
### 6.3 Transition rules (core)

| From | Event / condition | To | Action |
|---|---|---|---|
| IDLE | `start(manifest)` parses | CHECK | journal |
| CHECK | any check fails | REJECTED (terminal) | nothing staged |
| ROLLBACK | cannot restore | ATTENTION | fail closed |

`core` is a pure function.

### 6.4 Rollback
"""

SPEC = """# SPEC
## 6. Transition table

| T-id | From | Guard (event / condition) | Actions in emission order | To | plan_ref |
|---|---|---|---|---|---|
| T-01 | IDLE | start valid | J DECISION | CHECK | §6.3 P63-01 "start(manifest) parses" |
| T-02 | CHECK | check fails | J DECISION | REJECTED | §6.3 P63-02 "any check fails" |
| T-03 | ROLLBACK | resolved, not ok | J DECISION | ATTENTION | §6.3 P63-03 "cannot restore" |

## 13. Invariants

| BI | classification | predicate |
|---|---|---|
""" + "".join(f"| BI-{i} | {'CORE-EXECUTABLE' if i % 2 else 'EXTERNAL'} | p |\n" for i in range(1, 14))

TRACE = """# TRACE
## B1 plan §6.3 row → T-id

| plan row | From | Event / condition | T-ids |
|---|---|---|---|
| P63-01 | IDLE | `start(manifest)` parses | T-01 |
| P63-02 | CHECK | any check fails | T-02 |
| P63-03 | ROLLBACK | cannot restore | T-03 |

## B1 BI-n → classification

| BI | classification | where |
|---|---|---|
""" + "".join(f"| BI-{i} | {'CORE-EXECUTABLE' if i % 2 else 'EXTERNAL'} | w |\n" for i in range(1, 14))


def run(plan, spec, trace):
    with tempfile.TemporaryDirectory() as d:
        paths = []
        for name, text in (("plan.md", plan), ("spec.md", spec), ("trace.md", trace)):
            p = os.path.join(d, name); open(p, "w").write(text); paths.append(p)
        r = subprocess.run([sys.executable, TOOL, "--plan", paths[0], "--spec", paths[1], "--trace", paths[2]],
                           capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr


rc, out = run(PLAN, SPEC, TRACE)
check("consistent_fixture_passes", rc == 0 and "OK" in out)
rc, out = run(PLAN, SPEC.replace('§6.3 P63-02 "any check fails" |', ' |'), TRACE)
check("t_row_without_plan_ref_fails", rc == 1 and "T-02" in out and "plan_ref" in out)
rc, out = run(PLAN, SPEC, TRACE.replace("| P63-02 | CHECK | any check fails | T-02 |\n", ""))
check("plan_row_without_t_id_fails", rc == 1 and "P63-02" in out)
rc, out = run(PLAN, SPEC, TRACE.replace("| P63-02 | CHECK | any check fails | T-02 |", "| P63-02 | CHECK | any check fails |  |"))
check("plan_row_with_empty_t_ids_fails", rc == 1 and "P63-02" in out)
rc, out = run(PLAN, SPEC, TRACE.replace("| P63-03 | ROLLBACK |", "| P63-03 | WATCH |"))
check("from_cell_mismatch_fails", rc == 1 and "P63-03" in out)
rc, out = run(PLAN, SPEC, TRACE.replace("| T-03 |\n", "| T-03, T-99 |\n"))
check("unknown_t_id_in_mapping_fails", rc == 1 and "T-99" in out)
rc, out = run(PLAN, SPEC, TRACE.replace("| P63-03 | ROLLBACK | cannot restore | T-03 |\n",
                                         "| P63-03 | ROLLBACK | cannot restore | T-03 |\n| P63-04 | X | y | T-01 |\n"))
check("mapping_row_for_missing_plan_row_fails", rc == 1 and "P63-04" in out)
rc, out = run(PLAN, SPEC, TRACE.replace("| BI-7 | CORE-EXECUTABLE | w |\n", ""))
check("bi_missing_in_trace_fails", rc == 1 and "BI-7" in out)
rc, out = run(PLAN, SPEC.replace("| BI-12 | EXTERNAL | p |", "| BI-12 |  | p |"), TRACE)
check("bi_unclassified_in_spec_fails", rc == 1 and "BI-12" in out)
rc, out = run(PLAN, SPEC.replace("| BI-5 | CORE-EXECUTABLE |", "| BI-5 | MAYBE |"), TRACE.replace("| BI-5 | CORE-EXECUTABLE |", "| BI-5 | MAYBE |"))
check("bi_unknown_class_fails", rc == 1 and "BI-5" in out)
rc, out = run(PLAN, SPEC.replace("| BI-9 | CORE-EXECUTABLE |", "| BI-9 | SPECIFIED-LATER |"), TRACE)
check("bi_class_differs_spec_trace_fails", rc == 1 and "BI-9" in out)
rc, out = run(PLAN.replace("| CHECK | any check fails | REJECTED (terminal) | nothing staged |\n", ""), SPEC, TRACE)
check("plan_with_fewer_rows_detected", rc == 1)
rc, out = run(PLAN, SPEC.replace("| T-03 | ROLLBACK |", "| T-01 | X | dup | a | Y | §6.3 |\n| T-03 | ROLLBACK |"), TRACE)
check("duplicate_t_id_fails", rc == 1 and "T-01" in out)
r = subprocess.run([sys.executable, TOOL], capture_output=True, text=True, cwd=REPO)
check("repository_files_pass", r.returncode == 0)
print(f"tests/scripts/test_check_spec_trace.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
