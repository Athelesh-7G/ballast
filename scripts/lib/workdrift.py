"""scripts/lib/workdrift.py: A8f Task 2.2 pure logic (no I/O). Work part per lka_steer cycle = compute_us -
(ts_us - release_us), the definition of scripts/analyze-harness.py (injected rows excluded). Per run: rows in cycle
order cut into thirds (first = rows [0, n//3), last = rows [n - n//3, n)); nearest-rank p50/p99 of each; relative
drift of p50 = (last - first) / first."""
import math


def nearest_rank(v, p):
    k = max(1, math.ceil(p / 100.0 * len(v)))
    return v[k - 1]


def work_parts(rows):
    rs = sorted((r for r in rows if r.get("injected", "0") == "0"), key=lambda r: int(r["cycle"]))
    return [int(r["compute_us"]) - (int(r["ts_us"]) - int(r["release_us"])) for r in rs]


def drift(rows):
    w = work_parts(rows)
    t = len(w) // 3
    if t < 1:
        raise ValueError("need at least 3 rows")
    a, b = sorted(w[:t]), sorted(w[len(w) - t:])
    f = {"p50": nearest_rank(a, 50), "p99": nearest_rank(a, 99)}
    l = {"p50": nearest_rank(b, 50), "p99": nearest_rank(b, 99)}
    return {"n": len(w), "n_first": len(a), "n_last": len(b), "first": f, "last": l,
            "all": {"p50": nearest_rank(sorted(w), 50), "p99": nearest_rank(sorted(w), 99)}, "drift_p50_rel": (l["p50"] - f["p50"]) / f["p50"]}


def summarize(per_run, threshold):
    mx = max(per_run, key=lambda k: abs(per_run[k]["drift_p50_rel"]))
    return {"threshold_rel": threshold, "max_abs_drift_p50_rel": abs(per_run[mx]["drift_p50_rel"]), "max_run": mx,
            "runs_above_threshold": sorted(k for k, d in per_run.items() if abs(d["drift_p50_rel"]) > threshold)}
