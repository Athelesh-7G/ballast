#!/usr/bin/env python3
"""Tests of scripts/p0-analyze.py (PROMPT 24 E2), written before the script: CSV parsing, nearest-rank percentiles,
threshold counts (strictly greater), 50 us histograms, wake-to-wake intervals, clustering near multiples of 1000 us,
per-condition pooling over VALID trials only, the F-21 arithmetic line, and the CLI (refuses to overwrite)."""
import importlib.util, json, os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "../../scripts/p0-analyze.py")
spec = importlib.util.spec_from_file_location("p0a", SCRIPT)
A = importlib.util.module_from_spec(spec); spec.loader.exec_module(A)
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


def csv_text(lat, period=1000, t0=10000, skipped=0, releases=None, k_step=None):
    """rows with k = 0, 1, 2, ... (or k_step list), release = t0 + k * period, wake = release + latency"""
    ks = k_step or list(range(len(lat)))
    h = ["# p0stub (test)", "# run_id=x", "# boot_id=abc", "# period_us=%d" % period, "# releases=%d" % (releases or len(lat)),
         "# handled=%d" % len(lat), "# skipped=%d" % skipped, "# drops=0", "# placement=uid=0 cpu=2 prio=70 -> OK",
         "k,release_us,wake_us,latency_us"]
    rows = [f"{k},{t0 + k * period},{t0 + k * period + l},{l}" for k, l in zip(ks, lat)]
    return "\n".join(h + rows) + "\n"


# ---- parsing and per-trial values
meta, rows = A.parse_csv_text(csv_text([5, 10, 1002, 260], skipped=1, releases=5, k_step=[0, 1, 2, 4]))
check("parse_meta", meta["period_us"] == "1000" and meta["skipped"] == "1" and meta["boot_id"] == "abc")
check("parse_rows", [r[3] for r in rows] == [5, 10, 1002, 260] and rows[3][0] == 4)
check("latency_recomputed_not_trusted", A.parse_csv_text(csv_text([7]).replace(",7\n", ",999\n"))[1][0][3] == 7)
t = A.trial_stats(meta, rows)
check("n_and_skipped", t["n"] == 4 and t["skipped"] == 1 and t["releases"] == 5)
check("nearest_rank", A.nr(sorted([5, 10, 1002, 260]), 50) == 10 and t["p50"] == 10 and t["max"] == 1002 and t["p99.9"] == 1002)
check("p95_nearest_rank", A.nr(list(range(1, 101)), 95) == 95 and A.nr(list(range(1, 101)), 99.9) == 100)
check("above_strict", t["above"] == {"100": 2, "250": 2, "500": 1, "1000": 1})
_, r2 = A.parse_csv_text(csv_text([250, 1000]))
check("above_threshold_equal_not_counted", A.trial_stats(meta, r2)["above"] == {"100": 2, "250": 1, "500": 1, "1000": 0})
check("hist50_bins", t["hist50"] == {"0": 2, "250": 1, "1000": 1})
# intervals: wakes at 10005, 11010, 12002+... k=[0,1,2,4] -> wakes 10005, 11010, 13002, 14260 -> 1005, 1992, 1258
check("intervals", t["intervals"] == [1005, 1992, 1258])
check("interval_hist50", t["interval_hist50"] == {"1000": 1, "1950": 1, "1250": 1})
check("cluster_counts", t["cluster_intervals"] == {"1000": 1, "2000": 1, "other": 1}
      and t["cluster_latency"] == {"0": 2, "1000": 1, "other": 1})

# ---- pooling over valid trials and the F-21 line
_, ra = A.parse_csv_text(csv_text([5, 20, 30]))
_, rb = A.parse_csv_text(csv_text([1500, 40], skipped=2))
ta = A.trial_stats({"skipped": "0", "releases": "3"}, ra); tb = A.trial_stats({"skipped": "2", "releases": "4"}, rb)
p = A.pool([ta, tb])
check("pool_n_values", p["n"] == 5 and p["trials"] == 2 and p["max"] == 1500 and p["p50"] == 30 and p["skipped"] == 2)
check("pool_releases", p["releases"] == 7)
check("f21_line", A.f21(1500) == {"P_us": 1000, "J_max_us": 1500, "bound_us": 2499, "window_us": 5000}
      and "excludes the supervisor's own compute time C; informational" in A.f21_text("P0-C0", 1500))

# ---- p50 against trial order (OBSERVED trend; least squares, us per trial)
tr = A.order_trend([{"order_index": 1, "p50": 900, "condition": "a"}, {"order_index": 2, "p50": 880, "condition": "b"},
                    {"order_index": 3, "p50": 860, "condition": "a"}])
check("order_trend_slope", tr["slope_us_per_trial"] == -20.0 and tr["n"] == 3 and tr["first"] == [1, 900] and tr["last"] == [3, 860])
check("order_trend_short", A.order_trend([{"order_index": 1, "p50": 5, "condition": "a"}])["slope_us_per_trial"] is None)

# ---- CLI over a synthetic raw block: invalid trials excluded, outputs written, no overwrite
with tempfile.TemporaryDirectory() as d:
    blk = os.path.join(d, "a14p0-b1-s7-X"); os.makedirs(blk)
    for i, (cond, valid, lat) in enumerate([("P0-C0", True, [5, 10]), ("P0-rc2-cpu1", True, [1002, 7]),
                                            ("P0-C0", False, [99999]), ("P0-rc2-cpu2", True, [300, 4000])], 1):
        td = os.path.join(blk, f"t{i:02d}-{cond}-on"); os.makedirs(td)
        res = {"cpu": 2, "pinned": [{"pid": 4100, "tid": 1, "name": "actuator_gw", "prio": 64, "policy": "f", "state": "RECEIVE",
                                     "runmask": "0x00000004", "inherit": "0x00000004"}], "shared": [], "shared_count": 0}
        json.dump({"trial_id": f"a14p0-b1-s7-X/t{i:02d}", "run_id": f"r{i}", "condition": cond, "valid": valid,
                   "environment": {"guest_boot_id": "abc"}, "p0": {"cpu2_residents": res if cond == "P0-C0" else None}},
                  open(os.path.join(td, "trial.json"), "w"))
        open(os.path.join(td, f"ballast_p0_r{i}.csv"), "w").write(csv_text(lat))
    oj, om = os.path.join(d, "o.json"), os.path.join(d, "o.md")
    cp = subprocess.run([sys.executable, SCRIPT, "--out-json", oj, "--out-md", om, blk], capture_output=True, text=True)
    check("cli_ok", cp.returncode == 0 and os.path.exists(oj) and os.path.exists(om))
    j = json.load(open(oj)) if os.path.exists(oj) else {}
    c = {x["condition"]: x for x in j.get("conditions", [])}
    check("cli_invalid_excluded", c.get("P0-C0", {}).get("pooled", {}).get("n") == 2 and len(j.get("invalid", [])) == 1)
    check("cli_conditions_in_order", [x["condition"] for x in j.get("conditions", [])] == ["P0-C0", "P0-rc2-cpu1", "P0-rc2-cpu2"])
    check("cli_md_label_and_f21", "PILOT, host turbo OFF, single boot" in open(om).read() and "J_max" in open(om).read()
          if os.path.exists(om) else False)
    check("cli_boot_ids", j.get("boot_ids") == ["abc"])
    check("cli_order_trend_present", "order_trend" in j and "p50 against trial order" in open(om).read())
    check("cli_residents_per_condition", (c.get("P0-C0", {}).get("cpu2_residents") or {}).get("pinned", [{}])[0].get("name") == "actuator_gw"
          and c.get("P0-rc2-cpu1", {}).get("cpu2_residents") is None)
    check("cli_md_residents", "actuator_gw/1 64f" in open(om).read() if os.path.exists(om) else False)
    cp = subprocess.run([sys.executable, SCRIPT, "--out-json", oj, "--out-md", om, blk], capture_output=True, text=True)
    check("cli_refuses_overwrite", cp.returncode == 3)
    # supplementary dataset (user decision 2026-12-06): a second block analysed SEPARATELY, never pooled; a trial
    # directory without trial.json (interrupted) is listed as incomplete
    sup = os.path.join(d, "a14p0-b1-s7-OLD"); os.makedirs(sup)
    td = os.path.join(sup, "t01-P0-C0-on"); os.makedirs(td)
    json.dump({"trial_id": "old/t01", "run_id": "o1", "condition": "P0-C0", "valid": True, "environment": {"guest_boot_id": "bootA"}},
              open(os.path.join(td, "trial.json"), "w"))
    open(os.path.join(td, "ballast_p0_o1.csv"), "w").write(csv_text([7, 9000]))
    os.makedirs(os.path.join(sup, "t02-P0-C0-on"))
    sj, sm = os.path.join(d, "s.json"), os.path.join(d, "s.md")
    cp = subprocess.run([sys.executable, SCRIPT, "--out-json", sj, "--out-md", sm, "--supplementary", "boot A, partial", sup, "--", blk],
                        capture_output=True, text=True)
    check("cli_supplementary_ok", cp.returncode == 0)
    js = json.load(open(sj)) if os.path.exists(sj) else {}
    main_c0 = next((x for x in js.get("conditions", []) if x["condition"] == "P0-C0"), {})
    sup_j = (js.get("supplementary") or [{}])[0]
    sup_c0 = next((x for x in sup_j.get("conditions", []) if x["condition"] == "P0-C0"), {})
    check("supplementary_not_pooled", main_c0.get("pooled", {}).get("max") == 10 and sup_c0.get("pooled", {}).get("max") == 9000)
    check("supplementary_label_and_boot", sup_j.get("label") == "boot A, partial" and sup_j.get("boot_ids") == ["bootA"] and js.get("boot_ids") == ["abc"])
    check("supplementary_incomplete_listed", [x["dir"] for x in sup_j.get("incomplete", [])] == ["t02-P0-C0-on"])
    md = open(sm).read() if os.path.exists(sm) else ""
    check("supplementary_md_section", "Supplementary dataset: boot A, partial" in md and md.index("Supplementary") > md.index("F-21"))
    # two supplementary datasets (user decision 2026-12-06, after the power audit): each analysed SEPARATELY, in the given
    # order, never pooled with the main result or with each other; --label names the main result
    sup2 = os.path.join(d, "a14p0-b1-s7-MID"); td = os.path.join(sup2, "t01-P0-C0-on"); os.makedirs(td)
    json.dump({"trial_id": "mid/t01", "run_id": "m1", "condition": "P0-C0", "valid": True, "environment": {"guest_boot_id": "bootB"}},
              open(os.path.join(td, "trial.json"), "w"))
    open(os.path.join(td, "ballast_p0_m1.csv"), "w").write(csv_text([3, 4444]))
    tj, tm = os.path.join(d, "t.json"), os.path.join(d, "t.md")
    cp = subprocess.run([sys.executable, SCRIPT, "--out-json", tj, "--out-md", tm, "--label", "MAIN on AC",
                         "--supplementary", "power source UNVERIFIED", sup2, "--", "--supplementary", "boot A, partial", sup, "--", blk],
                        capture_output=True, text=True)
    check("cli_two_supplementary_ok", cp.returncode == 0)
    jt = json.load(open(tj)) if os.path.exists(tj) else {}
    sl = jt.get("supplementary") or []
    mx = lambda a: next((x for x in a.get("conditions", []) if x["condition"] == "P0-C0"), {}).get("pooled", {}).get("max")
    check("two_supplementary_separate_in_order", [x.get("label") for x in sl] == ["power source UNVERIFIED", "boot A, partial"]
          and mx(jt) == 10 and [mx(x) for x in sl] == [4444, 9000] and [x.get("boot_ids") for x in sl] == [["bootB"], ["bootA"]])
    check("main_label", jt.get("label") == "MAIN on AC")
    mt = open(tm).read() if os.path.exists(tm) else ""
    check("two_supplementary_md_sections", "### P0 reaction probe: MAIN on AC" in mt
          and mt.index("Supplementary dataset: power source UNVERIFIED") < mt.index("Supplementary dataset: boot A, partial"))
    cp = subprocess.run([sys.executable, SCRIPT, "--out-json", os.path.join(d, "y.json"), "--out-md", os.path.join(d, "y.md"),
                         "--supplementary", "only a label", "--", blk], capture_output=True, text=True)
    check("supplementary_without_block_exit2", cp.returncode == 2 and not os.path.exists(os.path.join(d, "y.json")))
    cp = subprocess.run([sys.executable, SCRIPT, "--out-json", os.path.join(d, "x.json"), "--out-md", os.path.join(d, "x.md"),
                         os.path.join(d, "missing")], capture_output=True, text=True)
    check("cli_bad_input_exit2", cp.returncode == 2)
print(f"tests/scripts/test_p0_analyze.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
