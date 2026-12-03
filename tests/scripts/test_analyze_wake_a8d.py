#!/usr/bin/env python3
"""Tests of the A8d part of scripts/analyze-wake.py on synthetic inputs (Prompt 13 Task 4): floor and excess per
run, dataset statistics, session stability (N0a vs N0b), the pre-registered classification (DECREASES / INCREASES /
NO DETECTABLE DIFFERENCE / INCONCLUSIVE), rate ratios with a zero count, idle-state deltas, A8d run validity
(positive and negative) and the offline harness row."""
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
       "host": {"max_temp_c": 95},
       "analysis": {"primary_excess_us": 500, "secondary_excess_us": [250, 1000], "absolute_us": [1000], "underpowered_below": 10, "confidence": 0.95}}


def snap(label, usage, temp=50000, freq=1000000, t_ns=0):
    """Fake idle snapshot: usage[c] = (poll, c6) counters for CPUs 0-7; time_us = 10 x usage."""
    cpus = {}
    for c in range(8):
        p, d = usage.get(c, (0, 0))
        cpus[str(c)] = {"cur_freq_khz": freq + c, "states": [
            {"state": "state0", "name": "POLL", "latency_us": 0, "residency_us": 0, "disable": 0, "usage": p, "time_us": 10 * p},
            {"state": "state1", "name": "C6", "latency_us": 170, "residency_us": 500, "disable": 0, "usage": d, "time_us": 10 * d}]}
    return {"label": label, "wall": "2026-12-03T00:00:00+00:00", "host_mono_ns": t_ns, "cpus": cpus,
            "thermal": [{"zone": "thermal_zone0", "type": "x86_pkg_temp", "temp_mC": temp}], "errors": []}


def main():
    # floor and excess: each run against its OWN minimum
    f, ex = aw.floor_excess([700, 650, 1300, 655])
    check("floor_is_run_minimum", f == 650 and ex == [50, 0, 650, 5])
    r1 = [600] * 98 + [1200, 1800]   # floor 600: excess 600, 1200
    r2 = [100] * 99 + [700]          # floor 100: excess 600
    s = aw.a8d_stats([r1, r2], CFG)
    check("pooled_n_and_floors", s["n"] == 200 and s["floors_us"] == [600, 100])
    check("excess_counts_strict", s["excess_above"]["500"] == 3 and s["excess_above"]["250"] == 3 and s["excess_above"]["1000"] == 1)
    check("absolute_counts_kept", s["abs_above"]["1000"] == 2)
    check("excess_and_lateness_percentiles", s["excess_max"] == 1200 and s["lat_max"] == 1800 and s["excess_p50"] == 0 and s["lat_p50"] == 600)  # rank 100 of 200: 99 x 100 then 600
    check("rates_have_intervals", s["rate_per_100k"]["excess_500"]["rate"] == 1500.0 and s["rate_per_100k"]["excess_500"]["lo"] > 0
          and "abs_1000" in s["rate_per_100k"] and "excess_250" in s["rate_per_100k"])
    check("excess_boundary_not_counted", aw.a8d_stats([[0, 500, 501]], CFG)["excess_above"]["500"] == 1)
    # stability: N0a vs N0b intervals on the primary metric
    st = aw.stability({"k": 20, "n": 36000}, {"k": 25, "n": 36000})
    check("stable_when_overlapping", st["stable"] is True)
    check("unstable_when_disjoint", aw.stability({"k": 2, "n": 36000}, {"k": 60, "n": 36000})["stable"] is False)
    check("stable_both_zero", aw.stability({"k": 0, "n": 36000}, {"k": 0, "n": 36000})["stable"] is True)
    # classification (pre-registered)
    C = aw.classify_a8d
    check("decreases_disjoint_below", C({"k": 2, "n": 36000}, {"k": 60, "n": 72000}, True) == "DECREASES")
    check("decreases_even_with_zero_events", C({"k": 0, "n": 36000}, {"k": 80, "n": 72000}, True) == "DECREASES")
    check("increases_disjoint_above", C({"k": 90, "n": 36000}, {"k": 20, "n": 72000}, True) == "INCREASES")
    check("no_detectable_difference_powered_overlap", C({"k": 22, "n": 36000}, {"k": 40, "n": 72000}, True) == "NO DETECTABLE DIFFERENCE")
    check("inconclusive_overlap_underpowered_variant", C({"k": 5, "n": 36000}, {"k": 12, "n": 72000}, True).startswith("INCONCLUSIVE"))
    check("inconclusive_overlap_underpowered_reference", C({"k": 15, "n": 36000}, {"k": 9, "n": 72000}, True).startswith("INCONCLUSIVE"))
    check("unstable_session_always_inconclusive", C({"k": 0, "n": 36000}, {"k": 80, "n": 72000}, False).startswith("INCONCLUSIVE (UNSTABLE"))
    check("not_run_has_own_label", C(None, {"k": 40, "n": 72000}, True, not_run="guest refused").startswith("NOT RUN"))
    # rate ratios
    rr = aw.rate_ratio_a8d(0, 36000, 20, 72000)
    check("ratio_zero_numerator_not_estimable_upper_bound", rr["estimable"] is False and rr["hi"] is not None and rr["hi"] > 0 and rr["lo"] is None)
    rr = aw.rate_ratio_a8d(10, 36000, 0, 72000)
    check("ratio_zero_denominator_lower_bound_only", rr["estimable"] is False and rr["lo"] is not None and rr["hi"] is None)
    rr = aw.rate_ratio_a8d(10, 36000, 20, 72000)
    check("ratio_estimable", rr["estimable"] and abs(rr["ratio"] - 1.0) < 1e-12 and rr["lo"] < 1 < rr["hi"])
    check("ratio_both_zero", aw.rate_ratio_a8d(0, 36000, 0, 72000)["estimable"] is False)
    # idle-state deltas
    a = snap("start", {0: (10, 100), 2: (5, 50)}, t_ns=0)
    b = snap("end", {0: (90, 130), 2: (5, 51)}, temp=61000, t_ns=2_000_000_000)
    d = aw.idle_delta_summary(a, b)
    check("deep_usage_total_ignores_poll", d["deep_usage_total"] == 31 and d["deep_usage_per_cpu"]["0"] == 30)
    check("deep_time_fraction", abs(d["deep_time_frac_per_cpu"]["0"] - 300 / 2e6) < 1e-12 and d["elapsed_s"] == 2.0)
    check("temps_and_freqs_start_end", d["temp_max_c"] == [50.0, 61.0] and d["freq_khz"]["2"] == [1000002, 1000002])
    check("flat_when_no_deep_increase", aw.idle_delta_summary(a, snap("end", {0: (99, 100), 2: (9, 50)}, t_ns=1))["deep_usage_total"] == 0)
    # validity (A8d): base checks + snapshot pair, temperature, host setting, precheck, tick, Q1 deep-flat
    hdr = {"placement": "uid=0 cpu=1 prio=60 ... -> OK", "mlockall": "EOK", "wakes_requested": "100", "wakes_done": "100", "recorded": "100",
           "drops": "0", "stopped_by_signal": "0", "sleep_error": "0", "t0_us": "0", "clockperiod_nsec": "1000000"}
    rows = [(i, i * 10000, i * 10000 + 5) for i in range(100)]
    meta = {"timing_before": "TIMING-READY", "timing_after": "TIMING-READY", "run_exit": "0", "target_clean": "yes", "target_files_left": "no",
            "guest_files": "1", "sampler": "no", "hot": "no", "variant": "None", "min_perf_pct": "10", "precheck_deep": "rises"}
    cond = {"min_perf_pct": 10, "deep_idle": "rises", "tick_ns": 1000000}
    V = lambda m=meta, h=hdr, sn=(a, b), c=cond: aw.a8d_validity(m, h, rows, None, "", list(sn), CFG, c)
    check("a8d_valid_run", V()["valid"])
    check("a8d_invalid_missing_snapshot", not V(sn=(a,))["valid"])
    check("a8d_invalid_hot_host", not V(sn=(a, snap("end", {}, temp=95000, t_ns=1)))["valid"])
    check("a8d_invalid_host_setting", not V(m=dict(meta, min_perf_pct="100"))["valid"])
    check("a8d_invalid_precheck", not V(m=dict(meta, precheck_deep="flat"))["valid"])
    check("a8d_invalid_tick", not V(h=dict(hdr, clockperiod_nsec="100000"))["valid"])
    q1 = dict(cond, deep_idle="flat")
    qm = dict(meta, precheck_deep="flat")
    check("q1_invalid_when_deep_usage_rose", not V(m=qm, c=q1)["valid"])
    check("q1_valid_when_deep_flat", V(m=qm, c=q1, sn=(a, snap("end", {0: (99, 100), 2: (9, 50)}, t_ns=1)))["valid"])
    check("a8d_base_checks_still_apply", not V(m=dict(meta, timing_after="NOT-READY"))["valid"])
    # offline harness row
    row = aw.harness_offline_row([300, 250, 900], [1500, 2000, 3500, 1200], ["0", "0", "1", "0"], 100.0, (10.0, 2.0), True)
    check("harness_row_floor_and_warnings", row["floor_us"] == 250 and row["warnings"] == 1 and row["e2e_p50"] == 1500)
    check("harness_row_prediction_same_boot", row["a8c_predicted_floor_us"] == 210.0 and row["residual_us"] == 40.0)
    row2 = aw.harness_offline_row([300], [1500], ["1"], 100.0, (10.0, 2.0), False)
    check("harness_row_no_prediction_other_boot", row2["a8c_predicted_floor_us"] is None and row2["residual_us"] is None)
    # POST-HOC DEVIATION (user decision 2026-12-03): split a run at a tick-phase wrap (floor drop > 500 µs)
    wrap = [994, 1200, 1000, 1007, 1300, 8, 9, 400, 12]
    check("split_detects_wrap", aw.split_at_wrap(wrap) == [(0, 5), (5, 9)])
    check("split_none_without_wrap", aw.split_at_wrap([100, 900, 120, 1500, 101]) == [(0, 5)])
    check("split_needs_later_wakes_to_stay_low", aw.split_at_wrap([994, 1000, 8, 1001, 1003]) == [(0, 5)])  # one early wake, floor not moved
    check("split_drop_of_exactly_500_is_not_a_wrap", aw.split_at_wrap([1000, 1010, 500, 505]) == [(0, 4)])
    parts = [wrap[a:b] for a, b in aw.split_at_wrap(wrap)]
    sp = aw.a8d_stats(parts, CFG)
    check("split_parts_use_own_floor", sp["floors_us"] == [994, 8] and sp["excess_above"]["500"] == 0 and sp["excess_max"] == 392)
    check("unsplit_run_minimum_inflates_excess", aw.a8d_stats([wrap], CFG)["excess_above"]["500"] == 5)
    lc = aw.line_check(8, 8124.37, (9.609, 0.122856))
    check("line_check_wrapped_part", lc["wraps"] == 1 and abs(lc["predicted_us"] - (9.609 + 0.122856 * 8124.37)) < 1e-9 and abs(lc["residual_us"] - (8 - (lc["predicted_us"] - 1000))) < 1e-9)
    lc0 = aw.line_check(994, 8019.05, (9.609, 0.122856))
    check("line_check_unwrapped_part", lc0["wraps"] == 0 and abs(lc0["residual_us"]) < 2)
    print(f"tests/scripts/test_analyze_wake_a8d.py: {checks} checks, {fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
