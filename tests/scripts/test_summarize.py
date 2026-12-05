#!/usr/bin/env python3
"""Tests of scripts/summarize.py (A13 Task 6, written before the implementation) on synthetic raw trials.

Covered: nearest-rank percentiles (edges, n=1, empty, p99.9 needs n); the measured window (warm-up and tail cycles
excluded); misses (gw late, a missing verdict row counts as a miss and is reported apart); warnings recomputed from
e2e_us with the warn threshold given as an argument (FRESH and e2e > warn; equality is not a warning); all-cycles e2e
with a censored value for a late cycle without a command (+inf, shown as "> deadline") and the fresh-only line;
denominators; period jitter and wake latency; the mirror window; plant skipped_wakes; pooling with n per
percentile and a histogram whose counts sum to n; invalid trials excluded and listed; PILOT label below 30 trials
and no interval; the trial-level cluster bootstrap (deterministic, resamples whole trials, collapses for identical
trials, brackets the estimate) applied only with >= 30 trials; the C0 -> C1 -> C2 -> C3 (+ R0-cpu3) table order;
the D-4 telemetry rule; the CLI (exit codes, outputs)."""
import importlib.util, json, math, os, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "../../scripts/summarize.py")
spec = importlib.util.spec_from_file_location("summ", SCRIPT)
S = importlib.util.module_from_spec(spec); spec.loader.exec_module(S)
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


LKA_H = "run_id,boot_id,ts_us,cycle,release_us,compute_us,cmd_seq,visible_us,inactive,stale_plant,post_publish_us,cmd_lost,delta_lka,plant_age_us,ring_full,injected"
GW_H = ("run_id,boot_id,ts_us,cycle,cmd_seq,visible_us,e2e_us,rx_delay_us,fresh,late,warn,discarded,dup_ignored,gw_late_handling,fn_state,"
        "applied_delta,handler_cycles,ring_depth,race_discarded,dec_rejected,malformed")
MIR_H = "run_id,boot_id,ts_us,cycle,release_us,woke_us,finished_us,compute_us,response_us,work_us,cmd_seq,late,warn,angle_deg"
T0 = 1_000_000


def make_trial(root, name, cond, e2e=None, n=6300, valid=True, wake=900, skipped=500, drop_gw=(), late_nocmd=(), jitter_at=None,
               mirror_resp=2000, mirror_late_at=(), group=None, tele="on", gw_warn_col=None):
    """e2e: function cycle -> e2e_us (default 2000). late_nocmd: cycles with no command by the deadline (e2e -1, late)."""
    d = os.path.join(root, name); os.makedirs(d)
    run = f"run-{name}"
    e2e = e2e or (lambda c: 2000)
    with open(os.path.join(d, f"ballast_run_{run}_lka_steer.csv"), "w") as f:
        f.write(LKA_H + "\n")
        for c in range(n):
            rel = T0 + c * 10000
            ts = rel + wake + (700 if c == jitter_at else 0)
            f.write(f"{run},B,{ts},{c},{rel},1000,{c + 1},{rel + 2000},0,0,{rel + 2000},0,0,10,0,0\n")
    with open(os.path.join(d, f"ballast_run_{run}_actuator_gw.csv"), "w") as f:
        f.write(GW_H + "\n")
        for c in range(n):
            if c in drop_gw:
                continue
            rel = T0 + c * 10000
            if c in late_nocmd:
                v, ee, fresh = -1, -1, 0
            else:
                ee = e2e(c); v = rel + ee; fresh = 1 if ee <= 5000 else 0
            w = gw_warn_col if gw_warn_col is not None else (1 if fresh and ee > 3000 else 0)
            f.write(f"{run},B,{rel + 5000},{c},{c + 1},{v},{ee},10,{fresh},{1 - fresh},{w},0,0,0,ACTIVE,0,1,1,0,0,0\n")
    with open(os.path.join(d, f"ballast_run_{run}_mirror_ctl.csv"), "w") as f:
        f.write(MIR_H + "\n")
        for c in range(n // 5 + 10):
            rel = T0 - 200000 + c * 50000
            late = 1 if c in mirror_late_at else 0
            r = 45000 if late else mirror_resp
            f.write(f"{run},B,{rel},{c},{rel},{rel + 50},{rel + r},{r},{r},1000,{c + 1},{late},{late},0.0\n")
    with open(os.path.join(d, f"ballast_run_{run}_vehicle_plant.meta"), "w") as f:
        f.write(f"process=vehicle_plant\nrun_id={run}\nrows=1\nskipped_wakes={skipped}\ncomplete=1\n")
    meta = {"trial_id": name, "run_id": run, "condition": cond, "group": group or cond, "telemetry": tele, "block": 1, "seed": 7,
            "order_index": 0, "valid": valid, "invalid_reason": None if valid else "throttle counter increased",
            "timing_ready": "TIMING-READY", "timing_ready_log": "results/logs/pin-x-verify-1.txt"}
    json.dump(meta, open(os.path.join(d, "trial.json"), "w"))
    return d


# ---- percentiles ----
v = list(range(1, 101))
check("nr_p50_p99_max", S.nearest_rank(v, 0.50) == 50 and S.nearest_rank(v, 0.99) == 99 and S.nearest_rank(v, 1.0) == 100)
check("nr_p95_small", S.nearest_rank([10, 20, 30], 0.95) == 30 and S.nearest_rank([10, 20, 30], 0.0) == 10)
check("nr_n1_empty", S.nearest_rank([7], 0.999) == 7 and S.nearest_rank([], 0.5) is None)
check("nr_p999_needs_1000", S.nearest_rank(list(range(1, 1001)), 0.999) == 999 and S.nearest_rank(list(range(1, 1000)), 0.999) == 999)
check("nr_inf_on_top", S.nearest_rank([1, 2, math.inf], 1.0) == math.inf and S.nearest_rank([1, 2, math.inf], 0.5) == 2)
check("fmt_censored", S.fmt_us(math.inf, 5000) == "> 5000 (censored)" and S.fmt_us(None, 5000) == "n/a" and S.fmt_us(1234, 5000) == "1234")

with tempfile.TemporaryDirectory() as R:
    # ---- one trial: window, misses, warnings, censoring, denominators ----
    def e(c):
        if c < 200: return 99999            # warm-up: excluded even though huge
        if c >= 6200: return 88888          # tail: excluded
        if c == 300: return 3000            # equal to warn: not a warning
        if c == 301: return 3001            # warning
        if c == 302: return 5000            # deadline inclusive: fresh, warning
        if c == 303: return 5001            # late with a value
        return 1000 + (c % 100)
    d = make_trial(R, "t1", "C0", e2e=e, drop_gw={400}, late_nocmd={500}, jitter_at=1000)
    t = S.load_trial(d)
    m = S.trial_metrics(t, warn_us=3000)
    check("window_denominator", m["cycles"] == 6000 and m["complete"] is True)
    check("miss_counts", m["misses"] == 3 and m["late"] == 2 and m["missing_verdicts"] == 1 and m["miss_rate"] == 3 / 6000)
    check("warn_recomputed_boundary", m["warnings"] == 2)
    check("warn_threshold_argument", S.trial_metrics(t, warn_us=1000)["warnings"] > 5000 and S.trial_metrics(t, warn_us=6000)["warnings"] == 0)
    a = m["e2e_all"]
    check("all_cycles_n_and_censored", a["n"] == 6000 and a["censored"] == 2 and a["max"] == math.inf)
    check("all_cycles_percentiles_from_raw", a["p50"] == S.nearest_rank(sorted(S.window_e2e(t)), 0.5) and a["p99"] < 5000)
    check("mean_finite_only_flagged", a["mean"] is not None and a["mean_over"] == 5998)
    fr = m["e2e_fresh"]
    check("fresh_only_line", fr["n"] == 5997 and fr["max"] == 5000 and fr["censored"] == 0)
    check("jitter_and_wake", m["jitter_max_abs_us"] == 700 and m["wake_p50_us"] == 900 and m["wake_max_us"] == 1600)
    check("mirror_window", m["mirror"]["n"] > 1150 and m["mirror"]["n"] < 1250 and m["mirror"]["late"] == 0)
    check("plant_skipped", m["plant_skipped_wakes"] == 500)

    # incomplete trial (fewer lka cycles than the window) is flagged, never padded
    d2 = make_trial(R, "t2", "C0", n=5000)
    m2 = S.trial_metrics(S.load_trial(d2), warn_us=3000)
    check("incomplete_flagged", m2["complete"] is False and m2["cycles"] == 4800)

    # duplicate verdict rows for one cycle: refused (raw data problem, not silently merged)
    d3 = make_trial(R, "t3", "C0")
    with open([os.path.join(d3, f) for f in os.listdir(d3) if f.endswith("actuator_gw.csv")][0], "a") as f:
        f.write("run-t3,B,1,250,1,1,1000,1,1,0,0,0,0,0,ACTIVE,0,1,1,0,0,0\n")
    try:
        S.trial_metrics(S.load_trial(d3), warn_us=3000); dup_ok = False
    except S.DataError:
        dup_ok = True
    check("duplicate_verdict_refused", dup_ok)

    # mirror window: late mirror cycles inside the window are counted, outside are not
    d4 = make_trial(R, "t4", "R0-cpu3", mirror_late_at={1, 500})
    m4 = S.trial_metrics(S.load_trial(d4), warn_us=3000)
    check("mirror_late_in_window_only", m4["mirror"]["late"] == 1 and m4["mirror"]["max"] == 45000)

    # ---- pooling, groups, PILOT, invalid trials ----
    G = os.path.join(R, "blk"); os.makedirs(G)
    for i in range(2):
        make_trial(G, f"c0-{i}", "C0")
        make_trial(G, f"c2-{i}", "C2", e2e=lambda c: 4000 if c % 2 else 2000)
        make_trial(G, f"c1-{i}", "C1")
        make_trial(G, f"c3-{i}", "C3")
        make_trial(G, f"r0-{i}", "R0-cpu3", mirror_resp=30000)
    make_trial(G, "bad", "C0", valid=False)
    rep = S.summarize(S.find_trials([G]), warn_us=3000)
    check("pilot_label", rep["label"] == "PILOT" and all(g["interval"] is None for g in rep["groups"].values()))
    check("invalid_excluded_listed", rep["groups"]["C0"]["trials"] == 2 and rep["invalid"] == [{"trial_id": "bad", "reason": "throttle counter increased"}])
    p = rep["groups"]["C2"]["pooled_all"]
    check("pooled_n_each", p["n"] == 12000 and p["p50"]["n"] == 12000 and p["p999"]["n"] == 12000 and p["p999"]["value"] == 4000)
    h = rep["groups"]["C2"]["histogram"]
    check("histogram_sums_to_n", sum(h["counts"]) + h["censored"] == 12000 and h["bin_us"] > 0)
    check("pooled_warn_denominator", rep["groups"]["C2"]["warnings"] == 12000 // 2 and rep["groups"]["C2"]["cycles"] == 12000)
    check("side_by_side_order", [r["group"] for r in rep["table"]] == ["C0", "C1", "C2", "C3", "R0-cpu3"])
    md = S.render_md(rep)
    check("md_pilot_and_r0cpu1_note", "PILOT" in md and "R0-cpu1" in md and "= C2" in md and "interval" in md.lower())
    check("md_denominators", "/ 12000" in md)

    # ---- bootstrap ----
    units = [[1.0] * 10 for _ in range(5)]
    lo, hi = S.cluster_bootstrap(units, lambda tr: S.nearest_rank(sorted(x for u in tr for x in u), 0.5), B=200, seed=3)
    check("bootstrap_identical_collapses", lo == hi == 1.0)
    seen = []
    S.cluster_bootstrap([[i] for i in range(7)], lambda tr: seen.append(tuple(sorted(u[0] for u in tr))) or 0, B=50, seed=1)
    check("bootstrap_resamples_whole_trials", len(seen) == 50 and all(len(s) == 7 for s in seen) and any(len(set(s)) < 7 for s in seen))
    vals = [[float(i)] * 3 for i in range(40)]
    st = lambda tr: sum(x for u in tr for x in u) / sum(len(u) for u in tr)
    r1 = S.cluster_bootstrap(vals, st, B=2000, seed=5); r2 = S.cluster_bootstrap(vals, st, B=2000, seed=5)
    check("bootstrap_deterministic_and_brackets", r1 == r2 and r1[0] < 19.5 < r1[1])

    # >= 30 trials: interval computed, label not PILOT
    F = os.path.join(R, "full"); os.makedirs(F)
    for i in range(30):
        make_trial(F, f"f{i}", "C0", n=400, e2e=lambda c, i=i: 1000 + i)
    rep30 = S.summarize(S.find_trials([F]), warn_us=3000, warmup=0, measured=400, bootstrap_b=300)
    g = rep30["groups"]["C0"]
    check("full_scale_interval", rep30["label"] == "FULL" and g["interval"] is not None and g["interval"]["p50"][0] <= g["pooled_all"]["p50"]["value"] <= g["interval"]["p50"][1])

    # ---- D-4 telemetry rule: ON not worse iff max(ON) <= max(OFF) for skipped_wakes, misses and warnings ----
    T = os.path.join(R, "tele"); os.makedirs(T)
    for i, (sk_on, sk_off) in enumerate([(500, 520), (510, 480), (505, 530)]):
        make_trial(T, f"on{i}", "C0", group="C0:on", tele="on", skipped=sk_on)
        make_trial(T, f"off{i}", "C0", group="C0:off", tele="off", skipped=sk_off)
    r = S.summarize(S.find_trials([T]), warn_us=3000)
    dd = S.d4_decision(r, "C0:on", "C0:off")
    check("d4_keep_on", dd["decision"] == "ON" and dd["metrics"]["plant_skipped_wakes"]["on_max"] == 510)
    make_trial(T, "on3", "C0", group="C0:on", tele="on", skipped=600)
    dd = S.d4_decision(S.summarize(S.find_trials([T]), warn_us=3000), "C0:on", "C0:off")
    check("d4_off_when_worse", dd["decision"] == "OFF" and "plant_skipped_wakes" in dd["worse"])

    # ---- CLI ----
    out = os.path.join(R, "o.md"); js = os.path.join(R, "o.json")
    cp = subprocess.run([sys.executable, SCRIPT, "--warn-us", "3000", "--out-md", out, "--out-json", js, G], capture_output=True, text=True)
    check("cli_ok_outputs", cp.returncode == 0 and os.path.exists(out) and json.load(open(js))["label"] == "PILOT")
    cp = subprocess.run([sys.executable, SCRIPT, G], capture_output=True, text=True)
    check("cli_requires_warn_us", cp.returncode == 2)
    cp = subprocess.run([sys.executable, SCRIPT, "--warn-us", "-5", G], capture_output=True, text=True)
    check("cli_rejects_bad_warn", cp.returncode == 2)
    cp = subprocess.run([sys.executable, SCRIPT, "--warn-us", "3000", os.path.join(R, "nothing-here")], capture_output=True, text=True)
    check("cli_no_trials_fails", cp.returncode == 1)

print(f"tests/scripts/test_summarize.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
