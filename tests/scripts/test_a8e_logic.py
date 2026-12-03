#!/usr/bin/env python3
"""Tests of scripts/lib/a8e_logic.py (Prompt 14 Task 2): the pre-registered WRAP RULE (blocks of 100 wakes, block
minima, a wrap between blocks whose minima differ by > 500 µs, both blocks excluded, per-segment floors and excess),
excess counts, one-sided exact upper bounds, the window / 10-window bounds, the CALIBRATION and VALIDATION verdicts and
the floor unwrapping used for the new boot's floor fit. Positive and negative cases."""
import importlib.util, math, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("a8e", os.path.join(HERE, "../../scripts/lib/a8e_logic.py"))
L = importlib.util.module_from_spec(spec); spec.loader.exec_module(L)
checks = fails = 0


def check(name, cond):
    global checks, fails
    checks += 1; fails += 0 if cond else 1
    print(("ok   " if cond else "FAIL ") + name)


def main():
    # block minima, partial last block included
    check("block_minima_full_and_partial", L.block_minima(list(range(250, 0, -1)), 100) == [151, 51, 1])
    check("block_minima_rejects_bad_block", raises(lambda: L.block_minima([1, 2], 0)))
    # no wrap: one segment, its own floor, nothing excluded
    lat = [300 + (i % 7) for i in range(600)]; lat[250] = 1000
    w = L.wrap_rule(lat)
    check("no_wrap_single_segment", w["wraps"] == [] and w["segments"] == [(0, 600)] and w["n_excluded"] == 0 and w["floors_us"] == [300])
    check("no_wrap_excess", w["excess"][250] == 700 and w["excess"][0] == 0 and len(w["excess"]) == 600)
    # one wrap between block 2 and block 3 (drop from ~990 to ~5): blocks 2 and 3 excluded
    lat = [990 + (i % 5) for i in range(300)] + [5 + (i % 5) for i in range(300)]
    w = L.wrap_rule(lat)
    check("wrap_found_between_blocks", w["wraps"] == [3])
    check("wrap_excludes_block_before_and_block_of_drop", w["excluded"] == [(200, 400)] and w["n_excluded"] == 200)
    check("wrap_segments_and_own_floors", w["segments"] == [(0, 200), (400, 600)] and w["floors_us"] == [990, 5])
    check("excess_only_for_included_wakes", sorted(w["excess"].keys())[:1] == [0] and 250 not in w["excess"] and w["excess"][450] == (5 + 450 % 5) - 5)
    # a difference of exactly 500 is not a wrap; > 500 in the rising direction is one
    check("diff_500_not_a_wrap", L.wrap_rule([1000] * 100 + [500] * 100)["wraps"] == [])
    check("rise_over_500_is_a_wrap", L.wrap_rule([5] * 100 + [600] * 100)["wraps"] == [1])
    # a single late wake inside a block does not move the block minimum: no wrap
    lat = [100] * 400; lat[150] = 3000
    check("single_spike_is_not_a_wrap", L.wrap_rule(lat)["wraps"] == [])
    # two wraps, adjacent exclusions merge; segments between them use their own floor
    lat = [900] * 200 + [50] * 300 + [700] * 200
    w = L.wrap_rule(lat)
    check("two_wraps", w["wraps"] == [2, 5] and w["excluded"] == [(100, 300), (400, 600)] and w["segments"] == [(0, 100), (300, 400), (600, 700)])
    check("two_wraps_floors", w["floors_us"] == [900, 50, 700])
    # excess statistics: strict thresholds, exposure = included wakes
    lat = [200] * 100 + [200 + 251, 200 + 501, 200 + 1001, 200 + 500] + [200] * 96
    s = L.excess_stats(L.wrap_rule(lat), (250, 500, 1000))
    check("excess_counts_strict", s["above"] == {"250": 4, "500": 2, "1000": 1} and s["n"] == 200)
    check("excess_percentiles_nearest_rank", s["max"] == 1001 and s["p50"] == 0)
    # one-sided exact upper bounds
    check("zero_event_bound_binomial", abs(L.upper_one_sided(0, 48000) - (1 - 0.05 ** (1 / 48000))) < 1e-15)
    u3 = L.upper_one_sided(3, 1000)
    check("bound_k3_is_exact", abs(L.binom_cdf_ref(3, 1000, u3) - 0.05) < 1e-9 and u3 > 0.003)
    check("bound_rejects_bad_input", raises(lambda: L.upper_one_sided(5, 3)) and raises(lambda: L.upper_one_sided(0, 0)))
    wb = L.window_bounds(1e-4, 100, 10)
    check("window_bounds_arithmetic", abs(wb["p_window"] - (1 - (1 - 1e-4) ** 100)) < 1e-15 and abs(wb["p_false_rollback_10_windows"] - (1 - (1 - wb["p_window"]) ** 10)) < 1e-15)
    # calibration criterion
    counts = [3000000 + 1000 * i for i in range(30)]
    p50 = [1000] * 28 + [1200, 800]
    cv = L.calibration_verdict(counts, p50)
    check("calibration_stable", cv["verdict"] == "stable under keep-hot" and cv["within_15pct"] == 28 and abs(cv["spread_rel_to_median"] - 29000 / 3014000) < 1e-12)
    check("calibration_not_stable_spread", L.calibration_verdict([3000000] * 29 + [3400000], [1000] * 30)["verdict"] == "not stable")
    check("calibration_not_stable_p50", L.calibration_verdict(counts, [1000] * 27 + [1151, 849, 1300])["verdict"] == "not stable")
    check("calibration_boundary_inclusive", L.calibration_verdict([100, 110] + [105] * 28, [1150, 850] + [1000] * 28)["within_15pct"] == 30)
    check("calibration_needs_30", raises(lambda: L.calibration_verdict(counts[:29], p50[:29])))
    # validation criterion
    runs = [{"valid": True, "late": 0, "warn": 0, "placement_ok": True} for _ in range(8)]
    check("validation_met", L.validation_verdict(runs, "DECREASES")["verdict"] == "met")
    check("validation_not_met_classification", L.validation_verdict(runs, "NO DETECTABLE DIFFERENCE")["verdict"] == "not met")
    bad = [dict(r) for r in runs]; bad[3]["warn"] = 1
    check("validation_not_met_warning", L.validation_verdict(bad, "DECREASES")["parts"]["1_zero_late_and_warnings"] is False)
    bad = [dict(r) for r in runs]; bad[0]["placement_ok"] = False
    check("validation_not_met_placement", L.validation_verdict(bad, "DECREASES")["verdict"] == "not met")
    bad = [dict(r) for r in runs]; bad[7]["valid"] = False
    check("validation_not_met_invalid", L.validation_verdict(bad, "DECREASES")["parts"]["4_all_valid"] is False)
    check("validation_needs_8_runs", L.validation_verdict(runs[:7], "DECREASES")["verdict"] == "not met")
    # floor unwrapping (time-ordered; +1000 per drop > 500)
    pts = [(100.0, 950), (200.0, 962), (300.0, 12), (400.0, 25)]
    check("unwrap_adds_1000_after_drop", L.unwrap_floors(pts) == [(100.0, 950), (200.0, 962), (300.0, 1012), (400.0, 1025)])
    check("unwrap_sorts_by_time", L.unwrap_floors([(300.0, 12), (100.0, 950), (200.0, 962)])[0] == (100.0, 950))
    fit = L.linfit([(0.0, 1.0), (1.0, 3.0), (2.0, 5.0)])
    check("linfit_exact_line", abs(fit["intercept"] - 1) < 1e-12 and abs(fit["slope"] - 2) < 1e-12 and fit["max_abs_residual"] < 1e-12)
    check("linfit_needs_two_points", raises(lambda: L.linfit([(0.0, 1.0)])))
    # harness run validity (A8e): positive and one negative per check
    CFG = {"harness": {"duration_s": 60, "expected_cycles": 6000}, "runs": {"duration_tolerance_s": 1.0},
           "host": {"max_temp_c": 95, "min_perf_pct": 10}, "analysis": {"boot_id": "b" * 32}}
    meta = {"timing_before": "TIMING-READY", "timing_after": "TIMING-READY", "run_exit": "0", "target_clean": "yes", "placement_readback": "OK",
            "min_perf_pct": "10", "cpuidle_disabled_states": "0", "precheck_deep": "rises", "boot_id": "b" * 32, "keephot": "none"}
    pm = {p: {"complete": "1", "placement": "uid=0 cpu=1 prio=60 -> OK", "drops": "0"} for p in ("lka_steer", "actuator_gw", "vehicle_plant")}
    rows = {"lka_steer": 6000, "actuator_gw": 6000}
    V = lambda m=meta, p=pm, r=rows, span=60.2, temps=(60.0, 70.0), hot=False: L.harness_validity(m, p, r, span, list(temps), CFG, hot)
    check("harness_valid", V()["valid"])
    hotm = dict(meta, keephot="cpus 1,2,3 FIFO 1", keephot_start_readback="OK", keephot_mid_readback="OK", keephot_stop="OK")
    check("harness_valid_hot", V(m=hotm, hot=True)["valid"])
    check("harness_invalid_hot_mid_readback", not V(m=dict(hotm, keephot_mid_readback="FAIL"), hot=True)["valid"])
    check("harness_invalid_hot_stop", not V(m=dict(hotm, keephot_stop="FAIL"), hot=True)["valid"])
    check("harness_invalid_v0_with_keephot", not V(m=dict(meta, keephot="cpus 1,2,3 FIFO 1"))["valid"])
    check("harness_invalid_timing_after", not V(m=dict(meta, timing_after="NOT-READY"))["valid"])
    check("harness_invalid_placement_readback", not V(m=dict(meta, placement_readback="MISMATCH"))["valid"])
    check("harness_invalid_incomplete", not V(p=dict(pm, actuator_gw=dict(pm["actuator_gw"], complete="0")))["valid"])
    check("harness_invalid_self_placement", not V(p=dict(pm, vehicle_plant=dict(pm["vehicle_plant"], placement="... -> FAIL")))["valid"])
    check("harness_invalid_drops", not V(p=dict(pm, lka_steer=dict(pm["lka_steer"], drops="3")))["valid"])
    check("harness_invalid_rows", not V(r={"lka_steer": 5999, "actuator_gw": 6000})["valid"])
    check("harness_invalid_duration", not V(span=61.5)["valid"])
    check("harness_invalid_temperature", not V(temps=(60.0, 95.0))["valid"])
    check("harness_invalid_missing_snapshot", not V(temps=(60.0,))["valid"])
    check("harness_invalid_host_setting", not V(m=dict(meta, min_perf_pct="100"))["valid"] and not V(m=dict(meta, cpuidle_disabled_states="2"))["valid"])
    check("harness_invalid_precheck", not V(m=dict(meta, precheck_deep="flat"))["valid"])
    check("harness_invalid_other_boot", not V(m=dict(meta, boot_id="c" * 32))["valid"])
    # calprobe (C-hot) run validity
    cm = dict(hotm, guest_files="2", reps="30", exec_n="200")
    hdr = {"placement": "uid=0 cpu=1 prio=60 -> OK", "mlockall": "EOK"}
    reps = [{"calib_rc": 0, "exec_n": 200} for _ in range(30)]
    CV = lambda m=cm, h=hdr, rp=reps, temps=(60.0, 70.0): L.calprobe_validity(m, h, rp, list(temps), CFG)
    check("calprobe_valid", CV()["valid"])
    check("calprobe_invalid_fetch", not CV(m=dict(cm, guest_files="1"))["valid"] and not CV(m=dict(cm, fetch_mismatch="x"))["valid"])
    check("calprobe_invalid_reps", not CV(rp=reps[:29])["valid"])
    check("calprobe_invalid_calib_rc", not CV(rp=[dict(reps[0], calib_rc=1)] + reps[1:])["valid"])
    check("calprobe_invalid_exec_n", not CV(rp=[dict(reps[0], exec_n=199)] + reps[1:])["valid"])
    check("calprobe_invalid_placement", not CV(h=dict(hdr, placement="x -> FAIL"))["valid"])
    check("calprobe_invalid_keephot", not CV(m=dict(cm, keephot_start_readback="FAIL"))["valid"])
    # classification V1 vs V0 (pre-registered boundaries, §15.1)
    K = L.classify
    check("classify_decreases_disjoint_even_zero", K({"k": 0, "n": 48000}, {"k": 30, "n": 24000}, True) == "DECREASES")
    check("classify_increases", K({"k": 90, "n": 48000}, {"k": 5, "n": 24000}, True) == "INCREASES")
    check("classify_ndd_powered_overlap", K({"k": 20, "n": 48000}, {"k": 12, "n": 24000}, True) == "NO DETECTABLE DIFFERENCE")
    check("classify_inconclusive_underpowered", K({"k": 3, "n": 48000}, {"k": 2, "n": 24000}, True).startswith("INCONCLUSIVE (overlapping"))
    check("classify_inconclusive_unstable", K({"k": 0, "n": 48000}, {"k": 30, "n": 24000}, False).startswith("INCONCLUSIVE (UNSTABLE session: V0a and V0b"))
    st = L.stability({"k": 5, "n": 12000}, {"k": 6, "n": 12000})
    check("stability_overlap", st["stable"] and st["relation_V0a_to_V0b"] == "overlap")
    check("stability_disjoint", not L.stability({"k": 0, "n": 12000}, {"k": 60, "n": 12000})["stable"])
    print(f"tests/scripts/test_a8e_logic.py: {checks} checks, {fails} failed")
    return 1 if fails else 0


def raises(f):
    try:
        f()
    except (ValueError, ZeroDivisionError):
        return True
    return False


if __name__ == "__main__":
    sys.exit(main())
