#!/usr/bin/env python3
"""scripts/a13-rc3-choose.py: the rc3 busy_us decision (PROMPT 20/21; at the FROZEN warn_us of results/qnx/a13-warn-us.md).

  choose SUMMARY.json --warn-us W     ladder groups RC3-<busy_us>: a value QUALIFIES when it has >= 2 valid trials and
                                      EVERY trial has >= 1 warning (lka e2e > W, FRESH) and 0 misses; the SMALLEST
                                      qualifying busy_us is chosen [ASSUMPTION: "zero misses" is checked per value; the
                                      misses of every value are reported]. Prints the table, last line
                                      "chosen_busy_us=<v>"; exit 0, or 4 when no value qualifies (STOP, never bend).
  confirm SUMMARY.json --warn-us W --busy-us B   the confirmation trials of RC3-B (>= 2) must each have >= 1 warning
                                      and 0 misses; exit 0 / 4.
SUMMARY.json = scripts/summarize.py --warn-us W --out-json over the ladder (or confirmation) block(s); its warn_us must
equal W (exit 2 otherwise: the frozen value may not change). Exit 2 on bad input."""
import argparse, json, sys

MIN_TRIALS = 2


def _ladder(rep, warn_us):
    if rep.get("warn_us") != warn_us:
        raise ValueError(f"summary warn_us {rep.get('warn_us')} != frozen warn_us {warn_us}")
    by = {}
    for t in rep.get("trials", []):
        g = t.get("group", "")
        if g.startswith("RC3-") and g[4:].isdigit():
            by.setdefault(int(g[4:]), []).append(t)
    if not by:
        raise ValueError("no RC3-<busy_us> trials in the summary")
    return by


def _row(busy, ts):
    w = [t["warnings"] for t in ts]; m = [t["misses"] for t in ts]
    q = len(ts) >= MIN_TRIALS and all(x >= 1 for x in w) and sum(m) == 0 and all(t.get("complete", False) for t in ts)
    return {"busy_us": busy, "trials": len(ts), "warnings": w, "min_warnings": min(w), "misses": sum(m),
            "trial_ids": [t["trial_id"] for t in ts], "qualifies": q}


def choose(rep, warn_us):
    by = _ladder(rep, warn_us)
    table = [_row(b, by[b]) for b in sorted(by)]
    ok = [r["busy_us"] for r in table if r["qualifies"]]
    return {"warn_us": warn_us, "table": table, "chosen": ok[0] if ok else None}


def confirm(rep, warn_us, busy):
    by = _ladder(rep, warn_us)
    r = _row(busy, by.get(busy, [])) if by.get(busy) else {"busy_us": busy, "trials": 0, "qualifies": False}
    return {**r, "ok": r["qualifies"]}


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("mode", choices=["choose", "confirm"]); ap.add_argument("summary")
    ap.add_argument("--warn-us", type=int, required=True); ap.add_argument("--busy-us", type=int)
    a = ap.parse_args(argv)
    try:
        rep = json.load(open(a.summary))
        if a.mode == "choose":
            c = choose(rep, a.warn_us)
        else:
            if a.busy_us is None:
                raise ValueError("confirm needs --busy-us")
            c = confirm(rep, a.warn_us, a.busy_us)
    except (OSError, ValueError, KeyError, TypeError) as e:
        print(f"a13-rc3-choose: {e}", file=sys.stderr)
        return 2
    rows = c["table"] if a.mode == "choose" else [c]
    print(f"warn_us {a.warn_us} (frozen); rule: every trial >= 1 warning and 0 misses, >= {MIN_TRIALS} trials per value")
    print("| busy_us | trials | warnings per trial | misses | qualifies | trials |")
    print("|---|---|---|---|---|---|")
    for r in rows:
        print(f"| {r['busy_us']} | {r['trials']} | {r.get('warnings', [])} | {r.get('misses', '-')} | {r['qualifies']} | {', '.join(r.get('trial_ids', []))} |")
    if a.mode == "choose":
        print(f"chosen_busy_us={c['chosen']}" if c["chosen"] is not None else "STOP: no busy_us value meets the criterion")
        return 0 if c["chosen"] is not None else 4
    print("confirmation: PASS" if c["ok"] else "confirmation: FAIL (STOP)")
    return 0 if c["ok"] else 4


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
