#!/usr/bin/env python3
"""scripts/p0-analyze.py: analysis of the P0 reaction probe (PROMPT 24 E2; plan §5.2, §13 A). REPORT ONLY: no
pass/fail threshold is applied.

  p0-analyze.py --out-json FILE --out-md FILE RAWBLOCK [RAWBLOCK ...]
      [--label TEXT]: the main result's label (default "PILOT, host turbo OFF, single boot")
      [--supplementary LABEL BLOCK... --] (repeatable): a further dataset analysed separately, in the given order, never
      pooled with the main result or with another dataset (user decisions 2026-12-06); JSON key "supplementary" = list
      RAWBLOCK = results/raw/<block-run-id> written by scripts/run-p0.sh (scripts/run-conditions.sh --p0): one directory
      per trial attempt with trial.json and ballast_p0_<run_id>.csv (vehicle/diag/p0stub.c). Only VALID trials are
      analysed; INVALID attempts are listed. Refuses to overwrite an output (exit 3); bad input exit 2.

Per trial: latency = wake_us - release_us (recomputed from the two columns; integer us); n handled releases, the
run's releases and the skipped releases (stub header); p50/p95/p99/p99.9/max (nearest rank, as scripts/lib/e2e_stats.py);
counts strictly above 100, 250, 500, 1000 us; a 50 us histogram (bin = lower edge); the consecutive wake-to-wake
intervals of handled releases with their 50 us histogram; "clustering": how many latencies and intervals lie within
+-50 us of a multiple of 1000 us (key = that multiple; "other" otherwise). Per condition: the same values pooled over
the valid trials, with n, and the CPU 2 residents snapshot (trial.json p0.cpu2_residents). The F-21 reaction-window line per condition: (P - 1 us) + J_max with P = 1000 us and
J_max = the condition's maximum latency, next to the 5000 us window ("excludes the supervisor's own compute time C;
informational")."""
import argparse, glob, json, math, os, sys

ORDER = ("P0-C0", "P0-rc2-cpu1", "P0-rc2-cpu2")
THR = (100, 250, 500, 1000)
P_US, WINDOW_US, TOL_US = 1000, 5000, 50


def nr(v, p):
    return v[max(1, math.ceil(p / 100.0 * len(v))) - 1] if v else None


def parse_csv_text(text):
    meta, rows, hdr = {}, [], False
    for line in text.splitlines():
        if line.startswith("#"):
            if "=" in line:
                k, v = line[1:].strip().split("=", 1)
                meta[k.strip()] = v.strip()
            continue
        if not hdr:
            if line.strip() != "k,release_us,wake_us,latency_us":
                raise ValueError(f"unexpected column header {line!r}")
            hdr = True
            continue
        if line.strip():
            k, rel, wake, _ = (int(x) for x in line.split(","))
            rows.append((k, rel, wake, wake - rel))
    if not hdr:
        raise ValueError("no column header")
    return meta, rows


def hist50(vals):
    h = {}
    for v in vals:
        b = str((v // 50) * 50)
        h[b] = h.get(b, 0) + 1
    return h


def cluster(vals):
    c = {}
    for v in vals:
        k = int(round(v / P_US)) * P_US
        key = str(k) if abs(v - k) <= TOL_US else "other"
        c[key] = c.get(key, 0) + 1
    return c


def _values(lat, intervals):
    v = sorted(lat)
    return {"n": len(v), "p50": nr(v, 50), "p95": nr(v, 95), "p99": nr(v, 99), "p99.9": nr(v, 99.9),
            "max": v[-1] if v else None, "above": {str(t): sum(x > t for x in v) for t in THR},
            "hist50": hist50(v), "interval_hist50": hist50(intervals), "cluster_latency": cluster(v),
            "cluster_intervals": cluster(intervals)}


def trial_stats(meta, rows):
    lat = [r[3] for r in rows]
    intervals = [b[2] - a[2] for a, b in zip(rows, rows[1:])]
    t = _values(lat, intervals)
    t.update({"skipped": int(meta.get("skipped", 0)), "releases": int(meta.get("releases", len(rows))),
              "intervals": intervals, "_lat": lat})
    return t


def pool(trials):
    lat = [x for t in trials for x in t["_lat"]]
    iv = [x for t in trials for x in t["intervals"]]
    p = _values(lat, iv)
    p.update({"trials": len(trials), "skipped": sum(t["skipped"] for t in trials), "releases": sum(t["releases"] for t in trials),
              "intervals_n": len(iv)})
    return p


def order_trend(trials):
    """per-trial p50 against the trial's order index in its block (OBSERVED; least-squares slope in us per trial)"""
    pts = sorted((t["order_index"], t["p50"]) for t in trials if t.get("order_index") is not None and t.get("p50") is not None)
    n = len(pts)
    slope = None
    if n >= 2:
        mx, my = sum(x for x, _ in pts) / n, sum(y for _, y in pts) / n
        sxx = sum((x - mx) ** 2 for x, _ in pts)
        slope = round(sum((x - mx) * (y - my) for x, y in pts) / sxx, 3) if sxx else None
    return {"n": n, "slope_us_per_trial": slope, "first": list(pts[0]) if pts else None, "last": list(pts[-1]) if pts else None,
            "points": [list(p) for p in pts]}


def f21(jmax):
    return {"P_us": P_US, "J_max_us": jmax, "bound_us": (P_US - 1) + jmax, "window_us": WINDOW_US}


def f21_text(cond, jmax):
    f = f21(jmax)
    return (f"{cond}: (P - 1 us) + J_max = ({f['P_us']} - 1) + {f['J_max_us']} = {f['bound_us']} us, F-21 window "
            f"{f['window_us']} us (excludes the supervisor's own compute time C; informational)")


def load(blocks):
    trials, invalid, boots, incomplete = [], [], set(), []
    for b in blocks:
        if not os.path.isdir(b):
            raise ValueError(f"no such block directory: {b}")
        for td in sorted(glob.glob(os.path.join(b, "t*"))):
            if os.path.isdir(td) and not os.path.exists(os.path.join(td, "trial.json")):
                incomplete.append({"block": os.path.basename(b), "dir": os.path.basename(td), "reason": "no trial.json (attempt never completed)"})
        for tj in sorted(glob.glob(os.path.join(b, "t*", "trial.json"))):
            d = os.path.dirname(tj)
            t = json.load(open(tj))
            bid = (t.get("environment") or {}).get("guest_boot_id")
            if not t.get("valid"):
                invalid.append({"trial_id": t.get("trial_id"), "dir": os.path.basename(d), "reason": t.get("invalid_reason")})
                continue
            csv = os.path.join(d, f"ballast_p0_{t['run_id']}.csv")
            meta, rows = parse_csv_text(open(csv).read())
            s = trial_stats(meta, rows)
            s.update({"trial_id": t.get("trial_id"), "condition": t["condition"], "boot_id": bid, "dir": os.path.basename(d),
                      "stub_boot_id": meta.get("boot_id"), "placement": meta.get("placement"),
                      "cpu2_residents": (t.get("p0") or {}).get("cpu2_residents"), "order_index": t.get("order_index")})
            trials.append(s)
            if bid:
                boots.add(bid)
    if not trials:
        raise ValueError("no valid P0 trial found")
    return trials, invalid, sorted(boots), incomplete


def analyse(blocks, label="PILOT, host turbo OFF, single boot"):
    trials, invalid, boots, incomplete = load(blocks)
    conds = [c for c in ORDER if any(t["condition"] == c for t in trials)]
    conds += sorted({t["condition"] for t in trials} - set(conds))
    out = []
    for c in conds:
        p = pool([t for t in trials if t["condition"] == c])
        snap = next((t for t in trials if t["condition"] == c and t.get("cpu2_residents")), None)
        out.append({"condition": c, "pooled": p, "f21": f21(p["max"]), "cpu2_residents": snap["cpu2_residents"] if snap else None,
                    "cpu2_residents_trial": snap["trial_id"] if snap else None})
    strip = lambda t: {k: v for k, v in t.items() if not k.startswith("_") and k != "intervals"}
    return {"label": label, "blocks": [os.path.basename(os.path.normpath(b)) for b in blocks], "boot_ids": boots,
            "trials": [strip(t) for t in trials], "invalid": invalid, "incomplete": incomplete, "order_trend": order_trend(trials), "conditions": out, "thresholds_us": list(THR), "P_us": P_US, "window_us": WINDOW_US,
            "cluster_tolerance_us": TOL_US}


def fmt_h(h):
    return ", ".join(f"{k}:{h[k]}" for k in sorted(h, key=lambda x: (x == "other", int(x) if x != "other" else 0)))


def render(a, title=None):
    L = [title or f"### P0 reaction probe: {a['label']}", "", f"Raw block(s): {', '.join(a['blocks'])}.", "",
         f"Guest boot id(s): {', '.join(a['boot_ids']) or 'not recorded'}. Latency = wake - release (us), absolute "
         f"CLOCK_MONOTONIC grid, period {a['P_us']} us. No pass/fail threshold is applied.", "",
         "#### Per trial", "",
         "| trial | condition | n | releases | skipped | p50 | p95 | p99 | p99.9 | max | >100 | >250 | >500 | >1000 |",
         "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for t in a["trials"]:
        ab = t["above"]
        L.append(f"| {t['trial_id']} | {t['condition']} | {t['n']} | {t['releases']} | {t['skipped']} | {t['p50']} | {t['p95']} | "
                 f"{t['p99']} | {t['p99.9']} | {t['max']} | {ab['100']} | {ab['250']} | {ab['500']} | {ab['1000']} |")
    L += ["", "#### Per condition (pooled over valid trials)", "",
          "| condition | trials | n | releases | skipped | p50 | p95 | p99 | p99.9 | max | >100 | >250 | >500 | >1000 |",
          "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for c in a["conditions"]:
        p = c["pooled"]; ab = p["above"]
        L.append(f"| {c['condition']} | {p['trials']} | {p['n']} | {p['releases']} | {p['skipped']} | {p['p50']} | {p['p95']} | "
                 f"{p['p99']} | {p['p99.9']} | {p['max']} | {ab['100']} | {ab['250']} | {ab['500']} | {ab['1000']} |")
    L += ["", "#### F-21 reaction-window arithmetic (informational)", ""]
    L += [f"- {f21_text(c['condition'], c['pooled']['max'])}" for c in a["conditions"]]
    ot = a["order_trend"]
    L += ["", "#### p50 against trial order (OBSERVED; all conditions; cause [UNVERIFIED])", "",
          f"- n {ot['n']} trials; least-squares slope {ot['slope_us_per_trial']} us per trial; first (order, p50) {ot['first']}, "
          f"last {ot['last']}; points (order, p50): {ot['points']}"]
    L += ["", f"#### Clustering near multiples of 1000 us (+-{a['cluster_tolerance_us']} us; counts; key = the multiple)", ""]
    for c in a["conditions"]:
        p = c["pooled"]
        L.append(f"- {c['condition']} latency (n {p['n']}): {fmt_h(p['cluster_latency'])}")
        L.append(f"- {c['condition']} wake-to-wake intervals (n {p['intervals_n']}): {fmt_h(p['cluster_intervals'])}")
    L += ["", "#### CPU 2 residents (pidin snapshot once per condition, before the stub started)", ""]
    for c in a["conditions"]:
        r = c.get("cpu2_residents")
        L.append(f"- {c['condition']}: " + ("not recorded" if not r else
                 f"({c['cpu2_residents_trial']}) pinned to CPU {r['cpu']}: "
                 + ", ".join(f"{x['name']}/{x['tid']} {x['prio']}{x['policy']}" for x in r["pinned"])
                 + f"; {r['shared_count']} threads share CPU {r['cpu']} with other CPUs"))
    L += ["", "#### 50 us histograms (bin lower edge:count)", ""]
    for c in a["conditions"]:
        p = c["pooled"]
        L.append(f"- {c['condition']} latency: {fmt_h(p['hist50'])}")
        L.append(f"- {c['condition']} intervals: {fmt_h(p['interval_hist50'])}")
    L += ["", "#### INVALID attempts (discarded, kept as evidence)", ""]
    L += [f"- {x['trial_id']} ({x['dir']}): {x['reason']}" for x in a["invalid"]] or ["- none"]
    L += ["", "#### Incomplete attempts (no trial.json)", ""]
    L += [f"- {x['block']}/{x['dir']}: {x['reason']}" for x in a["incomplete"]] or ["- none"]
    for sp in a.get("supplementary") or []:
        L += ["", "---", ""] + render(sp, f"### Supplementary dataset: {sp['label']} (analysed separately; NOT pooled with any other dataset)").splitlines()
    return "\n".join(L) + "\n"


def split_supplementary(argv):
    """pull every "--supplementary LABEL BLOCK... --" group out of argv (argparse would treat a second
    --supplementary after a "--" as a positional); the closing "--" is required unless the group ends argv"""
    rest, groups, i = [], [], 0
    while i < len(argv):
        if argv[i] == "--supplementary":
            j = i + 1
            while j < len(argv) and argv[j] != "--":
                j += 1
            groups.append(argv[i + 1:j]); i = j + 1
        else:
            rest.append(argv[i]); i += 1
    return rest, groups


def main(argv):
    argv, sups = split_supplementary(list(argv))
    ap = argparse.ArgumentParser()
    ap.add_argument("--out-json", required=True); ap.add_argument("--out-md", required=True)
    ap.add_argument("--label", default="PILOT, host turbo OFF, single boot")
    ap.add_argument("blocks", nargs="+")
    a = ap.parse_args(argv)
    a.supplementary = sups
    for o in (a.out_json, a.out_md):
        if os.path.exists(o):
            print(f"p0-analyze: {o} exists (not overwritten)", file=sys.stderr)
            return 3
    try:
        res = analyse(a.blocks, label=a.label)
        for sp in a.supplementary or []:
            if len(sp) < 2:
                raise ValueError("--supplementary needs LABEL and at least one BLOCK")
        if a.supplementary:
            res["supplementary"] = [analyse(sp[1:], label=sp[0]) for sp in a.supplementary]
    except (OSError, ValueError, KeyError, TypeError) as e:
        print(f"p0-analyze: {e}", file=sys.stderr)
        return 2
    md = render(res)
    with open(a.out_json, "x") as f:
        json.dump(res, f, indent=1)
    with open(a.out_md, "x") as f:
        f.write(md)
    print(md, end="")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
