#!/usr/bin/env python3
"""A8c Task 4: identify QEMU vCPU threads from schedstat run_time deltas (pure logic; tests in tests/scripts/test_vcpumap.py).

A trial = one guest spinner pinned to guest CPU k for S ns; deltas_ns = run_time growth of every QEMU TID over the trial.
The TID whose run_time grew by at least 80 % of S is guest CPU k's vCPU thread; more than one such TID is ambiguous.
The mapping is accepted only if every k in 0..3 has the required repeats, each identifies one TID, repeats agree, and
the four TIDs are distinct.
"""
FRACTION = 0.8


def parse_schedstat(text):
    try:
        a = text.split()
        return int(a[0]), int(a[1]), int(a[2])
    except (IndexError, ValueError):
        return None


def identify(trial, spin_ns, fraction=FRACTION):
    hits = [tid for tid, d in trial["deltas_ns"].items() if d * 1.0 >= fraction * spin_ns]
    if len(hits) == 1:
        return hits[0], "ok"
    return None, ("none" if not hits else "ambiguous")


def mapping(trials, spin_ns, cpus=(0, 1, 2, 3), repeats=2, fraction=FRACTION):
    per = {k: [] for k in cpus}
    for t in trials:
        per.setdefault(t["k"], []).append(identify(t, spin_ns, fraction))
    out = {"status": "ok", "map": {}, "per_trial": {str(k): [list(x) for x in v] for k, v in per.items()}}
    for k in cpus:
        if len(per[k]) < repeats:
            out["status"] = "incomplete"
            return out
    for k in cpus:
        if any(s != "ok" for _, s in per[k]):
            out["status"] = "ambiguous"
            return out
    for k in cpus:
        if len({tid for tid, _ in per[k]}) != 1:
            out["status"] = "inconsistent"
            return out
        out["map"][str(k)] = per[k][0][0]
    if len(set(out["map"].values())) != len(cpus):
        out["status"] = "not_one_to_one"
    return out
