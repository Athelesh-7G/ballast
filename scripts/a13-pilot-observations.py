#!/usr/bin/env python3
"""scripts/a13-pilot-observations.py: PROMPT 23 C1(b)/(d) per-trial facts of the A12+A13 PILOT (read-only).

  a13-pilot-observations.py PILOT.json [--out-md FILE]
      PILOT.json = results/qnx/a13-pilot.json (scripts/summarize.py --out-json over the three pilot blocks).
      For the conditions C0, C1, C3, R0-cpu3 (C2 excluded) prints, from the per-trial records:
        - a table: block, trial order index (tNN of the trial id), condition, e2e p50 (all cycles), lka wake p50, wake p99,
          wake p99 - p50;
        - per block: mean e2e p50, mean wake p50, the least-squares slope of wake p50 versus trial order (us per trial),
          whether wake p50 is strictly monotonic in trial order (and its direction), max and count > 12 us of wake
          p99 - p50;
        - per block, C0 only: mean e2e p50 and mean wake p50, and the differences between consecutive blocks;
        - the Pearson correlation between per-trial e2e p50 and wake p50 over all those trials;
      PROMPT 23-B D5 additions: trial rank = the order among the listed (non-C2) trials of a block; per block and
        condition the mean e2e p50 and wake p50; per block the wake p50 values in rank order, the slope versus rank and
        EVERY consecutive difference with its sign, classified "monotonic increasing/decreasing" only if all differences
        share one sign (a difference of exactly 0 is a tie at the 1 us resolution of the summary), else "trend" with the
        pairs whose difference is against the sign of the slope; the count of trials with wake p99 - p50 > 12 us and
        the maximum over all listed trials;
      (d1) the two largest plant_skipped_wakes over ALL trials (C2 included) with their trial ids, and the median;
      (d2) INFORMATIONAL: the D-6 rule (scripts/a13-warn-freeze.py freeze_value, the same code) on the pooled C0 of
           PILOT.json, next to the frozen warn_us of PILOT.json; nothing is frozen or written by this.
      --out-md FILE writes the same tables as markdown (refuses to overwrite: exit 3). Exit 0 ok, 2 bad input."""
import argparse, importlib.util, json, os, statistics, sys

HERE = os.path.dirname(os.path.abspath(__file__))
_f = importlib.util.spec_from_file_location("freeze", os.path.join(HERE, "a13-warn-freeze.py"))
FZ = importlib.util.module_from_spec(_f); _f.loader.exec_module(FZ)
CONDS = ("C0", "C1", "C3", "R0-cpu3")
TOL_US = 12


def block_of(tid):
    run = tid.split("/")[0]
    for part in run.split("-"):
        if len(part) >= 2 and part[0] == "b" and part[1:].isdigit():
            return part
    raise ValueError(f"no block in trial id {tid!r}")


def order_of(tid):
    t = tid.split("/")[-1]
    if not (t.startswith("t") and t[1:].isdigit()):
        raise ValueError(f"no trial order in trial id {tid!r}")
    return int(t[1:])


def slope(xs, ys):
    n = len(xs); mx = sum(xs) / n; my = sum(ys) / n
    sxx = sum((x - mx) ** 2 for x in xs)
    return sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / sxx if sxx else 0.0


def pearson(xs, ys):
    n = len(xs); mx = sum(xs) / n; my = sum(ys) / n
    sxy = sum((x - mx) * (y - my) for x, y in zip(xs, ys))
    sxx = sum((x - mx) ** 2 for x in xs); syy = sum((y - my) ** 2 for y in ys)
    return sxy / (sxx * syy) ** 0.5 if sxx and syy else 0.0


def monotonic(ys):
    if len(ys) < 2:
        return "n/a"
    if all(b > a for a, b in zip(ys, ys[1:])):
        return "strictly increasing"
    if all(b < a for a, b in zip(ys, ys[1:])):
        return "strictly decreasing"
    return "not monotonic"


def drift(ys):
    """consecutive differences of ys and their classification (PROMPT 23-B D5): monotonic only if every difference has
    one sign, 0 allowed as a tie (counted); otherwise "trend" and the 1-based rank pairs (i, i+1) against the slope."""
    diffs = [b - a for a, b in zip(ys, ys[1:])]
    ties = sum(d == 0 for d in diffs)
    if not diffs:
        return {"diffs": [], "kind": "n/a", "ties": 0, "against": []}
    if all(d == 0 for d in diffs):
        return {"diffs": diffs, "kind": "flat", "ties": ties, "against": []}
    if all(d >= 0 for d in diffs):
        return {"diffs": diffs, "kind": "monotonic increasing", "ties": ties, "against": []}
    if all(d <= 0 for d in diffs):
        return {"diffs": diffs, "kind": "monotonic decreasing", "ties": ties, "against": []}
    sl = slope(list(range(1, len(ys) + 1)), ys)
    against = [(i + 1, i + 2) for i, d in enumerate(diffs) if (d < 0 if sl >= 0 else d > 0)]
    return {"diffs": diffs, "kind": "trend", "ties": ties, "against": against}


def analyse(rep):
    rows = []
    for t in rep["trials"]:
        if t["group"] in CONDS:
            rows.append({"block": block_of(t["trial_id"]), "order": order_of(t["trial_id"]), "cond": t["group"],
                         "trial_id": t["trial_id"], "e2e_p50": t["e2e_all"]["p50"], "wake_p50": t["wake_p50_us"],
                         "wake_p99": t["wake_p99_us"]})
    if not rows:
        raise ValueError("no trials of " + ", ".join(CONDS))
    rows.sort(key=lambda r: (int(r["block"][1:]), r["order"]))
    for b in {r["block"] for r in rows}:
        for i, r in enumerate([r for r in rows if r["block"] == b], 1):
            r["rank"] = i
    blocks = []
    for b in sorted({r["block"] for r in rows}, key=lambda s: int(s[1:])):
        br = [r for r in rows if r["block"] == b]
        c0 = [r for r in br if r["cond"] == "C0"]
        gap = [r["wake_p99"] - r["wake_p50"] for r in br]
        blocks.append({"block": b, "n": len(br), "mean_e2e_p50": statistics.mean(r["e2e_p50"] for r in br),
                       "mean_wake_p50": statistics.mean(r["wake_p50"] for r in br),
                       "slope_wake_p50": slope([r["order"] for r in br], [r["wake_p50"] for r in br]),
                       "monotonic": monotonic([r["wake_p50"] for r in br]),
                       "slope_rank": slope([r["rank"] for r in br], [r["wake_p50"] for r in br]),
                       "wake_in_rank": [r["wake_p50"] for r in br], "drift": drift([r["wake_p50"] for r in br]),
                       "gap_max": max(gap), "gap_over_tol": sum(g > TOL_US for g in gap),
                       "c0_n": len(c0), "c0_mean_e2e_p50": statistics.mean(r["e2e_p50"] for r in c0) if c0 else None,
                       "c0_mean_wake_p50": statistics.mean(r["wake_p50"] for r in c0) if c0 else None})
    corr = pearson([r["e2e_p50"] for r in rows], [r["wake_p50"] for r in rows])
    cond_means = []
    for b in blocks:
        for c in CONDS:
            cr = [r for r in rows if r["block"] == b["block"] and r["cond"] == c]
            if cr:
                cond_means.append({"block": b["block"], "cond": c, "n": len(cr),
                                   "mean_e2e_p50": statistics.mean(r["e2e_p50"] for r in cr),
                                   "mean_wake_p50": statistics.mean(r["wake_p50"] for r in cr)})
    gaps = [r["wake_p99"] - r["wake_p50"] for r in rows]
    sk = sorted(((t["plant_skipped_wakes"], t["trial_id"], t["group"]) for t in rep["trials"]), reverse=True)
    g = FZ.from_report(rep, "C0")
    fz = FZ.freeze_value(g["p999"], g["max"])
    return {"rows": rows, "blocks": blocks, "corr": corr, "skipped_top2": sk[:2], "cond_means": cond_means,
            "gap_over_tol_all": sum(g > TOL_US for g in gaps), "gap_max_all": max(gaps), "gap_n_all": len(gaps),
            "skipped_median": statistics.median(s for s, _, _ in sk), "skipped_n": len(sk),
            "d6": {"n": g["n"], "trials": len(g["trial_ids"]), "p999": g["p999"], "max": g["max"],
                   "raw_p999": float(fz["raw_p999"]), "raw_max": float(fz["raw_max"]), "value": fz["value"],
                   "frozen": rep.get("warn_us")}}


def render(a):
    L = ["### Per-trial values (C0, C1, C3, R0-cpu3; C2 excluded)", "",
         "| block | tNN | rank | condition | e2e p50 (us) | wake p50 (us) | wake p99 (us) | wake p99 - p50 (us) |",
         "|---|---|---|---|---|---|---|---|"]
    L += [f"| {r['block']} | {r['order']} | {r['rank']} | {r['cond']} | {r['e2e_p50']} | {r['wake_p50']} | {r['wake_p99']} | "
          f"{r['wake_p99'] - r['wake_p50']} |" for r in a["rows"]]
    L += ["", "### Per block", "",
          f"| block | trials | mean e2e p50 (us) | mean wake p50 (us) | slope wake p50 vs tNN (us/trial) | wake p50 in tNN order | "
          f"max wake p99 - p50 (us) | trials with p99 - p50 > {TOL_US} us |", "|---|---|---|---|---|---|---|---|"]
    L += [f"| {b['block']} | {b['n']} | {b['mean_e2e_p50']:.1f} | {b['mean_wake_p50']:.1f} | {b['slope_wake_p50']:.2f} | "
          f"{b['monotonic']} | {b['gap_max']} | {b['gap_over_tol']} |" for b in a["blocks"]]
    L += ["", "### Mean per block and condition", "", "| block | condition | trials | mean e2e p50 (us) | mean wake p50 (us) |",
          "|---|---|---|---|---|"]
    L += [f"| {c['block']} | {c['cond']} | {c['n']} | {c['mean_e2e_p50']:.1f} | {c['mean_wake_p50']:.1f} |"
          for c in a["cond_means"]]
    L += ["", "### Wake p50 in trial order (rank among the non-C2 trials of the block; resolution 1 us)", ""]
    for b in a["blocks"]:
        d = b["drift"]
        L.append(f"- {b['block']} wake p50 in rank order: {', '.join(str(v) for v in b['wake_in_rank'])}; differences: "
                 f"{', '.join(f'{x:+d}' if x else '0' for x in d['diffs'])}; slope vs rank {b['slope_rank']:+.2f} us/trial; "
                 f"{d['kind']}" + (f", ties (exactly 0) {d['ties']}" if d["ties"] else "")
                 + (", pairs against the slope: " + ", ".join(f"{i}-{j}" for i, j in d["against"]) if d["against"] else ""))
    L += ["", f"- wake p99 - p50 > {TOL_US} us: {a['gap_over_tol_all']} of {a['gap_n_all']} trials; maximum {a['gap_max_all']} us"]
    L += ["", "### C0 per block", "", "| block | C0 trials | mean e2e p50 (us) | mean wake p50 (us) |", "|---|---|---|---|"]
    L += [f"| {b['block']} | {b['c0_n']} | {b['c0_mean_e2e_p50']:.1f} | {b['c0_mean_wake_p50']:.1f} |"
          for b in a["blocks"] if b["c0_n"]]
    c0 = [b for b in a["blocks"] if b["c0_n"]]
    L += [""] + [f"- C0 {y['block']} - {x['block']}: e2e p50 {y['c0_mean_e2e_p50'] - x['c0_mean_e2e_p50']:+.1f} us, "
                 f"wake p50 {y['c0_mean_wake_p50'] - x['c0_mean_wake_p50']:+.1f} us" for x, y in zip(c0, c0[1:])]
    L += [f"- Pearson correlation, per-trial e2e p50 vs wake p50, {len(a['rows'])} trials: r = {a['corr']:.4f}", "",
          "### Plant skipped_wakes (all trials, C2 included)", "",
          f"- largest: {a['skipped_top2'][0][0]} ({a['skipped_top2'][0][1]}, {a['skipped_top2'][0][2]}); second: "
          f"{a['skipped_top2'][1][0]} ({a['skipped_top2'][1][1]}, {a['skipped_top2'][1][2]}); median over "
          f"{a['skipped_n']} trials: {a['skipped_median']}", "",
          "### D-6 rule on the 3-block pooled C0 (INFORMATIONAL, not a re-freeze)", ""]
    d = a["d6"]
    L += [f"- pooled C0: {d['trials']} trials, n {d['n']}, p99.9 {d['p999']} us, max {d['max']} us",
          f"- 1.25 x p99.9 = {d['raw_p999']:.2f} us; 1.1 x max = {d['raw_max']:.2f} us; rule value {d['value']} us; "
          f"frozen warn_us {d['frozen']} us (unchanged)"]
    return "\n".join(L) + "\n"


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("pilot_json"); ap.add_argument("--out-md")
    a = ap.parse_args(argv)
    if a.out_md and os.path.exists(a.out_md):
        print(f"a13-pilot-observations: {a.out_md} exists (not overwritten)", file=sys.stderr)
        return 3
    try:
        res = analyse(json.load(open(a.pilot_json)))
    except (OSError, ValueError, KeyError, TypeError) as e:
        print(f"a13-pilot-observations: {e}", file=sys.stderr)
        return 2
    md = render(res)
    print(md, end="")
    if a.out_md:
        with open(a.out_md, "x") as f:
            f.write(md)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
