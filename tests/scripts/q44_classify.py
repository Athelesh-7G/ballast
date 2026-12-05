#!/usr/bin/env python3
"""tests/scripts/q44_classify.py: classify every P-1 failure (PROMPT 19-C/19-D step S1, SPEC_QUESTIONS Q-44, Q-46).

    python3 tests/scripts/q44_classify.py [--seeds A..B] [--list]      (run from the repository root)

Builds tests/scripts/q44_p1_dump.c (test_props.c included unchanged, so the runs are exactly those of test_props:
the plain and adversarial campaigns and the named scenarios, both policies), writes the full trace of every P-1
failing run into a new directory under build/host/q44/, and assigns each failing run one class:

Classes (PROMPT 19-D, Q-44/Q-46 decided):
  A  the only discrepancy is an UNCONFIRMED item: a shortfall item whose result is `timeout` or `error` (an out=2
     completion carries no observation, SPEC 5.3; its backend/running fields are filler and are not read), including
     an item whose confirming completion arrived LATE, i.e. after the core journaled that action's timeout DONE or
     after the terminal record (discarded by SPEC 12.3 rows 4/6, correct fail-closed behaviour, Q-46);
  B  an item reported CONFIRMED is contradicted by the world: route `restored` (out=1 backend=PREV) while the world's
     authoritative backend is not PREV; stop `graceful_done`/`done` (out=1 running=0) while the candidate runs; a
     `mismatch` shortfall (an observation of the leftover) while the world has no such leftover (always B);
  C  a real leftover (world backend not PREV, or candidate running) with no shortfall item (route or stop
     `not_needed`);
  D  a completion with an observation (out=1) for that action delivered IN TIME (before the DONE that resolved the
     action and before the terminal record) that the core did not use and that is not a duplicate (a repeat of the
     values of the completion the core used, SPEC 12.3 row 7, whether or not its NOTE was written or suppressed by the
     NOTE cap); or anything unexplained (another invariant failed, an internal simulator error, a NULL-call violation,
     no terminal record, no disagreeing item).
Only action completions count as confirmations (Q-44 decision). INFORMATIONAL only (no class, no stop): runs in which a
state-bearing sample reporting the true state of a disputed UNCONFIRMED item (route_confirmed a=1 b=1 for the route,
candidate_alive a=2 NOT_RUNNING for the stop) was delivered after the rollback entry and before the terminal record.

The world is rebuilt from the trace's `W` lines (backend=, candidate_running=) up to each `I <step> BI-11 FAIL` line;
the terminal statuses come from the `DECISION terminal` record. Prints one line per failing run (--list) and the
class table. Evidence class E-H (host simulator, simulated clock); exit 0 when the classification ran (whatever the
classes), 1 on a tool error.
"""
import argparse
import glob
import os
import re
import subprocess
import sys
import tempfile

CFLAGS = ["-std=c11", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-Wshadow", "-Wconversion", "-O2",
          "-Wno-unused-function", "-Wno-unused-variable"]  # test_props.c's test cases are unused in the dump tool
INC = ["-Icore/include", "-Icore/tests", "-Iparse/include", "-Isim/include"]
TOOL = "build/host/q44/q44_p1_dump"
ORDER = "DBCA"  # the worst class of a run wins


def build():
    os.makedirs("build/host/q44", exist_ok=True)
    srcs = ["tests/scripts/q44_p1_dump.c", "core/tests/th.c"]
    for d in ("sim/src", "parse/src", "core/src"):
        srcs += sorted(glob.glob(d + "/*.c"))
    subprocess.run(["gcc"] + CFLAGS + INC + ["-o", TOOL] + srcs, check=True)


def classify(path):
    """returns (class, reason, header fields, the seed-7-style minimal summary)"""
    lines = open(path).read().splitlines()
    hdr = lines[0]
    h = dict(kv.split("=", 1) for kv in hdr[len("# run "):].split() if "=" in kv)
    h.update({"_term": "-", "_term_step": None, "_first": None, "_unused": {"route": [], "stop": []}, "_info_run": 0})
    inv = {m.group(1): int(m.group(2)) for m in (re.match(r"# inv (BI-\d+) pass=\d+ fail=(\d+)", x) for x in lines) if m}
    others = [k for k, v in inv.items() if v and k != "BI-11"]
    if h.get("err") != "SIM_OK" or h.get("null_bad") != "0" or others:
        return "D", "err=%s null_bad=%s other invariant failures=%s" % (h.get("err"), h.get("null_bad"), others), h
    term = next((x for x in lines if "type=DECISION name=terminal" in x), None)
    if not term:
        return "D", "BI-11 failed without a terminal record", h
    t = dict(kv.split("=", 1) for kv in term.split() if "=" in kv)
    term_step = int(term.split()[1])
    short = {}
    for item in t.get("shortfall", "-").split(","):
        if ":" in item:
            k, c = item.split(":")
            short[k] = c
    # the issued rollback actions (aid -> item) and their completions (delivered / used)
    aid_item = {}
    for x in lines:
        m = re.match(r"AC \d+ \d+ EFF kind=(route_restore|stop_graceful|stop_forced) tx=\d+ aid=(\d+)", x)
        if m:
            aid_item[m.group(2)] = "route" if m.group(1) == "route_restore" else "stop"
    unused_obs = {"route": [], "stop": []}  # in-time observations not used (class D)
    late_obs = {"route": [], "stop": []}    # late observations, discarded per SPEC 12.3 (class A, Q-46)
    step_acs = {}
    cur = None
    for x in lines:
        m = re.match(r"(EV|AC|ST|I) (\d+) ", x)
        if m:
            cur = m.group(2)
            step_acs.setdefault(cur, []).append(x)
    used_vals = {}  # aid -> the values of the completion the core used (SPEC 12.3 row 7: a repeat is a duplicate)
    for x in lines:
        m = re.match(r"EV (\d+) \d+ CMP tx=\d+ aid=(\d+) kind=\S+ (out=.*)", x)
        if m and m.group(2) in aid_item:
            acs = step_acs.get(m.group(1), [])
            if any("type=DONE" in a and ("aid=%s " % m.group(2)) in a + " " for a in acs):
                used_vals.setdefault(m.group(2), m.group(3))
    for x in lines:
        m = re.match(r"EV (\d+) \d+ CMP tx=\d+ aid=(\d+) kind=\S+ out=(\d+)", x)
        if m and m.group(2) in aid_item and m.group(3) == "1":
            step, aid = m.group(1), m.group(2)
            acs = step_acs.get(step, [])
            used = any("type=DONE" in a and ("aid=%s " % aid) in a + " " for a in acs)
            note = next((re.search(r"name=(\w+)", a).group(1) for a in acs if "type=NOTE" in a and "ref=%s" % aid in a), "")
            dup = note == "duplicate_completion" or used_vals.get(aid) == x.split(" kind=")[1].split(" ", 1)[1]
            if not used and not dup:
                res = [int(a.split()[1]) for a in lines
                       if re.match(r"AC \d+ \d+ J .*type=DONE .*aid=%s " % aid, a + " ")]
                in_time = int(step) < term_step and (not res or int(step) < res[0])
                desc = "step %s %s (%s)" % (step, x.split(" CMP ")[1], note or "no NOTE")
                (unused_obs if in_time else late_obs)[aid_item[aid]].append(desc)
    # INFORMATIONAL: state-bearing samples between the rollback entry and the terminal record
    rb = next((int(x.split()[1]) for x in lines if re.match(r"ST \d+ \w+ ROLLBACK$", x)), None)
    info = {"route": 0, "stop": 0}
    for x in lines:
        m = re.match(r"EV (\d+) \d+ SMP sig=(route_confirmed|candidate_alive) fn=- ts=\d+ a=(\d+) b=(\d+)", x)
        if m and rb is not None and rb <= int(m.group(1)) < term_step:
            if m.group(2) == "route_confirmed" and m.group(3) == "1" and m.group(4) == "1":
                info["route"] += 1
            if m.group(2) == "candidate_alive" and m.group(3) == "2":
                info["stop"] += 1
    # world replay up to each BI-11 failure
    backend, running = "PREV", "0"  # the simulator's initial world (sim.c: the previous version serves; no W line)
    worst, why, first = "A", "", None
    for x in lines:
        m = re.match(r"W \d+ backend=(\w+)", x)
        if m:
            backend = m.group(1)
        m = re.match(r"W \d+ candidate_running=(\d)", x)
        if m:
            running = m.group(1)
        m = re.match(r"I (\d+) BI-11 FAIL (\w+)", x)
        if not m:
            continue
        if m.group(2) != "ATTENTION_SHORTFALL_MISMATCH":
            c, r = ("B" if t.get("outcome") == "ROLLED_BACK" else "D"), "BI-11 %s" % m.group(2)
        else:
            route_left = backend != "PREV"
            stop_left = running == "1"
            cls = []
            for item, left, st, okset in (("route", route_left, t.get("route"), ("restored",)),
                                          ("stop", stop_left, t.get("stop"), ("graceful_done", "done"))):
                cause = short.get("route_not_restored" if item == "route" else "candidate_not_stopped")
                reported = cause is not None
                if reported == left:
                    continue  # agrees with the world
                if not left and reported and cause == "mismatch":
                    cls.append(("B", "%s mismatch reported (observed leftover) but world has none" % item))
                elif left and st in okset:
                    cls.append(("B", "%s %s confirmed but world has the leftover" % (item, st)))
                elif left and st == "not_needed":
                    cls.append(("C", "%s leftover in the world, item not_needed (not reported)" % item))
                elif not left and reported and cause in ("timeout", "error"):
                    if unused_obs[item]:
                        cls.append(("D", "%s:%s but an in-time observation was delivered and not used: %s"
                                    % (item, cause, "; ".join(unused_obs[item][:2]))))
                    else:
                        cls.append(("A", "%s:%s UNCONFIRMED%s" % (item, cause, ", late completion discarded"
                                                                  if late_obs[item] else
                                                                  ", error completion (out=2, no observation)"
                                                                  if cause == "error" else ", no completion")))
                        if info[item]:
                            h["_info"] = h.get("_info", 0) + 1
                else:
                    cls.append(("D", "%s unexplained: status=%s cause=%s world_left=%s" % (item, st, cause, left)))
            if not cls:
                cls = [("D", "BI-11 failed but no item disagrees")]
            c = min((k for k, _ in cls), key=ORDER.index)
            r = "; ".join(v for k, v in cls if k == c)
        if first is None:
            first = (m.group(1), backend, running)
        if ORDER.index(c) < ORDER.index(worst) or not why:
            if ORDER.index(c) <= ORDER.index(worst):
                worst, why = c, r
    h["_term"] = term.split("type=DECISION ")[1]
    h["_term_step"] = term_step
    h["_first"] = first
    h["_unused"] = unused_obs
    h["_info_run"] = 1 if h.get("_info") else 0
    return worst, why, h


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seeds", default="1..2000")
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    if not re.fullmatch(r"\d+\.\.\d+", a.seeds):
        sys.exit("bad --seeds")
    build()
    out = tempfile.mkdtemp(prefix="dump-", dir="build/host/q44")
    r = subprocess.run([TOOL, a.seeds, out], check=True, capture_output=True, text=True)
    print(r.stdout.strip())
    print("# q44-classify: seeds %s, both policies; traces in %s (ignored by git); E-H, simulated clock" % (a.seeds, os.path.relpath(out)))
    rows = {k: [] for k in "ABCD"}
    for p in sorted(glob.glob(out + "/*.trace")):
        c, why, h = classify(p)
        rows[c].append((h, why))
        if a.list:
            print("run %s part=%s scenario=%s seed=%s policy=%s adv=%s | first BI-11 FAIL step=%s world backend=%s "
                  "running=%s | %s | class %s: %s" % (os.path.basename(p), h["part"], h["scenario"], h["seed"],
                                                      h["policy"], h["adv"], h["_first"][0] if h["_first"] else "-",
                                                      h["_first"][1] if h["_first"] else "-",
                                                      h["_first"][2] if h["_first"] else "-", h["_term"], c, why))
    print("| class | runs | example (first run of the class) | reason of the example |")
    print("|---|---|---|---|")
    for k in "ABCD":
        ex = rows[k][0] if rows[k] else None
        print("| %s | %d | %s | %s |" % (k, len(rows[k]),
                                         "part=%s scenario=%s seed=%s policy=%s" % (ex[0]["part"], ex[0]["scenario"],
                                                                                    ex[0]["seed"], ex[0]["policy"])
                                         if ex else "-", ex[1] if ex else "-"))
    causes = {}
    for h, why in rows["A"]:
        key = why
        causes[key] = causes.get(key, 0) + 1
    for k, v in sorted(causes.items()):
        print("# class A detail: %s = %d" % (k, v))
    dd = {}
    for h, why in rows["D"]:
        key = re.sub(r": step \d+ .*", "", why)
        dd[key] = dd.get(key, 0) + 1
    for k, v in sorted(dd.items()):
        print("# class D detail: %s = %d" % (k, v))
    allrows = [h for v in rows.values() for h, _ in v]
    print("# informational (no class, no stop): runs with a state-bearing sample (route_confirmed b=PREV / "
          "candidate_alive NOT_RUNNING) delivered after the rollback entry and before the terminal record, reporting "
          "the true state of a disputed UNCONFIRMED item = %d of %d" % (sum(h["_info_run"] for h in allrows), len(allrows)))
    print("# in-time unused confirmations (the class D query: out=1 completion of a rollback action, delivered before "
          "the DONE that resolved it and before the terminal record, not used, not a duplicate): runs=%d items=%d" % (
              sum(1 for h in allrows if h["_unused"]["route"] or h["_unused"]["stop"]),
              sum(len(h["_unused"]["route"]) + len(h["_unused"]["stop"]) for h in allrows)))
    nbad = sum(len(rows[k]) for k in "BCD")
    print("# q44-classify: total=%d A=%d B=%d C=%d D=%d -> %s" % (
        sum(len(v) for v in rows.values()), len(rows["A"]), len(rows["B"]), len(rows["C"]), len(rows["D"]),
        "STOP RULE PASSES (all class A)" if nbad == 0 else "STOP: class B/C/D present"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
