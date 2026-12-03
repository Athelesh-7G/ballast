#!/usr/bin/env python3
"""Tests of scripts/analyze-noise.py on synthetic gap lists (A8b Task 5.4 + Amendment 1). Positive and negative."""
import importlib.util
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("an", os.path.join(HERE, "../../scripts/analyze-noise.py"))
an = importlib.util.module_from_spec(spec)
spec.loader.exec_module(an)
checks = fails = 0


def check(name, cond):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
    print(("ok   " if cond else "FAIL ") + name)


def hdr(cpu, s, e, es, ee):
    return {"cpu": str(cpu), "anchor_start_mono_ns": str(s), "anchor_end_mono_ns": str(e), "anchor_start_err_ns": str(es), "anchor_end_err_ns": str(ee)}


def main():
    # strict overlap definition
    check("touching_is_not_overlap", an.overlap_count([(0, 10)], [(10, 20)]) == 0)
    check("overlap_positive", an.overlap_count([(0, 10)], [(9, 20)]) == 1)
    check("contained_overlap", an.overlap_count([(5, 6)], [(0, 100)]) == 1)
    check("counts_first_list_gaps", an.overlap_count([(0, 10), (5, 15)], [(8, 9)]) == 2)
    check("one_gap_many_partners_counts_once", an.overlap_count([(0, 100)], [(10, 20), (30, 40)]) == 1)
    check("empty_lists", an.overlap_count([], [(0, 1)]) == 0 and an.overlap_count([(0, 1)], []) == 0)
    # expansion (anchor uncertainty)
    A, B = [(0, 10)], [(12, 20)]
    check("unexpanded_no_overlap", an.overlap_count(A, B) == 0)
    check("expanded_by_1_touching_still_no_overlap", an.overlap_count(an.expand(A, 1), an.expand(B, 1)) == 0)
    check("expanded_by_1_5_overlaps", an.overlap_count(an.expand(A, 1.5), an.expand(B, 1.5)) == 1)
    # clipping
    check("clip_partial_and_drop", an.clip([(-5, 5), (20, 30), (8, 12)], 0, 10) == [(0, 5), (8, 10)])
    # episodes
    ep2 = an.episodes([[(0, 10), (20, 30)], [(5, 25)]])
    check("episodes_k2", ep2 == [(5, 10), (20, 25)])
    ep3 = an.episodes([[(0, 10), (20, 30)], [(5, 25)], [(8, 22)]])
    check("episodes_k3", ep3 == [(8, 10), (20, 22)])
    check("episodes_maximal_merge", an.episodes([[(0, 5), (5, 10)], [(0, 10)]]) == [(0, 10)])
    check("episodes_none_when_touching", an.episodes([[(0, 5)], [(5, 10)]]) == [])
    # time shift (not a list rotation)
    sh = an.time_shift([(101, 102), (105, 106)], 2, 100, 10)
    check("shift_moves_timestamps", [(s, e) for s, e, _ in sh] == [(103, 104), (107, 108)])
    check("shift_is_not_rotation", [(s, e) for s, e, _ in sh] != [(105, 106), (101, 102)])
    sp = an.time_shift([(105, 108)], 3, 100, 10)
    check("shift_splits_at_window_end", [(s, e) for s, e, _ in sp] == [(108, 110), (100, 101)] and sp[0][2] == sp[1][2] == 0)
    check("shift_preserves_length", sum(e - s for s, e, _ in sp) == 3)
    check("shift_zero_is_identity", [(s, e) for s, e, _ in an.time_shift([(101, 104)], 0, 100, 10)] == [(101, 104)])
    # split pieces of one gap count once
    pieces = an.time_shift([(0, 10, 0)], 95, 0, 100)
    check("split_gap_counted_once", an.overlap_count(pieces, [(96, 99), (1, 3)]) == 1)
    # null model: deterministic, near the analytic chance value
    a, b = [(100, 110)], [(500, 510)]
    n1 = an.null_fraction(a, b, 0, 1000, "b", 1000, "s1")
    n2 = an.null_fraction(a, b, 0, 1000, "b", 1000, "s1")
    check("null_deterministic_for_seed", n1 == n2)
    check("null_mean_near_chance_0_02_shift_other", abs(n1["mean"] - 0.02) < 0.015)
    n3 = an.null_fraction(a, b, 0, 1000, "a", 1000, "s2")
    check("null_mean_near_chance_0_02_shift_self", abs(n3["mean"] - 0.02) < 0.015)
    full = an.null_fraction([(0, 1000)], [(10, 20)], 0, 1000, "b", 50, "s3")
    check("null_full_window_always_overlaps", full["mean"] == 1.0 and full["p95"] == 1.0)
    # overlap_analysis: window, e_pair = max, k3 uses largest e
    procs = [{"cpu": 1, "hdr": hdr(1, 0, 1000, 2, 3), "gaps": [(100, 110), (-50, 5)]},
             {"cpu": 2, "hdr": hdr(2, 10, 1010, 7, 1), "gaps": [(114, 120)]},
             {"cpu": 3, "hdr": hdr(3, 5, 990, 1, 1), "gaps": [(115, 118)]}]
    ov = an.overlap_analysis(procs, "t", 1, 20)
    check("window_is_common_span", ov["window_ns"] == [10, 990] and abs(ov["D_s"] - 980e-9) < 1e-15)
    p12 = [p for p in ov["pairs"] if p["pair"] == "1-2"][0]
    check("e_pair_is_max", p12["e_pair_ns"] == 7 and ov["e_ns"] == {"1": 3, "2": 7, "3": 1})
    check("gap_outside_window_clipped_away", p12["unexpanded"]["1->2"]["gaps"] == 1)
    check("pair_unexpanded_no_overlap", p12["unexpanded"]["1->2"]["overlapping"] == 0)
    check("pair_expanded_overlap", p12["expanded"]["1->2"]["overlapping"] == 1 and p12["expanded"]["2->1"]["overlapping"] == 1)
    check("k3_uses_largest_e", ov["k3"]["expanded"]["e_ns"] == 7 and ov["k3"]["unexpanded"]["count"] == 0 and ov["k3"]["expanded"]["count"] == 1)
    check("null_reported_both_shift_choices", "null_shift_other" in p12["expanded"]["1->2"] and "null_shift_self" in p12["expanded"]["1->2"])
    # percentile
    check("nearest_rank", an.nearest_rank(list(range(1, 6001)), 99.9) == 5994 and an.nearest_rank([], 50) is None)
    # validity: positive and negative
    cfg = {"runs": {"duration_tolerance_s": 1.0}, "hiccup": {"h1_cpus": [1], "h2_cpus": [1, 2, 3]}, "sampler": {"min_coverage": 0.95},
           "calprobe": {"reps": 2, "exec_n": 3}}
    meta = {"timing_before": "TIMING-READY", "timing_after": "TIMING-READY", "run_exit": "0", "target_clean": "yes", "target_files_left": "no",
            "requested_duration_s": "60"}
    host = {"meta": {"coverage": "0.99"}}
    h = [{"duration_s": 60.0, "drops": 0, "timebase_valid": 1}]
    check("valid_h1", an.validity(meta, "H1", cfg, h, host, None, None)["valid"])
    check("invalid_timing_after", not an.validity(dict(meta, timing_after="NOT-READY"), "H1", cfg, h, host, None, None)["valid"])
    check("invalid_drops", not an.validity(meta, "H1", cfg, [dict(h[0], drops=1)], host, None, None)["valid"])
    check("invalid_timebase", not an.validity(meta, "H1", cfg, [dict(h[0], timebase_valid=0)], host, None, None)["valid"])
    check("invalid_duration", not an.validity(meta, "H1", cfg, [dict(h[0], duration_s=58.5)], host, None, None)["valid"])
    check("invalid_coverage", not an.validity(meta, "H1", cfg, h, {"meta": {"coverage": "0.90"}}, None, None)["valid"])
    check("invalid_missing_detector", not an.validity(meta, "H2", cfg, h, host, None, None)["valid"])
    check("invalid_target_not_clean", not an.validity(dict(meta, target_clean="no"), "H1", cfg, h, host, None, None)["valid"])
    check("h3n_needs_no_sampler", an.validity(meta, "H3n", cfg, [], None, {"lka_rows": 6000, "gw_rows": 6000}, None)["valid"])
    check("h3_short_run_invalid", not an.validity(meta, "H3s", cfg, [], host, {"lka_rows": 5999, "gw_rows": 6000}, None)["valid"])
    print(f"tests/scripts/test_analyze_noise.py: {checks} checks, {fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
