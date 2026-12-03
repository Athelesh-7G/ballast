"""scripts/lib/e2e_stats.py: e2e statistics of actuator_gw rows (A9r Task 2.2; no I/O).

e2e_us = visible_us - release_us (P-A8-1, ACCEPTED). The PRIMARY statistics are over ALL cycles that have an e2e value
(late cycles whose command arrived after the deadline included); fresh-only is a secondary, labelled line; a cycle
whose command was never received (e2e_us -1 or empty in actuator_gw.csv) is counted as "no e2e". Every summary carries
the cycle, late and warning counts (denominators). Percentiles: nearest rank."""
import math


def _nr(v, p):
    return v[max(1, math.ceil(p / 100.0 * len(v))) - 1] if v else None


def _stats(vals):
    v = sorted(vals)
    return {"n": len(v), "p50": _nr(v, 50), "p99": _nr(v, 99), "p99.9": _nr(v, 99.9), "max": v[-1] if v else None}


def _e2e(r):
    s = r.get("e2e_us", "")
    if s in ("", None):
        return None
    try:
        x = int(s)
    except ValueError:
        raise ValueError(f"e2e_us not an integer: {s!r}")
    return None if x < 0 else x


def e2e_summary(rows):
    allv, fresh, no = [], [], 0
    for r in rows:
        x = _e2e(r)
        if x is None:
            no += 1
            continue
        allv.append(x)
        if r["fresh"] == "1":
            fresh.append(x)
    return {"cycles": len(rows), "late": sum(r["late"] == "1" for r in rows), "warn": sum(r["warn"] == "1" for r in rows),
            "no_e2e": no, "all": _stats(allv), "fresh_only": _stats(fresh)}


def pool(runs_rows):
    return e2e_summary([r for rows in runs_rows for r in rows])


def max_over(summary, deadline_us):
    m = summary["all"]["max"]
    return m is not None and m > deadline_us
