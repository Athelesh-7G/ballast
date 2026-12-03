"""scripts/lib/a8e_logic.py: pure logic of the A8e analysis (Prompt 14; pre-registered in docs/VEHICLE_HARNESS.md §15.1).
Standard library only; no I/O. Tests: tests/scripts/test_a8e_logic.py.

WRAP RULE: the lateness series of one run is cut into blocks of `block` consecutive wakes (the last block may be
shorter); a WRAP lies between consecutive blocks whose minima differ by more than `jump` µs; the block in which the
change appears and the block before it are EXCLUDED from every count and from the exposure; each remaining segment
(maximal run of included wakes) uses its own floor = its minimum; EXCESS = lateness - segment floor."""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import exactci  # noqa: E402


def nearest_rank(sorted_vals, p):
    """Nearest-rank percentile of an ascending list (same definition as scripts/analyze-noise.py)."""
    if not sorted_vals:
        return None
    k = max(1, math.ceil(p / 100.0 * len(sorted_vals)))
    return sorted_vals[k - 1]


def block_minima(lat, block=100):
    if block < 1:
        raise ValueError("block must be >= 1")
    return [min(lat[i:i + block]) for i in range(0, len(lat), block)]


def wrap_rule(lat, block=100, jump=500):
    m = block_minima(lat, block)
    wraps = [i for i in range(1, len(m)) if abs(m[i] - m[i - 1]) > jump]
    ex_blocks = sorted({b for i in wraps for b in (i - 1, i)})
    excluded = []
    for b in ex_blocks:
        s, e = b * block, min((b + 1) * block, len(lat))
        if excluded and excluded[-1][1] == s:
            excluded[-1] = (excluded[-1][0], e)
        else:
            excluded.append((s, e))
    segments, pos = [], 0
    for s, e in excluded:
        if s > pos:
            segments.append((pos, s))
        pos = e
    if pos < len(lat):
        segments.append((pos, len(lat)))
    floors = [min(lat[s:e]) for s, e in segments]
    excess = {i: lat[i] - f for (s, e), f in zip(segments, floors) for i in range(s, e)}
    return {"block": block, "jump_us": jump, "block_minima": m, "wraps": wraps, "excluded": excluded,
            "n_excluded": sum(e - s for s, e in excluded), "segments": segments, "floors_us": floors, "excess": excess}


def excess_stats(w, thresholds=(250, 500, 1000)):
    v = sorted(w["excess"].values())
    return {"n": len(v), "above": {str(t): sum(1 for x in v if x > t) for t in thresholds},
            "p50": nearest_rank(v, 50), "p99": nearest_rank(v, 99), "p99.9": nearest_rank(v, 99.9), "max": v[-1] if v else None}


def binom_cdf_ref(k, n, p):
    return exactci.binom_cdf(k, n, p)


def upper_one_sided(k, n, alpha=0.05):
    """One-sided exact (Clopper-Pearson) upper confidence bound on a per-trial probability: the p with
    P(X <= k | n, p) = alpha; for k = 0 this is 1 - alpha**(1/n)."""
    if n < 1 or k < 0 or k > n:
        raise ValueError("need 0 <= k <= n, n >= 1")
    if k == n:
        return 1.0
    if k == 0:
        return 1.0 - alpha ** (1.0 / n)
    return exactci._bisect(lambda p: alpha - exactci.binom_cdf(k, n, p), 0.0, 1.0)


def window_bounds(p, cycles=100, windows=10):
    """Plain arithmetic: P(a window of `cycles` cycles contains >= 1 event) <= 1-(1-p)^cycles, and the chance that at
    least one of `windows` windows does: 1-(1-q)^windows."""
    q = 1.0 - (1.0 - p) ** cycles
    return {"p_cycle": p, "cycles_per_window": cycles, "p_window": q, "windows": windows, "p_false_rollback_10_windows": 1.0 - (1.0 - q) ** windows}


def calibration_verdict(counts, p50s, max_rel=0.10, min_within=28, target_us=1000, tol=0.15):
    if len(counts) != 30 or len(p50s) != 30:
        raise ValueError("the criterion is defined for 30 repetitions")
    c = sorted(counts)
    med = nearest_rank(c, 50)
    rel = (c[-1] - c[0]) / med
    within = sum(1 for x in p50s if abs(x - target_us) <= tol * target_us)
    ok = rel <= max_rel and within >= min_within
    return {"spread_rel_to_median": rel, "max_rel": max_rel, "within_15pct": within, "min_within": min_within,
            "count_median": med, "count_min": c[0], "count_max": c[-1], "verdict": "stable under keep-hot" if ok else "not stable"}


def validation_verdict(v1_runs, classification, n_runs=8):
    parts = {"1_zero_late_and_warnings": len(v1_runs) == n_runs and all(r["late"] == 0 and r["warn"] == 0 for r in v1_runs),
             "2_primary_decreases": classification == "DECREASES",
             "3_placement_kept": len(v1_runs) == n_runs and all(r["placement_ok"] for r in v1_runs),
             "4_all_valid": len(v1_runs) == n_runs and all(r["valid"] for r in v1_runs)}
    return {"parts": parts, "n_v1_runs": len(v1_runs), "verdict": "met" if all(parts.values()) else "not met"}


def unwrap_floors(points, jump=500):
    """Time-ordered (t_s, floor_us) points; add 1000 µs for every drop larger than `jump` between consecutive points."""
    out, add, prev = [], 0, None
    for t, f in sorted(points):
        if prev is not None and f + add < prev - jump:
            add += 1000
        out.append((t, f + add))
        prev = f + add
    return out


def linfit(points):
    if len(points) < 2:
        raise ValueError("need at least two points")
    n = len(points)
    mx = sum(t for t, _ in points) / n
    my = sum(y for _, y in points) / n
    sxx = sum((t - mx) ** 2 for t, _ in points)
    slope = sum((t - mx) * (y - my) for t, y in points) / sxx
    icp = my - slope * mx
    return {"intercept": icp, "slope": slope, "n_points": n, "max_abs_residual": max(abs(y - (icp + slope * t)) for t, y in points)}


def _host_ok(meta, temps, cfg):
    h = cfg["host"]
    return {"snapshot_pair": len(temps) == 2,
            "temperature_below_limit": len(temps) == 2 and all(t is not None and t < h["max_temp_c"] for t in temps),
            "host_setting_readback": meta.get("min_perf_pct") == str(h["min_perf_pct"]) and meta.get("cpuidle_disabled_states") == "0",
            "idle_precheck": meta.get("precheck_deep") == "rises",
            "boot": meta.get("boot_id") == cfg["analysis"]["boot_id"]}


def _keephot_ok(meta, hot):
    if hot:
        return all(meta.get(k) == "OK" for k in ("keephot_start_readback", "keephot_mid_readback", "keephot_stop"))
    return meta.get("keephot") == "none"


def harness_validity(meta, pmeta, rows, span_s, temps, cfg, hot):
    """A8e harness run (§15.1 / Task 4): readbacks hold, duration within tolerance, no overflow, target left clean,
    TIMING-READY before and after, snapshot pair present, temperatures below the limit (+ host settings, boot)."""
    hc = cfg["harness"]
    v = {"timing_before": meta.get("timing_before") == "TIMING-READY", "timing_after": meta.get("timing_after") == "TIMING-READY",
         "run_exit_0": meta.get("run_exit") == "0", "target_clean": meta.get("target_clean") == "yes",
         "placement_readback": meta.get("placement_readback") == "OK",
         "self_reported_placement": all(m.get("placement", "").endswith("-> OK") for m in pmeta.values()),
         "harness_complete": all(m.get("complete") == "1" for m in pmeta.values()) and rows.get("lka_steer") == hc["expected_cycles"]
         and rows.get("actuator_gw") == hc["expected_cycles"],
         "no_overflow": all(m.get("drops", "0") == "0" for m in pmeta.values()),
         "duration": abs(span_s - hc["duration_s"]) <= cfg["runs"]["duration_tolerance_s"],
         "keephot": _keephot_ok(meta, hot)}
    v.update(_host_ok(meta, temps, cfg))
    v["valid"] = all(v.values())
    return v


def calprobe_validity(meta, hdr, reps, temps, cfg):
    n = int(meta.get("reps", -1)); e = int(meta.get("exec_n", -1))
    v = {"timing_before": meta.get("timing_before") == "TIMING-READY", "timing_after": meta.get("timing_after") == "TIMING-READY",
         "run_exit_0": meta.get("run_exit") == "0", "target_clean": meta.get("target_clean") == "yes",
         "guest_files_fetched": meta.get("guest_files") == "2" and "fetch_mismatch" not in meta,
         "placement_readback": hdr.get("placement", "").endswith("-> OK") and hdr.get("mlockall") == "EOK",
         "reps_complete": len(reps) == n == 30 and all(r["calib_rc"] == 0 and r["exec_n"] == e for r in reps),
         "keephot": _keephot_ok(meta, True)}
    v.update(_host_ok(meta, temps, cfg))
    v["valid"] = all(v.values())
    return v


def _iv(k, n, alpha=0.05):
    lo, hi = exactci.poisson_exact(k, alpha)
    return lo / n, hi / n


def stability(a, b, alpha=0.05):
    """V0a vs V0b on the primary metric: stable iff their exact Poisson rate intervals overlap (touching = overlap)."""
    rel = exactci.relation(_iv(a["k"], a["n"], alpha), _iv(b["k"], b["n"], alpha))
    return {"V0a": exactci.rate_per(a["k"], a["n"], 100000, alpha), "V0b": exactci.rate_per(b["k"], b["n"], 100000, alpha),
            "relation_V0a_to_V0b": rel, "stable": rel == "overlap"}


def classify(v, ref, stable, below=10, alpha=0.05):
    """§15.1: DECREASES / INCREASES for disjoint intervals whatever the count; NO DETECTABLE DIFFERENCE for overlapping
    intervals with >= `below` events in both; otherwise INCONCLUSIVE (also for an UNSTABLE session)."""
    if not stable:
        return "INCONCLUSIVE (UNSTABLE session: V0a and V0b intervals do not overlap)"
    rel = exactci.relation(_iv(v["k"], v["n"], alpha), _iv(ref["k"], ref["n"], alpha))
    if rel == "below":
        return "DECREASES"
    if rel == "above":
        return "INCREASES"
    if v["k"] >= below and ref["k"] >= below:
        return "NO DETECTABLE DIFFERENCE"
    return f"INCONCLUSIVE (overlapping intervals, fewer than {below} events in a dataset)"
