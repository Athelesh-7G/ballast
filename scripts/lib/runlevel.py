"""scripts/lib/runlevel.py: A8f Task 4 pure logic (no I/O). Run-level view of event rates: a per-run table, and a
run-level bootstrap of the pooled rate (resample the RUNS with replacement; pooled rate = sum k / sum n per `per`
wakes) with a percentile interval, next to the exact Poisson interval that treats every event as independent.
Random draws use random.Random(seed).random() only (stable across Python versions); a sha256 of the draws is kept."""
import hashlib
import math
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import exactci  # noqa: E402


def table(runs, per):
    return [{"run": r, "k": k, "n": n, "rate": k / n * per} for r, k, n in runs]


def bootstrap(runs, resamples, seed, conf, per):
    if not runs or resamples < 1 or not 0 < conf < 1:
        raise ValueError("need runs, resamples >= 1, 0 < conf < 1")
    rng = random.Random(seed)
    m = len(runs)
    h = hashlib.sha256()
    vals = []
    for _ in range(resamples):
        idx = [int(rng.random() * m) for _ in range(m)]
        h.update(bytes(idx) if m < 256 else str(idx).encode())
        k = sum(runs[i][1] for i in idx); n = sum(runs[i][2] for i in idx)
        vals.append(k / n * per)
    vals.sort()
    a = (1 - conf) / 2
    lo = vals[max(0, math.floor(a * resamples))]
    hi = vals[min(resamples - 1, math.ceil((1 - a) * resamples) - 1)]
    K = sum(r[1] for r in runs); N = sum(r[2] for r in runs)
    return {"pooled_rate": K / N * per, "k": K, "n": N, "lo": lo, "hi": hi, "resamples": resamples, "seed": seed, "confidence": conf,
            "method": "percentile interval of the pooled rate over run resamples (runs drawn with replacement)", "draws_sha256": h.hexdigest()}


def poisson(k, n, conf, per):
    return exactci.rate_per(k, n, per, 1 - conf)


def wider(a, b):
    """Is interval a strictly wider than interval b?"""
    return (a["hi"] - a["lo"]) > (b["hi"] - b["lo"])


def relation(a, b):
    """a relative to b: 'below' (a.hi < b.lo), 'above' (a.lo > b.hi) or 'overlap' (touching counts as overlap)."""
    if a[1] < b[0]:
        return "below"
    if a[0] > b[1]:
        return "above"
    return "overlap"
