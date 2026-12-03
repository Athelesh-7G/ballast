#!/usr/bin/env python3
"""Tests of scripts/analyze-wake.py (A8c) on synthetic inputs: dataset statistics, run validity (positive and
negative), the UNDERPOWERED rule, the pre-registered classifications and the additional-runs recommendation."""
import importlib.util, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("aw", os.path.join(HERE, "../../scripts/analyze-wake.py"))
aw = importlib.util.module_from_spec(spec); spec.loader.exec_module(aw)
checks = fails = 0
def check(name, cond):
    global checks, fails
    checks += 1; fails += 0 if cond else 1
    print(("ok   " if cond else "FAIL ") + name)
CFG = {"runs": {"expected_wakes": 100, "duration_s": 1, "duration_tolerance_s": 0.1}, "sampler": {"min_coverage": 0.95},
       "analysis": {"thresholds_us": [500, 1000, 1500, 2000], "primary_us": 1000, "secondary_us": 500, "underpowered_below": 10, "confidence": 0.95}}
def main():
    lat = [100] * 90 + [600] * 5 + [1200] * 3 + [1600, 2500]
    d = aw.dataset_stats(lat, CFG)
    check("counts_strictly_above", d["above"]["500"] == 10 and d["above"]["1000"] == 5 and d["above"]["1500"] == 2 and d["above"]["2000"] == 1)
    check("percentiles_nearest_rank", d["p50"] == 100 and d["p99"] == 1600 and d["max"] == 2500 and d["n"] == 100)
    check("underpowered_primary", d["underpowered"]["1000"] is True and d["underpowered"]["500"] is False)
    check("rate_interval_present", d["rate_per_100k"]["1000"]["rate"] == 5000.0 and d["rate_per_100k"]["1000"]["lo"] > 0)
    # validity
    hdr = {"placement": "uid=0 cpu=1 prio=60 ... -> OK", "mlockall": "EOK", "wakes_requested": "100", "wakes_done": "100", "recorded": "100",
           "drops": "0", "stopped_by_signal": "0", "sleep_error": "0", "t0_us": "0"}
    rows = [(i, i * 10000, i * 10000 + 5) for i in range(100)]
    meta = {"timing_before": "TIMING-READY", "timing_after": "TIMING-READY", "run_exit": "0", "target_clean": "yes", "target_files_left": "no",
            "guest_files": "1", "sampler": "yes", "hot": "no", "variant": "None"}
    host = {"meta": {"coverage": "0.99"}}
    check("valid_run", aw.validity(meta, hdr, rows, host, "", CFG)["valid"])
    check("invalid_timing_after", not aw.validity(dict(meta, timing_after="NOT-READY"), hdr, rows, host, "", CFG)["valid"])
    check("invalid_drops", not aw.validity(meta, dict(hdr, drops="1"), rows, host, "", CFG)["valid"])
    check("invalid_placement", not aw.validity(meta, dict(hdr, placement="... -> MISMATCH"), rows, host, "", CFG)["valid"])
    check("invalid_short", not aw.validity(meta, dict(hdr, wakes_done="99"), rows[:99], host, "", CFG)["valid"])
    check("invalid_coverage", not aw.validity(meta, hdr, rows, {"meta": {"coverage": "0.5"}}, "", CFG)["valid"])
    check("invalid_target_dirty", not aw.validity(dict(meta, target_clean="no"), hdr, rows, host, "", CFG)["valid"])
    check("no_sampler_ok_without_host", aw.validity(dict(meta, sampler="no"), hdr, rows, None, "", CFG)["valid"])
    check("invalid_duration", not aw.validity(meta, hdr, [(i, i * 10000, i * 10000 + (200000 if i == 99 else 5)) for i in range(100)], host, "", CFG)["valid"])
    hot_ok = "spinhot running\nspinhot stopped by signal\nspinhot placement=uid=0 cpu=1 prio=1 -> OK"
    check("hot_valid", aw.validity(dict(meta, hot="yes"), hdr, rows, host, hot_ok, CFG)["valid"])
    check("hot_missing_readback_invalid", not aw.validity(dict(meta, hot="yes"), hdr, rows, host, "spinhot running", CFG)["valid"])
    va = dict(meta, variant="V-A", variant_readback="OK", variant_restored="TIMING-READY")
    check("variant_valid", aw.validity(va, hdr, rows, host, "", CFG)["valid"])
    check("variant_not_restored_invalid", not aw.validity(dict(va, variant_restored="NOT-READY"), hdr, rows, host, "", CFG)["valid"])
    check("variant_readback_missing_invalid", not aw.validity(dict(va, variant_readback="MISMATCH"), hdr, rows, host, "", CFG)["valid"])
    # classifications (pre-registered boundaries)
    big = lambda k, n: {"k": k, "n": n}
    check("harness_supported_overlap", aw.classify_harness(big(30, 36000), big(12, 18000), 10) == "SUPPORTED")
    check("harness_supported_above", aw.classify_harness(big(300, 36000), big(12, 18000), 10) == "SUPPORTED")
    check("harness_contradicted", aw.classify_harness(big(10, 360000), big(60, 18000), 10) == "CONTRADICTED")
    check("harness_underpowered_inconclusive", aw.classify_harness(big(9, 36000), big(60, 18000), 10) == "INCONCLUSIVE (underpowered)")
    check("harness_side_underpowered_inconclusive", aw.classify_harness(big(30, 36000), big(5, 18000), 10) == "INCONCLUSIVE (underpowered)")
    check("cmp_reduces", aw.classify_cmp(big(10, 360000), big(100, 36000), 10, "keep-hot") == "keep-hot REDUCES the tail")
    check("cmp_not_reduce_overlap", aw.classify_cmp(big(30, 36000), big(32, 36000), 10, "keep-hot") == "keep-hot does NOT reduce it")
    check("cmp_not_reduce_above", aw.classify_cmp(big(300, 36000), big(30, 36000), 10, "keep-hot") == "keep-hot does NOT reduce it")
    check("cmp_underpowered", aw.classify_cmp(big(0, 36000), big(100, 36000), 10, "keep-hot") == "INCONCLUSIVE (underpowered)")
    # recommendation when the primary dataset is underpowered
    check("more_runs_needed", aw.runs_needed(5, 36000, 12000, 10) == 3)   # rate 5/36000 -> 72000 wakes -> 6 runs -> 3 more
    check("more_runs_zero_events_uses_upper_bound", aw.runs_needed(0, 36000, 12000, 10) >= 1)
    check("no_more_runs_when_powered", aw.runs_needed(12, 36000, 12000, 10) == 0)
    print(f"tests/scripts/test_analyze_wake.py: {checks} checks, {fails} failed")
    return 1 if fails else 0
if __name__ == "__main__":
    sys.exit(main())
